#include "PCH.h"

#include "ActorReload.h"

#include "Engine.h"
#include "Frame.h"
#include "Paths.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

namespace {

    // Address Library IDs of SE and AE, found by body in SE 1.5.97 and AE 1.7.99.

    /// @brief An AnimationObjects entry. The engine stores entries by value, not as the smart pointers CommonLib
    /// declares (1.7.99 0x1407D7B60).
    struct AnimationObjectEntry {
        std::uint32_t handle; // 00
        std::uint32_t pad04; // 04
        RE::TESObjectANIO* object; // 08
        RE::NiAVObject* attachedObject; // 10 - NiPointer, the clone attached to the skeleton.
        void* queuedObject; // 18 - NiPointer<QueuedAnimationObject> while the model loader loads it.
        bool isVisible; // 20 - Set by AnimObjDraw; the finish hides a clone without it.
        std::array<std::uint8_t, 7> pad21; // 21
    };
    static_assert(sizeof(AnimationObjectEntry) == 0x28);

    /// @brief The AnimationObjects singleton. Its lock is a plain 0/1 flag, not the BSSpinLock CommonLib declares.
    struct AnimationObjectsData {
        std::uint64_t header; // 00
        AnimationObjectEntry* entries; // 08
        std::uint32_t capacity; // 10
        std::uint32_t pad14; // 14
        std::uint32_t size; // 18
        std::uint32_t pad1C; // 1C
        std::uint32_t lock; // 20
        std::uint32_t pad24; // 24
    };
    static_assert(sizeof(AnimationObjectsData) == 0x28);

    /// @brief Holds the AnimationObjects lock as the engine does; no engine function of the singleton may run
    /// meanwhile.
    class AnimationObjectsLock {
    public:
        explicit AnimationObjectsLock(AnimationObjectsData& data)
            : m_lock(data.lock)
        {
            std::uint32_t expected = 0;
            while (!m_lock.compare_exchange_weak(expected, 1, std::memory_order_acquire)) {
                expected = 0;
                std::this_thread::yield();
            }
        }

        AnimationObjectsLock(const AnimationObjectsLock&) = delete;
        AnimationObjectsLock(AnimationObjectsLock&&) = delete;
        auto operator=(const AnimationObjectsLock&) -> AnimationObjectsLock& = delete;
        auto operator=(AnimationObjectsLock&&) -> AnimationObjectsLock& = delete;

        ~AnimationObjectsLock() { m_lock.store(0, std::memory_order_release); }

    private:
        std::atomic_ref<std::uint32_t> m_lock;
    };

    /// @brief The AnimationObjects singleton, nullptr before the engine creates it.
    auto animationObjectsData() -> AnimationObjectsData*
    {
        static const REL::Relocation<AnimationObjectsData**> singleton {REL::RelocationID(514179, 400328)};
        return *singleton;
    }

    /// @brief An actor's animation object, its node held while the reload works on it.
    struct ActorAnimationObject {
        RE::TESObjectANIO* object = nullptr;
        RE::NiPointer<RE::NiAVObject> attachedObject;
        bool isVisible = false;
    };

    /// @brief The animation objects of the actor with the handle, attached or still loading.
    auto animationObjectsOf(std::uint32_t handle) -> std::vector<ActorAnimationObject>
    {
        std::vector<ActorAnimationObject> objects;
        auto* const data = animationObjectsData();
        if (data == nullptr || handle == 0U) {
            return objects;
        }

        const AnimationObjectsLock lock(*data);
        for (std::uint32_t i = 0; i < data->size; i++) {
            const auto& entry = data->entries[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            if (entry.handle == handle && entry.object != nullptr) {
                // As the save writes it (1.7.99 0x1407D89E0): AnimObjDraw on an attached clone unhides its node without
                // setting the flag.
                const bool isShown = entry.attachedObject != nullptr
                    && !entry.attachedObject->GetFlags().any(RE::NiAVObject::Flag::kHidden);
                objects.push_back({
                    .object = entry.object,
                    .attachedObject = RE::NiPointer<RE::NiAVObject>(entry.attachedObject),
                    .isVisible = entry.isVisible || isShown,
                });
            }
        }
        return objects;
    }

    /// @brief Whether an animation object of the actor is still loading: its entry holds the load task, which clones
    /// the model it loaded when it finishes (1.7.99 0x1407D8340).
    auto isAnimationObjectLoading(std::uint32_t handle) -> bool
    {
        auto* const data = animationObjectsData();
        if (data == nullptr || handle == 0U) {
            return false;
        }

        const AnimationObjectsLock lock(*data);
        for (std::uint32_t i = 0; i < data->size; i++) {
            const auto& entry = data->entries[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            if (entry.handle == handle && entry.queuedObject != nullptr && entry.attachedObject == nullptr) {
                return true;
            }
        }
        return false;
    }

    /// @brief Sets the visibility flag of the actor's entry for the object, as AnimObjDraw does before the load
    /// finishes.
    void setAnimationObjectVisible(std::uint32_t handle,
                                   const RE::TESObjectANIO* object,
                                   bool isVisible)
    {
        auto* const data = animationObjectsData();
        if (data == nullptr) {
            return;
        }

        const AnimationObjectsLock lock(*data);
        for (std::uint32_t i = 0; i < data->size; i++) {
            auto& entry = data->entries[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            if (entry.handle == handle && entry.object == object) {
                entry.isVisible = isVisible;
            }
        }
    }

    /// @brief bUseFaceGenPreprocessedHeads:General, true when the setting is missing.
    auto usesPreprocessedHeads() -> bool
    {
        static const RE::Setting* const setting = [] -> RE::Setting* {
            auto* const settings = RE::INISettingCollection::GetSingleton();
            return settings ? settings->GetSetting("bUseFaceGenPreprocessedHeads:General") : nullptr;
        }();
        return setting == nullptr || setting->GetBool();
    }

    /// @brief Adds the path of a record model, or of its weighted pair's other file, when there is one.
    void addRecordModel(std::vector<ActorReload::Shown>& models,
                        const RE::TESModel* model,
                        const RE::TESForm* form,
                        bool isWeightCounterpart,
                        const RE::TESForm* item = nullptr)
    {
        if (model == nullptr) {
            return;
        }

        auto path = Paths::model(*model, isWeightCounterpart);
        if (!path.empty()) {
            models.push_back({
                .path = std::move(path),
                .model = model,
                .form = form,
                .isWeightCounterpart = isWeightCounterpart,
                .item = item,
            });
        }
    }

    /// @brief Adds a head part's morph files (race, default and chargen .tri), which the head build reads through the
    /// face morph database (1.7.99 0x1404357A0).
    void addMorphs(std::vector<ActorReload::Shown>& models,
                   const RE::BGSHeadPart* headPart)
    {
        if (headPart == nullptr) {
            return;
        }
        for (const auto& morph : headPart->morphs) {
            addRecordModel(models, &morph, headPart, false);
        }
    }

    /// @brief The head parts an NPC's head shows, as the part-built head gathers them (see headModels()).
    template <class Visit> void forEachHeadPart(RE::TESNPC& npc,
                                                const Visit& visit);

    /// @brief The actor's bipeds, each once: both for the player.
    auto bipedsOf(const RE::Actor& actor) -> std::vector<RE::BipedAnim*>
    {
        std::vector<RE::BipedAnim*> bipeds;
        const auto add = [&bipeds](const RE::BSTSmartPointer<RE::BipedAnim>& biped) -> void {
            if (biped && std::ranges::find(bipeds, biped.get()) == bipeds.end()) {
                bipeds.push_back(biped.get());
            }
        };

        add(actor.GetBiped(false));
        if (actor.IsPlayerRef()) {
            add(actor.GetBiped(true));
        }

        return bipeds;
    }

    /// @brief Whether an entry's part is a model, not none or the -1 that BipedAnim's attach skips.
    auto hasPart(const RE::BIPOBJECT& object) -> bool
    {
        return object.part != nullptr
            && std::bit_cast<std::uintptr_t>(object.part) != std::numeric_limits<std::uintptr_t>::max();
    }

    /// @brief Whether an entry's part loads a changed path: its file or its weighted pair's other file.
    auto isPartChanged(const RE::BIPOBJECT& object,
                       const std::unordered_set<std::string>& paths) -> bool
    {
        return hasPart(object) && std::ranges::any_of(std::array {false, true}, [&](bool isWeightCounterpart) -> bool {
                   const auto path = Paths::model(*object.part, isWeightCounterpart);
                   return !path.empty() && paths.contains(path);
               });
    }

    /// @brief Whether a buffered entry holds only a part handle, left by the buffered set's attach; the handle keeps a
    /// blended model in the database until the next rebuild clears it.
    auto isLeftoverHandle(const RE::BIPOBJECT& object) -> bool
    {
        return object.item == nullptr && object.part == nullptr && object.partClone == nullptr
            && static_cast<bool>(object.partHandle);
    }

    /// @brief Adds the parts the bipeds show, each with its weighted pair's other file.
    void addBipedModels(std::vector<ActorReload::Shown>& models,
                        const RE::Actor& actor)
    {
        for (const auto* const biped : bipedsOf(actor)) {
            for (const auto& object : biped->objects) {
                if (!hasPart(object) || !object.partClone) {
                    continue;
                }

                const RE::TESForm* const form
                    = object.addon != nullptr ? static_cast<const RE::TESForm*>(object.addon) : object.item;
                addRecordModel(models, object.part, form, false, object.item);
                addRecordModel(models, object.part, form, true, object.item);
            }
        }
    }

    /// @brief What the actor's head is built from, as the engine's head build picks it (1.7.99 0x1403C3B70). A head
    /// built from parts because the facegen file lacks one of their shapes (0x1403C34C0) is taken for a facegen head.
    auto headModels(RE::Actor& actor) -> std::vector<ActorReload::Shown>
    {
        std::vector<ActorReload::Shown> models;
        auto* const npc = actor.GetActorBase(); // Not const: TESNPC::HasOverlays is not.
        if (npc == nullptr || npc->race == nullptr || !npc->race->data.flags.all(RE::RACE_DATA::Flag::kFaceGenHead)) {
            return models;
        }

        // The facegen file of the face NPC at the end of the chain (0x1403C2E00), when preprocessed heads are on, the
        // NPC has no base overlays and the file exists (0x1403C2EC0).
        if (usesPreprocessedHeads() && npc->GetNumBaseOverlays() == 0U) {
            constexpr int MAX_FACE_NPC_CHAIN = 64; // Cuts a cyclic chain short.
            const auto* faceNPC = npc;
            for (int i = 0; i < MAX_FACE_NPC_CHAIN && faceNPC->faceNPC != nullptr; i++) {
                faceNPC = faceNPC->faceNPC;
            }

            auto facegenPath = Paths::facegen(*faceNPC);
            if (!facegenPath.empty() && Paths::exists(facegenPath)) {
                models.push_back({.path = std::move(facegenPath), .form = faceNPC});
                // The facegen file holds the parts' shapes; their expression morphs still come from the parts.
                forEachHeadPart(*npc, [&models](const RE::BGSHeadPart* headPart) -> void { addMorphs(models, headPart); });
                return models;
            }
        }

        // Otherwise the face NPC one step along the chain (0x1403E7D10): its base overlays or head parts, taken as
        // listed when it has head parts (0x140432B90).
        auto* const partsNPC = npc->faceNPC != nullptr ? npc->faceNPC : npc;
        const bool hasOverlays = partsNPC->HasOverlays();
        RE::BGSHeadPart* const* const ownParts = hasOverlays ? partsNPC->GetBaseOverlays() : partsNPC->headParts;
        const auto ownPartCount = hasOverlays
            ? partsNPC->GetNumBaseOverlays()
            : static_cast<std::uint32_t>(static_cast<std::uint8_t>(partsNPC->numHeadParts));
        if (partsNPC->numHeadParts != 0) {
            for (std::uint32_t i = 0; ownParts != nullptr && i < ownPartCount; i++) {
                addRecordModel(
                    models, ownParts[i], ownParts[i], false); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                addMorphs(models, ownParts[i]); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            }
            return models;
        }

        // Without head parts, gathered by type (0x1403C39C0): the overlays, then the race's defaults for the sex, each
        // followed by its extra parts. Face, eyes, hair, facial hair and eyebrows are taken once.
        std::uint32_t takenTypes = 0;
        const auto addByType = [&models, &takenTypes](this const auto& self, const RE::BGSHeadPart* headPart) -> void {
            if (!headPart) {
                return;
            }

            const auto type = headPart->type.underlying();
            const bool isSingleType = (type >= std::to_underlying(RE::BGSHeadPart::HeadPartType::kFace)
                                       && type <= std::to_underlying(RE::BGSHeadPart::HeadPartType::kFacialHair))
                || type == std::to_underlying(RE::BGSHeadPart::HeadPartType::kEyebrows);
            const auto typeBit = type < 32 ? 1U << type : 0U;
            if (isSingleType && (takenTypes & typeBit)) {
                return;
            }

            addRecordModel(models, headPart, headPart, false);
            addMorphs(models, headPart);
            takenTypes |= typeBit;
            for (const auto* const extraPart : headPart->extraParts) {
                self(extraPart);
            }
        };

        for (std::uint32_t i = 0; hasOverlays && ownParts != nullptr && i < ownPartCount; i++) {
            addByType(ownParts[i]); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        }

        if (partsNPC->race != nullptr) {
            const auto* const faceData = partsNPC->GetSex() == RE::SEXES::kFemale
                ? partsNPC->race->faceRelatedData[RE::SEXES::kFemale]
                : partsNPC->race->faceRelatedData[RE::SEXES::kMale];
            if (const auto* const raceParts = faceData != nullptr ? faceData->headParts : nullptr) {
                for (const auto* const headPart : *raceParts) {
                    addByType(headPart);
                }
            }
        }

        return models;
    }

    template <class Visit> void forEachHeadPart(RE::TESNPC& npc,
                                                const Visit& visit)
    {
        auto* const partsNPC = npc.faceNPC != nullptr ? npc.faceNPC : &npc;
        const bool hasOverlays = partsNPC->HasOverlays();
        RE::BGSHeadPart* const* const ownParts = hasOverlays ? partsNPC->GetBaseOverlays() : partsNPC->headParts;
        const auto ownPartCount = hasOverlays
            ? partsNPC->GetNumBaseOverlays()
            : static_cast<std::uint32_t>(static_cast<std::uint8_t>(partsNPC->numHeadParts));
        for (std::uint32_t i = 0; ownParts != nullptr && i < ownPartCount; i++) {
            visit(ownParts[i]); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            for (const auto* const extraPart : ownParts[i] != nullptr ? ownParts[i]->extraParts : RE::BSTArray<RE::BGSHeadPart*> {}) { // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                visit(extraPart);
            }
        }
        if (partsNPC->numHeadParts != 0 || partsNPC->race == nullptr) {
            return;
        }
        const auto* const faceData = partsNPC->GetSex() == RE::SEXES::kFemale
            ? partsNPC->race->faceRelatedData[RE::SEXES::kFemale]
            : partsNPC->race->faceRelatedData[RE::SEXES::kMale];
        if (const auto* const raceParts = faceData != nullptr ? faceData->headParts : nullptr) {
            for (auto* const headPart : *raceParts) {
                visit(headPart);
            }
        }
    }

    /// @brief The changed paths the actor's head is built from.
    auto changedHeadPaths(RE::Actor& actor,
                          const std::unordered_set<std::string>& paths) -> std::vector<std::string>
    {
        std::vector<std::string> changed;
        for (auto& shown : headModels(actor)) {
            if (paths.contains(shown.path)) {
                changed.push_back(std::move(shown.path));
            }
        }
        return changed;
    }

    /// @brief The skeletons the actor's 3D is built on: its race's for its sex, and the player's first-person one (a
    /// game setting, 1.7.99 0x1420A0380).
    auto skeletonModels(const RE::Actor& actor) -> std::vector<ActorReload::Shown>
    {
        std::vector<ActorReload::Shown> models;
        const auto* const race = actor.GetRace();
        const auto* const npc = actor.GetActorBase();
        if (race != nullptr && npc != nullptr) {
            const auto& skeleton = npc->GetSex() == RE::SEXES::kFemale ? race->skeletonModels[RE::SEXES::kFemale]
                                                                       : race->skeletonModels[RE::SEXES::kMale];
            addRecordModel(models, &skeleton, race, false);
        }
        auto* const settings = RE::GameSettingCollection::GetSingleton();
        const auto* const setting = settings != nullptr ? settings->GetSetting("sFirstPersonSkeleton") : nullptr;
        if (actor.IsPlayerRef() && setting != nullptr) {
            models.push_back({.path = Paths::normalize(setting->GetString())});
        }
        return models;
    }

    auto changedSkeletonPaths(const RE::Actor& actor,
                              const std::unordered_set<std::string>& paths) -> std::vector<std::string>
    {
        std::vector<std::string> changed;
        for (auto& shown : skeletonModels(actor)) {
            if (paths.contains(shown.path)) {
                changed.push_back(std::move(shown.path));
            }
        }
        return changed;
    }

    /// @brief Empties the facegen handle slot of the actor's process, letting go of the file. The model loader fills it
    /// for a non-unique NPC (1.7.99 0x140198080); the engine's own head build leaves it empty.
    void releaseFacegenHandle(RE::Actor& actor)
    {
        // The setter (1.7.99 0x140696940) stores the handle given, releases the one held and empties the argument.
        static const REL::Relocation<void (*)(RE::Actor*, void**)> setFacegenHandle {
            REL::RelocationID(36620, 37628)};
        if (actor.GetActorRuntimeData().currentProcess == nullptr) { // The setter reads the process.
            return;
        }

        void* none = nullptr;
        setFacegenHandle(&actor, &none);
    }

    /// @brief BIPOBJECT's reset (1.7.99 0x1402178D0): clears every field, releasing the clone and the part handle.
    void resetPart(RE::BIPOBJECT& object)
    {
        static const REL::Relocation<void (*)(RE::BIPOBJECT*)> fn {REL::RelocationID(15486, 15651)};
        fn(&object);
    }

    /// @brief Resets the buffered entries that only hold a part handle, as the next rebuild would.
    void releaseLeftoverHandles(const RE::Actor& actor)
    {
        for (auto* const biped : bipedsOf(actor)) {
            for (auto& object : biped->bufferedObjects) {
                if (isLeftoverHandle(object)) {
                    resetPart(object);
                }
            }
        }
    }

    /// @brief ShadowSceneNode's detach (1.7.99 0x14150DF90): the node leaves the render passes and the shadow scene's
    /// lists.
    void detachFromShadowScene(RE::NiAVObject& node)
    {
        using Fn = void (*)(RE::ShadowSceneNode*, RE::NiAVObject*, bool shouldClearPasses, bool shouldRemoveLights);
        static const REL::Relocation<Fn> fn {REL::RelocationID(99705, 106339)};
        if (auto* const shadowScene = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]) {
            fn(shadowScene, &node, true, true);
        }
    }

    /// @brief Detaches a node from its parent as the engine detaches 3D, from the shadow scene first.
    void detachNode(RE::NiAVObject& node)
    {
        detachFromShadowScene(node);
        if (node.parent != nullptr) {
            node.parent->DetachChild(&node);
        }
    }

    /// @brief Whether a biped part of the actor is still loading in the background: a helmet the biped's attach queued
    /// (1.7.99 0x140218E50) holds the part with no clone, and its finish attaches the clone it loaded over whatever the
    /// slot holds by then (0x140192880).
    auto isPartLoading(const RE::Actor& actor) -> bool
    {
        // The model's flag the attach tests before it queues the part (TESModel +0x23).
        constexpr std::ptrdiff_t BACKGROUND_FLAGS_OFFSET = 0x23;
        for (const auto* const biped : bipedsOf(actor)) {
            for (const auto& object : biped->objects) {
                if (hasPart(object) && !object.partClone
                    && (REL::RelocateMember<std::uint8_t>(object.part, BACKGROUND_FLAGS_OFFSET) & 1U) != 0) {
                    return true;
                }
            }
        }
        return false;
    }

    /// @brief Whether Update3DModel rebuilds the actor: it has high and middle-high process data and is not queued.
    auto hasHighProcess(const RE::Actor& actor) -> bool
    {
        const auto* const process = actor.GetActorRuntimeData().currentProcess;
        return process != nullptr && process->high != nullptr && process->middleHigh != nullptr
            && actor.GetReferenceRuntimeData().modelState != QUEUED_MODEL_STATE;
    }

    /// @brief Takes the head off as Update3DModel's head update does (1.7.99 0x1406F6645), so nothing holds its models
    /// through the purge: a part-built head holds each part's master node, and the head cache keeps the NPC's last
    /// head.
    void detachHead(RE::Actor& actor)
    {
        // The face node setter (1.7.99 0x1407278A0), the face animation data clear (0x14071FC00) and the erase of the
        // NPC's head cache entry (0x1403C14A0).
        static const REL::Relocation<void (*)(RE::AIProcess*, RE::NiNode*)> setFaceNode {
            REL::RelocationID(38938, 39990)};
        static const REL::Relocation<void (*)(RE::AIProcess*)> clearFaceAnimationData {
            REL::RelocationID(38771, 39795)};
        static const REL::Relocation<void (*)(RE::TESNPC*)> eraseCachedHead {REL::RelocationID(24214, 24718)};

        if (auto* const face = actor.GetFaceNodeSkinned(); face != nullptr && face->parent != nullptr) {
            setFaceNode(actor.GetActorRuntimeData().currentProcess, nullptr);
            detachNode(*face);
        }

        if (auto* const npc = actor.GetActorBase()) {
            eraseCachedHead(npc);
        }

        // A plain pointer into the old head, which the purge frees.
        clearFaceAnimationData(actor.GetActorRuntimeData().currentProcess);
    }

    /// @brief Builds the head again and attaches it, as the console's mfg does for an actor at any process level (1.7.99
    /// 0x140378927) with the two steps Update3DModel's head step adds (0x1406F6645): the head's actor handle and the
    /// skin's bind to the skeleton. The handle the build hands out is let go of, as mfg does; the head holds what it
    /// shows.
    void rebuildHead(RE::Actor& actor)
    {
        using BuildFn = void (*)(RE::TESNPC*, RE::NiPointer<RE::NiNode>*, void** handle);
        using AttachFn = void (*)(RE::TESNPC*, RE::Actor*, RE::NiPointer<RE::NiNode>*);
        static const REL::Relocation<BuildFn> build {REL::RelocationID(24227, 24731)};
        static const REL::Relocation<AttachFn> attach {REL::RelocationID(24228, 24732)};
        static const REL::Relocation<void (*)(RE::NiAVObject*, RE::NiAVObject*)> bindSkin {
            REL::RelocationID(98895, 105542)};
        // The head's actor handle, which its face animation reads (BSFaceGenNiNode +0x15C).
        constexpr std::ptrdiff_t HEAD_ACTOR_HANDLE_OFFSET = 0x15C;

        auto* const npc = actor.GetActorBase();
        auto* const root = actor.Get3D(false);
        if (npc == nullptr || root == nullptr) {
            return;
        }

        RE::NiPointer<RE::NiNode> head;
        void* handle = nullptr;
        build(npc, &head, &handle);
        attach(npc, &actor, &head);
        if (head) {
            REL::RelocateMember<std::uint32_t>(head.get(), HEAD_ACTOR_HANDLE_OFFSET) = actor.GetHandle().native_handle();
            bindSkin(head.get(), root);
        }
        RE::NiUpdateData update;
        root->Update(update);
        Engine::releaseModelHandle(handle); // As mfg does (1.7.99 0x14019ADC0).
    }

    /// @brief Before a living actor's 3D is unloaded for a new skeleton: stores its animation graphs' state as a save
    /// does (TESObjectREFR::SaveAnimation, 1.7.99 0x1402FC3E0) in ExtraSavedAnimation, which Load3D restores and
    /// removes (0x14016FEC0), so the actor goes on from where it was, as after a save load. A dead actor gets nothing:
    /// TES's attach applies the havok state the unload saves to its new ragdoll (restore()), and the ragdoll data a save
    /// keeps would not help (it stores the bones' locals, which a ragdoll driven by havok leaves at that pose,
    /// 0x14024BDD0).
    void keepPose(RE::Actor& actor)
    {
        static const REL::Relocation<void (*)(void**, RE::TESObjectREFR*)> saveAnimation {
            REL::RelocationID(35121, 36015)};
        static const REL::Relocation<void (*)(RE::ExtraDataList*, void**)> setSavedAnimation {
            REL::RelocationID(11833, 11973)};

        if (actor.IsDead()) {
            return;
        }
        void* animation = nullptr;
        saveAnimation(&animation, &actor);
        if (animation != nullptr) {
            setSavedAnimation(&actor.extraList, &animation);
        }
    }

    /// @brief Whether an actor is sitting down, standing up, lying down or getting up.
    auto isChangingSitState(const RE::Actor& actor) -> bool
    {
        using State = RE::SIT_SLEEP_STATE;
        const auto state = actor.AsActorState()->GetSitSleepState();
        return state != State::kNormal && state != State::kIsSitting && state != State::kIsSleeping;
    }

    /// @brief Whether a mount or dismount is under way with the actor as the rider or the mount. Its paired animation
    /// ends with the PairedStop event, which seats the rider (1.7.99 0x1407CE090): a graph built again meanwhile is no
    /// partner of it, and the rider would wait for the event for good.
    auto isMountChanging(RE::Actor& actor) -> bool
    {
        RE::NiPointer<RE::Actor> other;
        if (actor.GetMountedBy(other) && other && isChangingSitState(*other)) {
            return true;
        }
        other.reset();
        return isChangingSitState(actor) && actor.GetMount(other) && other;
    }

    using GraphLink = ActorReload::Pending::GraphLink;
    using ManagerPtr = RE::BSTSmartPointer<RE::BSAnimationGraphManager>;
    constexpr unsigned SKELETON_RETRY_FRAMES = 120; // While a skeleton step waits for the model loader.

    auto managerOf(RE::TESObjectREFR& reference) -> ManagerPtr
    {
        ManagerPtr manager;
        if (!reference.GetAnimationGraphManager(manager)) {
            manager.reset();
        }
        return manager;
    }

    /// @brief The managers a manager follows, with the bound flag the add keeps in the entry's low bit (1.7.99
    /// 0x140BC18B0). The entries are tagged pointers: they are read, never copied as smart pointers.
    auto followedManagers(const RE::BSAnimationGraphManager& manager) -> std::vector<std::pair<RE::BSAnimationGraphManager*, bool>>
    {
        std::vector<std::pair<RE::BSAnimationGraphManager*, bool>> followed;
        for (const auto& entry : manager.subManagers) {
            const auto raw = reinterpret_cast<std::uintptr_t>(entry.get()); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
            if (auto* const pointer = reinterpret_cast<RE::BSAnimationGraphManager*>(raw & ~std::uintptr_t {1})) { // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
                followed.emplace_back(pointer, (raw & 1U) != 0);
            }
        }
        return followed;
    }

    /// @brief The reference whose graphs a manager runs, as its graphs name it.
    auto holderOf(const RE::BSAnimationGraphManager& manager) -> RE::ObjectRefHandle
    {
        for (const auto& graph : manager.graphs) {
            if (graph && graph->holder != nullptr) {
                return graph->holder->GetHandle();
            }
        }
        return {};
    }

    /// @brief A link of an actor's graph manager, with both managers held for its undoing.
    struct LiveLink {
        ManagerPtr follower;
        ManagerPtr followed;
        GraphLink link;
    };

    /// @brief Before the unload of an actor's 3D, whose release clears its manager's own links: every link of it, to a
    /// manager it follows (a mount's to its rider's) and from a loaded actor's that follows it.
    auto graphLinksOf(RE::Actor& actor,
                      const ManagerPtr& manager) -> std::vector<LiveLink>
    {
        std::vector<LiveLink> links;
        const auto handle = actor.GetHandle();
        for (const auto& [followed, isBound] : followedManagers(*manager)) {
            if (const auto holder = holderOf(*followed)) {
                links.push_back({
                    .follower = manager,
                    .followed = ManagerPtr(followed),
                    .link = {.follower = handle, .followed = holder, .isBound = isBound},
                });
            }
        }

        std::vector<RE::NiPointer<RE::Actor>> others;
        if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
            others.emplace_back(player);
        }
        if (auto* const processLists = RE::ProcessLists::GetSingleton()) {
            for (const auto& other : processLists->highActorHandles) {
                if (auto pointer = other.get()) {
                    others.push_back(std::move(pointer));
                }
            }
        }
        for (const auto& other : others) {
            auto follower = other.get() != &actor ? managerOf(*other) : ManagerPtr();
            if (!follower) {
                continue;
            }
            for (const auto& [followed, isBound] : followedManagers(*follower)) {
                if (followed == manager.get()) {
                    links.push_back({
                        .follower = follower,
                        .followed = manager,
                        .link = {.follower = other->GetHandle(), .followed = handle, .isBound = isBound},
                    });
                }
            }
        }
        return links;
    }

    /// @brief After the unload: what is left of the links is undone as standing up or a dismount undoes one (1.7.99
    /// 0x140BC0D50, which unbinds the follower's channels from the followed manager), and they are kept to be made
    /// again. The unload leaves a manager that followed the old one bound to it, and the new one follows nothing.
    void unlinkGraphs(std::vector<LiveLink>& live,
                      std::vector<GraphLink>& links)
    {
        using RemoveFn = bool (*)(RE::BSAnimationGraphManager*, ManagerPtr*);
        static const REL::Relocation<RemoveFn> removeDependent {REL::RelocationID(62424, 63366)};
        for (auto& [follower, followed, link] : live) {
            std::ignore = removeDependent(follower.get(), &followed);
            links.push_back(link);
        }
    }

    /// @brief Makes the links again between the holders' current managers, as mounting or sitting down makes one (1.7.99
    /// 0x140BC0C00). Keeps the ones whose holder has no graph yet; drops those whose holder is gone.
    void relinkGraphs(std::vector<GraphLink>& links)
    {
        using AddFn = bool (*)(RE::BSAnimationGraphManager*, ManagerPtr*, bool);
        static const REL::Relocation<AddFn> addDependent {REL::RelocationID(62422, 63364)};
        std::erase_if(links, [](const GraphLink& link) -> bool {
            const auto follower = link.follower.get();
            const auto followed = link.followed.get();
            if (!follower || !followed) {
                return true;
            }
            const auto followerManager = managerOf(*follower);
            auto followedManager = managerOf(*followed);
            if (!followerManager || !followedManager) {
                return false;
            }
            std::ignore = addDependent(followerManager.get(), &followedManager, link.isBound);
            return true;
        });
    }

    void relinkGraphsLater(std::vector<GraphLink> links,
                           unsigned attemptsLeft)
    {
        if (links.empty()) {
            return;
        }
        if (attemptsLeft == 0U || !Frame::isHooked()) {
            Logger::info("{} animation graph links were not made again: the actors got no graph", links.size());
            return;
        }
        Frame::addTask([links = std::move(links), attemptsLeft]() mutable -> void {
            relinkGraphs(links);
            relinkGraphsLater(std::move(links), attemptsLeft - 1);
        });
    }

    /// @brief Whether InitHavok ran for the actor's 3D: the bit it sets and DetachHavok clears (1.7.99 0x14066FD20,
    /// 0x140676D00).
    auto hasHavok(const RE::Actor& actor) -> bool
    {
        constexpr std::uint16_t HAVOK_FLAG = 1U << 0U;
        const auto* const loaded = actor.loadedData;
        return loaded != nullptr && (loaded->flags & HAVOK_FLAG) != 0;
    }

    /// @brief Sets up the havok of an actor whose 3D is loaded again, as TES's attach does after the cell's (1.7.99
    /// 0x1402EE6D0). Update3DModel's skeleton step only does the cell's: the unload took the character controller out
    /// of the havok world, and without this it stays out, where the actor's AI and animation walk and the actor stays
    /// in place. So do a seated actor's bodies.
    /// @return Whether nothing is left to do; false while the 3D is not loaded.
    auto restoreHavok(RE::Actor& actor) -> bool
    {
        if (actor.Get3D() != nullptr && !hasHavok(actor)) {
            actor.InitHavok();
        }
        return actor.Get3D() != nullptr && hasHavok(actor);
    }

    void restoreHavokLater(const RE::ActorHandle& handle,
                           unsigned attemptsLeft)
    {
        if (attemptsLeft == 0U || !Frame::isHooked()) {
            Logger::info("An actor's havok was not set up again: it got no 3D");
            return;
        }
        Frame::addTask([handle, attemptsLeft]() -> void {
            const auto actor = handle.get();
            if (actor && !restoreHavok(*actor)) {
                restoreHavokLater(handle, attemptsLeft - 1);
            }
        });
    }

}

auto ActorReload::shownModels(RE::Actor& actor) -> std::vector<ActorReload::Shown>
{
    std::vector<Shown> models;
    addBipedModels(models, actor);
    for (auto& shown : headModels(actor)) {
        models.push_back(std::move(shown));
    }
    for (const auto& animationObject : animationObjectsOf(actor.GetHandle().native_handle())) {
        addRecordModel(models, animationObject.object, animationObject.object, false);
    }
    for (auto& shown : skeletonModels(actor)) {
        models.push_back(std::move(shown));
    }
    return models;
}

auto ActorReload::canBuildHead(const RE::Actor& actor) -> bool
{
    return actor.GetActorRuntimeData().currentProcess != nullptr
        && actor.GetReferenceRuntimeData().modelState != QUEUED_MODEL_STATE;
}

auto ActorReload::readiness(const RE::Actor& actor) -> ActorReload::Readiness
{
    if (actor.Get3D() == nullptr) {
        return Readiness::NEVER;
    }

    // Update3DModel skips a queued actor; the queued task holds the models it loads. A part or animation object
    // loading in the background holds the old model and attaches it when it finishes, so the actor waits for it. A
    // rider and its mount wait for a mount or dismount to end.
    if (actor.GetReferenceRuntimeData().modelState == QUEUED_MODEL_STATE || isPartLoading(actor)
        || isAnimationObjectLoading(const_cast<RE::Actor&>(actor).GetHandle().native_handle()) // NOLINT(cppcoreguidelines-pro-type-const-cast)
        || isMountChanging(const_cast<RE::Actor&>(actor))) { // NOLINT(cppcoreguidelines-pro-type-const-cast)
        return Readiness::LATER;
    }

    if (actor.GetActorRuntimeData().currentProcess == nullptr) {
        return Readiness::NEVER;
    }

    return Readiness::NOW;
}

auto ActorReload::evictFaceGenModels(const std::unordered_set<std::string>& paths) -> std::size_t
{
    auto* const manager = RE::BSFaceGenManager::GetSingleton();
    auto* const data = RE::TESDataHandler::GetSingleton();
    if (manager == nullptr || data == nullptr || paths.empty()) {
        return 0;
    }

    // Keyed by the part's model as the head build names it, and as the armor addon heads name it (1.7.99 0x14021BAB0).
    std::vector<RE::BSFixedString> keys;
    for (auto* const part : data->GetFormArray<RE::BGSHeadPart>()) {
        const char* const model = part != nullptr ? part->GetModel() : nullptr;
        if (model == nullptr || *model == '\0') {
            continue;
        }
        bool isChanged = paths.contains(Paths::model(*part));
        for (const auto& morph : part->morphs) {
            isChanged = isChanged || paths.contains(Paths::model(morph));
        }
        if (isChanged) {
            keys.emplace_back(model);
            keys.emplace_back(std::string("Meshes\\") + model);
        }
    }
    if (keys.empty()) {
        return 0;
    }

    std::size_t erased = 0;
    auto& cache = manager->modelMap;
    const RE::BSWriteLockGuard locker(cache.lock);
    for (const auto& key : keys) {
        erased += cache.map.erase(key);
    }
    return erased;
}

auto ActorReload::release(RE::Actor& actor,
                          const std::unordered_set<std::string>& paths,
                          Pending& pending) -> bool
{
    // BipedAnim::RemovePart (1.7.99 0x140218000), called as RemoveAllParts calls it. It leaves the part handle.
    using RemovePartFn = void (*)(RE::BipedAnim*, RE::BIPOBJECT*, bool shouldClearItem, std::int32_t partAfter);
    static const REL::Relocation<RemovePartFn> removePart {REL::RelocationID(15496, 15661)};
    // Erases an actor's animation objects as Actor::Set3D does (1.7.99 0x1407D8050), without detaching their nodes.
    static const REL::Relocation<void (*)(void*, const std::uint32_t*)> removeAnimationObjects {
        REL::RelocationID(42417, 43573)};

    Pending::ReleasedActor released {
        .actor = RE::NiPointer<RE::Actor>(&actor),
        .handle = actor.GetHandle().native_handle(),
    };

    // As Update3DModel's skeleton step starts (1.7.99 0x1406F6559); restore() has it run the rest with high process
    // data, or TES's attach without. The parts are rebuilt instead, and the skeleton reported stale, when another
    // thread holds the actor's lock.
    released.skeletonPaths = changedSkeletonPaths(actor, paths);
    if (!released.skeletonPaths.empty()) {
        released.headPaths = changedHeadPaths(actor, paths);
        if (!released.headPaths.empty()) {
            releaseFacegenHandle(actor);
            detachHead(actor);
        }
        const RE::NiPointer<RE::NiAVObject> root(actor.Get3D());
        const auto manager = managerOf(actor);
        auto graphLinks = manager ? graphLinksOf(actor, manager) : std::vector<LiveLink>();
        released.hadHavok = hasHavok(actor);
        keepPose(actor);
        Engine::setReference3D(actor, nullptr);
        if (actor.Get3D() == nullptr) {
            unlinkGraphs(graphLinks, pending.m_graphLinks);
            if (root && !actor.IsPlayerRef()) {
                detachFromShadowScene(*root);
            }
            released.isSkeleton = true;
            pending.m_actors.push_back(std::move(released));
            return true;
        }
    }

    // Changed parts go from both sets; every slot an addon covers holds the same part, so all of them go. The model
    // step then loads these slots again and keeps the others.
    for (auto* const biped : bipedsOf(actor)) {
        const auto releaseChanged = [&](RE::BIPOBJECT& object) -> void {
            if (!isPartChanged(object, paths)) {
                return;
            }

            removePart(biped, &object, true, 0);
            resetPart(object);
            released.didReleaseParts = true;
        };

        for (auto& object : biped->objects) {
            releaseChanged(object);
        }
        for (auto& object : biped->bufferedObjects) {
            releaseChanged(object);
        }
    }

    if (released.didReleaseParts) {
        releaseLeftoverHandles(actor);
    }

    released.headPaths = changedHeadPaths(actor, paths);
    if (!released.headPaths.empty()) {
        releaseFacegenHandle(actor);
        detachHead(actor);
    }

    // Outside graph events the engine only removes all of an actor's entries, so every object goes when one changed.
    const auto objects = animationObjectsOf(released.handle);
    const bool isAnimationObjectChanged
        = std::ranges::any_of(objects, [&paths](const ActorAnimationObject& object) -> bool {
              const auto path = Paths::model(*object.object, false);
              return !path.empty() && paths.contains(path);
          });

    auto* const data = animationObjectsData();
    if (data != nullptr && isAnimationObjectChanged) {
        for (const auto& animationObject : objects) {
            if (const auto& node = animationObject.attachedObject; node && node->parent != nullptr) {
                detachNode(*node);
            }

            released.animationObjects.push_back(
                {.object = animationObject.object, .isVisible = animationObject.isVisible});
        }
        removeAnimationObjects(data, &released.handle);
    }

    if (!released.didReleaseParts && released.headPaths.empty() && released.animationObjects.empty()
        && released.skeletonPaths.empty()) {
        return false;
    }

    pending.m_actors.push_back(std::move(released));
    return true;
}

auto ActorReload::releasedNodes(RE::Actor& actor,
                                const std::unordered_set<std::string>& paths)
    -> std::unordered_set<const RE::NiAVObject*>
{
    std::unordered_set<const RE::NiAVObject*> nodes;
    if (!changedSkeletonPaths(actor, paths).empty()) {
        for (const bool isFirstPerson : {false, true}) {
            if (const auto* const root = actor.Get3D(isFirstPerson)) {
                nodes.insert(root);
            }
        }
        return nodes;
    }

    for (const auto* const biped : bipedsOf(actor)) {
        for (const auto& object : biped->objects) {
            if (object.partClone && isPartChanged(object, paths)) {
                nodes.insert(object.partClone.get());
            }
        }
    }

    if (!changedHeadPaths(actor, paths).empty()) {
        if (const auto* const face = actor.GetFaceNodeSkinned()) {
            nodes.insert(face);
        }
    }

    const auto objects = animationObjectsOf(actor.GetHandle().native_handle());
    const bool isAnimationObjectChanged
        = std::ranges::any_of(objects, [&paths](const ActorAnimationObject& object) -> bool {
              return paths.contains(Paths::model(*object.object, false));
          });
    if (isAnimationObjectChanged) {
        for (const auto& object : objects) {
            if (object.attachedObject) {
                nodes.insert(object.attachedObject.get());
            }
        }
    }
    return nodes;
}

void ActorReload::releasePins(RE::Actor& actor,
                              const std::unordered_set<std::string>& paths)
{
    // A head that is not built again is a copy and keeps what it shows; the process's handle would only keep the old
    // facegen file in the database for the heads that are.
    if (!changedHeadPaths(actor, paths).empty()) {
        releaseFacegenHandle(actor);
    }

    // The blend of a part the actor shows stays, and rebuilt actors that share it get the old one. A blend only the
    // buffered set holds goes, since every actor of that sex and weight wearing the armor looks it up by name before
    // reading the files (1.7.99 0x140218E50, 0x140FC9170).
    releaseLeftoverHandles(actor);
}

auto ActorReload::restore(Pending& pending,
                          const std::unordered_set<std::string>& pinned) -> ActorReload::Result
{
    // Update3DModel's body (CommonLib's Update3DModel_Impl IDs, 1.7.99 0x1406F64C0): applies and clears the update
    // flags.
    static const REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*)> update3DModel {
        REL::RelocationID(38404, 39395)};
    // Update3DModel's model step (1.7.99 0x1402EEAA0), also run when an actor's 3D is set up. Needs no high process.
    static const REL::Relocation<bool (*)(RE::Actor*)> initParts {REL::RelocationID(19316, 19743)};
    // The AnimObjLoad handler's request (1.7.99 0x1407D7B60): adds a hidden entry, unless the actor has one for the
    // object, which the model loader loads in the background.
    using RequestFn = void (*)(void*, const std::uint32_t* handle, RE::TESObjectANIO*);
    static const REL::Relocation<RequestFn> requestAnimationObject {REL::RelocationID(42415, 43571)};

    Result result;
    auto actors = std::move(pending.m_actors);
    pending.m_actors.clear();
    auto graphLinks = std::move(pending.m_graphLinks);
    pending.m_graphLinks.clear();

    const auto sendUpdateEvent = [](RE::Actor* actor) -> void {
        // Tells the plugins that dress the 3D (body morphs, overlays), as CommonLib's Update3DModel does.
        if (auto* const source = SKSE::GetNiNodeUpdateEventSource()) {
            const SKSE::NiNodeUpdateEvent event {actor};
            source->SendEvent(&event);
        }
    };

    for (auto& released : actors) {
        auto* const actor = released.actor.get();
        if (released.isSkeleton) {
            // The rest of the skeleton step, with the head as a race change asks for it (1.7.99 0x1406AD83B): Load3D,
            // the cell's attach, then the head. A step left for a later frame (the model loader is busy) keeps its
            // flag; one that ran without loading the 3D gets TES's attach.
            auto* const process = actor->GetActorRuntimeData().currentProcess;
            const bool hasMiddleHigh = process != nullptr && process->middleHigh != nullptr;
            if (actor->IsDead()) {
                // A dead body is loaded and attached by TES as the model loader attaches an enabled one, which adds its
                // havok at once and applies the havok state the unload saved (ExtraSavedHavokData, 1.7.99 0x1402EE6D0):
                // it lies where it lay, in the process it had. The skeleton step would pose the new ragdoll from the
                // new skeleton, which then falls again. The head follows as the skeleton step builds it, or, without
                // high process data, as the console's mfg builds one.
                Engine::attachReference3D(*actor);
                auto* const attached = actor->GetActorRuntimeData().currentProcess;
                if (actor->Get3D() != nullptr && attached != nullptr && attached->middleHigh != nullptr) {
                    attached->middleHigh->update3DModel.set(RE::RESET_3D_FLAGS::kHead);
                    update3DModel(attached, actor);
                } else if (actor->Get3D() != nullptr) {
                    rebuildHead(*actor);
                }
            } else {
                if (hasMiddleHigh) {
                    process->middleHigh->update3DModel.set(RE::RESET_3D_FLAGS::kSkeleton, RE::RESET_3D_FLAGS::kHead);
                    update3DModel(process, actor);
                }
                if (actor->Get3D() == nullptr && (!hasMiddleHigh || !process->middleHigh->update3DModel.any(RE::RESET_3D_FLAGS::kSkeleton))) {
                    Engine::attachReference3D(*actor);
                }
                if (released.hadHavok && !restoreHavok(*actor)) {
                    restoreHavokLater(actor->GetHandle(), SKELETON_RETRY_FRAMES);
                }
            }
            sendUpdateEvent(actor);
            result.actors++;
            continue;
        }
        if (!released.skeletonPaths.empty()) {
            result.stale.push_back({.handle = actor->GetHandle(), .paths = released.skeletonPaths});
        }
        if (actor->Get3D() == nullptr) {
            Logger::debug("Rebuilding {:08X} skipped: the actor lost its 3D during the reload", actor->GetFormID());
            continue;
        }

        if (std::ranges::any_of(released.headPaths,
                                [&pinned](const std::string& path) -> bool { return pinned.contains(path); })) {
            result.stale.push_back({.handle = actor->GetHandle(), .paths = released.headPaths});
            released.headPaths.clear();
        }

        if (released.didReleaseParts || !released.headPaths.empty()) {
            auto* const process = actor->GetActorRuntimeData().currentProcess;
            if (hasHighProcess(*actor)) {
                // Only the flags the change needs: the skin step only tints the kept parts, and the scale is unchanged.
                if (released.didReleaseParts) {
                    process->middleHigh->update3DModel.set(RE::RESET_3D_FLAGS::kModel);
                }
                if (!released.headPaths.empty()) {
                    process->middleHigh->update3DModel.set(RE::RESET_3D_FLAGS::kHead);
                }
                update3DModel(process, actor);
            } else {
                // The model step alone, as at 3D setup, and the head as the console's mfg builds it.
                if (released.didReleaseParts) {
                    std::ignore = initParts(actor);
                }
                if (!released.headPaths.empty()) {
                    rebuildHead(*actor);
                }
            }

            sendUpdateEvent(actor);
            result.actors++;
        }

        // Requested again as the graph requests them, with the visibility the load's finish reads.
        auto* const data = animationObjectsData();
        for (const auto& animationObject : released.animationObjects) {
            if (data == nullptr) {
                break;
            }

            requestAnimationObject(data, &released.handle, animationObject.object);
            if (animationObject.isVisible) {
                setAnimationObjectVisible(released.handle, animationObject.object, true);
            }
        }
    }

    // Once every actor of the pass has its new graph: a rider and its mount may both have been rebuilt.
    relinkGraphs(graphLinks);
    relinkGraphsLater(std::move(graphLinks), SKELETON_RETRY_FRAMES);
    return result;
}

}
