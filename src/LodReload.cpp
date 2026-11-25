#include "PCH.h"

#include "LodReload.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace MRF::LodReload {

namespace {

    // Node::Unload masks (1.7.99 0x1405186A0). The map mask takes both map handles, which the map menu keeps; the
    // tree mask lets go of the tree block to BGSBttDB (0x14051A7E0).
    constexpr std::uint8_t TERRAIN_MASK = 1;
    constexpr std::uint8_t OBJECT_MASK = 2;
    constexpr std::uint8_t TREE_MASK = 4;
    constexpr std::uint8_t MAP_MASK = 0x10;

    enum class Kind : std::uint8_t { TERRAIN, OBJECTS, TREES };

    struct Block {
        std::string worldSpace;
        std::uint32_t level = 0;
        std::int16_t x = 0;
        std::int16_t y = 0;
        Kind kind = Kind::TERRAIN;
    };

    /// @brief `meshes\terrain\<ws>\objects\<ws>.<level>.<x>.<y>.bto`, `meshes\terrain\<ws>\trees\<ws>.<level>.<x>.<y>.btt`
    /// or `meshes\terrain\<ws>\<ws>.<level>.<x>.<y>.btr`.
    auto parse(std::string_view path) -> std::optional<Block>
    {
        if (!path.starts_with(R"(meshes\terrain\)")) {
            return std::nullopt;
        }

        std::vector<std::string_view> parts;
        for (auto name = path.substr(path.rfind('\\') + 1); !name.empty();) {
            const auto dot = name.find('.');
            parts.push_back(name.substr(0, dot));
            name = dot == std::string_view::npos ? std::string_view {} : name.substr(dot + 1);
        }
        if (parts.size() != 5 || (parts.at(4) != "bto" && parts.at(4) != "btr" && parts.at(4) != "btt")) {
            return std::nullopt;
        }

        const auto kind = parts.at(4) == "bto" ? Kind::OBJECTS : parts.at(4) == "btt" ? Kind::TREES : Kind::TERRAIN;
        Block block {.worldSpace = std::string(parts.at(0)), .kind = kind};
        const auto read = [](std::string_view text, auto& value) -> bool {
            return std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), value).ec
                == std::errc {};
        };
        if (!read(parts.at(1), block.level) || !read(parts.at(2), block.x) || !read(parts.at(3), block.y)) {
            return std::nullopt;
        }
        return block;
    }

    auto activeManager() -> RE::BGSTerrainManager*
    {
        static const REL::Relocation<RE::BGSTerrainManager**> manager {REL::RelocationID(516111, 402262)};
        auto* const active = *manager;
        return (active != nullptr) && !active->mapMode && active->hasLOD && active->worldSpace != nullptr
                && active->rootNode != nullptr
            ? active
            : nullptr;
    }

    auto worldSpaceName(const RE::BGSTerrainManager& manager) -> std::string
    {
        std::string name = manager.worldSpace->GetFormEditorID();
        std::ranges::transform(
            name, name.begin(), [](unsigned char c) -> char { return static_cast<char>(std::tolower(c)); });
        return name;
    }

    void forEachNode(RE::BGSTerrainNode& node,
                     const std::function<void(RE::BGSTerrainNode&)>& visit)
    {
        visit(node);
        // Four nodes in a row (1.7.99 0x140517AA0), not CommonLib's four pointers.
        if (auto* const children = reinterpret_cast<RE::BGSTerrainNode*>(node.children)) {
            for (auto& child : std::span(children, 4)) {
                forEachNode(child, visit);
            }
        }
    }

    auto queuedUpdates() -> std::uint32_t
    {
        static const REL::Relocation<RE::BSTArray<void*>**> queue {REL::RelocationID(516112, 402263)};
        return ((*queue) != nullptr) ? (*queue)->size() : 0;
    }

    /// @brief Runs the LOD databases' queued loads on this thread, as the end of a loading screen does.
    void flush()
    {
        static const REL::Relocation<void (*)()> fn {REL::RelocationID(31034, 31820)};
        fn();
    }

    /// @brief Manager::Update with a walk of the whole tree: requests what should show, applies the finished loads.
    void update(RE::BGSTerrainManager& manager)
    {
        using Fn = void (*)(RE::BGSTerrainManager*, const RE::NiPoint3&, const std::int32_t&);
        static const REL::Relocation<Fn> fn {REL::RelocationID(31017, 31802)};
        if (const auto* const player = RE::PlayerCharacter::GetSingleton()) {
            fn(&manager, player->GetPosition(), 1);
        }
    }

    auto isInterior() -> bool
    {
        const auto* const tes = RE::TES::GetSingleton();
        return (tes == nullptr) || tes->interiorCell != nullptr;
    }

}

auto release(const std::unordered_set<std::string>& paths,
             Pending& pending) -> Status
{
    auto* const manager = activeManager();
    if (manager == nullptr) {
        return Status::NOTHING_TO_DO;
    }

    const auto name = worldSpaceName(*manager);
    std::vector<Block> blocks;
    for (const auto& path : paths) {
        if (auto block = parse(path); block && block->worldSpace == name) {
            blocks.push_back(std::move(*block));
        }
    }
    if (blocks.empty()) {
        return Status::NOTHING_TO_DO;
    }

    // An update in flight could attach the old block after the unload: it is finished first, or waited for.
    if (queuedUpdates() != 0U) {
        flush();
        if (!isInterior()) {
            update(*manager);
        }
        if (queuedUpdates() != 0U) {
            return Status::BUSY;
        }
    }

    forEachNode(*manager->rootNode, [&](RE::BGSTerrainNode& node) -> void {
        for (const auto& block : blocks) {
            if (node.GetLODLevel() != block.level || node.baseCellX != block.x || node.baseCellY != block.y) {
                continue;
            }
            // Trees show at one level only, which the update requests again (0x1405183C0); the map shows none.
            bool hasBlock = false;
            bool hasMapBlock = false;
            std::uint8_t blockMask = TERRAIN_MASK;
            switch (block.kind) {
            case Kind::OBJECTS:
                hasBlock = node.objects != nullptr;
                hasMapBlock = node.mapObjects != nullptr;
                blockMask = OBJECT_MASK;
                break;
            case Kind::TREES:
                hasBlock = node.trees != nullptr && block.level == manager->treeLevel;
                blockMask = TREE_MASK;
                break;
            case Kind::TERRAIN:
                hasBlock = node.terrain != nullptr;
                hasMapBlock = node.mapTerrain != nullptr;
                break;
            }
            const auto mask = static_cast<std::uint8_t>((hasBlock ? blockMask : 0) | (hasMapBlock ? MAP_MASK : 0));
            if (mask != 0) {
                pending.nodes.emplace_back(&node, mask);
            }
        }
    });

    static const REL::Relocation<void (*)(RE::BGSTerrainNode*, std::uint8_t)> unload {
        REL::RelocationID(31052, 31839)};
    for (const auto& [node, mask] : pending.nodes) {
        unload(node, mask);
    }
    pending.manager = manager;
    return pending.empty() ? Status::NOTHING_TO_DO : Status::RELEASED;
}

auto restore(const Pending& pending) -> bool
{
    return finish(pending);
}

auto finish(const Pending& pending) -> bool
{
    // In an interior or another worldspace the engine requests the blocks again once the player is back outside, in
    // that worldspace's tree; the nodes of this one are gone with it.
    auto* const manager = activeManager();
    if (pending.empty() || manager == nullptr || manager != pending.manager || isInterior()) {
        return true;
    }

    update(*manager);
    flush();
    update(*manager);

    // The update requests a block again only where the LOD shows it; the map's blocks load with the map.
    return std::ranges::all_of(pending.nodes, [](const auto& entry) -> bool {
        const auto& [node, mask] = entry;
        return ((mask & TERRAIN_MASK) == 0 || (node->terrain != nullptr && node->terrain->block != nullptr))
            && ((mask & OBJECT_MASK) == 0 || (node->objects != nullptr && node->objects->block != nullptr))
            && ((mask & TREE_MASK) == 0 || (node->trees != nullptr && node->trees->block != nullptr));
    });
}

auto loadedPaths() -> std::vector<std::string>
{
    std::vector<std::string> paths;
    const auto* const manager = activeManager();
    if (manager == nullptr) {
        return paths;
    }

    const auto name = worldSpaceName(*manager);
    forEachNode(*manager->rootNode, [&](const RE::BGSTerrainNode& node) -> void {
        const auto level = node.GetLODLevel();
        if (node.objects || node.mapObjects) {
            paths.push_back(std::format(
                R"(meshes\terrain\{0}\objects\{0}.{1}.{2}.{3}.bto)", name, level, node.baseCellX, node.baseCellY));
        }
        if (node.terrain || node.mapTerrain) {
            paths.push_back(
                std::format(R"(meshes\terrain\{0}\{0}.{1}.{2}.{3}.btr)", name, level, node.baseCellX, node.baseCellY));
        }
        if (node.trees) {
            paths.push_back(std::format(
                R"(meshes\terrain\{0}\trees\{0}.{1}.{2}.{3}.btt)", name, level, node.baseCellX, node.baseCellY));
        }
    });
    return paths;
}

}
