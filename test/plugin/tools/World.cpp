// References, forms and cells: their 3D, models, textures, positions and collision.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

std::string probeRef(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    if (reference == nullptr) {
        return "no reference";
    }
    std::string text = std::format("ref {:08X} base {:08X} 3D {}", id, reference->GetBaseObject() ? reference->GetBaseObject()->GetFormID() : 0,
                                   fingerprint(reference->Get3D(false)));
    if (auto* const actor = reference->As<RE::Actor>()) {
        auto* const root = reference->Get3D(false);
        text += std::format(" tail={} face={}", root != nullptr && root->GetObjectByName("TailBone") != nullptr,
                            name(actor->GetFaceNodeSkinned()));
        if (actor->IsPlayerRef()) {
            text += " 1st " + fingerprint(reference->Get3D(true));
        }
        if (const auto& biped = actor->GetBiped(false)) {
            for (const auto& object : biped->objects) {
                if (object.part != nullptr && object.partClone && reinterpret_cast<std::uintptr_t>(object.part) != ~std::uintptr_t {0}) {
                    text += std::format("\n    part {} -> {}", object.part->GetModel(), fingerprint(object.partClone.get()));
                }
            }
        }
    }
    return text;
}

// The LOD node of a block: its object and terrain layers and their blocks.
std::string probeLod(std::uint32_t level, std::int16_t x, std::int16_t y)
{
    static const REL::Relocation<RE::BGSTerrainManager**> manager {REL::RelocationID(516111, 402262)};
    auto* const active = *manager;
    if (active == nullptr || active->rootNode == nullptr) {
        return "lod: no manager";
    }
    std::string text = "lod";
    std::function<void(RE::BGSTerrainNode&)> visit = [&](RE::BGSTerrainNode& node) {
        if (node.GetLODLevel() == level && node.baseCellX == x && node.baseCellY == y) {
            text += std::format("\n  node {:p} objects {:p} block {:p} terrain {:p} trees {:p} block {:p}",
                                static_cast<void*>(&node), static_cast<void*>(node.objects),
                                node.objects ? static_cast<void*>(node.objects->block) : nullptr,
                                static_cast<void*>(node.terrain), static_cast<void*>(node.trees),
                                node.trees ? static_cast<void*>(node.trees->block) : nullptr);
            // What the tree block shows, which another file's differs in: the allocator can hand a new block the old
            // one's address.
            if (const auto* const block = node.trees ? node.trees->block : nullptr) {
                std::size_t instances = 0;
                std::uint64_t hash = 0;
                for (const auto* const group : block->treeGroups) {
                    if (group == nullptr) {
                        continue;
                    }
                    for (const auto& instance : group->instances) {
                        instances++;
                        hash = (hash * 31 + (instance.id & 0xFFFFFF) * 7 + instance.x * 3 + instance.y * 5 + instance.z) % 1000000007ULL;
                    }
                }
                text += std::format(" treeinstances {} treehash {} loaded {}", instances, hash, block->doneLoading);
            }
        }
        if (auto* const children = reinterpret_cast<RE::BGSTerrainNode*>(node.children)) {
            for (int i = 0; i < 4; i++) {
                visit(children[i]);
            }
        }
    };
    visit(*active->rootNode);
    return text;
}

// Nearby references with their model, to pick test subjects.
std::string probeNearby(float radius, const std::string& filter)
{
    std::string text = "nearby";
    auto* const player = RE::PlayerCharacter::GetSingleton();
    const auto origin = player->GetPosition();
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference == nullptr || reference->Get3D() == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const float distance = reference->GetPosition().GetDistance(origin);
        if (distance > radius) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        auto* const base = reference->GetBaseObject();
        const auto* const model = base ? base->As<RE::TESModel>() : nullptr;
        const std::string path = model && model->GetModel() ? model->GetModel() : "";
        const std::string type = base ? std::string(RE::FormTypeToString(base->GetFormType())) : "";
        if (filter.empty() || lower(path).find(lower(filter)) != std::string::npos || type == filter) {
            text += std::format("\n  {:08X} {} {:08X} d={:.0f} s={:.2f} {}", reference->GetFormID(), type,
                                base ? base->GetFormID() : 0, distance, reference->GetScale(), path);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

std::string probeDestructibles(float radius)
{
    std::string text = "destructibles";
    auto* const player = RE::PlayerCharacter::GetSingleton();
    const auto origin = player->GetPosition();
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        auto* const base = reference ? reference->GetBaseObject() : nullptr;
        const auto* const form = base ? base->As<RE::BGSDestructibleObjectForm>() : nullptr;
        const auto* const data = form ? form->data : nullptr;
        if (data == nullptr || data->stages == nullptr || reference->Get3D() == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const float distance = reference->GetPosition().GetDistance(origin);
        if (distance > radius) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        text += std::format("\n  {:08X} base {:08X} {} d={:.0f} health {} preload {} flag24 {}", reference->GetFormID(),
                            base->GetFormID(), RE::FormTypeToString(base->GetFormType()), distance, data->health,
                            static_cast<const void*>(data->preloadedReplacementModels.get()),
                            (reference->GetFormFlags() & (1U << 24)) != 0);
        for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(data->numStages); i++) {
            const auto* const stage = data->stages[i];
            if (stage != nullptr && stage->replacementModel != nullptr && stage->replacementModel->GetModel() != nullptr) {
                text += std::format("\n    stage {} {}", i, stage->replacementModel->GetModel());
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

std::string probeForms(const std::string& type, const std::string& filter)
{
    std::string text = "forms " + type;
    std::size_t count = 0;
    for (auto* const form : RE::TESDataHandler::GetSingleton()->GetFormArray(RE::StringToFormType(type))) {
        const auto* const model = form ? form->As<RE::TESModel>() : nullptr;
        // An armor addon's model is its male third-person biped model.
        const auto* const addon = form ? form->As<RE::TESObjectARMA>() : nullptr;
        const char* const modelPath = addon != nullptr ? addon->bipedModels[0].GetModel()
                                    : model != nullptr ? model->GetModel()
                                                       : nullptr;
        const std::string path = modelPath != nullptr ? modelPath : "";
        const std::string formName = form && form->GetName() ? form->GetName() : "";
        // The filter matches the model path or the name; a form without a model is listed when its name matches.
        const bool isMatch = filter.empty() ? !path.empty()
                                            : (!path.empty() && lower(path).find(lower(filter)) != std::string::npos)
                || lower(formName).find(lower(filter)) != std::string::npos;
        if (!isMatch) {
            continue;
        }
        if (count++ < 200) {
            text += std::format("\n  {:08X} [{}] {}", form->GetFormID(), formName, path);
        }
    }
    return text + std::format("\n  total {}", count);
}

std::string probeForm(std::uint32_t id)
{
    auto* const form = RE::TESForm::LookupByID(id);
    if (form == nullptr) {
        return "no form";
    }
    const auto* const model = form->As<RE::TESModel>();
    std::string text = std::format("form {:08X} {} '{}' model {}", id, RE::FormTypeToString(form->GetFormType()),
                                   form->GetName(), model && model->GetModel() ? model->GetModel() : "");
    if (auto* const spell = form->As<RE::SpellItem>()) {
        for (auto* const effect : spell->effects) {
            auto* const base = effect ? effect->baseEffect : nullptr;
            if (base == nullptr) {
                continue;
            }
            const auto& data = base->data;
            text += std::format("\n  effect {:08X} '{}' casting art {:08X} {} projectile {:08X} {} explosion {:08X} {}",
                                base->GetFormID(), base->GetName(), data.castingArt ? data.castingArt->GetFormID() : 0,
                                data.castingArt && data.castingArt->GetModel() ? data.castingArt->GetModel() : "",
                                data.projectileBase ? data.projectileBase->GetFormID() : 0,
                                data.projectileBase && data.projectileBase->GetModel() ? data.projectileBase->GetModel() : "",
                                data.explosion ? data.explosion->GetFormID() : 0,
                                data.explosion && data.explosion->GetModel() ? data.explosion->GetModel() : "");
        }
    }
    return text;
}

std::string probeTextures(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference ? reference->Get3D() : nullptr;
    if (root == nullptr) {
        return "no 3D";
    }
    std::string text = std::format("textures {:08X} root {}", id, name(root));
    std::size_t count = 0;
    RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* geometry) {
        if (count++ >= 4) {
            return RE::BSVisit::BSVisitControl::kStop;
        }
        auto* const lighting = geometry->lightingShaderProp_cast();
        auto* const material = lighting ? static_cast<RE::BSLightingShaderMaterialBase*>(lighting->material) : nullptr;
        auto* const set = material ? material->textureSet.get() : nullptr;
        text += std::format("\n  {} feature {} flags {:016X} d {} n {}", name(geometry),
                            material ? static_cast<int>(material->GetFeature()) : -1,
                            lighting ? lighting->flags.underlying() : 0,
                            set ? set->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse) : "",
                            set ? set->GetTexturePath(RE::BSTextureSet::Texture::kNormal) : "");
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    return text;
}

std::string probeDestructForms()
{
    std::string text = "destructible forms";
    std::size_t count = 0;
    const auto [forms, lock] = RE::TESForm::GetAllForms();
    const RE::BSReadLockGuard guard(lock);
    for (const auto& [id, form] : *forms) {
        const auto* const destructible = form ? form->As<RE::BGSDestructibleObjectForm>() : nullptr;
        const auto* const data = destructible ? destructible->data : nullptr;
        if (data == nullptr || data->stages == nullptr || form->As<RE::TESModel>() == nullptr) {
            continue;
        }
        std::string stages;
        for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(data->numStages); i++) {
            const auto* const stage = data->stages[i];
            if (stage != nullptr && stage->replacementModel != nullptr && stage->replacementModel->GetModel() != nullptr
                && *stage->replacementModel->GetModel() != '\0') {
                stages += std::format(" [{}] {}", i, stage->replacementModel->GetModel());
            }
        }
        if (stages.empty()) {
            continue;
        }
        if (count++ < 25) {
            text += std::format("\n  {:08X} {} health {} model {}{}", id, RE::FormTypeToString(form->GetFormType()),
                                data->health, form->As<RE::TESModel>()->GetModel(), stages);
        }
    }
    return text + std::format("\n  total {}", count);
}

// How many cells TES's interior and exterior buffers hold.
std::string probeBuffer()
{
    auto* const tes = RE::TES::GetSingleton();
    auto* const settings = RE::INISettingCollection::GetSingleton();
    if (tes == nullptr || settings == nullptr) {
        return "buffer none";
    }
    const auto count = [settings](RE::TESObjectCELL* const* cells, const char* name) {
        const auto* const setting = settings->GetSetting(name);
        const auto size = setting != nullptr ? setting->data.u : 0U;
        std::size_t held = 0;
        for (std::uint32_t i = 0; cells != nullptr && i < size; i++) {
            held += cells[i] != nullptr ? 1 : 0;
        }
        return held;
    };
    return std::format("buffer interior {} exterior {}", count(tes->interiorBuffer, "uInterior Cell Buffer:General"),
                       count(tes->exteriorBuffer, "uExterior Cell Buffer:General"));
}

// A node's world translation in a reference's 3D, by name.
std::string probeBone(std::uint32_t id, const std::string& bone)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference != nullptr ? reference->Get3D(false) : nullptr;
    auto* const node = root != nullptr ? root->GetObjectByName(bone) : nullptr;
    if (node == nullptr) {
        return "bone none";
    }
    const auto& world = node->world.translate;
    const auto position = reference->GetPosition();
    const auto& rootAt = root->world.translate;
    const auto* const actor = reference->As<RE::Actor>();
    return std::format("bone {:p} at {:.1f} {:.1f} {:.1f} (reference at {:.1f} {:.1f} {:.1f}, root at {:.1f} {:.1f} {:.1f}, dead {})",
                       static_cast<const void*>(root), world.x, world.y, world.z, position.x, position.y, position.z, rootAt.x,
                       rootAt.y, rootAt.z, actor != nullptr && actor->IsDead());
}

// The rigid bodies of the collision objects under a 3D.
std::vector<RE::bhkRigidBody*> rigidBodies(RE::NiAVObject* root)
{
    std::vector<RE::bhkRigidBody*> bodies;
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (object == nullptr) {
            continue;
        }
        auto* const collision = object->collisionObject ? netimmerse_cast<RE::bhkNiCollisionObject*>(object->collisionObject.get()) : nullptr;
        if (auto* const body = collision != nullptr && collision->body ? collision->body->AsBhkRigidBody() : nullptr) {
            bodies.push_back(body);
        }
        if (auto* const node = object->AsNode()) {
            for (const auto& child : node->GetChildren()) {
                pending.push_back(child.get());
            }
        }
    }
    return bodies;
}

// Where a reference is: its position and angle, its 3D's root, and its first rigid body in game units, with the body's
// motion type (1 dynamic, 2 sphere inertia, 3 box inertia, 4 keyframed, 5 fixed).
std::string probePlace(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference != nullptr ? reference->Get3D() : nullptr;
    if (root == nullptr) {
        return "place none";
    }
    const auto position = reference->GetPosition();
    const auto angle = reference->GetAngle();
    const auto& rootAt = root->world.translate;
    const auto& rotate = root->world.rotate;
    auto text = std::format("place {:p} reference {:.1f} {:.1f} {:.1f} angle {:.2f} {:.2f} {:.2f} root {:.1f} {:.1f} {:.1f} up {:.3f} {:.3f} {:.3f}",
                            static_cast<const void*>(root), position.x, position.y, position.z, angle.x, angle.y, angle.z, rootAt.x,
                            rootAt.y, rootAt.z, rotate.entry[0][2], rotate.entry[1][2], rotate.entry[2][2]);
    const auto bodies = rigidBodies(root);
    if (bodies.empty()) {
        return text + " body none";
    }
    RE::hkVector4 at;
    bodies.front()->GetPosition(at);
    alignas(16) std::array<float, 4> values {};
    _mm_store_ps(values.data(), at.quad);
    const auto* const rigid = bodies.front()->GetRigidBody();
    return text + std::format(" body {:.1f} {:.1f} {:.1f} motion {} bodies {}", values[0] / GAME_TO_HAVOK, values[1] / GAME_TO_HAVOK,
                              values[2] / GAME_TO_HAVOK, rigid != nullptr ? static_cast<int>(rigid->motion.type.get()) : -1, bodies.size());
}

// A skeleton's root chain: each node's local and world translation, and whether it has collision.
std::string probeBones(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference != nullptr ? reference->Get3D(false) : nullptr;
    if (root == nullptr) {
        return "bones none";
    }
    auto* const saveLoad = RE::BGSSaveLoadGame::GetSingleton();
    auto* const actor = reference->As<RE::Actor>();
    std::string text = std::format(
        "bones reference {:.1f} {:.1f} {:.1f} havok moved {} in ragdoll {} ragdoll data {} saved havok {} saved animation {}",
        reference->GetPosition().x, reference->GetPosition().y, reference->GetPosition().z,
        saveLoad != nullptr && saveLoad->GetChange(reference, RE::TESObjectREFR::ChangeFlags::kHavokMoved),
        actor != nullptr && actor->IsInRagdollState(), reference->extraList.HasType(RE::ExtraDataType::kRagDollData),
        reference->extraList.HasType(RE::ExtraDataType::kSavedHavokData), reference->extraList.HasType(RE::ExtraDataType::kSavedAnimation));
    const auto line = [&](const RE::NiAVObject* node, std::string_view label) -> void {
        if (node == nullptr) {
            text += std::format("\n  {} none", label);
            return;
        }
        text += std::format("\n  {} local {:.1f} {:.1f} {:.1f} world {:.1f} {:.1f} {:.1f} collision {} parent {}", label,
                            node->local.translate.x, node->local.translate.y, node->local.translate.z, node->world.translate.x,
                            node->world.translate.y, node->world.translate.z, node->collisionObject != nullptr,
                            node->parent != nullptr ? node->parent->name.c_str() : "-");
    };
    line(root, "root");
    const auto* const rootNode = root->AsNode();
    line(rootNode != nullptr && !rootNode->GetChildren().empty() ? rootNode->GetChildren()[0].get() : nullptr, "child0");
    for (const char* name : {"NPC Root [Root]", "NPC COM [COM ]", "NPC Pelvis [Pelv]", "NPC Spine [Spn0]", "NPC Head [Head]"}) {
        line(root->GetObjectByName(name), name);
    }
    return text;
}

// Statics with a directional material (snow, moss), which Clone3D builds from a processed copy it caches.
std::string probeMaterial(float radius)
{
    std::string text = "material statics";
    const auto origin = RE::PlayerCharacter::GetSingleton()->GetPosition();
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        auto* const base = reference ? reference->GetBaseObject() : nullptr;
        const auto* const stat = base ? base->As<RE::TESObjectSTAT>() : nullptr;
        if (stat == nullptr || stat->data.materialObj == nullptr || reference->Get3D() == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const float distance = reference->GetPosition().GetDistance(origin);
        if (distance <= radius) {
            text += std::format("\n  {:08X} base {:08X} scale {:.2f} d={:.0f} material {:08X} {}", reference->GetFormID(),
                                base->GetFormID(), reference->GetScale(), distance,
                                stat->data.materialObj->GetFormID(), stat->GetModel() ? stat->GetModel() : "");
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

// Static records with a directional material and a model, to place one where the scene has none.
std::string probeMaterialForms()
{
    std::string text = "material forms";
    std::size_t count = 0;
    for (auto* const form : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESObjectSTAT>()) {
        if (form == nullptr || form->data.materialObj == nullptr || form->GetModel() == nullptr || *form->GetModel() == '\0') {
            continue;
        }
        if (count++ < 40) {
            text += std::format("\n  {:08X} material {:08X} {}", form->GetFormID(), form->data.materialObj->GetFormID(), form->GetModel());
        }
    }
    return text + std::format("\n  total {}", count);
}

std::string probeFind(const std::string& reference, const std::string& text)
{
    const auto needle = lower(text);
    if (!reference.empty() && reference != "all") {
        auto* const found = RE::TESForm::LookupByID<RE::TESObjectREFR>(parseID(reference));
        if (found == nullptr) {
            return "no reference";
        }
        auto* const third = found->Get3D(false);
        auto* const first = found->Get3D(true);
        // The text is not echoed, so that a check for a name only matches what the 3D holds.
        return std::format("find {:08X} 3rd {} 1st {}", found->GetFormID(),
                           third ? std::to_string(countNamed(third, needle)) : "none",
                           first && first != third ? std::to_string(countNamed(first, needle)) : "none");
    }
    std::string result = "find all";
    const auto visit = [&](RE::TESObjectREFR& candidate) {
        std::size_t count = 0;
        for (const bool isFirstPerson : {false, true}) {
            count += countNamed(candidate.Get3D(isFirstPerson), needle);
        }
        if (count != 0) {
            const auto* const base = candidate.GetBaseObject();
            result += std::format("\n  {:08X} {} base {:08X} count {}", candidate.GetFormID(),
                                  RE::FormTypeToString(candidate.GetFormType()), base ? base->GetFormID() : 0, count);
        }
    };
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* candidate) {
        if (candidate != nullptr && !candidate->IsPlayerRef()) {
            visit(*candidate);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    visit(*RE::PlayerCharacter::GetSingleton());
    return result;
}

// References with 3D in the worldspace's cells that TES::ForEachReference (the attached cells and the sky cell) does
// not visit, such as large references beyond the loaded cells: by cell state, with a few of them.
std::string probeUnvisited()
{
    auto* const tes = RE::TES::GetSingleton();
    auto* const world = tes ? tes->GetRuntimeData2().worldSpace : nullptr;
    if (world == nullptr) {
        return "unvisited: no worldspace";
    }
    std::unordered_set<const RE::TESObjectREFR*> visited;
    tes->ForEachReference([&](RE::TESObjectREFR* reference) {
        visited.insert(reference);
        return RE::BSContainer::ForEachResult::kContinue;
    });
    const auto origin = RE::PlayerCharacter::GetSingleton()->GetPosition();
    std::map<int, std::size_t> byState;
    std::size_t count = 0;
    std::string samples;
    const auto visitCell = [&](RE::TESObjectCELL* cell) {
        if (cell == nullptr) {
            return;
        }
        cell->ForEachReference([&](RE::TESObjectREFR* reference) {
            if (reference == nullptr || reference->Get3D() == nullptr || visited.contains(reference)) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            visited.insert(reference);
            count++;
            byState[static_cast<int>(cell->cellState.get())]++;
            if (count <= 12) {
                const auto* const base = reference->GetBaseObject();
                const auto* const model = base ? base->As<RE::TESModel>() : nullptr;
                samples += std::format("\n  {:08X} {} cell {:08X} state {} d={:.0f} {}", reference->GetFormID(),
                                       base ? RE::FormTypeToString(base->GetFormType()) : "", cell->GetFormID(),
                                       static_cast<int>(cell->cellState.get()),
                                       reference->GetPosition().GetDistance(origin),
                                       model && model->GetModel() ? model->GetModel() : "");
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
    };
    for (const auto& [id, cell] : world->cellMap) {
        visitCell(cell);
    }
    visitCell(world->persistentCell);
    std::string states;
    for (const auto& [state, number] : byState) {
        states += std::format(" state {}: {}", state, number);
    }
    return std::format("unvisited {}{}", count, states) + samples;
}

// Every shape name in a reference's third-person 3D, sorted: a content check for parts deep in an actor.
std::string probeNames(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference ? reference->Get3D(false) : nullptr;
    if (root == nullptr) {
        return "names: no 3D";
    }
    std::vector<std::string> names;
    RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* geometry) {
        names.emplace_back(geometry->name.c_str());
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    std::ranges::sort(names);
    std::string text = std::format("names {:08X} {}", id, names.size());
    for (const auto& entry : names) {
        text += "\n  " + entry;
    }
    return text;
}

// A static collection form with a model, as a mod's record is (the vanilla game has none), placed at the player.
std::string newStaticCollection(const std::string& model)
{
    auto* const factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSStaticCollection>();
    auto* const form = factory != nullptr ? factory->Create() : nullptr;
    auto* const player = RE::PlayerCharacter::GetSingleton();
    if (form == nullptr || player == nullptr) {
        return "newscol: no form";
    }
    // A free dynamic form ID, from the top, where the game's own dynamic forms do not reach.
    std::uint32_t id = 0xFFFFF000;
    while (RE::TESForm::LookupByID(id) != nullptr) {
        --id;
    }
    form->SetFormID(id, false);
    form->SetModel(model.c_str());
    const auto reference = player->PlaceObjectAtMe(form, false);
    return std::format("newscol {:08X} placed {:08X}", id, reference ? reference->GetFormID() : 0);
}

}
// NOLINTEND
