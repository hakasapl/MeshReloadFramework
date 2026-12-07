// The command and probe tables, and the line that runs one.
// NOLINTBEGIN
#include "PCH.h"

#include "Runner.h"
#include "Tools.h"

namespace MRFTest::Tools {

namespace {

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
        {"materialforms", {[](const Arguments&) { return probeMaterialForms(); }, "static records with a directional material and a model"}},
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
        {"holders", {[](const Arguments& a) { return probeHolders(a.at(0)); }, "<path>: references whose 3D holds the master"}},
        {"entry", {[](const Arguments& a) { return probeEntry(a.at(0)); }, "<path>: database entry state and node"}},
        {"loaded", {[](const Arguments& a) { return probeLoaded(a.at(0)); }, "[filter]: MRF_ForEachLoadedModel"}},
        {"papyrus", {[](const Arguments& a) { return probePapyrus(a.at(0)); }, "[function]: what the last papyrus call of it returned, or whether the script loads"}},
        {"done", {[](const Arguments& a) { return probeRecorded("done", s_done, a.at(0)); }, "[filter]: what MRF_RegisterReloadDoneCallback reported since donereset"}},
        {"modevents", {[](const Arguments& a) { return probeRecorded("modevents", s_modEvents, a.at(0)); }, "[filter]: the MRF_ mod events since donereset, name|strArg|sender"}},
        {"gamehour", {[](const Arguments&) { return probeGameHour(); }, "the GameHour global"}},
        {"camera", {[](const Arguments&) { return probeCamera(); }, "the player camera's state, idle timer and whether it allows the auto vanity camera"}},
        {"window", {[](const Arguments&) { return probeWindow(); }, "the game's window: its size, whether it is the foreground one, the cursor's clip, the menus' cursor"}},
        {"input", {[](const Arguments&) { return probeInput(); }, "whether the game's keyboard and mouse can be acquired and its message loop is filtered"}},
        {"addons", {[](const Arguments& a) { return probeAddons(a.id(0)); }, "<ref>: the addon nodes in its 3D, with their flags and models"}},
        {"addonrefs", {[](const Arguments& a) { return probeAddonRefs(a.id(0)); }, "<addon node>: the loaded references whose 3D has a value node for it"}},
        {"withaddons", {[](const Arguments&) { return probeWithAddons(); }, "loaded references with a value node for an addon node, nearest first"}},
        {"playerflags", {[](const Arguments&) { return probePlayerFlags(); }, "the player's AI-controlled flags, which block drawing, its sit state and weapon state"}},
        {"ragdoll", {[](const Arguments& a) { return probeRagdoll(a.id(0)); }, "<actor>: its ragdoll bodies' motion types, in world, active, fastest, and its ragdoll, knock and life states"}},
        {"following", {[](const Arguments& a) { return probeFollowing(a.id(0)); }, "<actor>: its distance to the player, package, movement, and whether its character controller is in the havok world"}},
        {"graphs", {[](const Arguments& a) { return probeGraphs(a.id(0)); }, "<actor>: its animation graph manager and the managers it follows (furniture, mount), current or stale"}},
        {"enchantart", {[](const Arguments&) { return probeEnchantArt(); }, "weapons whose enchantment shows art on the drawn weapon, with the art's model"}},
        {"setting", {[](const Arguments& a) { return probeSetting(a.at(0)); }, "<name>: a string game setting"}},
        {"beastpreload", {[](const Arguments& a) {
                              const auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                              const auto* const race = actor != nullptr ? actor->GetRace() : nullptr;
                              const auto* const npc = actor != nullptr ? actor->GetActorBase() : nullptr;
                              const auto* const original = npc != nullptr ? npc->originalRace : nullptr;
                              return std::format("beast preload {:08X} {} race {:08X} original {:08X}", a.id(0),
                                                 actor != nullptr && actor->extraList.HasType(RE::ExtraDataType::kResourcesPreload),
                                                 race != nullptr ? race->GetFormID() : 0, original != nullptr ? original->GetFormID() : 0);
                          },
                          "<actor>: whether it keeps a beast-form preload, its race and the race it had before a race change"}},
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
        {"projectiles", {[](const Arguments&) { return probeProjectiles(); }, "every projectile the manager keeps: 3D, whether the reload's walk visits it, its muzzle flash entry"}},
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
        {"servenew", {[](const Arguments& a) { return serveFrom(a.at(0), a.at(1), true); }, "<path>|<source>: serve as serve does, a path no file is at too (restore then serves nothing)"}},
        {"addonflags", {[](const Arguments& a) { return setAddonFlags(a.id(0), a.at(1)); }, "<addon node>|<hex flags>: sets its DNAM flags (1 master particle system, 2 always loaded)"}},
        {"beastform", {[](const Arguments& a) {
                           // Actor::FinishLoadGame flags an NPC of a beast race, and the NPC's next AI update builds the
                           // preload with this (1.7.99 0x14069A340, 0x14067A580, 0x1406B7060).
                           auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                           if (actor == nullptr || actor->IsPlayerRef()) {
                               return std::string("beastform: no NPC");
                           }
                           if (a.at(1) == "off") {
                               static const REL::Relocation<void (*)(RE::Actor*)> removeBeastForm {REL::RelocationID(37045, 38073)};
                               removeBeastForm(actor);
                               return std::format("beastform {:08X} removed", a.id(0));
                           }
                           static const REL::Relocation<void (*)(RE::Actor*)> createBeastForm {REL::RelocationID(37046, 38074)};
                           createBeastForm(actor);
                           return std::format("beastform {:08X} preloaded", a.id(0));
                       },
                       "<actor>|[off]: builds an NPC's beast-form preload, as its AI update does after a save load (off: removes it)"}},
        {"switchrace", {[](const Arguments& a) {
                            auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                            auto* race = RE::TESForm::LookupByEditorID<RE::TESRace>(a.at(1));
                            const bool isHex = !a.at(1).empty() && a.at(1).find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
                            race = race != nullptr || !isHex ? race : RE::TESForm::LookupByID<RE::TESRace>(parseID(a.at(1)));
                            if (actor == nullptr || race == nullptr) {
                                return std::string("switchrace: no actor or race");
                            }
                            actor->SwitchRace(race, false);
                            return std::format("switchrace {:08X} {:08X}", actor->GetFormID(), race->GetFormID());
                        },
                        "<actor>|<race editor ID or form>: Actor::SwitchRace, as Actor.SetRace does"}},
        {"preloadblood", {[](const Arguments&) {
                              auto* const tes = RE::TES::GetSingleton();
                              if (tes == nullptr) {
                                  return std::string("preloadblood: no TES");
                              }
                              static const REL::Relocation<void (*)(RE::TES*)> release {REL::RelocationID(13244, 13395)};
                              static const REL::Relocation<void (*)(RE::TES*)> preload {REL::RelocationID(13243, 13394)};
                              release(tes);
                              preload(tes);
                              return std::string("default blood and splash particles preloaded again");
                          },
                          "TES lets go of its preload of the default blood and splash particles and makes it again"}},
        {"preloadbodyparts", {[](const Arguments&) { return preloadBodyPartData(); }, "TES lets go of its preload of the body part data's models and makes it again"}},
        {"preloadalways", {[](const Arguments&) { return preloadAlwaysLoaded(); }, "TES lets go of its always-loaded addon node preload and makes it again"}},
        {"setlimb", {[](const Arguments& a) { return setLimb(a.id(0), a.at(1), a.at(2)); }, "<body part data>|<part name>|<model>: sets the part's limb model"}},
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
        {"newscol", {[](const Arguments& a) { return newStaticCollection(a.at(0)); },
                     "<model>: a static collection form with the model (relative to meshes\\), placed at the player"}},
        {"combat", {[](const Arguments& a) {
                        auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                        if (actor != nullptr && a.at(1) == "stop") {
                            actor->StopCombat();
                            return std::format("combat {:08X} stopped", actor->GetFormID());
                        }
                        auto* const target = RE::TESForm::LookupByID<RE::Actor>(a.at(1).empty() ? 0x14 : a.id(1));
                        if (actor == nullptr || target == nullptr) {
                            return std::string("combat: no actor or target");
                        }
                        return std::format("combat {:08X} {:08X} = {}", actor->GetFormID(), target->GetFormID(), actor->StartCombat(target));
                    },
                    "<actor>|[target, the player by default, or stop]: Actor::StartCombat, as the console's startcombat"}},
        {"runcases", {[](const Arguments& a) { return MRFTest::Runner::start(a.rest); },
                      "<names>|<scenes>|<setup>: runs the cases Cases.cpp lists, on a thread of their own; MRFTest\\cases.txt gets the results"}},
        {"listcases", {[](const Arguments&) { return MRFTest::Runner::list(); }, "the cases in order, with their rows, scenes and covers"}},
        {"action", {[](const Arguments& a) { return performAction(a.id(0), a.at(1)); },
                    "<actor>|<action editor ID or form>: performs the action as a control or the AI does (ActionRightAttack, ActionRightRelease, ActionDraw...)"}},
        {"draw", {[](const Arguments& a) {
                      auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a.id(0));
                      if (actor == nullptr) {
                          return std::string("no actor");
                      }
                      actor->DrawWeaponMagicHands(a.at(1) == "1");
                      return "draw " + a.at(0) + " " + a.at(1);
                  },
                  "<actor>|1 or 0: Actor::DrawWeaponMagicHands, which the ready-weapon control calls for the player (1.7.99 0x1407B3670)"}},
        {"recruit", {[](const Arguments& a) { return recruitFollower(a.at(0).empty() ? 0 : a.id(0)); },
                     "[actor]: makes it the player's follower through the follower quest's script, as the dialogue does; none dismisses the follower"}},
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

}
// NOLINTEND
