#include "PCH.h"

#include "Watch.h"

#include "Paths.h"
#include "Reload.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace MRF::Watch {

namespace {

    constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);

    /// @brief What a file looked like at a poll.
    struct Stamp {
        bool exists = false;
        std::filesystem::file_time_type written;
        std::uintmax_t size = 0;

        auto operator==(const Stamp&) const -> bool = default;
    };

    struct Watched {
        std::filesystem::path file;
        /// @brief The file when it was last reloaded for, or when the first watch of it began.
        Stamp reloaded;
        /// @brief A change the last poll saw: reloaded for once the next poll sees the file the same.
        std::optional<Stamp> change;
        /// @brief What its change reloads.
        std::vector<Target> targets;
    };

    struct State {
        std::mutex mutex;
        std::condition_variable wake;
        std::unordered_map<std::string, Watched> watched;
        bool isPolling = false;
    };

    /// @brief Never freed: the polling thread runs on through the static destructors at exit.
    auto state() -> State&
    {
        static auto* const instance = new State(); // NOLINT(cppcoreguidelines-owning-memory)
        return *instance;
    }

    /// @brief Data next to the game's executable, as the game resolves loose files.
    auto dataFolder() -> const std::filesystem::path&
    {
        static const std::filesystem::path folder = [] -> std::filesystem::path {
            constexpr std::size_t CAPACITY = 32768; // The longest path Windows takes.
            std::wstring executable(CAPACITY, L'\0');
            const auto length = REX::W32::GetModuleFileNameW(nullptr, executable.data(),
                                                             static_cast<std::uint32_t>(executable.size()));
            executable.resize(length);
            return std::filesystem::path(executable).parent_path() / "Data";
        }();
        return folder;
    }

    auto stampOf(const std::filesystem::path& file) -> Stamp
    {
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error)) {
            return {};
        }
        Stamp stamp {.exists = true};
        stamp.written = std::filesystem::last_write_time(file, error);
        stamp.size = std::filesystem::file_size(file, error);
        return stamp;
    }

    /// @brief Reads the watched files outside the lock and requests the reloads of those whose change held for a poll.
    void pollOnce(std::unique_lock<std::mutex>& lock)
    {
        auto& watch = state();
        std::vector<std::pair<std::string, std::filesystem::path>> files;
        files.reserve(watch.watched.size());
        for (const auto& [path, watched] : watch.watched) {
            files.emplace_back(path, watched.file);
        }

        lock.unlock();
        std::vector<std::pair<std::string, Stamp>> stamps;
        stamps.reserve(files.size());
        for (auto& [path, file] : files) {
            stamps.emplace_back(std::move(path), stampOf(file));
        }
        lock.lock();

        std::vector<std::pair<std::string, Target>> reloads;
        for (auto& [path, stamp] : stamps) {
            const auto found = watch.watched.find(path);
            if (found == watch.watched.end()) {
                continue; // Unwatched meanwhile.
            }
            auto& watched = found->second;
            if (stamp == watched.reloaded) {
                watched.change.reset();
            } else if (watched.change == stamp) {
                watched.reloaded = stamp;
                watched.change.reset();
                for (const auto& target : watched.targets) {
                    const auto isRequested = [&target](const auto& reload) -> bool { return reload.second == target; };
                    if (std::ranges::none_of(reloads, isRequested)) {
                        reloads.emplace_back(path, target);
                    }
                }
            } else {
                watched.change = stamp;
            }
        }

        lock.unlock();
        for (const auto& [path, target] : reloads) {
            Logger::info("{} changed on disk: reloading {}", path, describe(target));
            switch (target.kind) {
            case Target::Kind::MESH:
                std::ignore = Reload::requestMesh(target.path);
                break;
            case Target::Kind::REFERENCE:
                std::ignore = Reload::requestReference(target.formID);
                break;
            case Target::Kind::BASE:
                std::ignore = Reload::requestBase(target.formID);
                break;
            }
        }
        lock.lock();
    }

    void poll()
    {
        auto& watch = state();
        std::unique_lock lock(watch.mutex);
        for (;;) {
            watch.wake.wait(lock, [&watch] -> bool { return !watch.watched.empty(); });
            watch.wake.wait_for(lock, POLL_INTERVAL);
            pollOnce(lock);
        }
    }

    /// @brief Watches the files of `paths` the game reads loose, for the target. The number it watches.
    auto watchFiles(const Target& target,
                    const std::vector<std::string>& paths) -> std::size_t
    {
        // The files are read outside the lock.
        std::vector<std::pair<std::string, Stamp>> loose;
        for (const auto& path : paths) {
            auto normalized = Paths::normalize(path);
            const auto stamp = stampOf(dataFolder() / normalized);
            if (stamp.exists && Paths::readsLooseFile(normalized)) {
                loose.emplace_back(std::move(normalized), stamp);
            }
        }
        if (loose.empty()) {
            Logger::debug("{} is not watched: the game reads none of its {} meshes from a loose file", describe(target),
                          paths.size());
            return 0;
        }

        auto& watch = state();
        const std::scoped_lock lock(watch.mutex);
        for (auto& [path, stamp] : loose) {
            auto& watched = watch.watched.try_emplace(path, Watched {.file = dataFolder() / path, .reloaded = stamp})
                                .first->second;
            if (std::ranges::find(watched.targets, target) == watched.targets.end()) {
                watched.targets.push_back(target);
            }
            Logger::info("Watching {} for {}", watched.file.string(), describe(target));
        }
        if (!std::exchange(watch.isPolling, true)) {
            std::thread(poll).detach();
        }
        watch.wake.notify_one();
        return loose.size();
    }

}

auto describe(const Target& target) -> std::string
{
    switch (target.kind) {
    case Target::Kind::REFERENCE:
        return std::format("the reference {:08X}", target.formID);
    case Target::Kind::BASE:
        return std::format("the base {:08X}", target.formID);
    case Target::Kind::MESH:
        break;
    }
    return target.path;
}

auto refusal(std::string_view path) -> std::string
{
    const auto normalized = Paths::normalize(path);
    if (normalized.empty()) {
        return "it is no path";
    }
    const bool isLoose = stampOf(dataFolder() / normalized).exists;
    const auto source = Paths::sourceOf(normalized);
    switch (source.kind) {
    case Paths::Source::Kind::LOOSE:
        return isLoose ? std::string() : "no loose file is at it";
    case Paths::Source::Kind::ARCHIVE:
        return isLoose ? "the game reads it from an archive, which outranks a loose file the game did not have at startup"
                       : "it is only in an archive, not a loose file";
    case Paths::Source::Kind::PLUGIN:
        return std::format("the game reads it from a stream {} registered{}",
                           source.module.empty() ? "a plugin" : source.module, isLoose ? ", not the loose file" : "");
    case Paths::Source::Kind::NONE:
        break;
    }
    return "no file is at it";
}

auto watchMesh(std::string_view path) -> std::size_t
{
    auto normalized = Paths::normalize(path);
    if (normalized.empty()) {
        return 0;
    }
    return watchFiles({.kind = Target::Kind::MESH, .path = normalized}, {normalized});
}

auto watchReference(std::uint32_t formID) -> std::size_t
{
    return watchFiles({.kind = Target::Kind::REFERENCE, .formID = formID}, Reload::referencePaths(formID));
}

auto watchBase(std::uint32_t formID) -> std::size_t
{
    return watchFiles({.kind = Target::Kind::BASE, .formID = formID}, Reload::basePaths(formID));
}

auto unwatch(const Target& target) -> bool
{
    auto normalized = target;
    if (normalized.kind == Target::Kind::MESH) {
        normalized.path = Paths::normalize(target.path);
    }
    auto& watch = state();
    const std::scoped_lock lock(watch.mutex);
    bool isWatched = false;
    std::erase_if(watch.watched, [&](auto& entry) -> bool {
        isWatched = std::erase(entry.second.targets, normalized) != 0U || isWatched;
        return entry.second.targets.empty();
    });
    if (isWatched) {
        Logger::info("No longer watching for {}", describe(normalized));
    }
    return isWatched;
}

auto unwatchAll() -> std::size_t
{
    auto& watch = state();
    const std::scoped_lock lock(watch.mutex);
    std::vector<Target> targets;
    for (const auto& [path, watched] : watch.watched) {
        for (const auto& target : watched.targets) {
            if (std::ranges::find(targets, target) == targets.end()) {
                targets.push_back(target);
            }
        }
    }
    watch.watched.clear();
    Logger::info("No longer watching anything: {} watches stopped", targets.size());
    return targets.size();
}

}
