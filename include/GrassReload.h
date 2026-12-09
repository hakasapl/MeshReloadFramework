#pragma once

#include "Engine.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace MRF {

/**
 * @brief Reloads the grass types that show a changed model in the loaded cells, without a cell reload.
 *
 * The engine keeps one grass type (a shape cloned from the model) per grass record and 12 by 12 cell block, shared by
 * the block's cells; each cell holds its instance groups in it. release() copies the changed types' groups and takes
 * their grass data down as RemoveCellGrass does (1.7.99 0x1402085E0), through the shape's RemoveGroup. After the purge,
 * restore() rebuilds the types and adds the copied groups back, with their fade-in alphas, through the grass cache
 * loader's own calls. A plugin hooking these calls sees an engine removal and a cache load. Other types are untouched,
 * no grass is generated again, and nothing reaches a save.
 *
 * A plugin may keep grass on cell objects of its own, which no list of the world holds: No Grass In Objects NG, loading
 * only from its grass cache, loads all grass that way. Its types show no cell's grass data, so they are found in the
 * manager's type map, and their model is the one their record names. When one of them changes, release() runs the
 * engine's grass grid disable and restore() its enable, as the player's cell change does: such a plugin follows them,
 * taking its cells' grass down and loading it again, and the engine does the same for the cells in the grass radius.
 */
class GrassReload {
public:
    /// @brief What release() took down, for restore(). Move-only; destroy it on the main thread, as it holds grass
    /// shapes.
    class Pending {
    public:
        /// @brief A cell's instance group, as the engine's group load takes it.
        struct Group {
            RE::BSMultiStreamInstanceTriShape::GroupHeader header {};
            std::vector<std::byte> instances;
            std::optional<float> fadeAlpha; // Set once the group's fade-in started.
        };

        /// @brief A changed type of a cell: the GetOrCreateGrassType arguments and the cell's groups in it.
        struct Type {
            std::uint64_t key = 0;
            std::string modelName; // As the record or the grass cache names it.
            float wavePeriod = 0;
            bool hasVertexLighting = false;
            bool hasUniformScaling = false;
            bool shouldFitSlope = false;
            std::vector<Group> groups;
        };

        /// @brief Grass data release() left in a cell, which restore() expects to find unchanged.
        struct Kept {
            const RE::CellGrassData* data = nullptr;
            std::uint64_t key = 0;
            const RE::BSMultiStreamInstanceTriShape* shape = nullptr;
        };

        /// @brief One cell's grass: the changed types taken down and the grass data left, in list order.
        struct Cell {
            RE::TESObjectCELL* cell = nullptr;
            std::int32_t x = 0;
            std::int32_t y = 0;
            std::vector<Type> types;
            std::vector<Kept> kept;
        };

        /// @brief A changed type's old shape, held so a rebuilt geometry cannot reuse its address (restore() compares
        /// them).
        struct ChangedType {
            RE::NiPointer<RE::BSMultiStreamInstanceTriShape> shape;
            const RE::BSGraphics::TriShape* rendererData = nullptr;
        };

        Pending() = default;
        Pending(const Pending&) = delete;
        Pending(Pending&&) noexcept = default;
        auto operator=(const Pending&) -> Pending& = delete;
        auto operator=(Pending&&) noexcept -> Pending& = default;
        ~Pending() = default;

        [[nodiscard]] auto isEmpty() const -> bool
        {
            return m_cells.empty() && m_recreated.empty() && !m_hasEmptiedGrid;
        }

    private:
        friend class GrassReload;

        const RE::TESWorldSpace* m_worldSpace = nullptr; // restore() puts nothing back in another worldspace.
        std::vector<Cell> m_cells;
        /// @brief Cells whose changed grass could not be copied (its instances are not in memory): all their grass was
        /// taken down, and restore() has the engine create it again.
        std::vector<RE::TESObjectCELL*> m_recreated;
        std::unordered_map<std::uint64_t, ChangedType> m_changedTypes; // By type key.
        /// @brief Whether release() ran the grass grid disable, for a changed type no cell of the world holds;
        /// restore() runs the enable.
        bool m_hasEmptiedGrid = false;
    };

    struct Result {
        std::size_t cells = 0; // Cells whose grass was restored.
        std::size_t recreatedCells = 0; // Cells whose grass the engine creates again.
        std::size_t rebuiltTypes = 0; // Types built from the new bytes.
        std::size_t staleTypes = 0; // Types that kept the old geometry, as something still held their model.
        bool didRefillGrid = false; // Whether the grass grid enable ran, for the grid release() emptied.
    };

    using Status = MRF::Status;

    /// @brief A model the grass of the loaded cells is rebuilt from.
    struct Shown {
        std::string path; // Normalized (Paths::normalize).
        /// @brief The grass record when the type shows a variant copy (`meshes\_pgpatcher_dups\`) and is rebuilt from
        /// the record's current model; nullptr when it is rebuilt from the model it shows.
        const RE::TESGrass* record = nullptr;
    };

    /// @brief The models the grass of the loaded cells is rebuilt from, each once, with those of the types no cell of
    /// the world holds. Main thread.
    [[nodiscard]] static auto shownModels() -> std::vector<Shown>;

    /// @brief Copies and takes down the grass data of every type rebuilt from one of the normalized `paths`; other
    /// types stay. When a type no cell of the world holds is rebuilt from one of them, the grass grid is emptied too.
    /// Main thread, before the caller purges the model database.
    /// @return BUSY, with nothing changed, while a loader thread creates a cell's grass; NOTHING_TO_DO when nothing was
    /// taken down; RELEASED when restore() has to run after the purge.
    [[nodiscard]] static auto release(const std::unordered_set<std::string>& paths,
                                      Pending& pending) -> Status;

    /// @brief After the purge: rebuilds the released types from their new bytes, adds the copied groups back and
    /// attaches the shapes for the next frame, then fills an emptied grid again. Cells the engine changed since, and
    /// other worldspaces, are left to the engine. Leaves `pending` empty. Main thread; a frame later when
    /// isFollowedByPlugin().
    static auto restore(Pending& pending) -> Result;

    /// @brief Whether a plugin redirected the grass cache loader's calls restore() goes through. Community Shaders'
    /// Grass Optimizations does, and drops an emptied bucket (keyed by model content) only at present, so grass put
    /// back in the same frame finds the old bucket, and geometry, when its key is unchanged. Main thread.
    [[nodiscard]] static auto isFollowedByPlugin() -> bool;
};

}
