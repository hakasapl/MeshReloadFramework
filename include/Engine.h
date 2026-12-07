#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace MRF {

/// @brief What a module's release did. BUSY asks for a retry at a later frame.
enum class Status : std::uint8_t { RELEASED, NOTHING_TO_DO, BUSY };

/// @brief A reference's model state while the model loader has it queued (1.7.99 0x140196600).
constexpr std::int8_t QUEUED_MODEL_STATE = 1;

}

// Engine calls several reload modules share. Main thread unless noted.
namespace MRF::Engine {

/// @brief TESObjectREFR::Set3D under the reference's lock, as the cell detach unloads a reference. Gives up when
/// another thread holds the lock: the reference then keeps its 3D.
void setReference3D(RE::TESObjectREFR& reference,
                    RE::NiAVObject* object);

/// @brief TES's attach of a reference without 3D to its cell: Load3D without background loading, the cell and shadow
/// scene, havok. What the model loader's finish and ClearDestruction run. The 3D is loaded first, as the model loader's
/// finish sets it first, so an actor keeps the process level it has with 3D.
void attachReference3D(RE::TESObjectREFR& reference);

/// @brief The engine's release of what only its databases hold, as at a worldspace change (1.7.99 0x14075F580): the I/O
/// manager paused, the release (0x140664760: the model loader's queue, the LOD and face databases, the model database's
/// release queue), the I/O manager resumed. Frees every model nothing but the database holds; the cell buffer stays.
void releaseUnused();

/// @brief TES::PurgeBufferedCells, as the console's pcb: unloads the buffered cells, then releaseUnused(). Only for a
/// changed model a buffered cell holds, which releaseUnused() cannot free.
void purgeBufferedCells();

/// @brief The master node of the model database's loaded entry for `path`, none without one. Nothing is loaded.
[[nodiscard]] auto loadedModel(const std::string& path) -> RE::NiPointer<RE::NiNode>;

/// @brief Lets go of a model database handle as its owner's destructor does. The caller empties the slot.
void releaseModelHandle(void* entry);

/// @brief The master node a model database handle's entry holds, nullptr for none.
[[nodiscard]] auto entryModel(void* entry) -> RE::NiAVObject*;

/// @brief Retires the loaded entry of `path`: changes its ID so that no lookup finds it, which has the next load of the
/// path read the file again into a new entry. The holders keep the retired entry and its model, and the database frees
/// it once they let go, as it finds released entries by address. Returns whether it retired one; a reader or writer
/// that keeps the database locked makes it give up.
[[nodiscard]] auto retireModel(const std::string& path) -> bool;

/// @brief Retires the copies of the paths' models the database still holds, as retireModel() does a model: the engine
/// keeps one per scale and directional material as an entry of its own, and clones it for the next reference with that
/// scale or material instead of loading the path. Returns how many it retired.
[[nodiscard]] auto retireModelCopies(const std::unordered_set<std::string>& paths) -> std::size_t;

/// @brief Retires the face morph database's loaded entry of a `.tri` path as retireModel() does a model's: the heads
/// that hold its morphs keep them, and the next head built reads the file again.
[[nodiscard]] auto retireMorph(const std::string& path) -> bool;

/// @brief Takes a water reference's water out of the water system and its collision out of the water collision
/// manager, or adds both back, as the cell detach and attach do; Set3D does neither. No-ops for a reference without
/// water.
void removeWater(RE::TESObjectREFR& reference);
void addWater(RE::TESObjectREFR& reference);

/// @brief Empties a slot holding a queued file (a preload collection) and lets go of it as its owner does: the slot
/// first, then its reference.
void releaseQueuedFile(RE::NiPointer<RE::QueuedFile>& slot);

/// @brief Has the audio thread stop following an object with the sound (as Projectile::Kill does). Asynchronous.
void stopFollowing(RE::BSSoundHandle& handle);

}
