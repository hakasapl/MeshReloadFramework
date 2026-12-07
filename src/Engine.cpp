#include "PCH.h"

#include "Engine.h"

#include "Paths.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <span>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace MRF::Engine {

// Address Library IDs of SE and AE, found by body in SE 1.5.97 and AE 1.7.99.

void setReference3D(RE::TESObjectREFR& reference,
                    RE::NiAVObject* object)
{
    // A try-lock of the reference's spin lock, then the Set3D virtual (1.7.99 0x14017FCD0).
    using Fn = void (*)(RE::TESObjectREFR*, RE::NiAVObject*, bool);
    static const REL::Relocation<Fn> fn {REL::RelocationID(12233, 12358)};
    fn(&reference, object, true);
}

void attachReference3D(RE::TESObjectREFR& reference)
{
    // 1.7.99 0x1401A5D30, given no queued reference, and for an actor the 3D, which Load3D sets first, as the model
    // loader's finish sets the queued 3D first (0x140192E40): before it loads the 3D the attach moves an actor to the
    // process level it should have (0x1406884E0), which is high only for one with 3D or queued (0x140688BE0). An actor
    // without would go to middle low, which takes a dead body's ragdoll out of the world.
    using Fn = void (*)(RE::TES*, RE::TESObjectREFR*, RE::TESObjectCELL*, void*, bool, RE::NiAVObject*);
    static const REL::Relocation<Fn> fn {REL::RelocationID(13209, 13355)};
    auto* const object = reference.Is(RE::FormType::ActorCharacter) && reference.Get3D() == nullptr ? reference.Load3D(false) : nullptr;
    fn(RE::TES::GetSingleton(), &reference, reference.GetParentCell(), nullptr, false, object);
}

void releaseUnused()
{
    // The guard the engine wraps the release in (1.7.99 0x140664B20 and 0x140664BA0). The begin reads the byte at 0x11
    // only, which this caller leaves clear, and records in the token what it paused, which the end resumes.
    struct Guard {
        std::array<std::byte, 0x18> data {};
    };
    using Token = std::array<bool, 2>; // The renderer lock, the I/O manager pause.
    using BeginFn = void (*)(Guard*, Token*, bool shouldLockRenderer, bool shouldPauseIO);
    using EndFn = void (*)(Guard*, Token*);
    static const REL::Relocation<BeginFn> begin {REL::RelocationID(35844, 36815)};
    static const REL::Relocation<void (*)()> release {REL::RelocationID(35842, 36813)};
    static const REL::Relocation<EndFn> end {REL::RelocationID(35845, 36816)};

    Guard guard;
    Token token {};
    begin(&guard, &token, false, true);
    release();
    end(&guard, &token);
}

void purgeBufferedCells()
{
    // 1.7.99 0x1401A1DA0: the same guard, the cell buffer's unload (0x1401B3290), then the release.
    using Fn = void (*)(RE::TES*);
    static const REL::Relocation<Fn> fn {REL::RelocationID(13159, 13299)};
    fn(RE::TES::GetSingleton());
}

auto loadedModel(const std::string& path) -> RE::NiPointer<RE::NiNode>
{
    // The lookup the model loader's stand-ins use (1.7.99 0x140FC9300): hands out a loaded entry's master node, takes
    // no load and lets go of the handle it took.
    using Fn = bool (*)(const char*, RE::NiPointer<RE::NiNode>*);
    static const REL::Relocation<Fn> fn {REL::RelocationID(74042, 75784)};
    RE::NiPointer<RE::NiNode> model;
    if (!path.empty()) {
        std::ignore = fn(path.c_str(), &model);
    }
    return model;
}

void releaseModelHandle(void* entry)
{
    // 1.7.99 0x14020C650 reads the database itself; SE takes its entry database, 0xD0 into the model database.
    static const auto address = REL::RelocationID(11275, 15443).address();
    if (entry == nullptr) {
        return;
    }

    if (REL::Module::IsAE()) {
        static const REL::Relocation<void (*)(void*)> release {address};
        release(entry);
        return;
    }

    static const REL::Relocation<void (*)(void*, void*)> release {address};
    static const REL::Relocation<std::byte**> database {REL::RelocationID(514145, 400273)};
    if (auto* const models = *database.get()) {
        release(models + 0xD0, entry); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
}

auto entryModel(void* entry) -> RE::NiAVObject*
{
    constexpr std::ptrdiff_t MODEL_OFFSET = 0x28; // The entry's data, as its users read it (1.7.99 0x14040C04C).
    return entry != nullptr ? REL::RelocateMember<RE::NiAVObject*>(entry, MODEL_OFFSET) : nullptr;
}

namespace {

    /// @brief The extension of a retired entry's ID. No path has it: an extension is up to four characters of a file
    /// name.
    constexpr std::uint32_t RETIRED_EXTENSION = 0xFFFFFFFF;

    /// @brief Retires the entries of an entry database (the model database's layout, which the face morph database
    /// shares) that `matches` picks, while they are loaded or queued for release. Returns how many it retired.
    template <class Matches> auto retireEntries(std::byte* models,
                                                const Matches& matches) -> std::size_t
    {
        if (models == nullptr) {
            return 0;
        }

        // The entry cache of the entry database (0xD0 in, the cache 0x40 into it): an open-addressed table of entries
        // probed from their ID, whose word at 0x1C counts the readers and has its top bit set by a writer (1.7.99
        // 0x14019DE10, 1.5.97 0x140D30A20).
        constexpr std::ptrdiff_t CACHE_OFFSET = 0x110;
        constexpr std::ptrdiff_t SIZE_OFFSET = CACHE_OFFSET + 0x8;
        constexpr std::ptrdiff_t CONTROL_OFFSET = CACHE_OFFSET + 0x1C;
        constexpr std::uint32_t WRITER = 0x80000000;
        constexpr std::uint32_t KIND_MASK = 0x70000000;
        constexpr std::uint32_t LOADED = 0x30000000;
        // Without handles, waiting for the release queue to free it once only the database holds its node.
        constexpr std::uint32_t QUEUED_FOR_RELEASE = 0x40000000;
        constexpr std::ptrdiff_t STATE_OFFSET = 0xC;
        constexpr std::ptrdiff_t EXTENSION_OFFSET = 0x4;
        constexpr int MAX_TRIES = 10000;

        const std::atomic_ref control(REL::RelocateMember<std::uint32_t>(models, CONTROL_OFFSET));
        bool isLocked = false;
        for (int tries = 0; tries < MAX_TRIES && !isLocked; tries++) {
            std::uint32_t expected = 0;
            isLocked = control.compare_exchange_strong(expected, WRITER);
            if (!isLocked) {
                std::this_thread::yield();
            }
        }
        if (!isLocked) {
            return 0;
        }

        std::size_t retired = 0;
        auto* const* const table = REL::RelocateMember<std::byte**>(models, CACHE_OFFSET);
        const auto size = REL::RelocateMember<std::uint32_t>(models, SIZE_OFFSET);
        for (auto* const entry : std::span(table, table != nullptr ? size : 0)) {
            if (entry == nullptr || !matches(entry)) {
                continue;
            }
            const std::atomic_ref state(REL::RelocateMember<std::uint32_t>(entry, STATE_OFFSET));
            if (const auto kind = state.load() & KIND_MASK; kind == LOADED || kind == QUEUED_FOR_RELEASE) {
                REL::RelocateMember<std::uint32_t>(entry, EXTENSION_OFFSET) = RETIRED_EXTENSION;
                retired++;
            }
        }
        control.store(0);
        return retired;
    }

}

auto retireModel(const std::string& path) -> bool
{
    const auto model = loadedModel(path);
    static const REL::Relocation<std::byte**> database {REL::RelocationID(514145, 400273)};
    if (!model) {
        return false;
    }
    // Found by its node rather than its ID, which needs no hash of the path.
    return retireEntries(*database.get(),
                         [&model](std::byte* entry) -> bool { return entryModel(entry) == model.get(); })
        != 0;
}

auto retireModelCopies(const std::unordered_set<std::string>& paths) -> std::size_t
{
    // Clone3D names a scaled reference's copy <model>.<scale> with two decimals, a directional material's <model>.Ds or
    // <model>.Dm, and one with both <model>.<scale>Ds or <model>.<scale>Dm (1.7.99 0x140277E20). An ID holds the hashes
    // of the directory and of the name up to its last dot, so the copies with the same whole part of the scale differ
    // only in the extension.
    if (paths.empty()) {
        return 0;
    }

    constexpr int MAX_SCALE = 10; // What the Creation Kit and the console's setscale allow.
    constexpr unsigned DIRECTORY_SHIFT = 32;
    const auto fileOf = [](const RE::BSResource::ID& id) -> std::uint64_t {
        return (static_cast<std::uint64_t>(id.dir) << DIRECTORY_SHIFT) | id.file;
    };
    const auto extensionOf = [](const RE::BSResource::ID& id) -> std::uint32_t {
        std::uint32_t extension = 0;
        std::memcpy(&extension, &id.ext, sizeof(extension));
        return extension;
    };

    std::unordered_set<std::uint64_t> scaledFiles;
    std::unordered_set<std::uint64_t> materialFiles;
    std::unordered_set<std::uint32_t> materialExtensions;
    for (const auto& path : paths) {
        RE::BSResource::ID id;
        for (int scale = 0; scale <= MAX_SCALE; scale++) {
            id.GenerateFromPath(std::format("{}.{}.00", path, scale).c_str());
            scaledFiles.insert(fileOf(id));
        }
        for (const auto* const material : {"Ds", "Dm"}) {
            id.GenerateFromPath(std::format("{}.{}", path, material).c_str());
            materialFiles.insert(fileOf(id));
            materialExtensions.insert(extensionOf(id));
        }
    }

    static const REL::Relocation<std::byte**> database {REL::RelocationID(514145, 400273)};
    return retireEntries(*database.get(), [&](const std::byte* entry) -> bool {
        RE::BSResource::ID id;
        std::memcpy(&id, entry, sizeof(id));
        return extensionOf(id) != RETIRED_EXTENSION
            && (scaledFiles.contains(fileOf(id))
                || (materialFiles.contains(fileOf(id)) && materialExtensions.contains(extensionOf(id))));
    });
}

auto retireMorph(const std::string& path) -> bool
{
    // The face morph database the head build loads .tri files through (1.7.99 0x140427DC0).
    static const REL::Relocation<std::byte**> database {REL::RelocationID(515553, 401690)};
    // An entry starts with its ID (file, extension, directory), which the path's meshes\ form gives.
    RE::BSResource::ID id;
    id.GenerateFromPath(Paths::normalize(path).c_str());
    return retireEntries(*database.get(),
                         [&id](std::byte* entry) -> bool { return std::memcmp(entry, &id, sizeof(id)) == 0; })
        != 0;
}

namespace {

    /// @brief Lets go of the cell's reference to a water reference's placeable water.
    /// @details The placeable water is the update the water collision manager runs every frame for the water, and it
    /// reads the phantom in the reference's 3D. The cell's water objects, the reference's water data and the phantom's
    /// shape hold it; its destructor unlinks the update (1.7.99 0x140524EE0). The cell detach empties the cell's array,
    /// so a reload that keeps the cell takes the entry out itself, or the update outlives the phantom and crashes.
    void releasePlaceableWater(RE::TESObjectREFR& reference)
    {
        const auto* const data = reference.extraList.GetByType<RE::ExtraWaterData>();
        const auto* const water = data != nullptr ? data->unk18.get() : nullptr;
        auto* const cell = reference.GetParentCell();
        if (water == nullptr || cell == nullptr) {
            return;
        }

        // The array holds the placeable water itself (1.7.99 0x1402EC41B), not its update interface.
        auto& objects = cell->GetRuntimeData().waterObjects;
        const auto* const found = std::ranges::find_if(objects, [water](const auto* object) -> bool {
            return static_cast<const void*>(object) == static_cast<const void*>(water);
        });
        if (found != objects.end()) {
            objects.erase(found);
            water->RemoveReference();
        }
    }

} // namespace

void removeWater(RE::TESObjectREFR& reference)
{
    // DetachHavok lets go of the reference's water data and takes the collision out of the world (1.7.99 0x1402E9340),
    // as the cell detach does before the 3D goes; the attach's InitHavok builds a new placeable water.
    if (reference.IsWater()) {
        releasePlaceableWater(reference);
        reference.DetachHavok(reference.Get3D());
    }

    // 1.7.99 0x1402F57F0, from the cell detach. It finds the water under the 3D, so it runs before Set3D(nullptr).
    static const REL::Relocation<void (*)(RE::TESObjectREFR*)> fn {REL::RelocationID(19410, 19838)};
    fn(&reference);
}

void addWater(RE::TESObjectREFR& reference)
{
    // 1.7.99 0x1402F56E0, from the cell attach.
    static const REL::Relocation<void (*)(RE::TESObjectREFR*)> fn {REL::RelocationID(19409, 19837)};
    fn(&reference);

    // The collision removeWater let go of, for a reference that kept its 3D.
    if (reference.IsWater()) {
        reference.InitHavok();
    }
}

void releaseQueuedFile(RE::NiPointer<RE::QueuedFile>& slot)
{
    // Moved out, so the slot is empty before the reference goes (BSTask::DecRefCount, which deletes at zero).
    const auto released = std::move(slot);
}

void stopFollowing(RE::BSSoundHandle& handle)
{
    // 1.7.99 0x140CC99B0: posts the audio thread the message that lets go of the followed object.
    static const REL::Relocation<void (*)(RE::BSSoundHandle*)> fn {REL::RelocationID(66376, 67637)};
    fn(&handle);
}

}
