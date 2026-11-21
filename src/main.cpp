#include "PCH.h"

#include "Frame.h"
#include "MeshReloadFramework.h"
#include "Reload.h"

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
    return true;
}
