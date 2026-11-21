#include "PCH.h"

#include "Paths.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>

namespace MRF::Paths {

namespace {

    // BSResource's resolve of a path to its stream (SE 68484, AE 69839); nothing is opened.
    using ResolvePathFn = std::uint32_t (*)(const char* path,
                                            RE::BSTSmartPointer<RE::BSResource::Stream>& stream,
                                            bool isWritable,
                                            RE::BSResource::Location* location);

}

auto normalize(std::string_view model) -> std::string
{
    std::string path(model);
    std::ranges::replace(path, '/', '\\');
    std::ranges::transform(path, path.begin(), [](char c) -> char {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    while (path.starts_with('\\') || path.starts_with(".\\")) {
        path.erase(0, path.starts_with('\\') ? 1 : 2);
    }

    if (!path.empty() && !path.starts_with("meshes\\")) {
        path.insert(0, "meshes\\");
    }
    return path;
}

auto model(const RE::TESModel& model,
           bool isWeightCounterpart) -> std::string
{
    const auto* const name = model.GetModel();
    auto path = normalize(name != nullptr ? name : "");
    if (!isWeightCounterpart) {
        return path;
    }

    for (const auto& [from, to] : {std::pair {"_0.nif", "_1.nif"}, std::pair {"_1.nif", "_0.nif"}}) {
        if (path.ends_with(from)) {
            return path.replace(path.size() - 6, 6, to);
        }
    }
    return {};
}

auto facegen(const RE::TESNPC& npc) -> std::string
{
    const auto* const file = npc.GetFile(0);
    if (file == nullptr) {
        return {};
    }

    const bool isLight = file->IsLight();
    const auto formID = npc.GetFormID() & (isLight ? 0xFFFU : 0xFFFFFFU);
    return normalize(
        std::format(R"(actors\character\facegendata\facegeom\{}\{:08X}.nif)", file->GetFilename(), formID));
}

auto referenceModel(RE::TESObjectREFR& reference) -> RE::TESModel*
{
    if (const auto* const swap = reference.extraList.GetByType<RE::ExtraModelSwap>();
        (swap != nullptr) && swap->modelSwap != nullptr) {
        return swap->modelSwap;
    }

    auto* const base = reference.GetBaseObject();
    if (base == nullptr || base->Is(RE::FormType::NPC)) {
        return nullptr;
    }
    if (auto* const model = base->As<RE::TESModel>()) {
        return model;
    }

    // An armor shows the female world model when a female NPC owns the reference and it has one (1.7.99 0x1401DF750).
    auto* const biped = base->As<RE::TESBipedModelForm>();
    if (biped == nullptr) {
        return nullptr;
    }

    const auto* const owner = reference.GetOwner();
    const auto* const npc = owner != nullptr ? owner->As<RE::TESNPC>() : nullptr;
    auto& female = biped->worldModels[RE::TESBipedModelForm::Sexes::kFemale];
    if (npc != nullptr && npc->IsFemale() && !female.model.empty()) {
        return &female;
    }
    return &biped->worldModels[RE::TESBipedModelForm::Sexes::kMale];
}

auto exists(const std::string& path) -> bool
{
    static const REL::Relocation<ResolvePathFn> resolvePath {REL::RelocationID(68484, 69839)};
    RE::BSTSmartPointer<RE::BSResource::Stream> stream; // NOLINT(misc-const-correctness): the resolve fills it.
    return static_cast<RE::BSResource::ErrorCode>(resolvePath(path.c_str(), stream, false, nullptr))
        == RE::BSResource::ErrorCode::kNone
        && stream;
}

auto sourceOf(const std::string& path) -> Source
{
    static const REL::Relocation<ResolvePathFn> resolvePath {REL::RelocationID(68484, 69839)};
    RE::BSTSmartPointer<RE::BSResource::Stream> stream; // NOLINT(misc-const-correctness): the resolve fills it.
    if (static_cast<RE::BSResource::ErrorCode>(resolvePath(path.c_str(), stream, false, nullptr))
            != RE::BSResource::ErrorCode::kNone
        || !stream) {
        return {};
    }

    // A loose file's stream is the game's own class; an archive's is one of these, and a plugin's own (a stream it
    // registered for the path) has its vtable in the plugin's module.
    static const std::array archiveStreams {
        REL::Relocation<std::uintptr_t>(RE::VTABLE_BSResource__ArchiveStream[0]).address(),
        REL::Relocation<std::uintptr_t>(RE::VTABLE_BSResource__CompressedArchiveStream[0]).address(),
    };
    const auto vtable = *reinterpret_cast<const std::uintptr_t*>(stream.get());
    if (std::ranges::find(archiveStreams, vtable) != archiveStreams.end()) {
        return {.kind = Source::Kind::ARCHIVE};
    }
    const auto rdata = REL::Module::get().segment(REL::Segment::rdata);
    if (vtable >= rdata.address() && vtable < rdata.address() + rdata.size()) {
        return {.kind = Source::Kind::LOOSE};
    }

    Source plugin {.kind = Source::Kind::PLUGIN, .moduleBase = moduleBaseOf(reinterpret_cast<const void*>(vtable))};
    if (plugin.moduleBase != 0) {
        constexpr std::size_t CAPACITY = 32768; // The longest path Windows takes.
        std::wstring file(CAPACITY, L'\0');
        // NOLINTNEXTLINE(performance-no-int-to-ptr): a module's handle is its base address.
        auto* const handle = reinterpret_cast<REX::W32::HMODULE>(plugin.moduleBase);
        file.resize(REX::W32::GetModuleFileNameW(handle, file.data(), static_cast<std::uint32_t>(file.size())));
        try {
            plugin.module = std::filesystem::path(file).filename().string();
        } catch (const std::exception&) {
            plugin.module.clear(); // A name the narrow code page cannot spell.
        }
    }
    return plugin;
}

auto moduleBaseOf(const void* address) -> std::uintptr_t
{
    REX::W32::MEMORY_BASIC_INFORMATION memory {};
    if (REX::W32::VirtualQuery(address, &memory, sizeof(memory)) == 0) {
        return 0;
    }
    return reinterpret_cast<std::uintptr_t>(memory.allocationBase);
}

auto readsLooseFile(const std::string& path) -> bool
{
    return sourceOf(path).kind == Source::Kind::LOOSE;
}

}
