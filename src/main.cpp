#include "PCH.h"

#include "Console.h"
#include "Frame.h"
#include "MeshReloadFramework.h"
#include "Papyrus.h"
#include "Reload.h"
#include "Watch.h"

#include <spdlog/sinks/basic_file_sink.h>

#include <memory>
#include <string>

namespace {

void setupLog()
{
    const auto folder = SKSE::log::log_directory();
    if (!folder) {
        SKSE::stl::report_and_fail("SKSE's log directory is unavailable");
    }

    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*folder / PLUGIN_NAME ".log").string(), true);
    spdlog::set_default_logger(std::make_shared<spdlog::logger>("log", std::move(sink)));
    spdlog::set_level(spdlog::level::info);
    spdlog::flush_on(spdlog::level::info);
}

void onMessage(SKSE::MessagingInterface::Message* message) // NOLINT(misc-const-correctness): SKSE's listener type.
{
    if (message == nullptr) {
        return;
    }
    if (message->type == SKSE::MessagingInterface::kDataLoaded) {
        MRF::Reload::registerEvents();
        MRF::Console::install();
    } else if (message->type == SKSE::MessagingInterface::kPreLoadGame
               || message->type == SKSE::MessagingInterface::kNewGame) {
        MRF::Reload::forgetStale();
    }
}

}

// The exports' C names are the ABI (MeshReloadFramework.h).
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {

__declspec(dllexport) auto MRF_ReloadMesh(const char* path) -> bool
{
    return (path != nullptr) && MRF::Reload::requestMesh(path);
}

__declspec(dllexport) auto MRF_ReloadReference(std::uint32_t refFormID) -> bool
{
    return MRF::Reload::requestReference(refFormID);
}

__declspec(dllexport) auto MRF_ReloadBase(std::uint32_t baseFormID) -> bool
{
    return MRF::Reload::requestBase(baseFormID);
}

__declspec(dllexport) void MRF_ForEachLoadedModel(void (*callback)(const MRF_LoadedModel& model,
                                                                   void* context),
                                                  void* context)
{
    if (callback != nullptr) {
        MRF::Reload::forEachLoadedModel(callback, context);
    }
}

__declspec(dllexport) auto MRF_RegisterReloadDoneCallback(MRF_ReloadDoneCallback callback,
                                                          void* context) -> bool
{
    return MRF::Reload::addDoneCallback(callback, context);
}

__declspec(dllexport) auto MRF_UnregisterReloadDoneCallback(MRF_ReloadDoneCallback callback,
                                                            void* context) -> bool
{
    return MRF::Reload::removeDoneCallback(callback, context);
}

__declspec(dllexport) auto MRF_WatchMesh(const char* path) -> bool
{
    return (path != nullptr) && MRF::Watch::watchMesh(path) != 0U;
}

__declspec(dllexport) auto MRF_UnwatchMesh(const char* path) -> bool
{
    return (path != nullptr) && MRF::Watch::unwatch({.path = path});
}

__declspec(dllexport) auto MRF_WatchReference(std::uint32_t refFormID) -> bool
{
    return MRF::Watch::watchReference(refFormID) != 0U;
}

__declspec(dllexport) auto MRF_UnwatchReference(std::uint32_t refFormID) -> bool
{
    return MRF::Watch::unwatch({.kind = MRF::Watch::Target::Kind::REFERENCE, .formID = refFormID});
}

__declspec(dllexport) auto MRF_WatchBase(std::uint32_t baseFormID) -> bool
{
    return MRF::Watch::watchBase(baseFormID) != 0U;
}

__declspec(dllexport) auto MRF_UnwatchBase(std::uint32_t baseFormID) -> bool
{
    return MRF::Watch::unwatch({.kind = MRF::Watch::Target::Kind::BASE, .formID = baseFormID});
}

__declspec(dllexport) auto MRF_RegisterWatchProvider(MRF_WatchProviderWatchFn watch,
                                                     MRF_WatchProviderUnwatchFn unwatch,
                                                     void* context) -> bool
{
    return MRF::Watch::addProvider(watch, unwatch, context);
}

__declspec(dllexport) auto MRF_UnregisterWatchProvider(MRF_WatchProviderWatchFn watch,
                                                       void* context) -> bool
{
    return MRF::Watch::removeProvider(watch, context);
}

__declspec(dllexport) auto MRF_NotifyStreamChanged(const char* path) -> bool
{
    return (path != nullptr) && MRF::Watch::notifyChanged(path);
}

__declspec(dllexport) auto MRF_WatchFile(const char* path,
                                         MRF_FileChangedFn callback,
                                         void* context) -> bool
{
    return (path != nullptr) && MRF::Watch::listen(path, callback, context);
}

__declspec(dllexport) auto MRF_UnwatchFile(const char* path,
                                           MRF_FileChangedFn callback,
                                           void* context) -> bool
{
    return (path != nullptr) && MRF::Watch::unlisten(path, callback, context);
}
}
// NOLINTEND(readability-identifier-naming)

SKSEPluginInfo(.Version = REL::Version {0,
                                        1,
                                        0,
                                        0},
               .Name = PLUGIN_NAME,
               .Author = "hakasapl",
               .StructCompatibility = SKSE::StructCompatibility::Independent,
               .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

    SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    setupLog();
    spdlog::info("{} {} loading (runtime {})", PLUGIN_NAME, PLUGIN_VERSION, REL::Module::get().version().string("."));

    MRF::Frame::install();
    if (const auto* const messaging = SKSE::GetMessagingInterface()) {
        messaging->RegisterListener(onMessage);
    }
    if (const auto* const papyrus = SKSE::GetPapyrusInterface()) {
        papyrus->Register(MRF::Papyrus::registerFunctions);
    }
    MRF::Papyrus::sendDoneEvents();
    return true;
}
