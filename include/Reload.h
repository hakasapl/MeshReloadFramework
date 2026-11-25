#pragma once

#include "MeshReloadFramework.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Reloads what shows a mesh, in place: everything that holds the old model lets go of it (references' 3D, actor parts,
// effects, grass, preloads), TES::PurgeBufferedCells drains the model database, and the engine loads again from the
// current bytes, in one SKSE task between two frames. Objects go through the engine's own unload and attach and show
// at once; actors rebuild only the parts, head and animation objects that show the mesh; effects keep playing.
//
// A reference that cannot be reloaded now (the model loader is loading it, another thread holds its lock) is retried a
// few frames later; one the player holds or an actor sits on, and everything whose old model such a reference holds,
// waits for the next request. Projectiles and explosions are covered by their modules. LOD blocks are not reloaded.
namespace MRF::Reload {

/// @brief Thread-safe: queues a reload of everything that shows the mesh. False for an empty path.
auto requestMesh(std::string_view path) -> bool;

/// @brief Thread-safe: queues a reload of a reference's 3D.
auto requestReference(std::uint32_t formID) -> bool;

/// @brief Thread-safe: queues a reload of everything that comes from a form (see MRF_ReloadBaseFn).
auto requestBase(std::uint32_t formID) -> bool;

/// @brief At data load: retries the stale references once the player or an actor lets go of one.
void registerEvents();

/// @brief Main thread: forgets the references left for a later request, at a new game or save load, and reports the
/// requests that waited for them as done.
void forgetStale();

/// @brief Main thread: calls back for each model the loaded game shows.
void forEachLoadedModel(void (*callback)(const MRF_LoadedModel& model,
                                         void* context),
                        void* context);

/// @brief Main thread: the paths a reload of the reference covers, the models it shows; none for one it cannot reload.
auto referencePaths(std::uint32_t formID) -> std::vector<std::string>;

/// @brief Main thread: the paths a reload of the form covers (see MRF_ReloadBaseFn): its references' models, the actor
/// parts, effects and grass that come from it, and its own model.
auto basePaths(std::uint32_t formID) -> std::vector<std::string>;

/// @brief Thread-safe: calls back on the main thread with requests that are done (see
/// MRF_RegisterReloadDoneCallbackFn). False for a null callback or one registered already with the context.
auto addDoneCallback(MRF_ReloadDoneCallback callback,
                     void* context) -> bool;

/// @brief Thread-safe: stops a callback addDoneCallback() registered. False when it was not registered.
auto removeDoneCallback(MRF_ReloadDoneCallback callback,
                        void* context) -> bool;

}
