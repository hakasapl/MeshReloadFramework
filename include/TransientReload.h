#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace MRF {

/**
 * @brief Swaps what plays a changed model to the new one in place, keeping what it does: projectiles in flight or
 * stuck in the world, explosions, impact particles, arrows stuck in actors and debris. Main thread, inside MRF::Reload's task.
 *
 * Before the purge, release() lets go of what would keep serving the old model to the next ones: the clone reservers
 * actors keep for their arrows' projectiles (MiddleHighProcessData +0x278, 1.7.99 0x1407272F0), whose pool entry would
 * hand out clones of the old model, and the muzzle flashes high processes keep per projectile. After the purge,
 * restore() puts a clone of the new model where the old one was: a projectile or explosion gets it through Set3D, which
 * keeps the old root's transform (1.7.99 0x1402EAD30), with its light, sounds, havok and controllers following, and its
 * animation graph let go of and built for the new 3D (Set3D with a new 3D keeps the graph on the old nodes); an impact
 * particle and a stuck arrow get it under the old node's parent, with the old local transform. Lifetimes, ages,
 * velocities and targets stay.
 */
class TransientReload {
public:
    /// @brief What release() found to swap, for restore(). Main thread only.
    struct Pending {
        std::unordered_set<std::string> paths;
        std::vector<RE::NiPointer<RE::TESObjectREFR>> references; // Projectiles and explosions.
        struct Particle {
            RE::NiPointer<RE::BSTempEffectParticle> effect;
            RE::NiPointer<RE::NiAVObject> object; // What it showed, to find it unchanged.
            std::string path;
        };
        std::vector<Particle> particles;
        std::vector<RE::NiPointer<RE::Actor>> arrowActors; // Actors with an arrow of a changed model stuck in them.
        struct Debris {
            RE::NiPointer<RE::BSTempEffectDebris> effect;
            std::string path;
        };
        std::vector<Debris> debris;

        [[nodiscard]] auto isEmpty() const -> bool
        {
            return references.empty() && particles.empty() && arrowActors.empty() && debris.empty();
        }
    };

    /// @brief Before the purge. `masters` are the changed paths' master nodes; `pooled` the clones TES's particle pool
    /// lent out of entries whose master changed, by path.
    static void release(const std::unordered_set<std::string>& paths,
                        const std::unordered_map<const RE::NiAVObject*,
                                                 std::string>& masters,
                        const std::unordered_map<const RE::NiAVObject*,
                                                 std::string>& pooled,
                        const std::vector<RE::NiPointer<RE::Actor>>& actors,
                        Pending& pending);

    /// @brief After the purge: the swaps. Returns how many it made. Leaves `pending` empty.
    static auto restore(Pending& pending) -> std::size_t;
};

}
