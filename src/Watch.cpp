#include "PCH.h"

#include "Watch.h"

#include "Paths.h"
#include "Reload.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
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

    /// @brief A plugin that serves paths with streams of its own and watches what they are made of.
    struct Provider {
        MRF_WatchProviderWatchFn watch = nullptr;
        MRF_WatchProviderUnwatchFn unwatch = nullptr;
        void* context = nullptr;
        /// @brief The base of the module `watch` is in, which the classes of its streams are in too.
        std::uintptr_t module = 0;
    };

    /// @brief A path something watches to reload: its loose file, polled, or a provider's stream, which it reports.
    struct Watched {
        /// @brief The loose file; empty for a provider's stream.
        std::filesystem::path file;
        /// @brief The file when it was last reloaded for, or when the first watch of it began.
        Stamp reloaded;
        /// @brief A change the last poll saw: reloaded for once the next poll sees the file the same.
        std::optional<Stamp> change;
        /// @brief What its change reloads.
        std::vector<Target> targets;
        /// @brief The module of the provider whose stream the game reads the path from; 0 for a loose file.
        std::uintptr_t provider = 0;
    };

    struct Listener {
        MRF_FileChangedFn callback = nullptr;
        void* context = nullptr;

        auto operator==(const Listener&) const -> bool = default;
    };

    /// @brief A file someone listens to (MRF_WatchFile).
    struct Listened {
        std::filesystem::path file;
        Stamp seen;
        std::optional<Stamp> change;
        std::vector<Listener> listeners;
    };

    struct State {
        std::mutex mutex;
        std::condition_variable wake;
        std::unordered_map<std::string, Watched> watched;
        std::unordered_map<std::string, Listened> listened;
        std::vector<Provider> providers;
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

    /// @brief A path relative to Data, of any folder: lowercase, backslashes, without a leading "Data\".
    auto normalizeDataPath(std::string_view path) -> std::string
    {
        std::string spelled(path);
        std::ranges::replace(spelled, '/', '\\');
        std::ranges::transform(spelled, spelled.begin(), [](char c) -> char {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        });
        while (spelled.starts_with('\\') || spelled.starts_with(".\\")) {
            spelled.erase(0, spelled.starts_with('\\') ? 1 : 2);
        }
        if (spelled.starts_with("data\\")) {
            spelled.erase(0, 5);
        }
        return spelled;
    }

    /// @brief The provider of a module, under the lock.
    auto providerIn(const State& watch,
                    std::uintptr_t module) -> std::optional<Provider>
    {
        const auto found = std::ranges::find(watch.providers, module, &Provider::module);
        return module != 0 && found != watch.providers.end() ? std::optional(*found) : std::nullopt;
    }

    auto providerOf(std::uintptr_t module) -> std::optional<Provider>
    {
        auto& watch = state();
        const std::scoped_lock lock(watch.mutex);
        return providerIn(watch, module);
    }

    void request(const std::vector<std::pair<std::string, Target>>& reloads,
                 std::string_view why)
    {
        for (const auto& [path, target] : reloads) {
            Logger::info("{} {}: reloading {}", path, why, describe(target));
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
    }

    /// @brief Adds the targets of a changed path to the reloads, each once.
    void addReloads(std::vector<std::pair<std::string, Target>>& reloads,
                    const std::string& path,
                    const Watched& watched)
    {
        for (const auto& target : watched.targets) {
            const auto isRequested = [&target](const auto& reload) -> bool { return reload.second == target; };
            if (std::ranges::none_of(reloads, isRequested)) {
                reloads.emplace_back(path, target);
            }
        }
    }

    /// @brief Whether a change held: the stamp is new and the last poll saw it already. Updates what was seen.
    auto isSettled(const Stamp& stamp,
                   Stamp& seen,
                   std::optional<Stamp>& change) -> bool
    {
        if (stamp == seen) {
            change.reset();
            return false;
        }
        if (change == stamp) {
            seen = stamp;
            change.reset();
            return true;
        }
        change = stamp;
        return false;
    }

    /// @brief Reads the polled files outside the lock, requests the reloads of those whose change held for a poll and
    /// calls their listeners.
    void pollOnce(std::unique_lock<std::mutex>& lock)
    {
        auto& watch = state();
        std::vector<std::pair<std::string, std::filesystem::path>> watchedFiles;
        std::vector<std::pair<std::string, std::filesystem::path>> listenedFiles;
        for (const auto& [path, watched] : watch.watched) {
            if (watched.provider == 0) {
                watchedFiles.emplace_back(path, watched.file);
            }
        }
        for (const auto& [path, listened] : watch.listened) {
            listenedFiles.emplace_back(path, listened.file);
        }

        lock.unlock();
        const auto stampAll = [](std::vector<std::pair<std::string, std::filesystem::path>>& files) {
            std::vector<std::pair<std::string, Stamp>> stamps;
            stamps.reserve(files.size());
            for (auto& [path, file] : files) {
                stamps.emplace_back(std::move(path), stampOf(file));
            }
            return stamps;
        };
        const auto watchedStamps = stampAll(watchedFiles);
        const auto listenedStamps = stampAll(listenedFiles);
        lock.lock();

        std::vector<std::pair<std::string, Target>> reloads;
        for (const auto& [path, stamp] : watchedStamps) {
            const auto found = watch.watched.find(path);
            if (found != watch.watched.end() && found->second.provider == 0
                && isSettled(stamp, found->second.reloaded, found->second.change)) {
                addReloads(reloads, path, found->second);
            }
        }
        std::vector<std::pair<std::string, Listener>> calls;
        for (const auto& [path, stamp] : listenedStamps) {
            const auto found = watch.listened.find(path);
            if (found != watch.listened.end() && isSettled(stamp, found->second.seen, found->second.change)) {
                for (const auto& listener : found->second.listeners) {
                    calls.emplace_back(path, listener);
                }
            }
        }

        lock.unlock();
        request(reloads, "changed on disk");
        for (const auto& [path, listener] : calls) {
            try {
                listener.callback(path.c_str(), listener.context);
            } catch (const std::exception& e) {
                Logger::error("A file change callback for {} threw: {}", path, e.what());
            } catch (...) {
                Logger::error("A file change callback for {} threw", path);
            }
        }
        lock.lock();
    }

    void poll()
    {
        auto& watch = state();
        std::unique_lock lock(watch.mutex);
        for (;;) {
            watch.wake.wait(lock, [&watch] -> bool { return !watch.watched.empty() || !watch.listened.empty(); });
            watch.wake.wait_for(lock, POLL_INTERVAL);
            pollOnce(lock);
        }
    }

    /// @brief Under the lock: starts the polling thread, or wakes it for what was just added.
    void startPolling(State& watch)
    {
        if (!std::exchange(watch.isPolling, true)) {
            std::thread(poll).detach();
        }
        watch.wake.notify_one();
    }

    /// @brief Watches the paths of `paths` the game reads loose (polling the file) or from a provider's stream (when the
    /// provider takes the watch), for the target. The number it watches.
    auto watchFiles(const Target& target,
                    const std::vector<std::string>& paths) -> std::size_t
    {
        struct Found {
            std::string path;
            Stamp stamp;
            std::uintptr_t provider = 0;
        };

        // The files are read, and the providers asked, outside the lock: a provider can call back into MRF.
        std::vector<Found> found;
        for (const auto& path : paths) {
            auto normalized = Paths::normalize(path);
            const auto source = Paths::sourceOf(normalized);
            if (source.kind == Paths::Source::Kind::LOOSE) {
                if (const auto stamp = stampOf(dataFolder() / normalized); stamp.exists) {
                    found.push_back({.path = std::move(normalized), .stamp = stamp});
                }
            } else if (source.kind == Paths::Source::Kind::PLUGIN) {
                const auto provider = providerOf(source.moduleBase);
                if (provider && provider->watch(normalized.c_str(), provider->context)) {
                    found.push_back({.path = std::move(normalized), .provider = provider->module});
                }
            }
        }
        if (found.empty()) {
            Logger::debug("{} is not watched: the game reads none of its {} meshes from a loose file or a provider's "
                          "stream",
                          describe(target), paths.size());
            return 0;
        }

        auto& watch = state();
        const std::scoped_lock lock(watch.mutex);
        for (auto& [path, stamp, provider] : found) {
            auto& watched = watch.watched
                                .try_emplace(path,
                                             Watched {
                                                 .file = provider == 0 ? dataFolder() / path : std::filesystem::path(),
                                                 .reloaded = stamp,
                                                 .provider = provider,
                                             })
                                .first->second;
            if (std::ranges::find(watched.targets, target) == watched.targets.end()) {
                watched.targets.push_back(target);
            }
            Logger::info("Watching {} for {}", provider == 0 ? watched.file.string() : path + " through its stream",
                         describe(target));
        }
        startPolling(watch);
        return found.size();
    }

    /// @brief Tells the providers of the paths that no watch is left for them, outside the lock.
    void releaseProvided(const std::vector<std::pair<std::string, Provider>>& released)
    {
        for (const auto& [path, provider] : released) {
            if (provider.unwatch != nullptr) {
                provider.unwatch(path.c_str(), provider.context);
            }
        }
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
    case Paths::Source::Kind::PLUGIN: {
        const auto plugin = source.module.empty() ? std::string("a plugin") : source.module;
        return providerOf(source.moduleBase)
            ? std::format("the game reads it from a stream {} registered, which declined to watch it", plugin)
            : std::format("the game reads it from a stream {} registered{}, and {} does not take watches", plugin,
                          isLoose ? ", not the loose file" : "", plugin);
    }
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
    std::vector<std::pair<std::string, Provider>> released;
    bool isWatched = false;
    {
        const std::scoped_lock lock(watch.mutex);
        std::erase_if(watch.watched, [&](auto& entry) -> bool {
            isWatched = std::erase(entry.second.targets, normalized) != 0U || isWatched;
            if (!entry.second.targets.empty()) {
                return false;
            }
            if (const auto provider = providerIn(watch, entry.second.provider)) {
                released.emplace_back(entry.first, *provider);
            }
            return true;
        });
    }
    releaseProvided(released);
    if (isWatched) {
        Logger::info("No longer watching for {}", describe(normalized));
    }
    return isWatched;
}

auto unwatchAll() -> std::size_t
{
    auto& watch = state();
    std::vector<Target> targets;
    std::vector<std::pair<std::string, Provider>> released;
    {
        const std::scoped_lock lock(watch.mutex);
        for (const auto& [path, watched] : watch.watched) {
            for (const auto& target : watched.targets) {
                if (std::ranges::find(targets, target) == targets.end()) {
                    targets.push_back(target);
                }
            }
            if (const auto provider = providerIn(watch, watched.provider)) {
                released.emplace_back(path, *provider);
            }
        }
        watch.watched.clear();
    }
    releaseProvided(released);
    Logger::info("No longer watching anything: {} watches stopped", targets.size());
    return targets.size();
}

auto addProvider(MRF_WatchProviderWatchFn watch,
                 MRF_WatchProviderUnwatchFn unwatch,
                 void* context) -> bool
{
    if (watch == nullptr) {
        return false;
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the module a function is in.
    const auto module = Paths::moduleBaseOf(reinterpret_cast<const void*>(watch));
    auto& all = state();
    const std::scoped_lock lock(all.mutex);
    if (module == 0 || providerIn(all, module)) {
        return false;
    }
    all.providers.push_back({.watch = watch, .unwatch = unwatch, .context = context, .module = module});
    Logger::info("A watch provider registered from the module at {:#x}", module);
    return true;
}

auto removeProvider(MRF_WatchProviderWatchFn watch,
                    void* context) -> bool
{
    auto& all = state();
    const std::scoped_lock lock(all.mutex);
    const auto found = std::ranges::find_if(all.providers, [&](const Provider& provider) -> bool {
        return provider.watch == watch && provider.context == context;
    });
    if (found == all.providers.end()) {
        return false;
    }
    const auto module = found->module;
    all.providers.erase(found);
    const auto ended
        = std::erase_if(all.watched, [module](const auto& entry) -> bool { return entry.second.provider == module; });
    Logger::info("A watch provider unregistered; {} of the watches it took ended", ended);
    return true;
}

auto notifyChanged(std::string_view path) -> bool
{
    const auto normalized = Paths::normalize(path);
    auto& watch = state();
    std::vector<std::pair<std::string, Target>> reloads;
    {
        const std::scoped_lock lock(watch.mutex);
        const auto found = watch.watched.find(normalized);
        if (found == watch.watched.end()) {
            return false;
        }
        addReloads(reloads, normalized, found->second);
    }
    request(reloads, "has a new stream");
    return true;
}

auto listen(std::string_view path,
            MRF_FileChangedFn callback,
            void* context) -> bool
{
    auto normalized = normalizeDataPath(path);
    if (callback == nullptr || normalized.empty()) {
        return false;
    }
    auto file = dataFolder() / normalized;
    const auto stamp = stampOf(file);
    auto& watch = state();
    const std::scoped_lock lock(watch.mutex);
    auto& listened = watch.listened.try_emplace(std::move(normalized), Listened {.file = std::move(file), .seen = stamp})
                         .first->second;
    const Listener listener {.callback = callback, .context = context};
    if (std::ranges::find(listened.listeners, listener) == listened.listeners.end()) {
        listened.listeners.push_back(listener);
    }
    startPolling(watch);
    return true;
}

auto unlisten(std::string_view path,
              MRF_FileChangedFn callback,
              void* context) -> bool
{
    const auto normalized = normalizeDataPath(path);
    auto& watch = state();
    const std::scoped_lock lock(watch.mutex);
    const auto found = watch.listened.find(normalized);
    if (found == watch.listened.end()
        || std::erase(found->second.listeners, Listener {.callback = callback, .context = context}) == 0U) {
        return false;
    }
    if (found->second.listeners.empty()) {
        watch.listened.erase(found);
    }
    return true;
}

}
