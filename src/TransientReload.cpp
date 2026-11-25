#include "PCH.h"

#include "TransientReload.h"

#include "Engine.h"
#include "HolderReload.h"
#include "Paths.h"

#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace MRF {

namespace {

    // MiddleHighProcessData's clone reserver for the projectile of the actor's ammo (1.7.99 0x1407272F0): {master,
    // count, reference count at +0xC}. Its release removes the pool entry with its last reserver (0x140222340).
    constexpr std::ptrdiff_t CLONE_RESERVER_OFFSET = 0x278;

    /// @brief The model database's master of a path, loaded now; nullptr when it does not load.
    auto demand(const std::string& path) -> RE::NiPointer<RE::NiNode>
    {
        RE::NiPointer<RE::NiNode> model;
        if (RE::BSModelDB::Demand(path.c_str(), model, {}) != RE::BSResource::ErrorCode::kNone) {
            model.reset();
        }
        return model;
    }

    auto cloneOf(RE::NiNode& master) -> RE::NiPointer<RE::NiAVObject>
    {
        return RE::NiPointer<RE::NiAVObject>(netimmerse_cast<RE::NiAVObject*>(master.Clone()));
    }

    /// @brief The motion type of the first rigid body under a 3D, none without one.
    auto motionTypeOf(RE::NiAVObject* root) -> std::optional<RE::hkpMotion::MotionType>
    {
        std::vector<RE::NiAVObject*> pending;
        if (root != nullptr) {
            pending.push_back(root);
        }
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            auto* const collision = object->collisionObject
                ? skyrim_cast<RE::bhkNiCollisionObject*>(object->collisionObject.get())
                : nullptr;
            auto* const body = collision != nullptr && collision->body ? skyrim_cast<RE::bhkRigidBody*>(collision->body.get())
                                                                        : nullptr;
            auto* const entity = body != nullptr ? static_cast<RE::hkpRigidBody*>(body->referencedObject.get()) : nullptr;
            if (entity != nullptr) {
                return entity->motion.type.get();
            }
            if (auto* const node = object->AsNode()) {
                for (const auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return std::nullopt;
    }

    /// @brief Takes the collision out of a clone, as the arrow impact does before it attaches the arrow to a bone
    /// (1.7.99 0x140404FF0 nulls each node's collision object).
    void stripCollision(RE::NiAVObject& root)
    {
        std::vector<RE::NiAVObject*> pending {&root};
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            object->collisionObject.reset();
            if (auto* const node = object->AsNode()) {
                for (const auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
    }

    /// @brief Moves a light node under the new 3D: its "AttachLight" node, else its root, as the projectile's light is
    /// made (1.7.99 0x140274390).
    void moveLight(RE::NiAVObject* light,
                   RE::NiAVObject& root)
    {
        if (light == nullptr) {
            return;
        }
        static const RE::BSFixedString attachLight("AttachLight");
        auto* const attach = root.GetObjectByName(attachLight);
        auto* const parent = attach != nullptr && attach->AsNode() != nullptr ? attach->AsNode() : root.AsNode();
        if (parent == nullptr || light->parent == parent) {
            return;
        }
        const RE::NiPointer<RE::NiAVObject> held(light);
        if (light->parent != nullptr) {
            light->parent->DetachChild(light);
        }
        parent->AttachChild(light, true);
    }

    /// @brief Lets go of the reference's animation graph as Set3D(nullptr) does (1.7.99 0x1402EAD30): the active graph's
    /// sinks get its GraphDeleting event, the holder lets go of the manager (0x140553EB0) and the garbage collector takes
    /// it (0x14064DE10). Set3D with a new 3D keeps the graph, which goes on driving the nodes it was built on.
    void releaseAnimationGraph(RE::TESObjectREFR& reference)
    {
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
        if (!reference.GetAnimationGraphManager(manager) || !manager) {
            return;
        }
        {
            auto& data = manager->GetRuntimeData();
            const RE::BSSpinLockGuard locker(data.updateLock);
            if (data.activeGraph < manager->graphs.size()) {
                if (const auto& graph = manager->graphs[data.activeGraph]) {
                    const RE::BSAnimationGraphEvent event {
                        .tag = RE::FixedStrings::GetSingleton()->graphDeleting,
                        .holder = &reference,
                        .payload = RE::BSFixedString(),
                    };
                    graph->GetEventSource<RE::BSAnimationGraphEvent>()->SendEvent(&event);
                }
            }
        }
        using ReleaseFn = void (*)(RE::IAnimationGraphManagerHolder*);
        static const REL::Relocation<ReleaseFn> release {REL::RelocationID(32153, 32897)};
        release(&reference);
        using CollectFn = void (*)(RE::GarbageCollector*, RE::BSTSmartPointer<RE::BSAnimationGraphManager>*);
        static const REL::Relocation<CollectFn> collect {REL::RelocationID(35494, 36461)};
        if (auto* const collector = RE::GarbageCollector::GetSingleton()) {
            collect(collector, &manager);
        }
    }

    /// @brief Sets up the animation of the reference's 3D as Load3D does once it set the 3D (1.7.99 0x1402FCFF0): the
    /// graphs the model's behavior data names are loaded and bound to it, or its controller sequences start.
    void setUpAnimation(RE::TESObjectREFR& reference)
    {
        static const REL::Relocation<void (*)(RE::TESObjectREFR*)> setUp {REL::RelocationID(19709, 20103)};
        setUp(&reference);
    }

    /// @brief Shows a fresh clone of the reference's base in place of its 3D, with what follows the 3D moved along.
    /// False when the reference keeps its old 3D (no clone, or another thread held its lock).
    auto swap3D(RE::TESObjectREFR& reference) -> bool
    {
        auto* const base = reference.GetBaseObject();
        auto* const old = reference.Get3D();
        if (base == nullptr || old == nullptr) {
            return false;
        }

        const RE::NiPointer<RE::NiAVObject> keep(old);
        const RE::NiPointer<RE::NiAVObject> fresh(base->Clone3D(&reference, false));
        if (!fresh) {
            return false;
        }

        // A projectile in flight is keyframed, a stuck arrow fixed or keyframed to what it hit (1.7.99 0x1407F4140).
        if (const auto motion = motionTypeOf(old)) {
            std::ignore = fresh->SetMotionType(*motion, true, false, true);
        }

        // Set3D with an old 3D detaches it, copies its local transform and scale to the new root and attaches that to
        // the same parent (1.7.99 0x1402EAD30); a projectile's override leaves its launch done while given a node. It
        // needs a fade node root (0x1402EB804): a model without one shows under the old root instead, which stays.
        // A graph (a fireball's BeginLoopEnd) points at the old 3D's nodes, which go with it: it is let go of while
        // `keep` holds them, and the new 3D gets its own, as at a launch. Under a kept root, whose behavior data is the
        // old model's, it gets none.
        const bool isFadeRoot = fresh->AsFadeNode() != nullptr;
        if (isFadeRoot) {
            Engine::setReference3D(reference, fresh.get());
            if (reference.Get3D() != fresh.get()) {
                return false;
            }
            releaseAnimationGraph(reference);
            setUpAnimation(reference);
        } else {
            auto* const root = old->AsNode();
            if (root == nullptr) {
                return false;
            }
            releaseAnimationGraph(reference);
            for (std::uint16_t i = root->GetChildren().capacity(); i-- > 0;) {
                root->DetachChildAt(i);
            }
            root->AttachChild(fresh.get(), true);
        }
        auto& shown = isFadeRoot ? *fresh : *old;

        if (auto* const projectile = reference.As<RE::Projectile>()) {
            auto& data = projectile->GetProjectileRuntimeData();
            // CommonLib types it a BSLight; it is the NiPointLight the projectile made (1.7.99 0x140274390).
            moveLight(reinterpret_cast<RE::NiAVObject*>(data.light.get()), *fresh); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
            data.sndHandle.SetObjectToFollow(&shown);
            data.sndCountdown.SetObjectToFollow(&shown);
        } else if (auto* const explosion = skyrim_cast<RE::Explosion*>(&reference)) {
            auto& data = explosion->GetExplosionRuntimeData();
            moveLight(data.light.get(), *fresh);
            data.sound01.SetObjectToFollow(&shown);
            data.sound02.SetObjectToFollow(&shown);
        }

        // The old 3D's havok went with it (DetachHavok in Set3D); this links the projectile's phantom, or sets the
        // explosion's flag back on, as the launch does.
        if (isFadeRoot) {
            reference.InitHavok();
        }
        RE::NiTimeController::StartAnimations(fresh.get());
        RE::NiUpdateData update;
        shown.Update(update);
        return true;
    }

    /// @brief The first node under a 3D whose collision is a rigid body, with that body; none without one.
    auto bodyNodeOf(RE::NiAVObject* root) -> std::pair<RE::NiAVObject*, RE::hkpRigidBody*>
    {
        std::vector<RE::NiAVObject*> pending;
        if (root != nullptr) {
            pending.push_back(root);
        }
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            auto* const collision = object->collisionObject
                ? skyrim_cast<RE::bhkNiCollisionObject*>(object->collisionObject.get())
                : nullptr;
            auto* const body = collision != nullptr && collision->body ? skyrim_cast<RE::bhkRigidBody*>(collision->body.get())
                                                                        : nullptr;
            if (auto* const entity = body != nullptr ? static_cast<RE::hkpRigidBody*>(body->referencedObject.get()) : nullptr) {
                return {object, entity};
            }
            if (auto* const node = object->AsNode()) {
                for (const auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return {nullptr, nullptr};
    }

    /// @brief Spawns a debris piece of the new model where the old one is, moving as it moves, as BGSDebris::Spawn
    /// does (1.7.99 0x14025ED00) through the debris effect's other constructor (0x1404AA3D0, whose Init3D demands the
    /// model, clones it, adds its body and sets its velocities, 0x1404AAA60). The old piece is killed, which its next
    /// update removes.
    auto respawnDebris(RE::BSTempEffectDebris& old,
                       RE::NiNode& master) -> bool
    {
        // Havok units to the game's (the constructor multiplies by it).
        constexpr float HAVOK_TO_GAME = 1.0F / 0.0142875F;
        constexpr std::size_t DEBRIS_SIZE = 0x48;
        using CtorFn = RE::BSTempEffectDebris* (*)(RE::BSTempEffectDebris*, RE::TESObjectCELL*, float lifetime, const char* path,
                                                   RE::TESObjectREFR* source, const RE::NiPoint3* position,
                                                   const RE::NiMatrix3* rotation, const RE::NiPoint3* linearVelocity,
                                                   const RE::NiPoint3* angularVelocity, float scale, bool useTES,
                                                   bool isCounted);
        static const REL::Relocation<CtorFn> construct {REL::RelocationID(29173, 30026)};

        const auto [body, entity] = bodyNodeOf(old.debris3D.get());
        if (body == nullptr || entity == nullptr || old.cell == nullptr || old.debrisFileName == nullptr) {
            return false;
        }

        // The new root goes where the body is now, less the body node's place under the new model's root (whose own
        // local transform Init3D replaces).
        RE::NiTransform inModel;
        for (const auto* node = master.GetObjectByName(body->name); node != nullptr && node != &master; node = node->parent) {
            inModel = node->local * inModel;
        }
        const auto root = body->world * inModel.Invert();

        std::array<float, 4> linear {};
        std::array<float, 4> angular {};
        _mm_storeu_ps(linear.data(), entity->motion.linearVelocity.quad);
        _mm_storeu_ps(angular.data(), entity->motion.angularVelocity.quad);
        const RE::NiPoint3 linearVelocity {linear[0] * HAVOK_TO_GAME, linear[1] * HAVOK_TO_GAME, linear[2] * HAVOK_TO_GAME};
        const RE::NiPoint3 angularVelocity {angular[0] * HAVOK_TO_GAME, angular[1] * HAVOK_TO_GAME, angular[2] * HAVOK_TO_GAME};

        auto* const memory = static_cast<RE::BSTempEffectDebris*>(RE::malloc(DEBRIS_SIZE));
        if (memory == nullptr) {
            return false;
        }
        // Init3D puts the 3D in the cell and adds the effect to the process lists, which takes their effects lock.
        construct(memory, old.cell, std::max(old.lifetime - old.age, 1.0F), old.debrisFileName, nullptr, &root.translate,
                  &root.rotate, &linearVelocity, &angularVelocity, root.scale, false, old.unk40);
        old.unk41 = 1; // Its kill flag: the next update ends it (1.7.99 0x1404AA790).
        return true;
    }

    /// @brief Puts a fresh clone of the master where `old` hangs, with its local transform.
    auto replaceUnderParent(RE::NiAVObject& old,
                            const RE::NiPointer<RE::NiAVObject>& fresh) -> bool
    {
        auto* const parent = old.parent;
        if (parent == nullptr || !fresh) {
            return false;
        }
        fresh->local = old.local;
        const RE::NiPointer<RE::NiAVObject> keep(&old);
        parent->DetachChild(&old);
        parent->AttachChild(fresh.get(), true);
        RE::NiUpdateData update;
        fresh->Update(update);
        return true;
    }

}

void TransientReload::release(const std::unordered_set<std::string>& paths,
                              const std::unordered_map<const RE::NiAVObject*,
                                                       std::string>& masters,
                              const std::unordered_map<const RE::NiAVObject*,
                                                       std::string>& pooled,
                              const std::vector<RE::NiPointer<RE::Actor>>& actors,
                              Pending& pending)
{
    pending.paths = paths;
    if (paths.empty()) {
        return;
    }

    // The arrows' clone pool is keyed on the master's address: its entry has to go before the master does, or a new
    // master at the same address would be served the old clones. The process makes the reserver again (0x1407272F0).
    static const REL::Relocation<void (*)(void*)> releaseReserver {REL::RelocationID(15621, 15812)};
    for (const auto& actor : actors) {
        auto* const process = actor->GetActorRuntimeData().currentProcess;
        auto* const middleHigh = process != nullptr ? process->middleHigh : nullptr;
        if (middleHigh == nullptr) {
            continue;
        }
        auto*& reserver = REL::RelocateMember<void*>(middleHigh, CLONE_RESERVER_OFFSET);
        const auto* const master = reserver != nullptr ? *static_cast<RE::NiAVObject**>(reserver) : nullptr;
        if (master != nullptr && masters.contains(master)) {
            releaseReserver(std::exchange(reserver, nullptr));
        }

        // A high process keeps a muzzle flash per projectile and weapon it fires, with the clone it showed.
        auto* const high = process->high;
        const auto* const flash = high != nullptr ? high->muzzleFlash : nullptr;
        if (flash != nullptr && flash->baseProjectile != nullptr
            && paths.contains(Paths::model(flash->baseProjectile->muzzleFlashModel))) {
            process->ClearMuzzleFlashes();
        }
    }

    // Projectiles (in flight or stuck) and explosions keep their 3D for their life.
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
        if (reference == nullptr || reference->Get3D() == nullptr
            || HolderReload::kind(*reference) != HolderReload::Kind::NEVER) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const auto* const base = reference->GetBaseObject();
        const auto* const model = base != nullptr ? base->As<RE::TESModel>() : nullptr;
        if (model != nullptr && paths.contains(Paths::model(*model))) {
            pending.references.emplace_back(reference);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });

    // Impact particles show the master itself, a private clone or a clone the pool lent; after the attach they know
    // their model only through their impact data (1.7.99 0x1404B0500, 0x1404AEE40).
    if (auto* const processLists = RE::ProcessLists::GetSingleton()) {
        const RE::BSSpinLockGuard locker(processLists->globalEffectsLock);
        for (const auto& tempEffect : processLists->globalTempEffects) {
            auto* const particle = tempEffect ? tempEffect->As<RE::BSTempEffectParticle>() : nullptr;
            if (particle == nullptr || !particle->particleObject) {
                continue;
            }
            const auto* const object = particle->particleObject.get();
            std::string path;
            if (const auto found = masters.find(object); found != masters.end()) {
                path = found->second;
            } else if (const auto lent = pooled.find(object); lent != pooled.end()) {
                path = lent->second;
            } else if (particle->impactData != nullptr) {
                path = Paths::model(*particle->impactData);
            }
            if (!path.empty() && paths.contains(path)) {
                pending.particles.push_back({
                    .effect = RE::NiPointer<RE::BSTempEffectParticle>(particle),
                    .object = particle->particleObject,
                    .path = std::move(path),
                });
            }
        }
    }

    // Debris with a body is an effect of its own that keeps its model's path (1.7.99 0x14025ED00); debris without one
    // is a particle, handled above.
    if (auto* const processLists = RE::ProcessLists::GetSingleton()) {
        const RE::BSSpinLockGuard locker(processLists->globalEffectsLock);
        for (const auto& tempEffect : processLists->globalTempEffects) {
            auto* const debris = tempEffect ? tempEffect->As<RE::BSTempEffectDebris>() : nullptr;
            if (debris == nullptr || !debris->debris3D || debris->debrisFileName == nullptr || debris->unk41 != 0) {
                continue;
            }
            auto path = Paths::normalize(debris->debrisFileName);
            if (paths.contains(path)) {
                pending.debris.push_back({.effect = RE::NiPointer<RE::BSTempEffectDebris>(debris), .path = std::move(path)});
            }
        }
    }

    // Arrows stuck in an actor are its projectile's 3D moved onto a bone (1.7.99 0x1407F4140), kept in its
    // ExtraAttachedArrows3D until they age out.
    for (const auto& actor : actors) {
        const auto* const arrows = actor->extraList.GetByType<RE::ExtraAttachedArrows3D>();
        if (arrows != nullptr && std::ranges::any_of(arrows->data, [&paths](const auto& item) -> bool {
                return item.arrow3D && item.source != nullptr && paths.contains(Paths::model(*item.source));
            })) {
            pending.arrowActors.push_back(actor);
        }
    }
}

auto TransientReload::restore(Pending& pending) -> std::size_t
{
    std::size_t swapped = 0;
    for (const auto& reference : pending.references) {
        if (reference->Get3D() != nullptr && swap3D(*reference)) {
            swapped++;
        }
    }

    // Each particle gets its own clone, which its Detach lets go of as it does a private one; the emitters start
    // over, its age and lifetime stay.
    std::unordered_map<std::string, RE::NiPointer<RE::NiNode>> loaded;
    const auto masterOf = [&loaded](const std::string& path) -> RE::NiNode* {
        auto [found, isNew] = loaded.try_emplace(path);
        if (isNew) {
            found->second = demand(path);
        }
        return found->second.get();
    };
    if (auto* const processLists = RE::ProcessLists::GetSingleton(); processLists != nullptr && !pending.particles.empty()) {
        struct Clone {
            const Pending::Particle* particle;
            RE::NiPointer<RE::NiAVObject> fresh;
        };
        std::vector<Clone> clones;
        for (const auto& particle : pending.particles) {
            if (auto* const master = masterOf(particle.path)) {
                clones.push_back({.particle = &particle, .fresh = cloneOf(*master)});
            }
        }
        const RE::BSSpinLockGuard locker(processLists->globalEffectsLock);
        for (auto& [particle, fresh] : clones) {
            const auto& effect = particle->effect;
            const auto& old = particle->object;
            if (effect->particleObject != old || !fresh || !replaceUnderParent(*old, fresh)) {
                continue;
            }
            effect->particleObject = fresh;
            RE::NiTimeController::StartAnimations(fresh.get());
            swapped++;
        }
    }

    for (const auto& [effect, path] : pending.debris) {
        auto* const master = effect->unk41 == 0 ? masterOf(path) : nullptr;
        if (master != nullptr && respawnDebris(*effect, *master)) {
            swapped++;
        }
    }

    for (const auto& actor : pending.arrowActors) {
        // ExtraDataList's lock, which CommonLib keeps private: 0x10, 0x18 from 1.6.629.
        auto& lock = REL::RelocateMemberIfNewer<RE::BSReadWriteLock>(REL::Version(1, 6, 629, 0), &actor->extraList, 0x10, 0x18);
        auto* const arrows = actor->extraList.GetByType<RE::ExtraAttachedArrows3D>();
        if (arrows == nullptr) {
            continue;
        }
        const RE::BSWriteLockGuard guard(lock);
        for (auto& item : arrows->data) {
            if (!item.arrow3D || item.source == nullptr) {
                continue;
            }
            const auto path = Paths::model(*item.source);
            auto* const master = pending.paths.contains(path) ? masterOf(path) : nullptr;
            if (master == nullptr) {
                continue;
            }
            auto fresh = cloneOf(*master);
            if (!fresh) {
                continue;
            }
            stripCollision(*fresh);
            if (replaceUnderParent(*item.arrow3D, fresh)) {
                item.arrow3D = fresh;
                swapped++;
            }
        }
    }

    pending = Pending {};
    return swapped;
}

}
