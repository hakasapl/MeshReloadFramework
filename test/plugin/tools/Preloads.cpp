// Addon nodes and what the engine preloads once, set up as a mod's data would for the models vanilla has
// no instance of.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

// What the cases for the models vanilla has no instance of set up, as a mod's data would.

// A value node's addon index, which CommonLib does not declare (1.7.99 0x1402E5C00).
constexpr std::ptrdiff_t VALUE_NODE_VALUE_OFFSET = 0x12C;

// The addon nodes the value nodes in a 3D stand for, each with the number of objects attached under its value node.
template <class Visit> void forEachAddon(RE::NiAVObject* root, const Visit& visit)
{
    const auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (root == nullptr || dataHandler == nullptr) {
        return;
    }
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const node = pending.back()->AsNode();
        pending.pop_back();
        if (node == nullptr) {
            continue;
        }
        if (auto* const valueNode = netimmerse_cast<RE::BSValueNode*>(node)) {
            const auto value = REL::RelocateMember<std::uint32_t>(valueNode, VALUE_NODE_VALUE_OFFSET);
            const auto& addons = dataHandler->addonNodes;
            const auto* const addon = value < addons.free_idx() ? addons[static_cast<std::uint16_t>(value)] : nullptr;
            if (addon != nullptr) {
                std::size_t children = 0;
                for (const auto& child : node->GetChildren()) {
                    children += child ? 1 : 0;
                }
                visit(value, *addon, children);
            }
        }
        for (const auto& child : node->GetChildren()) {
            if (child) {
                pending.push_back(child.get());
            }
        }
    }
}

}

// The lockpicking models the first game load preloads (1.7.99 0x14094D8D0), in its order.
std::string probeLockpickPreload()
{
    static const REL::Relocation<void**> first {REL::RelocationID(519725, 406280)};
    static constexpr std::array paths {
        R"(meshes\interface\lockpicking\lockpickskeletonkey01.nif)",
        R"(meshes\interface\lockpicking\lockpick01.nif)",
        R"(meshes\interface\lockpicking\lockpickshiv01.nif)",
    };
    std::string text = "lockpick preload";
    for (std::size_t i = 0; i < paths.size(); i++) {
        auto* const handle = first.get()[i];
        auto* const model = handle != nullptr ? *reinterpret_cast<RE::NiAVObject**>(static_cast<std::byte*>(handle) + 0x28) : nullptr;
        text += std::format("\n  {} model {:p} handle {}", paths[i], static_cast<const void*>(model), liveness(handle, paths[i]));
    }
    return text;
}

std::string probeAddons(std::uint32_t id)
{
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    auto* const root = reference ? reference->Get3D() : nullptr;
    if (root == nullptr) {
        return "addons: no reference with 3D";
    }
    std::string text = std::format("addons {:08X}", id);
    forEachAddon(root, [&](std::uint32_t value, const RE::BGSAddonNode& addon, std::size_t children) {
        text += std::format("\naddon value {} form {:08X} flags {:02X} model {} children {}", value, addon.GetFormID(),
                            addon.data.flags.underlying(), addon.GetModel() ? addon.GetModel() : "", children);
    });
    return text;
}

// Loaded references whose 3D has a value node for an addon node, with the first such addon node, nearest first.
std::string probeWithAddons()
{
    const auto origin = RE::PlayerCharacter::GetSingleton()->GetPosition();
    std::vector<std::pair<float, std::string>> rows;
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        const RE::BGSAddonNode* first = nullptr;
        if (reference != nullptr && !reference->IsDisabled()) {
            forEachAddon(reference->Get3D(), [&](std::uint32_t, const RE::BGSAddonNode& addon, std::size_t) {
                first = first != nullptr ? first : &addon;
            });
        }
        if (first != nullptr) {
            const auto distance = reference->GetPosition().GetDistance(origin);
            rows.emplace_back(distance, std::format("\n  {:08X} d={:.0f} addon {:08X} flags {:02X} model {}", reference->GetFormID(),
                                                    distance, first->GetFormID(), first->data.flags.underlying(),
                                                    first->GetModel() ? first->GetModel() : ""));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::ranges::sort(rows, {}, &std::pair<float, std::string>::first);
    std::string text = std::format("with addons {}", rows.size());
    for (const auto& row : rows | std::views::take(30)) {
        text += row.second;
    }
    return text;
}

// The loaded references whose 3D has a value node for the addon node, with the objects attached under them.
std::string probeAddonRefs(std::uint32_t id)
{
    const auto* const target = RE::TESForm::LookupByID<RE::BGSAddonNode>(id);
    if (target == nullptr) {
        return "addonrefs: no addon node";
    }
    std::string text = std::format("addon refs {:08X}", id);
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        bool shows = false;
        std::size_t attached = 0;
        if (reference != nullptr) {
            forEachAddon(reference->Get3D(), [&](std::uint32_t, const RE::BGSAddonNode& addon, std::size_t children) {
                if (&addon == target) {
                    shows = true;
                    attached += children;
                }
            });
        }
        if (shows) {
            text += std::format("\n  {:08X} attached {}", reference->GetFormID(), attached);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

std::string setAddonFlags(std::uint32_t id, const std::string& flags)
{
    auto* const addon = RE::TESForm::LookupByID<RE::BGSAddonNode>(id);
    if (addon == nullptr) {
        return "addonflags: no addon node";
    }
    const auto old = addon->data.flags.underlying();
    reinterpret_cast<std::uint8_t&>(addon->data.flags) = static_cast<std::uint8_t>(std::stoul(flags, nullptr, 16));
    return std::format("addon {:08X} flags {:02X} (was {:02X})", id, addon->data.flags.underlying(), old);
}

// TES's preload of the always-loaded addon nodes, let go of and made again as a load does (1.7.99 0x14065B460).
std::string preloadAlwaysLoaded()
{
    auto* const tes = RE::TES::GetSingleton();
    if (tes == nullptr) {
        return "preloadalways: no TES";
    }
    static const REL::Relocation<void (*)(RE::TES*)> release {REL::RelocationID(13242, 13393)};
    static const REL::Relocation<void (*)(RE::TES*)> preload {REL::RelocationID(13241, 13392)};
    release(tes);
    preload(tes);
    return "always-loaded addon nodes preloaded again";
}

// TES's preload of every body part data's models, let go of and made again as a load does (1.7.99 0x1401A8AB0).
std::string preloadBodyPartData()
{
    auto* const tes = RE::TES::GetSingleton();
    if (tes == nullptr) {
        return "preloadbodyparts: no TES";
    }
    static const REL::Relocation<void (*)(RE::TES*)> release {REL::RelocationID(13246, 13397)};
    static const REL::Relocation<void (*)(RE::TES*)> preload {REL::RelocationID(13245, 13396)};
    release(tes);
    preload(tes);
    return "body part data models preloaded again";
}

}
// NOLINTEND
