#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

/**
 * @brief Lets go of what keeps a reloaded model in the model database besides the references' 3D, then has the engine
 * load it again as on its first appearance, leaving nothing in a save the engine would not. Main thread, inside
 * MRF::Reload's task. The database frees an entry only once it holds the master node alone (1.7.99 0x14019DE10).
 *
 * The holders: a hazard's model handle, the root the audio thread keeps for a sound that follows a reference, the sky's
 * stars, a destructible base's stage preloads, the model handles of explosions and projectiles (which keep their own 3D
 * until they end), TES's and beast forms' session preloads, the preloads of equipped spells and other magic items,
 * casting art, and the master particle systems BSParticleSystemManager keeps for the session (0x140FEFB40).
 *
 * Explosions and projectiles are never reloaded in place: an unload loses an explosion's light and sounds, and a reload
 * replays a projectile's launch. Arrows stuck in an actor are not references and keep their 3D (30 s at most).
 */
class HolderReload {
public:
    /// @brief A model a holder keeps: an addon node cloned under a value node, or a model a destructible base preloads.
    struct Shown {
        std::string path; // Spelled as streams are registered.
        const RE::TESModel* model = nullptr; // The record model that names the path, nullptr for a debris model.
    };

    /// @brief How a reference with 3D is reloaded.
    enum class Kind : std::uint8_t {
        OBJECT, // Unloaded, then TES's attach; an actor is rebuilt on its own path.
        HAZARD, // releaseAfterUnload() and reloadAfterPurge() instead of TES's attach.
        NEVER, // Explosions and projectiles.
    };

    /// @brief The addon nodes cloned under the value nodes of the reference's 3D, each once, master particle systems
    /// excepted. An actor's come back with its rebuilt parts, except one under the skeleton, which it keeps.
    [[nodiscard]] static auto addonModels(RE::TESObjectREFR& reference) -> std::vector<Shown>;

    /// @brief The addon nodes whose master particle system the manager holds: one per addon, which every value node
    /// showing the addon draws.
    [[nodiscard]] static auto masterParticleSystems() -> std::vector<Shown>;

    /// @brief A master particle system the manager let go of, with the value nodes that held it.
    struct ReleasedMaster {
        RE::BGSAddonNode* addon = nullptr;
        std::vector<RE::NiPointer<RE::BSValueNode>> nodes;
    };

    /// @brief Before the purge: the manager lets go of the master particle systems whose addon model is one of `paths`,
    /// and so does every value node that holds one.
    [[nodiscard]] static auto releaseMasterParticleSystems(const std::unordered_set<std::string>& paths)
        -> std::vector<ReleasedMaster>;

    /// @brief Right after the purge, before any attach (which registers its own value nodes): registers the value nodes
    /// still in a 3D again, which builds the masters from the new models at a later frame.
    static void restoreMasterParticleSystems(const std::vector<ReleasedMaster>& masters);

    [[nodiscard]] static auto kind(const RE::TESObjectREFR& reference) -> Kind;

    /// @brief Before the reference's Set3D(nullptr): has the audio thread let go of the root its light loop sound or
    /// hazard sound follows. Returns whether a message was posted, which the audio thread handles later.
    static auto stopHolders(RE::TESObjectREFR& reference) -> bool;

    /// @brief Has the sound stopHolders() stopped follow the reference's 3D again, for a reference the reload kept.
    static void followHoldersAgain(RE::TESObjectREFR& reference);

    /// @brief After the Set3D(nullptr) that unloaded the reference, before the purge: a hazard lets go of its model
    /// handle and its first appearance is marked undone. Nothing for the other kinds.
    static void releaseAfterUnload(RE::TESObjectREFR& reference,
                                   Kind kind);

    /// @brief After the purge, instead of TES's attach: a hazard demands its model again and appears at its own update.
    /// Returns whether it does, false for the other kinds and a hazard releaseAfterUnload() did not release.
    static auto reloadAfterPurge(RE::TESObjectREFR& reference,
                                 Kind kind) -> bool;

    /// @brief The path of the night sky model the sky's stars show, empty without stars.
    [[nodiscard]] static auto starsPath() -> std::string;

    /// @brief Before the purge: the stars let go of their model when it is one of `paths` and the sky mode can load it
    /// again. Returns whether they did.
    static auto releaseStars(const std::unordered_set<std::string>& paths) -> bool;

    /// @brief After the purge: the sky loads the stars again at its next exterior update, if releaseStars() let go.
    static void restoreStars();

    /// @brief The models a base's destruction data preloads: each stage's replacement model, explosion (with its
    /// impacts) and debris. None while nothing is preloaded.
    [[nodiscard]] static auto destructionModels(RE::TESBoundObject& base) -> std::vector<Shown>;

    /// @brief Before the purge, once the references let go of their 3D: drops the base's destruction preload when it
    /// holds one of `paths`. Returns whether it did.
    static auto releaseDestructionModels(RE::TESBoundObject& base,
                                         const std::unordered_set<std::string>& paths) -> bool;

    /// @brief Whether a reference with 3D counts in its base's destruction preload, as Set3D decides (1.7.99
    /// 0x1402EB060). A queued stand-in is not counted until its full load.
    [[nodiscard]] static auto holdsDestructionModels(const RE::TESObjectREFR& reference) -> bool;

    /// @brief After the purge and the attaches: preloads the base's destruction models again for its `holders` (see
    /// holdsDestructionModels()) unless an attached reference did, and sets the preload's count to them.
    static void restoreDestructionModels(RE::TESBoundObject& base,
                                         std::int32_t holders);

    /// @brief Before the purge: an explosion or projectile whose model is one of `paths`, or a projectile whose muzzle
    /// flash is, lets go of its handles to them. It keeps its 3D until it ends; the next ones load the new model.
    /// Returns whether it let go.
    static auto releaseTransient(RE::TESObjectREFR& reference,
                                 const std::unordered_set<std::string>& paths) -> bool;

    /// @brief Preloads that hold models for the whole session: TES's always-loaded addon nodes, default particles and
    /// body part data models, and actors' beast-form preloads.
    struct SessionPreloads {
        bool hasAlwaysLoaded = false;
        bool hasBlood = false;
        bool hasBodyPartData = false;
        std::vector<RE::NiPointer<RE::Actor>> beastForms;

        [[nodiscard]] auto isEmpty() const -> bool
        {
            return !hasAlwaysLoaded && !hasBlood && !hasBodyPartData && beastForms.empty();
        }
    };

    /// @brief Before the purge: lets go of TES's preload of the always-loaded addon nodes (DNAM flag 2, 1.7.99
    /// 0x1401A83D0) when one of them shows one of `paths`, and of its preload of the default blood and splash particles
    /// (sBloodParticleDefault, sSplashParticles; 0x1401A8650) when one of those is, as loading a save does.
    static auto releaseSessionPreloads(const std::unordered_set<std::string>& paths) -> SessionPreloads;

    /// @brief After a purge that left a changed path loaded: lets go of the preloads whose models the reload cannot list,
    /// as loading a save does: TES's preload of every body part data's models (its parts' limb models among them; 1.7.99
    /// 0x1401A8AB0) and the actors' beast-form preloads.
    static auto releaseUnlistedPreloads(const std::vector<RE::NiPointer<RE::Actor>>& actors) -> SessionPreloads;

    /// @brief After the purge: preloads them again from the new files.
    static void restoreSessionPreloads(const SessionPreloads& preloads);

    /// @brief What the engine loads once and keeps that releaseEngineHolders() let go of.
    struct EngineHolders {
        bool isCameraShake = false;
        bool isLockpicking = false;
        /// @brief A race whose decapitation models were let go of, and what its copy nodes held, by sex and node. The
        /// races whose actors wear the same armor share its masters, which the last one decapitated holds: a copy node
        /// of the others is there and empty.
        struct Decapitation {
            struct Copy {
                bool exists = false;
                std::vector<std::string> paths; // Of the masters it held.
            };
            RE::TESRace* race = nullptr;
            std::array<std::array<Copy, 2>, 2> copies {};
        };
        std::vector<Decapitation> decapitations;

        [[nodiscard]] auto isEmpty() const -> bool { return !isCameraShake && !isLockpicking && decapitations.empty(); }
    };

    /// @brief Before the purge: lets go of the models the engine loads once and keeps that hold one of `masters`: the
    /// camera shake (sCameraShakeFilename_G, loaded with the player camera, 1.7.99 0x1405582F0), the lockpicking models
    /// preloaded at the first game load (0x14094D8D0), and a race's decapitation models: the handles its data load
    /// preloads for each sex (0x1403E7490) and the copies it keeps once an actor of it lost its head (0x1403E7930).
    static auto releaseEngineHolders(const std::unordered_map<const RE::NiAVObject*,
                                                              std::string>& masters) -> EngineHolders;

    /// @brief After the purge: loads them again as the engine does, from the new files. A race's copy nodes hold the new
    /// masters of the models they held, and the ones that were empty are there empty again.
    static void restoreEngineHolders(const EngineHolders& holders);

    /// @brief Before the purge: a magic item whose preload holds one of `paths` lets go of it as its last holder does,
    /// keeping its count. The preload holds what the engine visits (0x140150E80): the effect's casting art, hit art,
    /// projectile, explosion and dual cast models, and bound weapons. An equipped spell keeps one.
    [[nodiscard]] static auto releaseMagicItemPreloads(const std::unordered_set<std::string>& paths)
        -> std::vector<RE::MagicItem*>;

    /// @brief After the purge: preloads them again from the new files.
    static void restoreMagicItemPreloads(const std::vector<RE::MagicItem*>& items);

    /// @brief A readied spell's casting art (its hand effect), a clone that holds no model.
    struct CastingArt {
        RE::NiPointer<RE::Actor> actor;
        RE::ActorMagicCaster* caster = nullptr;
        RE::BGSArtObject* art = nullptr;
    };

    [[nodiscard]] static auto castingArt(RE::Actor& actor) -> std::vector<CastingArt>;

    /// @brief Detaches the actor's casting art whose model is one of `paths` and appends it to `released`.
    static void releaseCastingArt(RE::Actor& actor,
                                  const std::unordered_set<std::string>& paths,
                                  std::vector<CastingArt>& released);

    /// @brief After the purge: sets the art again, which the caster's update clones from the new model.
    static void restoreCastingArt(const std::vector<CastingArt>& released);
};

}
