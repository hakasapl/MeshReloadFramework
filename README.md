# MeshReloadFramework

An SKSE plugin for Skyrim SE and AE that reloads meshes in game after their bytes changed (a runtime patcher's new
output, a swapped file), without a cell or save reload. Other plugins drive it through its exports, scripts through its
Papyrus functions, and you through the `mrf` console command, which can also watch a loose file and reload its mesh
each time it changes. VR is not supported.

## Exports

Look them up with `GetProcAddress` on `MeshReloadFramework.dll`; the types are in
[include/MeshReloadFramework.h](include/MeshReloadFramework.h), which you can copy into your project.

| Export | Does | Thread |
| --- | --- | --- |
| `bool MRF_ReloadMesh(const char* path)` | Reloads everything that shows the mesh. The path is relative to `Data`, with or without `meshes\`. | Any |
| `bool MRF_ReloadReference(std::uint32_t refFormID)` | Reloads one reference's 3D. An actor rebuilds its parts, head and animation objects. | Any |
| `bool MRF_ReloadBase(std::uint32_t baseFormID)` | Reloads every loaded reference of the base, and every actor part, effect and grass type that comes from it. | Any |
| `void MRF_ForEachLoadedModel(callback, context)` | Not a reload: calls back for each model the loaded game shows, with its path, record and form. Preloads and the particle pool are not listed. | Main |
| `bool MRF_RegisterReloadDoneCallback(callback, context)` | Calls back on the main thread with the requests that are done (below). False for a null callback or one registered already with the context. | Any |
| `bool MRF_UnregisterReloadDoneCallback(callback, context)` | Stops that callback. False when it was not registered. | Any |
| `bool MRF_WatchMesh(const char* path)` | Reloads the mesh, as `MRF_ReloadMesh`, each time its loose file changes (below). False when the game does not read a loose file at the path. | Any |
| `bool MRF_UnwatchMesh(const char* path)` | Stops watching the path. False when it was not watched. | Any |
| `bool MRF_WatchReference(std::uint32_t refFormID)` | Reloads the reference, as `MRF_ReloadReference`, each time a loose file of the models it shows now changes. False when the game reads none of them loose. | Main |
| `bool MRF_UnwatchReference(std::uint32_t refFormID)` | Stops watching for the reference. False when it was not watched. | Any |
| `bool MRF_WatchBase(std::uint32_t baseFormID)` | Reloads what comes from the form, as `MRF_ReloadBase`, each time a loose file of the models that reload covers now changes. False when the game reads none of them loose. | Main |
| `bool MRF_UnwatchBase(std::uint32_t baseFormID)` | Stops watching for the form. False when it was not watched. | Any |
| `bool MRF_RegisterWatchProvider(watch, unwatch, context)` | For a plugin that serves meshes with streams of its own (a runtime patcher): takes the watches of the paths the game reads from its streams (below). False for a null `watch` or a module that has a provider. | Any |
| `bool MRF_UnregisterWatchProvider(watch, context)` | Unregisters the provider; the watches it took end. False when it was not registered. | Any |
| `bool MRF_NotifyStreamChanged(const char* path)` | For a provider: the stream of the path has new bytes. Reloads what watches the path, as a watched loose file's change does. False when nothing watches it. | Any |
| `bool MRF_WatchFile(const char* path, callback, context)` | Not a reload: calls back on the watcher's thread each time a file under `Data` changes (written, replaced, created or removed), once it stopped changing. The file need not exist. For a provider watching what its streams are made of. | Any |
| `bool MRF_UnwatchFile(const char* path, callback, context)` | Stops that callback. False when it was not watching the file. | Any |

The reload calls only queue the request. It runs on the main thread at the next frame, and requests that arrive
meanwhile join the same pass. They return false while no data is loaded.

The done callback gets the paths, references and bases asked for (`MRF_ReloadDone`) once the pass that took them ran
and what it left for later reloaded too, a frame after that pass, when the actors it rebuilt have built their parts.
What waits: a path a holder outside the reload kept, which is requested again a few frames later (a head part the old
head lets go of a frame later), and a reference that could not be reloaded yet (the model loader is loading it,
telekinesis holds it). A path given up on after its retries is reported then, and a new game or a save load ends what
waits and reports it. Every caller's requests are reported, the console's and the watcher's too, so look for yours; a
request made twice before it is done is reported once. An actor part the model loader is still loading can show a few
frames after its report.

A watch reloads what it names the way the reload of that kind does: a path everything that shows the mesh, a
reference only that reference, a base what `MRF_ReloadBase` covers. Its files are the loose files under `Data`, as the
game resolves them: a mod manager's virtual file system (MO2's) gives the winning mod's file. For a reference or a base
they are those of the models it shows when the watch begins. The game loads only the loose files it had when it
started, so those are the ones a watch is for: a file made later is not loaded until the game restarts. A file the game
reads from somewhere else is not watched: an archive's (which outranks a loose file the game did not have at startup)
or a stream a plugin registered, unless that plugin is a watch provider. A thread checks each watched file's time and
size twice a second, and once a change held for a check (the tool writing it is done) requests the reload. Removing the
file counts as a change. Watching what is watched again returns true and changes nothing.

A plugin that serves meshes with streams of its own, as a runtime patcher such as PGLite does, outranks the loose files
they are made of, so watching those files would reload nothing: the game reads the plugin's stream, which only the
plugin rebuilds. It can register as a watch provider instead. A watch of a path the game reads from one of its streams
(MRF tells whose by the module the stream's class is in, the module the provider's `watch` is in) then asks the
provider's `watch`, which returns true when the provider watches what the stream is made of, with `MRF_WatchFile` or
otherwise. When that changes, the provider rebuilds the stream, registers it again, and calls `MRF_NotifyStreamChanged`:
MRF reloads what watches the path, the mesh, only a reference or a base, as for a loose file, and reports it to the done
callbacks and as mod events. Once no watch is left for the path, MRF calls the provider's `unwatch`. A provider that
declines, or a plugin that is none, leaves the watch refused, and the console says which plugin's stream it is.

```cpp
#include "MeshReloadFramework.h"

if (auto* const module = GetModuleHandleW(L"MeshReloadFramework.dll")) {
    const auto reloadMesh = reinterpret_cast<MRF_ReloadMeshFn>(GetProcAddress(module, "MRF_ReloadMesh"));
    if (reloadMesh)
        reloadMesh(R"(meshes\clutter\barrel01.nif)");
}
```

## Papyrus

Scripts call the exports through the `MeshReloadFramework` script's global functions, which carry the exports' `MRF_`
prefix, in [papyrus/Source/Scripts/MeshReloadFramework.psc](papyrus/Source/Scripts/MeshReloadFramework.psc). A release
ships it compiled in `Scripts` and its source in `Source\Scripts`, to compile against.

| Function | Calls |
| --- | --- |
| `bool MeshReloadFramework.MRF_ReloadMesh(string asPath)` | `MRF_ReloadMesh`. Forward slashes work in the path, which spares the escapes a backslash needs in a Papyrus string. |
| `bool MeshReloadFramework.MRF_ReloadReference(ObjectReference akReference)` | `MRF_ReloadReference`. |
| `bool MeshReloadFramework.MRF_ReloadBase(Form akBase)` | `MRF_ReloadBase`. |
| `string[] MeshReloadFramework.MRF_GetLoadedModels(string asFilter = "")` | `MRF_ForEachLoadedModel`: each path once, sorted; with a filter, the paths that contain it, case-insensitively. Waits up to a frame. |
| `Form[] MeshReloadFramework.MRF_GetLoadedModelForms(string asPath)` | `MRF_ForEachLoadedModel`: the forms that own a model shown at the path, each once. Waits up to a frame. |
| `bool MeshReloadFramework.MRF_WatchMesh(string asPath)` | `MRF_WatchMesh`. |
| `bool MeshReloadFramework.MRF_UnwatchMesh(string asPath)` | `MRF_UnwatchMesh`. |
| `bool MeshReloadFramework.MRF_WatchReference(ObjectReference akReference)` | `MRF_WatchReference`. Waits up to a frame. |
| `bool MeshReloadFramework.MRF_UnwatchReference(ObjectReference akReference)` | `MRF_UnwatchReference`. |
| `bool MeshReloadFramework.MRF_WatchBase(Form akBase)` | `MRF_WatchBase`. Waits up to a frame. |
| `bool MeshReloadFramework.MRF_UnwatchBase(Form akBase)` | `MRF_UnwatchBase`. |

The functions return false for None or an empty path, and otherwise as the exports do, without a message. Those that
walk what the game shows run on the main thread, so a call waits up to a frame; the others return at once. The record
pointer and the weight counterpart flag of `MRF_LoadedModel` have no Papyrus equivalent.

The done callback reaches scripts as SKSE mod events, one per request, for `RegisterForModEvent`:

| Event | Arguments |
| --- | --- |
| `MRF_MeshReloaded` | `strArg`: the path, spelled as `MRF_GetLoadedModels` spells paths (lowercase, backslashes, under `meshes\`). Also sent for a watched path's change. |
| `MRF_ReferenceReloaded` | `sender`: the reference. Also sent for a watched reference's change. |
| `MRF_BaseReloaded` | `sender`: the base form. Also sent for a watched base's change. |

```papyrus
MeshReloadFramework.MRF_ReloadMesh("clutter/barrel01.nif")
RegisterForModEvent("MRF_MeshReloaded", "OnMeshReloaded")
string[] ironArmor = MeshReloadFramework.MRF_GetLoadedModels("armor/iron/")

Event OnMeshReloaded(string asEventName, string asPath, float afNumArg, Form akSender)
    if asPath == "meshes\\clutter\\barrel01.nif"
        ; done
    endif
EndEvent
```

## Console

`<target>` is a mesh path (quoted when it has spaces), a reference's form ID or a base's form ID, as the console prints
form IDs. The three commands that take one use the reference selected in the console (clicked, or picked with `prid`)
without it.

| Command | Does |
| --- | --- |
| `mrf reload <target>` | Reloads it: everything that shows the mesh, the reference, or what comes from the base, as `MRF_ReloadMesh`, `MRF_ReloadReference` and `MRF_ReloadBase`. Says so and reloads nothing when no file is at a path, loose or in an archive (a typo). |
| `mrf watch <target>` | Reloads it that way each time a loose file of its meshes changes, or the stream of a watch provider that serves one, as `MRF_WatchMesh`, `MRF_WatchReference` and `MRF_WatchBase`. Says the watch is unsupported when the game reads none of its meshes from a loose file, and why for each: no file, only an archive's, an archive's that outranks a loose file the game did not have at startup, or a stream a plugin registered, named by its DLL (a runtime patcher such as PGLite serves its meshes so). |
| `mrf unwatch <target>` | Stops that watch. |
| `mrf unwatchall` | Stops every watch, the ones other plugins and scripts made too. |
| `mrf reload` | Reloads the selected reference. |
| `mrf watch` | Watches the selected reference. |
| `mrf unwatch` | Stops watching the selected reference. |

The command prints what it asked for, and again once it is done; a watch's reloads are printed too, and every line goes
to the framework's log as well. `mrf` alone, or `mrf help`, prints how to use it. It replaces no command of the game's:
the console menu's callback for the line typed is wrapped each time the menu opens, a line that starts with `mrf` runs
in the framework and every other line goes on to the game. A line the console menu does not run (a batch file's, one
another plugin compiles itself) does not reach it.

## What is reloaded

`MRF_ReloadMesh` lets go of every holder of the old model, has the engine release what only its databases hold, as at a
worldspace change, and has it load the mesh again, in one task between two frames. A model that something the reload
does not reach still holds through the release is retired from the database: that holder keeps the old model until it
lets go, and every later load reads the new bytes. `MRF_ReloadReference` and `MRF_ReloadBase` reload only what comes
from the reference or the form (an art object's, grass type's or addon node's path is reloaded as `MRF_ReloadMesh`
reloads it): another reference that shows the same mesh keeps the old model, which is retired, so that reference shows
the new one once it loads its 3D again. 🟢 reloads as if the game had loaded the new mesh, 🟡 reloads with a
caveat and 🔴 is not reloaded; the notes say why. The last column names what the reload does for a row besides
unloading the 3D and loading it again (— for nothing). Every request also has the engine release what only its
databases hold, empties the cell buffer when a buffered cell keeps a changed model, and retires what a holder the
reload does not reach keeps. The rows were tested in game on AE 1.7.104 with the tests in
[test/](test/README.md), except as the paragraph under the table says; SE 1.5.97 is checked against its executable only.

Through says which requests reach a row. `any` is a path, a reference or a base request; when a base only reaches the
row through some forms, they are named. `path` is a path request only: `MRF_ReloadMesh`, `MRF_WatchMesh`, or `mrf
reload` and `mrf watch` with a path, as nothing there is a reference whose form ID could name it. A base request for an
art object, a grass type or an addon node reloads its model's path, as a path request does. The cases reload by path,
except the export, Papyrus, console and done cases, which reload placed objects by reference and by base too; the other
rows' reference and base entries come from what the reload code reaches.

| Model | Reloads correctly | Through | Notes | Beyond reloading the 3D |
| --- | :---: | --- | --- | --- |
| **Objects and the world** | | | | |
| Placed objects (statics, clutter, furniture, doors, activators, flora, plants, trees) | 🟢 | any | Clutter that physics moved reloads where it came to rest, at the same angle: the engine keeps its reference at its body. | Sounds that follow the object (a light's loop) are moved to the new 3D. |
| Scaled objects | 🟢 | any |  | — |
| Statics with a directional material (snow, moss), scaled or not | 🟢 | any |  | — |
| Lights and movable statics with a model | 🟢 | any |  | — |
| Animated containers and objects | 🟢 | any |  | — |
| An object the player holds or an actor sits on | 🟢 | any | It reloads where it is: the player grabs it again, and an actor on it is linked back to the marker it used. | The player grabs it again with the engine's grab once the new 3D is in; an actor on it is let go of the furniture first and linked back to the same marker after. |
| An object the model loader is still loading | 🟢 | any | Reloaded a few frames later, once it has loaded. | Requested again a few frames later. |
| Hazards | 🟢 | any |  | The hazard lets go of its model handle and loads the model again at its own update, instead of the cell's attach. |
| Placed water | 🟢 | any |  | Its water is taken out of the water system and the water collision manager and added back, as the cell's detach and attach do (Set3D does neither). |
| Generated water (lakes, sea) | 🟢 | path |  | The water system builds the water again from the new template. |
| Water templates (displacement, cell water, ripples) | 🟢 | path |  | The water system loads its templates again and rebuilds the water built from them. |
| Destruction stages a base preloads | 🟢 | path |  | The base's destruction preload is dropped and made again. |
| An object showing a damaged stage | 🟢 | any |  | — |
| Master particle systems (candle flames, chimney smoke, fire sparks) | 🟢 | path, base (the addon node) |  | The particle system manager lets go of the master; the nodes that showed it are registered with it again after the load. |
| Grass | 🟢 | path, base (the grass type) | A cell whose grass instances are not in memory has its grass generated again. | Each changed grass type is taken down with a copy of its cells' instance groups, built again from the new file, and given the groups back with their fade-in. A cell whose instances are not in memory has its grass generated again. |
| Object and terrain LOD blocks (`.bto`, `.btr`) | 🟢 | path |  | The loaded blocks are unloaded and loaded again through the LOD system. |
| Tree LOD (`.btt`) | 🟢 | path | Its blocks place billboards from the worldspace's tree LOD texture, so no tree mesh shows in them; a changed `.btt` reloads as the other LOD blocks do. | The loaded blocks are unloaded and loaded again through the LOD system. |
| **Actors** | | | | |
| Armor and weapon parts, first person too | 🟢 | any (base: the armor, addon or weapon) | A background helmet and the player's weapons show up a frame later, as after an equipment change; a part still loading is rebuilt once it has loaded. | Not a 3D reload: the changed parts come off the biped and the actor's model update builds them again, as at an equipment change. |
| Facegen heads | 🟢 | any (base: the NPC) | An actor too far away to have high process data gets its head built again as the console's `mfg` builds one. | Not a 3D reload: the head comes off and is built again by the actor's model update, or, for an actor without high process data, as the console's `mfg` builds one. |
| Heads built from head parts (hair, eyes, brows) | 🟢 | any (base: the head part or NPC) | The old head lets go of its parts a frame later, and the head is built again then; an actor far away too. | As facegen heads, a frame later, once the old head lets go of its parts. |
| Skeletons, of living and dead actors and the player's first person | 🟡 | any (base: the race or NPC) | The whole 3D reloads, as a race change does, and goes on with its animation state, as after a save load; an actor far away too. A dead body is built again in the new skeleton's pose and its ragdoll falls again, up to about 120 units from where it lay: the skeleton step gives it a new ragdoll, which the havok state the unload saves does not carry over to. | A living actor's animation graph state is saved before the unload, as a save saves it, and the load restores it. Nothing for a dead actor. |
| Animation objects (mugs, brooms, axes) | 🟢 | any (base: the animation object) | They show up a frame later; one still loading is rebuilt once it has loaded. | The actor's animation objects are removed and requested again, as its animation graph requests them. |
| An actor riding a horse | 🟢 | any | The rider stays on while the horse reloads. | — |
| Decapitated heads and necks (the race's decapitation armor) | 🟢 | path (a reference or base rebuilds the worn part, not the race's copies) | A decapitated actor wears it as an armor part, and the copies a race keeps for the session once an actor of it lost its head are loaded again. | The copies the race keeps for the session let go and are preloaded again. |
| Head part morphs (`.tri`) | 🟢 | path | Every loaded head with the part is built again. The face-gen manager's cached model of the part goes, and the face morph database reads the file again. | The face-gen manager's cached models of the changed head parts are erased, and a `.tri` that a head still holds is retired from the face morph database. |
| **Effects and magic** | | | | |
| Art effects on references (hit, script, enchantment art) | 🟢 | path, base (the art object) |  | Effects on a reloaded reference come off before the unload and go on the new 3D after; one whose art changed gets a new clone task. |
| Light spells (Candlelight) | 🟢 | path, base (the art object) |  | The effect's light comes off with its art and comes back with the new art. |
| Shader effects and their addon models | 🟢 | path |  | The effect's emitters and addon models are taken down and built again on the new 3D by its own initialization. |
| Summon portals | 🟢 | path, base (the art object) | One already playing gets its art cloned again, as one still cloning it does. | A portal already showing its art lets go of it and gets a new clone task. |
| Casting art on readied hands | 🟢 | path, base (the art object) |  | Detached from the hand and set again, which the caster's update clones from the new model. |
| Models equipped spells preload | 🟢 | path, base (an art object) |  | The spell's preload lets go of its models and preloads them again. |
| Bound weapons | 🟢 | any (base: the weapon) |  | As armor and weapon parts. |
| Projectiles | 🟢 | path | One already in flight shows the new mesh, with its speed, target, light and sounds. | Not a reload of the reference: its 3D is replaced in place by a clone of the new model, through Set3D, which keeps the transform; its light, sounds and havok follow. The clone pools actors keep for their arrows let go. |
| Projectile muzzle flashes | 🟢 | path | A flash showing goes, as a weapon change ends it; the next shot shows the new mesh. | A flash showing is cleared. |
| Explosions | 🟢 | path | One already playing shows the new mesh and keeps its age. | Not a reload of the reference: its 3D is replaced in place by a clone of the new model, through Set3D; its light, sounds and controllers follow. |
| Impact effects (blood sprays, sparks, arrow impacts) | 🟢 | path | Ones already playing show the new mesh and keep their age. | The playing particle's object is replaced under its parent by a clone of the new model, with the old one's local transform. |
| Default water splash (the engine's particle pool) | 🟢 | path | Splashes already playing show the new mesh. | As impact effects, for the clones the particle pool lent out; the pool is filled again from the new model. |
| Arrows stuck in the world | 🟢 | path | They show the new mesh where they are. | As projectiles. |
| Arrows stuck in actors | 🟢 | path | They show the new mesh on the same bone, with the time they had left. | The arrow's 3D is replaced on its bone by a clone of the new model, with its collision stripped as the engine strips it. |
| Debris | 🟢 | path | A piece already falling is spawned again with the new mesh where it is, moving as it moved, with the time it had left. | Not a reload: a new piece is spawned through the debris constructor at the old piece's body transform, with its velocities and the time it had left, and the old piece is killed. |
| Decals on objects and blood on weapons | 🟢 | any (with what they are on) | They go on the new 3D, as a save load puts saved decals back, with the time they had left. | Decals: each is recorded as a save records it and applied to the new 3D as a save load applies one, with its age and lifetime copied. Weapon blood: added to the new weapon with the old one's alpha and the time it had left. |
| Blood on actors' armor and skin | 🟡 | any (with the part) | Blood on a rebuilt part goes with it, as at an equipment change. The engine keeps it as a copy of the part's vertices it covers, and the box it was projected through in the part's own space, which meets the body only in the pose of the hit, so it cannot be applied to the new part as it was. | — |
| **Camera** | | | | |
| Camera shake (`actors\character\camerashake.nif`, `Game.ShakeCamera`) | 🟢 | path | The player camera loads it once; it is loaded again. | The camera's shake model is reset and its handle let go of; the camera's own init loads it again. |
| **Sky and map** | | | | |
| Atmosphere and clouds | 🟢 | path |  | Built again by the sky's own init. |
| Stars | 🟢 | path |  | The stars let go of their model and load it again at the sky's next exterior update. |
| Aurora | 🟢 | path |  | Built again by the sky. |
| World map cloud bank | 🟢 | path |  | Loaded again by the world map. |
| **Menus** | | | | |
| A menu's 3D item preview (inventory, magic, crafting) | 🟢 | path | The preview shows the new mesh while the menu is open. | The preview ends and is set up again, loading the selected item. |
| Models a menu loads while open (the skills menu's sky) | 🟢 | path |  | — |
| Lockpicking models | 🟢 | path | The preload the first game load makes is loaded again too. | The preload the first game load makes lets go of its handles and preloads again. |
| **Loaded on demand** | | | | |
| Models the engine loads when it needs them (menu fog, logo, loading screen models, explosion water splashes, dragon crash furrows) | 🟢 | path |  | — |

Not in the table: a mesh merged into an object LOD `.bto`, which is part of that `.bto` and changes when the `.bto` is
generated again and reloaded. Nor, as the tests found nothing to reload: static collections (the vanilla game places none), addon nodes
that are not master particle systems (every vanilla addon node is one), beast-form preloads (Beast Form preloaded no
model), dismembered limbs (no vanilla body part data has a limb model; decapitation goes through the race's armor, in
the table), the skeever mange (its file is not in the vanilla archives) and session preloads (always-loaded addon nodes
and the default blood and splash particles, which let go and preload again when they hold a reloaded path). The camera
paths of kill cams and loading screens (`meshes\cameras\`) are loaded while they play and let go of afterwards; they
were not tested. Large references and distant stand-ins are in the loaded cells or the sky cell the reload walks; none
was found outside them.

Some cases need an actor to act: readied hands, drawn weapons and the enchantment art on them, sitting down, a nocked
arrow, a summon portal. Neither the player's controls nor `startcombat` made anyone act in these runs, so they skip
(riding mounts through the console, which does not always take): casting art and drawn weapons come from an earlier
round with real input, and an actor sitting on reloaded furniture and a playing summon portal come from the reload's
design. Enchantment art on a drawn weapon and a nocked arrow were not seen. The test plugin makes the rest as the engine
does: a playing impact particle, a falling debris piece, an arrow stuck in an actor, blood on a weapon; the decals are
the ones real impacts left in the test scene.

The reload leaves the game as the engine's own paths would. The cell buffer stays: only when a buffered cell keeps a
changed model (one of its references shows it, or its generated water came from a changed template) is the buffer
emptied, as the console's `pcb` does, and those cells load again when the player comes back. A reloaded object goes
through the engine's unload and attach, so its scripts get OnUnload and then OnLoad, as at a Disable and Enable; an
actor rebuilt in place gets neither, as at an equipment change. What plays a changed model is made again as the engine
makes it, with what it had left: a debris piece through its constructor, a decal as a save load puts it back, blood on a
weapon as a hit adds it. A retired model stays in memory until its holder lets go.

Requests made during a loading screen, or while the map, a book, lockpicking, the skills or pause menu or character
creation is open, run once it closes: the game is paused under each, and some hold their own models (the map's LOD, a
book's or a lock's model) that a reload under them would load again. The inventory-style menus reload their preview in
place. A retired model is logged with its path. Head part models are not retired: the old head lets go of them a frame
later, so the path is requested again 2, 4, 8, 16, 32 and 64 frames later, and a holder that never lets go is logged.

## Building

`buildRelease.ps1` configures and builds with CMake, Ninja and vcpkg (set `VCPKG_ROOT`), and stages the DLL and PDB in
`dist/SKSE/Plugins`. One DLL serves SE and AE: CommonLibSSE-NG resolves addresses through the Address Library. VR
support is compiled out.

It also stages the Papyrus script in `dist/Scripts` and its source in `dist/Source/Scripts`. The compiled script is
committed, as building it takes the Creation Kit: after changing the `.psc`, run `buildPapyrus.ps1`, which compiles it
with the Creation Kit's compiler against the vanilla sources (extracted from `Data\Scripts.zip` when they are not), and
commit the `.pex`. It finds the game through `-SkyrimPath`, `SKYRIM_PATH`, the registry or the Steam libraries.

## Testing

The matrix above comes from the in-game tests in [test/](test/README.md): a test plugin that serves substitute bytes
for a mesh, reloads it and checks what the game shows, driven by a PowerShell runner that sets an MO2 instance up and
puts it back afterwards. Every export, Papyrus function, mod event and console command in the tables above has a case
too: the Papyrus ones call the script as a script does, the console ones type in the console. Build with
`-DMRF_BUILD_TESTS=ON` to get the plugin; `./test/Invoke-MRFTests.ps1 -Coverage` checks, without the game, that every
matrix row and every entry of those tables has a case.
