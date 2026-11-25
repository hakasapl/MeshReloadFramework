// The sky, water and grass.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

RE::BGSAutoWater* autoWater()
{
    static const REL::Relocation<RE::BGSAutoWater**> singleton {REL::RelocationID(514289, 400449)};
    return *singleton;
}

std::string probeGrass()
{
    std::string text = "grass";
    auto* const tes = RE::TES::GetSingleton();
    auto* const player = RE::PlayerCharacter::GetSingleton();
    auto* const cell = player ? player->GetParentCell() : nullptr;
    if (cell == nullptr) {
        return text + " no cell";
    }
    const auto* const extra = cell->extraList.GetByType<RE::ExtraCellGrassData>();
    if (extra == nullptr) {
        return text + " none in the player's cell";
    }
    for (const auto* const data : extra->grassHandles) {
        if (data != nullptr) {
            text += std::format("\n  {} shape {}", data->grassModelKey.c_str(), name(data->triShape.get()));
        }
    }
    std::ignore = tes;
    return text;
}

}

std::string probeSky()
{
    auto* const sky = RE::Sky::GetSingleton();
    if (sky == nullptr) {
        return "no sky";
    }
    std::string text = std::format("sky mode {} root children {}", static_cast<int>(sky->mode.get()),
                                   sky->root ? sky->root->GetChildren().size() : 0);
    if (sky->atmosphere != nullptr) {
        text += "\n  atmosphere root " + name(sky->atmosphere->root.get()) + " shape " + fingerprint(sky->atmosphere->atmosphere.get());
    }
    if (sky->clouds != nullptr) {
        text += std::format("\n  clouds root {} layers {}", name(sky->clouds->root.get()), sky->clouds->numLayers);
        for (std::uint16_t i = 0; i < std::min<std::uint16_t>(sky->clouds->numLayers, 3); i++) {
            text += " " + name(sky->clouds->clouds[i].get());
        }
        if (sky->root) {
            auto& children = sky->root->GetChildren();
            for (std::uint16_t i = 0; i < children.capacity(); i++) {
                if (children[i].get() == sky->clouds->root.get()) {
                    text += std::format(" slot {}", i);
                }
                if (sky->atmosphere != nullptr && children[i].get() == sky->atmosphere->root.get()) {
                    text += std::format(" atmosphereSlot {}", i);
                }
            }
        }
    }
    if (sky->stars != nullptr) {
        text += "\n  stars " + fingerprint(sky->stars->stars.get());
    }
    text += "\n  aurora root " + fingerprint(sky->auroraRoot.get());
    text += std::format("\n  weather {:08X} climate {:08X}", sky->currentWeather ? sky->currentWeather->GetFormID() : 0,
                        sky->currentClimate ? sky->currentClimate->GetFormID() : 0);
    return text;
}

std::string probeWater()
{
    std::string text;
    if (auto* const system = RE::TESWaterSystem::GetSingleton()) {
        text += "displacement " + fingerprint(system->defaultDisplacementWaterObject.get());
        text += std::format(" waterObjects {}", system->waterObjects.size());
    }
    if (auto* const water = autoWater()) {
        text += "\n  cellWater " + fingerprint(water->defaultCellWaterObject.get());
        text += "\n  ripples " + fingerprint(water->defaultCellWaterRipplesObject.get());
    }
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference != nullptr && reference->IsWater() && reference->Get3D() != nullptr) {
            const auto* const base = reference->GetBaseObject();
            text += std::format("\n  water ref {:08X} temp={} disabled={} 3D {}", reference->GetFormID(),
                                base && (base->GetFormFlags() & RE::TESForm::RecordFlags::kTemporary) != 0,
                                reference->IsDisabled(), fingerprint(reference->Get3D()));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

std::string probeMapClouds()
{
    static const REL::Relocation<RE::NiPointer<RE::NiNode>*> clouds {REL::RelocationID(520157, 406687)};
    return "map clouds " + fingerprint(clouds->get());
}

std::string probeAllGrass()
{
    std::string text = "grass";
    auto* const tes = RE::TES::GetSingleton();
    auto* const grid = tes ? tes->gridCells : nullptr;
    if (grid == nullptr) {
        return text + " no grid";
    }
    for (std::uint32_t x = 0; x < grid->length; x++) {
        for (std::uint32_t y = 0; y < grid->length; y++) {
            auto* const cell = grid->GetCell(x, y);
            const auto* const extra = cell ? cell->extraList.GetByType<RE::ExtraCellGrassData>() : nullptr;
            if (extra == nullptr) {
                continue;
            }
            for (const auto* const data : extra->grassHandles) {
                if (data != nullptr) {
                    text += std::format("\n  cell {:08X} {} shape {}", cell->GetFormID(), data->grassModelKey.c_str(),
                                        fingerprint(data->triShape.get()));
                }
            }
        }
    }
    return text;
}

std::string probeWeathers()
{
    std::string text = "weathers with aurora";
    for (auto* const weather : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESWeather>()) {
        if (weather != nullptr && weather->aurora.GetModel() != nullptr && *weather->aurora.GetModel() != '\0') {
            text += std::format("\n  {:08X} flags {:02X} {}", weather->GetFormID(), weather->data.flags.underlying(),
                                weather->aurora.GetModel());
        }
    }
    return text;
}

// The water collision manager's update list (AE): each placeable water's phantom, and whether a loaded water
// reference's 3D still holds it. A stale entry reads a freed phantom when something is in the water.
std::string probeWaterUpdates()
{
    if (!REL::Module::IsAE()) {
        return "water updates: AE only";
    }
    std::unordered_set<const void*> bodies;
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference == nullptr || !reference->IsWater() || reference->Get3D() == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        std::vector<RE::NiAVObject*> pending {reference->Get3D()};
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            if (auto* const collision = skyrim_cast<RE::bhkNiCollisionObject*>(object->collisionObject.get())) {
                bodies.insert(collision->body.get());
            }
            if (auto* const node = object->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    static const REL::Relocation<RE::BGSWaterCollisionManager::BGSWaterUpdateI**> head {REL::ID(402382)};
    // Only a placeable water reads a phantom; generated water's updates are another class.
    const auto placeable = RE::BGSWaterCollisionManager::bhkPlaceableWater::VTABLE[1].address();
    std::size_t total = 0;
    std::size_t stale = 0;
    std::string lines;
    for (auto* update = *head; update != nullptr; update = update->next) {
        total++;
        const bool isPlaceable = *reinterpret_cast<const std::uintptr_t*>(update) == placeable;
        const bool isLive = !isPlaceable || bodies.contains(update->body);
        stale += isLive ? 0 : 1;
        lines += std::format("\n  {:p} water {:08X} {} flags {} {}", static_cast<void*>(update),
                             update->waterType ? update->waterType->GetFormID() : 0,
                             isPlaceable ? std::format("body {:p}", static_cast<void*>(update->body)) : "other",
                             update->flags.underlying(), isLive ? "live" : "stale");
    }
    return std::format("water updates {} stale {}", total, stale) + lines;
}

}
// NOLINTEND
