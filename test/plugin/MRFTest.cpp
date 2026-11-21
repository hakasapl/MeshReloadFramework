// In-game test plugin for MeshReloadFramework, not shipped: reads commands from a file, runs them on the main thread
// and appends what they return to another file, next to SKSE's logs in MRFTest\. test/README.md describes the
// commands and the PowerShell runner that drives them.
// NOLINTBEGIN
#include "PCH.h"

#include "MeshReloadFramework.h"

#include <d3d11.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

std::filesystem::path s_folder; // SKSE's log folder + MRFTest, set at load.

const std::filesystem::path& folder() { return s_folder; }

std::mutex s_outMutex;

void out(const std::string& line)
{
    const std::scoped_lock lock(s_outMutex);
    std::ofstream file(folder() / "results.txt", std::ios::app);
    file << line << '\n';
}

// ---------------------------------------------------------------------------------------------------------- streams

using RegisterPathFn = bool (*)(const char*, RE::BSTSmartPointer<RE::BSResource::Stream>&);
using ResolvePathFn
    = std::uint32_t (*)(const char*, RE::BSTSmartPointer<RE::BSResource::Stream>&, bool, RE::BSResource::Location*);

bool resolve(const std::string& path, RE::BSTSmartPointer<RE::BSResource::Stream>& stream)
{
    static const REL::Relocation<ResolvePathFn> fn {REL::RelocationID(68484, 69839)};
    return fn(path.c_str(), stream, false, nullptr) == 0 && stream;
}

bool readAll(const std::string& path, std::vector<std::byte>& bytes)
{
    RE::BSTSmartPointer<RE::BSResource::Stream> stream;
    if (!resolve(path, stream) || stream->DoOpen() != RE::BSResource::ErrorCode::kNone) {
        return false;
    }
    bytes.resize(stream->totalSize);
    std::uint64_t total = 0;
    while (total < bytes.size()) {
        std::uint64_t read = 0;
        if (stream->DoRead(bytes.data() + total, bytes.size() - total, read) != RE::BSResource::ErrorCode::kNone
            || read == 0) {
            break;
        }
        total += read;
    }
    stream->DoClose();
    return total == bytes.size();
}

class MemoryStream final : public RE::BSResource::Stream {
public:
    MemoryStream(std::string path, std::shared_ptr<const std::vector<std::byte>> bytes)
        : m_path(std::move(path))
        , m_bytes(std::move(bytes))
    {
        totalSize = static_cast<std::uint32_t>(m_bytes->size());
    }

    RE::BSResource::ErrorCode DoOpen() override
    {
        m_position = 0;
        totalSize = static_cast<std::uint32_t>(m_bytes->size());
        return RE::BSResource::ErrorCode::kNone;
    }
    void DoClose() override { m_position = 0; }
    RE::BSResource::ErrorCode DoGetInfo(RE::BSResource::Info& info) override
    {
        info.modifyTime = {};
        info.createTime = {};
        info.fileSize = m_bytes->size();
        return RE::BSResource::ErrorCode::kNone;
    }
    void DoClone(RE::BSTSmartPointer<RE::BSResource::Stream>& stream) const override
    {
        stream.reset(new MemoryStream(m_path, m_bytes));
    }
    RE::BSResource::ErrorCode DoRead(void* buffer, std::uint64_t toRead, std::uint64_t& read) const override
    {
        const auto remaining = m_bytes->size() - std::min<std::uint64_t>(m_position, m_bytes->size());
        read = std::min(toRead, remaining);
        if (read != 0) {
            std::memcpy(buffer, m_bytes->data() + m_position, read);
        }
        m_position += read;
        return RE::BSResource::ErrorCode::kNone;
    }
    RE::BSResource::ErrorCode DoWrite(const void*, std::uint64_t, std::uint64_t& written) const override
    {
        written = 0;
        return RE::BSResource::ErrorCode::kUnsupported;
    }
    RE::BSResource::ErrorCode DoSeek(std::uint64_t toSeek, RE::BSResource::SeekMode mode, std::uint64_t& sought) const override
    {
        const std::uint64_t size = m_bytes->size();
        std::uint64_t target = toSeek;
        if (mode == RE::BSResource::SeekMode::kCur) {
            target = m_position + toSeek;
        } else if (mode == RE::BSResource::SeekMode::kEnd) {
            target = size + toSeek;
        }
        m_position = std::min(target, size);
        sought = m_position;
        return RE::BSResource::ErrorCode::kNone;
    }
    bool DoGetName(RE::BSFixedString& name) const override
    {
        name = m_path.c_str();
        return true;
    }

private:
    std::string m_path;
    std::shared_ptr<const std::vector<std::byte>> m_bytes;
    mutable std::uint64_t m_position = 0;
};

std::map<std::string, std::shared_ptr<const std::vector<std::byte>>> s_originals;

std::string lower(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    std::ranges::replace(text, '/', '\\');
    return text;
}

void serve(const std::string& path, const std::shared_ptr<const std::vector<std::byte>>& bytes)
{
    static const REL::Relocation<RegisterPathFn> fn {REL::RelocationID(68491, 69845)};
    RE::BSTSmartPointer<RE::BSResource::Stream> stream(new MemoryStream(path, bytes));
    std::ignore = fn(path.c_str(), stream);
}

// Serves `path` with the bytes `source` has now (the original of `source` when it is served too).
std::string serveFrom(const std::string& pathIn, const std::string& sourceIn)
{
    const auto path = lower(pathIn);
    const auto source = lower(sourceIn);
    if (!s_originals.contains(path)) {
        std::vector<std::byte> original;
        if (!readAll(path, original)) {
            return "cannot read original " + path;
        }
        s_originals.emplace(path, std::make_shared<const std::vector<std::byte>>(std::move(original)));
    }
    std::shared_ptr<const std::vector<std::byte>> bytes;
    if (const auto found = s_originals.find(source); found != s_originals.end()) {
        bytes = found->second;
    } else {
        std::vector<std::byte> read;
        if (!readAll(source, read)) {
            return "cannot read source " + source;
        }
        bytes = std::make_shared<const std::vector<std::byte>>(std::move(read));
    }
    serve(path, bytes);
    return std::format("served {} with {} ({} bytes)", path, source, bytes->size());
}

// ---------------------------------------------------------------------------------------------------------- probes

std::string name(const RE::NiAVObject* object)
{
    return object == nullptr ? "null" : std::format("{:p}'{}'", static_cast<const void*>(object), object->name.c_str());
}

std::string fingerprint(RE::NiAVObject* root)
{
    if (root == nullptr) {
        return "null";
    }
    std::size_t nodes = 0;
    std::size_t geometries = 0;
    std::vector<std::string> names;
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (auto* const node = object->AsNode()) {
            nodes++;
            auto& children = node->GetChildren();
            for (std::uint16_t i = children.capacity(); i-- > 0;) {
                if (children[i]) {
                    pending.push_back(children[i].get());
                }
            }
        } else if (object->AsGeometry() != nullptr) {
            geometries++;
            if (names.size() < 5) {
                names.emplace_back(object->name.c_str());
            }
        }
    }
    std::string text = std::format("{} nodes={} geoms={} [", name(root), nodes, geometries);
    for (const auto& entry : names) {
        text += entry + ";";
    }
    return text + "]";
}

RE::NiAVObject* loadedModel(const std::string& path)
{
    using Fn = bool (*)(const char*, RE::NiPointer<RE::NiNode>*);
    static const REL::Relocation<Fn> fn {REL::RelocationID(74042, 75784)};
    RE::NiPointer<RE::NiNode> model;
    std::ignore = fn(lower(path).c_str(), &model);
    return model.get();
}

std::uint32_t parseID(const std::string& text) { return static_cast<std::uint32_t>(std::stoul(text, nullptr, 16)); }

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

RE::BGSAutoWater* autoWater()
{
    static const REL::Relocation<RE::BGSAutoWater**> singleton {REL::RelocationID(514289, 400449)};
    return *singleton;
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

struct PoolEntry {
    RE::NiPointer<RE::NiAVObject> master;
    RE::NiPointer<RE::NiAVObject>* clones;
    PoolEntry* next;
};

std::string probePool()
{
    std::string text = "pool";
    auto* entry = REL::RelocateMember<PoolEntry*>(&RE::TES::GetSingleton()->GetRuntimeData2(), 0x148);
    for (; entry != nullptr; entry = entry->next) {
        text += "\n  " + fingerprint(entry->master.get());
        if (entry->clones != nullptr) {
            text += std::format(" clones {:p} {:p} {:p}", static_cast<void*>(entry->clones[0].get()),
                                static_cast<void*>(entry->clones[1].get()), static_cast<void*>(entry->clones[2].get()));
        }
    }
    return text;
}

std::string probeMasters()
{
    static const REL::Relocation<RE::NiNode**> manager {REL::RelocationID(524630, 411270)};
    std::string text = "master particle systems";
    auto* const dataHandler = RE::TESDataHandler::GetSingleton();
    if (*manager == nullptr || dataHandler == nullptr) {
        return text + " none";
    }
    auto& children = (*manager)->GetChildren();
    for (auto* const addon : dataHandler->addonNodes) {
        if (addon == nullptr || (addon->data.flags.underlying() & 1) == 0 || addon->index >= children.capacity()) {
            continue;
        }
        auto* const master = children[addon->index].get();
        std::size_t emitters = 0;
        if (master != nullptr) {
            emitters = REL::RelocateMember<RE::BSTArray<RE::NiPointer<RE::NiAVObject>>>(master, 0x128).size();
        }
        text += std::format("\n  {:08X} index {} {} master {} emitters {}", addon->GetFormID(), addon->index,
                            addon->GetModel(), name(master), emitters);
    }
    return text;
}

std::string probeMapClouds()
{
    static const REL::Relocation<RE::NiPointer<RE::NiNode>*> clouds {REL::RelocationID(520157, 406687)};
    return "map clouds " + fingerprint(clouds->get());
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

std::string probeMaster(const std::string& path)
{
    auto* const master = loadedModel(path);
    return std::format("master {} refcount {} {}", lower(path), master ? master->GetRefCount() - 1 : 0, fingerprint(master));
}

bool contains(RE::NiAVObject* root, const RE::NiAVObject* target)
{
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (object == target) {
            return true;
        }
        if (auto* const node = object ? object->AsNode() : nullptr) {
            auto& children = node->GetChildren();
            for (std::uint16_t i = 0; i < children.capacity(); i++) {
                if (children[i]) {
                    pending.push_back(children[i].get());
                }
            }
        }
    }
    return false;
}

// The master of a path, its reference count, and the loaded references whose 3D holds it.
std::string probeHolders(const std::string& path)
{
    auto* const master = loadedModel(path);
    if (master == nullptr) {
        return "holders: not loaded";
    }
    std::string text = std::format("holders of {} refcount {} parent {}", name(master), master->GetRefCount() - 1, name(master->parent));
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        for (const bool isFirstPerson : {false, true}) {
            auto* const root = reference->Get3D(isFirstPerson);
            if (root == nullptr || !contains(root, master)) {
                continue;
            }
            auto* const cell = reference->GetParentCell();
            text += std::format("\n  {:08X} type {} base {:08X} {} root={} cell {:08X} attached={} disabled={} deleted={} flags {:08X} modelState {}",
                                reference->GetFormID(), static_cast<int>(reference->GetFormType()),
                                reference->GetBaseObject() ? reference->GetBaseObject()->GetFormID() : 0,
                                isFirstPerson ? "1st" : "3rd", root == master, cell ? cell->GetFormID() : 0,
                                cell && cell->IsAttached(), reference->IsDisabled(), reference->IsDeleted(),
                                reference->GetFormFlags(), static_cast<int>(reference->GetReferenceRuntimeData().modelState));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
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

std::string probeEntry(const std::string& path)
{
    using DemandFn = std::uint32_t (*)(const char*, void**, const RE::BSModelDB::DBTraits::ArgsType*);
    static const REL::Relocation<DemandFn> demand {REL::RelocationID(74039, 75781)};
    static const auto release = REL::RelocationID(11275, 15443).address();
    void* entry = nullptr;
    const RE::BSModelDB::DBTraits::ArgsType args {};
    if (demand(lower(path).c_str(), &entry, &args) != 0 || entry == nullptr) {
        return "entry: demand failed";
    }
    const auto state = *reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(entry) + 12);
    auto* const node = *reinterpret_cast<RE::NiAVObject**>(static_cast<std::byte*>(entry) + 0x28);
    std::string text = std::format("entry {:p} state {:08X} handles besides ours {} node {} refs {}", entry, state,
                                   (state & 0x0FFFFFFF) - 1, name(node), node ? node->GetRefCount() - 1 : 0);
    if (REL::Module::IsAE()) {
        REL::Relocation<void (*)(void*)> fn {release};
        fn(entry);
    } else {
        static const REL::Relocation<std::byte**> database {REL::RelocationID(514145, 400273)};
        REL::Relocation<void (*)(void*, void*)> fn {release};
        fn(*database.get() + 0xD0, entry);
    }
    return text;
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

void showMenu(const std::string& menu, bool isShown)
{
    if (auto* const queue = RE::UIMessageQueue::GetSingleton()) {
        queue->AddMessage(menu, isShown ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide, nullptr);
    }
}

// What the framework reports, filtered by a substring.
std::string probeLoaded(const std::string& filter)
{
    static const auto forEach = reinterpret_cast<MRF_ForEachLoadedModelFn>(
        GetProcAddress(GetModuleHandleW(L"MeshReloadFramework.dll"), "MRF_ForEachLoadedModel"));
    if (forEach == nullptr) {
        return "no framework";
    }
    struct Context {
        std::string filter;
        std::string text;
        std::size_t count = 0;
    } context {lower(filter), "loaded"};
    forEach(
        [](const MRF_LoadedModel& model, void* raw) {
            auto& ctx = *static_cast<Context*>(raw);
            ctx.count++;
            if (std::string(model.path).find(ctx.filter) != std::string::npos) {
                ctx.text += std::format("\n  {} form {:08X} counterpart {}", model.path, model.formID, model.isWeightCounterpart);
            }
        },
        &context);
    return context.text + std::format("\n  total {}", context.count);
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

// ---------------------------------------------------------------------------------------------------------- screenshot

std::string screenshot(const std::string& file)
{
    auto* const data = RE::BSGraphics::Renderer::GetRendererDataSingleton();
    if (data == nullptr) {
        return "no renderer";
    }
    auto* const texture = reinterpret_cast<ID3D11Texture2D*>(data->renderTargets[RE::RENDER_TARGETS::kFRAMEBUFFER].texture);
    auto* const context = reinterpret_cast<ID3D11DeviceContext*>(data->context);
    if (texture == nullptr || context == nullptr) {
        return "no framebuffer";
    }
    D3D11_TEXTURE2D_DESC desc {};
    texture->GetDesc(&desc);
    ID3D11Device* device = nullptr;
    texture->GetDevice(&device);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.SampleDesc.Count = 1;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) {
        device->Release();
        return "staging failed";
    }
    context->CopyResource(staging, texture);
    D3D11_MAPPED_SUBRESOURCE mapped {};
    std::string result;
    if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
        const std::uint32_t width = desc.Width;
        const std::uint32_t height = desc.Height;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 3);
        for (std::uint32_t y = 0; y < height; y++) {
            const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch;
            for (std::uint32_t x = 0; x < width; x++) {
                std::uint8_t r = 0;
                std::uint8_t g = 0;
                std::uint8_t b = 0;
                if (desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM) {
                    const auto value = reinterpret_cast<const std::uint32_t*>(row)[x];
                    r = static_cast<std::uint8_t>(((value >> 0) & 0x3FF) >> 2);
                    g = static_cast<std::uint8_t>(((value >> 10) & 0x3FF) >> 2);
                    b = static_cast<std::uint8_t>(((value >> 20) & 0x3FF) >> 2);
                } else if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
                    b = row[x * 4];
                    g = row[x * 4 + 1];
                    r = row[x * 4 + 2];
                } else {
                    r = row[x * 4];
                    g = row[x * 4 + 1];
                    b = row[x * 4 + 2];
                }
                auto* const pixel = &pixels[(static_cast<std::size_t>(height - 1 - y) * width + x) * 3];
                pixel[0] = b;
                pixel[1] = g;
                pixel[2] = r;
            }
        }
        context->Unmap(staging, 0);
        const std::uint32_t rowSize = width * 3;
        const std::uint32_t padded = (rowSize + 3) & ~3U;
        std::ofstream bmp(folder() / file, std::ios::binary);
        const std::uint32_t imageSize = padded * height;
        const std::uint32_t fileSize = 54 + imageSize;
        const std::uint8_t header[54] = {'B', 'M', static_cast<std::uint8_t>(fileSize), static_cast<std::uint8_t>(fileSize >> 8),
                                         static_cast<std::uint8_t>(fileSize >> 16), static_cast<std::uint8_t>(fileSize >> 24),
                                         0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0,
                                         static_cast<std::uint8_t>(width), static_cast<std::uint8_t>(width >> 8),
                                         static_cast<std::uint8_t>(width >> 16), static_cast<std::uint8_t>(width >> 24),
                                         static_cast<std::uint8_t>(height), static_cast<std::uint8_t>(height >> 8),
                                         static_cast<std::uint8_t>(height >> 16), static_cast<std::uint8_t>(height >> 24),
                                         1, 0, 24, 0};
        bmp.write(reinterpret_cast<const char*>(header), 54);
        const std::vector<char> pad(padded - rowSize, 0);
        for (std::uint32_t y = 0; y < height; y++) {
            bmp.write(reinterpret_cast<const char*>(&pixels[static_cast<std::size_t>(y) * rowSize]), rowSize);
            bmp.write(pad.data(), static_cast<std::streamsize>(pad.size()));
        }
        result = std::format("screenshot {} {}x{} format {}", file, width, height, static_cast<int>(desc.Format));
    } else {
        result = "map failed";
    }
    staging->Release();
    device->Release();
    return result;
}

// ---------------------------------------------------------------------------------------------------------- actions

#undef GetObject

std::string children(RE::NiAVObject* object)
{
    auto* const node = object ? object->AsNode() : nullptr;
    if (node == nullptr) {
        return "[]";
    }
    std::string text = "[";
    for (auto& child : node->GetChildren()) {
        if (child) {
            text += name(child.get()) + ";";
        }
    }
    return text + "]";
}

std::vector<std::string> split(const std::string& text)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const auto bar = text.find('|', start);
        parts.push_back(text.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (bar == std::string::npos) {
            return parts;
        }
        start = bar + 1;
    }
}

std::string probeCasting(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    if (actor == nullptr) {
        return "no actor";
    }
    std::string text = std::format("casting {:08X} drawn {}", id, actor->IsWeaponDrawn());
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
        text += std::format("\n  {:08X} npc {:08X} {} {} d={:.0f} level {} high {} 3D {} face {}", actor->GetFormID(),
                            npc ? npc->GetFormID() : 0, file ? file->GetFilename() : "", npc ? npc->GetName() : "",
                            distance, process ? static_cast<int>(process->processLevel.get()) : -1,
                            process && process->high != nullptr, actor->Get3D() != nullptr,
                            fingerprint(actor->GetFaceNodeSkinned()));
        return RE::BSContainer::ForEachResult::kContinue;
    });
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


std::string dumpTo(const std::string& path, const std::string& file)
{
    std::vector<std::byte> bytes;
    if (!readAll(lower(path), bytes)) {
        return "dump: cannot read " + path;
    }
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return std::format("dumped {} ({} bytes)", path, bytes.size());
}

std::string serveFile(const std::string& pathIn, const std::string& file)
{
    const auto path = lower(pathIn);
    if (!s_originals.contains(path)) {
        std::vector<std::byte> original;
        if (!readAll(path, original)) {
            return "cannot read original " + path;
        }
        s_originals.emplace(path, std::make_shared<const std::vector<std::byte>>(std::move(original)));
    }
    std::ifstream in(file, std::ios::binary);
    std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.empty()) {
        return "servefile: cannot read " + file;
    }
    auto bytes = std::make_shared<std::vector<std::byte>>(raw.size());
    std::memcpy(bytes->data(), raw.data(), raw.size());
    serve(path, bytes);
    return std::format("served {} from {} ({} bytes)", path, file, raw.size());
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

// ---------------------------------------------------------------------------------------------------------- audit

// The model database's entries, to find what holds a model that the framework does not account for. AE only: the
// entry cache's offset was read from 1.7.99 (0x140FC9300 reads the database + 0x110).
struct ModelID {
    std::uint32_t file = 0;
    std::uint32_t ext = 0;
    std::uint32_t dir = 0;
    bool operator==(const ModelID&) const = default;
};

struct ModelIDHash {
    std::size_t operator()(const ModelID& id) const noexcept
    {
        return (static_cast<std::size_t>(id.file) << 32) ^ id.dir ^ (static_cast<std::size_t>(id.ext) << 7);
    }
};

std::string meshPath(std::string path)
{
    path = lower(path);
    if (path.starts_with("data\\")) {
        path.erase(0, 5);
    }
    if (!path.starts_with("meshes\\")) {
        path = "meshes\\" + path;
    }
    return path;
}

ModelID modelID(const std::string& path)
{
    RE::BSResource::ID id;
    const auto normalized = meshPath(path);
    id.GenerateFromPath(normalized.c_str());
    ModelID result;
    static_assert(sizeof(result) == sizeof(id));
    std::memcpy(&result, &id, sizeof(result));
    return result;
}

std::string facegenPath(const RE::TESNPC& npc)
{
    const auto* const file = npc.GetFile(0);
    if (file == nullptr) {
        return {};
    }
    const auto local = file->IsLight() ? (npc.GetFormID() & 0xFFF) : (npc.GetFormID() & 0xFFFFFF);
    return std::format("meshes\\actors\\character\\facegendata\\facegeom\\{}\\{:08X}.nif", file->GetFilename(), local);
}

// Every model path a record or the engine names, keyed by the database's ID, with where it comes from.
std::unordered_map<ModelID, std::string, ModelIDHash> knownModelNames()
{
    std::unordered_map<ModelID, std::string, ModelIDHash> names;
    const auto add = [&names](const char* model, const RE::TESForm* form, const char* what) {
        if (model == nullptr || *model == '\0') {
            return;
        }
        const auto describe = [&](const std::string& path) {
            names.try_emplace(modelID(path),
                              std::format("{} ({:08X} {}{})", path, form ? form->GetFormID() : 0,
                                          form ? RE::FormTypeToString(form->GetFormType()) : "engine", what));
        };
        std::string path = model;
        describe(path);
        // The other file of a weighted pair, which the engine loads alongside.
        const auto lowered = lower(path);
        for (const auto& [from, to] : {std::pair {"_0.nif", "_1.nif"}, std::pair {"_1.nif", "_0.nif"}}) {
            if (lowered.ends_with(from)) {
                describe(path.substr(0, path.size() - 6) + to);
            }
        }
    };
    {
        const auto [forms, lock] = RE::TESForm::GetAllForms();
        const RE::BSReadLockGuard guard(lock);
        for (const auto& [id, form] : *forms) {
            if (form == nullptr) {
                continue;
            }
            if (const auto* const model = form->As<RE::TESModel>()) {
                add(model->GetModel(), form, "");
            }
            if (const auto* const addon = form->As<RE::TESObjectARMA>()) {
                for (const auto& model : addon->bipedModels) {
                    add(model.GetModel(), form, " biped");
                }
                for (const auto& model : addon->bipedModel1stPersons) {
                    add(model.GetModel(), form, " 1st person");
                }
            }
            if (const auto* const armor = form->As<RE::TESObjectARMO>()) {
                for (const auto& model : armor->worldModels) {
                    add(model.GetModel(), form, " world");
                }
            }
            if (const auto* const race = form->As<RE::TESRace>()) {
                for (const auto& model : race->skeletonModels) {
                    add(model.GetModel(), form, " skeleton");
                }
            }
            if (const auto* const projectile = form->As<RE::BGSProjectile>()) {
                add(projectile->muzzleFlashModel.GetModel(), form, " muzzle flash");
            }
            if (const auto* const npc = form->As<RE::TESNPC>()) {
                const auto path = facegenPath(*npc);
                add(path.c_str(), form, " facegen");
            }
            if (auto* const debris = form->As<RE::BGSDebris>()) { // Not const: BSSimpleList cannot iterate a const list.
                for (const auto* const entry : debris->data) {
                    if (entry != nullptr) {
                        add(entry->fileName, form, " debris");
                    }
                }
            }
        }
    }
    for (const char* const path :
         {"sky\\stars.nif", "sky\\atmosphere.nif", "sky\\clouds.nif", "sky\\skyrimworldmapcloudbank.nif",
          "water\\water2048.nif", "water\\defaultproceduralwater.nif", "water\\defaultwaterripples.nif",
          "effects\\bloodspray.nif", "gore\\bloodspraylimb01.nif", "gore\\robotlimbspray01.nif",
          "effects\\impactmeleebloodspray01.nif", "effects\\impactballisticmetal01.nif",
          "effects\\impactballisticconcrete01.nif", "effects\\impactballisticwood01.nif", "effects\\watersplash.nif",
          "effects\\explosionsplash.nif", "actors\\character\\_1stperson\\skeleton.nif",
          "actors\\character\\camerashake.nif", "creatures\\rat\\mange.nif",
          "clutter\\books\\book01\\character assets\\book01.nif", "interface\\lockpicking\\lockpick01.nif",
          "interface\\lockpicking\\lockpickshiv01.nif", "interface\\lockpicking\\lockpickskeletonkey01.nif",
          "interface\\logo\\logo.nif", "interface\\logo\\logo01ae.nif", "interface\\intmenufogparticles.nif",
          "interface\\intperkskydome.nif", "interface\\intperkstars01.nif", "interface\\intperkline01.nif",
          "dlc01\\interface\\intvampireperkskydome.nif", "effects\\dragoncrash\\fxdragoncrashfurrow01.nif",
          "marker_error.nif", "clutter\\sack01.nif"}) {
        add(path, nullptr, " hard-coded");
    }
    return names;
}

struct ModelEntry {
    ModelID id;
    std::uint32_t state = 0;
    RE::NiAVObject* node = nullptr;
    const void* entry = nullptr;
};

std::vector<ModelEntry> modelEntries()
{
    std::vector<ModelEntry> entries;
    if (!REL::Module::IsAE()) {
        return entries;
    }
    static const REL::Relocation<std::byte**> database {REL::ID(400273)};
    static const auto tombstone = REL::ID(358788).address();
    auto* const db = *database.get();
    if (db == nullptr) {
        return entries;
    }
    auto* const cache = db + 0x110;
    auto* const readers = reinterpret_cast<volatile long*>(cache + 0x1C);
    for (;;) { // The cache's reader count, as its lookup takes it.
        const long current = *readers & 0x7FFFFFFF;
        if (_InterlockedCompareExchange(readers, current + 1, current) == current) {
            break;
        }
        std::this_thread::yield();
    }
    auto** const table = *reinterpret_cast<std::byte***>(cache);
    const auto size = *reinterpret_cast<std::uint32_t*>(cache + 8);
    for (std::uint32_t i = 0; table != nullptr && i < size; i++) {
        auto* const entry = table[i];
        if (entry == nullptr || reinterpret_cast<std::uintptr_t>(entry) == tombstone) {
            continue;
        }
        ModelEntry view;
        std::memcpy(&view.id, entry, sizeof(view.id));
        view.state = *reinterpret_cast<volatile std::uint32_t*>(entry + 0xC);
        view.node = *reinterpret_cast<RE::NiAVObject**>(entry + 0x28);
        view.entry = entry;
        entries.push_back(view);
    }
    _InterlockedDecrement(readers);
    return entries;
}

// Whether a held database entry is the one a lookup of the path finds now (AE): "retired" for one the framework retired,
// which no lookup finds.
std::string liveness(const void* entry, const std::string& path)
{
    if (entry == nullptr) {
        return "none";
    }
    const auto id = modelID(path);
    for (const auto& view : modelEntries()) {
        if (view.id == id) {
            return view.entry == entry ? "live" : "retired";
        }
    }
    return "retired";
}

// The camera shake the player camera loads once (1.7.99 0x1405582F0): its model, and whether its handle is the path's
// live entry.
std::string probeCameraShake()
{
    struct CameraShake {
        std::uint64_t unk00;
        void* handle;
        RE::NiPointer<RE::NiNode> model;
    };
    static const REL::Relocation<CameraShake**> data {REL::RelocationID(516446, 402624)};
    const auto* const shake = *data;
    if (shake == nullptr) {
        return "camera shake none";
    }
    return std::format("camera shake model {:p} handle {}", static_cast<const void*>(shake->model.get()),
                       liveness(shake->handle, R"(meshes\actors\character\camerashake.nif)"));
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

constexpr float GAME_TO_HAVOK = 0.0142875F;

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

// The face morph database's entry for a .tri path (AE): the entry, its state and data, without loading it. The database
// has the model database's layout (1.7.99 0x1431E1180).
std::string probeTriEntry(const std::string& path)
{
    if (!REL::Module::IsAE()) {
        return "tri entry: AE only";
    }
    static const REL::Relocation<std::byte**> database {REL::ID(401690)};
    static const auto tombstone = REL::ID(358788).address();
    auto* const db = *database.get();
    if (db == nullptr) {
        return "tri entry: no database";
    }
    const auto id = modelID(path);
    auto* const cache = db + 0x110;
    auto* const readers = reinterpret_cast<volatile long*>(cache + 0x1C);
    for (;;) {
        const long current = *readers & 0x7FFFFFFF;
        if (_InterlockedCompareExchange(readers, current + 1, current) == current) {
            break;
        }
        std::this_thread::yield();
    }
    std::string text = std::format("tri entry {} none", meshPath(path));
    auto** const table = *reinterpret_cast<std::byte***>(cache);
    const auto size = *reinterpret_cast<std::uint32_t*>(cache + 8);
    for (std::uint32_t i = 0; table != nullptr && i < size; i++) {
        auto* const entry = table[i];
        if (entry == nullptr || reinterpret_cast<std::uintptr_t>(entry) == tombstone) {
            continue;
        }
        ModelID view;
        std::memcpy(&view, entry, sizeof(view));
        if (view.dir == id.dir && view.file == id.file && view.ext == id.ext) {
            text = std::format("tri entry {} {:p} state {:08X} data {:p}", meshPath(path), static_cast<void*>(entry),
                               static_cast<std::uint32_t>(*reinterpret_cast<volatile std::uint32_t*>(entry + 0xC)),
                               *reinterpret_cast<void**>(entry + 0x28));
            break;
        }
    }
    _InterlockedDecrement(readers);
    return text;
}

std::size_t countNamed(RE::NiAVObject* root, const std::string& needle);

// Playing impact particles (ProcessLists' temp effects): their impact model and how many shapes named so their 3D holds.
std::string probeParticles(const std::string& needle)
{
    std::string text = "particles";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return text;
    }
    const auto filter = lower(needle);
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const particle = effect ? effect->As<RE::BSTempEffectParticle>() : nullptr;
        if (particle == nullptr || !particle->particleObject) {
            continue;
        }
        const char* const model = particle->impactData != nullptr ? particle->impactData->GetModel() : nullptr;
        text += std::format("\n  particle {:p} impact {} object {} named {}", static_cast<void*>(particle),
                            model != nullptr ? model : "-", name(particle->particleObject.get()),
                            filter.empty() ? 0 : countNamed(particle->particleObject.get(), filter));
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

// Debris pieces playing (ProcessLists' temp effects): their file, whether they are killed, and the shapes named so.
std::string probeDebris(const std::string& needle)
{
    std::string text = "debris";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return text;
    }
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const debris = effect ? effect->As<RE::BSTempEffectDebris>() : nullptr;
        if (debris == nullptr || !debris->debris3D) {
            continue;
        }
        text += std::format("\n  debris {:p} file {} killed {} age {:.1f}/{:.1f} named {}", static_cast<void*>(debris),
                            debris->debrisFileName != nullptr ? debris->debrisFileName : "-", debris->unk41 != 0,
                            debris->age, debris->lifetime, needle.empty() ? 0 : countNamed(debris->debris3D.get(), lower(needle)));
    }
    return text;
}

// Blood on an actor's weapons: each blood effect on one of its biped parts, its alpha, and whether the part is the one
// the slot shows now.
std::string probeWeaponBlood(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (actor == nullptr || lists == nullptr) {
        return "weaponblood none";
    }
    std::string text = "weaponblood";
    const RE::BSSpinLockGuard locker(lists->globalEffectsLock);
    for (const auto& effect : lists->globalTempEffects) {
        auto* const blood = effect ? skyrim_cast<RE::BSTempEffectWeaponBlood*>(effect.get()) : nullptr;
        if (blood == nullptr || !blood->weapon3D) {
            continue;
        }
        for (const bool isFirstPerson : {false, true}) {
            const auto& biped = actor->GetBiped(isFirstPerson);
            if (!biped) {
                continue;
            }
            for (std::size_t slot = 0; slot < std::size(biped->objects); slot++) {
                if (biped->objects[slot].partClone.get() == blood->weapon3D.get()) {
                    text += std::format("\n  blood {} slot {} alpha {:.2f} age {:.1f}/{:.1f} part {}", isFirstPerson ? "1st" : "3rd", slot,
                                        blood->alphaThreshold, blood->age, blood->lifetime, name(blood->weapon3D.get()));
                }
            }
        }
    }
    return text;
}

// Skinned decals (blood) on an actor's 3D: built ones on the skinned decal nodes beside its shapes, and the manager's
// ones still to build whose shape is the actor's.
std::string probeSkinDecals(std::uint32_t id)
{
    auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
    auto* const root = actor != nullptr ? actor->Get3D(false) : nullptr;
    if (root == nullptr) {
        return "skindecals none";
    }
    const auto isUnder = [root](const RE::NiAVObject* object) -> bool {
        for (; object != nullptr; object = object->parent) {
            if (object == root) {
                return true;
            }
        }
        return false;
    };
    std::size_t built = 0;
    std::size_t nodes = 0;
    std::vector<RE::NiAVObject*> pending {root};
    while (!pending.empty()) {
        auto* const node = pending.back() != nullptr ? pending.back()->AsNode() : nullptr;
        pending.pop_back();
        if (node == nullptr) {
            continue;
        }
        if (auto* const decalNode = netimmerse_cast<RE::BGSDecalNode*>(node)) {
            nodes++;
            for (const auto& effect : decalNode->GetRuntimeData().decals) {
                built += effect && skyrim_cast<RE::BSTempEffectGeometryDecal*>(effect.get()) != nullptr ? 1 : 0;
            }
            continue;
        }
        for (const auto& child : node->GetChildren()) {
            pending.push_back(child.get());
        }
    }
    std::size_t queued = 0;
    if (auto* const manager = RE::BGSDecalManager::GetSingleton()) {
        static const REL::Relocation<volatile long*> lock {REL::RelocationID(514413, 400560)};
        while (_InterlockedCompareExchange(lock.get(), 1, 0) != 0) {
            std::this_thread::yield();
        }
        for (const auto& effect : manager->decals) {
            const auto* const decal = effect ? skyrim_cast<RE::BSTempEffectGeometryDecal*>(effect.get()) : nullptr;
            queued += decal != nullptr && isUnder(decal->attachedGeometry.get()) ? 1 : 0;
        }
        _InterlockedExchange(lock.get(), 0);
    }
    return std::format("skindecals {} (built {} on {} nodes, queued {})", built + queued, built, nodes, queued);
}

// The references the decal manager's built decals are on, with how many each has.
std::string probeDecalOwners()
{
    auto* const manager = RE::BGSDecalManager::GetSingleton();
    if (manager == nullptr) {
        return "decalowners none";
    }
    std::map<std::uint32_t, std::pair<std::size_t, std::string>> owners;
    std::size_t unowned = 0;
    for (const auto& node : manager->decalNodes) {
        if (!node) {
            continue;
        }
        for (const auto& effect : node->GetRuntimeData().decals) {
            auto* const decal = effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr;
            auto* const owner = decal != nullptr && decal->avShape ? RE::TESObjectREFR::FindReferenceFor3D(decal->avShape.get()) : nullptr;
            if (owner == nullptr) {
                unowned++;
                continue;
            }
            auto& [count, model] = owners[owner->GetFormID()];
            count++;
            const auto* const base = owner->GetBaseObject();
            const auto* const tes = base != nullptr ? base->As<RE::TESModel>() : nullptr;
            model = std::format("{} {}", RE::FormTypeToString(base != nullptr ? base->GetFormType() : RE::FormType::None),
                                tes != nullptr && tes->GetModel() != nullptr ? tes->GetModel() : "-");
        }
    }
    std::string text = std::format("decalowners unowned {}", unowned);
    for (const auto& [id, entry] : owners) {
        text += std::format("\n  owner {:08X} decals {} {}", id, entry.first, entry.second);
    }
    return text;
}

// The decal manager's simple decals: how many are on a reference's 3D, and how many on a 3D no longer in the scene.
std::string probeDecals(std::uint32_t id)
{
    auto* const manager = RE::BGSDecalManager::GetSingleton();
    if (manager == nullptr) {
        return "decals none";
    }
    auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
    const auto* const root = reference != nullptr ? reference->Get3D() : nullptr;
    const RE::NiAVObject* const world = RE::Main::WorldRootNode();
    std::unordered_set<const RE::BSTempEffectSimpleDecal*> seen;
    std::size_t total = 0;
    std::size_t on = 0;
    std::size_t detached = 0;
    const auto count = [&](const RE::BSTempEffectSimpleDecal* decal) -> void {
        if (decal == nullptr || !seen.insert(decal).second) {
            return;
        }
        total++;
        const RE::NiAVObject* top = decal->avShape.get();
        bool isOn = false;
        while (top != nullptr) {
            isOn = isOn || (root != nullptr && top == root);
            if (top->parent == nullptr) {
                break;
            }
            top = top->parent;
        }
        on += isOn ? 1 : 0;
        detached += top != nullptr && top != world ? 1 : 0;
    };
    for (const auto& decal : manager->simpleDecals) {
        count(decal.get());
    }
    for (const auto& effect : manager->decals) {
        count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
    }
    for (const auto& node : manager->decalNodes) {
        if (!node) {
            continue;
        }
        for (const auto& effect : node->GetRuntimeData().decals) {
            count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
        }
    }
    // Built decals stay with the decal node beside their shape, in the reference's 3D.
    std::size_t decalNodes = 0;
    std::size_t nodeDecals = 0;
    std::vector<RE::NiAVObject*> pending;
    if (root != nullptr) {
        pending.push_back(const_cast<RE::NiAVObject*>(root)); // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    while (!pending.empty()) {
        auto* const node = pending.back() != nullptr ? pending.back()->AsNode() : nullptr;
        pending.pop_back();
        if (node == nullptr) {
            continue;
        }
        if (auto* const decalNode = netimmerse_cast<RE::BGSDecalNode*>(node)) {
            decalNodes++;
            nodeDecals += decalNode->GetRuntimeData().decals.size();
            for (const auto& effect : decalNode->GetRuntimeData().decals) {
                count(effect ? skyrim_cast<RE::BSTempEffectSimpleDecal*>(effect.get()) : nullptr);
            }
            continue;
        }
        if (std::string_view(node->GetRTTI() != nullptr && node->GetRTTI()->name != nullptr ? node->GetRTTI()->name : "").find("Decal") !=
            std::string_view::npos) {
            decalNodes += 1000; // A decal node of another kind.
        }
        for (const auto& child : node->GetChildren()) {
            pending.push_back(child.get());
        }
    }
    return std::format("decals root {:p} total {} on {} detached {} nodes {} holding {} (manager {:p} lists {} {} {} {} counts {} {})",
                       static_cast<const void*>(root), total, on, detached, decalNodes, nodeDecals, static_cast<void*>(manager), manager->decals.size(),
                       manager->decalEmitters.size(), manager->decalNodes.size(), manager->simpleDecals.size(),
                       manager->decalCount, manager->skinDecalCount);
}

// Held entries (a handle or a node reference besides the database's) that the framework does not report as shown.
std::string probeAudit(const std::string& mode)
{
    if (!REL::Module::IsAE()) {
        return "audit: AE only";
    }
    std::unordered_set<ModelID, ModelIDHash> reported;
    static const auto forEach = reinterpret_cast<MRF_ForEachLoadedModelFn>(
        GetProcAddress(GetModuleHandleW(L"MeshReloadFramework.dll"), "MRF_ForEachLoadedModel"));
    if (forEach != nullptr) {
        forEach([](const MRF_LoadedModel& model, void* context) {
            static_cast<std::unordered_set<ModelID, ModelIDHash>*>(context)->insert(modelID(model.path));
        },
                &reported);
    }
    const auto names = knownModelNames();
    std::size_t loaded = 0;
    std::size_t held = 0;
    std::size_t known = 0;
    std::vector<std::string> unknown;
    for (const auto& entry : modelEntries()) {
        const auto kind = entry.state & 0xF0000000;
        if (kind != 0x30000000 && kind != 0x40000000) {
            continue;
        }
        loaded++;
        const auto handles = kind == 0x30000000 ? (entry.state & 0x0FFFFFFF) : 0;
        const auto refs = entry.node != nullptr ? entry.node->GetRefCount() : 0;
        if (handles == 0 && refs <= 1 && mode != "all") {
            continue;
        }
        held++;
        if (reported.contains(entry.id) && mode != "all") {
            known++;
            continue;
        }
        const auto found = names.find(entry.id);
        // The extension's characters: Clone3D keeps processed copies as <model>.<scale> and <model>.Ds/.Dm.
        std::string extension;
        for (int shift = 0; shift < 32; shift += 8) {
            const auto c = static_cast<char>((entry.id.ext >> shift) & 0xFF);
            if (c != '\0') {
                extension += c;
            }
        }
        const char* const copy = extension.ends_with("Ds") || extension.ends_with("Dm") ? " [material copy]"
                               : !extension.empty() && std::ranges::all_of(extension, [](char c) { return c >= '0' && c <= '9'; })
                                   ? " [scaled copy]"
                                   : "";
        unknown.push_back(std::format("  {} handles {} refs {} node {}{}{}",
                                      found != names.end() ? found->second
                                                           : std::format("?{:08X}.{:08X}.{}", entry.id.dir,
                                                                         entry.id.file, extension),
                                      handles, refs, name(entry.node), reported.contains(entry.id) ? " [shown]" : "", copy));
    }
    std::ranges::sort(unknown);
    std::string text = std::format("audit loaded {} held {} reported {} unreported {}", loaded, held, known,
                                   unknown.size());
    for (const auto& line : unknown) {
        text += "\n" + line;
    }
    return text;
}

// A path's database entry without demanding it (which would load it): its state, handles and node references.
std::string probeHeld(const std::string& path)
{
    if (!REL::Module::IsAE()) {
        return "held: AE only";
    }
    const auto id = modelID(path);
    for (const auto& entry : modelEntries()) {
        if (entry.id == id) {
            const auto kind = entry.state & 0xF0000000;
            return std::format("held {} state {:08X} handles {} refs {}", meshPath(path), entry.state,
                               kind == 0x30000000 ? (entry.state & 0x0FFFFFFF) : 0,
                               entry.node != nullptr ? entry.node->GetRefCount() : 0);
        }
    }
    return std::format("held {} not loaded", meshPath(path));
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

// Which handle lists hold a path's database entry (AE): loaded references' (their 3D's models), actors' processes
// (preloads) and bipeds (parts), against the entry's handle count.
std::string probeHandleHolders(const std::string& path)
{
    if (!REL::Module::IsAE()) {
        return "handle holders: AE only";
    }
    const auto id = modelID(path);
    const void* target = nullptr;
    std::uint32_t state = 0;
    for (const auto& entry : modelEntries()) {
        if (entry.id == id) {
            target = entry.entry;
            state = entry.state;
        }
    }
    if (target == nullptr) {
        return std::format("handle holders {} not loaded", meshPath(path));
    }
    const auto count = [target](auto& arena) {
        std::size_t found = 0;
        for (auto& handle : arena) {
            found += *reinterpret_cast<const void* const*>(&handle) == target ? 1 : 0;
        }
        return found;
    };
    std::size_t references = 0;
    std::size_t processes = 0;
    std::size_t bipeds = 0;
    std::string holders;
    const auto visit = [&](RE::TESObjectREFR& reference) {
        std::size_t here = 0;
        if (auto* const loaded = reference.loadedData) {
            const auto found = count(loaded->handleList);
            references += found;
            here += found;
        }
        if (auto* const actor = reference.As<RE::Actor>()) {
            if (auto* const process = actor->GetActorRuntimeData().currentProcess) {
                const auto found = count(process->unk0B8);
                processes += found;
                here += found;
            }
            for (const bool isFirstPerson : {false, true}) {
                if (const auto& biped = actor->GetBiped(isFirstPerson)) {
                    for (auto& object : biped->objects) {
                        const auto found = count(object.handleList)
                            + (*reinterpret_cast<const void* const*>(&object.partHandle) == target ? 1 : 0);
                        bipeds += found;
                        here += found;
                    }
                }
            }
        }
        if (here != 0 && holders.size() < 2000) {
            holders += std::format(" {:08X}x{}", reference.GetFormID(), here);
        }
    };
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference != nullptr && !reference->IsPlayerRef()) {
            visit(*reference);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    visit(*RE::PlayerCharacter::GetSingleton());
    return std::format("handle holders {} state {:08X} handles {} in references {} processes {} bipeds {}:{}",
                       meshPath(path), state, state & 0x0FFFFFFF, references, processes, bipeds, holders);
}

// The pool's masters by the path of the database entry that holds each (AE only), with the master's fingerprint.
std::string probePoolPaths()
{
    if (!REL::Module::IsAE()) {
        return "pool paths: AE only";
    }
    const auto names = knownModelNames();
    std::unordered_map<const RE::NiAVObject*, ModelID> entryOf;
    for (const auto& entry : modelEntries()) {
        if (entry.node != nullptr) {
            entryOf.emplace(entry.node, entry.id);
        }
    }
    std::string text = "pool paths";
    auto* entry = REL::RelocateMember<PoolEntry*>(&RE::TES::GetSingleton()->GetRuntimeData2(), 0x148);
    for (; entry != nullptr; entry = entry->next) {
        const auto found = entry->master ? entryOf.find(entry->master.get()) : entryOf.end();
        const auto named = found != entryOf.end() ? names.find(found->second) : names.end();
        text += std::format("\n  {} {}", named != names.end() ? named->second.substr(0, named->second.find(" (")) : "?",
                            fingerprint(entry->master.get()));
    }
    return text;
}

// ---------------------------------------------------------------------------------------------------------- more probes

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

// The playing temporary effects: art, shader and summon effects with what they show.
std::string probeEffects(const std::string& filter)
{
    std::string text = "effects";
    auto* const lists = RE::ProcessLists::GetSingleton();
    if (lists == nullptr) {
        return "no process lists";
    }
    lists->ForEachMagicTempEffect([&](RE::BSTempEffect* effect) {
        if (effect == nullptr) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        std::string line;
        if (auto* const model = skyrim_cast<RE::ModelReferenceEffect*>(effect)) {
            const auto* const art = model->artObject;
            const auto target = model->target.get();
            line = std::format("model art {:08X} {} target {:08X} 3D {}", art ? art->GetFormID() : 0,
                               art && art->GetModel() ? art->GetModel() : "", target ? target->GetFormID() : 0,
                               fingerprint(model->artObject3D.get()));
        } else if (auto* const summon = skyrim_cast<RE::SummonPlacementEffect*>(effect)) {
            const auto* const art = summon->artObject;
            line = std::format("summon art {:08X} {} 3D {}", art ? art->GetFormID() : 0,
                               art && art->GetModel() ? art->GetModel() : "", fingerprint(summon->artObject3D.get()));
        } else if (auto* const shader = skyrim_cast<RE::ShaderReferenceEffect*>(effect)) {
            const auto* const data = shader->effectData;
            const auto target = shader->target.get();
            line = std::format("shader {:08X} addon models {:08X} target {:08X} addons {} handles {}", data ? data->GetFormID() : 0,
                               data && data->data.addonModels ? data->data.addonModels->GetFormID() : 0,
                               target ? target->GetFormID() : 0, shader->addonObjects.size(), shader->modelHandles.size());
            for (const auto& addon : shader->addonObjects) {
                line += " addon " + fingerprint(addon.get());
            }
        } else {
            line = "other";
        }
        if (filter.empty() || lower(line).find(lower(filter)) != std::string::npos) {
            text += "\n  " + line;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return text;
}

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

// A projectile's model files and muzzle flash handle.
std::string probeProjectile(std::uint32_t id)
{
    auto* const projectile = RE::TESForm::LookupByID<RE::Projectile>(id);
    if (projectile == nullptr) {
        return "no projectile";
    }
    auto& data = projectile->GetProjectileRuntimeData();
    const auto* const base = projectile->GetBaseObject() ? projectile->GetBaseObject()->As<RE::BGSProjectile>() : nullptr;
    auto* const flash = reinterpret_cast<std::byte*>(*reinterpret_cast<void**>(&data.muzzleFlashDBHandle));
    return std::format("projectile {:08X} 3D {} files {} muzzle flash {} entry state {:08X}", id,
                       fingerprint(projectile->Get3D()), static_cast<const void*>(data.projectileDBFiles.get()),
                       base && base->muzzleFlashModel.GetModel() ? base->muzzleFlashModel.GetModel() : "",
                       flash ? *reinterpret_cast<std::uint32_t*>(flash + 0xC) : 0);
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

// Objects in a reference's third- and first-person 3D whose name holds a text (any case); with no reference, every
// loaded reference whose 3D has one.
std::size_t countNamed(RE::NiAVObject* root, const std::string& needle)
{
    std::size_t count = 0;
    std::vector<RE::NiAVObject*> pending;
    if (root != nullptr) {
        pending.push_back(root);
    }
    while (!pending.empty()) {
        auto* const object = pending.back();
        pending.pop_back();
        if (lower(object->name.c_str()).find(needle) != std::string::npos) {
            count++;
        }
        if (auto* const node = object->AsNode()) {
            for (auto& child : node->GetChildren()) {
                if (child) {
                    pending.push_back(child.get());
                }
            }
        }
    }
    return count;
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

// What points at a master particle system's model (AE): value nodes whose master it is, in loaded 3D, in the
// database's models, and in the master's own list, against its reference count.
std::string probeMasterHolders(const std::string& path)
{
    auto* const master = loadedModel(path);
    if (master == nullptr) {
        return "master holders: not loaded";
    }
    const auto masterOf = [](RE::NiAVObject* object) -> RE::NiAVObject* {
        auto* const value = netimmerse_cast<RE::BSValueNode*>(object);
        return value != nullptr ? REL::RelocateMember<RE::NiPointer<RE::NiAVObject>>(value, 0x130).get() : nullptr;
    };
    const auto count = [&](RE::NiAVObject* root) {
        std::size_t found = 0;
        std::vector<RE::NiAVObject*> pending;
        if (root != nullptr) {
            pending.push_back(root);
        }
        while (!pending.empty()) {
            auto* const object = pending.back();
            pending.pop_back();
            found += masterOf(object) == master ? 1 : 0;
            if (auto* const node = object->AsNode()) {
                for (auto& child : node->GetChildren()) {
                    if (child) {
                        pending.push_back(child.get());
                    }
                }
            }
        }
        return found;
    };
    std::size_t inReferences = 0;
    RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* reference) {
        if (reference != nullptr) {
            inReferences += count(reference->Get3D(false));
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::size_t inModels = 0;
    std::string models;
    for (const auto& entry : modelEntries()) {
        if (entry.node != nullptr && entry.node != master) {
            const auto found = count(entry.node);
            inModels += found;
            if (found != 0) {
                models += std::format(" {}x{}", name(entry.node), found);
            }
        }
    }
    std::size_t registered = 0;
    std::size_t registeredPointing = 0;
    for (const auto& node : REL::RelocateMember<RE::BSTArray<RE::NiPointer<RE::BSValueNode>>>(master, 0x128)) {
        registered++;
        registeredPointing += node && masterOf(node.get()) == master ? 1 : 0;
    }
    return std::format("master holders {} refcount {} parent {} value nodes in references {} in models {} registered {} "
                       "(pointing {}){}",
                       lower(path), master->GetRefCount() - 1, name(master->parent), inReferences, inModels, registered,
                       registeredPointing, models);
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

// What decides whether the player's controls act: the enabled control groups, the ready-weapon handler, pauses and
// the open menus.
std::string probeControls()
{
    std::string text = "controls";
    if (const auto* const map = RE::ControlMap::GetSingleton()) {
        text += std::format(" fighting {} movement {} activate {} enabled {:08X}", map->IsFightingControlsEnabled(),
                            map->IsMovementControlsEnabled(), map->IsActivateControlsEnabled(),
                            map->GetRuntimeData().enabledControls.underlying());
    }
    if (const auto* const controls = RE::PlayerControls::GetSingleton()) {
        text += std::format(" ready handler {}", controls->readyWeaponHandler != nullptr
                                                     && controls->readyWeaponHandler->IsInputEventHandlingEnabled());
    }
    if (auto* const ui = RE::UI::GetSingleton()) {
        text += std::format(" paused {}", ui->GameIsPaused());
        for (const auto& menu : ui->menuStack) {
            if (menu) {
                text += std::format(" menu flags {:08X}", menu->menuFlags.underlying());
            }
        }
    }
    if (auto* const main = RE::Main::GetSingleton()) {
        text += std::format(" active {} freeze {}", main->GetRuntimeData().gameActive, main->GetRuntimeData().freezeTime);
    }
    if (const auto* const lists = RE::ProcessLists::GetSingleton()) {
        text += std::format(" ai high {} middle high {} low {} schedules {} movement {} animations {} detection {}",
                            lists->processHigh, lists->processMHigh, lists->processLow, lists->runSchedules,
                            lists->runMovement, lists->runAnimations, lists->runDetection);
    }
    return text;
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

// Effect shaders with addon models (a debris form), with the debris models.
std::string probeShaders()
{
    std::string text = "shaders with addon models";
    std::size_t count = 0;
    for (auto* const shader : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESEffectShader>()) {
        auto* const debris = shader ? shader->data.addonModels : nullptr;
        if (debris == nullptr || count++ >= 40) {
            continue;
        }
        text += std::format("\n  {:08X} debris {:08X}", shader->GetFormID(), debris->GetFormID());
        for (const auto* const entry : debris->data) {
            if (entry != nullptr && entry->fileName != nullptr) {
                text += std::format(" {}", entry->fileName);
            }
        }
    }
    return text + std::format("\n  total {}", count);
}

// Spells whose effect fires a projectile with a muzzle flash model.
std::string probeMuzzleFlashes()
{
    std::string text = "spells with a muzzle flash";
    std::size_t count = 0;
    for (auto* const spell : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::SpellItem>()) {
        if (spell == nullptr) {
            continue;
        }
        for (auto* const effect : spell->effects) {
            auto* const base = effect ? effect->baseEffect : nullptr;
            auto* const projectile = base ? base->data.projectileBase : nullptr;
            const char* const model = projectile ? projectile->muzzleFlashModel.GetModel() : nullptr;
            if (model == nullptr || *model == '\0') {
                continue;
            }
            if (count++ < 40) {
                text += std::format("\n  spell {:08X} '{}' type {} projectile {:08X} {} muzzle {}", spell->GetFormID(),
                                    spell->GetName(), static_cast<int>(spell->GetSpellType()), projectile->GetFormID(),
                                    projectile->GetModel() ? projectile->GetModel() : "", model);
            }
            break;
        }
    }
    return text + std::format("\n  total {}", count);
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


// ---------------------------------------------------------------------------------------------------------- commands

void console(const std::string& command)
{
    auto* const factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
    auto* const script = factory ? factory->Create() : nullptr;
    if (script == nullptr) {
        return;
    }
    script->SetCommand(command);
    script->CompileAndRun(RE::PlayerCharacter::GetSingleton());
    delete script;
}

template <class Fn>
Fn frameworkExport(const char* exportName)
{
    auto* const module = GetModuleHandleW(L"MeshReloadFramework.dll");
    return module ? reinterpret_cast<Fn>(GetProcAddress(module, exportName)) : nullptr;
}

// ---------------------------------------------------------------------------------------------------------- papyrus

// The framework's script, called through the VM as a script calls it. The VM answers a frame or more later, so a call
// leaves "pending" for its function and the answer replaces it; "probe papyrus <function>" reads it.
constexpr const char* FRAMEWORK_SCRIPT = "MeshReloadFramework";

std::mutex s_papyrusMutex;
std::map<std::string, std::string> s_papyrusResults;

void setPapyrusResult(const std::string& function, const std::string& text)
{
    const std::scoped_lock lock(s_papyrusMutex);
    s_papyrusResults[function] = function + " " + text;
}

std::string papyrusValue(const RE::BSScript::Variable& value)
{
    if (value.IsBool()) {
        return value.GetBool() ? "true" : "false";
    }
    if (value.IsString()) {
        return std::string(value.GetString());
    }
    if (value.IsObject() && !value.IsNoneObject()) {
        const auto* const form = value.Unpack<RE::TESForm*>();
        return form ? std::format("{:08X}", form->GetFormID()) : "none";
    }
    return "none";
}

class PapyrusResult final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit PapyrusResult(std::string function) : m_function(std::move(function)) {}

    void operator()(RE::BSScript::Variable result) override
    {
        if (!result.IsArray()) {
            setPapyrusResult(m_function, papyrusValue(result));
            return;
        }
        const auto array = result.GetArray();
        const std::uint32_t size = array ? array->size() : 0;
        std::string text = "returned";
        for (std::uint32_t i = 0; i < size; ++i) {
            text += "\n  " + papyrusValue((*array)[i]);
        }
        setPapyrusResult(m_function, text + std::format("\n  total {}", size));
    }

    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    std::string m_function;
};

bool isFrameworkScriptLoaded()
{
    auto* const vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
    return vm != nullptr && vm->GetScriptObjectType(FRAMEWORK_SCRIPT, type) && type;
}

std::string callPapyrus(const std::string& function, const std::string& argument)
{
    if (!isFrameworkScriptLoaded()) {
        return "no script: MeshReloadFramework.pex is not in Data\\Scripts";
    }
    RE::BSScript::IFunctionArguments* args = nullptr;
    if (function == "MRF_ReloadMesh" || function == "MRF_GetLoadedModels" || function == "MRF_GetLoadedModelForms"
        || function == "MRF_WatchMesh" || function == "MRF_UnwatchMesh") {
        args = RE::MakeFunctionArguments(std::string(argument));
    } else if (function == "MRF_ReloadReference" || function == "MRF_WatchReference" || function == "MRF_UnwatchReference") {
        args = RE::MakeFunctionArguments(RE::TESForm::LookupByID<RE::TESObjectREFR>(parseID(argument)));
    } else if (function == "MRF_ReloadBase" || function == "MRF_WatchBase" || function == "MRF_UnwatchBase") {
        args = RE::MakeFunctionArguments(RE::TESForm::LookupByID(parseID(argument)));
    } else {
        return "unknown function " + function;
    }

    setPapyrusResult(function, "pending");
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new PapyrusResult(function));
    if (!RE::BSScript::Internal::VirtualMachine::GetSingleton()->DispatchStaticCall(FRAMEWORK_SCRIPT, function.c_str(), args, callback)) {
        setPapyrusResult(function, "not dispatched");
        return std::format("{}.{}({}) not dispatched", FRAMEWORK_SCRIPT, function, argument);
    }
    return std::format("{}.{}({}) dispatched", FRAMEWORK_SCRIPT, function, argument);
}

std::string probePapyrus(const std::string& function)
{
    if (!isFrameworkScriptLoaded()) {
        return "papyrus no script";
    }
    if (function.empty()) {
        return "papyrus script loaded";
    }
    const std::scoped_lock lock(s_papyrusMutex);
    const auto found = s_papyrusResults.find(function);
    return found != s_papyrusResults.end() ? found->second : "papyrus script loaded, " + function + " not called";
}

// ---------------------------------------------------------------------------------------------------------- done

// What the framework's done callback and its mod events reported since the last "donereset", in order.
std::mutex s_doneMutex;
std::vector<std::string> s_done;
std::vector<std::string> s_modEvents;

void recordDone(const MRF_ReloadDone& done, void*)
{
    const std::scoped_lock lock(s_doneMutex);
    for (std::uint32_t i = 0; i < done.pathCount; ++i) {
        s_done.push_back(std::string("path ") + done.paths[i]);
    }
    for (std::uint32_t i = 0; i < done.referenceCount; ++i) {
        s_done.push_back(std::format("reference {:08X}", done.references[i]));
    }
    for (std::uint32_t i = 0; i < done.baseCount; ++i) {
        s_done.push_back(std::format("base {:08X}", done.bases[i]));
    }
}

class ModEventSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
    {
        if (event != nullptr && std::string_view(event->eventName.c_str()).starts_with("MRF_")) {
            const std::scoped_lock lock(s_doneMutex);
            s_modEvents.push_back(std::format("{}|{}|{:08X}", event->eventName.c_str(), event->strArg.c_str(),
                                              event->sender ? event->sender->GetFormID() : 0));
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---------------------------------------------------------------------------------------------------------- watch provider

// The test plugin as a watch provider, as a runtime patcher would be: it takes the watches of the paths "provide" lists,
// which it serves, and declines the rest. "servechange" serves a path new bytes and tells MRF, as the patcher would once
// it rebuilt a stream. "listen" has MRF_WatchFile report a file's changes.
std::mutex s_providerMutex;
std::unordered_set<std::string> s_providing; // Paths "provide" lists.
std::unordered_set<std::string> s_provided; // Paths MRF asked it to watch and it took, until MRF lets go of them.
std::vector<std::string> s_changes; // Files MRF_WatchFile reported, in order.

bool provideWatch(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    if (!s_providing.contains(lower(path))) {
        return false;
    }
    s_provided.insert(lower(path));
    return true;
}

void provideUnwatch(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    s_provided.erase(lower(path));
}

void recordChange(const char* path, void*)
{
    const std::scoped_lock lock(s_providerMutex);
    s_changes.emplace_back(path);
}

bool registerProvider()
{
    const auto fn = frameworkExport<MRF_RegisterWatchProviderFn>("MRF_RegisterWatchProvider");
    return fn && fn(provideWatch, provideUnwatch, nullptr);
}

std::string probeProvider(const std::unordered_set<std::string>& paths, const char* name)
{
    const std::scoped_lock lock(s_providerMutex);
    std::vector<std::string> sorted(paths.begin(), paths.end());
    std::ranges::sort(sorted);
    std::string text = name;
    for (const auto& path : sorted) {
        text += "\n  " + path;
    }
    return text;
}

std::string probeChanges()
{
    const std::scoped_lock lock(s_providerMutex);
    std::string text = "changes";
    for (const auto& path : s_changes) {
        text += "\n  " + path;
    }
    return text + std::format("\n  total {}", s_changes.size());
}

void listenForDone()
{
    if (const auto fn = frameworkExport<MRF_RegisterReloadDoneCallbackFn>("MRF_RegisterReloadDoneCallback")) {
        fn(recordDone, nullptr);
    }
    static ModEventSink sink;
    if (auto* const source = SKSE::GetModCallbackEventSource()) {
        source->AddEventSink(&sink);
    }
    std::ignore = registerProvider();
}

std::string probeRecorded(const char* name, const std::vector<std::string>& lines, const std::string& filter)
{
    const std::scoped_lock lock(s_doneMutex);
    std::string text = name;
    for (const auto& line : lines) {
        if (lower(line).find(lower(filter)) != std::string::npos) {
            text += "\n  " + line;
        }
    }
    return text + std::format("\n  total {}", lines.size());
}

// ---------------------------------------------------------------------------------------------------------- console

// Types a line in the console as its menu does: through the ExecuteCommand callback of the menu's delegate.
std::string typeInConsole(const std::string& line)
{
    auto* const ui = RE::UI::GetSingleton();
    const auto menu = ui ? ui->GetMenu(RE::Console::MENU_NAME) : nullptr;
    if (!menu || !menu->fxDelegate) {
        return "no console menu: open it first";
    }
    for (auto& entry : menu->fxDelegate->callbacks) {
        if (std::string_view(entry.first.c_str()) != "ExecuteCommand") {
            continue;
        }
        RE::GFxValue value;
        value.SetString(line.c_str());
        const RE::FxDelegateArgs args(RE::GFxValue(), entry.second.handler.get(), menu->uiMovie.get(), &value, 1);
        entry.second.callback(args);
        return "typed " + line;
    }
    return "the console menu has no ExecuteCommand callback";
}

// The game hour global: the calendar's day count stands still while the console pauses the game.
std::string probeGameHour()
{
    const auto* const calendar = RE::Calendar::GetSingleton();
    const auto* const hour = calendar ? calendar->gameHour : nullptr;
    return hour ? std::format("gamehour {:.2f}", hour->value) : "gamehour none";
}

// ---------------------------------------------------------------------------------------------------------- loose files

// Data next to the game's executable, through the file system the game sees (a mod manager's virtual one: a file
// written here lands in MO2's overwrite).
std::filesystem::path dataFolder()
{
    std::wstring executable(32768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size())));
    return std::filesystem::path(executable).parent_path() / "Data";
}

std::string writeLoose(const std::string& path, const std::string& file)
{
    const auto target = dataFolder() / lower(path);
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    std::filesystem::copy_file(file, target, std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return std::format("writeloose {} failed: {}", path, error.message());
    }
    return std::format("wrote {} ({} bytes)", path, std::filesystem::file_size(target, error));
}

std::string removeLoose(const std::string& path)
{
    const auto meshes = dataFolder() / "meshes";
    auto target = dataFolder() / lower(path);
    std::error_code error;
    if (!std::filesystem::remove(target, error)) {
        return std::format("removeloose {}: no file", path);
    }
    // The folders the write made, once empty; a folder with files stays.
    for (auto folder = target.parent_path(); folder != meshes && folder.has_parent_path(); folder = folder.parent_path()) {
        if (!std::filesystem::is_empty(folder, error) || !std::filesystem::remove(folder, error)) {
            break;
        }
    }
    return "removed " + path;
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

// A command line: the verb, then arguments separated by '|' (paths may hold spaces). A probe's kind is its first word.
struct Arguments {
    std::string rest;
    std::vector<std::string> parts;

    [[nodiscard]] const std::string& at(std::size_t index) const
    {
        static const std::string empty;
        return index < parts.size() ? parts[index] : empty;
    }
    [[nodiscard]] std::uint32_t id(std::size_t index) const { return parseID(at(index)); }
    [[nodiscard]] float number(std::size_t index, float fallback) const
    {
        return at(index).empty() ? fallback : std::stof(at(index));
    }
};

using Command = std::function<std::string(const Arguments&)>;

const std::map<std::string, std::pair<Command, const char*>>& commands();

const std::map<std::string, std::pair<Command, const char*>>& probes()
{
    static const std::map<std::string, std::pair<Command, const char*>> table {
        {"state", {[](const Arguments&) { return playerState(); }, "the player's cell, position and camera"}},
        {"ref", {[](const Arguments& a) { return probeRef(a.id(0)); }, "<ref>: 3D fingerprint, biped parts"}},
        {"firstperson", {[](const Arguments&) { return probeFirstPerson(); }, "the player's first-person 3D and parts"}},
        {"tex", {[](const Arguments& a) { return probeTextures(a.id(0)); }, "<ref>: texture paths of its shapes"}},
        {"face", {[](const Arguments& a) { return probeFace(a.id(0)); }, "<actor>: face shapes and textures"}},
        {"casting", {[](const Arguments& a) { return probeCasting(a.id(0)); }, "<actor>: casters and casting art"}},
        {"actors", {[](const Arguments& a) { return probeActors(a.number(0, 4096)); }, "[radius]: actors, process level, faces"}},
        {"nearby", {[](const Arguments& a) { return probeNearby(a.number(0, 4096), a.at(1)); }, "radius|[type or path filter]"}},
        {"material", {[](const Arguments& a) { return probeMaterial(a.number(0, 4096)); }, "[radius]: statics with a directional material"}},
        {"destructibles", {[](const Arguments& a) { return probeDestructibles(a.number(0, 4096)); }, "[radius]: destructible references"}},
        {"destructforms", {[](const Arguments&) { return probeDestructForms(); }, "bases with destruction stage models"}},
        {"forms", {[](const Arguments& a) { return probeForms(a.at(0), a.at(1)); }, "type|[path filter]: forms with models"}},
        {"form", {[](const Arguments& a) { return probeForm(a.id(0)); }, "<form>: model and spell effect models"}},
        {"weathers", {[](const Arguments&) { return probeWeathers(); }, "weathers with an aurora model"}},
        {"sky", {[](const Arguments&) { return probeSky(); }, "atmosphere, clouds, stars, aurora"}},
        {"water", {[](const Arguments&) { return probeWater(); }, "water templates and water references"}},
        {"pool", {[](const Arguments&) { return probePool(); }, "TES's pool of preloaded particle clones"}},
        {"poolpaths", {[](const Arguments&) { return probePoolPaths(); }, "the pool's masters by path (AE)"}},
        {"held", {[](const Arguments& a) { return probeHeld(a.at(0)); }, "<path>: database entry state without loading it (AE)"}},
        {"handleholders", {[](const Arguments& a) { return probeHandleHolders(a.at(0)); }, "<path>: handle lists that hold its entry (AE)"}},
        {"waterupdates", {[](const Arguments&) { return probeWaterUpdates(); }, "placeable water collision updates and their phantoms (AE)"}},
        {"masters", {[](const Arguments&) { return probeMasters(); }, "master particle systems"}},
        {"master", {[](const Arguments& a) { return probeMaster(a.at(0)); }, "<path>: the loaded master node"}},
        {"mapclouds", {[](const Arguments&) { return probeMapClouds(); }, "the world map's cloud bank"}},
        {"grass", {[](const Arguments&) { return probeAllGrass(); }, "grass types per loaded cell"}},
        {"lod", {[](const Arguments& a) { return probeLod(a.id(0), static_cast<std::int16_t>(std::stoi(a.at(1))), static_cast<std::int16_t>(std::stoi(a.at(2)))); }, "level|x|y: an LOD block"}},
        {"holders", {[](const Arguments& a) { return probeHolders(a.at(0)); }, "<path>: references whose 3D holds the master"}},
        {"entry", {[](const Arguments& a) { return probeEntry(a.at(0)); }, "<path>: database entry state and node"}},
        {"loaded", {[](const Arguments& a) { return probeLoaded(a.at(0)); }, "[filter]: MRF_ForEachLoadedModel"}},
        {"papyrus", {[](const Arguments& a) { return probePapyrus(a.at(0)); }, "[function]: what the last papyrus call of it returned, or whether the script loads"}},
        {"done", {[](const Arguments& a) { return probeRecorded("done", s_done, a.at(0)); }, "[filter]: what MRF_RegisterReloadDoneCallback reported since donereset"}},
        {"modevents", {[](const Arguments& a) { return probeRecorded("modevents", s_modEvents, a.at(0)); }, "[filter]: the MRF_ mod events since donereset, name|strArg|sender"}},
        {"gamehour", {[](const Arguments&) { return probeGameHour(); }, "the GameHour global"}},
        {"provided", {[](const Arguments&) { return probeProvider(s_provided, "provided"); }, "the paths MRF asked the test plugin's provider to watch, and it took"}},
        {"changes", {[](const Arguments&) { return probeChanges(); }, "the files MRF_WatchFile reported changed since changesreset"}},
        {"served", {[](const Arguments& a) { return std::format("served {} {}", lower(a.at(0)), s_originals.contains(lower(a.at(0))) ? "yes" : "no"); }, "<path>: whether serve or restore put the path in the resource registry, which outranks loose files"}},
        {"loose", {[](const Arguments& a) {
                       std::error_code error;
                       return std::format("loose {} {}", a.at(0), std::filesystem::exists(dataFolder() / lower(a.at(0)), error) ? "exists" : "none");
                   },
                   "<path>: whether a loose file is at Data\\<path>"}},
        {"audit", {[](const Arguments& a) { return probeAudit(a.at(0)); }, "[all]: held database entries the framework does not report"}},
        {"effects", {[](const Arguments& a) { return probeEffects(a.at(0)); }, "[filter]: playing art, shader and summon effects"}},
        {"animobjects", {[](const Arguments& a) { return probeAnimationObjects(a.at(0)); }, "[filter]: animation objects"}},
        {"projectile", {[](const Arguments& a) { return probeProjectile(a.id(0)); }, "<ref>: model files and muzzle flash"}},
        {"bodyparts", {[](const Arguments& a) { return probeBodyParts(a.id(0)); }, "<actor>: body part preload and limbs"}},
        {"find", {[](const Arguments& a) { return probeFind(a.at(0), a.at(1)); }, "<ref or all>|<name>: objects named so in 3D"}},
        {"headparts", {[](const Arguments& a) { return probeHeadParts(a.id(0)); }, "<actor>: head part models and facegen path"}},
        {"names", {[](const Arguments& a) { return probeNames(a.id(0)); }, "<ref>: every shape name in its 3D"}},
        {"unvisited", {[](const Arguments&) { return probeUnvisited(); }, "references with 3D the reload's walk does not visit"}},
        {"controls", {[](const Arguments&) { return probeControls(); }, "enabled controls, pauses and open menus"}},
        {"masterholders", {[](const Arguments& a) { return probeMasterHolders(a.at(0)); }, "<path>: what points at a master particle system (AE)"}},
        {"shaders", {[](const Arguments&) { return probeShaders(); }, "effect shaders with addon models"}},
        {"muzzleflashes", {[](const Arguments&) { return probeMuzzleFlashes(); }, "spells whose projectile has a muzzle flash"}},
        {"camerashake", {[](const Arguments&) { return probeCameraShake(); }, "the camera shake model and whether it is live (AE)"}},
        {"lockpickpreload", {[](const Arguments&) { return probeLockpickPreload(); }, "the preloaded lockpicking models (AE)"}},
        {"decapitation", {[](const Arguments& a) { return probeDecapitation(a.id(0)); }, "<actor>: its race's decapitation models and kept copies"}},
        {"buffer", {[](const Arguments&) { return probeBuffer(); }, "cells in TES's cell buffers"}},
        {"bone", {[](const Arguments& a) { return probeBone(a.id(0), a.at(1)); }, "<ref>|<node name>: its world position"}},
        {"place", {[](const Arguments& a) { return probePlace(a.id(0)); }, "<ref>: its position, its root's and its body's"}},
        {"bones", {[](const Arguments& a) { return probeBones(a.id(0)); }, "<ref>: its skeleton's root chain, local and world"}},
        {"particles", {[](const Arguments& a) { return probeParticles(a.at(0)); }, "[name]: playing impact particles"}},
        {"preview", {[](const Arguments&) { return probePreview(); }, "the inventory-style menus' item preview"}},
        {"arrows", {[](const Arguments& a) { return probeArrows(a.id(0), a.at(1)); }, "<actor>|[name]: arrows stuck in it"}},
        {"grabbed", {[](const Arguments&) { return probeGrabbed(); }, "what the player holds with the grab key"}},
        {"trientry", {[](const Arguments& a) { return probeTriEntry(a.at(0)); }, "<path>: the face morph database's entry (AE)"}},
        {"debris", {[](const Arguments& a) { return probeDebris(a.at(0)); }, "[name]: debris pieces playing"}},
        {"weaponblood", {[](const Arguments& a) { return probeWeaponBlood(a.id(0)); }, "<actor>: blood on its weapons"}},
        {"decals", {[](const Arguments& a) { return probeDecals(a.id(0)); }, "<ref>: simple decals on its 3D and detached ones"}},
        {"decalowners", {[](const Arguments&) { return probeDecalOwners(); }, "the references built decals are on"}},
        {"skindecals", {[](const Arguments& a) { return probeSkinDecals(a.id(0)); }, "<actor>: blood decals on its 3D"}},
    };
    return table;
}

const std::map<std::string, std::pair<Command, const char*>>& commands()
{
    static const std::map<std::string, std::pair<Command, const char*>> table {
        {"help", {[](const Arguments&) {
                      std::string text = "commands";
                      for (const auto& [verb, entry] : commands()) {
                          text += std::format("\n  {} {}", verb, entry.second);
                      }
                      for (const auto& [kind, entry] : probes()) {
                          text += std::format("\n  probe {} {}", kind, entry.second);
                      }
                      return text;
                  },
                  "lists the commands"}},
        {"serve", {[](const Arguments& a) { return serveFrom(a.at(0), a.at(1)); }, "<path>|<source path>: serve path with source's bytes"}},
        {"servefile", {[](const Arguments& a) { return serveFile(a.at(0), a.at(1)); }, "<path>|<file>: serve path with a file's bytes"}},
        {"restore", {[](const Arguments& a) {
                         const auto found = s_originals.find(lower(a.at(0)));
                         if (found == s_originals.end()) {
                             return std::string("not served");
                         }
                         serve(found->first, found->second);
                         return "restored " + found->first;
                     },
                     "<path>: serve the original bytes again"}},
        {"dump", {[](const Arguments& a) { return dumpTo(a.at(0), a.at(1)); }, "<path>|<file>: write the bytes the game reads"}},
        {"mesh", {[](const Arguments& a) {
                      const auto fn = frameworkExport<MRF_ReloadMeshFn>("MRF_ReloadMesh");
                      return std::format("MRF_ReloadMesh({}) = {}", a.at(0), fn && fn(a.at(0).c_str()));
                  },
                  "<path>: MRF_ReloadMesh"}},
        {"ref", {[](const Arguments& a) {
                     const auto fn = frameworkExport<MRF_ReloadReferenceFn>("MRF_ReloadReference");
                     return std::format("MRF_ReloadReference({}) = {}", a.at(0), fn && fn(a.id(0)));
                 },
                 "<ref>: MRF_ReloadReference"}},
        {"base", {[](const Arguments& a) {
                      const auto fn = frameworkExport<MRF_ReloadBaseFn>("MRF_ReloadBase");
                      return std::format("MRF_ReloadBase({}) = {}", a.at(0), fn && fn(a.id(0)));
                  },
                  "<form>: MRF_ReloadBase"}},
        {"watch", {[](const Arguments& a) {
                       const auto fn = frameworkExport<MRF_WatchMeshFn>("MRF_WatchMesh");
                       return std::format("MRF_WatchMesh({}) = {}", a.at(0), fn && fn(a.at(0).c_str()));
                   },
                   "<path>: MRF_WatchMesh"}},
        {"unwatch", {[](const Arguments& a) {
                         const auto fn = frameworkExport<MRF_UnwatchMeshFn>("MRF_UnwatchMesh");
                         return std::format("MRF_UnwatchMesh({}) = {}", a.at(0), fn && fn(a.at(0).c_str()));
                     },
                     "<path>: MRF_UnwatchMesh"}},
        {"watchref", {[](const Arguments& a) {
                          const auto fn = frameworkExport<MRF_WatchReferenceFn>("MRF_WatchReference");
                          return std::format("MRF_WatchReference({}) = {}", a.at(0), fn && fn(a.id(0)));
                      },
                      "<ref>: MRF_WatchReference"}},
        {"unwatchref", {[](const Arguments& a) {
                            const auto fn = frameworkExport<MRF_UnwatchReferenceFn>("MRF_UnwatchReference");
                            return std::format("MRF_UnwatchReference({}) = {}", a.at(0), fn && fn(a.id(0)));
                        },
                        "<ref>: MRF_UnwatchReference"}},
        {"watchbase", {[](const Arguments& a) {
                           const auto fn = frameworkExport<MRF_WatchBaseFn>("MRF_WatchBase");
                           return std::format("MRF_WatchBase({}) = {}", a.at(0), fn && fn(a.id(0)));
                       },
                       "<form>: MRF_WatchBase"}},
        {"unwatchbase", {[](const Arguments& a) {
                             const auto fn = frameworkExport<MRF_UnwatchBaseFn>("MRF_UnwatchBase");
                             return std::format("MRF_UnwatchBase({}) = {}", a.at(0), fn && fn(a.id(0)));
                         },
                         "<form>: MRF_UnwatchBase"}},
        {"provide", {[](const Arguments& a) {
                         const std::scoped_lock lock(s_providerMutex);
                         s_providing.insert(lower(a.at(0)));
                         return "providing " + lower(a.at(0));
                     },
                     "<path>: the provider takes watches of the path (serve it too)"}},
        {"unprovide", {[](const Arguments& a) {
                           const std::scoped_lock lock(s_providerMutex);
                           s_providing.erase(lower(a.at(0)));
                           return "not providing " + lower(a.at(0));
                       },
                       "<path>: the provider declines watches of the path again"}},
        {"providerstop", {[](const Arguments&) {
                              const auto fn = frameworkExport<MRF_UnregisterWatchProviderFn>("MRF_UnregisterWatchProvider");
                              return std::format("MRF_UnregisterWatchProvider = {}", fn && fn(provideWatch, nullptr));
                          },
                          "unregisters the test plugin's watch provider"}},
        {"providerstart", {[](const Arguments&) { return std::format("MRF_RegisterWatchProvider = {}", registerProvider()); }, "registers it again"}},
        {"servechange", {[](const Arguments& a) {
                             const auto served = serveFrom(a.at(0), a.at(1));
                             const auto fn = frameworkExport<MRF_NotifyStreamChangedFn>("MRF_NotifyStreamChanged");
                             return std::format("{}\nMRF_NotifyStreamChanged({}) = {}", served, a.at(0), fn && fn(a.at(0).c_str()));
                         },
                         "<path>|<source>: serves the path the source's bytes and calls MRF_NotifyStreamChanged"}},
        {"listen", {[](const Arguments& a) {
                        const auto fn = frameworkExport<MRF_WatchFileFn>("MRF_WatchFile");
                        return std::format("MRF_WatchFile({}) = {}", a.at(0), fn && fn(a.at(0).c_str(), recordChange, nullptr));
                    },
                    "<path>: MRF_WatchFile, recording its changes for probe changes"}},
        {"unlisten", {[](const Arguments& a) {
                          const auto fn = frameworkExport<MRF_UnwatchFileFn>("MRF_UnwatchFile");
                          return std::format("MRF_UnwatchFile({}) = {}", a.at(0), fn && fn(a.at(0).c_str(), recordChange, nullptr));
                      },
                      "<path>: MRF_UnwatchFile"}},
        {"changesreset", {[](const Arguments&) {
                              const std::scoped_lock lock(s_providerMutex);
                              s_changes.clear();
                              return std::string("changes reset");
                          },
                          "forgets the changes MRF_WatchFile reported"}},
        {"donestop", {[](const Arguments&) {
                          const auto fn = frameworkExport<MRF_UnregisterReloadDoneCallbackFn>("MRF_UnregisterReloadDoneCallback");
                          return std::format("MRF_UnregisterReloadDoneCallback = {}", fn && fn(recordDone, nullptr));
                      },
                      "unregisters the done callback probe done reads"}},
        {"donestart", {[](const Arguments&) {
                           const auto fn = frameworkExport<MRF_RegisterReloadDoneCallbackFn>("MRF_RegisterReloadDoneCallback");
                           return std::format("MRF_RegisterReloadDoneCallback = {}", fn && fn(recordDone, nullptr));
                       },
                       "registers it again"}},
        {"donereset", {[](const Arguments&) {
                           const std::scoped_lock lock(s_doneMutex);
                           s_done.clear();
                           s_modEvents.clear();
                           return std::string("done reset");
                       },
                       "forgets what the done callback and the mod events reported"}},
        {"consoletype", {[](const Arguments& a) { return typeInConsole(a.rest); }, "<line>: types the line in the open console, through its menu; mrf logs what it prints"}},
        {"writeloose", {[](const Arguments& a) { return writeLoose(a.at(0), a.at(1)); }, "<path>|<file>: copies a local file to Data\\<path>"}},
        {"removeloose", {[](const Arguments& a) { return removeLoose(a.at(0)); }, "<path>: removes Data\\<path> and the folders it leaves empty"}},
        {"setmodel", {[](const Arguments& a) {
                          auto* const form = RE::TESForm::LookupByID(a.id(0));
                          auto* const model = form ? form->As<RE::TESModel>() : nullptr;
                          if (model == nullptr) {
                              return std::string("setmodel: no form with a model");
                          }
                          const std::string old = model->GetModel() ? model->GetModel() : "";
                          model->SetModel(a.at(1).c_str());
                          return std::format("setmodel {:08X} {} (was {})", form->GetFormID(), a.at(1), old);
                      },
                      "<form>|<model>: sets the form's model path, relative to meshes\\ as records spell it"}},
        {"papyrus", {[](const Arguments& a) { return callPapyrus(a.at(0), a.at(1)); },
                     "<function>|<argument>: calls MeshReloadFramework.<function> through the VM; probe papyrus reads what it returned"}},
        {"console", {[](const Arguments& a) {
                         console(a.rest);
                         return "console " + a.rest;
                     },
                     "<command>: run a console command (selected reference: the player)"}},
        {"load", {[](const Arguments& a) {
                      RE::BGSSaveLoadManager::GetSingleton()->Load(a.at(0).c_str());
                      return "load " + a.at(0);
                  },
                  "<save name>: load a save"}},
        {"menu", {[](const Arguments& a) {
                      showMenu(a.at(1), a.at(0) == "open");
                      return "menu " + a.at(0) + " " + a.at(1);
                  },
                  "open|close|<menu name>"}},
        {"camera", {[](const Arguments& a) {
                        auto* const camera = RE::PlayerCamera::GetSingleton();
                        const bool isDone = a.at(0) == "first" ? camera->ForceFirstPerson() : camera->ForceThirdPerson();
                        return std::format("camera {} = {}", a.at(0), isDone);
                    },
                    "first|third"}},
        {"cast", {[](const Arguments& a) { return cast(a.id(0), a.id(1)); }, "<spell>|<target>: the player casts at once"}},
        {"castfrom", {[](const Arguments& a) { return castAt(a.parts); }, "<spell>|<caster>|<target>"}},
        {"equipspell", {[](const Arguments& a) { return equipSpell(a.parts); }, "<spell>|<actor>|left or right"}},
        {"setcastingart", {[](const Arguments& a) { return setCastingArt(a.parts); }, "<actor>|<caster index>|<art>"}},
        {"draw", {[](const Arguments& a) {
                      auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                      if (actor == nullptr) {
                          return std::string("no actor");
                      }
                      actor->DrawWeaponMagicHands(a.at(1) == "1");
                      return "draw " + a.at(0) + " " + a.at(1);
                  },
                  "<actor>|1 or 0 (has no effect on the player)"}},
        {"movemiddle", {[](const Arguments& a) { return moveProcess(a.id(0), false); }, "<actor>: Actor::MoveToMiddleHigh"}},
        {"movelow", {[](const Arguments& a) {
                         auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                         if (actor == nullptr) {
                             return std::string("no actor");
                         }
                         const bool result = actor->MovetoLow();
                         auto* const process = actor->GetActorRuntimeData().currentProcess;
                         return std::format("move {:08X} low = {} level now {} high {} 3D {}", a.id(0), result,
                                            process ? static_cast<int>(process->processLevel.get()) : -1, process && process->high != nullptr,
                                            actor->Get3D() != nullptr);
                     },
                     "<actor>: Actor::MovetoLow"}},
        {"movehigh", {[](const Arguments& a) { return moveProcess(a.id(0), true); }, "<actor>: Actor::MoveToHigh"}},
        {"decapitate", {[](const Arguments& a) {
                            auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                            return std::format("decapitate = {}", actor != nullptr && actor->Decapitate());
                        },
                        "<actor>: Actor::Decapitate"}},
        {"shot", {[](const Arguments& a) { return screenshot(a.at(0)); }, "<file>: save the back buffer"}},
        {"spawnparticle", {[](const Arguments& a) {
                               // As an impact places its particle (1.7.99 0x1404AEAF0): in the player's cell, at the player.
                               // With no flags the particle shows the model database's master itself while only it holds it.
                               auto* const player = RE::PlayerCharacter::GetSingleton();
                               auto* const cell = player != nullptr ? player->GetParentCell() : nullptr;
                               if (cell == nullptr) {
                                   return std::string("no cell");
                               }
                               static std::vector<std::string> names; // The particle keeps the name until it attaches.
                               names.push_back(meshPath(a.at(0)).substr(7));
                               auto position = player->GetPosition();
                               position.z += 80;
                               auto* const particle = RE::BSTempEffectParticle::Spawn(cell, a.number(1, 10), names.back().c_str(),
                                                                                       RE::NiPoint3 {}, position, 1.0F, 0, nullptr);
                               return std::format("spawned {:p}", static_cast<void*>(particle));
                           },
                           "<path>|[seconds]: an impact particle at the player"}},
        {"spawndebris", {[](const Arguments& a) {
                             // As BGSDebris::Spawn places a piece with a body (1.7.99 0x14025ED00), through the
                             // constructor that takes a rotation (0x1404AA3D0): at the player, still, uncounted.
                             auto* const player = RE::PlayerCharacter::GetSingleton();
                             auto* const cell = player != nullptr ? player->GetParentCell() : nullptr;
                             if (cell == nullptr) {
                                 return std::string("no cell");
                             }
                             static std::vector<std::unique_ptr<std::string>> names; // The debris keeps the pointer.
                             names.push_back(std::make_unique<std::string>(meshPath(a.at(0)).substr(7)));
                             using Fn = RE::BSTempEffectDebris* (*)(RE::BSTempEffectDebris*, RE::TESObjectCELL*, float, const char*,
                                                                    RE::TESObjectREFR*, const RE::NiPoint3*, const RE::NiMatrix3*,
                                                                    const RE::NiPoint3*, const RE::NiPoint3*, float, bool, bool);
                             static const REL::Relocation<Fn> construct {REL::ID(30026)};
                             auto position = player->GetPosition();
                             position.z += 120;
                             const RE::NiMatrix3 rotation;
                             const RE::NiPoint3 still;
                             auto* const memory = static_cast<RE::BSTempEffectDebris*>(RE::malloc(0x48));
                             construct(memory, cell, a.number(1, 30), names.back()->c_str(), nullptr, &position, &rotation, &still,
                                       &still, 1.0F, false, false);
                             return std::format("spawned {:p} 3D {}", static_cast<void*>(memory), name(memory->debris3D.get()));
                         },
                         "<path>|[seconds]: a debris piece with a body above the player (AE)"}},
        {"weaponblood", {[](const Arguments& a) {
                             // As a hit puts blood on the attacker's weapon (1.7.99 0x14069F280): the blood effect for
                             // each weapon part the actor shows, and the alpha added.
                             auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                             if (actor == nullptr) {
                                 return std::string("no actor");
                             }
                             using GetFn = RE::BSTempEffectWeaponBlood* (*)(RE::NiAVObject*);
                             using AddFn = void (*)(RE::BSTempEffectWeaponBlood*, float);
                             static const REL::Relocation<GetFn> getOrCreate {REL::ID(30153)};
                             static const REL::Relocation<AddFn> addBlood {REL::ID(30157)};
                             for (const bool isFirstPerson : {false, true}) {
                                 const auto& biped = actor->GetBiped(isFirstPerson);
                                 if (!biped) {
                                     continue;
                                 }
                                 for (auto& object : biped->objects) {
                                     if (object.partClone && object.item != nullptr && object.item->Is(RE::FormType::Weapon)) {
                                         if (auto* const effect = getOrCreate(object.partClone.get())) {
                                             addBlood(effect, a.number(1, 0.8F));
                                         }
                                     }
                                 }
                             }
                             return probeWeaponBlood(a.id(0));
                         },
                         "<actor>|[alpha]: blood on the weapons it shows (AE)"}},
        {"kill", {[](const Arguments& a) {
                      // Actor::KillImmediate: dead at once, without a death animation, as the console's kill on a
                      // selected actor ends. A script compiled on the player does not reach another actor's kill.
                      auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                      if (actor == nullptr) {
                          return std::string("no actor");
                      }
                      actor->KillImmediate();
                      return std::format("kill {:08X} dead {}", actor->GetFormID(), actor->IsDead());
                  },
                  "<actor>: Actor::KillImmediate"}},
        {"disable", {[](const Arguments& a) {
                         auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a.id(0));
                         if (reference == nullptr) {
                             return std::string("no reference");
                         }
                         reference->Disable();
                         return std::format("disable {:08X} 3D {}", reference->GetFormID(), reference->Get3D() != nullptr);
                     },
                     "<ref>: TESObjectREFR::Disable"}},
        {"enable", {[](const Arguments& a) {
                        auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a.id(0));
                        if (reference == nullptr) {
                            return std::string("no reference");
                        }
                        reference->Enable(false);
                        return std::format("enable {:08X} 3D {}", reference->GetFormID(), reference->Get3D() != nullptr);
                    },
                    "<ref>: TESObjectREFR::Enable"}},
        {"knock", {[](const Arguments& a) {
                       // As Papyrus PushActorAway knocks an actor into its ragdoll: from a point beside the player.
                       auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                       auto* const process = actor != nullptr ? actor->GetActorRuntimeData().currentProcess : nullptr;
                       auto* const player = RE::PlayerCharacter::GetSingleton();
                       if (process == nullptr || player == nullptr) {
                           return std::string("no actor with a process");
                       }
                       const auto from = player->GetPosition();
                       process->KnockExplosion(actor, from, a.number(1, 2.0F));
                       return std::format("knock {:08X}", actor->GetFormID());
                   },
                   "<actor>|[force]: knocked into its ragdoll, away from the player"}},
        {"resurrect", {[](const Arguments& a) {
                           // Actor::Resurrect, keeping the inventory and attaching the 3D again, as the console's does.
                           auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                           if (actor == nullptr) {
                               return std::string("no actor");
                           }
                           if (actor->IsDead()) {
                               actor->Resurrect(false, true);
                           }
                           return std::format("resurrect {:08X} dead {}", actor->GetFormID(), actor->IsDead());
                       },
                       "<actor>: Actor::Resurrect"}},
        {"bloodhit", {[](const Arguments& a) {
                          // An arrow hit, as a bow's release launches one (Projectile::LaunchArrow): from 80 units out on
                          // the line from the player's head to the actor's spine, so its impact on the actor's skin leaves
                          // blood where it hits. Shot at a corpse, it starts no fight.
                          auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                          auto* const ammo = RE::TESForm::LookupByID<RE::TESAmmo>(a.id(1));
                          auto* const bow = RE::TESForm::LookupByID<RE::TESObjectWEAP>(a.id(2));
                          auto* const player = RE::PlayerCharacter::GetSingleton();
                          auto* const root = actor != nullptr ? actor->Get3D(false) : nullptr;
                          auto* const playerRoot = player != nullptr ? player->Get3D(false) : nullptr;
                          if (root == nullptr || playerRoot == nullptr || ammo == nullptr || bow == nullptr) {
                              return std::string("no actor with 3D, ammo or bow");
                          }
                          const auto* const from = playerRoot->GetObjectByName("NPC Head [Head]");
                          const auto* const to = root->GetObjectByName(a.at(3).empty() ? "NPC Spine2 [Spn2]" : a.at(3));
                          if (from == nullptr || to == nullptr) {
                              return std::string("no head or spine node");
                          }
                          auto direction = to->world.translate - from->world.translate;
                          direction.Unitize();
                          const auto origin = to->world.translate - direction * 80.0F;
                          // A projectile flies along (sin z cos x, cos z cos x, -sin x).
                          const RE::Projectile::ProjectileRot angles {.x = std::asin(-direction.z), .z = std::atan2(direction.x, direction.y)};
                          RE::ProjectileHandle handle;
                          RE::Projectile::LaunchArrow(&handle, player, ammo, bow, origin, angles);
                          return std::format("arrow {} ", static_cast<bool>(handle.get())) + probeSkinDecals(a.id(0));
                      },
                      "<actor>|<ammo>|<bow>|[bone]: an arrow shot into a bone (its spine), for blood on it"}},
        {"decal", {[](const Arguments& a) {
                       // As an impact places a decal (1.7.99 0x140642700) with the first impact data that has a decal
                       // texture set: on the reference's 3D, on the faces looking up near the middle of its bound.
                       auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a.id(0));
                       auto* const root = reference != nullptr ? reference->Get3D() : nullptr;
                       auto* const manager = RE::BGSDecalManager::GetSingleton();
                       auto* const data = RE::TESDataHandler::GetSingleton();
                       if (root == nullptr || manager == nullptr || data == nullptr) {
                           return std::string("no reference with 3D");
                       }
                       const RE::BGSImpactData* impact = nullptr;
                       for (const auto* const form : data->GetFormArray<RE::BGSImpactData>()) {
                           if (form != nullptr && form->decalTextureSet != nullptr && form->dData.data.decalMaxWidth > 0) {
                               impact = form;
                               break;
                           }
                       }
                       if (impact == nullptr) {
                           return std::string("no impact data with a decal");
                       }
                       const auto& decal = impact->dData.data;
                       RE::DECAL_CREATION_DATA creation;
                       creation.origin = root->worldBound.center;
                       creation.direction = RE::NiPoint3 {0, 0, 1};
                       creation.avObj = RE::NiPointer<RE::NiAVObject>(root);
                       creation.texSet = impact->decalTextureSet;
                       creation.texSet2 = impact->decalTextureSet2;
                       creation.width = a.number(1, 128);
                       creation.height = creation.width;
                       creation.depth = std::max(root->worldBound.radius * 2.0F, 64.0F);
                       creation.parentCell = reference->GetParentCell();
                       creation.parallaxScale = decal.parallaxScale;
                       creation.shininess = decal.shininess;
                       creation.angleThreshold = 60.0F;
                       creation.colorR = decal.color.red / 255.0F;
                       creation.colorG = decal.color.green / 255.0F;
                       creation.colorB = decal.color.blue / 255.0F;
                       creation.unkB4 = (decal.flags & RE::DECAL_DATA_DATA::kNoSubtextures) != 0 ? 0xFF : 0;
                       creation.parallax = (decal.flags & RE::DECAL_DATA_DATA::kParallax) != 0 ? 1 : 0;
                       creation.alphaTesting = (decal.flags & RE::DECAL_DATA_DATA::kAlphaTesting) != 0 ? 1 : 0;
                       creation.alphaBlending = (decal.flags & RE::DECAL_DATA_DATA::kAlphaBlending) != 0 ? 1 : 0;
                       creation.parallaxPasses = static_cast<std::uint8_t>(decal.parallaxPasses);
                       creation.unkBB = 1;
                       manager->ApplyDecal(creation, true, nullptr);
                       return std::format("impact {:08X} ", impact->GetFormID()) + probeDecals(a.id(0));
                   },
                   "<ref>|[width]: a decal on its 3D, as an impact places one"}},
        {"showpreview", {[](const Arguments& a) {
                             // As the menu's selection does: the player's inventory entry of the object.
                             auto* const object = RE::TESForm::LookupByID<RE::TESBoundObject>(a.id(0));
                             auto* const manager = RE::Inventory3DManager::GetSingleton();
                             auto* const changes = RE::PlayerCharacter::GetSingleton()->GetInventoryChanges();
                             if (object == nullptr || manager == nullptr || changes == nullptr || changes->entryList == nullptr) {
                                 return std::string("no object, preview or inventory");
                             }
                             for (auto* const entry : *changes->entryList) {
                                 if (entry != nullptr && entry->object == object) {
                                     manager->LoadInventoryItem(entry);
                                     return probePreview();
                                 }
                             }
                             return std::string("the player does not carry it");
                         },
                         "<form>: the inventory preview shows it"}},
        {"push", {[](const Arguments& a) {
                      // Sets the velocity of every body of the reference, in game units a second, waking them. A
                      // body the cell keeps fixed until something touches it is made dynamic first, through the call
                      // InitHavok makes for a reference that starts dynamic (1.7.99 0x1402E9590).
                      auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a.id(0));
                      auto* const root = reference != nullptr ? reference->Get3D() : nullptr;
                      const auto bodies = root != nullptr ? rigidBodies(root) : std::vector<RE::bhkRigidBody*>();
                      if (bodies.empty()) {
                          return std::string("no reference with a body");
                      }
                      const auto isMovable = [](RE::bhkRigidBody* body) -> bool {
                          const auto* const rigid = body->GetRigidBody();
                          const auto type = rigid != nullptr ? rigid->motion.type.get() : RE::hkpMotion::MotionType::kInvalid;
                          return type == RE::hkpMotion::MotionType::kDynamic || type == RE::hkpMotion::MotionType::kSphereInertia
                                 || type == RE::hkpMotion::MotionType::kBoxInertia;
                      };
                      if (!std::ranges::all_of(bodies, isMovable)) {
                          root->SetMotionType(RE::hkpMotion::MotionType::kDynamic, true, true, true);
                      }
                      const RE::hkVector4 velocity(a.number(1, 0) * GAME_TO_HAVOK, a.number(2, 0) * GAME_TO_HAVOK, a.number(3, 0) * GAME_TO_HAVOK, 0);
                      for (auto* const body : bodies) {
                          body->SetLinearVelocity(velocity);
                      }
                      return probePlace(reference->GetFormID());
                  },
                  "<ref>|<x>|<y>|<z>: sets its bodies' velocity"}},
        {"grab", {[](const Arguments& a) {
                      // The core grab a save load calls (1.7.99 0x1407523D0): a normal grab at a distance.
                      auto* const reference = RE::TESForm::LookupByID<RE::TESObjectREFR>(a.id(0));
                      if (reference == nullptr || reference->Get3D() == nullptr) {
                          return std::string("no reference with 3D");
                      }
                      // The grab lets go of a body far from the point it holds it at (1.7.99 0x140753320), so the
                      // object is put there first: in front of the camera at the distance.
                      const auto distance = a.number(1, 120);
                      auto* const camera = RE::PlayerCamera::GetSingleton();
                      if (camera != nullptr && camera->cameraRoot) {
                          const auto& world = camera->cameraRoot->world;
                          const RE::NiPoint3 forward {world.rotate.entry[0][1], world.rotate.entry[1][1], world.rotate.entry[2][1]};
                          reference->SetPosition(world.translate + forward * distance);
                          reference->Update3DPosition(true); // The body follows, as at a warp.
                      }
                      using Fn = void (*)(RE::PlayerCharacter*, RE::TESObjectREFR*, std::uint32_t, float, bool);
                      static const REL::Relocation<Fn> grab {REL::ID(40555)};
                      grab(RE::PlayerCharacter::GetSingleton(), reference, 1, distance, false);
                      return probeGrabbed();
                  },
                  "<ref>|[distance]: the player grabs it (AE)"}},
        {"attacharrow", {[](const Arguments& a) {
                             // As an arrow impact on an actor (1.7.99 0x1407F4140): a clone of the projectile's model, its
                             // collision gone, on a bone, kept in the actor's ExtraAttachedArrows3D (0x140172460).
                             auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                             auto* const projectile = RE::TESForm::LookupByID<RE::BGSProjectile>(a.id(1));
                             auto* const root = actor != nullptr ? actor->Get3D(false) : nullptr;
                             auto* const bone = root != nullptr ? root->GetObjectByName(RE::BSFixedString("NPC Spine2 [Spn2]")) : nullptr;
                             if (bone == nullptr || bone->AsNode() == nullptr || projectile == nullptr || projectile->GetModel() == nullptr) {
                                 return std::string("no actor bone or projectile model");
                             }
                             RE::NiPointer<RE::NiNode> master;
                             if (RE::BSModelDB::Demand(projectile->GetModel(), master, {}) != RE::BSResource::ErrorCode::kNone || !master) {
                                 return std::string("the projectile's model did not load");
                             }
                             RE::NiPointer<RE::NiAVObject> arrow(netimmerse_cast<RE::NiAVObject*>(master->Clone()));
                             std::vector<RE::NiAVObject*> pending {arrow.get()};
                             while (!pending.empty()) {
                                 auto* const object = pending.back();
                                 pending.pop_back();
                                 object->collisionObject.reset();
                                 if (auto* const node = object->AsNode()) {
                                     for (auto& child : node->GetChildren()) {
                                         if (child) {
                                             pending.push_back(child.get());
                                         }
                                     }
                                 }
                             }
                             bone->AsNode()->AttachChild(arrow.get(), true);
                             RE::NiUpdateData update;
                             arrow->Update(update);
                             using Fn = void (*)(RE::ExtraDataList*, RE::NiPointer<RE::NiAVObject>*, RE::BGSProjectile*);
                             static const REL::Relocation<Fn> add {REL::ID(12038)};
                             add(&actor->extraList, &arrow, projectile);
                             return probeArrows(actor->GetFormID(), "");
                         },
                         "<actor>|<projectile>: an arrow of the projectile stuck in its spine (AE)"}},
        {"dismount", {[](const Arguments& a) {
                          // The native behind Papyrus Actor.Dismount (1.7.99 0x1406AC000).
                          auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                          if (actor == nullptr) {
                              return std::string("no actor");
                          }
                          static const REL::Relocation<bool (*)(RE::Actor*)> dismount {REL::ID(37906)};
                          return std::format("dismount = {}", dismount(actor));
                      },
                      "<actor>: Actor.Dismount (AE)"}},
        {"shake", {[](const Arguments& a) {
                       auto* const player = RE::PlayerCharacter::GetSingleton();
                       if (player == nullptr) {
                           return std::string("no player");
                       }
                       RE::ShakeCamera(a.number(0, 0.5F), player->GetPosition(), a.number(1, 0.5F));
                       return std::format("shake {} {}", a.at(0), a.at(1));
                   },
                   "<strength>|<seconds>: Misc::ShakeCamera at the player"}},
        {"button", {[](const Arguments& a) {
                        // Queued as the input devices queue theirs, so the game's handlers see a real press whatever
                        // window has the focus: value 1 and no time held is a press, value 0 a release.
                        auto* const queue = RE::BSInputEventQueue::GetSingleton();
                        if (queue == nullptr) {
                            return std::string("no input queue");
                        }
                        const auto device = a.at(0) == "mouse" ? RE::INPUT_DEVICE::kMouse : RE::INPUT_DEVICE::kKeyboard;
                        const RE::BSFixedString userEvent(a.at(4));
                        queue->AddButtonEvent(device, static_cast<std::int32_t>(std::stoul(a.at(1), nullptr, 0)),
                                              a.number(2, 1), a.number(3, 0), userEvent);
                        return std::format("button {} {} {} {} '{}'", a.at(0), a.at(1), a.at(2), a.at(3), a.at(4));
                    },
                    "keyboard or mouse|<id code>|<value>|<seconds held>|<user event>: queue a button event"}},
        {"control", {[](const Arguments& a) {
                         // Hands a button event to one of the player's control handlers, as the input dispatch does.
                         auto* const controls = RE::PlayerControls::GetSingleton();
                         if (controls == nullptr) {
                             return std::string("no player controls");
                         }
                         const auto& kind = a.at(0);
                         RE::PlayerInputHandler* handler = nullptr;
                         if (kind == "ready") {
                             handler = controls->readyWeaponHandler;
                         } else if (kind == "attack") {
                             handler = controls->attackBlockHandler;
                         } else if (kind == "activate") {
                             handler = controls->activateHandler;
                         } else if (kind == "move") {
                             handler = controls->movementHandler;
                         } else if (kind == "sneak") {
                             handler = controls->sneakHandler;
                         }
                         if (handler == nullptr) {
                             return "no handler " + kind;
                         }
                         const auto device = a.at(1) == "mouse" ? RE::INPUT_DEVICE::kMouse : RE::INPUT_DEVICE::kKeyboard;
                         auto* const event = RE::ButtonEvent::Create(device, RE::BSFixedString(a.at(5)),
                                                                     static_cast<std::uint32_t>(std::stoul(a.at(2), nullptr, 0)),
                                                                     a.number(3, 1), a.number(4, 0));
                         if (event == nullptr) {
                             return std::string("no event");
                         }
                         handler->ProcessButton(event, &controls->data);
                         RE::free(event);
                         return std::format("control {} {} {} {} {}", kind, a.at(2), a.at(3), a.at(4), a.at(5));
                     },
                     "ready|attack|activate|move|sneak|<device>|<id code>|<value>|<seconds held>|<user event>"}},
    };
    return table;
}

std::string run(const std::string& line)
{
    std::istringstream stream(line);
    std::string verb;
    stream >> verb;
    std::string rest;
    std::getline(stream, rest);
    if (!rest.empty() && rest.front() == ' ') {
        rest.erase(0, 1);
    }
    if (verb == "probe") {
        const auto space = rest.find(' ');
        const auto kind = rest.substr(0, space);
        const auto found = probes().find(kind);
        if (found == probes().end()) {
            return "unknown probe " + kind;
        }
        const auto tail = space == std::string::npos ? std::string() : rest.substr(space + 1);
        return found->second.first({.rest = tail, .parts = split(tail)});
    }
    const auto found = commands().find(verb);
    if (found == commands().end()) {
        return "unknown " + line;
    }
    return found->second.first({.rest = rest, .parts = split(rest)});
}

std::atomic<bool> s_isDataLoaded = false;

void poll()
{
    std::error_code error;
    std::filesystem::create_directories(folder(), error);
    const auto commandFile = folder() / "commands.txt";
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!s_isDataLoaded || !std::filesystem::exists(commandFile, error)) {
            continue;
        }
        const auto taken = folder() / "commands.taken";
        std::filesystem::rename(commandFile, taken, error);
        if (error) {
            continue;
        }
        std::vector<std::string> lines;
        {
            std::ifstream file(taken);
            for (std::string line; std::getline(file, line);) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (!line.empty()) {
                    lines.push_back(line);
                }
            }
        }
        std::filesystem::remove(taken, error);
        SKSE::GetTaskInterface()->AddTask([lines] {
            for (const auto& line : lines) {
                std::string result;
                try {
                    result = run(line);
                } catch (const std::exception& exception) {
                    result = std::string("exception ") + exception.what();
                }
                out("> " + line + "\n" + result);
            }
            out("@done");
        });
    }
}

void onMessage(SKSE::MessagingInterface::Message* message)
{
    if (message == nullptr) {
        return;
    }
    if (message->type == SKSE::MessagingInterface::kDataLoaded) {
        listenForDone();
        s_isDataLoaded = true;
        out("@dataLoaded");
    } else if (message->type == SKSE::MessagingInterface::kPostLoadGame) {
        out(std::format("@postLoadGame {}", message->data != nullptr));
    }
}

}

SKSEPluginInfo(.Version = REL::Version {0, 1, 0, 0}, .Name = "MRFTest", .Author = "MeshReloadFramework tests",
               .StructCompatibility = SKSE::StructCompatibility::Independent,
               .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

    SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    const auto logs = SKSE::log::log_directory();
    s_folder = (logs ? *logs : std::filesystem::temp_directory_path()) / "MRFTest";
    std::error_code error;
    std::filesystem::create_directories(s_folder, error);
    std::filesystem::remove(s_folder / "results.txt", error);
    std::filesystem::remove(s_folder / "commands.txt", error);
    out("@loaded");
    SKSE::GetMessagingInterface()->RegisterListener(onMessage);
    std::thread(poll).detach();
    return true;
}
// NOLINTEND
