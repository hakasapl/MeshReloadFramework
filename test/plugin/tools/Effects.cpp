// Particles and effects: TES's pool, master particle systems, temporary effects, debris, decals,
// projectiles and the camera shake.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

struct PoolEntry {
    RE::NiPointer<RE::NiAVObject> master;
    RE::NiPointer<RE::NiAVObject>* clones;
    PoolEntry* next;
};

}

std::string probePool()
{
    std::string text = "pool";
    auto* entry = REL::RelocateMember<PoolEntry*>(&RE::TES::GetSingleton()->GetRuntimeData2(), 0x148);
    for (; entry != nullptr; entry = entry->next) {
        text += "\n  " + fingerprint(entry->master.get());
        if (entry->clones != nullptr) {
            text += std::format(" clones {:p} {:p} {:p}", static_cast<void*>(entry->clones[0].get()),
                                static_cast<void*>(entry->clones[1].get()), static_cast<void*>(entry->clones[2].get()));
        }
    }
    return text;
}

std::string probeMasters()
{
    static const REL::Relocation<RE::NiNode**> manager {REL::RelocationID(524630, 411270)};
    std::string text = "master particle systems";
    auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (*manager == nullptr || dataHandler == nullptr) {
        return text + " none";
    }
    auto& children = (*manager)->GetChildren();
    for (auto* const addon : dataHandler->addonNodes) {
        if (addon == nullptr || (addon->data.flags.underlying() & 1) == 0 || addon->index >= children.capacity()) {
            continue;
        }
        auto* const master = children[addon->index].get();
        std::size_t emitters = 0;
        if (master != nullptr) {
            emitters = REL::RelocateMember<RE::BSTArray<RE::NiPointer<RE::NiAVObject>>>(master, 0x128).size();
        }
        text += std::format("\n  {:08X} index {} {} master {} emitters {}", addon->GetFormID(), addon->index,
                            addon->GetModel(), name(master), emitters);
    }
    return text;
}

std::string probeMaster(const std::string& path)
{
    auto* const master = loadedModel(path);
    return std::format("master {} refcount {} {}", lower(path), master ? master->GetRefCount() - 1 : 0, fingerprint(master));
}

// The master of a path, its reference count, and the loaded references whose 3D holds it.
std::string probeHolders(const std::string& path)
{
    auto* const master = loadedModel(path);
    if (master == nullptr) {
        return "holders: not loaded";
    }
    std::string text = std::format("holders of {} refcount {} parent {}", name(master), master->GetRefCount() - 1, name(master->parent));
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        for (const bool isFirstPerson : {false, true}) {
            auto* const root = reference->Get3D(isFirstPerson);
            if (root == nullptr || !contains(root, master)) {
                continue;
            }
            auto* const cell = reference->GetParentCell();
            text += std::format("\n  {:08X} type {} base {:08X} {} root={} cell {:08X} attached={} disabled={} deleted={} flags {:08X} modelState {}",
                                reference->GetFormID(), static_cast<int>(reference->GetFormType()),
                                reference->GetBaseObject() ? reference->GetBaseObject()->GetFormID() : 0,
                                isFirstPerson ? "1st" : "3rd", root == master, cell ? cell->GetFormID() : 0,
                                cell && cell->IsAttached(), reference->IsDisabled(), reference->IsDeleted(),
                                reference->GetFormFlags(), static_cast<int>(reference->GetReferenceRuntimeData().modelState));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

// The camera shake the player camera loads once (1.7.99 0x1405582F0): its model, and whether its handle is the path's
// live entry.
std::string probeCameraShake()
{
    struct CameraShake {
        std::uint64_t unk00;
        void* handle;
        RE::NiPointer<RE::NiNode> model;
    };
    static const REL::Relocation<CameraShake**> data {REL::RelocationID(516446, 402624)};
    const auto* const shake = *data;
    if (shake == nullptr) {
        return "camera shake none";
    }
    return std::format("camera shake model {:p} handle {}", static_cast<const void*>(shake->model.get()),
                       liveness(shake->handle, R"(meshes\actors\character\camerashake.nif)"));
}

// Playing impact particles (ProcessLists' temp effects): their impact model and how many shapes named so their 3D holds.
std::string probeParticles(const std::string& needle)
{
    std::string text = "particles";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return text;
    }
    const auto filter = lower(needle);
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const particle = effect ? effect->As<RE::BSTempEffectParticle>() : nullptr;
        if (particle == nullptr || !particle->particleObject) {
            continue;
        }
        const char* const model = particle->impactData != nullptr ? particle->impactData->GetModel() : nullptr;
        text += std::format("\n  particle {:p} impact {} object {} named {}", static_cast<void*>(particle),
                            model != nullptr ? model : "-", name(particle->particleObject.get()),
                            filter.empty() ? 0 : countNamed(particle->particleObject.get(), filter));
    }
    return text;
}

// Debris pieces playing (ProcessLists' temp effects): their file, whether they are killed, and the shapes named so.
std::string probeDebris(const std::string& needle)
{
    std::string text = "debris";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return text;
    }
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const debris = effect ? effect->As<RE::BSTempEffectDebris>() : nullptr;
        if (debris == nullptr || !debris->debris3D) {
            continue;
        }
        text += std::format("\n  debris {:p} file {} killed {} age {:.1f}/{:.1f} named {}", static_cast<void*>(debris),
                            debris->debrisFileName != nullptr ? debris->debrisFileName : "-", debris->unk41 != 0,
                            debris->age, debris->lifetime, needle.empty() ? 0 : countNamed(debris->debris3D.get(), lower(needle)));
    }
    return text;
}

// Blood on an actor's weapons: each blood effect on one of its biped parts, its alpha, and whether the part is the one
// the slot shows now.
std::string probeWeaponBlood(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (actor == nullptr || lists == nullptr) {
        return "weaponblood none";
    }
    std::string text = "weaponblood";
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const blood = effect ? skyrim_cast<RE::BSTempEffectWeaponBlood*>(effect.get()) : nullptr;
        if (blood == nullptr || !blood->weapon3D) {
            continue;
        }
        for (const bool isFirstPerson : {false, true}) {
            const auto& biped = actor->GetBiped(isFirstPerson);
            if (!biped) {
                continue;
            }
            for (std::size_t slot = 0; slot < std::size(biped->objects); slot++) {
                if (biped->objects[slot].partClone.get() == blood->weapon3D.get()) {
                    text += std::format("\n  blood {} slot {} alpha {:.2f} age {:.1f}/{:.1f} part {}", isFirstPerson ? "1st" : "3rd", slot,
                                        blood->alphaThreshold, blood->age, blood->lifetime, name(blood->weapon3D.get()));
                }
            }
        }
    }
    return text;
}

// Skinned decals (blood) on an actor's 3D: built ones on the skinned decal nodes beside its shapes, and the manager's
// ones still to build whose shape is the actor's.
std::string probeSkinDecals(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const root = actor != nullptr ? actor->Get3D(false) : nullptr;
    if (root == nullptr) {
        return "skindecals none";
    }
    const auto isUnder = [root](const RE::NiAVObject* object) -> bool {
        for (; object != nullptr; object = object->parent) {
            if (object == root) {
                return true;
            }
        }
        return false;
    };
    std::size_t built = 0;
    std::size_t nodes = 0;
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const node = pending.back() != nullptr ? pending.back()->AsNode() : nullptr;
        pending.pop_back();
        if (node == nullptr) {
            continue;
        }
        if (auto* const decalNode = netimmerse_cast<RE::BGSDecalNode*>(node)) {
            nodes++;
            for (const auto& effect : decalNode->GetRuntimeData().decals) {
                built += effect && skyrim_cast<RE::BSTempEffectGeometryDecal*>(effect.get()) != nullptr ? 1 : 0;
            }
            continue;
        }
        for (const auto& child : node->GetChildren()) {
            pending.push_back(child.get());
        }
    }
    std::size_t queued = 0;
    if (auto* const manager = RE::BGSDecalManager::GetSingleton()) {
        static const REL::Relocation<volatile long*> lock {REL::RelocationID(514413, 400560)};
        while (_InterlockedCompareExchange(lock.get(), 1, 0) != 0) {
            std::this_thread::yield();
        }
        for (const auto& effect : manager->decals) {
            const auto* const decal = effect ? skyrim_cast<RE::BSTempEffectGeometryDecal*>(effect.get()) : nullptr;
            queued += decal != nullptr && isUnder(decal->attachedGeometry.get()) ? 1 : 0;
        }
        _InterlockedExchange(lock.get(), 0);
    }
    return std::format("skindecals {} (built {} on {} nodes, queued {})", built + queued, built, nodes, queued);
}

// The references the decal manager's built decals are on, with how many each has.
std::string probeDecalOwners()
{
    auto* const manager = RE::BGSDecalManager::GetSingleton();
    if (manager == nullptr) {
        return "decalowners none";
    }
    std::map<std::uint32_t, std::pair<std::size_t, std::string>> owners;
    std::size_t unowned = 0;
    for (const auto& node : manager->decalNodes) {
        if (!node) {
            continue;
        }
        for (const auto& effect : node->GetRuntimeData().decals) {
            auto* const decal = effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr;
            auto* const owner = decal != nullptr && decal->avShape ? RE::TESObjectREFR::FindReferenceFor3D(decal->avShape.get()) : nullptr;
            if (owner == nullptr) {
                unowned++;
                continue;
            }
            auto& [count, model] = owners[owner->GetFormID()];
            count++;
            const auto* const base = owner->GetBaseObject();
            const auto* const tes = base != nullptr ? base->As<RE::TESModel>() : nullptr;
            model = std::format("{} {}", RE::FormTypeToString(base != nullptr ? base->GetFormType() : RE::FormType::None),
                                tes != nullptr && tes->GetModel() != nullptr ? tes->GetModel() : "-");
        }
    }
    std::string text = std::format("decalowners unowned {}", unowned);
    for (const auto& [id, entry] : owners) {
        text += std::format("\n  owner {:08X} decals {} {}", id, entry.first, entry.second);
    }
    return text;
}

// The decal manager's simple decals: how many are on a reference's 3D, and how many on a 3D no longer in the scene.
std::string probeDecals(std::uint32_t id)
{
    auto* const manager = RE::BGSDecalManager::GetSingleton();
    if (manager == nullptr) {
        return "decals none";
    }
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    const auto* const root = reference != nullptr ? reference->Get3D() : nullptr;
    const RE::NiAVObject* const world = RE::Main::WorldRootNode();
    std::unordered_set<const RE::BSTempEffectSimpleDecal*> seen;
    std::size_t total = 0;
    std::size_t on = 0;
    std::size_t detached = 0;
    const auto count = [&](const RE::BSTempEffectSimpleDecal* decal) -> void {
        if (decal == nullptr || !seen.insert(decal).second) {
            return;
        }
        total++;
        const RE::NiAVObject* top = decal->avShape.get();
        bool isOn = false;
        while (top != nullptr) {
            isOn = isOn || (root != nullptr && top == root);
            if (top->parent == nullptr) {
                break;
            }
            top = top->parent;
        }
        on += isOn ? 1 : 0;
        detached += top != nullptr && top != world ? 1 : 0;
    };
    for (const auto& decal : manager->simpleDecals) {
        count(decal.get());
    }
    for (const auto& effect : manager->decals) {
        count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
    }
    for (const auto& node : manager->decalNodes) {
        if (!node) {
            continue;
        }
        for (const auto& effect : node->GetRuntimeData().decals) {
            count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
        }
    }
    // Built decals stay with the decal node beside their shape, in the reference's 3D.
    std::size_t decalNodes = 0;
    std::size_t nodeDecals = 0;
    std::vector<RE::NiAVObject*> pending;
    if (root != nullptr) {
        pending.push_back(const_cast<RE::NiAVObject*>(root)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    while (!pending.empty()) {
        auto* const node = pending.back() != nullptr ? pending.back()->AsNode() : nullptr;
        pending.pop_back();
        if (node == nullptr) {
            continue;
        }
        if (auto* const decalNode = netimmerse_cast<RE::BGSDecalNode*>(node)) {
            decalNodes++;
            nodeDecals += decalNode->GetRuntimeData().decals.size();
            for (const auto& effect : decalNode->GetRuntimeData().decals) {
                count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
            }
            continue;
        }
        if (std::string_view(node->GetRTTI() != nullptr && node->GetRTTI()->name != nullptr ? node->GetRTTI()->name : "").find("Decal") !=
            std::string_view::npos) {
            decalNodes += 1000; // A decal node of another kind.
        }
        for (const auto& child : node->GetChildren()) {
            pending.push_back(child.get());
        }
    }
    return std::format("decals root {:p} total {} on {} detached {} nodes {} holding {} (manager {:p} lists {} {} {} {} counts {} {})",
                       static_cast<const void*>(root), total, on, detached, decalNodes, nodeDecals, static_cast<void*>(manager), manager->decals.size(),
                       manager->decalEmitters.size(), manager->decalNodes.size(), manager->simpleDecals.size(),
                       manager->decalCount, manager->skinDecalCount);
}

// The pool's masters by the path of the database entry that holds each (AE only), with the master's fingerprint.
std::string probePoolPaths()
{
    if (!REL::Module::IsAE()) {
        return "pool paths: AE only";
    }
    const auto names = knownModelNames();
    std::unordered_map<const RE::NiAVObject*, ModelID> entryOf;
    for (const auto& entry : modelEntries()) {
        if (entry.node != nullptr) {
            entryOf.emplace(entry.node, entry.id);
        }
    }
    std::string text = "pool paths";
    auto* entry = REL::RelocateMember<PoolEntry*>(&RE::TES::GetSingleton()->GetRuntimeData2(), 0x148);
    for (; entry != nullptr; entry = entry->next) {
        const auto found = entry->master ? entryOf.find(entry->master.get()) : entryOf.end();
        const auto named = found != entryOf.end() ? names.find(found->second) : names.end();
        text += std::format("\n  {} {}", named != names.end() ? named->second.substr(0, named->second.find(" (")) : "?",
                            fingerprint(entry->master.get()));
    }
    return text;
}

// The playing temporary effects: art, shader and summon effects with what they show.
std::string probeEffects(const std::string& filter)
{
    std::string text = "effects";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return "no process lists";
    }
    lists->ForEachMagicTempEffect([&](RE::BSTempEffect* effect) {
        if (effect == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        std::string line;
        if (auto* const model = skyrim_cast<RE::ModelReferenceEffect*>(effect)) {
            const auto* const art = model->artObject;
            const auto target = model->target.get();
            line = std::format("model art {:08X} {} target {:08X} 3D {}", art ? art->GetFormID() : 0,
                               art && art->GetModel() ? art->GetModel() : "", target ? target->GetFormID() : 0,
                               fingerprint(model->artObject3D.get()));
        } else if (auto* const summon = skyrim_cast<RE::SummonPlacementEffect*>(effect)) {
            const auto* const art = summon->artObject;
            line = std::format("summon art {:08X} {} 3D {}", art ? art->GetFormID() : 0,
                               art && art->GetModel() ? art->GetModel() : "", fingerprint(summon->artObject3D.get()));
        } else if (auto* const shader = skyrim_cast<RE::ShaderReferenceEffect*>(effect)) {
            const auto* const data = shader->effectData;
            const auto target = shader->target.get();
            line = std::format("shader {:08X} addon models {:08X} target {:08X} addons {} handles {}", data ? data->GetFormID() : 0,
                               data && data->data.addonModels ? data->data.addonModels->GetFormID() : 0,
                               target ? target->GetFormID() : 0, shader->addonObjects.size(), shader->modelHandles.size());
            for (const auto& addon : shader->addonObjects) {
                line += " addon " + fingerprint(addon.get());
            }
        } else {
            line = "other";
        }
        if (filter.empty() || lower(line).find(lower(filter)) != std::string::npos) {
            text += "\n  " + line;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

// A projectile's model files and muzzle flash handle.
std::string probeProjectile(std::uint32_t id)
{
    auto* const projectile = RE::TESForm::LookupByID<RE::Projectile>(id);
    if (projectile == nullptr) {
        return "no projectile";
    }
    auto& data = projectile->GetProjectileRuntimeData();
    const auto* const base = projectile->GetBaseObject() ? projectile->GetBaseObject()->As<RE::BGSProjectile>() : nullptr;
    auto* const flash = reinterpret_cast<std::byte*>(*reinterpret_cast<void**>(&data.muzzleFlashDBHandle));
    return std::format("projectile {:08X} 3D {} files {} muzzle flash {} entry state {:08X}", id,
                       fingerprint(projectile->Get3D()), static_cast<const void*>(data.projectileDBFiles.get()),
                       base && base->muzzleFlashModel.GetModel() ? base->muzzleFlashModel.GetModel() : "",
                       flash ? *reinterpret_cast<std::uint32_t*>(flash + 0xC) : 0);
}

// Every projectile the projectile manager keeps (its unlimited, limited and pending lists, which hold them from launch):
// its 3D, whether the reload's walk (TES::ForEachReference) visits it, and the muzzle flash entry it holds.
std::string probeProjectiles()
{
    auto* const manager = RE::Projectile::Manager::GetSingleton();
    if (manager == nullptr) {
        return "projectiles none";
    }
    std::unordered_set<const RE::TESObjectREFR*> visited;
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        visited.insert(reference);
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::string text = "projectiles";
    const auto list = [&](const RE::BSTArray<RE::ProjectileHandle>& handles, const char* name) {
        for (const auto& handle : handles) {
            const auto projectile = handle.get();
            if (!projectile) {
                continue;
            }
            auto& data = projectile->GetProjectileRuntimeData();
            auto* const flash = reinterpret_cast<std::byte*>(*reinterpret_cast<void**>(&data.muzzleFlashDBHandle));
            const auto* const base = projectile->GetBaseObject();
            const auto* const cell = projectile->GetParentCell();
            // The animation graphs (a fireball's BeginLoopEnd) drive the nodes of the 3D they were built on: a graph
            // whose root is not the 3D shown drives nodes that are gone.
            std::size_t graphs = 0;
            std::size_t unbound = 0;
            RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
            if (projectile->GetAnimationGraphManager(manager) && manager) {
                for (const auto& graph : manager->graphs) {
                    graphs++;
                    if (graph && static_cast<RE::NiAVObject*>(graph->rootNode) != projectile->Get3D()) {
                        unbound++;
                    }
                }
            }
            text += std::format("\n  {} {:08X} base {:08X} cell {:08X} visited {} 3D {} flash entry state {:08X} graphs {} "
                                "unbound {}",
                                name, projectile->GetFormID(), base ? base->GetFormID() : 0, cell ? cell->GetFormID() : 0,
                                visited.contains(projectile.get()), fingerprint(projectile->Get3D()),
                                flash ? *reinterpret_cast<std::uint32_t*>(flash + 0xC) : 0, graphs, unbound);
        }
    };
    list(manager->unlimited, "unlimited");
    list(manager->limited, "limited");
    list(manager->pending, "pending");
    return text;
}

// What points at a master particle system's model (AE): value nodes whose master it is, in loaded 3D, in the
// database's models, and in the master's own list, against its reference count.
std::string probeMasterHolders(const std::string& path)
{
    auto* const master = loadedModel(path);
    if (master == nullptr) {
        return "master holders: not loaded";
    }
    const auto masterOf = [](RE::NiAVObject* object) -> RE::NiAVObject* {
        auto* const value = netimmerse_cast<RE::BSValueNode*>(object);
        return value != nullptr ? REL::RelocateMember<RE::NiPointer<RE::NiAVObject>>(value, 0x130).get() : nullptr;
    };
    const auto count = [&](RE::NiAVObject* root) {
        std::size_t found = 0;
        std::vector<RE::NiAVObject*> pending;
        if (root != nullptr) {
            pending.push_back(root);
        }
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            found += masterOf(object) == master ? 1 : 0;
            if (auto* const node = object->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return found;
    };
    std::size_t inReferences = 0;
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference != nullptr) {
            inReferences += count(reference->Get3D(false));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::size_t inModels = 0;
    std::string models;
    for (const auto& entry : modelEntries()) {
        if (entry.node != nullptr && entry.node != master) {
            const auto found = count(entry.node);
            inModels += found;
            if (found != 0) {
                models += std::format(" {}x{}", name(entry.node), found);
            }
        }
    }
    std::size_t registered = 0;
    std::size_t registeredPointing = 0;
    for (const auto& node : REL::RelocateMember<RE::BSTArray<RE::NiPointer<RE::BSValueNode>>>(master, 0x128)) {
        registered++;
        registeredPointing += node && masterOf(node.get()) == master ? 1 : 0;
    }
    return std::format("master holders {} refcount {} parent {} value nodes in references {} in models {} registered {} "
                       "(pointing {}){}",
                       lower(path), master->GetRefCount() - 1, name(master->parent), inReferences, inModels, registered,
                       registeredPointing, models);
}

// Effect shaders with addon models (a debris form), with the debris models.
std::string probeShaders()
{
    std::string text = "shaders with addon models";
    std::size_t count = 0;
    for (auto* const shader : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESEffectShader>()) {
        auto* const debris = shader ? shader->data.addonModels : nullptr;
        if (debris == nullptr || count++ >= 40) {
            continue;
        }
        text += std::format("\n  {:08X} debris {:08X}", shader->GetFormID(), debris->GetFormID());
        for (const auto* const entry : debris->data) {
            if (entry != nullptr && entry->fileName != nullptr) {
                text += std::format(" {}", entry->fileName);
            }
        }
    }
    return text + std::format("\n  total {}", count);
}

// Spells whose effect fires a projectile with a muzzle flash model.
std::string probeMuzzleFlashes()
{
    std::string text = "spells with a muzzle flash";
    std::size_t count = 0;
    for (auto* const spell : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::SpellItem>()) {
        if (spell == nullptr) {
            continue;
        }
        for (auto* const effect : spell->effects) {
            auto* const base = effect ? effect->baseEffect : nullptr;
            auto* const projectile = base ? base->data.projectileBase : nullptr;
            const char* const model = projectile ? projectile->muzzleFlashModel.GetModel() : nullptr;
            if (model == nullptr || *model == '\0') {
                continue;
            }
            if (count++ < 40) {
                text += std::format("\n  spell {:08X} '{}' type {} projectile {:08X} {} muzzle {}", spell->GetFormID(),
                                    spell->GetName(), static_cast<int>(spell->GetSpellType()), projectile->GetFormID(),
                                    projectile->GetModel() ? projectile->GetModel() : "", model);
            }
            break;
        }
    }
    return text + std::format("\n  total {}", count);
}

}
// NOLINTEND
