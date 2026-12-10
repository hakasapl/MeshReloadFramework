#include "PCH.h"

#include "GrassReload.h"

#include "Paths.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MRF {

namespace {

    // Address Library IDs of SE and AE, found by body in SE 1.5.97 and AE 1.7.99.

    constexpr std::int32_t CELLS_PER_GRASS_BLOCK = 12; // The engine divides cell coordinates by it for a type's block.

    /// @brief A grass data's type key as the manager's map keys it; CommonLib types the data's copy as 64 bits.
    auto typeID(std::uint64_t key) -> RE::GrassTypeID { return std::bit_cast<RE::GrassTypeID>(key); }

    /// @brief The function a call site calls now (call rel32 or call [rip+disp32]). 0 when the site holds neither, or
    /// when the target is game code other than `function` (a wrong offset); a target outside game code is a plugin's
    /// redirect.
    auto callTarget(std::uintptr_t site,
                    std::uintptr_t function) -> std::uintptr_t
    {
        std::array<std::uint8_t, 6> bytes {};
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
        std::memcpy(bytes.data(), reinterpret_cast<const void*>(site), bytes.size());

        std::int32_t displacement = 0;
        std::uintptr_t target = 0;
        if (bytes.at(0) == 0xE8) { // call rel32: the engine's, or SKSE's 5-byte branch.
            std::memcpy(&displacement, &bytes.at(1), sizeof(displacement));
            target = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(site) + 5 + displacement);
        } else if (bytes.at(0) == 0xFF && bytes.at(1) == 0x15) { // call [rip+disp32]: SKSE's 6-byte branch.
            std::memcpy(&displacement, &bytes.at(2), sizeof(displacement));
            const auto slot = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(site) + 6 + displacement);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
            std::memcpy(&target, reinterpret_cast<const void*>(slot), sizeof(target));
        }

        if (target == 0U || target == function) {
            return target;
        }

        const auto code = REL::Module::get().segment(REL::Segment::textx);
        const bool isInGameCode = target >= code.address() && target < code.address() + code.size();
        return isInGameCode ? 0 : target;
    }

    /// @brief The functions the grass cache loader calls now, and whether a plugin redirected either call.
    struct GrassCalls {
        std::uintptr_t getOrCreateGrassType = 0;
        std::uintptr_t addGrassGroup = 0;
        bool isRedirected = false;
    };

    auto grassCalls() -> GrassCalls
    {
        // GetOrCreateGrassType (1.7.99 0x140209C60) and the shape's group load (0x140FE2880), as the grass cache loader
        // (0x140207980) calls them.
        const auto getOrCreateGrassType = REL::RelocationID(15214, 15383).address();
        const auto addGrassGroup = REL::RelocationID(74594, 76322).address();
        const auto loader = REL::RelocationID(15205, 15373).address();

        // The loader's two call sites: one pair of offsets on SE, others on AE 1.6 and 1.7.
        std::ptrdiff_t typeCallOffset = 0x62B;
        std::ptrdiff_t groupCallOffset = 0x806;
        if (REL::Module::IsAE()) {
            const bool isAE17 = REL::Module::get().version().minor() == 7;
            typeCallOffset = isAE17 ? 0x590 : 0x597;
            groupCallOffset = isAE17 ? 0x76F : 0x75D;
        }

        const auto typeTarget = callTarget(loader + typeCallOffset, getOrCreateGrassType);
        const auto groupTarget = callTarget(loader + groupCallOffset, addGrassGroup);
        return {
            .getOrCreateGrassType = typeTarget != 0U ? typeTarget : getOrCreateGrassType,
            .addGrassGroup = groupTarget != 0U ? groupTarget : addGrassGroup,
            .isRedirected = (typeTarget != 0 && typeTarget != getOrCreateGrassType)
                || (groupTarget != 0 && groupTarget != addGrassGroup),
        };
    }

    /// @brief Writes a group's fade-in alpha to its shape's shader property as the engine's fade-in step does (1.7.99
    /// 0x1402CB46C): the alphas sized to cover the index first, then the group's set.
    void showFadeAlpha(RE::BSMultiStreamInstanceTriShape& shape,
                       std::uint32_t index,
                       float alpha)
    {
        // BSGrassShaderProperty's sizing of its alphas, which adds alphas of 1 up to the count (1.7.99 0x14151D990).
        static const REL::Relocation<void (*)(RE::BSShaderProperty*, std::uint32_t)> size {
            REL::RelocationID(99913, 106556)};
        auto* const property = shape.GetGeometryRuntimeData().shaderProperty.get();
        if (property == nullptr) {
            return;
        }

        size(property, index + 1);
        // BSGrassShaderProperty::fadeAlphas.
        auto& alphas = REL::RelocateMember<RE::BSTArray<float>>(property, 0x160);
        if (index < alphas.size()) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
            alphas[index] = alpha;
        }
    }

    /// @brief BGSGrassManager's attach of the queued shapes and groups, which the main loop runs once a frame (1.7.99
    /// 0x140208B00).
    void attachPendingGrassShapes(RE::BGSGrassManager& manager)
    {
        static const REL::Relocation<void (*)(RE::BGSGrassManager*)> attach {REL::RelocationID(15209, 15377)};
        attach(&manager);
    }

    /// @brief Grass data on the game heap, built by the engine's constructor (1.7.99 0x14020A990), so the engine's
    /// removal can free it.
    auto createCellGrassData() -> RE::CellGrassData*
    {
        static const REL::Relocation<RE::CellGrassData* (*)(RE::CellGrassData*)> construct {
            REL::RelocationID(15224, 15387)};
        auto* const memory = RE::malloc<RE::CellGrassData>();
        return (memory != nullptr) ? construct(memory) : nullptr;
    }

    /// @brief ExtraCellGrassData::grassHandles of a cell, the extra data added when asked (1.7.99 0x140173540).
    auto cellGrassHandles(RE::TESObjectCELL& cell,
                          bool shouldCreate) -> RE::BSTArray<RE::CellGrassData*>*
    {
        using Fn = RE::BSTArray<RE::CellGrassData*>* (*)(RE::ExtraDataList*, bool);
        static const REL::Relocation<Fn> handles {REL::RelocationID(11930, 12069)};
        return handles(&cell.extraList, shouldCreate);
    }

    /// @brief TES::GetCell (1.7.99 0x1401A3A00): the grid's cell, else the worldspace's cell, loaded or not. Loads
    /// nothing.
    auto cellAt(RE::TES& tes,
                std::int32_t x,
                std::int32_t y) -> RE::TESObjectCELL*
    {
        using Fn = RE::TESObjectCELL* (*)(RE::TES*, std::int32_t, std::int32_t);
        static const REL::Relocation<Fn> cell {REL::RelocationID(13174, 13319)};
        return cell(&tes, x, y);
    }

    /// @brief Holds a non-reentrant spin lock for its scope; CommonLib only guards the reentrant one.
    class NonReentrantSpinLockGuard {
    public:
        explicit NonReentrantSpinLockGuard(RE::BSNonReentrantSpinLock& lock)
            : m_lock(&lock)
        {
            m_lock->Lock();
        }

        ~NonReentrantSpinLockGuard() { m_lock->Unlock(); }

        NonReentrantSpinLockGuard(const NonReentrantSpinLockGuard&) = delete;
        NonReentrantSpinLockGuard(NonReentrantSpinLockGuard&&) = delete;
        auto operator=(const NonReentrantSpinLockGuard&) -> NonReentrantSpinLockGuard& = delete;
        auto operator=(NonReentrantSpinLockGuard&&) -> NonReentrantSpinLockGuard& = delete;

    private:
        RE::BSNonReentrantSpinLock* m_lock;
    };

    /// @brief Variant model copies a runtime patcher points records at. It renumbers them on each run, and the old path
    /// serves the original mesh.
    constexpr std::string_view VARIANT_FOLDER = R"(meshes\_pgpatcher_dups\)";

    /// @brief The model a grass type is rebuilt from: its name for GetOrCreateGrassType, its normalized path, and the
    /// record when the model comes from it.
    struct RebuildModel {
        std::string name;
        std::string path;
        const RE::TESGrass* record = nullptr;
    };

    /// @brief The model a grass type shows, as the grass cache loader rebuilds cached grass; a variant path is followed
    /// to the model its record names now.
    auto rebuildModel(const RE::CellGrassData& data) -> RebuildModel
    {
        const auto* const shown = data.grassModelKey.c_str();
        auto shownPath = Paths::normalize(shown != nullptr ? shown : "");
        if (shownPath.starts_with(VARIANT_FOLDER)) {
            // A grass cache can name any form ID, so the record may be gone.
            const auto* const record = RE::TESForm::LookupByID<RE::TESGrass>(typeID(data.grassTypeKey).formID);
            const auto* const model = record != nullptr ? record->GetModel() : nullptr;
            if (model != nullptr && ((*model) != 0)) {
                return {.name = model, .path = Paths::normalize(model), .record = record};
            }
        }

        return {.name = shown != nullptr ? shown : "", .path = std::move(shownPath)};
    }

    /// @brief TES::SetWorldSpace and SetExteriorPosition write it as the grid center while no grid is loaded (1.7.99
    /// 0x1401A2853, 0x1401A329D).
    constexpr std::int32_t NO_GRID_CENTER = 0x7FFFFFFF;

    auto hasGridCenter(const RE::TES& tes) -> bool
    {
        return tes.currentGridX != NO_GRID_CENTER && tes.currentGridY != NO_GRID_CENTER;
    }

    /// @brief Whether a cell lies within `radius` cells of the grid's center, computed in 64 bits.
    auto isInGrassRadius(const RE::TES& tes,
                         std::int32_t x,
                         std::int32_t y,
                         std::int32_t radius) -> bool
    {
        const auto distance = [](std::int32_t a, std::int32_t b) -> long long {
            return std::abs(static_cast<std::int64_t>(a) - static_cast<std::int64_t>(b));
        };
        return hasGridCenter(tes) && distance(x, tes.currentGridX) <= radius && distance(y, tes.currentGridY) <= radius;
    }

    /// @brief iGrassCellRadius:Grass, the radius TES::UpdateGrid gives grass. The grass manager copied it when it was
    /// built (1.7.99 0x1421A3E50), so a later change shows here but not in the engine.
    auto grassCellRadius() -> std::int32_t
    {
        auto* const settings = RE::INISettingCollection::GetSingleton();
        const auto* const setting = settings != nullptr ? settings->GetSetting("iGrassCellRadius:Grass") : nullptr;
        return (setting != nullptr) ? std::max(setting->GetInteger(), 0) : 0;
    }

    /// @brief bEnableGrassFade:Grass, which the engine's grass fade-in step tests first.
    auto isGrassFadeOn() -> bool
    {
        auto* const settings = RE::INISettingCollection::GetSingleton();
        const auto* const setting = settings != nullptr ? settings->GetSetting("bEnableGrassFade:Grass") : nullptr;
        return setting != nullptr && setting->GetBool();
    }

    /// @brief The cells that hold grass data, each once: the grid's, and the loaded cells within the grass radius of
    /// its center, which TES::UpdateGrid gives grass too.
    auto grassCells(RE::TES& tes) -> std::vector<RE::TESObjectCELL*>
    {
        std::vector<RE::TESObjectCELL*> cells;
        std::unordered_set<const RE::TESObjectCELL*> seen;
        const auto add = [&cells, &seen](RE::TESObjectCELL* cell) -> void {
            if (cell && cell->extraList.GetByType<RE::ExtraCellGrassData>() && seen.insert(cell).second) {
                cells.push_back(cell);
            }
        };

        if (const auto* const grid = tes.gridCells) {
            for (std::uint32_t x = 0; x < grid->length; x++) {
                for (std::uint32_t y = 0; y < grid->length; y++) {
                    add(grid->GetCell(x, y));
                }
            }
        }

        if (!hasGridCenter(tes)) {
            return cells;
        }

        // Exterior cell coordinates stay far from the type's limits, so these sums cannot overflow.
        const auto radius = grassCellRadius();
        for (auto x = tes.currentGridX - radius; x <= tes.currentGridX + radius; x++) {
            for (auto y = tes.currentGridY - radius; y <= tes.currentGridY + radius; y++) {
                add(cellAt(tes, x, y));
            }
        }

        return cells;
    }

    /// @brief Whether a loader thread is creating the cell's grass, or is due to. The creation holds the cell's grass
    /// lock throughout, so nothing of the cell's grass may be touched meanwhile.
    auto hasGrassTask(RE::TESObjectCELL& cell) -> bool
    {
        const RE::BSSpinLockGuard guard(cell.grassTaskLock);
        const auto* const extra = cell.extraList.GetByType<RE::ExtraCellGrassData>();
        return extra != nullptr && extra->addGrassTask != nullptr;
    }

    /// @brief Whether the cell's grass is still what release() left: no creation under way, and exactly the kept grass
    /// data, in order.
    auto isAsLeft(RE::TESObjectCELL& cell,
                  const std::vector<GrassReload::Pending::Kept>& kept) -> bool
    {
        if (hasGrassTask(cell)) {
            return false;
        }

        // The engine's removal of the cell's grass takes the extra data away (1.7.99 0x140173630).
        const RE::BSSpinLockGuard guard(cell.grassCreateLock);
        const auto* const extra = cell.extraList.GetByType<RE::ExtraCellGrassData>();
        if (extra == nullptr) {
            return false;
        }

        const std::size_t count = extra->grassHandles.size();
        if (count != kept.size()) {
            return false;
        }

        for (std::uint32_t i = 0; i < count; i++) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
            const auto* const data = extra->grassHandles[i];
            const auto& expected = kept.at(i);
            if (data != expected.data) {
                return false;
            }
            if (data != nullptr && (data->grassTypeKey != expected.key || data->triShape.get() != expected.shape)) {
                return false;
            }
        }

        return true;
    }

    /// @brief Whether a type of the cell's grass is rebuilt from one of `paths`.
    auto hasChangedType(RE::TESObjectCELL& cell,
                        const std::unordered_set<std::string>& paths) -> bool
    {
        const RE::BSSpinLockGuard guard(cell.grassCreateLock);
        const auto* const extra = cell.extraList.GetByType<RE::ExtraCellGrassData>();
        if (extra == nullptr) {
            return false;
        }

        return std::ranges::any_of(extra->grassHandles, [&paths](const auto* data) -> bool {
            return data != nullptr && paths.contains(rebuildModel(*data).path);
        });
    }

    /// @brief The keys of the types the cells' grass data show. A cell whose grass a loader thread creates is skipped,
    /// as the creation holds its grass lock throughout.
    auto heldTypeKeys(const std::vector<RE::TESObjectCELL*>& cells) -> std::unordered_set<std::uint64_t>
    {
        std::unordered_set<std::uint64_t> keys;
        for (auto* const cell : cells) {
            if (hasGrassTask(*cell)) {
                continue;
            }

            const RE::BSSpinLockGuard guard(cell->grassCreateLock);
            const auto* const extra = cell->extraList.GetByType<RE::ExtraCellGrassData>();
            if (extra == nullptr) {
                continue;
            }

            for (const auto* const data : extra->grassHandles) {
                if (data != nullptr) {
                    keys.insert(data->grassTypeKey);
                }
            }
        }

        return keys;
    }

    /// @brief The models of the types none of `heldKeys` names, each once. With no grass data to name a type's model,
    /// it is the model its record names now when the type's model entry is that file's; a type showing another model is
    /// left out.
    auto unheldModels(RE::BGSGrassManager& manager,
                      const std::unordered_set<std::uint64_t>& heldKeys) -> std::vector<RebuildModel>
    {
        struct Unheld {
            RE::FormID formID = 0;
            RE::BSResource::ID model; // The ID of the type's model entry.
        };

        std::vector<Unheld> unheld;
        {
            // A type holds its model's entry until it is freed, which takes the write lock.
            const RE::BSReadLockGuard typeGuard(manager.grassTypeLock);
            for (const auto& [id, type] : manager.grassTypeMap) {
                if (type == nullptr || !type->typeModelHandle || heldKeys.contains(std::bit_cast<std::uint64_t>(id))) {
                    continue;
                }

                unheld.push_back({.formID = id.formID, .model = type->typeModelHandle->name});
            }
        }

        std::vector<RebuildModel> models;
        std::unordered_set<std::string> seen;
        for (const auto& type : unheld) {
            const auto* const record = RE::TESForm::LookupByID<RE::TESGrass>(type.formID);
            const auto* const name = record != nullptr ? record->GetModel() : nullptr;
            if (name == nullptr || *name == 0) {
                continue;
            }

            auto path = Paths::normalize(name);
            if (seen.contains(path)) {
                continue;
            }

            // GetOrCreateGrassType keys a model's entry by its file name and extension, and a directory of the grass
            // manager's own in place of the file's (1.7.99 0x140209C60), so the name is all that can be compared.
            RE::BSResource::ID recordModel;
            recordModel.GenerateFromPath(path.c_str());
            if (recordModel.file != type.model.file || !std::ranges::equal(recordModel.ext, type.model.ext)) {
                continue;
            }

            seen.insert(path);
            const bool isVariant = path.starts_with(VARIANT_FOLDER);
            models.push_back({.name = name, .path = std::move(path), .record = isVariant ? record : nullptr});
        }

        return models;
    }

    /// @brief How many of the models are among the normalized `paths`.
    auto countChanged(const std::vector<RebuildModel>& models,
                      const std::unordered_set<std::string>& paths) -> std::size_t
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            models, [&paths](const RebuildModel& model) -> bool { return paths.contains(model.path); }));
    }

    /// @brief Copies the groups of a cell's grass data in the order of its group indices, which its fade-in alphas
    /// follow. False when a group has no instance data in memory.
    auto copyGroups(const RE::CellGrassData& data,
                    RE::BSMultiStreamInstanceTriShape& shape,
                    std::vector<GrassReload::Pending::Group>& groups) -> bool
    {
        const auto& instanceGroups = shape.GetMultiStreamTrishapeRuntimeData().instanceGroups;
        for (std::uint32_t i = 0; i < data.instanceGroupIndicies.size(); i++) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
            const auto index = data.instanceGroupIndicies[i];
            if (index >= instanceGroups.size()) {
                continue;
            }

            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
            const auto* const group = instanceGroups[index];
            if (group == nullptr) {
                continue;
            }

            // The instances are packed shorts. The engine writes only the size's low 32 bits into an uncleared block
            // (1.7.99 0x14100D490), so CommonLib's 8-byte field is truncated.
            const auto* const buffer = group->vertexBuffer;
            const auto byteWidth = buffer != nullptr ? static_cast<std::uint32_t>(buffer->byteWidth) : 0U;
            if (byteWidth == 0U || buffer->m_data == nullptr || group->instanceCount == 0U
                || ((byteWidth % group->instanceCount) != 0U)) {
                return false;
            }

            const auto bytesPerInstance = byteWidth / group->instanceCount;
            if (bytesPerInstance == 0U || ((bytesPerInstance % 2) != 0U)) {
                return false;
            }

            GrassReload::Pending::Group copy;
            copy.header = {
                .center = group->center,
                .size = group->size,
                .triCount = group->triCount,
                .groupInstanceCount = group->instanceCount,
                .numShortsPerInstance = static_cast<std::uint32_t>(bytesPerInstance / 2),
            };
            const std::span instances(static_cast<const std::byte*>(buffer->m_data), byteWidth);
            copy.instances.assign(instances.begin(), instances.end());
            if (i < data.instanceGroupFadeAlphas.size()) {
                // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
                copy.fadeAlpha = data.instanceGroupFadeAlphas[i];
            }
            groups.push_back(std::move(copy));
        }

        return true;
    }

    /// @brief Copies the cell's changed types into `copy` and its other grass data into `copy.kept`, in list order. The
    /// changed grass data go to `changedData`, their old shapes to `changedTypes`. False when a changed type cannot be
    /// copied whole.
    auto copyCell(RE::TESObjectCELL& cell,
                  const std::unordered_set<std::string>& paths,
                  GrassReload::Pending::Cell& copy,
                  std::vector<RE::CellGrassData*>& changedData,
                  std::unordered_map<std::uint64_t,
                                     GrassReload::Pending::ChangedType>& changedTypes) -> bool
    {
        const auto* const coordinates = cell.GetCoordinates();
        if (coordinates == nullptr) {
            return false;
        }

        copy.cell = &cell;
        copy.x = coordinates->cellX;
        copy.y = coordinates->cellY;

        const RE::BSSpinLockGuard guard(cell.grassCreateLock);
        const auto* const extra = cell.extraList.GetByType<RE::ExtraCellGrassData>();
        if (extra == nullptr) {
            return false;
        }

        for (auto* const data : extra->grassHandles) {
            auto model = data != nullptr ? rebuildModel(*data) : RebuildModel();
            if (data == nullptr || !paths.contains(model.path)) {
                copy.kept.push_back({
                    .data = data,
                    .key = data != nullptr ? data->grassTypeKey : 0,
                    .shape = data != nullptr ? data->triShape.get() : nullptr,
                });
                continue;
            }

            changedData.push_back(data);

            // Grass data without a shape holds no group: it is taken down, and nothing is rebuilt for it.
            auto* const shape = data->triShape.get();
            if (shape == nullptr) {
                continue;
            }

            auto* const property = shape->GetGeometryRuntimeData().shaderProperty.get();
            if (property == nullptr) {
                return false;
            }

            GrassReload::Pending::Type type {
                .key = data->grassTypeKey,
                .modelName = std::move(model.name),
                // BSGrassShaderProperty::wavePeriod.
                .wavePeriod = REL::RelocateMember<float>(property, 0x184),
                .hasVertexLighting = property->flags.all(RE::BSShaderProperty::EShaderPropertyFlag::kVertexLighting),
                .hasUniformScaling = property->flags.all(RE::BSShaderProperty::EShaderPropertyFlag::kUniformScale),
                .shouldFitSlope = property->flags.all(RE::BSShaderProperty::EShaderPropertyFlag::kFitSlope),
            };
            if (!copyGroups(*data, *shape, type.groups)) {
                return false;
            }

            changedTypes.try_emplace(type.key,
                                     GrassReload::Pending::ChangedType {
                                         .shape = RE::NiPointer<RE::BSMultiStreamInstanceTriShape>(shape),
                                         .rendererData = shape->GetGeometryRuntimeData().rendererData,
                                     });
            copy.types.push_back(std::move(type));
        }

        return true;
    }

    /// @brief Takes a grass data out of a cell's list, keeping the order of the others.
    void eraseGrassData(RE::BSTArray<RE::CellGrassData*>& handles,
                        const RE::CellGrassData& data)
    {
        for (std::uint32_t i = 0; i < handles.size(); i++) {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
            if (handles[i] == &data) {
                handles.erase(std::next(handles.begin(), static_cast<std::ptrdiff_t>(i)));
                return;
            }
        }
    }

    /// @brief Frees a grass type whose shape has no group left, as the engine's removal does (1.7.99 0x14020874B to
    /// 0x140208874). The grass data being taken down still holds the shape.
    void freeGrassType(RE::BGSGrassManager& manager,
                       std::uint64_t key,
                       RE::GrassType& type,
                       RE::BSMultiStreamInstanceTriShape& shape)
    {
        {
            const NonReentrantSpinLockGuard guard(manager.grassShapeLock);
            if (manager.grassNode) {
                manager.grassNode->DetachChild2(&shape);
            }

            // The attach queue holds a reference for each entry.
            auto& queued = manager.grassShapes;
            for (std::uint32_t i = 0; i < queued.size();) {
                // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
                if (queued[i] != &shape) {
                    i++;
                    continue;
                }

                shape.DecRefCount();
                queued.erase(std::next(queued.begin(), static_cast<std::ptrdiff_t>(i)));
            }
        }

        // Drops the attaches the loader threads queued for the shape (1.7.99 0x140FE3B00).
        static const REL::Relocation<void (*)(RE::BSMultiStreamInstanceTriShape*)> removeQueuedGroups {
            REL::RelocationID(74604, 76336)};
        removeQueuedGroups(&shape);

        // CommonLib's erase takes the engine's steps, and the map hashes keys with CommonLib's CRC (1.7.99
        // 0x140CE2390).
        manager.grassTypeMap.erase(typeID(key));
        Engine::releaseModelHandle(type.typeModelHandle.get());
        RE::free(&type);
    }

    /// @brief Takes down one grass data as the engine's removal of a cell's grass does (1.7.99 0x140208690 to
    /// 0x1402088AA): its groups removed from the type's shape, the type freed once its shape is empty, then the grass
    /// data destroyed. The engine upgrades its type lock to a write lock before the erase; a write lock throughout
    /// excludes the same threads, and the nested locks keep the engine's order.
    void removeCellGrassData(RE::BGSGrassManager& manager,
                             RE::CellGrassData& data)
    {
        const RE::BSWriteLockGuard typeGuard(manager.grassTypeLock);
        const auto key = data.grassTypeKey;
        RE::GrassType* type = nullptr;
        if (const auto found = manager.grassTypeMap.find(typeID(key)); found != manager.grassTypeMap.end()) {
            type = found->second;
        }

        auto* const shape = type != nullptr ? type->typeShape : nullptr;
        if (shape != nullptr) {
            for (const auto index : data.instanceGroupIndicies) {
                shape->RemoveGroup(index);
            }

            if (shape->GetMultiStreamTrishapeRuntimeData().activeGroupCount == 0U) {
                freeGrassType(manager, key, *type, *shape);
            }
        }

        // Drops the attaches queued for the grass data's groups (1.7.99 0x140FE3C30), then destroys it (0x1402B7730).
        static const REL::Relocation<void (*)(RE::BSTArray<std::uint32_t>*)> removeQueuedGroups {
            REL::RelocationID(74605, 76337)};
        static const REL::Relocation<void (*)(RE::CellGrassData*)> destroy {REL::RelocationID(18436, 18865)};
        removeQueuedGroups(&data.instanceGroupIndicies);
        destroy(&data);
        RE::free(&data);
    }

    /// @brief Takes down the grass data of a cell's changed types under the cell's grass lock, each out of the list
    /// first. The cell keeps its list and other grass data.
    void removeChangedData(RE::BGSGrassManager& manager,
                           RE::TESObjectCELL& cell,
                           const std::vector<RE::CellGrassData*>& changedData)
    {
        const RE::BSSpinLockGuard guard(cell.grassCreateLock);
        auto* const handles = cellGrassHandles(cell, false);
        for (auto* const data : changedData) {
            if (handles != nullptr) {
                eraseGrassData(*handles, *data);
            }
            removeCellGrassData(manager, *data);
        }
    }

    /// @brief Rebuilds a cell's changed types from its copy as the grass cache loader does, under the cell's grass
    /// lock, through the functions it calls now (`calls`). Each type's shape goes to `changedShapes`.
    auto restoreCell(RE::BGSGrassManager& manager,
                     const GrassCalls& calls,
                     const GrassReload::Pending::Cell& copy,
                     std::unordered_map<std::uint64_t,
                                        RE::BSMultiStreamInstanceTriShape*>& changedShapes) -> bool
    {
        // GetOrCreateGrassType finds the param's type in its block, or loads the model on this thread and builds the
        // type's shape, queued for attaching. The group load creates a group's buffer and returns its index.
        using GetOrCreateGrassTypeFn = RE::BSMultiStreamInstanceTriShape* (*)(RE::BGSGrassManager*,
                                                                              const RE::GrassParam*,
                                                                              std::int32_t,
                                                                              std::int32_t,
                                                                              std::uint64_t&,
                                                                              RE::BSFixedString&);
        using AddGrassGroupFn = std::uint32_t (*)(
            RE::BSMultiStreamInstanceTriShape*, const RE::BSMultiStreamInstanceTriShape::GroupHeader*, const void*);
        using FindCellGrassDataFn = RE::CellGrassData* (*)(RE::TESObjectCELL*, RE::BSMultiStreamInstanceTriShape*);
        const REL::Relocation<GetOrCreateGrassTypeFn> getOrCreateGrassType {calls.getOrCreateGrassType};
        const REL::Relocation<AddGrassGroupFn> addGrassGroup {calls.addGrassGroup};
        // The cell's grass data for a shape, which the grass loaders look for before creating one (1.7.99 0x1402CB680).
        static const REL::Relocation<FindCellGrassDataFn> findCellGrassData {REL::RelocationID(18696, 19182)};

        auto& cell = *copy.cell;
        const RE::BSSpinLockGuard guard(cell.grassCreateLock);
        auto* const handles = cellGrassHandles(cell, true);
        if (handles == nullptr) {
            return false;
        }

        // The engine's fade-in step writes each group's alpha to its shape's property every frame while fading (1.7.99
        // 0x1402CB300), and a rebuilt shape has none yet: each group gets its copied alpha now. Running the step itself
        // would also raise the alphas of the cell's other types.
        const bool isFadeShown = cell.IsAttached() && isGrassFadeOn();
        for (const auto& type : copy.types) {
            const RE::GrassParam param {
                .modelName = type.modelName.c_str(),
                .grassFormID = typeID(type.key).formID,
                .wavePeriod = type.wavePeriod,
                .hasVertexLighting = type.hasVertexLighting,
                .hasUniformScaling = type.hasUniformScaling,
                .fitsToSlope = type.shouldFitSlope,
            };
            std::uint64_t key = 0;
            RE::BSFixedString modelKey; // NOLINT(misc-const-correctness): the engine writes it.
            auto* const shape = getOrCreateGrassType(
                &manager, &param, copy.x / CELLS_PER_GRASS_BLOCK, copy.y / CELLS_PER_GRASS_BLOCK, key, modelKey);
            if (shape == nullptr) {
                Logger::warn("Grass reload could not build grass type {:016X} ({}) of cell ({}, {})",
                             type.key,
                             type.modelName,
                             copy.x,
                             copy.y);
                continue;
            }

            changedShapes.try_emplace(key, shape);

            auto* data = findCellGrassData(&cell, shape);
            if (data == nullptr) {
                data = createCellGrassData();
                if (data == nullptr) {
                    continue;
                }

                data->grassTypeKey = key;
                data->grassModelKey = modelKey;
                data->triShape.reset(shape);
                handles->push_back(data); // At the end; nothing in the engine reads the list's order.
            }

            // The cell holds alphas for its first groups in a shape, those whose fade started, so an alpha is added
            // only while every group before it has one.
            bool isFadeAligned = data->instanceGroupFadeAlphas.size() == data->instanceGroupIndicies.size();
            for (const auto& group : type.groups) {
                const auto index = addGrassGroup(shape, &group.header, group.instances.data());
                data->instanceGroupIndicies.push_back(index);
                if (!isFadeAligned || !group.fadeAlpha) {
                    isFadeAligned = false;
                    continue;
                }

                data->instanceGroupFadeAlphas.push_back(*group.fadeAlpha);
                if (isFadeShown) {
                    showFadeAlpha(*shape, index, *group.fadeAlpha);
                }
            }
        }

        return true;
    }

}

auto GrassReload::shownModels() -> std::vector<GrassReload::Shown>
{
    std::vector<Shown> models;
    auto* const tes = RE::TES::GetSingleton();
    if (tes == nullptr) {
        return models;
    }

    std::unordered_set<std::string> seen;
    std::unordered_set<std::uint64_t> heldKeys;
    for (auto* const cell : grassCells(*tes)) {
        if (hasGrassTask(*cell)) {
            continue; // Skipped rather than waited for.
        }

        const RE::BSSpinLockGuard guard(cell->grassCreateLock);
        const auto* const extra = cell->extraList.GetByType<RE::ExtraCellGrassData>();
        if (extra == nullptr) {
            continue;
        }

        for (const auto* const data : extra->grassHandles) {
            if (data == nullptr) {
                continue;
            }

            heldKeys.insert(data->grassTypeKey);
            auto model = rebuildModel(*data);
            if (!model.path.empty() && seen.insert(model.path).second) {
                models.push_back({.path = std::move(model.path), .record = model.record});
            }
        }
    }

    // The types a plugin keeps on cells of its own. Those of a cell skipped above are among them, and show the model.
    if (auto* const manager = RE::BGSGrassManager::GetSingleton()) {
        for (auto& model : unheldModels(*manager, heldKeys)) {
            if (seen.insert(model.path).second) {
                models.push_back({.path = std::move(model.path), .record = model.record});
            }
        }
    }

    return models;
}

auto GrassReload::release(const std::unordered_set<std::string>& paths,
                          Pending& pending) -> GrassReload::Status
{
    pending = Pending();
    auto* const manager = RE::BGSGrassManager::GetSingleton();
    auto* const tes = RE::TES::GetSingleton();
    if (paths.empty() || manager == nullptr || tes == nullptr || !manager->enableGrass) {
        return Status::NOTHING_TO_DO;
    }

    // A loader thread creating a cell's grass builds types and writes the cell's grass data meanwhile.
    const auto cells = grassCells(*tes);
    if (std::ranges::any_of(cells, [](RE::TESObjectCELL* cell) -> bool { return hasGrassTask(*cell); })) {
        Logger::debug("Grass reload waits for a cell's grass to be created");
        return Status::BUSY;
    }

    std::vector<RE::TESObjectCELL*> affectedCells;
    for (auto* const cell : cells) {
        if (hasChangedType(*cell, paths)) {
            affectedCells.push_back(cell);
        }
    }

    // A changed type no cell of the world holds is on a plugin's own cells: only the grid's disable and enable reach
    // its grass.
    const auto changedUnheld = countChanged(unheldModels(*manager, heldTypeKeys(cells)), paths);
    if (affectedCells.empty() && changedUnheld == 0U) {
        return Status::NOTHING_TO_DO;
    }

    // The grass loader reads copies of the grass meshes' streams taken at startup (1.7.99 0x140208CC0): taken again,
    // they serve a stream registered since or a file changed since.
    static const REL::Relocation<void (*)(RE::BGSGrassManager*)> copyGrassStreams {
        REL::RelocationID(15211, 15380)};
    copyGrassStreams(manager);

    // Finished creations' groups wait for the main loop's attach; attaching now puts them in the copies.
    attachPendingGrassShapes(*manager);

    Pending copy;
    copy.m_worldSpace = tes->GetRuntimeData2().worldSpace;
    std::vector<std::vector<RE::CellGrassData*>> changedData;
    for (auto* const cell : affectedCells) {
        auto& cellCopy = copy.m_cells.emplace_back();
        if (!copyCell(*cell, paths, cellCopy, changedData.emplace_back(), copy.m_changedTypes)) {
            // Its instances live on the GPU only: the cell's grass goes as the engine removes it, and restore() has
            // the engine create it again, as when the cell comes into the grass radius.
            copy.m_cells.pop_back();
            changedData.pop_back();
            copy.m_recreated.push_back(cell);
        }
    }

    // A type is freed, and its model released, with its last grass data.
    for (std::size_t i = 0; i < copy.m_cells.size(); i++) {
        const auto& cellCopy = copy.m_cells.at(i);
        removeChangedData(*manager, *cellCopy.cell, changedData.at(i));
        Logger::debug("Grass reload took down {} grass types of cell ({}, {}) and left {}",
                      changedData.at(i).size(),
                      cellCopy.x,
                      cellCopy.y,
                      cellCopy.kept.size());
    }

    for (auto* const cell : copy.m_recreated) {
        manager->RemoveCellGrass(cell);
        Logger::debug("Grass reload took down all grass of cell {:08X}, whose instances are not in memory",
                      cell->GetFormID());
    }

    if (changedUnheld != 0U) {
        // TES's grass grid disable (1.7.99 0x1401A47E0), which the player's cell change runs before the enable: the
        // engine takes down all grass of the cells in the grass radius, and a plugin keeping grass on its own cells
        // follows it (No Grass In Objects NG takes them down, and keeps the grid from filling until the enable). Where
        // the engine's own disable runs, the cells copied above lose the rest of their grass, and restore() leaves
        // them to the enable.
        static const REL::Relocation<void (*)(RE::TES*)> disableGrassGrid {REL::RelocationID(13191, 13336)};
        disableGrassGrid(tes);
        copy.m_hasEmptiedGrid = true;
        Logger::debug("Grass reload emptied the grass grid for {} changed models no cell of the world holds",
                      changedUnheld);
        if (const auto left = countChanged(unheldModels(*manager, heldTypeKeys(cells)), paths); left != 0U) {
            Logger::debug("{} changed grass models stay, grass the grid's disable did not take down holds them", left);
        }
    }

    // A changed type still in the map has groups in a cell the reload does not see, and keeps its model.
    {
        const RE::BSReadLockGuard typeGuard(manager->grassTypeLock);
        for (const auto& changed : copy.m_changedTypes) {
            if (manager->grassTypeMap.contains(typeID(changed.first))) {
                Logger::debug("Grass type {:016X} stays, another cell still shows it", changed.first);
            }
        }
    }

    pending = std::move(copy);
    return Status::RELEASED;
}

auto GrassReload::restore(Pending& pending) -> GrassReload::Result
{
    Result result;
    if (pending.isEmpty()) {
        pending = Pending();
        return result;
    }

    auto* const manager = RE::BGSGrassManager::GetSingleton();
    auto* const tes = RE::TES::GetSingleton();
    if (manager == nullptr || tes == nullptr) {
        Logger::warn("Grass reload could not restore the grass of {} cells", pending.m_cells.size());
        pending = Pending();
        return result;
    }

    // A frame later the world may have moved on: a load, an interior (whose entry takes the exterior grass down while
    // buffered cells keep the worldspace), no grid, or grass switched off (ToggleGrass takes all grass down).
    // An emptied grid is filled by the engine's own enable then, which the cell change and ToggleGrass run.
    if (tes->GetRuntimeData2().worldSpace != pending.m_worldSpace || tes->interiorCell != nullptr
        || !hasGridCenter(*tes) || !manager->enableGrass) {
        Logger::debug("Grass reload puts back no grass, the player left the area since it was taken down");
        pending = Pending();
        return result;
    }

    const auto calls = grassCalls();
    const auto radius = grassCellRadius();
    std::unordered_map<std::uint64_t, RE::BSMultiStreamInstanceTriShape*> changedShapes;
    for (const auto& cellCopy : pending.m_cells) {
        // The engine recreates the grass of a cell that leaves the radius and comes back, so grass put back there would
        // linger or double. Looking the cell up again catches one the engine deleted.
        if (!isInGrassRadius(*tes, cellCopy.x, cellCopy.y, radius)
            || cellAt(*tes, cellCopy.x, cellCopy.y) != cellCopy.cell || !isAsLeft(*cellCopy.cell, cellCopy.kept)) {
            Logger::debug("Grass reload leaves cell ({}, {}) to the engine, which moved on since its grass was taken "
                          "down",
                          cellCopy.x,
                          cellCopy.y);
            continue;
        }

        if (restoreCell(*manager, calls, cellCopy, changedShapes)) {
            result.cells++;
        }
    }

    // The engine's own creation, on a loader thread (AddCellGrassTask, 1.7.99 0x14019EDB0): from the grass cache, or
    // generated, with the types it builds from the new models. It shows a frame or two later.
    for (auto* const cell : pending.m_recreated) {
        const auto* const coordinates = cell->GetCoordinates();
        if (coordinates == nullptr || !isInGrassRadius(*tes, coordinates->cellX, coordinates->cellY, radius)
            || cellAt(*tes, coordinates->cellX, coordinates->cellY) != cell) {
            continue;
        }
        RE::AddCellGrassTask::CreateGrassLoadTaskForCell(cell);
        result.recreatedCells++;
    }

    if (pending.m_hasEmptiedGrid) {
        // TES's grass grid enable (1.7.99 0x1401A46C0): the engine queues the creation of the grass of each cell in the
        // grass radius that has none (AddCellGrassTask), and a plugin that took its own cells' grass down loads it
        // again, each from the new models. It shows a few frames later.
        static const REL::Relocation<void (*)(RE::TES*)> enableGrassGrid {REL::RelocationID(13190, 13335)};
        enableGrassGrid(tes);
        result.didRefillGrid = true;
    }

    attachPendingGrassShapes(*manager); // So the next frame shows them.

    // A type rebuilt from the old model shares the geometry the held old shape keeps at its address.
    for (const auto& [key, changed] : pending.m_changedTypes) {
        const auto found = changedShapes.find(key);
        if (found == changedShapes.end()) {
            Logger::debug("Grass reload built no shape for changed grass type {:016X}", key);
            continue;
        }

        auto* const shape = found->second;
        const bool isStale
            = shape == changed.shape.get() || shape->GetGeometryRuntimeData().rendererData == changed.rendererData;
        if (isStale) {
            result.staleTypes++;
            Logger::debug("Grass type {:016X} kept its old mesh, something still holds its model", key);
        } else {
            result.rebuiltTypes++;
        }
    }

    Logger::info("Grass reload restored {} cells and recreates {}: {} grass types show their new mesh, {} kept the "
                 "old one",
                 result.cells,
                 result.recreatedCells,
                 result.rebuiltTypes,
                 result.staleTypes);
    if (result.didRefillGrid) {
        Logger::info("Grass reload fills the grass grid again, for grass no cell of the world holds");
    }
    pending = Pending();
    return result;
}

auto GrassReload::isFollowedByPlugin() -> bool { return grassCalls().isRedirected; }
}
