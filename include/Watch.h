#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Reloads when the loose files callers watch change (MRF_WatchMesh, MRF_WatchReference, MRF_WatchBase). A thread polls
// each file's write time and size through the file system the game sees, so a mod manager's virtual file system
// resolves Data as the game does, and requests the reload once a change held for a poll: a tool writing the file has
// finished. Only files the game reads loose are watched; it reads only the loose files it had at startup.
namespace MRF::Watch {

/// @brief What a watched file's change reloads, as the reload of that kind does.
struct Target {
    enum class Kind : std::uint8_t {
        MESH, // Everything that shows the path.
        REFERENCE, // The reference.
        BASE, // The form's references and what comes from it.
    };

    Kind kind = Kind::MESH;
    /// @brief The mesh's path, normalized; empty for the other kinds.
    std::string path;
    std::uint32_t formID = 0;

    auto operator==(const Target&) const -> bool = default;
};

/// @brief "the reference 0001A2B3", "the base 0001A2B3" or the path, for messages.
[[nodiscard]] auto describe(const Target& target) -> std::string;

/// @brief Thread-safe: watches the path's loose file, reloading the mesh when it changes. The number of files watched:
/// 0 for an empty path or one the game does not read from a loose file, else 1.
auto watchMesh(std::string_view path) -> std::size_t;

/// @brief Main thread: watches the loose files of the models the reference shows, reloading the reference when one
/// changes. The number of files watched: those of its models the game reads loose.
auto watchReference(std::uint32_t formID) -> std::size_t;

/// @brief Main thread: watches the loose files of the models a reload of the form covers, reloading the form as
/// MRF_ReloadBase does when one changes. The number of files watched.
auto watchBase(std::uint32_t formID) -> std::size_t;

/// @brief Thread-safe: why the path's file is not watched, for messages ("the game reads it from a stream PGLite.dll
/// registered, not the loose file"); empty when it would be.
[[nodiscard]] auto refusal(std::string_view path) -> std::string;

/// @brief Thread-safe: stops the watch. False when it was not watched.
auto unwatch(const Target& target) -> bool;

/// @brief Thread-safe: stops every watch, whoever made it. The number of watches stopped.
auto unwatchAll() -> std::size_t;

}
