#pragma once

#include "Engine.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

// Object (.bto), terrain (.btr) and tree (.btt) LOD blocks. They have their own databases, which the release drains
// like the model database. A block goes through its terrain node's unload, as at a level switch, and is loaded and
// attached again before the next frame, as at the end of a loading screen. A mesh baked into a .bto changes only with
// the .bto.
namespace MRF::LodReload {

/// @brief The released terrain nodes with their unload masks.
using Pending = std::vector<std::pair<RE::BGSTerrainNode*, std::uint8_t>>;

/// @brief Unloads the loaded blocks of the paths' .bto and .btr files. BUSY while LOD loads it cannot finish stay
/// queued.
auto release(const std::unordered_set<std::string>& paths,
             Pending& pending) -> Status;

/// @brief After the purge: loads the released blocks again and attaches them, outside an interior.
void restore(const Pending& pending);

/// @brief The paths of the loaded blocks.
auto loadedPaths() -> std::vector<std::string>;
}
