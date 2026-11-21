#pragma once

#include "MeshReloadFramework.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Reloads when what callers watch changes (MRF_WatchMesh, MRF_WatchReference, MRF_WatchBase). A thread polls each
// watched loose file's write time and size through the file system the game sees, so a mod manager's virtual file
// system resolves Data as the game does, and requests the reload once a change held for a poll: a tool writing the file
// has finished. Only files the game reads loose are polled; it reads only the loose files it had at startup. A path the
// game reads from a plugin's stream is watched through that plugin when it registered as a watch provider
// (MRF_RegisterWatchProvider): it says when its stream changed (MRF_NotifyStreamChanged). The same thread also tells
// listeners when a file changes (MRF_WatchFile), reloading nothing.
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

/// @brief Thread-safe: watches the path, reloading the mesh when it changes: its loose file, or the stream of the
/// provider the game reads it from. The number of files watched: 0 for an empty path or one the game reads from
/// neither, else 1.
auto watchMesh(std::string_view path) -> std::size_t;

/// @brief Main thread: watches the models the reference shows, as watchMesh() watches one, reloading the reference when
/// one changes. The number of them watched.
auto watchReference(std::uint32_t formID) -> std::size_t;

/// @brief Main thread: watches the models a reload of the form covers, reloading the form as MRF_ReloadBase does when
/// one changes. The number of them watched.
auto watchBase(std::uint32_t formID) -> std::size_t;

/// @brief Thread-safe: why the path is not watched, for messages ("the game reads it from a stream PGLite.dll
/// registered, which declined to watch it"); empty when it would be.
[[nodiscard]] auto refusal(std::string_view path) -> std::string;

/// @brief Thread-safe: stops the watch. False when it was not watched.
auto unwatch(const Target& target) -> bool;

/// @brief Thread-safe: stops every watch, whoever made it. The number of watches stopped.
auto unwatchAll() -> std::size_t;

/// @brief Thread-safe: registers a watch provider (see MRF_RegisterWatchProviderFn).
auto addProvider(MRF_WatchProviderWatchFn watch,
                 MRF_WatchProviderUnwatchFn unwatch,
                 void* context) -> bool;

/// @brief Thread-safe: unregisters it; the watches it took end. False when it was not registered.
auto removeProvider(MRF_WatchProviderWatchFn watch,
                    void* context) -> bool;

/// @brief Thread-safe: reloads what watches the path, as its file's change would. False when nothing watches it.
auto notifyChanged(std::string_view path) -> bool;

/// @brief Thread-safe: calls back on the watcher's thread each time the file under Data changes (see
/// MRF_WatchFileFn). False for a null callback or an empty path.
auto listen(std::string_view path,
            MRF_FileChangedFn callback,
            void* context) -> bool;

/// @brief Thread-safe: stops that callback for the file. False when it was not listening.
auto unlisten(std::string_view path,
              MRF_FileChangedFn callback,
              void* context) -> bool;

}
