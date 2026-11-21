#include "PCH.h"

#include "Papyrus.h"

#include "MeshReloadFramework.h"
#include "Paths.h"
#include "Reload.h"
#include "Watch.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace MRF::Papyrus {

namespace {

    // A literal: the VM reads the class and function names as C strings.
    constexpr std::string_view SCRIPT = "MeshReloadFramework";

    auto reloadMesh(RE::StaticFunctionTag* /*tag*/,
                    std::string_view path) -> bool
    {
        return Reload::requestMesh(path);
    }

    auto reloadReference(RE::StaticFunctionTag* /*tag*/,
                         RE::TESObjectREFR* reference) -> bool
    {
        return reference != nullptr && Reload::requestReference(reference->GetFormID());
    }

    auto reloadBase(RE::StaticFunctionTag* /*tag*/,
                    RE::TESForm* base) -> bool
    {
        return base != nullptr && Reload::requestBase(base->GetFormID());
    }

    auto watchMesh(RE::StaticFunctionTag* /*tag*/,
                   std::string_view path) -> bool
    {
        return Watch::watchMesh(path) != 0U;
    }

    auto unwatchMesh(RE::StaticFunctionTag* /*tag*/,
                     std::string_view path) -> bool
    {
        return Watch::unwatch({.path = std::string(path)});
    }

    auto watchReference(RE::StaticFunctionTag* /*tag*/,
                        RE::TESObjectREFR* reference) -> bool
    {
        return reference != nullptr && Watch::watchReference(reference->GetFormID()) != 0U;
    }

    auto unwatchReference(RE::StaticFunctionTag* /*tag*/,
                          RE::TESObjectREFR* reference) -> bool
    {
        return reference != nullptr
            && Watch::unwatch({.kind = Watch::Target::Kind::REFERENCE, .formID = reference->GetFormID()});
    }

    auto watchBase(RE::StaticFunctionTag* /*tag*/,
                   RE::TESForm* base) -> bool
    {
        return base != nullptr && Watch::watchBase(base->GetFormID()) != 0U;
    }

    auto unwatchBase(RE::StaticFunctionTag* /*tag*/,
                     RE::TESForm* base) -> bool
    {
        return base != nullptr && Watch::unwatch({.kind = Watch::Target::Kind::BASE, .formID = base->GetFormID()});
    }

    /// @brief The done report as SKSE mod events, one per request: scripts take them with RegisterForModEvent.
    void sendModEvents(const MRF_ReloadDone& done,
                       void* /*context*/)
    {
        auto* const source = SKSE::GetModCallbackEventSource();
        if (source == nullptr) {
            return;
        }
        const auto send = [source](const char* name, const char* text, RE::TESForm* sender) -> void {
            SKSE::ModCallbackEvent event {.eventName = name, .strArg = text, .numArg = 0.0F, .sender = sender};
            source->SendEvent(&event);
        };
        for (const char* const path : std::span(done.paths, done.pathCount)) {
            send("MRF_MeshReloaded", path, nullptr);
        }
        for (const auto formID : std::span(done.references, done.referenceCount)) {
            send("MRF_ReferenceReloaded", "", RE::TESForm::LookupByID(formID));
        }
        for (const auto formID : std::span(done.bases, done.baseCount)) {
            send("MRF_BaseReloaded", "", RE::TESForm::LookupByID(formID));
        }
    }

    /// @brief A filter spelled as the reported paths are: lowercase, backslashes.
    auto asReported(std::string_view text) -> std::string
    {
        std::string spelled(text);
        std::ranges::replace(spelled, '/', '\\');
        std::ranges::transform(spelled, spelled.begin(), [](char c) -> char {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        });
        return spelled;
    }

    auto getLoadedModels(RE::StaticFunctionTag* /*tag*/,
                         std::string_view filter) -> std::vector<std::string>
    {
        struct Context {
            std::string filter;
            std::vector<std::string> paths;
        } context {.filter = asReported(filter)};

        Reload::forEachLoadedModel(
            [](const MRF_LoadedModel& model, void* raw) -> void {
                auto& found = *static_cast<Context*>(raw);
                const std::string_view path = model.path;
                if (path.contains(found.filter)) {
                    found.paths.emplace_back(path);
                }
            },
            &context);

        std::ranges::sort(context.paths);
        const auto duplicates = std::ranges::unique(context.paths);
        context.paths.erase(duplicates.begin(), duplicates.end());
        return context.paths;
    }

    auto getLoadedModelForms(RE::StaticFunctionTag* /*tag*/,
                             std::string_view path) -> std::vector<RE::TESForm*>
    {
        struct Context {
            std::string path;
            std::vector<RE::TESForm*> forms;
        } context {.path = Paths::normalize(path)};
        if (context.path.empty()) {
            return {};
        }

        Reload::forEachLoadedModel(
            [](const MRF_LoadedModel& model, void* raw) -> void {
                auto& found = *static_cast<Context*>(raw);
                if (model.formID == 0 || found.path != model.path) {
                    return;
                }
                auto* const form = RE::TESForm::LookupByID(model.formID);
                if (form != nullptr && std::ranges::find(found.forms, form) == found.forms.end()) {
                    found.forms.push_back(form);
                }
            },
            &context);
        return context.forms;
    }

}

auto registerFunctions(RE::BSScript::IVirtualMachine* vm) -> bool
{
    if (vm == nullptr) {
        return false;
    }

    // Thread-safe: they queue a request or change the watches, so a script does not wait a frame for them.
    vm->RegisterFunction("MRF_ReloadMesh", SCRIPT, reloadMesh, true);
    vm->RegisterFunction("MRF_ReloadReference", SCRIPT, reloadReference, true);
    vm->RegisterFunction("MRF_ReloadBase", SCRIPT, reloadBase, true);
    vm->RegisterFunction("MRF_WatchMesh", SCRIPT, watchMesh, true);
    vm->RegisterFunction("MRF_UnwatchMesh", SCRIPT, unwatchMesh, true);
    vm->RegisterFunction("MRF_UnwatchReference", SCRIPT, unwatchReference, true);
    vm->RegisterFunction("MRF_UnwatchBase", SCRIPT, unwatchBase, true);
    // Main thread: they walk what the game shows.
    vm->RegisterFunction("MRF_WatchReference", SCRIPT, watchReference);
    vm->RegisterFunction("MRF_WatchBase", SCRIPT, watchBase);
    vm->RegisterFunction("MRF_GetLoadedModels", SCRIPT, getLoadedModels);
    vm->RegisterFunction("MRF_GetLoadedModelForms", SCRIPT, getLoadedModelForms);
    Logger::info("Registered the {} Papyrus functions", SCRIPT);
    return true;
}

void sendDoneEvents()
{
    std::ignore = Reload::addDoneCallback(sendModEvents, nullptr);
}

}
