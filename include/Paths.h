#pragma once

#include <cstdint>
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

/// @brief Where the game reads a path from (sourceOf).
struct Source {
    enum class Kind : std::uint8_t {
        NONE, // No file is at the path.
        LOOSE, // A loose file.
        ARCHIVE, // An archive's file: it outranks a loose file the game did not have at startup.
        PLUGIN, // A stream a plugin registered for the path, which outranks the loose file.
    };

    Kind kind = Kind::NONE;
    /// @brief For PLUGIN, the file name of the module the stream's class is in ("PGLite.dll"); empty when unknown.
    std::string module;
    /// @brief For PLUGIN, that module's base address, 0 when unknown: a watch provider's callbacks are in it too.
    std::uintptr_t moduleBase = 0;
};

/// @brief The base address of the module the address is in, 0 for none.
[[nodiscard]] auto moduleBaseOf(const void* address) -> std::uintptr_t;

/// @brief Where the game reads the path from, resolved without opening it.
[[nodiscard]] auto sourceOf(const std::string& path) -> Source;

/// @brief Whether the game reads the path from a loose file (see sourceOf).
[[nodiscard]] auto readsLooseFile(const std::string& path) -> bool;
}
