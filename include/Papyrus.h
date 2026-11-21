#pragma once

// The exports (MeshReloadFramework.h) for Papyrus: the global native functions of the MeshReloadFramework script
// (papyrus/Source/Scripts/MeshReloadFramework.psc), and mod events for the done callback. The reloads and watches act
// as the exports do, without waiting for the main thread. The loaded-model queries walk what the game shows, so they
// run as natives do by default: in step with the main thread, a frame later.
namespace MRF::Papyrus {

/// @brief SKSE's Papyrus registration callback: binds the script's native functions.
auto registerFunctions(RE::BSScript::IVirtualMachine* vm) -> bool;

/// @brief At plugin load: sends the SKSE mod events MRF_MeshReloaded, MRF_ReferenceReloaded and MRF_BaseReloaded, one
/// for each request that is done, on the main thread.
void sendDoneEvents();

}
