#pragma once

#include <string>
#include <string_view>

// Model paths spelled as the model database hashes them: lowercase, backslashes, under "meshes\".
namespace MRF::Paths {

[[nodiscard]] auto normalize(std::string_view model) -> std::string;

/// @brief The path a record model loads, or the other file (`_0`/`_1`) of its weighted pair; empty without one.
[[nodiscard]] auto model(const RE::TESModel& model,
                         bool isWeightCounterpart = false) -> std::string;

/// @brief The facegen head file of an NPC (the engine masks a light plugin's form ID to 12 bits, 24 otherwise; 1.7.99
/// 0x1403C2E00).
[[nodiscard]] auto facegen(const RE::TESNPC& npc) -> std::string;

/// @brief The record model a reference's 3D comes from: its model swap (a damaged destructible's stage), or its base's
/// model (an armor's world model by the owner's sex). nullptr for an actor.
[[nodiscard]] auto referenceModel(RE::TESObjectREFR& reference) -> RE::TESModel*;

/// @brief Whether the data holds a file at the path, resolved without opening it.
[[nodiscard]] auto exists(const std::string& path) -> bool;

/// @brief Whether the game reads the path from a loose file, resolved without opening it. Not when an archive has the
/// file and the loose one came after the game registered the archives' files (they outrank a loose file that was not
/// there then), nor when a plugin registered a stream of its own for the path.
[[nodiscard]] auto readsLooseFile(const std::string& path) -> bool;
}
