#include "PCH.h"

#include "HolderReload.h"

#include "Engine.h"
#include "Paths.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

namespace {

    // Address Library IDs of SE and AE; addresses are 1.7.99.

    // BSValueNode's value, the index of its addon node, which CommonLib does not declare (0x1402E5C00).
    constexpr std::ptrdiff_t VALUE_NODE_VALUE_OFFSET = 0x12C;
    // The form flag Set3D tests before it counts a reference in its base's destruction preload (0x1402EB06D).
    constexpr std::uint32_t DESTRUCTION_PRELOAD_FORM_FLAG = 1U << 24;
    // An addon node's DNAM flag for a master particle system, which Load3D's addon attach skips (0x1402E5C00).
    constexpr std::uint8_t MASTER_PARTICLE_SYSTEM_FLAG = 1U << 0;
    // An addon node's DNAM flag for TES's always-loaded preload (1.7.99 0x1401A83D0).
    constexpr std::uint8_t ALWAYS_LOADED_FLAG = 1U << 1;
    // A hazard flag CommonLib does not name: its 3D setup sets it after building the 3D, light and loop sound, and
    // skips all of that while it is set (0x1407EEA30).
    constexpr std::uint32_t HAZARD_APPEARED_FLAG = 1U << 2;
    // A sky flag CommonLib does not name: Sky::SetClimate raises it (0x140414FB0), and the sky's update then loads the
    // climate's night sky and clears it.
    constexpr std::uint32_t CLIMATE_MODEL_CHANGED_FLAG = 1U << 6;
    // TES's session preload slots (SE, AE), with their preload and release at 0x1401A83D0..0x1401A8CA0.
    constexpr std::ptrdiff_t ALWAYS_LOADED_SLOT = 0x18; // Into TES's second runtime data: 1.7.99 TES+0x160.
    constexpr std::ptrdiff_t BODY_PART_DATA_SLOT = 0x28; // 1.7.99 TES+0x170.
    constexpr std::ptrdiff_t BLOOD_SLOT = 0x30; // 1.7.99 TES+0x178.

    /// @brief The destruction data of a base that has stages, nullptr for a base without.
    auto destructionData(RE::TESBoundObject& base) -> RE::DestructibleObjectData*
    {
        const auto* const destructible = base.As<RE::BGSDestructibleObjectForm>();
        auto* const data = destructible != nullptr ? destructible->data : nullptr;
        return (data != nullptr) && data->stages != nullptr ? data : nullptr;
    }

    /// @brief The paths a magic item's preload holds, as the engine's visit gives them to the preload (0x140150E80).
    class PreloadPaths final : public RE::MagicItem::PreloadableVisitor {
    public:
        void VisitModel(RE::TESModel* model) override
        {
            if (model != nullptr) {
                m_paths.push_back(Paths::model(*model));
            }
        }

        void VisitWeapon(RE::TESObjectWEAP* weapon) override
        {
            if (weapon != nullptr) {
                m_paths.push_back(Paths::model(*weapon));
            }
        }

        [[nodiscard]] auto paths() const -> const std::vector<std::string>& { return m_paths; }

    private:
        std::vector<std::string> m_paths;
    };

    /// @brief The casting art a caster shows: the one it is to attach, else, as CheckAttachCastingArt forgets it once
    /// attached (0x1405C1F30), its selected spell's, which is what the engine gave it (0x1406D7510).
    auto shownCastingArt(const RE::Actor& actor,
                         const RE::ActorMagicCaster& caster) -> RE::BGSArtObject*
    {
        if (caster.castingArt != nullptr) {
            return caster.castingArt;
        }
        if (!caster.flags.all(RE::ActorMagicCaster::Flags::kCastingArtAttached) || !caster.castingArtData.attachedArt) {
            return nullptr;
        }

        const std::span spells(actor.GetActorRuntimeData().selectedSpells);
        const auto source = static_cast<std::ptrdiff_t>(caster.castingSource);
        const auto* const spell = std::cmp_less(source, spells.size()) ? *std::next(spells.begin(), source) : nullptr;
        const auto* const effect = spell != nullptr ? spell->GetAVEffect() : nullptr;
        return effect != nullptr ? effect->data.castingArt : nullptr;
    }

    /// @brief The data handler's addon node at index `value`, as the engine looks it up (0x1401BA9D0); nullptr for
    /// none.
    auto addonNode(const RE::TESDataHandler& dataHandler,
                   std::uint32_t value) -> const RE::BGSAddonNode*
    {
        const auto& addonNodes = dataHandler.addonNodes;
        if (value >= addonNodes.free_idx()) {
            return nullptr;
        }

        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
        return addonNodes[static_cast<std::uint16_t>(value)];
    }

    auto isMasterParticleSystem(const RE::BGSAddonNode& addon) -> bool
    {
        return (addon.data.flags.underlying() & MASTER_PARTICLE_SYSTEM_FLAG) != 0;
    }

    /// @brief Calls back for each value node under the root, with its value (an addon index), as the engine's addon
    /// attach walks the tree (the addons' own value nodes included).
    template <class Visit>
    void forEachValueNode(RE::NiAVObject* root,
                          const Visit& visit)
    {
        std::vector<RE::NiAVObject*> pending;
        if (root != nullptr) {
            pending.push_back(root);
        }
        while (!pending.empty()) {
            auto* const node = pending.back()->AsNode();
            pending.pop_back();
            if (node == nullptr) {
                continue;
            }
            if (auto* const valueNode = netimmerse_cast<RE::BSValueNode*>(node)) {
                visit(
                    *valueNode,
                    REL::RelocateMember<std::uint32_t>(valueNode, VALUE_NODE_VALUE_OFFSET));
            }
            for (const auto& child : node->GetChildren()) {
                if (child) {
                    pending.push_back(child.get());
                }
            }
        }
    }

    /// @brief forEachValueNode() over every loaded reference's 3D, the player's first-person 3D too.
    template <class Visit> void forEachLoadedValueNode(const Visit& visit)
    {
        RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
            if (reference != nullptr) {
                forEachValueNode(reference->Get3D(false), visit);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        if (const auto* const player = RE::PlayerCharacter::GetSingleton()) {
            forEachValueNode(player->Get3D(true), visit);
        }
    }

    /// @brief BSParticleSystemManager: a node whose children are the master particle systems, at their addon's index.
    auto particleSystemManager() -> RE::NiNode*
    {
        static const REL::Relocation<RE::NiNode**> manager {REL::RelocationID(524630, 411270)};
        return *manager;
    }

    /// @brief The master particle system addons, each with a slot in the manager.
    auto masterParticleSystemAddons(const RE::TESDataHandler& dataHandler) -> std::vector<RE::BGSAddonNode*>
    {
        std::vector<RE::BGSAddonNode*> addons;
        const auto* const manager = particleSystemManager();
        for (auto* const addon : dataHandler.addonNodes) {
            if (manager != nullptr && addon != nullptr && isMasterParticleSystem(*addon)
                && addon->index < manager->GetChildren().capacity()) {
                addons.push_back(addon);
            }
        }
        return addons;
    }

    /// @brief The master a value node shows and holds (set at 1.7.99 0x140FD3430).
    auto masterOf(RE::BSValueNode& node) -> RE::NiPointer<RE::NiAVObject>&
    {
        constexpr std::ptrdiff_t MASTER_OFFSET = 0x130;
        return REL::RelocateMember<RE::NiPointer<RE::NiAVObject>>(&node, MASTER_OFFSET);
    }

    /// @brief Lets go of the masters the value nodes in the database's copies of the shown models hold.
    /// @details The build of a master registers the value node it was queued for (1.7.99 0x140FEFB40), which is the
    /// model's own when the model's load queued it, and that node holds the master too. The copies are not shown, so
    /// their nodes only let go; the purge could not free the master otherwise. The copies looked at are those of the
    /// models the loaded references and actor parts show.
    template <class Masters> void releaseMastersOfModels(const Masters& masters)
    {
        std::unordered_set<std::string> paths;
        const auto addModel = [&paths](const RE::TESModel* model) -> void {
            if (model != nullptr) {
                if (auto path = Paths::model(*model); !path.empty()) {
                    paths.insert(std::move(path));
                }
            }
        };
        const auto addReference = [&addModel](RE::TESObjectREFR& reference) -> void {
            if (reference.Get3D() == nullptr) {
                return;
            }
            auto* const base = reference.GetBaseObject();
            addModel(base != nullptr ? base->As<RE::TESModel>() : nullptr);
            const auto* const actor = reference.As<RE::Actor>();
            if (actor == nullptr) {
                return;
            }
            for (const bool isFirstPerson : {false, true}) {
                const auto& biped = actor->GetBiped(isFirstPerson);
                if (!biped) {
                    continue;
                }
                for (const auto& object : biped->objects) {
                    // An empty slot holds all bits set rather than nullptr.
                    if (reinterpret_cast<std::uintptr_t>(object.part) != ~std::uintptr_t {0}) {
                        addModel(object.part);
                    }
                }
            }
        };
        RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
            if (reference != nullptr) {
                addReference(*reference);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
            addReference(*player);
        }

        for (const auto& path : paths) {
            const auto model = Engine::loadedModel(path);
            forEachValueNode(model.get(), [&masters](RE::BSValueNode& node, std::uint32_t /*value*/) -> void {
                if (auto& master = masterOf(node); master && masters.contains(master.get())) {
                    master.reset();
                }
            });
        }
    }

    /// @brief The sound that follows a reference's 3D, nullptr for none: a light's loop sound (Load3D, 0x1402EA757) or
    /// a hazard's sound (0x1407EE770).
    auto followingSound(RE::TESObjectREFR& reference) -> RE::BSSoundHandle*
    {
        RE::BSSoundHandle* sound = nullptr;
        if (auto* const hazard = reference.As<RE::Hazard>()) {
            sound = &hazard->GetHazardRuntimeData().sound;
        } else {
            const auto* const base = reference.GetBaseObject();
            auto* const extraSound = base != nullptr && base->GetFormType() == RE::FormType::Light
                ? reference.extraList.GetByType<RE::ExtraSound>()
                : nullptr;
            sound = extraSound != nullptr ? &extraSound->handle : nullptr;
        }

        return (sound != nullptr) && sound->IsValid() ? sound : nullptr;
    }

    /// @brief Whether releaseStars() let go of the stars, for restoreStars().
    auto areStarsReleased() -> bool&
    {
        static bool isReleased = false;
        return isReleased;
    }

    auto tesSlot(std::ptrdiff_t offset) -> void*
    {
        return REL::RelocateMember<void*>(&RE::TES::GetSingleton()->GetRuntimeData2(), offset);
    }

    void callTES(REL::RelocationID id)
    {
        const REL::Relocation<void (*)(RE::TES*)> fn {id};
        fn(RE::TES::GetSingleton());
    }

    /// @brief The camera shake the player camera loads with its creation: the model's handle and master (1.7.99
    /// 0x1405582F0). Its readers take the model, which they check for none (0x1405584A0, 0x140558600), from this data.
    struct CameraShake {
        std::uint64_t unk00; // 00
        void* handle; // 08
        RE::NiPointer<RE::NiNode> model; // 10
    };

    auto cameraShake() -> CameraShake*&
    {
        static const REL::Relocation<CameraShake**> data {REL::RelocationID(516446, 402624)};
        return *data;
    }

    /// @brief The handles the lockpicking preload at the first game load holds, in the order of its demands: skeleton key,
    /// lockpick, shiv (1.7.99 0x14094D8D0). The menu demands its own while it is open.
    auto lockpickingHandles() -> std::span<void*, 3>
    {
        static const REL::Relocation<void**> first {REL::RelocationID(519725, 406280)};
        return std::span<void*, 3>(first.get(), 3);
    }

    /// @brief The handles of a race's decapitation armor models for a sex, both weights, which its data load preloads
    /// for the session (1.7.99 0x1403E7490) and its ClearData lets go of (0x1403E3B30).
    auto decapitationHandles(RE::TESRace& race,
                             std::uint32_t sex) -> RE::BSTArray<void*>&
    {
        constexpr std::ptrdiff_t HANDLES_OFFSET = 0x280;
        constexpr std::ptrdiff_t SEX_STRIDE = 0x18;
        return REL::RelocateMember<RE::BSTArray<void*>>(&race,
                                                        HANDLES_OFFSET + (SEX_STRIDE * static_cast<std::ptrdiff_t>(sex)));
    }

    /// @brief A race's decapitation models for a sex, kept from its first decapitation for the session: two nodes the
    /// fill (1.7.99 0x1403E7930) attaches the masters of the armor's weighted pair to. CommonLib's unk2B0 to unk2C8.
    auto decapitationNodes(RE::TESRace& race,
                           std::uint32_t sex) -> std::array<RE::NiPointer<RE::NiNode>*, 2>
    {
        constexpr std::ptrdiff_t NODES_OFFSET = 0x2B0;
        constexpr std::ptrdiff_t SEX_STRIDE = 0x10;
        const auto offset = NODES_OFFSET + (SEX_STRIDE * static_cast<std::ptrdiff_t>(sex));
        return {
            &REL::RelocateMember<RE::NiPointer<RE::NiNode>>(&race, offset),
            &REL::RelocateMember<RE::NiPointer<RE::NiNode>>(&race, offset + 8),
        };
    }

    /// @brief The path of a master a race's copy node holds: one of the sex's decapitation armor models, either weight,
    /// as the fill demands them. Empty when it is none of them loaded.
    auto decapitationPathOf(const RE::TESRace& race,
                            std::uint32_t sex,
                            const RE::NiAVObject& master) -> std::string
    {
        const auto* const armor = race.decapitateArmors[sex];
        if (armor == nullptr) {
            return {};
        }
        for (const auto* const addon : armor->armorAddons) {
            if (addon == nullptr) {
                continue;
            }
            for (const bool isCounterpart : {false, true}) {
                auto path = Paths::model(addon->bipedModels[sex], isCounterpart);
                if (!path.empty() && Engine::loadedModel(path).get() == &master) {
                    return path;
                }
            }
        }
        return {};
    }

}

auto HolderReload::addonModels(RE::TESObjectREFR& reference) -> std::vector<HolderReload::Shown>
{
    std::vector<Shown> models;
    auto* const root = reference.Get3D();
    const auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (root == nullptr || dataHandler == nullptr) {
        return models;
    }

    std::unordered_set<const RE::BGSAddonNode*> seen;
    forEachValueNode(root, [&](RE::BSValueNode& /*node*/, std::uint32_t value) -> void {
        const auto* const addon = addonNode(*dataHandler, value);
        if (addon != nullptr && !isMasterParticleSystem(*addon) && seen.insert(addon).second) {
            auto path = Paths::model(*addon);
            if (!path.empty()) {
                models.push_back({.path = std::move(path), .model = addon});
            }
        }
    });
    return models;
}

auto HolderReload::masterParticleSystems() -> std::vector<HolderReload::Shown>
{
    std::vector<Shown> models;
    auto* const manager = particleSystemManager();
    const auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (manager == nullptr || dataHandler == nullptr) {
        return models;
    }
    auto& children = manager->GetChildren();
    for (const auto* const addon : masterParticleSystemAddons(*dataHandler)) {
        if (*std::next(children.begin(), static_cast<std::ptrdiff_t>(addon->index))) {
            models.push_back({.path = Paths::model(*addon), .model = addon});
        }
    }
    return models;
}

auto HolderReload::releaseMasterParticleSystems(const std::unordered_set<std::string>& paths)
    -> std::vector<ReleasedMaster>
{
    std::vector<ReleasedMaster> released;
    auto* const manager = particleSystemManager();
    const auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (manager == nullptr || dataHandler == nullptr) {
        return released;
    }

    static const REL::Relocation<RE::BSReadWriteLock*> lock {REL::RelocationID(524631, 411271)};
    const RE::BSWriteLockGuard guard(*lock);
    auto& children = manager->GetChildren();
    std::unordered_map<const RE::NiAVObject*, std::size_t> masters;
    for (auto* const addon : masterParticleSystemAddons(*dataHandler)) {
        const auto* const slot = std::next(children.begin(), static_cast<std::ptrdiff_t>(addon->index));
        if (!paths.contains(Paths::model(*addon)) || !*slot) {
            continue;
        }

        // The value nodes registered with the master (1.7.99 0x140FFB610), unloaded ones too, hold it back.
        const auto master = *slot;
        manager->DetachChildAt(addon->index);
        auto& entry = released.emplace_back(ReleasedMaster {.addon = addon});
        constexpr std::ptrdiff_t EMITTERS_OFFSET = 0x128;
        for (const auto& node : REL::RelocateMember<RE::BSTArray<RE::NiPointer<RE::BSValueNode>>>(
                 master.get(), EMITTERS_OFFSET)) {
            if (node) {
                entry.nodes.push_back(node);
            }
        }
        masters.emplace(master.get(), released.size() - 1);
    }

    // So do the loaded ones its update dropped (hidden ones, 0x140FFBAF0), which keep their link.
    forEachLoadedValueNode([&](RE::BSValueNode& node, std::uint32_t /*value*/) -> void {
        const auto found = masters.find(masterOf(node).get());
        if (found != masters.end()
            && std::ranges::find(released.at(found->second).nodes,
                                 &node,
                                 [](const auto& held) -> const RE::BSValueNode* { return held.get(); })
                == released.at(found->second).nodes.end()) {
            released.at(found->second).nodes.emplace_back(&node);
        }
    });
    for (const auto& entry : released) {
        for (const auto& node : entry.nodes) {
            masterOf(*node).reset();
        }
    }
    if (!masters.empty()) {
        releaseMastersOfModels(masters);
    }
    return released;
}

void HolderReload::restoreMasterParticleSystems(const std::vector<ReleasedMaster>& masters)
{
    // As the addon attach registers a value node (1.7.99 0x1402E5E10), keeping its visibility: the first ones queue
    // the new master, built from the new model at a later frame (0x140FEFB40), and every one is registered with it. A
    // node no longer in a 3D is left out; a master no node shows is queued alone, as the always-loaded preload does.
    static const REL::Relocation<void (*)(RE::BGSAddonNode*, RE::BSValueNode*)> showMaster {
        REL::RelocationID(16470, 16817)};
    static const REL::Relocation<void (*)(RE::NiNode*, std::uint32_t, RE::BSValueNode*)> registerNode {
        REL::RelocationID(74849, 76597)};
    for (const auto& [addon, nodes] : masters) {
        bool isShown = false;
        for (const auto& node : nodes) {
            if (node->parent != nullptr) {
                showMaster(addon, node.get());
                registerNode(particleSystemManager(), addon->index, node.get());
                isShown = true;
            }
        }
        if (!isShown) {
            showMaster(addon, nullptr);
        }
    }
}

auto HolderReload::kind(const RE::TESObjectREFR& reference) -> HolderReload::Kind
{
    switch (reference.GetFormType()) {
    case RE::FormType::PlacedHazard:
        return Kind::HAZARD;
    case RE::FormType::ProjectileMissile:
    case RE::FormType::ProjectileArrow:
    case RE::FormType::ProjectileGrenade:
    case RE::FormType::ProjectileBeam:
    case RE::FormType::ProjectileFlame:
    case RE::FormType::ProjectileCone:
    case RE::FormType::ProjectileBarrier:
        return Kind::NEVER;
    default:
        break;
    }

    // An explosion's form type is Reference (0x1407E3AF0).
    const auto* const base = reference.GetBaseObject();
    if (base != nullptr && base->GetFormType() == RE::FormType::Explosion) {
        return Kind::NEVER;
    }

    return Kind::OBJECT;
}

auto HolderReload::stopHolders(RE::TESObjectREFR& reference) -> bool
{
    auto* const sound = followingSound(reference);
    if (sound == nullptr) {
        return false;
    }

    Engine::stopFollowing(*sound);
    return true;
}

void HolderReload::followHoldersAgain(RE::TESObjectREFR& reference)
{
    auto* const sound = followingSound(reference);
    auto* const root = reference.Get3D();
    if (sound != nullptr && root != nullptr) {
        sound->SetObjectToFollow(root);
    }
}

void HolderReload::releaseAfterUnload(RE::TESObjectREFR& reference,
                                      Kind kind)
{
    if (kind != Kind::HAZARD) {
        return;
    }

    // A hazard that keeps its 3D (another thread held the lock) keeps its model and its first appearance too.
    auto* const hazard = reference.As<RE::Hazard>();
    if (hazard == nullptr || hazard->Get3D() != nullptr) {
        return;
    }

    auto& data = hazard->GetHazardRuntimeData();
    Engine::releaseModelHandle(data.hazardDBHandle);
    data.hazardDBHandle = nullptr;
    data.flags = static_cast<RE::Hazard::Flags>(data.flags.underlying() & ~HAZARD_APPEARED_FLAG);
}

auto HolderReload::reloadAfterPurge(RE::TESObjectREFR& reference,
                                    Kind kind) -> bool
{
    if (kind != Kind::HAZARD) {
        return false;
    }

    auto* const hazard = reference.As<RE::Hazard>();
    if (hazard == nullptr) {
        return false;
    }

    // Initialize demands into the slot (0x1407EDCF0); a handle left in it would hold the old entry.
    if (hazard->GetHazardRuntimeData().hazardDBHandle != nullptr) {
        Logger::warn("Hazard {:08X} still holds its model; it is not loaded again", hazard->GetFormID());
        return false;
    }

    hazard->Initialize();
    return true;
}

auto HolderReload::starsPath() -> std::string
{
    const auto* const sky = RE::Sky::GetSingleton();
    if (sky == nullptr || sky->stars == nullptr || !sky->stars->stars || sky->currentClimate == nullptr) {
        return {};
    }

    return Paths::model(sky->currentClimate->nightSky);
}

auto HolderReload::releaseStars(const std::unordered_set<std::string>& paths) -> bool
{
    const auto* const sky = RE::Sky::GetSingleton();
    if (sky == nullptr || sky->stars == nullptr || !sky->stars->stars) {
        return false;
    }

    // With no sky, the sky's update clears the flag without loading the stars.
    if (sky->mode == RE::Sky::Mode::kNone) {
        return false;
    }

    const auto path = starsPath();
    if (path.empty() || !paths.contains(path)) {
        return false;
    }

    auto& stars = *sky->stars;
    if (stars.root) {
        stars.root->DetachChild(stars.stars.get());
    }
    stars.stars.reset();
    areStarsReleased() = true;
    Logger::debug("The stars let go of {}", path);
    return true;
}

void HolderReload::restoreStars()
{
    if (!areStarsReleased()) {
        return;
    }

    areStarsReleased() = false;
    auto* const sky = RE::Sky::GetSingleton();
    if (sky == nullptr) {
        return;
    }

    // As Sky::SetClimate, without its weather reset. Stars::SetModel (0x14041AA00) finds no node to detach.
    sky->flags = static_cast<RE::Sky::Flags>(sky->flags.underlying() | CLIMATE_MODEL_CHANGED_FLAG);
}

auto HolderReload::destructionModels(RE::TESBoundObject& base) -> std::vector<HolderReload::Shown>
{
    std::vector<Shown> models;
    const auto* const data = destructionData(base);
    if (data == nullptr || !data->preloadedReplacementModels) {
        return models;
    }

    const auto add = [&models](std::string path, const RE::TESModel* record) -> void {
        if (!path.empty()) {
            models.push_back({.path = std::move(path), .model = record});
        }
    };
    const auto addRecord = [&add](const RE::TESModel* record) -> void {
        if (record) {
            add(Paths::model(*record), record);
        }
    };

    // The engine reads the stage count unsigned (0x1401D5820).
    const auto stageCount = static_cast<std::uint8_t>(data->numStages);
    for (std::uint8_t i = 0; i < stageCount; i++) {
        const auto* const stage = data->stages[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (stage == nullptr) {
            continue;
        }

        addRecord(stage->replacementModel);
        if (const auto* const explosion = stage->explosion) {
            // The explosion's preload queues its impact data set's impacts too (0x140261490).
            addRecord(explosion);
            if (const auto* const impacts = explosion->data.impactDataSet) {
                for (const auto& [material, impact] : impacts->impactMap) {
                    addRecord(impact);
                }
            }
        }
        if (stage->debris != nullptr) {
            for (const auto* const debris : stage->debris->data) {
                if (debris != nullptr) {
                    add(Paths::normalize(debris->fileName != nullptr ? debris->fileName : ""), nullptr);
                }
            }
        }
    }
    return models;
}

auto HolderReload::releaseDestructionModels(RE::TESBoundObject& base,
                                            const std::unordered_set<std::string>& paths) -> bool
{
    auto* const data = destructionData(base);
    if (data == nullptr || !data->preloadedReplacementModels) {
        return false;
    }

    const auto models = destructionModels(base);
    if (std::ranges::none_of(models, [&paths](const Shown& shown) -> bool { return paths.contains(shown.path); })) {
        return false;
    }

    // As the engine's release at the last reference (0x1401D5C00), racing the model loader as that does. The count
    // stays for restoreDestructionModels().
    Engine::releaseQueuedFile(data->preloadedReplacementModels);

    Logger::debug("The destruction stages of {:08X} let go of their preloaded models", base.GetFormID());
    return true;
}

auto HolderReload::holdsDestructionModels(const RE::TESObjectREFR& reference) -> bool
{
    // Set3D's test: not a tree, the form flag, health that is not zero (none reads as -1), and destruction data.
    const auto* const base = reference.GetBaseObject();
    if (base == nullptr || base->GetFormType() == RE::FormType::Tree || reference.Get3D() == nullptr) {
        return false;
    }

    if ((reference.GetFormFlags() & DESTRUCTION_PRELOAD_FORM_FLAG) == 0U) {
        return false;
    }

    // A stand-in's 3D was stored without Set3D; its queued full load counts it.
    const bool isStandIn = (reference.GetFormFlags() & RE::TESObjectREFR::RecordFlags::kTemp3D) != 0;
    if (isStandIn && reference.GetReferenceRuntimeData().modelState == QUEUED_MODEL_STATE) {
        return false;
    }

    const auto* const health = reference.extraList.GetByType<RE::ExtraHealth>();
    if (health != nullptr && health->health == 0) {
        return false;
    }

    const auto* const destructible = base->As<RE::BGSDestructibleObjectForm>();
    return destructible != nullptr && destructible->data != nullptr;
}

void HolderReload::restoreDestructionModels(RE::TESBoundObject& base,
                                            std::int32_t holders)
{
    // The preload Load3D and Set3D run (0x1401D5AC0): creates the collection if missing, queues every stage's models.
    using Fn = void (*)(RE::BGSDestructibleObjectForm*, RE::TESBoundObject*);
    static const REL::Relocation<Fn> preload {REL::RelocationID(14074, 14173)};

    auto* const destructible = base.As<RE::BGSDestructibleObjectForm>();
    auto* const data = destructionData(base);
    if (destructible == nullptr || data == nullptr) {
        return;
    }

    // Unless an attached reference preloaded them already.
    if (holders > 0 && !data->preloadedReplacementModels) {
        preload(destructible, &base);
    }

    // Recounted: the unloads since the release could not count off without a preload. A collection without holders
    // comes from a reference still loading on an IO thread, which counts itself in when done.
    data->replacementModelRefCount = data->preloadedReplacementModels ? std::max(holders, 0) : 0;
}

auto HolderReload::releaseTransient(RE::TESObjectREFR& reference,
                                    const std::unordered_set<std::string>& paths) -> bool
{
    auto* const base = reference.GetBaseObject();
    const auto* const model = base != nullptr ? base->As<RE::TESModel>() : nullptr;
    if (model == nullptr || reference.Get3D() == nullptr) {
        return false;
    }

    // The handles keep the entry until the destructor; nothing reads them once the 3D is set up.
    if (auto* const projectile = reference.As<RE::Projectile>()) {
        auto& data = projectile->GetProjectileRuntimeData();
        bool didRelease = false;
        if (paths.contains(Paths::model(*model))) {
            Engine::releaseQueuedFile(data.projectileDBFiles);
            didRelease = true;
        }

        // The muzzle flash is cloned at launch, and its handle kept for the projectile's life.
        const auto* const form = base->As<RE::BGSProjectile>();
        if (form != nullptr && paths.contains(Paths::model(form->muzzleFlashModel))) {
            if (auto* const entry = std::exchange(reinterpret_cast<void*&>(data.muzzleFlashDBHandle), nullptr)) {
                Engine::releaseModelHandle(entry);
                didRelease = true;
            }
        }
        return didRelease;
    }
    if (!paths.contains(Paths::model(*model))) {
        return false;
    }
    // As<Explosion>() cannot find one: an explosion's form type is Reference.
    if (auto* const explosion = skyrim_cast<RE::Explosion*>(&reference)) {
        auto& handle = explosion->GetExplosionRuntimeData().explosionDBHandle;
        if (auto* const entry = std::exchange(reinterpret_cast<void*&>(handle), nullptr)) {
            Engine::releaseModelHandle(entry);
        }
        return true;
    }
    return false;
}

auto HolderReload::releaseSessionPreloads(const std::unordered_set<std::string>& paths) -> HolderReload::SessionPreloads
{
    SessionPreloads preloads;
    const auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (RE::TES::GetSingleton() == nullptr || dataHandler == nullptr || paths.empty()) {
        return preloads;
    }

    const bool isAlwaysLoadedChanged
        = std::ranges::any_of(dataHandler->addonNodes, [&paths](const RE::BGSAddonNode* addon) -> bool {
              return addon != nullptr && (addon->data.flags.underlying() & ALWAYS_LOADED_FLAG) != 0
                  && paths.contains(Paths::model(*addon));
          });

    // Game settings the engine defines in code, not in a plugin.
    auto* const settings = RE::GameSettingCollection::GetSingleton();
    const auto isSettingChanged = [&](const char* name) -> bool {
        const auto* const setting = settings != nullptr ? settings->GetSetting(name) : nullptr;
        const auto* const value = setting != nullptr ? setting->GetString() : nullptr;
        return value != nullptr && paths.contains(Paths::normalize(value));
    };
    const bool isBloodChanged = isSettingChanged("sBloodParticleDefault") || isSettingChanged("sSplashParticles");

    // As the load-game reset lets go of them (0x14065B460).
    preloads.hasAlwaysLoaded = isAlwaysLoadedChanged && tesSlot(ALWAYS_LOADED_SLOT) != nullptr;
    preloads.hasBlood = isBloodChanged && tesSlot(BLOOD_SLOT) != nullptr;
    if (preloads.hasAlwaysLoaded) {
        callTES(REL::RelocationID(13242, 13393));
    }
    if (preloads.hasBlood) {
        callTES(REL::RelocationID(13244, 13395));
    }
    return preloads;
}

auto HolderReload::releaseUnlistedPreloads(const std::vector<RE::NiPointer<RE::Actor>>& actors)
    -> HolderReload::SessionPreloads
{
    SessionPreloads preloads;
    // As the load-game reset lets go of it (0x14065B460).
    preloads.hasBodyPartData = RE::TES::GetSingleton() != nullptr && tesSlot(BODY_PART_DATA_SLOT) != nullptr;
    if (preloads.hasBodyPartData) {
        callTES(REL::RelocationID(13246, 13397));
    }

    static const REL::Relocation<void (*)(RE::Actor*)> removeBeastForm {REL::RelocationID(37045, 38073)};
    for (const auto& actor : actors) {
        if (actor->extraList.HasType(RE::ExtraDataType::kResourcesPreload)) {
            removeBeastForm(actor.get());
            preloads.beastForms.push_back(actor);
        }
    }
    return preloads;
}

void HolderReload::restoreSessionPreloads(const SessionPreloads& preloads)
{
    if (preloads.hasAlwaysLoaded) {
        callTES(REL::RelocationID(13241, 13392));
    }
    if (preloads.hasBlood) {
        callTES(REL::RelocationID(13243, 13394));
    }
    if (preloads.hasBodyPartData) {
        callTES(REL::RelocationID(13245, 13396));
    }

    static const REL::Relocation<void (*)(RE::Actor*)> createBeastForm {REL::RelocationID(37046, 38074)};
    for (const auto& actor : preloads.beastForms) {
        createBeastForm(actor.get());
    }
}

auto HolderReload::releaseMagicItemPreloads(const std::unordered_set<std::string>& paths) -> std::vector<RE::MagicItem*>
{
    static const REL::Relocation<void (*)(const RE::MagicItem*, RE::MagicItem::PreloadableVisitor*)> visit {
        REL::RelocationID(11199, 11307)};
    static const REL::Relocation<void (*)(RE::MagicItem*)> removePreload {REL::RelocationID(11198, 11306)};

    std::vector<RE::MagicItem*> released;
    auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (dataHandler == nullptr) {
        return released;
    }

    const auto releaseAll = [&](auto& items) -> void {
        for (auto* const item : items) {
            if (item == nullptr || !item->preloadedItem) {
                continue;
            }
            PreloadPaths visitor;
            visit(item, &visitor);
            if (std::ranges::none_of(visitor.paths(), [&](const auto& path) -> bool { return paths.contains(path); })) {
                continue;
            }

            // RemovePreload lets go of the collection at a count of one; the holders keep theirs.
            const std::atomic_ref count(item->preloadCount);
            const auto holders = count.exchange(1);
            removePreload(item);
            count.fetch_add(holders);
            released.push_back(item);
        }
    };
    releaseAll(dataHandler->GetFormArray<RE::SpellItem>());
    releaseAll(dataHandler->GetFormArray<RE::EnchantmentItem>());
    releaseAll(dataHandler->GetFormArray<RE::ScrollItem>());
    releaseAll(dataHandler->GetFormArray<RE::AlchemyItem>());
    releaseAll(dataHandler->GetFormArray<RE::IngredientItem>());
    if (!released.empty()) {
        Logger::debug("{} magic items let go of their preloads", released.size());
    }
    return released;
}

void HolderReload::restoreMagicItemPreloads(const std::vector<RE::MagicItem*>& items)
{
    // AddPreload builds a missing collection again; RemovePreload takes its count back.
    static const REL::Relocation<void (*)(RE::MagicItem*)> addPreload {REL::RelocationID(11195, 11303)};
    static const REL::Relocation<void (*)(RE::MagicItem*)> removePreload {REL::RelocationID(11198, 11306)};
    for (auto* const item : items) {
        addPreload(item);
        removePreload(item);
    }
}

auto HolderReload::castingArt(RE::Actor& actor) -> std::vector<HolderReload::CastingArt>
{
    std::vector<CastingArt> arts;
    for (auto* const caster : actor.GetActorRuntimeData().magicCasters) {
        if (auto* const art = caster != nullptr ? shownCastingArt(actor, *caster) : nullptr) {
            arts.push_back({.actor = RE::NiPointer<RE::Actor>(&actor), .caster = caster, .art = art});
        }
    }
    return arts;
}

void HolderReload::releaseCastingArt(RE::Actor& actor,
                                     const std::unordered_set<std::string>& paths,
                                     std::vector<CastingArt>& released)
{
    static const REL::Relocation<void (*)(RE::ActorMagicCaster*, bool)> detach {REL::RelocationID(33371, 34152)};
    for (auto& art : castingArt(actor)) {
        if (paths.contains(Paths::model(*art.art))) {
            detach(art.caster, true);
            released.push_back(std::move(art));
        }
    }
}

void HolderReload::restoreCastingArt(const std::vector<CastingArt>& released)
{
    // SetCastingArt: the caster's update clones and attaches it again.
    static const REL::Relocation<void (*)(RE::ActorMagicCaster*, RE::BGSArtObject*)> setCastingArt {
        REL::RelocationID(33369, 34150)};
    for (const auto& art : released) {
        setCastingArt(art.caster, art.art);
    }
}

auto HolderReload::releaseEngineHolders(const std::unordered_map<const RE::NiAVObject*,
                                                                 std::string>& masters) -> HolderReload::EngineHolders
{
    EngineHolders holders;
    const auto isChanged = [&masters](const RE::NiAVObject* model) -> bool {
        return model != nullptr && masters.contains(model);
    };

    // The data stays, as its readers do not check it for none; the model goes first, as they take it from there.
    if (auto* const shake = cameraShake(); shake != nullptr && isChanged(shake->model.get())) {
        shake->model.reset();
        if (auto* const handle = std::exchange(shake->handle, nullptr)) {
            Engine::releaseModelHandle(handle);
        }
        holders.isCameraShake = true;
    }

    for (auto*& handle : lockpickingHandles()) {
        if (handle != nullptr && isChanged(Engine::entryModel(handle))) {
            Engine::releaseModelHandle(std::exchange(handle, nullptr));
            holders.isLockpicking = true;
        }
    }

    if (auto* const dataHandler = RE::TESDataHandler::GetSingleton()) {
        for (auto* const race : dataHandler->GetFormArray<RE::TESRace>()) {
            if (race == nullptr) {
                continue;
            }
            bool holdsChanged = false;
            for (std::uint32_t sex = 0; sex < RE::SEXES::kTotal; sex++) {
                holdsChanged = holdsChanged || std::ranges::any_of(decapitationHandles(*race, sex), [&](void* handle) -> bool {
                                   return handle != nullptr && isChanged(Engine::entryModel(handle));
                               });
                for (const auto* const node : decapitationNodes(*race, sex)) {
                    holdsChanged = holdsChanged || (*node && std::ranges::any_of((*node)->GetChildren(), [&](const auto& child) -> bool {
                                                        return isChanged(child.get());
                                                    }));
                }
            }
            if (!holdsChanged) {
                continue;
            }

            // Both sexes go, as the preload fills both (0x1403E7490 appends).
            EngineHolders::Decapitation released {.race = race};
            for (std::uint32_t sex = 0; sex < RE::SEXES::kTotal; sex++) {
                auto& handles = decapitationHandles(*race, sex);
                for (auto*& handle : handles) {
                    if (handle != nullptr) {
                        Engine::releaseModelHandle(std::exchange(handle, nullptr));
                    }
                }
                handles.clear();
                const auto nodes = decapitationNodes(*race, sex);
                for (std::size_t slot = 0; slot < nodes.size(); slot++) {
                    auto& copy = released.copies.at(sex).at(slot);
                    auto& node = *nodes.at(slot);
                    copy.exists = static_cast<bool>(node);
                    if (node) {
                        for (const auto& child : node->GetChildren()) {
                            if (auto path = child ? decapitationPathOf(*race, sex, *child) : std::string(); !path.empty()) {
                                copy.paths.push_back(std::move(path));
                            }
                        }
                    }
                    node.reset();
                }
            }
            holders.decapitations.push_back(released);
        }
    }

    if (!holders.isEmpty()) {
        Logger::debug("Engine holders let go: camera shake {}, lockpicking {}, {} race decapitation models",
                      holders.isCameraShake,
                      holders.isLockpicking,
                      holders.decapitations.size());
    }
    return holders;
}

void HolderReload::restoreEngineHolders(const EngineHolders& holders)
{
    if (holders.isCameraShake) {
        // The init loads only while the data is none and sets it before the load, as the player camera's creation runs
        // it.
        static const REL::Relocation<void (*)()> init {REL::RelocationID(32273, 33010)};
        cameraShake() = nullptr;
        init();
    }

    if (holders.isLockpicking) {
        // The preload demands into every slot; the unchanged ones let go first and come back from the database.
        static const REL::Relocation<void (*)()> preload {REL::RelocationID(51078, 51957)};
        for (auto*& handle : lockpickingHandles()) {
            if (handle != nullptr) {
                Engine::releaseModelHandle(std::exchange(handle, nullptr));
            }
        }
        preload();
    }

    // As the data load and the next decapitation would: the preload demands the armor's models for both sexes again,
    // and the fill copies them for each sex whose copies held them. The fill attaches the masters themselves, which
    // leave the copy node of a race filled before (1.7.99 0x1403E7930): the last race filled would take every shared
    // master, so each goes back to the node that held its old one, and a node that was empty is there empty again.
    static const REL::Relocation<void (*)(RE::TESRace*)> preload {REL::RelocationID(24842, 25362)};
    static const REL::Relocation<void (*)(RE::TESRace*, std::uint32_t)> fill {REL::RelocationID(24843, 25363)};
    for (const auto& [race, copies] : holders.decapitations) {
        preload(race);
        for (std::uint32_t sex = 0; sex < RE::SEXES::kTotal; sex++) {
            if (std::ranges::any_of(copies.at(sex), [](const auto& copy) -> bool { return !copy.paths.empty(); })) {
                fill(race, sex);
            }
        }
    }
    for (const auto& [race, copies] : holders.decapitations) {
        for (std::uint32_t sex = 0; sex < RE::SEXES::kTotal; sex++) {
            const auto nodes = decapitationNodes(*race, sex);
            for (std::size_t slot = 0; slot < nodes.size(); slot++) {
                const auto& copy = copies.at(sex).at(slot);
                auto& node = *nodes.at(slot);
                if (!copy.exists) {
                    continue;
                }
                if (!node) {
                    node.reset(RE::NiNode::Create());
                }
                for (std::uint16_t i = node->GetChildren().capacity(); i-- > 0;) {
                    node->DetachChildAt(i);
                }
                for (const auto& path : copy.paths) {
                    if (const auto master = Engine::loadedModel(path)) {
                        node->AttachChild(master.get(), true);
                    }
                }
            }
        }
    }
}

}
