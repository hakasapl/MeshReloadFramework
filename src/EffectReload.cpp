#include "PCH.h"

#include "EffectReload.h"

#include "Engine.h"
#include "Frame.h"
#include "Paths.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

namespace {

    // ModelReferenceEffect flags CommonLib does not name: finishing (bits 2 and 3) and set up (not saved).
    constexpr std::uint32_t EFFECT_FINISHING_FLAGS = 0xC;
    constexpr std::uint32_t EFFECT_SET_UP_FLAG = 0x10;
    // ShaderReferenceEffect flags CommonLib does not name: initialized, and root changed, which has its next Update
    // build the emitters again on the new root (1.7.99 0x1405E0380).
    constexpr std::uint32_t SHADER_INITIALIZED_FLAG = 0x10;
    constexpr std::uint32_t SHADER_ROOT_CHANGED_FLAG = 0x20;

    /// @brief How many unpaused presents an effect waiting for a root is retried for, about two seconds.
    constexpr unsigned RETRY_FRAMES = 120;

    /// @brief The path of an art object's model, empty without one.
    auto artPath(const RE::BGSArtObject* artObject) -> std::string
    {
        return (artObject != nullptr) ? Paths::model(*artObject) : std::string {};
    }

    /// @brief The paths of the addon models (BGSDebris) a shader effect's initialization demands.
    auto addonPaths(const RE::ShaderReferenceEffect& effect) -> std::vector<std::string>
    {
        std::vector<std::string> paths;
        // Not const: CommonLib's BSSimpleList cannot iterate a const list.
        // NOLINTNEXTLINE(misc-const-correctness)
        auto* const debris = effect.effectData != nullptr ? effect.effectData->data.addonModels : nullptr;
        if (debris == nullptr) {
            return paths;
        }

        for (const auto* const entry : debris->data) {
            if (entry == nullptr || entry->fileName == nullptr) {
                continue;
            }

            if (auto path = Paths::normalize(entry->fileName); !path.empty()) {
                paths.push_back(std::move(path));
            }
        }
        return paths;
    }

    /// @brief Whether the effect's art is built and attached or placed.
    auto isSetUp(const RE::ModelReferenceEffect& effect) -> bool
    {
        return (effect.flags.underlying() & EFFECT_SET_UP_FLAG) != 0;
    }

    /// @brief Whether the effect is set up and neither finished nor finishing.
    auto isPlaying(const RE::ModelReferenceEffect& effect) -> bool
    {
        return isSetUp(effect) && !effect.finished && (effect.flags.underlying() & EFFECT_FINISHING_FLAGS) == 0;
    }

    /// @brief Clears the attached and set-up flags so the setup runs again.
    void clearSetUp(RE::ModelReferenceEffect& effect)
    {
        effect.flags = static_cast<RE::ModelReferenceEffect::Flags>(
            effect.flags.underlying()
            & ~(static_cast<std::uint32_t>(RE::ModelReferenceEffect::Flags::kAttached) | EFFECT_SET_UP_FLAG));
    }

    /// @brief The controller of a weapon enchantment's art or shader, nullptr for any other effect.
    auto weaponEnchantmentControllerOf(const RE::ReferenceEffect& effect) -> RE::WeaponEnchantmentController*
    {
        return skyrim_cast<RE::WeaponEnchantmentController*>(effect.controller);
    }

    /// @brief Whether a node is one of `nodes` or hangs under one of them.
    auto hangsUnder(const RE::NiAVObject* node,
                    const std::unordered_set<const RE::NiAVObject*>& nodes) -> bool
    {
        for (; node != nullptr; node = node->parent) {
            if (nodes.contains(node)) {
                return true;
            }
        }
        return false;
    }

    /// @brief The effect list's reference effects, held so none goes meanwhile. The list is locked only while
    /// collecting.
    auto referenceEffects() -> std::vector<RE::NiPointer<RE::ReferenceEffect>>
    {
        std::vector<RE::NiPointer<RE::ReferenceEffect>> effects;
        auto* const processLists = RE::ProcessLists::GetSingleton();
        if (processLists == nullptr) {
            return effects;
        }

        processLists->ForEachMagicTempEffect(
            [&effects](RE::BSTempEffect* tempEffect) -> RE::BSContainer::ForEachResult {
                if (auto* const effect = tempEffect->As<RE::ReferenceEffect>()) {
                    effects.emplace_back(effect);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        return effects;
    }

    /// @brief Whether the effect list still holds the effect; the engine removes it once it ended.
    auto isListed(const RE::BSTempEffect& effect) -> bool
    {
        auto* const processLists = RE::ProcessLists::GetSingleton();
        if (processLists == nullptr) {
            return false;
        }

        bool isFound = false;
        processLists->ForEachMagicTempEffect(
            [&effect, &isFound](RE::BSTempEffect* tempEffect) -> RE::BSContainer::ForEachResult {
                isFound = tempEffect == &effect;
                return isFound ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
            });
        return isFound;
    }

    /// @brief Detaches the art from its attach root, as DetachImpl and the camera switch do (1.7.99 0x1405D7830).
    void detachEffectArt(RE::ModelReferenceEffect& effect)
    {
        static const REL::Relocation<void (*)(RE::ModelReferenceEffect*)> fn {REL::RelocationID(33871, 34667)};
        fn(&effect);
    }

    /// @brief Removes the light of the light spell whose hit art the effect is, as the spell's end does
    /// (1.7.99 0x1405C94F0). The spell builds it again once the new art is attached.
    void removeSpellLight(const RE::ModelReferenceEffect& effect)
    {
        const auto* const controller = skyrim_cast<RE::ActiveEffectReferenceEffectController*>(effect.controller);
        if (auto* const light = controller != nullptr ? skyrim_cast<RE::LightEffect*>(controller->effect) : nullptr) {
            static const REL::Relocation<void (*)(RE::LightEffect*)> fn {REL::RelocationID(33604, 34380)};
            fn(light);
        }
    }

    /// @brief Replaces `task` with a new clone task of the art, as Init does (1.7.99 0x14025D220). A model effect's
    /// Init also marks the task; a summon portal's does not.
    void giveArtCloneTask(RE::BSTSmartPointer<RE::BGSArtObjectCloneTask>& task,
                          RE::BGSArtObject* artObject,
                          bool shouldMarkTask)
    {
        using Fn = void (*)(RE::BSTSmartPointer<RE::BGSArtObjectCloneTask>*, RE::BGSArtObject*);
        static const REL::Relocation<Fn> createArtCloneTask {REL::RelocationID(16525, 16880)};
        createArtCloneTask(&task, artObject);
        if (shouldMarkTask && task) {
            REL::RelocateMember<std::uint32_t>(task.get(), 0x88)
                |= 1U; // Bit 0 of the flags.
        }
    }

    /// @brief Cancels an art clone task as DetachImpl does, so it lets go of the models it demanded. The effect keeps
    /// the task until giveArtCloneTask() replaces it.
    void cancelArtCloneTask(const RE::BSTSmartPointer<RE::BGSArtObjectCloneTask>& task)
    {
        // IOManager's cancel (1.7.99 0x140FC2D00) and the IOManager (0x14331F570).
        static const REL::Relocation<bool (*)(RE::IOManager*, void*, void*)> cancelTask {
            REL::RelocationID(73901, 75638)};
        static const REL::Relocation<RE::IOManager**> ioManager {REL::RelocationID(524542, 411121)};

        auto* const manager = *ioManager.get();
        if (!task || manager == nullptr) {
            return;
        }

        if (!cancelTask(manager, task.get(), nullptr)) {
            Logger::debug("An art clone task was past cancelling; its model is let go of once the task ends");
        }
    }

    /// @brief Lets go of the animation graph a finished clone started loading, as DetachImpl does first
    /// (1.7.99 0x140556500, 0x140553EB0).
    void releaseAnimationGraph(RE::SimpleAnimationGraphManagerHolder& holder)
    {
        using Fn = void (*)(RE::SimpleAnimationGraphManagerHolder*);
        static const REL::Relocation<Fn> resetAnimationGraph {REL::RelocationID(32235, 32969)};
        static const REL::Relocation<Fn> releaseAnimationGraph {REL::RelocationID(32153, 32897)};
        resetAnimationGraph(&holder);
        releaseAnimationGraph(&holder);
    }

    /// @brief Lets go of a setting-up effect's art as DetachImpl does, but keeps the animation state a save load handed
    /// it (loadGameSubBuffer), which the setup restores on the new art.
    void restartArt(RE::ModelReferenceEffect& effect)
    {
        releaseAnimationGraph(effect);
        cancelArtCloneTask(effect.cloneTask);
        if (effect.artObject3D) {
            if (effect.flags.any(RE::ModelReferenceEffect::Flags::kAttached)) {
                detachEffectArt(effect);
            } else if (auto* const parent = effect.artObject3D->parent) {
                parent->DetachChild(effect.artObject3D.get());
            }

            effect.artObject3D.reset();
        }
        clearSetUp(effect);
    }

    /// @brief Lets go of what a shader effect built on its attach root, as DetachImpl does: particle emitters, addon
    /// models and their model database handles.
    void takeDown(RE::ShaderReferenceEffect& effect)
    {
        // TESEffectShader's removal of an emitter from its particle shader property (1.7.99 0x14026C030).
        using Fn = void (*)(RE::TESEffectShader*, RE::BSParticleShaderObjectEmitter*);
        static const REL::Relocation<Fn> removeParticleEmitter {REL::RelocationID(16943, 17327)};

        if (effect.effectData != nullptr) {
            for (auto& particleShader : effect.particleShaders) {
                if (!particleShader.particleEmitter) {
                    continue;
                }

                removeParticleEmitter(effect.effectData, particleShader.particleEmitter.get());
                particleShader.particleEmitter.reset();
            }
        }

        for (const auto& addon : effect.addonObjects) {
            if (addon && addon->parent != nullptr) {
                addon->parent->DetachChild(addon.get());
            }
        }
        effect.addonObjects.clear();

        for (const auto& handle : effect.modelHandles) {
            Engine::releaseModelHandle(handle.get());
        }
        effect.modelHandles.clear();
    }

    /// @brief Builds what takeDown() let go of again with the effect's own initialization (1.7.99 0x1405E0550). False
    /// when the effect has no shader or no root yet and was left as it was.
    auto rebuild(RE::ShaderReferenceEffect& effect) -> bool
    {
        static const REL::Relocation<void (*)(RE::ShaderReferenceEffect*)> initShaderEffect {
            REL::RelocationID(34132, 34934)};

        // Its own Update initializes it; a second run would leave the first emitters registered with the particle
        // property.
        if ((effect.flags.underlying() & SHADER_INITIALIZED_FLAG) == 0U) {
            return true;
        }

        if (effect.effectData == nullptr || effect.GetAttachRoot() == nullptr) {
            return false;
        }

        initShaderEffect(&effect);
        // Otherwise the next Update builds the emitters once more.
        effect.flags
            = static_cast<RE::ShaderReferenceEffect::Flag>(effect.flags.underlying() & ~SHADER_ROOT_CHANGED_FLAG);
        return true;
    }

    constexpr unsigned BLOOD_WAIT_FRAMES = 10; // Presents blood waits for its weapon, which the player gets a frame later.

    /// @brief Puts blood back on the weapon the actor's biped slot shows now, as a hit does: the effect for the weapon,
    /// the blood's alpha, and the time it had left (1.7.99 0x1404B5B30, 0x1404B5FB0). Waits a few presents for a weapon
    /// that attaches later.
    void putBloodBack(EffectReload::Pending::WeaponBlood blood,
                      unsigned framesLeft)
    {
        using GetFn = RE::BSTempEffectWeaponBlood* (*)(RE::NiAVObject*);
        using AddFn = void (*)(RE::BSTempEffectWeaponBlood*, float);
        static const REL::Relocation<GetFn> getOrCreate {REL::RelocationID(29302, 30153)};
        static const REL::Relocation<AddFn> addBlood {REL::RelocationID(29306, 30157)};

        const auto& biped = blood.actor->GetBiped(blood.isFirstPerson);
        auto* const weapon = biped && blood.slot < std::size(biped->objects) ? biped->objects[blood.slot].partClone.get() : nullptr;
        if (weapon == blood.weapon.get()) {
            return; // The rebuild kept the weapon, and the blood on it.
        }
        if (weapon == nullptr || weapon->parent == nullptr) {
            if (framesLeft != 0U && Frame::isHooked()) {
                Frame::addTask([blood = std::move(blood), framesLeft] mutable -> void { putBloodBack(std::move(blood), framesLeft - 1); });
            }
            return;
        }
        if (auto* const effect = getOrCreate(weapon)) {
            addBlood(effect, blood.alpha);
            effect->lifetime = effect->age + blood.remaining;
        }
    }

    /// @brief The simple decals on the given 3Ds: the ones the decal manager has yet to build, which it adds to its
    /// list under a spin lock (1.7.99 0x1401FF100), and the built ones, which the decal node beside the shape they are
    /// on keeps.
    auto simpleDecals(const std::vector<RE::NiAVObject*>& roots) -> std::vector<RE::NiPointer<RE::BSTempEffectSimpleDecal>>
    {
        std::vector<RE::NiPointer<RE::BSTempEffectSimpleDecal>> found;
        std::unordered_set<const RE::BSTempEffectSimpleDecal*> seen;
        const auto add = [&](RE::BSTempEffect* effect) -> void {
            auto* const decal = effect != nullptr ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect) : nullptr;
            if (decal != nullptr && seen.insert(decal).second) {
                found.emplace_back(decal);
            }
        };

        if (auto* const manager = RE::BGSDecalManager::GetSingleton()) {
            static const REL::Relocation<volatile long*> lock {REL::RelocationID(514413, 400560)};
            while (_InterlockedCompareExchange(lock.get(), 1, 0) != 0) {
                std::this_thread::yield();
            }
            for (const auto& effect : manager->decals) {
                add(effect.get());
            }
            _InterlockedExchange(lock.get(), 0);
            // Built ones, on the decal nodes the manager keeps (1.7.99 0x1404B1EC0).
            for (const auto& node : manager->decalNodes) {
                if (node) {
                    for (const auto& effect : node->GetRuntimeData().decals) {
                        add(effect.get());
                    }
                }
            }
        }

        std::vector<RE::NiAVObject*> pending(roots);
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            auto* const node = object != nullptr ? object->AsNode() : nullptr;
            if (node == nullptr) {
                continue;
            }
            if (auto* const decalNode = netimmerse_cast<RE::BGSDecalNode*>(node)) {
                for (const auto& effect : decalNode->GetRuntimeData().decals) {
                    add(effect.get());
                }
                continue;
            }
            for (const auto& child : node->GetChildren()) {
                pending.push_back(child.get());
            }
        }
        return found;
    }

    /// @brief Puts a decal back on its object's new 3D, as a game load puts a saved one (1.7.99 0x140200160): forced
    /// past the distance gate, onto every shape it reaches. The decals it makes keep the old one's age and lifetime.
    /// Waits for a 3D still loading.
    void putDecalBack(EffectReload::Pending::Decal decal,
                      unsigned framesLeft)
    {
        auto* const manager = RE::BGSDecalManager::GetSingleton();
        const auto& reference = decal.reference;
        if (manager == nullptr || reference->IsDeleted() || reference->IsDisabled()) {
            return;
        }
        auto* const root = reference->Get3D();
        if (root == nullptr) {
            if (framesLeft != 0U && Frame::isHooked()) {
                Frame::addTask([decal = std::move(decal), framesLeft] mutable -> void { putDecalBack(std::move(decal), framesLeft - 1); });
            }
            return;
        }

        std::unordered_set<const RE::BSTempEffectSimpleDecal*> before;
        for (const auto& existing : simpleDecals({root})) {
            before.insert(existing.get());
        }
        decal.data.avObj = RE::NiPointer<RE::NiAVObject>(root);
        manager->ApplyDecal(decal.data, true, nullptr);
        decal.data.avObj.reset();
        for (const auto& added : simpleDecals({root})) {
            if (!before.contains(added.get())) {
                added->age = decal.age;
                added->lifetime = decal.lifetime;
            }
        }
    }

    /// @brief Effects waiting for a root: the player's weapons attach a frame after the rebuild, an NPC's helmet or
    /// weapon loads in the background, a hazard shows itself at its own update.
    struct WaitingEffects {
        std::vector<RE::NiPointer<RE::ReferenceEffect>>
            art; // Weapon enchantment art whose controller has no weapon yet.
        std::vector<RE::NiPointer<RE::ShaderReferenceEffect>> shaders; // Taken down, with no root to rebuild on.
    };

    /// @brief After each present, asks the waiting weapon enchantments' controllers for the weapon (a controller looks
    /// for it only when asked for its root) and rebuilds the waiting shaders that have a root. Paused presents count no
    /// attempt; ended effects are dropped.
    void attachEffectsLater(const std::shared_ptr<WaitingEffects>& waiting,
                            unsigned attemptsLeft)
    {
        if (attemptsLeft == 0U) {
            Logger::info("{} effects found no root to go back on; they show again once the effect starts again",
                         waiting->art.size() + waiting->shaders.size());
            return;
        }

        try {
            Frame::addTask([waiting, attemptsLeft] -> void {
                try {
                    auto* const ui = RE::UI::GetSingleton();
                    if (ui && ui->GameIsPaused()) {
                        attachEffectsLater(waiting, attemptsLeft);
                        return;
                    }

                    std::erase_if(waiting->art, [](const RE::NiPointer<RE::ReferenceEffect>& effect) -> bool {
                        auto* const controller = isListed(*effect) ? weaponEnchantmentControllerOf(*effect) : nullptr;
                        if (!controller) {
                            return true;
                        }

                        std::ignore = controller->GetAttachRoot();
                        return static_cast<bool>(controller->attachRoot);
                    });
                    std::erase_if(waiting->shaders, [](const RE::NiPointer<RE::ShaderReferenceEffect>& effect) -> bool {
                        return !isListed(*effect) || rebuild(*effect);
                    });

                    if (!waiting->art.empty() || !waiting->shaders.empty()) {
                        attachEffectsLater(waiting, attemptsLeft - 1);
                    }
                } catch (const std::exception& e) {
                    Logger::error("The effects that wait for a root are not put back: {}", e.what());
                }
            });
        } catch (const std::exception& e) {
            Logger::error("The effects that wait for a root are not put back: {}", e.what());
        }
    }

}

auto EffectReload::shownModels() -> std::vector<EffectReload::Shown>
{
    std::vector<Shown> models;
    const auto addArt = [&models](const RE::BGSArtObject* artObject) -> void {
        auto path = artPath(artObject);
        if (!path.empty()) {
            models.push_back({.path = std::move(path), .model = artObject});
        }
    };

    for (const auto& effect : referenceEffects()) {
        if (const auto* const modelEffect = effect->As<RE::ModelReferenceEffect>()) {
            // A finishing effect keeps the art it shows until it ends.
            if (!isSetUp(*modelEffect) || isPlaying(*modelEffect)) {
                addArt(modelEffect->artObject);
            }
        } else if (const auto* const summon = effect->As<RE::SummonPlacementEffect>()) {
            if (summon->cloneTask || summon->artObject3D) {
                addArt(summon->artObject);
            }
        } else if (const auto* const shaderEffect = effect->As<RE::ShaderReferenceEffect>()) {
            if (shaderEffect->modelHandles.empty()) {
                continue;
            }

            for (auto& path : addonPaths(*shaderEffect)) {
                models.push_back({.path = std::move(path)});
            }
        }
    }
    return models;
}

auto EffectReload::stopAmbientSounds(const std::vector<RE::NiPointer<RE::TESObjectREFR>>& objects)
    -> std::unordered_map<const RE::TESObjectREFR*,
                          std::uint32_t>
{
    std::unordered_map<const RE::TESObjectREFR*, std::uint32_t> stopped;
    if (objects.empty()) {
        return stopped;
    }

    // Sounding shader effects by target; their Init has the sound follow the target's root.
    std::unordered_map<const RE::TESObjectREFR*, std::vector<RE::NiPointer<RE::ShaderReferenceEffect>>> sounding;
    for (const auto& effect : referenceEffects()) {
        auto* const shaderEffect = effect->As<RE::ShaderReferenceEffect>();
        if (shaderEffect == nullptr || !shaderEffect->soundHandle.IsValid()) {
            continue;
        }

        if (const auto target = shaderEffect->target.get()) {
            sounding[target.get()].emplace_back(shaderEffect);
        }
    }

    for (const auto& object : objects) {
        const auto found = object ? sounding.find(object.get()) : sounding.end();
        if (found == sounding.end() || object->Get3D() == nullptr) {
            continue;
        }

        for (const auto& effect : found->second) {
            Engine::stopFollowing(effect->soundHandle);
        }
        stopped[object.get()] += static_cast<std::uint32_t>(found->second.size());
    }
    return stopped;
}

void EffectReload::followAmbientSoundsAgain(RE::TESObjectREFR& object)
{
    auto* const root = object.Get3D();
    if (root == nullptr) {
        return;
    }

    for (const auto& effect : referenceEffects()) {
        auto* const shaderEffect = effect->As<RE::ShaderReferenceEffect>();
        const auto target = shaderEffect != nullptr ? shaderEffect->target.get() : nullptr;
        if (target.get() == &object && shaderEffect->soundHandle.IsValid()) {
            shaderEffect->soundHandle.SetObjectToFollow(root);
        }
    }
}

auto EffectReload::areAmbientSoundsReleased(const std::vector<SoundWait>& waits) -> bool
{
    return std::ranges::all_of(waits, [](const SoundWait& wait) -> bool {
        return !wait.root || wait.root->GetRefCount() <= wait.releasedRefCount;
    });
}

void EffectReload::release(const std::unordered_set<std::string>& paths,
                           const std::unordered_set<const RE::TESObjectREFR*>& objects,
                           const ActorNodes& actors,
                           Pending& pending)
{
    const auto isChanged = [&paths](const std::string& path) -> bool { return !path.empty() && paths.contains(path); };

    for (const auto& effect : referenceEffects()) {
        const auto target = effect->target.get();
        const RE::TESObjectREFR* const reference = target.get();
        const bool isOnObject = reference != nullptr && objects.contains(reference);
        const auto actorFound = reference != nullptr ? actors.find(reference) : actors.end();
        const bool isOnActor = actorFound != actors.end();
        // Its root is the weapon's clone, or the weapon node above it when the shader wants blood geometry the weapon
        // lacks (1.7.99 0x1405DCD70, 0x141517790), so either can hang under the other.
        const auto* const weaponController = isOnActor ? weaponEnchantmentControllerOf(*effect) : nullptr;
        const auto* const weaponRoot = weaponController != nullptr ? weaponController->attachRoot.get() : nullptr;
        const bool isWeaponEnchantment = weaponRoot != nullptr
            && (hangsUnder(weaponRoot, actorFound->second)
                || std::ranges::any_of(actorFound->second, [weaponRoot](const RE::NiAVObject* node) -> bool {
                       return hangsUnder(node, {weaponRoot});
                   }));
        if (isWeaponEnchantment) {
            pending.m_weaponEnchantments.push_back({.effect = effect, .actor = reference});
        }

        if (auto* const modelEffect = effect->As<RE::ModelReferenceEffect>()) {
            const auto path = artPath(modelEffect->artObject);
            if (!isSetUp(*modelEffect)) {
                // Its clone task holds the old model, which the database would serve a playing effect sharing the art.
                // It has no light yet: the spell builds one once every hit effect is attached.
                if (!isChanged(path)) {
                    continue;
                }

                restartArt(*modelEffect);
                pending.m_modelEffects.push_back({
                    .effect = RE::NiPointer<RE::ModelReferenceEffect>(modelEffect),
                    .isGivenNewArt = true,
                });
                continue;
            }

            // An effect holds the node it is attached to, so every attached one on a released object detaches, a
            // finishing one too. On a rebuilt actor only art under a released node does; the skeleton stays.
            const bool isArtChanged = isPlaying(*modelEffect) && isChanged(path);
            const bool isOnReleasedNode
                = isOnObject || (isOnActor && hangsUnder(modelEffect->artObject3D.get(), actorFound->second));
            const bool isOnReloadedReference
                = isOnReleasedNode && modelEffect->flags.any(RE::ModelReferenceEffect::Flags::kAttached);
            if (!isArtChanged && !isOnReloadedReference) {
                continue;
            }

            if (isArtChanged) {
                removeSpellLight(*modelEffect);
                modelEffect->DetachImpl();
            } else {
                detachEffectArt(*modelEffect);
            }
            clearSetUp(*modelEffect);
            pending.m_modelEffects.push_back({
                .effect = RE::NiPointer<RE::ModelReferenceEffect>(modelEffect),
                .isGivenNewArt = isArtChanged,
            });
            continue;
        }

        if (auto* const summon = effect->As<RE::SummonPlacementEffect>()) {
            if (!isChanged(artPath(summon->artObject))) {
                continue;
            }

            // A portal still cloning stops; one showing its art lets go of the clone and its graph. Its setup takes the
            // new clone from the task restore() gives it, at its location, and builds the graph again (1.7.99
            // 0x1405E4C80): the portal's animation starts over, its lifetime stays.
            releaseAnimationGraph(*summon);
            if (summon->cloneTask) {
                cancelArtCloneTask(summon->cloneTask);
            } else if (summon->artObject3D) {
                if (auto* const parent = summon->artObject3D->parent) {
                    parent->DetachChild(summon->artObject3D.get());
                }
                summon->artObject3D.reset();
            } else {
                continue;
            }
            pending.m_summons.emplace_back(summon);
            continue;
        }

        auto* const shaderEffect = effect->As<RE::ShaderReferenceEffect>();
        if (shaderEffect == nullptr) {
            continue;
        }

        // Only the addon models an effect holds can be reloaded.
        const auto addons
            = shaderEffect->modelHandles.empty() ? std::vector<std::string> {} : addonPaths(*shaderEffect);
        const bool isAddonChanged = std::ranges::any_of(addons, isChanged);
        if (!isOnObject && !isOnActor && !isAddonChanged) {
            continue;
        }

        Pending::ShaderEffect entry {
            .effect = RE::NiPointer<RE::ShaderReferenceEffect>(shaderEffect),
            .target = reference,
            .isOnReleasedObject = isOnObject,
            .isOnRebuiltActor = isOnActor,
            .isWeaponEnchantment = isWeaponEnchantment,
            .isAddonChanged = isAddonChanged,
        };
        if (isOnObject) {
            // The membrane comes off the old geometry, as when an actor's parts are removed; the rest goes in
            // releaseWithObject().
            shaderEffect->Suspend();
        } else if (isAddonChanged) {
            // The addon models hang under the actor's skeleton or the target's 3D, which this pass keeps.
            takeDown(*shaderEffect);
            entry.isTakenDown = true;
        }
        pending.m_shaderEffects.push_back(std::move(entry));
    }

    // Blood on a weapon a rebuilt actor lets go of: the part's removal clears it (1.7.99 0x140218000), and restore()
    // puts it back on the new weapon with what was left of it (0x1404B5B30, 0x1404B5FB0).
    if (auto* const lists = RE::ProcessLists::GetSingleton(); lists != nullptr && !actors.empty()) {
        const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
        for (const auto& tempEffect : lists->globalTempEffects) {
            auto* const blood = tempEffect ? skyrim_cast<RE::BSTempEffectWeaponBlood*>(tempEffect.get()) : nullptr;
            if (blood == nullptr || !blood->weapon3D) {
                continue;
            }
            for (const auto& [reference, nodes] : actors) {
                if (!hangsUnder(blood->weapon3D.get(), nodes)) {
                    continue;
                }
                auto* const actor = const_cast<RE::Actor*>(reference->As<RE::Actor>()); // NOLINT(cppcoreguidelines-pro-type-const-cast)
                for (const bool isFirstPerson : {false, true}) {
                    const auto& biped = actor != nullptr ? actor->GetBiped(isFirstPerson) : nullptr;
                    if (!biped) {
                        continue;
                    }
                    for (std::size_t slot = 0; slot < std::size(biped->objects); slot++) {
                        if (biped->objects[slot].partClone.get() == blood->weapon3D.get()) {
                            pending.m_weaponBlood.push_back({
                                .actor = RE::NiPointer<RE::Actor>(actor),
                                .weapon = blood->weapon3D,
                                .isFirstPerson = isFirstPerson,
                                .slot = slot,
                                .alpha = blood->alphaThreshold,
                                .remaining = std::max(blood->lifetime - blood->age, 0.0F),
                            });
                        }
                    }
                }
            }
        }
    }

    // An impact particle holds its spawn node, which is the root of a static the impact hit.
    std::unordered_map<const RE::NiAVObject*, const RE::TESObjectREFR*> roots;
    for (const auto* const object : objects) {
        if (const auto* const root = object != nullptr ? object->Get3D() : nullptr) {
            roots.emplace(root, object);
        }
    }

    // Decals on those objects: what a save keeps of each (1.7.99 0x1404B3BE0), which restore() puts on the new 3D as a
    // game load does (0x1404B4240). A hit leaves one decal per shape it reached; it is applied once, onto every shape
    // of the new model it reaches, as the impact did (0x140642700).
    if (!roots.empty()) {
        using FillFn = void (*)(RE::BSTempEffectSimpleDecal*, RE::DECAL_CREATION_DATA*);
        static const REL::Relocation<FillFn> fill {REL::RelocationID(29263, 30118)};
        std::vector<RE::NiAVObject*> rootList;
        for (const auto& [root, object] : roots) {
            rootList.push_back(const_cast<RE::NiAVObject*>(root)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
        }
        for (const auto& decal : simpleDecals(rootList)) {
            auto found = roots.end();
            for (const RE::NiAVObject* node = decal->avShape.get(); node != nullptr && found == roots.end(); node = node->parent) {
                found = roots.find(node);
            }
            if (found == roots.end()) {
                continue;
            }
            RE::DECAL_CREATION_DATA data;
            fill(decal.get(), &data);
            data.avObj.reset(); // The old 3D.
            data.unkC0 = 0;     // Every shape, not the old model's.
            data.unkB6 = 0;     // As the load sets them: no distance gate, and the angle the decals share stays.
            data.unkBB = 1;
            data.unkBE = 1;
            auto* const reference = const_cast<RE::TESObjectREFR*>(found->second); // NOLINT(cppcoreguidelines-pro-type-const-cast)
            const bool isSameHit = std::ranges::any_of(pending.m_decals, [&](const auto& kept) -> bool {
                return kept.reference.get() == reference && kept.data.texSet == data.texSet && kept.data.texSet2 == data.texSet2
                    && kept.data.origin == data.origin && kept.data.direction == data.direction
                    && kept.data.width == data.width && kept.data.height == data.height;
            });
            if (!isSameHit) {
                pending.m_decals.push_back({
                    .reference = RE::NiPointer<RE::TESObjectREFR>(reference),
                    .data = std::move(data),
                    .age = decal->age,
                    .lifetime = decal->lifetime,
                });
            }
        }
    }

    auto* const processLists = RE::ProcessLists::GetSingleton();
    if (roots.empty() || processLists == nullptr) {
        return;
    }

    const RE::BSSpinLockGuard locker(processLists->globalEffectsLock);
    for (const auto& tempEffect : processLists->globalTempEffects) {
        auto* const particle = tempEffect ? tempEffect->As<RE::BSTempEffectParticle>() : nullptr;
        if (particle == nullptr || !particle->spawnNode) {
            continue;
        }

        if (const auto found = roots.find(particle->spawnNode.get()); found != roots.end()) {
            pending.m_particles[found->second].emplace_back(particle);
        }
    }
}

void EffectReload::releaseWithObject(Pending& pending,
                                     const RE::TESObjectREFR& object)
{
    // With the object's 3D gone, the position update lets go of the root and marks it changed.
    for (auto& entry : pending.m_shaderEffects) {
        if (entry.target != &object || !entry.isOnReleasedObject) {
            continue;
        }

        entry.effect->UpdatePosition();
        takeDown(*entry.effect);
        entry.isTakenDown = true;
        entry.didTargetRelease = true;
    }

    for (auto& decal : pending.m_decals) {
        decal.isReleased = decal.isReleased || decal.reference.get() == &object;
    }

    // As a particle's own update lets go of a spawn node nothing else holds; the particle stays in place. The effects'
    // update holds this lock (1.7.99 0x140784C10).
    if (const auto found = pending.m_particles.find(&object); found != pending.m_particles.end()) {
        if (auto* const processLists = RE::ProcessLists::GetSingleton()) {
            const RE::BSSpinLockGuard locker(processLists->globalEffectsLock);
            for (const auto& particle : found->second) {
                particle->spawnNode.reset();
            }
        }
        pending.m_particles.erase(found);
    }
}

void EffectReload::releaseWithActor(Pending& pending,
                                    const RE::Actor& actor)
{
    const RE::TESObjectREFR* const reference = &actor;

    // The controller is ready to attach while it holds any root, however old (1.7.99 0x1405DCD30). Without one the
    // setup waits for the weapon its GetAttachRoot finds next (0x1405DCAA0).
    for (const auto& entry : pending.m_weaponEnchantments) {
        if (entry.actor != reference) {
            continue;
        }

        if (auto* const controller = weaponEnchantmentControllerOf(*entry.effect)) {
            controller->attachRoot.reset();
        }
    }

    for (auto& entry : pending.m_shaderEffects) {
        if (entry.target != reference) {
            continue;
        }

        entry.didTargetRelease = true;
        if (!entry.isWeaponEnchantment) {
            continue;
        }

        // The position update asks the controller for the root: the weapon the actor kept, or none, in which case the
        // effect lets go of the old root and what was built on it.
        entry.effect->UpdatePosition();
        if (entry.effect->targetRoot || entry.isTakenDown) {
            continue;
        }

        takeDown(*entry.effect);
        entry.isTakenDown = true;
    }
}

auto EffectReload::restore(Pending& pending) -> EffectReload::Result
{
    Result result;

    // The controllers find the weapon the actor shows now. An NPC's comes with the rebuild, the player's a frame later
    // (PlayerCharacter::Update, 1.7.99 0x140744FA0).
    for (const auto& entry : pending.m_weaponEnchantments) {
        if (auto* const controller = weaponEnchantmentControllerOf(*entry.effect)) {
            std::ignore = controller->GetAttachRoot();
        }
    }

    const auto waiting = std::make_shared<WaitingEffects>();

    // Every shader effect resumes this frame (Resume ignores one not suspended). One whose object loaded no 3D ends at
    // its next Update, as when its target loses its 3D.
    for (const auto& entry : pending.m_shaderEffects) {
        auto& effect = *entry.effect;
        if (entry.isTakenDown) {
            if (rebuild(effect)) {
                if (entry.isAddonChanged) {
                    result.effects++;
                }
            } else {
                waiting->shaders.push_back(entry.effect);
            }
        }

        if (entry.isOnReleasedObject && entry.didTargetRelease && effect.soundHandle.IsValid()) {
            const auto target = effect.target.get();
            if (auto* const root = target ? target->Get3D() : nullptr) {
                effect.soundHandle.SetObjectToFollow(root);
            }
        }

        effect.Resume();
        if (entry.didTargetRelease) {
            result.movedEffects++;
        }
    }

    // Set up again on the targets' current 3D; Update retries the setup until it finishes, as while the controller is
    // not ready to attach. Changed art first gets the clone task Init gives; Init's lifetime steps are skipped.
    for (const auto& [effect, isGivenNewArt] : pending.m_modelEffects) {
        if (isGivenNewArt) {
            giveArtCloneTask(effect->cloneTask, effect->artObject, true);
            result.effects++;
        } else {
            result.movedEffects++;
        }

        // The setup Update runs (1.7.99 0x1405D79A0).
        static const REL::Relocation<bool (*)(RE::ModelReferenceEffect*)> setUpEffect {
            REL::RelocationID(33873, 34669)};
        std::ignore = setUpEffect(effect.get());
    }

    for (const auto& summon : pending.m_summons) {
        giveArtCloneTask(summon->cloneTask, summon->artObject, false);
        result.effects++;
    }

    for (const auto& entry : pending.m_weaponEnchantments) {
        const auto* const controller = weaponEnchantmentControllerOf(*entry.effect);
        if (controller != nullptr && !controller->attachRoot
            && (entry.effect->As<RE::ModelReferenceEffect>() != nullptr)) {
            waiting->art.push_back(entry.effect);
        }
    }

    if (!waiting->art.empty() || !waiting->shaders.empty()) {
        if (Frame::isHooked()) {
            attachEffectsLater(waiting, RETRY_FRAMES);
        } else {
            Logger::info("{} effects wait for a root to go back on: the frame hook is not installed",
                         waiting->art.size() + waiting->shaders.size());
        }
    }

    for (auto& blood : pending.m_weaponBlood) {
        putBloodBack(std::move(blood), BLOOD_WAIT_FRAMES);
    }
    for (auto& decal : pending.m_decals) {
        if (decal.isReleased) {
            putDecalBack(std::move(decal), RETRY_FRAMES);
            result.effects++;
        }
    }

    pending = Pending {};
    return result;
}

}
