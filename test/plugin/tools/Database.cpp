// The model database (AE): its entries, what holds them, and what the framework does not report.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

namespace {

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

}
// NOLINTEND
