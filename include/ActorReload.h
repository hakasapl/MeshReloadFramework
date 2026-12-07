#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace MRF {

/**
 * @brief Rebuilds the changed parts, head and animation objects of a loaded actor in place, as an equipment change or
 * an idle's AnimObjLoad would. Animation, havok, AI and scripts go on; no unload or load events are sent.
 *
 * The model step rebuilds a biped by difference (1.7.99 0x1403C4DC0), so only parts naming a changed path are removed,
 * then reset to drop a weighted part's blend, which the model database shares by addon, sex, armor and weight
 * (0x140218E50). Update3DModel builds the head again; without high process data an actor gets the model step alone and
 * keeps a stale head. A changed skeleton reloads the actor's whole 3D, as a race change does (0x1406F64C0); a dead
 * actor falls again from its default pose. Background helmets, the player's weapons and animation objects show up in a
 * later frame. Not rebuilt: the skeleton of an actor without middle-high process data, a readied spell's casting art,
 * and helmets or animation objects still loading.
 */
class ActorReload {
public:
    /// @brief A model an actor shows.
    struct Shown {
        std::string path;
        const RE::TESModel* model = nullptr; // nullptr for the facegen head and first-person skeleton.
        const RE::TESForm* form = nullptr; // Armor addon or worn item, head part, face NPC, animation object or race.
        bool isWeightCounterpart = false;
        const RE::TESForm* item = nullptr; // The worn item of a biped part.
    };

    /// @brief The biped parts (both bipeds for the player, with a weighted part's other file), what the head is built
    /// from, the animation objects' models and the skeletons. Main thread.
    [[nodiscard]] static auto shownModels(RE::Actor& actor) -> std::vector<Shown>;

    /// @brief Whether Update3DModel builds the actor's head: it has high process data and is not queued.
    [[nodiscard]] static auto canBuildHead(const RE::Actor& actor) -> bool;

    enum class Readiness : std::uint8_t {
        NOW,
        LATER, // Queued in the model loader: rebuilt once it is done.
        NEVER, // No 3D or no process.
    };

    /// @brief Whether an actor can be rebuilt now. Main thread.
    [[nodiscard]] static auto readiness(const RE::Actor& actor) -> Readiness;

    /// @brief What release() took from the actors, for restore(). Main thread only.
    class Pending {
    public:
        Pending() = default;
        Pending(const Pending&) = delete;
        Pending(Pending&&) = default;
        auto operator=(const Pending&) -> Pending& = delete;
        auto operator=(Pending&&) -> Pending& = default;
        ~Pending() = default;

        [[nodiscard]] auto isEmpty() const -> bool { return m_actors.empty() && m_graphLinks.empty(); }

        /// @brief The changed paths the released actors' heads are built from.
        [[nodiscard]] auto headPaths() const -> std::unordered_set<std::string>
        {
            std::unordered_set<std::string> paths;
            for (const auto& actor : m_actors) {
                paths.insert(actor.headPaths.begin(), actor.headPaths.end());
            }
            return paths;
        }

        /// @brief One animation graph manager following another's (1.7.99 0x140BC0C00 keeps the followed one in the
        /// follower's dependents, +0x58): a mount's follows its rider's. By holder, as the unload replaces the manager.
        struct GraphLink {
            RE::ObjectRefHandle follower;
            RE::ObjectRefHandle followed;
            bool isBound = false; // The follower's channels are bound to the followed manager (the entry's low bit).
        };

    private:
        friend class ActorReload;

        struct AnimationObject {
            RE::TESObjectANIO* object = nullptr;
            bool isVisible = false;
        };

        struct ReleasedActor {
            RE::NiPointer<RE::Actor> actor;
            std::uint32_t handle = 0;
            bool didReleaseParts = false;
            bool isSkeleton = false; // Its whole 3D was unloaded.
            bool hadHavok = false; // The unloaded 3D had its havok set up; restore() sets up the new one's.
            std::vector<std::string> skeletonPaths; // The changed skeletons, stale unless isSkeleton.
            std::vector<std::string> headPaths; // The changed paths the head is built from.
            std::vector<AnimationObject> animationObjects; // Requested again by restore().
        };

        std::vector<ReleasedActor> m_actors;
        std::vector<GraphLink> m_graphLinks; // Undone at the unload of an actor's 3D, made again by restore().
    };

    /// @brief Before the purge, for an actor that is rebuilt: unloads its 3D when its skeleton changed (undoing its
    /// graph's links to and from other graphs, a mount's to its rider's, which restore() makes again); otherwise
    /// removes the parts of both bipeds naming a changed path, the facegen handle and face node when the head changed,
    /// and every animation object when one changed.
    /// @return Whether anything changed; pending is left alone otherwise.
    [[nodiscard]] static auto release(RE::Actor& actor,
                                      const std::unordered_set<std::string>& paths,
                                      Pending& pending) -> bool;

    /// @brief The nodes release() will take off the actor for `paths`: its roots for a changed skeleton, else changed
    /// part clones, the face node and the animation objects. Main thread.
    [[nodiscard]] static auto releasedNodes(RE::Actor& actor,
                                            const std::unordered_set<std::string>& paths)
        -> std::unordered_set<const RE::NiAVObject*>;

    /// @brief Before the purge, for a loaded actor that is not rebuilt: lets go of the facegen handle of a changed head
    /// and of the part handles left in its buffered sets, without changing what it shows.
    static void releasePins(RE::Actor& actor,
                            const std::unordered_set<std::string>& paths);

    /// @brief An actor whose head or skeleton still shows an old model of `paths`.
    struct StaleActor {
        RE::ObjectRefHandle handle;
        std::vector<std::string> paths;
    };

    /// @brief What restore() did.
    struct Result {
        std::size_t actors = 0;
        std::vector<StaleActor> stale; // Changed heads and skeletons of actors without the process data to rebuild.
    };

    /// @brief After the purge: rebuilds what release() took (a whole 3D through Update3DModel's skeleton step, and its
    /// havok, which that step leaves out), sends SKSE's NiNodeUpdateEvent, requests the animation objects again and
    /// links the graphs release() unlinked again (havok and links on a later frame for an actor whose skeleton step
    /// waits for the model loader). A head built from one of the `pinned` paths would take its old model again (the old
    /// head lets go of it a frame later): it is left off and reported stale. Empties pending. Main thread, between two frames.
    /// @brief Erases the face-gen manager's cached models (keyed by a head part's .nif) of the head parts whose .nif or
    /// .tri is in `paths`. A head build takes a cached model as it is, with the morphs it read (1.7.99 0x140432630), so
    /// one built after the purge reads the parts again. The heads that show the old models keep them. Returns how many
    /// it erased.
    static auto evictFaceGenModels(const std::unordered_set<std::string>& paths) -> std::size_t;

    [[nodiscard]] static auto restore(Pending& pending,
                                      const std::unordered_set<std::string>& pinned) -> Result;
};

}
