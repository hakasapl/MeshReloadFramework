#include "PCH.h"

#include "Reload.h"

#include "ActorReload.h"
#include "EffectReload.h"
#include "Engine.h"
#include "Frame.h"
#include "GrassReload.h"
#include "HolderReload.h"
#include "LodReload.h"
#include "MenuReload.h"
#include "Paths.h"
#include "SceneReload.h"
#include "TransientReload.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF::Reload {

namespace {

    constexpr unsigned BUSY_RETRY_FRAMES = 3600; // Retries while grass or LOD is busy (crossing cells), about a minute.
    constexpr unsigned LOD_LOAD_FRAMES = 600; // Waits for the LOD system to show a reloaded block again, about 10 s.
    constexpr unsigned SOUND_WAIT_FRAMES = 30; // The audio thread lets go of a root within milliseconds.
    constexpr unsigned FOLLOW_UPS = 30; // Retries of references the model loader is loading, 2, 4 and 8 presents apart,
    constexpr unsigned FOLLOW_UP_FRAMES = 10; // then ten: about five seconds in all.
    constexpr unsigned PINNED_RETRIES = 6; // Requests again of a path a holder kept through the purge, 2, 4, 8, 16, 32
    constexpr unsigned PINNED_RETRY_FIRST_FRAMES = 2; // and 64 presents apart: most holders let go a frame later.
    constexpr unsigned EXPLOSION_WAIT_FRAMES = 30; // Requests again of a path a live explosion shows, until it ends.

    /// @brief The presents before the retry after `attempts` earlier ones: doubling from `first`, at most `most`.
    auto backoff(unsigned first,
                 unsigned attempts,
                 unsigned most) -> unsigned
    {
        constexpr unsigned MAX_SHIFT = 16;
        return std::min(most, first << std::min(attempts, MAX_SHIFT));
    }
    constexpr unsigned HEAD_POLL_FRAMES = 60; // Checks of stale actors waiting for high process data, about 1 s.

    using PathSet = std::unordered_set<std::string>;

    /// @brief A model a reference shows.
    struct Shown {
        std::string path;
        const RE::TESModel* model = nullptr;
        const RE::TESForm* form = nullptr;
        bool isWeightCounterpart = false;
        const RE::TESForm* item = nullptr;
    };

    /// @brief A reference that shows an older model of the paths than they serve, retried by a later pass.
    struct StaleReference {
        RE::ObjectRefHandle handle;
        PathSet paths;
        /// @brief Paths whose old model something the reload does not reach kept through the purge, with that master
        /// node's address: while the database still holds it, loading the path again would show the old model again.
        std::unordered_map<std::string, std::uintptr_t> pinned;
    };

    /// @brief What a pass reloads.
    /// @brief What callers asked for, reported to the done callbacks once the framework is done with it. The framework's
    /// own requests again (a pinned path's retry, a stale reference's) are not in it.
    struct Asked {
        PathSet paths;
        std::unordered_set<std::uint32_t> references;
        std::unordered_set<std::uint32_t> bases;

        [[nodiscard]] auto empty() const -> bool { return paths.empty() && references.empty() && bases.empty(); }

        void merge(Asked& other)
        {
            paths.merge(other.paths);
            references.merge(other.references);
            bases.merge(other.bases);
        }
    };

    struct Selection {
        /// @brief What the callers whose requests the pass took asked for.
        Asked asked;
        /// @brief The changed paths: everything that shows one reloads, and the purge has to free them.
        PathSet paths;
        /// @brief References reloaded for the paths given, whatever those serve (requests and earlier passes'
        /// leftovers).
        std::vector<StaleReference> stale;
        /// @brief Objects whose sounds stopSounds() stopped; the ones not released follow their 3D again.
        std::vector<RE::ObjectRefHandle> soundsStopped;
        /// @brief Whether only `stale` reloads: the pass that deferred them let go of everything else.
        bool isFollowUp = false;
    };

    struct Result {
        std::size_t objects = 0;
        std::size_t actors = 0;
        std::size_t skipped = 0;
        std::size_t without3D = 0;
        std::size_t effects = 0;
        std::size_t movedEffects = 0;
        std::size_t grassCells = 0;
        std::size_t heldPaths = 0;
        std::size_t pinnedPaths = 0;
        /// @brief Paths a holder outside the reload kept through the purge.
        PathSet pinned;
        /// @brief Retried a few frames later: actors and stand-ins the model loader is loading, locked objects, and
        /// references whose changed model one of those holds.
        std::vector<StaleReference> deferred;
        /// @brief Retried by the next request: references the player holds, furniture in use, what those hold, and what
        /// was served a model something else kept through the purge.
        std::vector<StaleReference> stale;
    };

    auto retriedPaths(const PathSet& pinned) -> PathSet;

    auto formOf(const RE::TESModel* model) -> const RE::TESForm*
    {
        return (model != nullptr) ? skyrim_cast<const RE::TESForm*>(model) : nullptr;
    }

    /// @brief The models a reference shows: an object's model (a damaged destructible's stage is its model swap) and
    /// the addon nodes under it; an actor's parts, head and animation objects.
    auto shownModels(RE::TESObjectREFR& reference) -> std::vector<Shown>
    {
        std::vector<Shown> models;
        if (auto* const actor = reference.As<RE::Actor>()) {
            for (auto& shown : ActorReload::shownModels(*actor)) {
                models.push_back({
                    .path = std::move(shown.path),
                    .model = shown.model,
                    .form = shown.form,
                    .isWeightCounterpart = shown.isWeightCounterpart,
                    .item = shown.item,
                });
            }
            return models;
        }

        if (const auto* const model = Paths::referenceModel(reference)) {
            if (auto path = Paths::model(*model); !path.empty()) {
                models.push_back({.path = std::move(path), .model = model, .form = reference.GetBaseObject()});
            }
        }
        for (auto& addon : HolderReload::addonModels(reference)) {
            models.push_back({.path = std::move(addon.path), .model = addon.model, .form = formOf(addon.model)});
        }
        return models;
    }

    auto showsAny(const std::vector<Shown>& models,
                  const PathSet& paths) -> bool
    {
        return !paths.empty()
            && std::ranges::any_of(models, [&paths](const Shown& model) -> bool { return paths.contains(model.path); });
    }

    /// @brief Every reference in the attached cells and the worldspace's sky cell (the large references), and the
    /// player.
    void forEachLoadedReference(const std::function<void(RE::TESObjectREFR&)>& callback)
    {
        std::unordered_set<const RE::TESObjectREFR*> seen;
        const auto visit = [&](RE::TESObjectREFR& reference) -> void {
            if (seen.insert(&reference).second) {
                callback(reference);
            }
        };
        if (auto* const tes = RE::TES::GetSingleton()) {
            tes->ForEachReference([&visit](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
                if (reference) {
                    visit(*reference);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
            visit(*player);
        }
    }

    /// @brief Whether the reference's 3D is flagged as a `_far.nif` stand-in the model loader replaces (kTemp3D). The
    /// flag can outlive the stand-in: Set3D never clears it (1.7.99 0x1402EAD30).
    auto isTemp3D(const RE::TESObjectREFR& reference) -> bool
    {
        return (reference.GetFormFlags() & RE::TESObjectREFR::RecordFlags::kTemp3D) != 0;
    }

    /// @brief An object, hazard or actor with 3D in an attached cell, neither disabled nor deleted.
    auto isReloadable(const RE::TESObjectREFR& reference) -> bool
    {
        const auto type = reference.GetFormType();
        if (type != RE::FormType::Reference && type != RE::FormType::ActorCharacter
            && type != RE::FormType::PlacedHazard) {
            return false;
        }
        if (reference.Get3D() == nullptr || reference.IsDisabled() || reference.IsDeleted()
            || HolderReload::kind(reference) == HolderReload::Kind::NEVER) {
            return false;
        }

        const auto* const cell = reference.GetParentCell();
        return cell != nullptr && cell->IsAttached();
    }

    auto isGrabbed(const RE::TESObjectREFR& reference) -> bool
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        return player != nullptr && player->GetGrabbedRef().get() == &reference;
    }

    constexpr unsigned GRAB_WAIT_FRAMES = 10; // Presents a grab waits for the new body to reach the havok world.

    /// @brief The player's grab of an object, which the reload ends and makes again on the new 3D.
    struct Grab {
        RE::NiPointer<RE::TESObjectREFR> reference;
        std::uint32_t type = 0;
        float distance = 0;
    };

    /// @brief Whether a rigid body under the 3D is in a havok world, as the grab requires (1.7.99 0x140751610).
    auto hasBodyInWorld(RE::NiAVObject* root) -> bool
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
            if (entity != nullptr && entity->world != nullptr) {
                return true;
            }
            if (auto* const node = object->AsNode()) {
                for (const auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return false;
    }

    /// @brief Grabs the object again with the type and distance it had, as a save load does (1.7.99 0x1407501F0 calls
    /// the core grab, 0x1407523D0). The crosshair's picked body is the old one, freed with the old 3D: it goes first, so
    /// the grab casts along the view at the old distance.
    void grabAgain(const Grab& grab,
                   unsigned framesLeft = GRAB_WAIT_FRAMES)
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (player == nullptr || grab.reference->Get3D() == nullptr) {
            return;
        }
        // The attach may add the body to the world through the task queue; a model without a body cannot be held.
        if (!hasBodyInWorld(grab.reference->Get3D())) {
            if (framesLeft != 0U && Frame::isHooked()) {
                Frame::addTask([grab, framesLeft] -> void { grabAgain(grab, framesLeft - 1); });
            } else {
                Logger::info("{:08X} is not held again: its new 3D has no body in the world", grab.reference->GetFormID());
            }
            return;
        }
        if (auto* const pick = RE::CrosshairPickData::GetSingleton()) {
            pick->targetCollider = nullptr;
        }
        using Fn = void (*)(RE::PlayerCharacter*, RE::TESObjectREFR*, std::uint32_t, float, bool);
        static const REL::Relocation<Fn> grabObject {REL::RelocationID(39478, 40555)};
        grabObject(player, grab.reference.get(), grab.type, grab.distance, false);
        const bool isHeld = player->GetGrabbedRef().get() == grab.reference.get();
        if (isHeld) {
            player->GetPlayerRuntimeData().grabData.grabDistance = grab.distance;
        }
        Logger::info("{:08X} is held again: {}", grab.reference->GetFormID(), isHeld);
    }

    /// @brief An actor on a furniture reference: its graph follows the furniture's (1.7.99 0x140724440), and it holds a
    /// marker the furniture's 3D lists.
    struct Occupant {
        RE::NiPointer<RE::Actor> actor;
        std::uint32_t marker = 0;
    };

    /// @brief Before the furniture's unload: the occupants' graphs stop following the old furniture graph, as standing
    /// up does (1.7.99 0x140BC0D50); the unload lets the graph go and the used markers with it (0x1402EAD30).
    void unlinkOccupants(RE::TESObjectREFR& furniture,
                         const std::vector<Occupant>& occupants)
    {
        using Fn = void (*)(RE::BSAnimationGraphManager*, RE::BSTSmartPointer<RE::BSAnimationGraphManager>*);
        static const REL::Relocation<Fn> removeDependent {REL::RelocationID(62424, 63366)};
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> furnitureGraph;
        if (!furniture.GetAnimationGraphManager(furnitureGraph) || !furnitureGraph) {
            return;
        }
        for (const auto& occupant : occupants) {
            RE::BSTSmartPointer<RE::BSAnimationGraphManager> actorGraph;
            if (occupant.actor->GetAnimationGraphManager(actorGraph) && actorGraph) {
                removeDependent(actorGraph.get(), &furnitureGraph);
            }
        }
    }

    /// @brief After the furniture's attach: each occupant takes its marker again and its graph follows the new
    /// furniture graph, as when its process is set up in the furniture (1.7.99 0x1406FC110).
    void relinkOccupants(RE::TESObjectREFR& furniture,
                         const std::vector<Occupant>& occupants)
    {
        using ReserveFn = bool (*)(RE::TESObjectREFR*, std::uint32_t, RE::Actor*, bool isInUse, bool isForced);
        static const REL::Relocation<ReserveFn> reserveMarker {REL::RelocationID(19764, 20159)};
        using LinkFn = void (*)(RE::AIProcess*, RE::Actor*, RE::TESObjectREFR*);
        static const REL::Relocation<LinkFn> linkGraph {REL::RelocationID(39001, 40064)};
        for (const auto& occupant : occupants) {
            auto* const process = occupant.actor->GetActorRuntimeData().currentProcess;
            std::ignore = reserveMarker(&furniture, occupant.marker, occupant.actor.get(), true, true);
            if (process != nullptr) {
                linkGraph(process, occupant.actor.get(), &furniture);
            }
        }
    }

    /// @brief The nodes of a reference that can be a model's master node, which the database cannot free while they are
    /// held: its root (the first user of a model gets the master itself) and an actor's part clones.
    auto masterCandidates(const RE::TESObjectREFR& reference) -> std::vector<const RE::NiAVObject*>
    {
        std::vector<const RE::NiAVObject*> nodes;
        if (const auto* const root = reference.Get3D()) {
            nodes.push_back(root);
        }

        const auto* const actor = reference.As<RE::Actor>();
        for (const bool isFirstPerson : {false, true}) {
            if (actor == nullptr || (isFirstPerson && !actor->IsPlayerRef())) {
                continue;
            }
            if (const auto& biped = actor->GetBiped(isFirstPerson)) {
                for (const auto& object : biped->objects) {
                    if (object.partClone) {
                        nodes.push_back(object.partClone.get());
                    }
                }
            }
        }
        return nodes;
    }

    /// @brief The paths the actor part whose clone is `node` loads now; none when no part's clone is it.
    auto partPathsOf(const RE::TESObjectREFR& reference,
                     const RE::NiAVObject* node) -> PathSet
    {
        PathSet paths;
        const auto* const actor = reference.As<RE::Actor>();
        for (const bool isFirstPerson : {false, true}) {
            if (actor == nullptr || (isFirstPerson && !actor->IsPlayerRef())) {
                continue;
            }
            const auto& biped = actor->GetBiped(isFirstPerson);
            if (!biped) {
                continue;
            }
            for (const auto& object : biped->objects) {
                if (object.partClone.get() != node || object.part == nullptr) {
                    continue;
                }
                for (const bool isCounterpart : {false, true}) {
                    if (auto path = Paths::model(*object.part, isCounterpart); !path.empty()) {
                        paths.insert(std::move(path));
                    }
                }
            }
        }
        return paths;
    }

    /// @brief Whether a reference in the cell buffer, which the reload's walk does not visit, keeps 3D that shows one of
    /// `paths` or holds the master node of one. Its cell would show the old model when it is attached again.
    auto isHeldByBuffer(const PathSet& paths,
                        const std::unordered_map<const RE::NiAVObject*,
                                                 std::string>& masters) -> bool
    {
        auto* const tes = RE::TES::GetSingleton();
        auto* const settings = RE::INISettingCollection::GetSingleton();
        if (tes == nullptr || settings == nullptr || (paths.empty() && masters.empty())) {
            return false;
        }

        const auto sizeOf = [settings](const char* name) -> std::uint32_t {
            const auto* const setting = settings->GetSetting(name);
            return setting != nullptr ? setting->data.u : 0U;
        };
        bool isHeld = false;
        const auto visit = [&](RE::TESObjectCELL* const* cells, std::uint32_t count) -> void {
            for (std::uint32_t i = 0; cells != nullptr && i < count && !isHeld; i++) {
                auto* const cell = cells[i]; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                if (cell == nullptr || cell->IsAttached()) {
                    continue;
                }
                cell->ForEachReference([&](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
                    if (reference != nullptr && reference->Get3D() != nullptr) {
                        const auto nodes = masterCandidates(*reference);
                        isHeld = showsAny(shownModels(*reference), paths)
                            || std::ranges::any_of(nodes, [&masters](const RE::NiAVObject* node) -> bool {
                                   return masters.contains(node);
                               });
                    }
                    return isHeld ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
                });
            }
        };
        // The sizes TES's buffers have (1.7.99 0x1401B3290 walks them so).
        visit(tes->interiorBuffer, sizeOf("uInterior Cell Buffer:General"));
        visit(tes->exteriorBuffer, sizeOf("uExterior Cell Buffer:General"));
        return isHeld;
    }

    void addStale(std::vector<StaleReference>& list,
                  RE::TESObjectREFR& reference,
                  const PathSet& paths,
                  const std::unordered_map<std::string,
                                           std::uintptr_t>& pinned = {})
    {
        const auto handle = reference.GetHandle();
        auto found = std::ranges::find_if(list, [&](const StaleReference& stale) -> bool {
            return stale.handle.native_handle() == handle.native_handle();
        });
        if (found == list.end()) {
            list.push_back({.handle = handle});
            found = std::prev(list.end());
        }

        found->paths.insert(paths.begin(), paths.end());
        for (const auto& path : paths) {
            if (const auto master = pinned.find(path); master != pinned.end()) {
                found->pinned.insert_or_assign(path, master->second);
            }
        }
    }

    auto addressOf(const RE::NiAVObject* node) -> std::uintptr_t { return std::bit_cast<std::uintptr_t>(node); }

    /// @brief Runs a step, logging and carrying on when it throws, so later steps still put back what earlier ones
    /// took.
    template <class Step>
    void runGuarded(const char* name,
                    const Step& step)
    {
        try {
            step();
        } catch (const std::exception& e) {
            Logger::error("The reload's {} stopped: {}", name, e.what());
        }
    }

    /// @brief A reference kept as it is although it shows a changed model.
    struct Kept {
        RE::NiPointer<RE::TESObjectREFR> reference;
        /// @brief Whether a follow-up retries it (the model loader is loading it) rather than the next request.
        bool isDeferred = false;
    };

    struct Candidates {
        std::vector<RE::NiPointer<RE::TESObjectREFR>> objects;
        std::vector<RE::NiPointer<RE::Actor>> actors;
        /// @brief The paths a reference reloads for beyond the selection's: its stale paths, and the parts of an actor
        /// that hold a master node the purge has to free.
        std::unordered_map<const RE::TESObjectREFR*, PathSet> extraPaths;
        std::vector<Kept> kept;
        std::size_t skipped = 0;
        std::vector<RE::NiPointer<RE::Actor>> loadedActors;
        std::vector<RE::TESBoundObject*> bases;
        std::vector<Grab> grabs; // Objects the player holds, among `objects`.
        std::unordered_map<const RE::TESObjectREFR*, std::vector<Occupant>> occupants; // Furniture among `objects`.
    };

    /**
     * @brief The stale references, and unless the selection is a follow-up every other loaded reference that shows a
     * changed path or holds the master node of one (`masters`): a reference whose record moved to another path while
     * its 3D still holds the old model has to let go of it too.
     */
    auto findCandidates(const Selection& selection,
                        const std::unordered_map<const RE::NiAVObject*,
                                                 std::string>& masters) -> Candidates
    {
        Candidates candidates;
        std::vector<RE::NiPointer<RE::TESObjectREFR>> references;
        std::unordered_set<const RE::TESObjectREFR*> referenceSet;
        const auto add = [&](RE::NiPointer<RE::TESObjectREFR> reference, const PathSet& paths) -> void {
            candidates.extraPaths[reference.get()].insert(paths.begin(), paths.end());
            if (referenceSet.insert(reference.get()).second) {
                references.push_back(std::move(reference));
            }
        };

        for (const auto& stale : selection.stale) {
            if (auto reference = stale.handle.get()) {
                auto paths = stale.paths;
                if (reference->As<RE::Actor>() != nullptr) {
                    // An actor whose records moved to other paths since rebuilds what it shows now.
                    auto shown = shownModels(*reference);
                    if (!showsAny(shown, paths)) {
                        for (auto& model : shown) {
                            paths.insert(std::move(model.path));
                        }
                    }
                }
                add(std::move(reference), paths);
            } else {
                candidates.skipped++;
            }
        }

        std::unordered_map<const RE::TESObjectREFR*, std::vector<Occupant>> occupants;
        std::unordered_set<const RE::TESBoundObject*> bases;
        forEachLoadedReference([&](RE::TESObjectREFR& object) -> void {
            if (auto* const actor = object.As<RE::Actor>()) {
                const auto furniture = actor->GetOccupiedFurniture().get();
                auto* const process = actor->GetActorRuntimeData().currentProcess;
                if (furniture && process != nullptr && process->middleHigh != nullptr
                    && actor->AsActorState()->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
                    occupants[furniture.get()].push_back({
                        .actor = RE::NiPointer<RE::Actor>(actor),
                        .marker = process->middleHigh->currentFurnitureMarkerID,
                    });
                }
                candidates.loadedActors.emplace_back(actor);
            }
            if (auto* const base = object.GetBaseObject(); base && object.Get3D() && bases.insert(base).second) {
                candidates.bases.push_back(base);
            }

            if (!isReloadable(object)) {
                return;
            }
            const bool isCandidate = referenceSet.contains(&object);
            if (!isCandidate && (selection.isFollowUp || selection.paths.empty())) {
                return;
            }
            if (!isCandidate && showsAny(shownModels(object), selection.paths)) {
                add(RE::NiPointer<RE::TESObjectREFR>(&object), {});
                return;
            }
            for (const auto* const node : masterCandidates(object)) {
                if (masters.contains(node)) {
                    add(RE::NiPointer<RE::TESObjectREFR>(&object), partPathsOf(object, node));
                }
            }
        });

        for (auto& reference : references) {
            if (!isReloadable(*reference)) {
                candidates.skipped++;
            } else if (isGrabbed(*reference)) {
                // A normal grab is ended and made again on the new 3D; telekinesis holds the object its own way.
                auto* const player = RE::PlayerCharacter::GetSingleton();
                const auto& data = player->GetPlayerRuntimeData();
                if (data.grabType.get() != RE::PlayerCharacter::GrabbingType::kNormal) {
                    candidates.kept.push_back({.reference = std::move(reference)});
                    continue;
                }
                candidates.grabs.push_back({
                    .reference = reference,
                    .type = static_cast<std::uint32_t>(data.grabType.get()),
                    .distance = data.grabData.grabDistance,
                });
                candidates.objects.push_back(std::move(reference));
            } else if (const auto found = occupants.find(reference.get());
                       found != occupants.end() && reference->As<RE::Actor>() == nullptr) {
                candidates.occupants.emplace(reference.get(), found->second);
                candidates.objects.push_back(std::move(reference));
            } else if (auto* const actor = reference->As<RE::Actor>()) {
                switch (ActorReload::readiness(*actor)) {
                case ActorReload::Readiness::NOW:
                    candidates.actors.emplace_back(actor);
                    break;
                case ActorReload::Readiness::LATER:
                    candidates.kept.push_back({.reference = std::move(reference), .isDeferred = true});
                    break;
                case ActorReload::Readiness::NEVER:
                    candidates.kept.push_back({.reference = std::move(reference)});
                    break;
                }
            } else if (isTemp3D(*reference) && reference->GetReferenceRuntimeData().modelState == QUEUED_MODEL_STATE) {
                // A stand-in whose full 3D the model loader is loading, which the release would cancel.
                candidates.kept.push_back({.reference = std::move(reference), .isDeferred = true});
            } else {
                candidates.objects.push_back(std::move(reference));
            }
        }
        return candidates;
    }

    /// @brief Puts back released grass: after the present for Community Shaders' Grass Optimizations, which drops its
    /// emptied buckets only there. The cells restored now.
    auto restoreGrass(GrassReload::Pending pending) -> std::size_t
    {
        if (!GrassReload::isFollowedByPlugin()) {
            return GrassReload::restore(pending).cells;
        }

        const auto held = std::make_shared<GrassReload::Pending>(std::move(pending));
        Frame::addTask([held] -> void {
            runGuarded("grass restore", [&] -> void { std::ignore = GrassReload::restore(*held); });
        });
        return 0;
    }

    void finishRequests(Asked asked,
                        bool isReportedNow);

    // Main thread: how many grass and LOD reloads still wait for the engine, by path; a request of the path waits too.
    std::unordered_map<std::string, unsigned> s_engineWaits; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

    /// @brief Work a pass left for the engine to let it do: tried once a frame until it is done.
    struct EngineWait {
        const char* name = nullptr;
        PathSet paths; // Their requests are reported done once it ends.
        std::function<bool()> attempt; // False while it still waits.
        unsigned attemptsLeft = 0;
        std::string giveUp; // Logged when the frames run out.
    };

    void endEngineWait(const PathSet& paths)
    {
        for (const auto& path : paths) {
            if (const auto found = s_engineWaits.find(path); found != s_engineWaits.end() && --found->second == 0U) {
                s_engineWaits.erase(found);
            }
        }
        finishRequests({}, false);
    }

    void stepEngineWait(const std::shared_ptr<EngineWait>& wait)
    {
        if (wait->attemptsLeft == 0U || !Frame::isHooked()) {
            Logger::info("{}", wait->giveUp);
            endEngineWait(wait->paths);
            return;
        }

        Frame::addTask([wait] -> void {
            bool isDone = true;
            runGuarded(wait->name, [&] -> void { isDone = wait->attempt(); });
            if (isDone) {
                endEngineWait(wait->paths);
                return;
            }
            wait->attemptsLeft--;
            stepEngineWait(wait);
        });
    }

    /// @brief Retries work the engine was busy for, or waits for what it finishes on its own, once a frame. The paths'
    /// requests wait for it, so the done callbacks hear of them once it ended.
    void retryLater(const char* name,
                    PathSet paths,
                    std::function<bool()> attempt,
                    unsigned attempts,
                    std::string giveUp)
    {
        for (const auto& path : paths) {
            s_engineWaits[path]++;
        }
        stepEngineWait(std::make_shared<EngineWait>(EngineWait {
            .name = name,
            .paths = std::move(paths),
            .attempt = std::move(attempt),
            .attemptsLeft = attempts,
            .giveUp = std::move(giveUp),
        }));
    }

    /// @brief The paths of LOD blocks among `paths`.
    auto lodPaths(const PathSet& paths) -> PathSet
    {
        PathSet blocks;
        for (const auto& path : paths) {
            if (path.ends_with(".bto") || path.ends_with(".btr") || path.ends_with(".btt")) {
                blocks.insert(path);
            }
        }
        return blocks;
    }

    /// @brief Waits for the LOD system to show the restored blocks: one it still loads shows a frame or more later.
    void finishLodLater(const PathSet& paths,
                        LodReload::Pending pending)
    {
        retryLater(
            "LOD restore", lodPaths(paths), [pending = std::move(pending)] -> bool { return LodReload::finish(pending); },
            LOD_LOAD_FRAMES, "A reloaded LOD block did not show again: the LOD system loads it when it shows it there");
    }

    /// @brief The master nodes the purge has to free: those of the changed paths, the stale references' paths and the
    /// pinned paths whose holder may let go now.
    auto mastersOf(const Selection& selection) -> std::unordered_map<const RE::NiAVObject*,
                                                                     std::string>
    {
        std::unordered_map<const RE::NiAVObject*, std::string> masters;
        const auto add = [&](const std::string& path) -> void {
            if (const auto model = Engine::loadedModel(path)) {
                masters.emplace(model.get(), path);
            }
        };
        for (const auto& path : selection.paths) {
            add(path);
        }
        for (const auto& stale : selection.stale) {
            for (const auto& path : stale.paths) {
                add(path);
            }
            for (const auto& [path, master] : stale.pinned) {
                add(path);
            }
        }
        return masters;
    }

    /// @brief An object a pass let go of the 3D of.
    struct ReleasedObject {
        RE::NiPointer<RE::TESObjectREFR> reference;
        HolderReload::Kind kind = HolderReload::Kind::OBJECT;
    };

    /// @brief The sounds that follow the objects a selection reloads (a light's or hazard's loop sound, the ambient
    /// sound of a shader effect) stop following them. The audio thread holds the root it follows and lets go of it once
    /// it handled the message, which areSoundsReleased() waits for, or the purge could not free the model.
    auto stopSounds(const Selection& selection) -> std::vector<EffectReload::SoundWait>
    {
        const auto candidates = findCandidates(selection, mastersOf(selection));

        // One wait per root, its count read before any stop: the audio thread can handle a stop before a later read.
        std::vector<EffectReload::SoundWait> waits;
        std::unordered_map<const RE::TESObjectREFR*, std::size_t> waitOf;
        for (const auto& object : candidates.objects) {
            if (RE::NiPointer<RE::NiAVObject> root {object->Get3D()}) {
                const auto count = root->GetRefCount();
                waitOf.emplace(object.get(), waits.size());
                waits.push_back({.object = object->GetHandle(), .root = std::move(root), .releasedRefCount = count});
            }
        }

        std::vector<std::uint32_t> followers(waits.size(), 0);
        for (const auto& object : candidates.objects) {
            if (const auto found = waitOf.find(object.get());
                found != waitOf.end() && HolderReload::stopHolders(*object)) {
                followers.at(found->second)++;
            }
        }
        for (const auto& [object, count] : EffectReload::stopAmbientSounds(candidates.objects)) {
            if (const auto found = waitOf.find(object); found != waitOf.end()) {
                followers.at(found->second) += count;
            }
        }

        std::vector<EffectReload::SoundWait> stopped;
        for (std::size_t i = 0; i < waits.size(); i++) {
            if (followers.at(i) == 0U) {
                continue;
            }
            waits.at(i).releasedRefCount -= std::min(followers.at(i), waits.at(i).releasedRefCount);
            stopped.push_back(std::move(waits.at(i)));
        }
        return stopped;
    }

    void followSoundsAgain(const std::vector<RE::ObjectRefHandle>& objects)
    {
        for (const auto& handle : objects) {
            if (const auto object = handle.get()) {
                HolderReload::followHoldersAgain(*object);
                EffectReload::followAmbientSoundsAgain(*object);
            }
        }
    }

    auto reload(const Selection& selection) -> Result
    {
        Result result;
        if (RE::TES::GetSingleton() == nullptr) {
            result.skipped = selection.stale.size();
            return result;
        }

        const auto masters = mastersOf(selection);
        auto candidates = findCandidates(selection, masters);
        result.skipped = candidates.skipped;

        const auto isChangedFor = [&](const RE::TESObjectREFR& reference, const std::string& path) -> bool {
            const auto found = candidates.extraPaths.find(&reference);
            return selection.paths.contains(path)
                || (found != candidates.extraPaths.end() && found->second.contains(path));
        };
        const auto changedShownPaths = [&](RE::TESObjectREFR& reference) -> PathSet {
            PathSet paths;
            for (auto& shown : shownModels(reference)) {
                if (isChangedFor(reference, shown.path)) {
                    paths.insert(std::move(shown.path));
                }
            }
            return paths;
        };

        // A changed model whose master node a kept reference holds stays in the database through the purge: the
        // references that show it wait with the holder instead of being drawn again with the old model. So does a
        // pinned model while the database holds the same master, unless a reference this pass releases holds it.
        std::unordered_map<std::string, bool> heldPaths;
        std::unordered_map<std::string, std::uintptr_t> pinnedMasters;
        {
            std::unordered_set<const RE::NiAVObject*> candidateNodes;
            for (const auto& object : candidates.objects) {
                for (const auto* const node : masterCandidates(*object)) {
                    candidateNodes.insert(node);
                }
            }
            for (const auto& actor : candidates.actors) {
                for (const auto* const node : masterCandidates(*actor)) {
                    if (node != actor->Get3D()) {
                        candidateNodes.insert(node);
                    }
                }
            }

            for (const auto& stale : selection.stale) {
                for (const auto& [path, master] : stale.pinned) {
                    const auto model = Engine::loadedModel(path);
                    if (model && addressOf(model.get()) == master && !candidateNodes.contains(model.get())) {
                        heldPaths.emplace(path, false);
                        pinnedMasters.emplace(path, master);
                    }
                }
            }

            std::unordered_map<const RE::NiAVObject*, std::vector<const Kept*>> keptNodes;
            for (const auto& kept : candidates.kept) {
                for (const auto* const node : masterCandidates(*kept.reference)) {
                    keptNodes[node].push_back(&kept);
                }
            }

            for (const auto& [node, path] : masters) {
                const auto found = keptNodes.find(node);
                if (found == keptNodes.end()) {
                    continue;
                }

                const bool isDeferred
                    = std::ranges::all_of(found->second, [](const Kept* kept) -> bool { return kept->isDeferred; });
                heldPaths.emplace(path, isDeferred);
                for (const auto* const kept : found->second) {
                    auto paths = partPathsOf(*kept->reference, node);
                    if (paths.empty()) {
                        paths.insert(path);
                    }
                    addStale(kept->isDeferred ? result.deferred : result.stale, *kept->reference, paths);
                }
            }
        }
        result.heldPaths = heldPaths.size();

        for (const auto& [reference, isDeferred] : candidates.kept) {
            const auto paths = changedShownPaths(*reference);
            if (isDeferred || !paths.empty()) {
                addStale(isDeferred ? result.deferred : result.stale, *reference, paths);
            }
        }

        // Moves the held paths out of `paths` to the deferred or stale references; true when it moved any.
        const auto takeHeld = [&](RE::TESObjectREFR& reference, PathSet& paths) -> bool {
            PathSet deferred;
            PathSet stale;
            std::erase_if(paths, [&](const std::string& path) -> bool {
                const auto found = heldPaths.find(path);
                if (found != heldPaths.end()) {
                    (found->second ? deferred : stale).insert(path);
                }
                return found != heldPaths.end();
            });
            if (!deferred.empty()) {
                addStale(result.deferred, reference, deferred);
            }
            if (!stale.empty()) {
                addStale(result.stale, reference, stale, pinnedMasters);
            }
            return !deferred.empty() || !stale.empty();
        };

        // An object whose every changed path is held keeps its 3D; one without a changed path it shows (a reference or
        // base request, or one that holds an old master) reloads.
        std::vector<RE::NiPointer<RE::TESObjectREFR>> candidateObjects;
        for (auto& object : candidates.objects) {
            auto paths = changedShownPaths(*object);
            const bool hadPaths = !paths.empty();
            if (!(takeHeld(*object, paths) && hadPaths && paths.empty())) {
                candidateObjects.push_back(std::move(object));
            }
        }

        // An actor rebuilds what shows a path it reloads for and no kept reference holds.
        std::vector<std::pair<RE::NiPointer<RE::Actor>, PathSet>> actors;
        std::unordered_set<const RE::TESObjectREFR*> actorSet;
        EffectReload::ActorNodes actorNodes;
        for (auto& actor : candidates.actors) {
            auto paths = changedShownPaths(*actor);
            if (const auto found = candidates.extraPaths.find(actor.get()); found != candidates.extraPaths.end()) {
                paths.insert(found->second.begin(), found->second.end());
            }
            std::ignore = takeHeld(*actor, paths);
            if (paths.empty()) {
                result.skipped++;
                continue;
            }
            actorSet.insert(actor.get());
            actorNodes.emplace(actor.get(), ActorReload::releasedNodes(*actor, paths));
            actors.emplace_back(std::move(actor), std::move(paths));
        }

        std::unordered_set<const RE::TESObjectREFR*> objectSet;
        for (const auto& object : candidateObjects) {
            objectSet.insert(object.get());
        }

        // What the holders outside the references let go of: the changed paths no kept reference holds.
        PathSet releasedPaths;
        for (const auto& path : selection.paths) {
            if (!heldPaths.contains(path)) {
                releasedPaths.insert(path);
            }
        }
        const PathSet noPaths;
        const auto& globalPaths = selection.isFollowUp ? noPaths : releasedPaths;

        EffectReload::Pending effects;
        GrassReload::Pending grass;
        auto grassStatus = Status::NOTHING_TO_DO;
        LodReload::Pending lod;
        auto lodStatus = Status::NOTHING_TO_DO;
        ActorReload::Pending actorPending;
        std::vector<ReleasedObject> objects;
        std::unordered_set<const RE::TESObjectREFR*> releasedObjects;
        std::string starsPath;
        bool didReleaseStars = false;
        std::vector<RE::TESBoundObject*> releasedBases;
        std::vector<HolderReload::CastingArt> castingArt;
        std::vector<RE::MagicItem*> magicItems;
        std::size_t transients = 0;
        SceneReload::Pending scene;
        std::vector<HolderReload::ReleasedMaster> masterParticleAddons;
        HolderReload::SessionPreloads sessionPreloads;
        HolderReload::EngineHolders engineHolders;
        TransientReload::Pending transientSwaps;
        MenuReload::Pending menuPreview;

        runGuarded("release", [&] -> void {
            // The effects first, before anything lets go of its 3D or parts.
            EffectReload::release(globalPaths, objectSet, actorNodes, effects);

            // Community Shaders' Grass Optimizations needs a present between taking grass down and putting it back.
            if (!globalPaths.empty() && (!GrassReload::isFollowedByPlugin() || Frame::isHooked())) {
                grassStatus = GrassReload::release(globalPaths, grass);
            }
            lodStatus = LodReload::release(globalPaths, lod);

            for (const auto& [actor, paths] : actors) {
                if (ActorReload::release(*actor, paths, actorPending)) {
                    EffectReload::releaseWithActor(effects, *actor);
                }
            }
            if (!selection.isFollowUp) {
                for (const auto& actor : candidates.loadedActors) {
                    if (!actorSet.contains(actor.get())) {
                        ActorReload::releasePins(*actor, releasedPaths);
                    }
                }
            }
            // The face-gen manager's cached models of changed head parts, which a head build would take as they are:
            // one only the cache held goes now, and the purge lets go of its morphs.
            std::ignore = ActorReload::evictFaceGenModels(releasedPaths);

            // Objects unload as at a cell detach. A queued stand-in's flag goes before the attach, which would
            // otherwise queue the full 3D again and drop the 3D loaded here (1.7.99 0x1402EE6D0); no save restores that
            // flag.
            for (const auto& reference : candidateObjects) {
                const auto kind = HolderReload::kind(*reference);
                const bool isMarkedTemp3D = isTemp3D(*reference);
                const auto grab = std::ranges::find_if(
                    candidates.grabs, [&](const Grab& held) -> bool { return held.reference == reference; });
                if (grab != candidates.grabs.end()) {
                    RE::PlayerCharacter::GetSingleton()->DestroyMouseSprings();
                }
                if (const auto found = candidates.occupants.find(reference.get()); found != candidates.occupants.end()) {
                    unlinkOccupants(*reference, found->second);
                }
                Engine::removeWater(*reference); // TES's attach adds it back.
                Engine::setReference3D(*reference, nullptr);
                if (reference->Get3D()) {
                    Engine::addWater(*reference);
                    if (grab != candidates.grabs.end()) {
                        grabAgain(*grab);
                    }
                    if (const auto found = candidates.occupants.find(reference.get()); found != candidates.occupants.end()) {
                        relinkOccupants(*reference, found->second);
                    }
                    addStale(
                        result.deferred, *reference, changedShownPaths(*reference)); // Another thread held its lock.
                    continue;
                }
                releasedObjects.insert(reference.get());
                objects.push_back({.reference = reference, .kind = kind});
                EffectReload::releaseWithObject(effects, *reference);
                HolderReload::releaseAfterUnload(*reference, kind);
                if (isMarkedTemp3D) {
                    reference->formFlags &= ~static_cast<std::uint32_t>(RE::TESObjectREFR::RecordFlags::kTemp3D);
                }
            }

            if (!selection.isFollowUp) {
                starsPath = HolderReload::starsPath();
                didReleaseStars = HolderReload::releaseStars(releasedPaths);
                for (auto* const base : candidates.bases) {
                    if (HolderReload::releaseDestructionModels(*base, releasedPaths)) {
                        releasedBases.push_back(base);
                    }
                }
                for (const auto& actor : candidates.loadedActors) {
                    HolderReload::releaseCastingArt(*actor, releasedPaths, castingArt);
                }
                magicItems = HolderReload::releaseMagicItemPreloads(releasedPaths);
                forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
                    transients += HolderReload::releaseTransient(reference, releasedPaths) ? 1 : 0;
                });
                // Before the scene, which empties the particle pool entries whose clones a playing impact may hold.
                TransientReload::release(releasedPaths,
                                         masters,
                                         SceneReload::poolClones(masters),
                                         candidates.loadedActors,
                                         transientSwaps);
                SceneReload::release(releasedPaths, masters, scene);
                masterParticleAddons = HolderReload::releaseMasterParticleSystems(releasedPaths);
                sessionPreloads = HolderReload::releaseSessionPreloads(releasedPaths);
                engineHolders = HolderReload::releaseEngineHolders(masters);
                menuPreview = MenuReload::release();
            }
        });

        // The cell buffer stays, as in vanilla play, unless a buffered cell keeps a changed model: one of its references
        // shows it, or its generated water was cloned from a changed template. Then it is emptied as the console's pcb
        // does, and those cells load again from the new files when the player comes back.
        const bool shouldPurgeBuffer
            = !selection.isFollowUp && (!scene.waterPaths.empty() || isHeldByBuffer(releasedPaths, masters));
        const auto purge = [shouldPurgeBuffer] -> void {
            if (shouldPurgeBuffer) {
                Engine::purgeBufferedCells();
            } else {
                Engine::releaseUnused();
            }
        };
        if (shouldPurgeBuffer) {
            Logger::info("A buffered cell keeps a changed model; the cell buffer is emptied");
        }

        if (grassStatus == Status::BUSY) {
            retryLater(
                "grass", globalPaths,
                [paths = globalPaths, worldSpace = RE::TES::GetSingleton()->GetRuntimeData2().worldSpace] -> bool {
                    // Grass loaded in another worldspace since was built from the new bytes already.
                    const auto* const tes = RE::TES::GetSingleton();
                    if (!tes || tes->GetRuntimeData2().worldSpace != worldSpace) {
                        return true;
                    }
                    GrassReload::Pending pending;
                    const auto status = GrassReload::release(paths, pending);
                    if (status == Status::RELEASED) {
                        Engine::releaseUnused();
                        std::ignore = restoreGrass(std::move(pending));
                    }
                    return status != Status::BUSY;
                },
                BUSY_RETRY_FRAMES, "The changed grass is not reloaded: the engine stayed busy");
        }
        if (lodStatus == Status::BUSY) {
            retryLater(
                "LOD", lodPaths(globalPaths),
                [paths = globalPaths] -> bool {
                    LodReload::Pending pending;
                    const auto status = LodReload::release(paths, pending);
                    if (status == Status::RELEASED) {
                        Engine::releaseUnused();
                        if (!LodReload::restore(pending)) {
                            finishLodLater(paths, std::move(pending));
                        }
                    }
                    return status != Status::BUSY;
                },
                BUSY_RETRY_FRAMES, "The changed LOD is not reloaded: the engine stayed busy");
        }

        const bool didRelease = !objects.empty() || !actorPending.isEmpty() || !effects.isEmpty()
            || grassStatus == Status::RELEASED || lodStatus == Status::RELEASED || didReleaseStars
            || !releasedBases.empty() || !castingArt.empty() || !magicItems.empty() || transients != 0U
            || !scene.isEmpty() || !masterParticleAddons.empty() || !sessionPreloads.isEmpty()
            || !engineHolders.isEmpty() || !transientSwaps.isEmpty() || menuPreview.isReleased;

        // A changed path the database still holds after the purge was kept by something the reload did not reach. The
        // preloads whose models it cannot list may (TES's of the body part data, the beast forms'): they let go and
        // preload again from the new bytes, as at a save load. A loaded path that nothing the reload knows shows is
        // purged too, so that it loads again, or is found pinned.
        PathSet pinnedPaths;
        const auto findPinned = [&] -> void {
            pinnedPaths.clear();
            for (const auto& [node, path] : masters) {
                if (const auto model = Engine::loadedModel(path); model && !heldPaths.contains(path)) {
                    pinnedPaths.insert(path);
                    pinnedMasters.insert_or_assign(path, addressOf(model.get()));
                }
            }
        };
        if (didRelease || !masters.empty()) {
            runGuarded("purge", [&] -> void {
                purge();
                findPinned();
                // A head part is pinned by the old head, which lets go of it a frame later (below), not by a preload.
                const auto headPaths = actorPending.headPaths();
                HolderReload::SessionPreloads unlisted;
                if (!selection.isFollowUp && std::ranges::any_of(pinnedPaths, [&headPaths](const std::string& path) -> bool {
                        return !headPaths.contains(path);
                    })) {
                    unlisted = HolderReload::releaseUnlistedPreloads(candidates.loadedActors);
                    if (!unlisted.isEmpty()) {
                        Engine::releaseUnused();
                        findPinned();
                    }
                }

                // What still holds a pinned model keeps it until it lets go: the path is retired, so the restore, the
                // preloads and every later load read the new bytes. A head part stays pinned: the old head lets go of
                // its parts a frame later, and the head built again then reads the new bytes, which a head built now
                // from a retired part would not.
                std::erase_if(pinnedPaths, [&headPaths](const std::string& path) -> bool {
                    if (headPaths.contains(path) || !Engine::retireModel(path)) {
                        Logger::debug("{} stayed loaded through the purge", path);
                        return false;
                    }
                    Logger::info("{}: what the reload does not reach keeps the old model until it lets go; new loads "
                                 "get the new one",
                                 path);
                    return true;
                });
                // A .tri a head still holds stays in the face morph database: it is retired, so the heads built now read
                // the new file, and a model a head build cached meanwhile goes too.
                for (const auto& path : releasedPaths) {
                    if (path.ends_with(".tri") && Engine::retireMorph(path)) {
                        Logger::info("{}: the heads that show it keep the old morphs until they let go; new heads get the "
                                     "new ones",
                                     path);
                    }
                }
                std::ignore = ActorReload::evictFaceGenModels(releasedPaths);
                HolderReload::restoreSessionPreloads(sessionPreloads);
                HolderReload::restoreSessionPreloads(unlisted);
                HolderReload::restoreEngineHolders(engineHolders);
                result.pinnedPaths = pinnedPaths.size();
                result.pinned = pinnedPaths;
            });
        }
        if (!masterParticleAddons.empty()) {
            runGuarded("master particle system restore",
                       [&] -> void { HolderReload::restoreMasterParticleSystems(masterParticleAddons); });
        }

        // A reloaded reference that shows a pinned model shows the old one still.
        const auto markPinned = [&](RE::TESObjectREFR& reference) -> void {
            PathSet paths;
            for (auto& shown : shownModels(reference)) {
                if (pinnedPaths.contains(shown.path)) {
                    paths.insert(std::move(shown.path));
                }
            }
            if (!paths.empty()) {
                addStale(result.stale, reference, paths, pinnedMasters);
            }
        };

        // Loaded again in this frame and shown at once rather than faded in, as ClearDestruction leaves a repaired
        // object (flag 14, CommonLib's kTopFadeNode, and a full fade). A hazard loads its model and shows itself at its
        // update.
        for (const auto& [object, kind] : objects) {
            runGuarded("attach", [&] -> void {
                if (!HolderReload::reloadAfterPurge(*object, kind)) {
                    Engine::attachReference3D(*object);
                    auto* const fadeNode = object->Get3D() ? object->Get3D()->AsFadeNode() : nullptr;
                    if (!object->Get3D()) {
                        result.without3D++;
                        return;
                    }
                    if (fadeNode) {
                        fadeNode->GetFlags().set(RE::NiAVObject::Flag::kTopFadeNode);
                        fadeNode->GetRuntimeData().currentFade = 1;
                    }
                    markPinned(*object);
                    if (const auto found = candidates.occupants.find(object.get()); found != candidates.occupants.end()) {
                        relinkOccupants(*object, found->second);
                    }
                    for (const auto& grab : candidates.grabs) {
                        if (grab.reference == object) {
                            grabAgain(grab);
                        }
                    }
                }
                result.objects++;
            });
        }

        runGuarded("actor rebuild", [&] -> void {
            const auto actorResult = ActorReload::restore(actorPending, retriedPaths(pinnedPaths));
            result.actors = actorResult.actors;
            for (const auto& [handle, paths] : actorResult.stale) {
                if (const auto actor = handle.get()) {
                    addStale(result.stale, *actor, PathSet(paths.begin(), paths.end()));
                }
            }
            for (const auto& [actor, paths] : actors) {
                markPinned(*actor);
            }
        });

        if (grassStatus == Status::RELEASED) {
            runGuarded("grass restore", [&] -> void { result.grassCells = restoreGrass(std::move(grass)); });
        }
        if (lodStatus == Status::RELEASED) {
            runGuarded("LOD restore", [&] -> void {
                if (!LodReload::restore(lod)) {
                    finishLodLater(globalPaths, std::move(lod));
                }
            });
        }

        runGuarded("transient swap", [&] -> void { result.effects += TransientReload::restore(transientSwaps); });
        runGuarded("menu preview restore", [&] -> void { MenuReload::restore(menuPreview); });

        runGuarded("effect restore", [&] -> void {
            const auto effectResult = EffectReload::restore(effects);
            result.effects += effectResult.effects;
            result.movedEffects = effectResult.movedEffects;
        });

        runGuarded("sound restore", [&] -> void {
            std::vector<RE::ObjectRefHandle> kept;
            for (const auto& handle : selection.soundsStopped) {
                if (const auto object = handle.get(); object && !releasedObjects.contains(object.get())) {
                    kept.push_back(handle);
                }
            }
            followSoundsAgain(kept);
        });

        if (didReleaseStars) {
            runGuarded("stars restore", [] -> void { HolderReload::restoreStars(); });
        }
        // Before the casting art, which attaches once its spell's preload loaded (0x1405C1F30).
        if (!magicItems.empty()) {
            runGuarded("magic item preload restore",
                       [&] -> void { HolderReload::restoreMagicItemPreloads(magicItems); });
        }
        if (!castingArt.empty()) {
            runGuarded("casting art restore", [&] -> void { HolderReload::restoreCastingArt(castingArt); });
        }
        if (!scene.isEmpty()) {
            runGuarded("scene restore", [&] -> void { SceneReload::restore(scene); });
        }

        if (!releasedBases.empty()) {
            runGuarded("destruction restore", [&] -> void {
                // Counted again: the purge unloaded buffered cells whose references the engine could not count off.
                std::unordered_map<const RE::TESBoundObject*, std::int32_t> holders;
                for (const auto* const base : releasedBases) {
                    holders.emplace(base, 0);
                }
                forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
                    const auto found = holders.find(reference.GetBaseObject());
                    if (found != holders.end() && HolderReload::holdsDestructionModels(reference)) {
                        found->second++;
                    }
                });
                for (auto* const base : releasedBases) {
                    HolderReload::restoreDestructionModels(*base, holders.at(base));
                }
            });
        }
        return result;
    }

    // Scheduling. Requests queue from any thread; one pass runs at a time on the main thread.

    struct Requests {
        PathSet paths;
        std::vector<std::uint32_t> references;
        std::vector<std::uint32_t> bases;
        Asked asked;
    };

    struct StaleEntry {
        StaleReference reference;
        /// @brief The root's address when it went stale; a reference the engine loaded again since is current.
        std::uintptr_t root = 0;
        /// @brief Whether the model loader was loading it: its new root can still show the old model.
        bool isDeferred = false;
        /// @brief An actor without the high process data Update3DModel's head build reads: retried once it has it.
        bool isWaitingForHead = false;
    };

    // The plugin's state for the session.
    // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
    std::mutex s_requestMutex;
    Requests s_requests;
    bool s_isScheduled = false;
    std::unordered_map<std::uint32_t, StaleEntry> s_stale; // Main thread.
    bool s_isPassRunning = false; // Main thread.
    bool s_isWatchingHeads = false; // Main thread.
    std::unordered_map<std::string, unsigned> s_pinnedRetries; // Main thread.
    unsigned s_followUpsLeft = 0; // Main thread.
    Asked s_waiting; // Main thread: requests a pass took that wait for what it left for later.
    PathSet s_retrying; // Main thread: paths a pass booked a retry for, until a pass that requests them again ends.
    std::mutex s_callbackMutex;
    std::vector<std::pair<MRF_ReloadDoneCallback, void*>> s_callbacks;
    // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

    void keepStale(const StaleReference& stale,
                   bool isDeferred)
    {
        const auto reference = stale.handle.get();
        const auto* const root
            = reference ? reference->Get3D2() : nullptr; // The player's third person root, whatever camera.
        if (root == nullptr) {
            return;
        }

        auto& entry = s_stale[stale.handle.native_handle()];
        entry.reference.handle = stale.handle;
        entry.reference.paths.insert(stale.paths.begin(), stale.paths.end());
        for (const auto& [path, master] : stale.pinned) {
            entry.reference.pinned.insert_or_assign(path, master);
        }
        entry.root = addressOf(root);
        entry.isDeferred = isDeferred;
        const auto* const actor = reference->As<RE::Actor>();
        entry.isWaitingForHead = actor != nullptr && !ActorReload::canBuildHead(*actor);
    }

    /// @brief The stale references that still have the 3D they went stale with, or only the deferred ones.
    auto staleReferences(bool isDeferredOnly) -> std::vector<StaleReference>
    {
        std::erase_if(s_stale, [](const auto& entry) -> bool {
            const auto reference = entry.second.reference.handle.get();
            const auto* const root = reference ? reference->Get3D2() : nullptr;
            return root == nullptr || (!entry.second.isDeferred && addressOf(root) != entry.second.root);
        });
        std::vector<StaleReference> stale;
        for (const auto& [handle, entry] : s_stale) {
            if (entry.isDeferred || !isDeferredOnly) {
                stale.push_back(entry.reference);
            }
        }
        return stale;
    }

    // Done reports. A request is done once the pass that took it ran and nothing it asked for is left for later: no
    // retry is booked for its path, and no stale reference waits with it.

    /// @brief Whether a reference shows a path a retry is booked for.
    auto showsRetrying(RE::TESObjectREFR& reference) -> bool
    {
        return !s_retrying.empty() && std::ranges::any_of(shownModels(reference), [](const auto& shown) -> bool {
            return s_retrying.contains(shown.path);
        });
    }

    auto isPathWaiting(const std::string& path) -> bool
    {
        return s_retrying.contains(path) || s_engineWaits.contains(path)
            || std::ranges::any_of(s_stale, [&path](const auto& entry) -> bool {
            return entry.second.reference.paths.contains(path);
        });
    }

    auto isReferenceWaiting(std::uint32_t formID) -> bool
    {
        auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(formID);
        return reference != nullptr
            && (showsRetrying(*reference) || std::ranges::any_of(s_stale, [reference](const auto& entry) -> bool {
                    return entry.second.reference.handle.get().get() == reference;
                }));
    }

    auto isBaseWaiting(std::uint32_t formID) -> bool
    {
        const auto isOfBase = [formID](const RE::TESObjectREFR& reference) -> bool {
            const auto* const base = reference.GetBaseObject();
            return base != nullptr && base->GetFormID() == formID;
        };
        if (std::ranges::any_of(s_stale, [&isOfBase](const auto& entry) -> bool {
                const auto reference = entry.second.reference.handle.get();
                return reference && isOfBase(*reference);
            })) {
            return true;
        }
        if (s_retrying.empty()) {
            return false;
        }

        // Art, grass and addon nodes are requested by their path; the other forms' references wait with their paths.
        const auto* const form = RE::TESForm::LookupByID(formID);
        const auto* const model = form != nullptr ? form->As<RE::TESModel>() : nullptr;
        if (model != nullptr && s_retrying.contains(Paths::model(*model))) {
            return true;
        }
        bool isWaiting = false;
        forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
            isWaiting = isWaiting || (isOfBase(reference) && showsRetrying(reference));
        });
        return isWaiting;
    }

    /// @brief Calls the done callbacks with the requests, sorted.
    void notifyDone(const Asked& done)
    {
        std::vector<const char*> paths;
        paths.reserve(done.paths.size());
        for (const auto& path : done.paths) {
            paths.push_back(path.c_str());
        }
        std::ranges::sort(paths, [](const char* left, const char* right) -> bool {
            return std::string_view(left) < std::string_view(right);
        });
        std::vector<std::uint32_t> references(done.references.begin(), done.references.end());
        std::vector<std::uint32_t> bases(done.bases.begin(), done.bases.end());
        std::ranges::sort(references);
        std::ranges::sort(bases);
        const MRF_ReloadDone report {
            .paths = paths.data(),
            .pathCount = static_cast<std::uint32_t>(paths.size()),
            .references = references.data(),
            .referenceCount = static_cast<std::uint32_t>(references.size()),
            .bases = bases.data(),
            .baseCount = static_cast<std::uint32_t>(bases.size()),
        };

        std::vector<std::pair<MRF_ReloadDoneCallback, void*>> callbacks;
        {
            const std::scoped_lock lock(s_callbackMutex);
            callbacks = s_callbacks;
        }
        for (const auto& registered : callbacks) {
            {
                // One that an earlier callback of this report unregistered is not called.
                const std::scoped_lock lock(s_callbackMutex);
                if (std::ranges::find(s_callbacks, registered) == s_callbacks.end()) {
                    continue;
                }
            }
            try {
                registered.first(report, registered.second);
            } catch (const std::exception& e) {
                Logger::error("A reload done callback threw: {}", e.what());
            } catch (...) {
                Logger::error("A reload done callback threw");
            }
        }
    }

    /// @brief Adds what a pass took to the waiting requests and reports those that no longer wait: a frame later, once
    /// the actors the pass rebuilt built their parts at their update, or at once when the game they were asked in ends.
    void finishRequests(Asked asked,
                        bool isReportedNow = false)
    {
        s_waiting.merge(asked);
        std::ignore = staleReferences(false); // Drops the stale references that lost their 3D since.
        Asked done;
        std::erase_if(s_waiting.paths, [&done](const std::string& path) -> bool {
            return !isPathWaiting(path) && done.paths.insert(path).second;
        });
        std::erase_if(s_waiting.references, [&done](std::uint32_t formID) -> bool {
            return !isReferenceWaiting(formID) && done.references.insert(formID).second;
        });
        std::erase_if(s_waiting.bases, [&done](std::uint32_t formID) -> bool {
            return !isBaseWaiting(formID) && done.bases.insert(formID).second;
        });
        if (done.empty()) {
            return;
        }
        if (isReportedNow) {
            notifyDone(done);
        } else {
            Frame::addTask([done = std::move(done)] -> void { notifyDone(done); });
        }
    }

    /// @brief A form's requests: its references (all their models), the actor parts, heads and animation objects that
    /// come from it, and the art and grass that show it (their paths, as those have no reference of the form).
    void addBase(const RE::TESForm& form,
                 Selection& selection)
    {
        forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
            if (!isReloadable(reference)) {
                return;
            }
            const bool isOfBase = reference.GetBaseObject() == &form;
            PathSet paths;
            for (auto& shown : shownModels(reference)) {
                if (isOfBase || shown.form == &form || shown.item == &form) {
                    paths.insert(std::move(shown.path));
                }
            }
            if (isOfBase || !paths.empty()) {
                addStale(selection.stale, reference, paths);
            }
        });

        if (form.Is(RE::FormType::ArtObject, RE::FormType::Grass, RE::FormType::AddonNode)) {
            if (const auto* const model = form.As<RE::TESModel>()) {
                if (auto path = Paths::model(*model); !path.empty()) {
                    selection.paths.insert(std::move(path));
                }
            }
        }
    }

    void runPass(const std::shared_ptr<Selection>& selection,
                 const std::shared_ptr<std::vector<EffectReload::SoundWait>>& waits,
                 unsigned framesLeft);
    void startFollowUpAfter(unsigned frames);
    void watchHeadsAfter(unsigned frames);
    auto retryPinned(const PathSet& pinned,
                     const PathSet& requested) -> PathSet;
    void requestAfter(PathSet paths,
                      unsigned frames);
    auto queue(const std::function<void(Requests&)>& add) -> bool;

    /// @brief Whether a loading screen or a menu that loads its own models is up: those keep their old masters through
    /// the purge, so a pass waits for them to close, which lets go of them. The inventory-style menus' item preview is
    /// reloaded with the menu open (MenuReload).
    auto isModelMenuOpen() -> bool
    {
        static constexpr std::array MENUS {
            RE::LoadingMenu::MENU_NAME,
            RE::MistMenu::MENU_NAME,
            RE::StatsMenu::MENU_NAME,
            RE::TweenMenu::MENU_NAME,
            RE::LockpickingMenu::MENU_NAME,
            RE::BookMenu::MENU_NAME,
            RE::MapMenu::MENU_NAME,
            RE::RaceSexMenu::MENU_NAME,
        };
        auto* const ui = RE::UI::GetSingleton();
        return ui != nullptr
            && std::ranges::any_of(MENUS, [ui](std::string_view menu) -> bool { return ui->IsMenuOpen(menu); });
    }

    /// @brief Starts a pass with the queued requests and the stale references, or a follow-up of the deferred ones.
    void startPass(bool isFollowUp)
    {
        if (s_isPassRunning || isModelMenuOpen()) {
            if (Frame::isHooked()) {
                Frame::addTask([isFollowUp] -> void { startPass(isFollowUp); });
            } else if (!isFollowUp) {
                const std::scoped_lock lock(s_requestMutex);
                s_isScheduled = false;
            }
            return;
        }

        auto selection = std::make_shared<Selection>();
        selection->isFollowUp = isFollowUp;
        if (!isFollowUp) {
            Requests requests;
            {
                const std::scoped_lock lock(s_requestMutex);
                requests = std::exchange(s_requests, {});
                s_isScheduled = false;
            }
            selection->asked = std::move(requests.asked);
            selection->paths = std::move(requests.paths);
            for (const auto id : requests.references) {
                auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
                if (reference != nullptr && isReloadable(*reference)) {
                    PathSet paths;
                    for (auto& shown : shownModels(*reference)) {
                        paths.insert(std::move(shown.path));
                    }
                    addStale(selection->stale, *reference, paths);
                }
            }
            for (const auto id : requests.bases) {
                if (const auto* const form = RE::TESForm::LookupByID(id)) {
                    addBase(*form, *selection);
                }
            }
            // A pinned mark ends when its path is requested again: the caller says it changed again.
            for (auto& [handle, entry] : s_stale) {
                std::erase_if(entry.reference.pinned,
                              [&](const auto& pin) -> bool { return selection->paths.contains(pin.first); });
            }
        }
        for (auto& stale : staleReferences(isFollowUp)) {
            selection->stale.push_back(std::move(stale));
        }
        if (selection->paths.empty() && selection->stale.empty()) {
            finishRequests(std::move(selection->asked));
            return;
        }

        s_isPassRunning = true;
        const auto waits = std::make_shared<std::vector<EffectReload::SoundWait>>();
        runGuarded("sound stop", [&] -> void { *waits = stopSounds(*selection); });
        for (const auto& wait : *waits) {
            selection->soundsStopped.push_back(wait.object);
        }
        runPass(selection, waits, SOUND_WAIT_FRAMES);
    }

    /// @brief Waits for the audio thread (a few frames at most), reloads, and books what stays stale.
    void runPass(const std::shared_ptr<Selection>& selection,
                 const std::shared_ptr<std::vector<EffectReload::SoundWait>>& waits,
                 unsigned framesLeft)
    {
        if (!waits->empty() && !EffectReload::areAmbientSoundsReleased(*waits) && framesLeft != 0U
            && Frame::isHooked()) {
            Frame::addTask([selection, waits, framesLeft] -> void { runPass(selection, waits, framesLeft - 1); });
            return;
        }
        waits->clear(); // The roots the waits hold would keep their models from the purge.

        const auto started = std::chrono::steady_clock::now();
        Result result;
        runGuarded("pass", [&] -> void {
            result = reload(*selection);
            for (const auto& stale : selection->stale) {
                const auto found = s_stale.find(stale.handle.native_handle());
                if (found == s_stale.end()) {
                    continue;
                }
                for (const auto& path : stale.paths) {
                    found->second.reference.paths.erase(path);
                    found->second.reference.pinned.erase(path);
                }
                if (found->second.reference.paths.empty()) {
                    s_stale.erase(found);
                }
            }
        });
        for (const auto& stale : result.stale) {
            keepStale(stale, false);
        }
        for (const auto& stale : result.deferred) {
            keepStale(stale, true);
        }
        s_isPassRunning = false;

        if (!selection->isFollowUp || result.objects != 0U || result.actors != 0U) {
            Logger::info(
                "Reloaded {} objects, {} actors, {} effects and the grass of {} cells in {} ms ({} skipped, {} "
                "deferred, {} left to the next request, {} without 3D, {} effects moved, {} paths held by kept "
                "references, {} paths pinned through the purge)",
                result.objects,
                result.actors,
                result.effects,
                result.grassCells,
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                    .count(),
                result.skipped,
                result.deferred.size(),
                result.stale.size(),
                result.without3D,
                result.movedEffects,
                result.heldPaths,
                result.pinnedPaths);
        }

        // Deferred references are tried again a few frames later, alone.
        if (!selection->isFollowUp) {
            s_followUpsLeft = FOLLOW_UPS;
        }
        if (!result.deferred.empty() && s_followUpsLeft != 0U && Frame::isHooked()) {
            const auto attempts = FOLLOW_UPS - s_followUpsLeft;
            s_followUpsLeft--;
            startFollowUpAfter(backoff(PINNED_RETRY_FIRST_FRAMES, attempts, FOLLOW_UP_FRAMES));
        }
        // A retry booked for a path is over once a pass that requests the path again ends.
        const auto retried = retryPinned(result.pinned, selection->paths);
        for (const auto& path : selection->paths) {
            s_retrying.erase(path);
        }
        s_retrying.insert(retried.begin(), retried.end());
        if (!s_isWatchingHeads && Frame::isHooked()
            && std::ranges::any_of(s_stale, [](const auto& entry) -> bool { return entry.second.isWaitingForHead; })) {
            s_isWatchingHeads = true;
            watchHeadsAfter(HEAD_POLL_FRAMES);
        }
        finishRequests(std::move(selection->asked));
    }

    /// @brief The pinned paths a later pass requests again.
    auto retriedPaths(const PathSet& pinned) -> PathSet
    {
        PathSet retried;
        for (const auto& path : pinned) {
            const auto found = s_pinnedRetries.find(path);
            if (Frame::isHooked() && (found == s_pinnedRetries.end() || found->second < PINNED_RETRIES)) {
                retried.insert(path);
            }
        }
        return retried;
    }

    /// @brief The paths of `paths` a live explosion shows. An explosion can show the master itself, which it keeps
    /// until it ends a few seconds later.
    auto explosionPaths(const PathSet& paths) -> PathSet
    {
        PathSet shown;
        forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
            const auto* const base = reference.GetBaseObject();
            const auto* const model = base != nullptr ? base->As<RE::TESModel>() : nullptr;
            if (model == nullptr || reference.Get3D() == nullptr || base->GetFormType() != RE::FormType::Explosion) {
                return;
            }
            if (auto path = Paths::model(*model); paths.contains(path)) {
                shown.insert(std::move(path));
            }
        });
        return shown;
    }

    /// @brief Requests again, a few times, the paths a holder outside the reload kept through the purge: most let go a
    /// frame or two later (a reference's animation graph, a particle that ends). Waiting for a live explosion to end
    /// uses up no retry. The paths it booked a retry for.
    auto retryPinned(const PathSet& pinned,
                     const PathSet& requested) -> PathSet
    {
        for (const auto& path : requested) {
            if (!pinned.contains(path)) {
                s_pinnedRetries.erase(path);
            }
        }
        const auto exploding = explosionPaths(pinned);
        PathSet again;
        unsigned frames = EXPLOSION_WAIT_FRAMES;
        for (const auto& path : pinned) {
            if (exploding.contains(path)) {
                again.insert(path);
                continue;
            }
            const auto attempts = s_pinnedRetries[path]++;
            if (attempts < PINNED_RETRIES) {
                again.insert(path);
                frames = std::min(frames, backoff(PINNED_RETRY_FIRST_FRAMES, attempts, std::numeric_limits<unsigned>::max()));
            } else if (attempts == PINNED_RETRIES) {
                Logger::info("{} keeps its old model: a holder the reload does not reach keeps it loaded", path);
            }
        }
        if (again.empty() || !Frame::isHooked()) {
            return {};
        }
        requestAfter(again, frames);
        return again;
    }

    void requestAfter(PathSet paths,
                      unsigned frames)
    {
        Frame::addTask([paths = std::move(paths), frames] mutable -> void {
            if (frames != 0U) {
                requestAfter(std::move(paths), frames - 1);
            } else {
                std::ignore = queue([&paths](Requests& requests) -> void { requests.paths.merge(paths); });
            }
        });
    }

    /// @brief Retries the stale references once an actor among them that lacked high process data has it (the player
    /// came close): only Update3DModel builds its head again.
    void watchHeadsAfter(unsigned frames)
    {
        Frame::addTask([frames] -> void {
            if (frames != 0U) {
                watchHeadsAfter(frames - 1);
                return;
            }
            bool isWaiting = false;
            for (const auto& [handle, entry] : s_stale) {
                const auto reference = entry.isWaitingForHead ? entry.reference.handle.get() : nullptr;
                const auto* const actor = reference ? reference->As<RE::Actor>() : nullptr;
                if (actor != nullptr && ActorReload::canBuildHead(*actor)) {
                    s_isWatchingHeads = false;
                    std::ignore = queue([](Requests&) -> void { });
                    return;
                }
                isWaiting = isWaiting || actor != nullptr;
            }
            s_isWatchingHeads = isWaiting;
            if (isWaiting) {
                watchHeadsAfter(HEAD_POLL_FRAMES);
            }
        });
    }

    void startFollowUpAfter(unsigned frames)
    {
        Frame::addTask([frames] -> void {
            if (frames) {
                startFollowUpAfter(frames - 1);
            } else {
                startPass(true);
            }
        });
    }

    /// @brief Starts a pass for the stale references a few frames later, once what let go of one is done.
    void retryStaleAfter(unsigned frames)
    {
        Frame::addTask([frames] -> void {
            if (frames != 0U) {
                retryStaleAfter(frames - 1);
            } else {
                std::ignore = queue([](Requests&) -> void { });
            }
        });
    }

    /// @brief Retries the stale references when one of them is let go of: the player dropped it, or an actor stood up.
    class LetGoSink final : public RE::BSTEventSink<RE::TESFurnitureEvent>,
                            public RE::BSTEventSink<RE::TESGrabReleaseEvent> {
    public:
        auto ProcessEvent(const RE::TESFurnitureEvent* event,
                          RE::BSTEventSource<RE::TESFurnitureEvent>* /*source*/) -> RE::BSEventNotifyControl override
        {
            if (event != nullptr && event->type == RE::TESFurnitureEvent::FurnitureEventType::kExit) {
                retryIfStale(event->targetFurniture.get());
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        auto ProcessEvent(const RE::TESGrabReleaseEvent* event,
                          RE::BSTEventSource<RE::TESGrabReleaseEvent>* /*source*/) -> RE::BSEventNotifyControl override
        {
            if (event != nullptr && !event->grabbed) {
                retryIfStale(event->ref.get());
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    private:
        static void retryIfStale(RE::TESObjectREFR* reference)
        {
            if (reference == nullptr) {
                return;
            }
            Frame::addTask([handle = reference->GetHandle().native_handle()] -> void {
                if (s_stale.contains(handle)) {
                    retryStaleAfter(FOLLOW_UP_FRAMES);
                }
            });
        }
    };

    auto queue(const std::function<void(Requests&)>& add) -> bool
    {
        if (RE::TESDataHandler::GetSingleton() == nullptr) {
            return false;
        }

        const std::scoped_lock lock(s_requestMutex);
        add(s_requests);
        if (!std::exchange(s_isScheduled, true)) {
            Frame::addTask([] -> void { startPass(false); });
        }
        return true;
    }

}

auto requestMesh(std::string_view path) -> bool
{
    auto normalized = Paths::normalize(path);
    return !normalized.empty() && queue([&](Requests& requests) -> void {
        requests.asked.paths.insert(normalized);
        requests.paths.insert(std::move(normalized));
    });
}

auto requestReference(std::uint32_t formID) -> bool
{
    return queue([formID](Requests& requests) -> void {
        requests.asked.references.insert(formID);
        requests.references.push_back(formID);
    });
}

auto requestBase(std::uint32_t formID) -> bool
{
    return queue([formID](Requests& requests) -> void {
        requests.asked.bases.insert(formID);
        requests.bases.push_back(formID);
    });
}

auto referencePaths(std::uint32_t formID) -> std::vector<std::string>
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(formID);
    if (reference == nullptr || !isReloadable(*reference)) {
        return {};
    }
    PathSet paths;
    for (auto& shown : shownModels(*reference)) {
        paths.insert(std::move(shown.path));
    }
    std::vector<std::string> sorted(paths.begin(), paths.end());
    std::ranges::sort(sorted);
    return sorted;
}

auto basePaths(std::uint32_t formID) -> std::vector<std::string>
{
    const auto* const form = RE::TESForm::LookupByID(formID);
    if (form == nullptr) {
        return {};
    }
    Selection selection;
    addBase(*form, selection);
    PathSet paths = std::move(selection.paths);
    for (const auto& stale : selection.stale) {
        paths.insert(stale.paths.begin(), stale.paths.end());
    }
    if (const auto* const model = form->As<RE::TESModel>()) {
        if (auto path = Paths::model(*model); !path.empty()) {
            paths.insert(std::move(path));
        }
    }
    std::vector<std::string> sorted(paths.begin(), paths.end());
    std::ranges::sort(sorted);
    return sorted;
}

void registerEvents()
{
    static LetGoSink sink;
    if (auto* const events = RE::ScriptEventSourceHolder::GetSingleton()) {
        events->AddEventSink<RE::TESFurnitureEvent>(&sink);
        events->AddEventSink<RE::TESGrabReleaseEvent>(&sink);
    }
}

void forgetStale()
{
    s_stale.clear();
    s_pinnedRetries.clear();
    s_retrying.clear();
    s_engineWaits.clear(); // Their retries end on their own: another worldspace, or nothing to wait for.
    finishRequests({}, true);
}

auto addDoneCallback(MRF_ReloadDoneCallback callback,
                     void* context) -> bool
{
    if (callback == nullptr) {
        return false;
    }
    const std::scoped_lock lock(s_callbackMutex);
    const std::pair registered {callback, context};
    if (std::ranges::find(s_callbacks, registered) != s_callbacks.end()) {
        return false;
    }
    s_callbacks.push_back(registered);
    return true;
}

auto removeDoneCallback(MRF_ReloadDoneCallback callback,
                        void* context) -> bool
{
    const std::scoped_lock lock(s_callbackMutex);
    return std::erase(s_callbacks, std::pair {callback, context}) != 0U;
}

void forEachLoadedModel(void (*callback)(const MRF_LoadedModel& model,
                                         void* context),
                        void* context)
{
    std::unordered_set<std::string> seen;
    const auto report
        = [&](const std::string& path, const RE::TESModel* model, const RE::TESForm* form, bool isCounterpart) -> void {
        if (path.empty()
            || !seen.insert(std::format("{}|{:p}|{}", path, static_cast<const void*>(model), isCounterpart)).second) {
            return;
        }
        callback(
            {
                .path = path.c_str(),
                .model = model,
                .formID = form ? form->GetFormID() : 0,
                .isWeightCounterpart = isCounterpart,
            },
            context);
    };

    std::unordered_set<RE::TESBoundObject*> bases;
    forEachLoadedReference([&](RE::TESObjectREFR& reference) -> void {
        if (auto* const base = reference.GetBaseObject(); base && reference.Get3D()) {
            bases.insert(base);
        }
        if (isReloadable(reference)) {
            for (const auto& shown : shownModels(reference)) {
                report(shown.path, shown.model, shown.form, shown.isWeightCounterpart);
            }
        }
        if (auto* const actor = reference.As<RE::Actor>()) {
            for (const auto& art : HolderReload::castingArt(*actor)) {
                report(Paths::model(*art.art), art.art, art.art, false);
            }
        }
        const auto* const base = reference.GetBaseObject();
        const auto* const model = base ? base->As<RE::TESModel>() : nullptr;
        if (model && reference.Get3D()
            && (reference.As<RE::Projectile>() || base->GetFormType() == RE::FormType::Explosion)) {
            report(Paths::model(*model), model, base, false);
        }
    });
    for (const auto& effect : EffectReload::shownModels()) {
        report(effect.path, effect.model, formOf(effect.model), false);
    }
    for (const auto& grass : GrassReload::shownModels()) {
        report(grass.path, grass.record, grass.record, false);
    }
    if (const auto* const sky = RE::Sky::GetSingleton()) {
        report(HolderReload::starsPath(), nullptr, sky->currentClimate, false);
    }
    for (const auto& path : SceneReload::shownPaths()) {
        report(path, nullptr, nullptr, false);
    }
    for (const auto& model : HolderReload::masterParticleSystems()) {
        report(model.path, model.model, formOf(model.model), false);
    }
    for (auto* const base : bases) {
        for (const auto& model : HolderReload::destructionModels(*base)) {
            report(model.path, model.model, base, false);
        }
    }
    for (const auto& path : LodReload::loadedPaths()) {
        report(path, nullptr, nullptr, false);
    }
}

}
