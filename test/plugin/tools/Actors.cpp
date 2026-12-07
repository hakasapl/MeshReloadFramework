// Actors and the player: what they wear, cast and hold, their faces and bodies, and what they do,
// through the engine calls the controls and the AI make.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace MRFTest::Tools {

namespace {

// AnimationObjects: entries are stored by value and the lock is a plain flag (1.7.99 0x1407D7B60), unlike CommonLib.
struct AnimationObjectEntry {
    std::uint32_t handle;
    std::uint32_t pad04;
    RE::TESObjectANIO* object;
    RE::NiAVObject* attachedObject;
    void* queuedObject;
    bool isVisible;
    std::array<std::uint8_t, 7> pad21;
};
static_assert(sizeof(AnimationObjectEntry) == 0x28);

struct AnimationObjectsData {
    std::uint64_t header;
    AnimationObjectEntry* entries;
    std::uint32_t capacity;
    std::uint32_t pad14;
    std::uint32_t size;
};

}

std::string cast(std::uint32_t spellID, std::uint32_t targetID)
{
    auto* const spell = RE::TESForm::LookupByID<RE::MagicItem>(spellID);
    auto* const target = RE::TESForm::LookupByID<RE::TESObjectREFR>(targetID);
    auto* const player = RE::PlayerCharacter::GetSingleton();
    auto* const caster = player ? player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
    if (spell == nullptr || target == nullptr || caster == nullptr) {
        return "cast: missing spell, target or caster";
    }
    caster->CastSpellImmediate(spell, false, target, 1.0F, false, 0.0F, player);
    return std::format("cast {:08X} on {:08X}", spellID, targetID);
}

std::string probeCasting(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "no actor";
    }
    // From the actor state: Actor::IsWeaponDrawn reads false on 1.7 with the weapon or the hands drawn.
    const auto weaponState = actor->AsActorState()->GetWeaponState();
    std::string text = std::format("casting {:08X} drawn {} weapon {} combat {}", id, weaponState == RE::WEAPON_STATE::kDrawn,
                                   static_cast<int>(weaponState), actor->IsInCombat());
    auto& casters = actor->GetActorRuntimeData().magicCasters;
    for (std::size_t i = 0; i < std::size(casters); i++) {
        auto* const caster = casters[i];
        if (caster == nullptr) {
            continue;
        }
        const auto* const art = caster->castingArt;
        text += std::format("\n  caster {} state {} flags {:X} source {} art {:08X} {} magicNode {} children {}\n    attached {}", i,
                            static_cast<int>(caster->state.get()), caster->flags.underlying(),
                            static_cast<int>(caster->castingSource), art ? art->GetFormID() : 0,
                            art && art->GetModel() ? art->GetModel() : "", name(caster->magicNode),
                            children(caster->magicNode), fingerprint(caster->castingArtData.attachedArt.get()));
        // The spell in that hand and its effects' casting art: the caster's own art reads null on 1.7 while it shows.
        const auto* const spell = i < 2 ? actor->GetActorRuntimeData().selectedSpells[i] : nullptr;
        if (spell != nullptr) {
            std::string spellArt;
            for (const auto* const effect : spell->effects) {
                const auto* const base = effect != nullptr ? effect->baseEffect : nullptr;
                const auto* const casting = base != nullptr ? base->data.castingArt : nullptr;
                if (casting != nullptr && casting->GetModel() != nullptr && *casting->GetModel() != '\0') {
                    spellArt = casting->GetModel();
                    break;
                }
            }
            text += std::format("\n    spell {:08X} casting art {}", spell->GetFormID(), spellArt);
        }
    }
    return text;
}

std::string probeActors(float radius)
{
    std::string text = "actors";
    auto* const player = RE::PlayerCharacter::GetSingleton();
    const auto origin = player->GetPosition();
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        auto* const actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (actor == nullptr || actor->IsPlayerRef()) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const float distance = reference->GetPosition().GetDistance(origin);
        if (distance > radius) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        auto* const process = actor->GetActorRuntimeData().currentProcess;
        auto* const npc = actor->GetActorBase();
        auto* const file = npc ? npc->GetFile(0) : nullptr;
        text += std::format("\n  {:08X} npc {:08X} {} {} d={:.0f} level {} high {} 3D {} child {} face {}", actor->GetFormID(),
                            npc ? npc->GetFormID() : 0, file ? file->GetFilename() : "", npc ? npc->GetName() : "",
                            distance, process ? static_cast<int>(process->processLevel.get()) : -1,
                            process && process->high != nullptr, actor->Get3D() != nullptr, actor->IsChild(),
                            fingerprint(actor->GetFaceNodeSkinned()));
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

std::string moveProcess(std::uint32_t id, bool isHigh)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "no actor";
    }
    const bool result = isHigh ? actor->MoveToHigh() : actor->MoveToMiddleHigh();
    auto* const process = actor->GetActorRuntimeData().currentProcess;
    return std::format("move {:08X} {} = {} level now {} high {}", id, isHigh ? "high" : "middlehigh", result,
                       process ? static_cast<int>(process->processLevel.get()) : -1, process && process->high != nullptr);
}

std::string probeFace(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const face = actor ? actor->GetFaceNodeSkinned() : nullptr;
    if (face == nullptr) {
        return "no face";
    }
    std::string text = std::format("face {:08X} {}", id, name(face));
    RE::BSVisit::TraverseScenegraphGeometries(face, [&](RE::BSGeometry* geometry) {
        auto* const lighting = geometry->lightingShaderProp_cast();
        auto* const material = lighting ? static_cast<RE::BSLightingShaderMaterialBase*>(lighting->material) : nullptr;
        auto* const set = material ? material->textureSet.get() : nullptr;
        text += std::format("\n  {}", name(geometry));
        if (set != nullptr) {
            for (std::uint32_t slot = 0; slot < 8; slot++) {
                const char* const texture = set->GetTexturePath(static_cast<RE::BSTextureSet::Texture>(slot));
                if (texture != nullptr && *texture != '\0') {
                    text += std::format(" [{}] {}", slot, texture);
                }
            }
        }
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    return text;
}

std::string equipSpell(const std::vector<std::string>& args)
{
    auto* const spell = RE::TESForm::LookupByID<RE::SpellItem>(parseID(args.at(0)));
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(parseID(args.at(1)));
    auto* const objects = RE::BGSDefaultObjectManager::GetSingleton();
    auto* const slot = objects->GetObject<RE::BGSEquipSlot>(args.at(2) == "left" ? RE::DEFAULT_OBJECT::kLeftHandEquip
                                                                                 : RE::DEFAULT_OBJECT::kRightHandEquip);
    if (spell == nullptr || actor == nullptr || slot == nullptr) {
        return "equipspell: missing";
    }
    RE::ActorEquipManager::GetSingleton()->EquipSpell(actor, spell, slot);
    return std::format("equipped {:08X} on {:08X} {}", spell->GetFormID(), actor->GetFormID(), args.at(2));
}

std::string setCastingArt(const std::vector<std::string>& args)
{
    static const REL::Relocation<void (*)(RE::ActorMagicCaster*, RE::BGSArtObject*)> fn {REL::RelocationID(33369, 34150)};
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(parseID(args.at(0)));
    auto* const art = RE::TESForm::LookupByID<RE::BGSArtObject>(parseID(args.at(2)));
    if (actor == nullptr || art == nullptr) {
        return "setcastingart: missing";
    }
    auto* const caster = actor->GetActorRuntimeData().magicCasters[std::stoul(args.at(1))];
    if (caster == nullptr) {
        return "setcastingart: no caster";
    }
    fn(caster, art);
    return "set casting art";
}

std::string castAt(const std::vector<std::string>& args)
{
    // cast2 spell|source|target: casts from the actor `source` at `target` (a reference).
    auto* const spell = RE::TESForm::LookupByID<RE::MagicItem>(parseID(args.at(0)));
    auto* const source = RE::TESForm::LookupByID<RE::Actor>(parseID(args.at(1)));
    auto* const target = RE::TESForm::LookupByID<RE::TESObjectREFR>(parseID(args.at(2)));
    auto* const caster = source ? source->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
    if (spell == nullptr || target == nullptr || caster == nullptr) {
        return "cast2: missing";
    }
    caster->CastSpellImmediate(spell, false, target, 1.0F, false, 0.0F, source);
    return "cast2";
}

// An actor's race's decapitation armor models for its sex, and the copies the race keeps once an actor of it lost its
// head (1.7.99 0x1403E7930, CommonLib's TESRace::unk2B0..unk2C8).
std::string probeDecapitation(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const race = actor != nullptr ? actor->GetRace() : nullptr;
    auto* const npc = actor != nullptr ? actor->GetActorBase() : nullptr;
    if (race == nullptr || npc == nullptr) {
        return "no actor";
    }
    const auto sex = npc->GetSex() == RE::SEXES::kFemale ? 1U : 0U;
    std::string text = std::format("decapitation race {:08X} sex {}", race->GetFormID(), sex);
    if (const auto* const armor = race->decapitateArmors[sex]) {
        for (auto* const addon : armor->armorAddons) {
            const char* const model = addon != nullptr ? addon->bipedModels[sex].GetModel() : nullptr;
            if (model != nullptr && *model != '\0') {
                text += "\n  model " + meshPath(model);
            }
        }
    }
    // The handles the race's data load preloads for each sex (1.7.99 0x1403E7490).
    for (std::uint32_t handleSex = 0; handleSex < 2; handleSex++) {
        auto& handles = REL::RelocateMember<RE::BSTArray<void*>>(race, 0x280 + (0x18 * handleSex));
        std::size_t live = 0;
        std::size_t retired = 0;
        for (auto* const handle : handles) {
            const auto entries = modelEntries();
            const bool isLive = handle != nullptr && std::ranges::any_of(entries, [handle](const ModelEntry& view) {
                return view.entry == handle;
            });
            const auto state = handle != nullptr ? *reinterpret_cast<volatile std::uint32_t*>(static_cast<std::byte*>(handle) + 4) : 0U;
            const bool isRetired = state == 0xFFFFFFFF; // The extension retireModel writes.
            live += isLive && !isRetired ? 1 : 0;
            retired += isRetired ? 1 : 0;
        }
        text += std::format("\n  handles {} count {} live {} retired {}", handleSex, handles.size(), live, retired);
    }
    for (std::uint32_t slot = 0; slot < 2; slot++) {
        auto& node = REL::RelocateMember<RE::NiPointer<RE::NiNode>>(race, 0x2B0 + (0x10 * sex) + (8 * slot));
        text += std::format("\n  cache {} {}", slot, fingerprint(node.get()));
        if (node) {
            for (const auto& child : node->GetChildren()) {
                if (child) {
                    text += "\n    " + fingerprint(child.get());
                }
            }
        }
    }
    return text;
}

// The inventory-style menus' item preview: each loaded model and the shapes it shows.
std::string probePreview()
{
    auto* const manager = RE::Inventory3DManager::GetSingleton();
    if (manager == nullptr) {
        return "preview none";
    }
    std::string text = "preview";
    for (const auto& model : manager->GetRuntimeData().loadedModels) {
        // An armor shows its world model, the male one unless only the female is set.
        const RE::TESModel* object = model.modelObj != nullptr ? model.modelObj->As<RE::TESModel>() : nullptr;
        if (const auto* const biped = object == nullptr && model.modelObj != nullptr ? model.modelObj->As<RE::TESBipedModelForm>() : nullptr) {
            const auto* const male = biped->worldModels[0].GetModel();
            object = male != nullptr && *male != '\0' ? &biped->worldModels[0] : &biped->worldModels[1];
        }
        text += std::format("\n  item {:08X} model {} 3D {}", model.itemBase ? model.itemBase->GetFormID() : 0,
                            object != nullptr && object->GetModel() ? object->GetModel() : "-", fingerprint(model.spModel.get()));
    }
    return text;
}

// The arrows stuck in an actor (ExtraAttachedArrows3D): each one's projectile and the shapes named so it holds.
std::string probeArrows(std::uint32_t id, const std::string& needle)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    const auto* const arrows = actor != nullptr ? actor->extraList.GetByType<RE::ExtraAttachedArrows3D>() : nullptr;
    if (arrows == nullptr) {
        return "arrows none";
    }
    std::string text = "arrows";
    for (const auto& item : arrows->data) {
        if (item.arrow3D) {
            text += std::format("\n  arrow {:08X} {} named {}", item.source ? item.source->GetFormID() : 0,
                                name(item.arrow3D.get()), countNamed(item.arrow3D.get(), lower(needle)));
        }
    }
    return text;
}

// What the player holds with the grab key.
std::string probeGrabbed()
{
    auto* const player = RE::PlayerCharacter::GetSingleton();
    const auto held = player != nullptr ? player->GetGrabbedRef() : RE::NiPointer<RE::TESObjectREFR> {};
    return held ? std::format("grabbed {:08X} 3D {}", held->GetFormID(), name(held->Get3D())) : std::string("grabbed none");
}

std::string probeAnimationObjects(const std::string& filter)
{
    static const REL::Relocation<AnimationObjectsData**> singleton {REL::RelocationID(514179, 400328)};
    auto* const data = *singleton.get();
    if (data == nullptr) {
        return "no animation objects";
    }
    std::string text = std::format("animation objects {}", data->size);
    for (std::uint32_t i = 0; i < data->size && data->entries != nullptr; i++) {
        const auto& entry = data->entries[i];
        RE::NiPointer<RE::TESObjectREFR> owner;
        RE::LookupReferenceByHandle(entry.handle, owner);
        const auto* const model = entry.object ? entry.object->GetModel() : nullptr;
        const auto line = std::format("{:08X} object {:08X} {} visible {} 3D {}", owner ? owner->GetFormID() : 0,
                                      entry.object ? entry.object->GetFormID() : 0, model ? model : "",
                                      entry.isVisible, fingerprint(entry.attachedObject));
        if (filter.empty() || lower(line).find(lower(filter)) != std::string::npos) {
            text += "\n  " + line;
        }
    }
    return text;
}

// An actor's body part preload (gore and dismemberment models) and dismembered limbs.
std::string probeBodyParts(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "no actor";
    }
    auto* const process = actor->GetActorRuntimeData().currentProcess;
    auto* const middle = process ? process->middleHigh : nullptr;
    const auto* const race = actor->GetRace();
    const auto* const data = race ? race->bodyPartData : nullptr;
    std::string text = std::format("body parts {:08X} race data {:08X} model {} preload {} limbs extra {}", id,
                                   data ? data->GetFormID() : 0, data && data->GetModel() ? data->GetModel() : "",
                                   middle ? static_cast<const void*>(middle->bodyPartPreload.get()) : nullptr,
                                   actor->extraList.HasType(RE::ExtraDataType::kDismemberedLimbs));
    if (data != nullptr) {
        for (const auto* const part : data->parts) {
            const char* const model = part ? part->explosionSpecialDebris.GetModel() : nullptr;
            if (model != nullptr && *model != '\0') {
                text += std::format("\n  part {} limb {}", part->partName.c_str(), model);
            }
        }
    }
    return text;
}

// An actor's head parts (with their extra parts) and its facegen path.
std::string probeHeadParts(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const npc = actor ? actor->GetActorBase() : nullptr;
    if (npc == nullptr) {
        return "no actor";
    }
    std::string text = std::format("head parts {:08X} facegen {}", id, facegenPath(*npc));
    const std::function<void(const RE::BGSHeadPart*, int)> add = [&](const RE::BGSHeadPart* part, int depth) {
        if (part == nullptr || depth > 3) {
            return;
        }
        text += std::format("\n  {:08X} type {} {}", part->GetFormID(), static_cast<int>(part->type.get()),
                            part->GetModel() ? part->GetModel() : "");
        for (std::size_t i = 0; i < std::size(part->morphs); i++) {
            const char* const morph = part->morphs[i].GetModel();
            if (morph != nullptr && *morph != '\0') {
                text += std::format("\n    morph {} {:08X} {}", i, part->GetFormID(), morph);
            }
        }
        for (const auto* const extra : part->extraParts) {
            add(extra, depth + 1);
        }
    };
    for (std::int8_t i = 0; i < npc->numHeadParts && npc->headParts != nullptr; i++) {
        add(npc->headParts[i], 0);
    }
    return text;
}

// The biped parts of the player's first-person biped.
std::string probeFirstPerson()
{
    auto* const player = RE::PlayerCharacter::GetSingleton();
    std::string text = "1st person " + fingerprint(player->Get3D(true));
    if (const auto& biped = player->GetBiped(true)) {
        for (const auto& object : biped->objects) {
            if (object.part != nullptr && object.partClone
                && reinterpret_cast<std::uintptr_t>(object.part) != ~std::uintptr_t {0}) {
                text += std::format("\n    part {} -> {}", object.part->GetModel(), fingerprint(object.partClone.get()));
            }
        }
    }
    return text;
}

// What the controls and the AI make actors do, through the same engine calls, so no input or window focus is needed.

// An action as a control or the AI performs it: the player's ready-weapon control performs ActionDraw so (1.7.99
// 0x140776450), the attack control ActionRightAttack.
std::string performAction(std::uint32_t id, const std::string& name)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* action = RE::TESForm::LookupByEditorID<RE::BGSAction>(name);
    const bool isHex = !name.empty() && name.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
    action = action != nullptr || !isHex ? action : RE::TESForm::LookupByID<RE::BGSAction>(parseID(name));
    if (actor == nullptr || action == nullptr) {
        return "action: no actor or action";
    }
    auto* const data = RE::TESActionData::Create();
    if (data == nullptr) {
        return "action: no action data";
    }
    data->source = RE::NiPointer<RE::TESObjectREFR>(actor);
    data->action = action;
    static const REL::Relocation<bool (*)(RE::TESActionData*)> process {REL::RelocationID(40551, 41557)};
    const bool isDone = process(data);
    data->~TESActionData();
    RE::free(data);
    return std::format("action {:08X} {} = {}", id, name, isDone);
}

// Weapons whose enchantment has an effect with enchant art (the art the drawn weapon shows), with that art's model.
std::string probeEnchantArt()
{
    std::string text = "enchant art";
    for (auto* const form : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESObjectWEAP>()) {
        auto* const enchantment = form != nullptr ? form->formEnchanting : nullptr;
        if (enchantment == nullptr) {
            continue;
        }
        for (auto* const effect : enchantment->effects) {
            const auto* const base = effect != nullptr ? effect->baseEffect : nullptr;
            const auto* const art = base != nullptr ? base->data.enchantEffectArt : nullptr;
            if (art != nullptr && art->GetModel() != nullptr && *art->GetModel() != '\0') {
                text += std::format("\n  {:08X} [{}] art {:08X} {}", form->GetFormID(), form->GetName(), art->GetFormID(), art->GetModel());
                break;
            }
        }
    }
    return text;
}

std::string probePlayerFlags()
{
    auto* const player = RE::PlayerCharacter::GetSingleton();
    if (player == nullptr) {
        return "player flags: no player";
    }
    const auto& flags = player->GetPlayerFlags();
    const auto& state = player->AsActorState()->actorState1;
    return std::format("player flags ai to pos {} from pos {} package {} sit {} weapon {}", flags.aiControlledToPos,
                       flags.aiControlledFromPos, flags.aiControlledPackage, static_cast<int>(state.sitSleepState),
                       static_cast<int>(player->AsActorState()->GetWeaponState()));
}

// An actor's animation graph manager and the managers it follows (a sitter's furniture, a rider's mount: 1.7.99
// 0x140BC0C00 adds them to its dependents at +0x58), against the current manager of the reference it occupies.
std::string probeGraphs(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "graphs: no actor";
    }
    const auto managerOf = [](RE::TESObjectREFR* reference) -> RE::BSAnimationGraphManager* {
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
        return reference != nullptr && reference->GetAnimationGraphManager(manager) ? manager.get() : nullptr;
    };
    auto* const own = managerOf(actor);
    RE::NiPointer<RE::TESObjectREFR> occupied = actor->GetOccupiedFurniture().get();
    if (RE::NiPointer<RE::Actor> mount; !occupied && actor->GetMount(mount) && mount) {
        occupied.reset(mount.get());
    }
    auto* const occupiedManager = managerOf(occupied.get());
    std::string text = std::format("graphs {:08X} manager {} occupies {:08X} its manager {}", id, static_cast<const void*>(own),
                                   occupied ? occupied->GetFormID() : 0, static_cast<const void*>(occupiedManager));
    RE::NiPointer<RE::Actor> mount;
    RE::NiPointer<RE::Actor> rider;
    std::ignore = actor->GetMount(mount);
    std::ignore = actor->GetMountedBy(rider);
    text += std::format(" mount {:08X} rider {:08X} sit {}", mount ? mount->GetFormID() : 0, rider ? rider->GetFormID() : 0,
                        static_cast<int>(actor->AsActorState()->GetSitSleepState()));
    // A followed manager is current while it is its holder's (the graphs name their holder): one the holder replaced
    // is stale.
    std::size_t stale = 0;
    if (own != nullptr) {
        for (const auto& dependent : own->subManagers) {
            // The low bit is a flag the add stores with the pointer; the entry is read, never copied.
            auto* const followed = reinterpret_cast<RE::BSAnimationGraphManager*>(reinterpret_cast<std::uintptr_t>(dependent.get()) & ~std::uintptr_t {1});
            RE::TESObjectREFR* holder = nullptr;
            if (followed != nullptr) {
                for (const auto& graph : followed->graphs) {
                    if (graph && graph->holder != nullptr) {
                        holder = graph->holder;
                        break;
                    }
                }
            }
            const bool isCurrent = holder != nullptr && managerOf(holder) == followed;
            stale += isCurrent ? 0 : 1;
            text += std::format("\n  follows {} of {:08X} current {}", static_cast<const void*>(followed), holder ? holder->GetFormID() : 0,
                                isCurrent);
        }
    }
    return text + std::format("\n  follows {} stale {}", own != nullptr ? own->subManagers.size() : 0, stale);
}

// An actor's ragdoll as havok has it: its bodies' motion types, how many are in the world and in an active island, how
// fast they move, and the actor's ragdoll, knock and life states.
std::string probeRagdoll(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "ragdoll: no actor";
    }
    std::map<int, std::size_t> motions;
    std::size_t bodies = 0;
    std::size_t inWorld = 0;
    std::size_t active = 0;
    float fastest = 0.0F;
    std::vector<RE::NiAVObject*> pending;
    if (auto* const root = actor->Get3D()) {
        pending.push_back(root);
    }
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        auto* const collision = object->collisionObject ? skyrim_cast<RE::bhkNiCollisionObject*>(object->collisionObject.get()) : nullptr;
        auto* const body = collision != nullptr && collision->body ? skyrim_cast<RE::bhkRigidBody*>(collision->body.get()) : nullptr;
        if (auto* const entity = body != nullptr ? static_cast<RE::hkpRigidBody*>(body->referencedObject.get()) : nullptr) {
            bodies++;
            motions[static_cast<int>(entity->motion.type.get())]++;
            inWorld += entity->world != nullptr ? 1 : 0;
            active += entity->simulationIsland != nullptr && entity->simulationIsland->isInActiveIslandsArray ? 1 : 0;
            std::array<float, 4> velocity {};
            _mm_storeu_ps(velocity.data(), entity->motion.linearVelocity.quad);
            fastest = std::max(fastest, std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]));
        }
        if (auto* const node = object->AsNode()) {
            for (const auto& child : node->GetChildren()) {
                if (child) {
                    pending.push_back(child.get());
                }
            }
        }
    }
    std::string text = std::format("ragdoll {:08X} bodies {} in world {} active {} fastest {:.3f} motions", id, bodies, inWorld, active, fastest);
    for (const auto& [type, count] : motions) {
        text += std::format(" {}x{}", type, count);
    }
    const auto* const state = actor->AsActorState();
    const auto& data = actor->GetActorRuntimeData();
    const auto* const process = data.currentProcess;
    return text + std::format(" ragdolled {} knock {} life {} process {} bits {:08X} flags {:08X}", actor->IsInRagdollState(),
                              static_cast<int>(state->GetKnockState()), static_cast<int>(state->GetLifeState()),
                              process != nullptr ? static_cast<int>(process->processLevel.underlying()) : -1,
                              data.boolBits.underlying(), data.boolFlags.underlying());
}

// How far an actor is from the player, whether it is a teammate, its package and movement, and whether its havok is set up
// with its character controller in the world: an actor whose controller is not walks in place.
std::string probeFollowing(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const player = RE::PlayerCharacter::GetSingleton();
    if (actor == nullptr || player == nullptr) {
        return "following: no actor";
    }
    const auto* const package = actor->GetCurrentPackage();
    const auto* const controller = actor->GetCharController();
    const auto* const loaded = actor->loadedData;
    const auto position = actor->GetPosition();
    const auto& state = actor->AsActorState()->actorState1;
    float speed = 0.0F;
    actor->GetGraphVariableFloat("Speed", speed);
    return std::format("following {:08X} distance {:.0f} pos {:.0f} {:.0f} {:.0f} teammate {} package {:08X} walk {} run {} sit {} graph speed {:.0f} "
                       "havok {} controller in world {}",
                       id, position.GetDistance(player->GetPosition()), position.x, position.y, position.z, actor->IsPlayerTeammate(),
                       package != nullptr ? package->GetFormID() : 0, static_cast<int>(state.walking), static_cast<int>(state.running),
                       static_cast<int>(actor->AsActorState()->GetSitSleepState()), speed, loaded != nullptr && (loaded->flags & 1) != 0,
                       controller != nullptr && controller->GetHavokWorld() != nullptr);
}

// A body part's limb model (NAM1).
std::string setLimb(std::uint32_t id, const std::string& partName, const std::string& model)
{
    auto* const data = RE::TESForm::LookupByID<RE::BGSBodyPartData>(id);
    if (data == nullptr) {
        return "setlimb: no body part data";
    }
    for (auto* const part : data->parts) {
        if (part != nullptr && lower(part->partName.c_str()).find(lower(partName)) != std::string::npos) {
            const std::string old = part->explosionSpecialDebris.GetModel() ? part->explosionSpecialDebris.GetModel() : "";
            part->explosionSpecialDebris.SetModel(model.c_str());
            return std::format("limb {:08X} {} {} (was {})", id, part->partName.c_str(), model, old);
        }
    }
    return "setlimb: no part named " + partName;
}

std::string playerState()
{
    auto* const player = RE::PlayerCharacter::GetSingleton();
    auto* const cell = player ? player->GetParentCell() : nullptr;
    const auto position = player ? player->GetPosition() : RE::NiPoint3 {};
    const auto* const calendar = RE::Calendar::GetSingleton();
    return std::format("state cell {:08X} {} interior {} pos {:.0f} {:.0f} {:.0f} 3D {} first person {} sit {} days {:.6f}",
                       cell ? cell->GetFormID() : 0, cell && cell->GetFullName() ? cell->GetFullName() : "",
                       cell && cell->IsInteriorCell(), position.x, position.y, position.z,
                       player && player->Get3D() != nullptr, RE::PlayerCamera::GetSingleton()->IsInFirstPerson(),
                       player ? static_cast<int>(player->AsActorState()->GetSitSleepState()) : -1,
                       calendar ? calendar->GetCurrentGameTime() : 0.0F);
}

}
// NOLINTEND
