#include "PCH.h"

#include "SceneReload.h"

#include "Engine.h"
#include "Frame.h"
#include "Paths.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace MRF {

namespace {

    // Address Library IDs of SE and AE, found by body in SE 1.5.97 and AE 1.7.99.

    using Masters = std::unordered_map<const RE::NiAVObject*, std::string>;

    // What the sky's Atmosphere and Clouds load once, when the sky is created (1.7.99 0x14040B740, 0x14040BFD0).
    constexpr std::string_view ATMOSPHERE_PATH = R"(meshes\sky\atmosphere.nif)";
    constexpr std::string_view CLOUDS_PATH = R"(meshes\sky\clouds.nif)";
    // The water templates TESWaterSystem's and BGSAutoWater's constructors take (0x1405293A0, 0x140520CB0).
    constexpr std::string_view DISPLACEMENT_PATH = R"(meshes\water\water2048.nif)";
    constexpr std::string_view CELL_WATER_PATH = R"(meshes\water\defaultproceduralwater.nif)";
    constexpr std::string_view RIPPLES_PATH = R"(meshes\water\defaultwaterripples.nif)";
    constexpr std::array WATER_PATHS {DISPLACEMENT_PATH, CELL_WATER_PATH, RIPPLES_PATH};
    // The cloud bank a worldspace without a cloud model shows (1.7.99 0x14182C3A0).
    constexpr std::string_view DEFAULT_MAP_CLOUDS_PATH = R"(meshes\sky\skyrimworldmapcloudbank.nif)";

    /// @brief An entry of TES's pool of preloaded clones (0x1401A8E70): a master and three clones that LOD blocks and
    /// impacts borrow by master (0x1401A9080), the first the master itself.
    struct PoolEntry {
        RE::NiPointer<RE::NiAVObject> master;
        RE::NiPointer<RE::NiAVObject>* clones; // Three.
        PoolEntry* next;
    };
    constexpr std::size_t POOL_CLONES = 3;
    constexpr std::ptrdiff_t POOL_SLOT = 0x148; // Into TES's second runtime data: 1.7.99 TES+0x290.
    constexpr unsigned RETIRE_FRAMES = 60; // How long a replaced water template stays alive.

    /// @brief The emptied pool entries whose new model did not load, which a later pass fills.
    auto unfilledPool() -> std::vector<std::pair<void*,
                                                 std::string>>&
    {
        static std::vector<std::pair<void*, std::string>> entries;
        return entries;
    }

    /// @brief BGSAutoWater.
    auto autoWater() -> RE::BGSAutoWater*
    {
        static const REL::Relocation<RE::BGSAutoWater**> singleton {REL::RelocationID(514289, 400449)};
        return *singleton;
    }

    /// @brief Keeps replaced water templates alive a while: a cell loading in the background clones them without a
    /// lock (0x1402A1429).
    void retireLater(std::vector<RE::NiPointer<RE::NiAVObject>> objects,
                     unsigned frames)
    {
        Frame::addTask([objects = std::move(objects), frames] mutable -> void {
            if (frames != 0U) {
                retireLater(std::move(objects), frames - 1);
            }
        });
    }

    auto firstChild(RE::NiAVObject* object) -> RE::NiAVObject*
    {
        auto* const node = object != nullptr ? object->AsNode() : nullptr;
        return node != nullptr && node->GetChildren().capacity() != 0 ? node->GetChildren().front().get() : nullptr;
    }

    auto demand(const std::string& path) -> RE::NiPointer<RE::NiNode>
    {
        RE::NiPointer<RE::NiNode> model;
        if (RE::BSModelDB::Demand(path.c_str(), model, {}) != RE::BSResource::ErrorCode::kNone) {
            model.reset();
        }
        if (!model) {
            Logger::warn("{} did not load; what showed it keeps the old model", path);
        }
        return model;
    }

    /// @brief Has a sky object's init build it again in its root's slot under the sky root, which keeps the sky's draw
    /// order: the init attaches its new root to the first free slot, the one the old root leaves.
    template <class Init>
    auto rebuild(RE::SkyObject& object,
                 const Init& init) -> bool
    {
        auto* const parent = RE::Sky::GetSingleton()->root.get();
        if (parent == nullptr) {
            return false;
        }
        auto& children = parent->GetChildren();
        const auto found = std::ranges::find_if(
            children, [&object](const auto& child) -> bool { return child.get() == object.root.get(); });
        if (found == children.end()) {
            return false;
        }
        parent->DetachChildAt(static_cast<std::uint32_t>(std::distance(children.begin(), found)));
        init(parent);
        return true;
    }

    void rebuildClouds(const RE::Sky& sky)
    {
        auto& clouds = *sky.clouds;
        const bool isRebuilt = rebuild(clouds, [&](RE::NiNode* parent) -> void {
            for (auto& layer : clouds.clouds) {
                layer.reset();
            }
            clouds.numLayers = 0;
            clouds.Init(parent);
        });

        // As the sky's weather reset (0x1404181D0) in the modes that show clouds: the layers take the weather's
        // textures now, and the update loads the transition's again.
        const auto mode = sky.mode.get();
        auto* const weather = sky.lastWeather != nullptr ? sky.lastWeather : sky.currentWeather;
        if (isRebuilt && (mode == RE::Sky::Mode::kSkyDomeOnly || mode == RE::Sky::Mode::kFull) && weather != nullptr) {
            static const REL::Relocation<void (*)(RE::Clouds*, RE::TESWeather*)> applyWeather {
                REL::RelocationID(25613, 26152)};
            clouds.forceUpdate = true;
            applyWeather(&clouds, weather);
        }
    }

    /// @brief The aurora's root is its model's master, under the sky root; its handle holds the model only while it
    /// loads. The sky's update demands it again when the root is empty (0x140414780).
    auto releaseAurora(RE::Sky& sky,
                       const Masters& masters) -> bool
    {
        auto* const entry = sky.auroraModel.get();
        if (!masters.contains(sky.auroraRoot.get())
            && (entry == nullptr || !masters.contains(Engine::entryModel(entry)))) {
            return false;
        }

        if (sky.auroraRoot && sky.auroraRoot->parent != nullptr) {
            sky.auroraRoot->parent->DetachChild(sky.auroraRoot.get());
        }
        sky.auroraRoot.reset();
        if (entry != nullptr) {
            Engine::releaseModelHandle(entry);
            reinterpret_cast<void*&>(sky.auroraModel) = nullptr; // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
        }
        return true;
    }

    /// @brief The world map's cloud bank, a model's master demanded for the map's worldspace at a worldspace change
    /// (0x1409A0AD0).
    auto mapClouds() -> RE::NiPointer<RE::NiNode>&
    {
        static const REL::Relocation<RE::NiPointer<RE::NiNode>*> clouds {REL::RelocationID(520157, 406687)};
        return *clouds;
    }

    /// @brief The worldspace the world map shows.
    auto mapWorldSpace() -> RE::TESWorldSpace*
    {
        static const REL::Relocation<RE::TESWorldSpace* (*)()> fn {REL::RelocationID(52260, 53150)};
        return fn();
    }

    /// @brief The path among `paths` whose loaded master is `model`, empty for none.
    auto pathOf(const RE::NiAVObject* model,
                const std::vector<std::string>& paths) -> std::string
    {
        for (const auto& path : paths) {
            if (model != nullptr && !path.empty() && Engine::loadedModel(path).get() == model) {
                return path;
            }
        }
        return {};
    }

    /// @brief Every water object clones the templates when it is added (0x14052AFB0), so the water references are
    /// added again; the cells' generated water (0x1405220C0) is a temporary reference that is generated again.
    void reloadWaterReferences()
    {
        std::vector<RE::NiPointer<RE::TESObjectREFR>> placed;
        std::unordered_set<RE::TESObjectCELL*> cells;
        RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) -> RE::BSContainer::ForEachResult {
            const auto* const base = reference != nullptr ? reference->GetBaseObject() : nullptr;
            if (base == nullptr || reference->Get3D() == nullptr || !reference->IsWater() || reference->IsDisabled()
                || reference->IsDeleted()) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            // The water type's generated activator, a temporary form (0x140307300).
            if ((base->GetFormFlags() & RE::TESForm::RecordFlags::kTemporary) != 0) {
                Engine::removeWater(*reference);
                Engine::setReference3D(*reference, nullptr);
                reference->Disable();
                reference->SetDelete(true);
                cells.insert(reference->GetParentCell());
            } else {
                placed.emplace_back(reference);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });

        for (const auto& reference : placed) {
            Engine::removeWater(*reference);
            Engine::setReference3D(*reference, nullptr);
            if (reference->Get3D() == nullptr) {
                Engine::attachReference3D(*reference);
            } else {
                Engine::addWater(*reference); // Another thread held its lock.
            }
        }
        // The cell keeps a plain pointer to its generated water (0x1402D04F0), set again by the generation.
        static const REL::Relocation<void (*)(RE::BGSAutoWater*, RE::TESObjectCELL*, bool)> generate {
            REL::RelocationID(31230, 32030)};
        for (auto* const cell : cells) {
            auto* const loaded = cell != nullptr ? cell->GetRuntimeData().loadedData : nullptr;
            if (loaded != nullptr) {
                loaded->waterNode = nullptr;
                generate(autoWater(), cell, false);
            }
        }
    }

}

auto SceneReload::shownPaths() -> std::vector<std::string>
{
    std::vector<std::string> paths;
    if (const auto* const sky = RE::Sky::GetSingleton()) {
        if (sky->atmosphere != nullptr) {
            paths.emplace_back(ATMOSPHERE_PATH);
        }
        if (sky->clouds != nullptr) {
            paths.emplace_back(CLOUDS_PATH);
        }
    }
    if (RE::TESWaterSystem::GetSingleton() != nullptr && autoWater() != nullptr) {
        paths.insert(paths.end(), WATER_PATHS.begin(), WATER_PATHS.end());
    }

    // The aurora's root is the master of the weather's aurora model the sky demanded.
    if (const auto* const sky = RE::Sky::GetSingleton(); sky != nullptr && sky->auroraRoot) {
        std::vector<std::string> candidates;
        for (const auto* const weather : {sky->currentWeather, sky->lastWeather}) {
            if (weather != nullptr) {
                candidates.push_back(Paths::model(weather->aurora));
            }
        }
        if (auto path = pathOf(sky->auroraRoot.get(), candidates); !path.empty()) {
            paths.push_back(std::move(path));
        }
    }

    // The cloud bank is the master of the map worldspace's cloud model, or of the engine's default.
    if (const auto& clouds = mapClouds()) {
        std::vector<std::string> candidates {std::string(DEFAULT_MAP_CLOUDS_PATH)};
        if (const auto* const worldSpace = mapWorldSpace()) {
            candidates.insert(candidates.begin(), Paths::model(*worldSpace));
        }
        if (auto path = pathOf(clouds.get(), candidates); !path.empty()) {
            paths.push_back(std::move(path));
        }
    }
    return paths;
}

void SceneReload::release(const std::unordered_set<std::string>& paths,
                          const std::unordered_map<const RE::NiAVObject*,
                                                   std::string>& masters,
                          Pending& pending)
{
    if (auto* const sky = RE::Sky::GetSingleton()) {
        pending.isAtmosphere = sky->atmosphere != nullptr && paths.contains(std::string(ATMOSPHERE_PATH));
        pending.isClouds = sky->clouds != nullptr && paths.contains(std::string(CLOUDS_PATH));
        pending.isAurora = releaseAurora(*sky, masters);
    }

    auto* const water = autoWater();
    if (water != nullptr && RE::TESWaterSystem::GetSingleton() != nullptr) {
        for (const auto path : WATER_PATHS) {
            if (paths.contains(std::string(path))) {
                pending.waterPaths.emplace_back(path);
            }
        }
        // The ripples template is its model's master, which the purge has to free: a clone stands in until the restore.
        auto& ripples = water->defaultCellWaterRipplesObject;
        if (ripples && paths.contains(std::string(RIPPLES_PATH))) {
            ripples.reset(netimmerse_cast<RE::NiAVObject*>(ripples->Clone()));
        }
    }

    // The map menu attaches the cloud bank when it opens; a pass waits for it to close.
    if (auto& clouds = mapClouds(); clouds && masters.contains(clouds.get())) {
        if (clouds->parent != nullptr) {
            clouds->parent->DetachChild(clouds.get());
        }
        clouds.reset();
        pending.isMapClouds = true;
    }

    // Entries a pass emptied but could not fill are filled by this one.
    for (auto& entry : std::exchange(unfilledPool(), {})) {
        pending.poolEntries.push_back(std::move(entry));
    }
    auto* const pool = REL::RelocateMember<PoolEntry*>(&RE::TES::GetSingleton()->GetRuntimeData2(), POOL_SLOT);
    for (auto* entry = pool; entry != nullptr; entry = entry->next) {
        const auto found = entry->master ? masters.find(entry->master.get()) : masters.end();
        if (found == masters.end() || entry->clones == nullptr || !Paths::exists(found->second)) {
            continue;
        }
        entry->master.reset();
        for (auto& clone : std::span(entry->clones, POOL_CLONES)) {
            clone.reset();
        }
        pending.poolEntries.emplace_back(entry, found->second);
    }
}

auto SceneReload::poolClones(const std::unordered_map<const RE::NiAVObject*,
                                                     std::string>& masters)
    -> std::unordered_map<const RE::NiAVObject*,
                          std::string>
{
    std::unordered_map<const RE::NiAVObject*, std::string> clones;
    auto* const tes = RE::TES::GetSingleton();
    if (tes == nullptr) {
        return clones;
    }
    for (auto* entry = REL::RelocateMember<PoolEntry*>(&tes->GetRuntimeData2(), POOL_SLOT); entry != nullptr;
         entry = entry->next) {
        const auto found = entry->master ? masters.find(entry->master.get()) : masters.end();
        if (found == masters.end() || entry->clones == nullptr) {
            continue;
        }
        for (const auto& clone : std::span(entry->clones, POOL_CLONES)) {
            if (clone && clone.get() != entry->master.get()) {
                clones.emplace(clone.get(), found->second);
            }
        }
    }
    return clones;
}

void SceneReload::restore(const Pending& pending)
{
    const auto* const sky = RE::Sky::GetSingleton();
    if (sky != nullptr && pending.isAtmosphere && sky->atmosphere != nullptr) {
        auto& atmosphere = *sky->atmosphere;
        rebuild(atmosphere, [&](RE::NiNode* parent) -> void {
            // Its init (vtable 4) takes the fog the sky was created with.
            using InitFn = void (*)(RE::Atmosphere*, RE::NiNode*, RE::BSFogProperty*);
            constexpr std::size_t INIT_INDEX = 4;
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const auto init = (*reinterpret_cast<InitFn* const*>(&atmosphere))[INIT_INDEX];
            init(&atmosphere, parent, atmosphere.fog.get());
        });
    }
    if (sky != nullptr && pending.isClouds && sky->clouds != nullptr) {
        rebuildClouds(*sky);
    }

    if (!pending.waterPaths.empty()) {
        auto* const system = RE::TESWaterSystem::GetSingleton();
        auto* const water = autoWater();
        std::vector<RE::NiPointer<RE::NiAVObject>> replaced;
        for (const auto& path : pending.waterPaths) {
            const auto model = demand(path);
            RE::NiAVObject* object = model.get();
            auto* slot = &water->defaultCellWaterRipplesObject;
            if (path == DISPLACEMENT_PATH) {
                object = firstChild(firstChild(object));
                slot = &system->defaultDisplacementWaterObject;
            } else if (path == CELL_WATER_PATH) {
                object = firstChild(object);
                slot = &water->defaultCellWaterObject;
            }
            if (object != nullptr) {
                replaced.push_back(*slot);
                slot->reset(object);
            }
        }
        retireLater(std::move(replaced), RETIRE_FRAMES);
        reloadWaterReferences();
    }

    if (pending.isMapClouds) {
        static const REL::Relocation<void (*)(RE::TESWorldSpace*)> loadMapClouds {
            REL::RelocationID(52264, 53157)};
        loadMapClouds(mapWorldSpace());
    }

    for (const auto& [address, path] : pending.poolEntries) {
        const auto model = demand(path);
        if (!model) {
            unfilledPool().emplace_back(address, path);
            continue;
        }
        auto* const entry = static_cast<PoolEntry*>(address);
        entry->master.reset(model.get());
        const std::span clones(entry->clones, POOL_CLONES);
        clones.front() = entry->master;
        for (auto& clone : clones.subspan(1)) {
            clone.reset(netimmerse_cast<RE::NiAVObject*>(model->Clone()));
        }
    }
}

}
