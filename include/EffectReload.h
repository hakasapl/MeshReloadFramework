#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace MRF {

/**
 * @brief Has playing effects let go of the models a reload loads again and puts them back on the new 3D, keeping their
 * lifetime, target and controller. Main thread, inside MRF::Reload's task.
 *
 * Model effects (hit, script, enchantment art) on a released object, or under a node a rebuilt actor lets go of, are
 * detached and set up again; changed art gets a new clone task. Summon portals still cloning changed art clone again.
 * Shader effects on a released object or with changed addon models are taken down and rebuilt by their own
 * initialization. Impact particles let go of a released root. Left alone: debris (shows the old mesh until it fades),
 * impact particles still cloning or holding their model, decals and weapon blood (they go with the old 3D), menu
 * item previews.
 */
class EffectReload {
public:
    /// @brief A model a playing effect shows: art with its record model, or a shader effect's addon model (path only).
    struct Shown {
        std::string path; // Spelled as streams are registered.
        const RE::TESModel* model = nullptr;
    };

    /// @brief The art of playing and setting-up model effects and of summon portals still cloning, and the addon models
    /// shader effects hold.
    [[nodiscard]] static auto shownModels() -> std::vector<Shown>;

    /// @brief What release() took off, for restore(). Main thread only.
    class Pending {
    public:
        Pending() = default;
        Pending(const Pending&) = delete;
        Pending(Pending&&) noexcept = default;
        auto operator=(const Pending&) -> Pending& = delete;
        auto operator=(Pending&&) noexcept -> Pending& = default;
        ~Pending() = default;

        [[nodiscard]] auto isEmpty() const -> bool
        {
            return m_modelEffects.empty() && m_summons.empty() && m_shaderEffects.empty()
                && m_weaponEnchantments.empty() && m_particles.empty() && m_weaponBlood.empty() && m_decals.empty();
        }

        /// @brief A decal on an object that lets go of its 3D: what a save keeps of it, to put on the new 3D.
        struct Decal {
            RE::NiPointer<RE::TESObjectREFR> reference;
            RE::DECAL_CREATION_DATA data;
            float age = 0;
            float lifetime = 0;
            bool isReleased = false; // Its object let go of its 3D.
        };

        /// @brief Blood on a weapon a rebuilt actor lets go of, put back on the weapon it shows next.
        struct WeaponBlood {
            RE::NiPointer<RE::Actor> actor;
            RE::NiPointer<RE::NiAVObject> weapon; // The weapon it was on, which a rebuild that kept it keeps the blood on.
            bool isFirstPerson = false;
            std::size_t slot = 0; // The biped slot whose part clone is the weapon.
            float alpha = 0;
            float remaining = 0; // Seconds before it starts to fade.
        };

    private:
        friend class EffectReload;

        struct ModelEffect {
            RE::NiPointer<RE::ModelReferenceEffect> effect;
            bool isGivenNewArt = false; // A new clone task, rather than attaching again with the art it kept.
        };

        struct ShaderEffect {
            RE::NiPointer<RE::ShaderReferenceEffect> effect;
            const RE::TESObjectREFR* target = nullptr; // Only compared.
            bool isOnReleasedObject = false;
            bool isOnRebuiltActor = false;
            bool isWeaponEnchantment = false;
            bool isAddonChanged = false;
            bool isTakenDown = false; // Emitters and addon models let go of, for its initialization to rebuild.
            bool didTargetRelease = false; // Its target let go of its 3D or its parts.
        };

        /// @brief An effect on a rebuilt actor whose controller follows the actor's weapon.
        struct WeaponEnchantment {
            RE::NiPointer<RE::ReferenceEffect> effect;
            const RE::TESObjectREFR* actor = nullptr; // Only compared.
        };

        std::vector<ModelEffect> m_modelEffects;
        std::vector<RE::NiPointer<RE::SummonPlacementEffect>> m_summons;
        std::vector<ShaderEffect> m_shaderEffects;
        std::vector<WeaponEnchantment> m_weaponEnchantments;
        std::vector<WeaponBlood> m_weaponBlood;
        std::vector<Decal> m_decals;
        // Impact particles spawned on each released object's root.
        std::unordered_map<const RE::TESObjectREFR*, std::vector<RE::NiPointer<RE::BSTempEffectParticle>>> m_particles;
    };

    struct Result {
        std::size_t effects = 0; // Given new art or new addon models.
        std::size_t movedEffects = 0; // Put back on a reloaded reference.
    };

    /// @brief An object whose reload waits for the audio thread, and the reference count its root drops to once that
    /// thread let go of it.
    struct SoundWait {
        RE::ObjectRefHandle object;
        RE::NiPointer<RE::NiAVObject> root;
        std::uint32_t releasedRefCount = 0;
    };

    /// @brief The nodes each rebuilt actor lets go of (ActorReload::releasedNodes()).
    using ActorNodes = std::unordered_map<const RE::TESObjectREFR*, std::unordered_set<const RE::NiAVObject*>>;

    /// @brief Stops the shader effects' ambient sounds on `objects` from following their root. Returns the count per
    /// object: the audio thread holds the root once per sound and lets go of it asynchronously.
    [[nodiscard]] static auto stopAmbientSounds(const std::vector<RE::NiPointer<RE::TESObjectREFR>>& objects)
        -> std::unordered_map<const RE::TESObjectREFR*,
                              std::uint32_t>;

    /// @brief Has the shader effects' ambient sounds follow the object's 3D again, for one kept after
    /// stopAmbientSounds().
    static void followAmbientSoundsAgain(RE::TESObjectREFR& object);

    /// @brief Whether every root's reference count dropped to its releasedRefCount. A sound that followed an older root
    /// of the object keeps it false, so callers bound the wait.
    [[nodiscard]] static auto areAmbientSoundsReleased(const std::vector<SoundWait>& waits) -> bool;

    /// @brief Before anything is released: model effects detach from `objects` and `actors`' released nodes or let go
    /// of art changed in `paths`, summon portals stop cloning changed art, shader effects on `objects` suspend and ones
    /// with changed addon models are taken down.
    static void release(const std::unordered_set<std::string>& paths,
                        const std::unordered_set<const RE::TESObjectREFR*>& objects,
                        const ActorNodes& actors,
                        Pending& pending);

    /// @brief After the object's Set3D(nullptr) succeeded, before the purge: its shader effects and the impact
    /// particles spawned on it let go of its root.
    static void releaseWithObject(Pending& pending,
                                  const RE::TESObjectREFR& object);

    /// @brief After the actor's parts were removed, before the purge: its weapon enchantments let go of the weapon's
    /// root.
    static void releaseWithActor(Pending& pending,
                                 const RE::Actor& actor);

    /// @brief After the purge, once objects are attached and actors rebuilt: puts everything back, on the kept 3D
    /// where a release failed. Effects with no root yet are retried over later frames. Leaves `pending` empty.
    [[nodiscard]] static auto restore(Pending& pending) -> Result;
};

}
