#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

/**
 * @brief Reloads what the engine builds once from fixed models and keeps for the session or the worldspace: the sky's
 * atmosphere, clouds and aurora, the water templates and the water built from them, the world map's cloud bank, and
 * TES's pool of preloaded clones (the default blood, splash and impact particles). Main thread, inside MRF::Reload's
 * task.
 */
class SceneReload {
public:
    /// @brief The fixed models the sky and the water show.
    [[nodiscard]] static auto shownPaths() -> std::vector<std::string>;

    /// @brief What release() let go of, for restore().
    struct Pending {
        bool isAtmosphere = false;
        bool isClouds = false;
        bool isAurora = false; // The sky loads it again itself.
        bool isMapClouds = false;
        std::vector<std::string> waterPaths;
        std::vector<std::pair<void*, std::string>> poolEntries;

        [[nodiscard]] auto isEmpty() const -> bool
        {
            return !isAtmosphere && !isClouds && !isAurora && !isMapClouds && waterPaths.empty() && poolEntries.empty();
        }
    };

    /// @brief Before the purge: takes the sky models and water templates among `paths`, and lets go of the aurora, the
    /// map cloud bank and the pool entries that hold one of `masters`.
    static void release(const std::unordered_set<std::string>& paths,
                        const std::unordered_map<const RE::NiAVObject*,
                                                 std::string>& masters,
                        Pending& pending);

    /// @brief After the purge: builds them again from the new files.
    static void restore(const Pending& pending);

    /// @brief The clones of TES's particle pool entries whose master is one of `masters`, by path: a playing impact or
    /// splash may have borrowed one (1.7.99 0x1401A9080). Before release(), which empties those entries.
    [[nodiscard]] static auto poolClones(const std::unordered_map<const RE::NiAVObject*,
                                                                  std::string>& masters)
        -> std::unordered_map<const RE::NiAVObject*,
                              std::string>;
};

}
