#pragma once

// The test plugin's commands and probes, by component: each section is one .cpp file of the same name. Commands.cpp
// holds the tables that name them (test/README.md lists them), MRFTest.cpp the plugin's entry and the command file.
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

#undef GetObject

namespace MRFTest::Tools {

// ------------------------------------------------------------------------------------------------ Common.cpp

// Shared by the other components: the output file, text, form IDs, 3D fingerprints and the console.
extern std::filesystem::path s_folder;
const std::filesystem::path& folder();
void out(const std::string& line);
std::string lower(std::string text);
std::string name(const RE::NiAVObject* object);
std::string fingerprint(RE::NiAVObject* root);
RE::NiAVObject* loadedModel(const std::string& path);
std::uint32_t parseID(const std::string& text);
bool contains(RE::NiAVObject* root, const RE::NiAVObject* target);
std::string children(RE::NiAVObject* object);
std::vector<std::string> split(const std::string& text);
std::size_t countNamed(RE::NiAVObject* root, const std::string& needle);
void console(const std::string& command);

template <class Fn>
Fn frameworkExport(const char* exportName)
{
    auto* const module = GetModuleHandleW(L"MeshReloadFramework.dll");
    return module ? reinterpret_cast<Fn>(GetProcAddress(module, exportName)) : nullptr;
}

// ------------------------------------------------------------------------------------------------- Files.cpp

// The bytes the game reads: paths served from memory through the resource registry (outranking loose
// files and archives), and loose files written to Data.
extern std::map<std::string, std::shared_ptr<const std::vector<std::byte>>> s_originals;
void serve(const std::string& path, const std::shared_ptr<const std::vector<std::byte>>& bytes);
std::string serveFrom(const std::string& pathIn, const std::string& sourceIn, bool isNew = false);
std::string dumpTo(const std::string& path, const std::string& file);
std::string serveFile(const std::string& pathIn, const std::string& file);
std::filesystem::path dataFolder();
std::string writeLoose(const std::string& path, const std::string& file);
std::string removeLoose(const std::string& path);

// ---------------------------------------------------------------------------------------------- Database.cpp

// The model database (AE): its entries, what holds them, and what the framework does not report.
std::string probeEntry(const std::string& path);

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

std::string meshPath(std::string path);
std::string facegenPath(const RE::TESNPC& npc);
std::unordered_map<ModelID, std::string, ModelIDHash> knownModelNames();

struct ModelEntry {
    ModelID id;
    std::uint32_t state = 0;
    RE::NiAVObject* node = nullptr;
    const void* entry = nullptr;
};

std::vector<ModelEntry> modelEntries();
std::string liveness(const void* entry, const std::string& path);
std::string probeTriEntry(const std::string& path);
std::string probeAudit(const std::string& mode);
std::string probeHeld(const std::string& path);
std::string probeHandleHolders(const std::string& path);

// ------------------------------------------------------------------------------------------------- World.cpp

// References, forms and cells: their 3D, models, textures, positions and collision.
std::string probeRef(std::uint32_t id);
std::string probeNearby(float radius, const std::string& filter);
std::string probeDestructibles(float radius);
std::string probeForms(const std::string& type, const std::string& filter);
std::string probeForm(std::uint32_t id);
std::string probeTextures(std::uint32_t id);
std::string probeDestructForms();
std::string probeBuffer();
std::string probeBone(std::uint32_t id, const std::string& bone);

inline constexpr float GAME_TO_HAVOK = 0.0142875F;

std::vector<RE::bhkRigidBody*> rigidBodies(RE::NiAVObject* root);
std::string probePlace(std::uint32_t id);
std::string probeBones(std::uint32_t id);
std::string probeMaterial(float radius);
std::string probeMaterialForms();
std::string probeFind(const std::string& reference, const std::string& text);
std::string probeUnvisited();
std::string probeNames(std::uint32_t id);
std::string newStaticCollection(const std::string& model);

// ------------------------------------------------------------------------------------------- Environment.cpp

// The sky, water and grass.
std::string probeSky();
std::string probeWater();
std::string probeMapClouds();
std::string probeAllGrass();
std::string probeWeathers();
std::string probeWaterUpdates();

// ----------------------------------------------------------------------------------------------- Effects.cpp

// Particles and effects: TES's pool, master particle systems, temporary effects, debris, decals,
// projectiles and the camera shake.
std::string probePool();
std::string probeMasters();
std::string probeMaster(const std::string& path);
std::string probeHolders(const std::string& path);
std::string probeCameraShake();
std::string probeParticles(const std::string& needle);
std::string probeDebris(const std::string& needle);
std::string probeWeaponBlood(std::uint32_t id);
std::string probeSkinDecals(std::uint32_t id);
std::string probeDecalOwners();
std::string probeDecals(std::uint32_t id);
std::string probePoolPaths();
std::string probeEffects(const std::string& filter);
std::string probeProjectile(std::uint32_t id);
std::string probeMasterHolders(const std::string& path);
std::string probeShaders();
std::string probeMuzzleFlashes();
std::string probeProjectiles();

// ------------------------------------------------------------------------------------------------ Actors.cpp

// Actors and the player: what they wear, cast and hold, their faces and bodies, and what they do,
// through the engine calls the controls and the AI make.
std::string cast(std::uint32_t spellID, std::uint32_t targetID);
std::string probeCasting(std::uint32_t id);
std::string probeActors(float radius);
std::string moveProcess(std::uint32_t id, bool isHigh);
std::string probeFace(std::uint32_t id);
std::string equipSpell(const std::vector<std::string>& args);
std::string setCastingArt(const std::vector<std::string>& args);
std::string castAt(const std::vector<std::string>& args);
std::string probeDecapitation(std::uint32_t id);
std::string probePreview();
std::string probeArrows(std::uint32_t id, const std::string& needle);
std::string probeGrabbed();
std::string probeAnimationObjects(const std::string& filter);
std::string probeBodyParts(std::uint32_t id);
std::string probeHeadParts(std::uint32_t id);
std::string probeFirstPerson();
std::string performAction(std::uint32_t id, const std::string& name);
std::string probeEnchantArt();
std::string probePlayerFlags();
std::string probeGraphs(std::uint32_t id);
std::string probeRagdoll(std::uint32_t id);
std::string probeFollowing(std::uint32_t id);
std::string setLimb(std::uint32_t id, const std::string& partName, const std::string& model);
std::string playerState();

// ---------------------------------------------------------------------------------------------- Preloads.cpp

// Addon nodes and what the engine preloads once, set up as a mod's data would for the models vanilla has
// no instance of.
std::string probeLockpickPreload();
std::string probeAddons(std::uint32_t id);
std::string probeWithAddons();
std::string probeAddonRefs(std::uint32_t id);
std::string setAddonFlags(std::uint32_t id, const std::string& flags);
std::string preloadAlwaysLoaded();
std::string preloadBodyPartData();

// --------------------------------------------------------------------------------------------- Framework.cpp

// The framework's API as a mod uses it: its exports, its papyrus script, its done callback and mod
// events, and the test plugin as a watch provider.
std::string probeLoaded(const std::string& filter);
std::string callPapyrus(const std::string& function, const std::string& argument);
std::string recruitFollower(std::uint32_t id);
std::string probePapyrus(const std::string& function);
extern std::mutex s_doneMutex;
extern std::vector<std::string> s_done;
extern std::vector<std::string> s_modEvents;
void recordDone(const MRF_ReloadDone& done, void*);
extern std::mutex s_providerMutex;
extern std::unordered_set<std::string> s_providing;
extern std::unordered_set<std::string> s_provided;
extern std::vector<std::string> s_changes;
bool provideWatch(const char* path, void*);
void recordChange(const char* path, void*);
bool registerProvider();
std::string probeProvider(const std::unordered_set<std::string>& paths, const char* name);
std::string probeChanges();
void listenForDone();
std::string probeRecorded(const char* name, const std::vector<std::string>& lines, const std::string& filter);

// --------------------------------------------------------------------------------------------- Interface.cpp

// Menus, controls, the camera, the console, game settings and the clock, and screenshots.
void showMenu(const std::string& menu, bool isShown);
std::string screenshot(const std::string& file);
std::string probeControls();
std::string probeSetting(const std::string& name);
std::string typeInConsole(const std::string& line);
std::string probeGameHour();
std::string installStillCamera();
std::string probeCamera();
// Answers No to AE's prompt to turn Survival Mode on whenever it shows, and reports every message box.
std::string answerSurvivalPrompts();

// ------------------------------------------------------------------------------------------------ Window.cpp

// The game's window: 1280x720 and windowed, a window like any other, through which the game takes no input, and the
// game runs while it is in the background.
void installSmallWindow();
std::string keepActive();
// Cuts the game off from the keyboard, the mouse and gamepads; at load, once the plugins are, and once the renderer's
// modules are.
std::string blockInput();
void keepCursorFree(); // Lets go of a clip of the cursor to the window's client area.
std::string probeWindow();
std::string probeInput();

// ---------------------------------------------------------------------------------------------- Commands.cpp

// The command and probe tables, and the line that runs one.
std::string run(const std::string& line);

}
// NOLINTEND
