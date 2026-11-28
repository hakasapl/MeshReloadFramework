#include "PCH.h"

#include "Console.h"

#include "MeshReloadFramework.h"
#include "Paths.h"
#include "Reload.h"
#include "Watch.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace MRF::Console {

namespace {

    using Watch::Target;

    constexpr std::string_view COMMAND = "mrf";
    constexpr std::string_view CALLBACK_NAME = "ExecuteCommand";
    constexpr std::string_view USAGE
        = "mrf reload <target>: reloads it. mrf watch <target>: reloads it each time a loose file of its meshes "
          "changes; mrf unwatch <target> stops, mrf unwatchall stops every watch. <target> is a mesh path (everything "
          "that shows it), a reference's form ID (that reference) or a base's form ID (what comes from it); without "
          "one, the selected reference. Quote a path with spaces.";

    // Main thread: the command runs in a task, and the done callbacks run there too.
    // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
    std::vector<Target> s_pending; // Reloads the command asked for, printed once done.
    std::vector<Target> s_watched; // Watches the command made: the watcher's reloads are printed too.
    RE::FxDelegateHandler::CallbackFn* s_original = nullptr;
    // The console menu lives for the session (kAlwaysOpen), and its delegate with it: the callback is wrapped once per
    // delegate. Wrapping it again whenever the slot holds another function would put mrf over a plugin that wrapped it
    // after mrf (PGLite's console commands do), and the two would call each other for every line.
    const RE::FxDelegate* s_wrappedDelegate = nullptr;
    // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

    /// @brief To the console, and to the log, which keeps what the console's display drains.
    void print(const std::string& text)
    {
        Logger::info("Console: {}", text);
        if (auto* const log = RE::ConsoleLog::GetSingleton()) {
            log->Print("%s", text.c_str()); // NOLINT(cppcoreguidelines-pro-type-vararg)
        }
    }

    auto isSame(std::string_view left,
                std::string_view right) -> bool
    {
        return std::ranges::equal(left, right, [](char a, char b) -> bool {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        });
    }

    /// @brief The words of a line; a quoted one keeps its spaces.
    auto wordsOf(std::string_view line) -> std::vector<std::string>
    {
        const auto isSpace = [](char c) -> bool { return std::isspace(static_cast<unsigned char>(c)) != 0; };
        std::vector<std::string> words;
        std::size_t at = 0;
        while (at < line.size()) {
            if (isSpace(line[at])) {
                at++;
                continue;
            }
            if (line[at] == '"') {
                const auto end = std::min(line.find('"', at + 1), line.size());
                words.emplace_back(line.substr(at + 1, end - at - 1));
                at = end + 1;
                continue;
            }
            const auto rest = line.substr(at);
            const auto length = static_cast<std::size_t>(std::ranges::find_if(rest, isSpace) - rest.begin());
            words.emplace_back(rest.substr(0, length));
            at += length;
        }
        return words;
    }

    /// @brief A form ID as the console prints one: up to eight hex digits, 0x or not.
    auto formIDOf(std::string_view word) -> std::optional<std::uint32_t>
    {
        if (word.starts_with("0x") || word.starts_with("0X")) {
            word.remove_prefix(2);
        }
        if (word.empty() || word.size() > 8 || !std::ranges::all_of(word, [](char c) -> bool {
                return std::isxdigit(static_cast<unsigned char>(c)) != 0;
            })) {
            return std::nullopt;
        }
        std::uint32_t formID = 0;
        const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), formID, 16);
        return error == std::errc() ? std::optional(formID) : std::nullopt;
    }

    /// @brief What a word names: a reference's or a base's form ID, else a mesh path. None (and says so) for a form ID
    /// no form has.
    auto targetOf(std::string_view word) -> std::optional<Target>
    {
        if (const auto formID = formIDOf(word)) {
            const auto* const form = RE::TESForm::LookupByID(*formID);
            if (form == nullptr) {
                print(std::format("mrf: no form has the ID {:08X}", *formID));
                return std::nullopt;
            }
            return Target {.kind = form->As<RE::TESObjectREFR>() != nullptr ? Target::Kind::REFERENCE : Target::Kind::BASE,
                           .formID = *formID};
        }
        return Target {.path = Paths::normalize(word)};
    }

    auto selectedTarget(const RE::TESObjectREFR* selected) -> std::optional<Target>
    {
        if (selected == nullptr) {
            print(std::format("mrf: no reference is selected. {}", USAGE));
            return std::nullopt;
        }
        return Target {.kind = Target::Kind::REFERENCE, .formID = selected->GetFormID()};
    }

    void reloadTarget(const Target& target)
    {
        if (target.kind == Target::Kind::MESH && !Paths::exists(target.path)) {
            print(std::format("mrf: no file is at {}, loose or in an archive: nothing to reload", target.path));
            return;
        }
        bool isQueued = false;
        switch (target.kind) {
        case Target::Kind::MESH:
            isQueued = Reload::requestMesh(target.path);
            break;
        case Target::Kind::REFERENCE:
            isQueued = Reload::requestReference(target.formID);
            break;
        case Target::Kind::BASE:
            isQueued = Reload::requestBase(target.formID);
            break;
        }
        if (!isQueued) {
            print("mrf: nothing is reloaded before the game's data loaded");
            return;
        }
        print(std::format("mrf: reloading {}", Watch::describe(target)));
        if (std::ranges::find(s_pending, target) == s_pending.end()) {
            s_pending.push_back(target);
        }
    }

    /// @brief Why a watch was refused, path by path: no file, an archive's, or a plugin's stream and whose.
    auto refusalOf(const Target& target) -> std::string
    {
        if (target.kind == Target::Kind::MESH) {
            return std::format("mrf: watching {} is unsupported: {}", target.path, Watch::refusal(target.path));
        }
        const auto paths = target.kind == Target::Kind::REFERENCE ? Reload::referencePaths(target.formID)
                                                                  : Reload::basePaths(target.formID);
        if (paths.empty()) {
            return std::format("mrf: watching {} is unsupported: it shows no mesh a reload covers (no 3D, or "
                               "disabled)",
                               Watch::describe(target));
        }
        constexpr std::size_t LISTED = 4;
        std::string reasons;
        std::size_t listed = 0;
        for (const auto& path : paths) {
            const auto reason = Watch::refusal(path);
            if (reason.empty()) {
                continue;
            }
            if (listed == LISTED) {
                reasons += std::format("; and {} more", paths.size() - LISTED);
                break;
            }
            reasons += std::format("{}{}: {}", listed == 0 ? "" : "; ", path, reason);
            listed++;
        }
        return std::format("mrf: watching {} is unsupported, as the game reads none of its meshes from a loose file: {}",
                           Watch::describe(target), reasons);
    }

    void watchTarget(const Target& target)
    {
        std::size_t files = 0;
        switch (target.kind) {
        case Target::Kind::MESH:
            files = Watch::watchMesh(target.path);
            break;
        case Target::Kind::REFERENCE:
            files = Watch::watchReference(target.formID);
            break;
        case Target::Kind::BASE:
            files = Watch::watchBase(target.formID);
            break;
        }
        if (files == 0) {
            print(refusalOf(target));
            return;
        }
        if (std::ranges::find(s_watched, target) == s_watched.end()) {
            s_watched.push_back(target);
        }
        if (target.kind != Target::Kind::MESH) {
            print(std::format("mrf: watching {} through {} of its meshes", Watch::describe(target), files));
            return;
        }
        const auto source = Paths::sourceOf(target.path);
        print(source.kind == Paths::Source::Kind::PLUGIN
                  ? std::format("mrf: watching {} through the stream {} registered, which watches what it is made "
                                "of; mrf unwatch {} stops",
                                target.path, source.module.empty() ? std::string("a plugin") : source.module,
                                target.path)
                  : std::format("mrf: watching Data\\{}; mrf unwatch {} stops", target.path, target.path));
    }

    void unwatchTarget(const Target& target)
    {
        std::erase(s_watched, target);
        print(Watch::unwatch(target) ? std::format("mrf: no longer watching {}", Watch::describe(target))
                                     : std::format("mrf: {} was not watched", Watch::describe(target)));
    }

    void run(const std::vector<std::string>& words,
             const RE::TESObjectREFR* selected)
    {
        const auto& verb = words.size() > 1 ? words[1] : std::string();
        if (words.size() == 2 && isSame(verb, "unwatchall")) {
            s_watched.clear();
            const auto stopped = Watch::unwatchAll();
            print(std::format("mrf: no longer watching anything ({} watch{} stopped)", stopped, stopped == 1 ? "" : "es"));
            return;
        }
        const bool isVerb = isSame(verb, "reload") || isSame(verb, "watch") || isSame(verb, "unwatch");
        if (!isVerb || words.size() > 3) {
            print(std::string(USAGE));
            return;
        }
        const auto target = words.size() == 3 ? targetOf(words[2]) : selectedTarget(selected);
        if (!target) {
            return;
        }
        if (isSame(verb, "reload")) {
            reloadTarget(*target);
        } else if (isSame(verb, "watch")) {
            watchTarget(*target);
        } else {
            unwatchTarget(*target);
        }
    }

    /// @brief The console menu's callback, wrapped: an mrf line runs on the main thread, any other goes on.
    void executeCommand(const RE::FxDelegateArgs& params)
    {
        const char* const line = params.GetArgCount() != 0U && params[0].IsString() ? params[0].GetString() : nullptr;
        auto words = line != nullptr ? wordsOf(line) : std::vector<std::string>();
        if (words.empty() || !isSame(words.front(), COMMAND)) {
            if (s_original != nullptr) {
                s_original(params);
            }
            return;
        }
        // The game's callback reads the selected reference here too.
        SKSE::GetTaskInterface()->AddTask(
            [words = std::move(words), selected = RE::Console::GetSelectedRef()] -> void { run(words, selected.get()); });
    }

    void wrapCallback()
    {
        auto* const ui = RE::UI::GetSingleton();
        const auto menu = ui != nullptr ? ui->GetMenu(RE::Console::MENU_NAME) : nullptr;
        if (!menu || !menu->fxDelegate || menu->fxDelegate.get() == s_wrappedDelegate) {
            return;
        }
        for (auto& entry : menu->fxDelegate->callbacks) {
            if (std::string_view(entry.first.c_str()) != CALLBACK_NAME) {
                continue;
            }
            auto& callback = entry.second.callback;
            if (callback != &executeCommand) {
                s_original = callback;
                callback = &executeCommand;
                Logger::debug("The console's {} callback goes through mrf", CALLBACK_NAME);
            }
            s_wrappedDelegate = menu->fxDelegate.get();
            return;
        }
        Logger::warn("The console menu has no {} callback: the mrf command is not available", CALLBACK_NAME);
    }

    class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    public:
        auto ProcessEvent(const RE::MenuOpenCloseEvent* event,
                          RE::BSTEventSource<RE::MenuOpenCloseEvent>* /*source*/) -> RE::BSEventNotifyControl override
        {
            if (event != nullptr && event->opening && event->menuName == RE::Console::MENU_NAME) {
                wrapCallback();
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    /// @brief Whether the done report has the target.
    auto isReported(const MRF_ReloadDone& done,
                    const Target& target) -> bool
    {
        switch (target.kind) {
        case Target::Kind::MESH:
            return std::ranges::any_of(std::span(done.paths, done.pathCount),
                                       [&target](const char* path) -> bool { return target.path == path; });
        case Target::Kind::REFERENCE:
            return std::ranges::contains(std::span(done.references, done.referenceCount), target.formID);
        case Target::Kind::BASE:
            return std::ranges::contains(std::span(done.bases, done.baseCount), target.formID);
        }
        return false;
    }

    void printDone(const MRF_ReloadDone& done,
                   void* /*context*/)
    {
        std::vector<Target> printed;
        std::erase_if(s_pending, [&](const Target& target) -> bool {
            if (!isReported(done, target)) {
                return false;
            }
            print(std::format("mrf: reloaded {}", Watch::describe(target)));
            printed.push_back(target);
            return true;
        });
        for (const auto& target : s_watched) {
            if (isReported(done, target) && std::ranges::find(printed, target) == printed.end()) {
                print(std::format("mrf: reloaded {} after its file changed", Watch::describe(target)));
            }
        }
    }

}

void install()
{
    static MenuSink sink;
    if (auto* const ui = RE::UI::GetSingleton()) {
        ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
    }
    wrapCallback();
    std::ignore = Reload::addDoneCallback(printDone, nullptr);
}

}
