#pragma once

// MeshReloadFramework: reloads meshes in game after their bytes changed (a mod manager swap, a runtime patcher's new
// output), without a cell or save reload. Look the exports up with GetProcAddress on "MeshReloadFramework.dll".
//
// The reload calls are thread-safe and only queue a request: it runs on the main thread at the next frame, and requests
// that arrive meanwhile join the same pass. Each returns false when the game is not ready (no data loaded yet).

#include <cstdint>

// The C names are the exports' ABI.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {

/// @brief One model the loaded game shows (MRF_ForEachLoadedModel).
struct MRF_LoadedModel {
    /// @brief Lowercase, backslashes, under "meshes\".
    const char* path;
    /// @brief The RE::TESModel that names the path, nullptr for a path no record names (a facegen head, debris, LOD,
    /// the sky and water models, the first-person skeleton).
    const void* model;
    /// @brief The form that owns the model (a reference's base, an armor addon, an art object...), 0 for none.
    std::uint32_t formID;
    /// @brief Whether the path is the other file (`_0`/`_1`) of the weighted pair the model names.
    bool isWeightCounterpart;
};

/// @brief Everything that shows the mesh loads it again from its current bytes. `path` is relative to Data, with or
/// without the leading "meshes\".
using MRF_ReloadMeshFn = bool (*)(const char* path);
/// @brief The reference loads its 3D again (an actor rebuilds its parts, head and animation objects).
using MRF_ReloadReferenceFn = bool (*)(std::uint32_t refFormID);
/// @brief Every loaded reference of the base loads its 3D again, and so does every actor part that comes from it (an
/// armor, armor addon, weapon or light worn), every effect showing it (an art object) and every grass type of it.
using MRF_ReloadBaseFn = bool (*)(std::uint32_t baseFormID);
/// @brief Main thread only: calls back for each model the loaded game shows.
using MRF_ForEachLoadedModelFn = void (*)(void (*callback)(const MRF_LoadedModel& model,
                                                           void* context),
                                          void* context);
}
// NOLINTEND(readability-identifier-naming)
