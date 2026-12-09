# MeshReloadFramework

An SKSE plugin for Skyrim SE and AE that facilitates hot reloading of meshes in-game, without a cell or save reload. Other plugins drive it through its exports, scripts through its Papyrus functions, and/or through the `mrf` console command.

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

The functions return false for None or an empty path, and otherwise as the exports do. Those that
walk what the game shows run on the main thread, so a call waits up to a frame; the others return at once. The record
pointer and the weight counterpart flag of `MRF_LoadedModel` have no Papyrus equivalent.

The done callback reaches scripts as SKSE mod events, one per request, for `RegisterForModEvent`:

| Event | Arguments |
| --- | --- |
| `MRF_MeshReloaded` | `strArg`: the path, spelled as `MRF_GetLoadedModels` spells paths (lowercase, backslashes, under `meshes\`). Also sent for a watched path's change. |
| `MRF_ReferenceReloaded` | `sender`: the reference. Also sent for a watched reference's change. |
| `MRF_BaseReloaded` | `sender`: the base form. Also sent for a watched base's change. |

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

## What is reloaded

`MRF_ReloadMesh` lets go of every holder of the old model, has the engine release what only its databases hold, as at a
worldspace change, and has it load the mesh again, in one task between two frames. A model that something the reload
does not reach still holds through the release is retired from the database, and so are the copies the engine keeps of
it per scale and directional material: that holder keeps the old model until it lets go, and every later load reads the
new bytes. `MRF_ReloadReference` and `MRF_ReloadBase` reload only what comes
from the reference or the form (an art object's, grass type's or addon node's path is reloaded as `MRF_ReloadMesh`
reloads it): another reference that shows the same mesh keeps the old model, which is retired, so that reference shows
the new one once it loads its 3D again. 🟢 reloads as if the game had loaded the new mesh, 🟡 reloads with a
caveat, 🔴 is not reloaded, and — is a model the engine does not load on its own, so there is nothing to reload; the
notes say why. Through says which requests reload it: any of the three, or only a path (`MRF_ReloadMesh`,
`mrf reload <path>`) and the bases named. Steps is what the reload does for it, in order. *Unload* is the reference's
Set3D with no 3D, as a cell detach does it; *purge* is the engine's release of what only its databases hold, as at a
worldspace change, after which a model something still holds is retired; *attach* is TES's attach, which loads the 3D
again, as a cell attach does, and shows it at once instead of fading it in. The purge leaves the cell buffer as vanilla
play does, unless a buffered cell keeps a changed model (one of its references shows it, or its generated water came
from a changed template): then it empties the buffer as the console's `pcb` does, and those cells load again from the
new files when the player comes back.

| Model | Reloads correctly | Through | Notes | Steps |
| --- | :---: | --- | --- | --- |
| **Objects and the world** | | | 1. |. |
| Placed objects (statics, clutter, furniture, doors, activators, flora, plants, trees) | 🟢 | any | Clutter that physics moved reloads where it came to rest, at the same angle: the engine keeps its reference at its body. | 1. Unload.<br>2. Purge.<br>3. Attach.<br>4. The sounds that follow it (a light's loop) follow the new 3D. |
| Scaled objects | 🟢 | any |  | 1. Unload.<br>2. Purge.<br>3. Attach. |
| Statics with a directional material (snow, moss), scaled or not | 🟢 | any |  | 1. Unload.<br>2. Purge.<br>3. Attach. |
| Lights and movable statics with a model | 🟢 | any |  | 1. Unload.<br>2. Purge.<br>3. Attach. |
| Static collections | 🟢 | any | The vanilla game has no static collection form; tested with one made with a static's model and placed. | 1. Unload.<br>2. Purge.<br>3. Attach. |
| Large references and distant stand-ins | 🟢 | any | They are in the loaded cells or the worldspace's sky cell, which the reload walks; none was found outside them. | 1. Unload (the sky cell's references too).<br>2. Purge.<br>3. Attach. |
| Animated containers and objects | 🟢 | any |  | 1. Unload.<br>2. Purge.<br>3. Attach. |
| An object the player holds or an actor sits on | 🟢 | any | It reloads where it is: the player grabs it again, and an actor on it is linked back to the marker it used. | 1. The player lets go of it; the actor on it is unlinked from the furniture.<br>2. Unload.<br>3. Purge.<br>4. Attach.<br>5. The player grabs it again; the actor is linked back to the same marker. |
| An object the model loader is still loading | 🟢 | any | Reloaded a few frames later, once it has loaded. | 1. Left as it is.<br>2. Once loaded, a few frames later: unload.<br>3. Purge.<br>4. Attach. |
| Hazards | 🟢 | any |  | 1. Unload.<br>2. The hazard lets go of its model handle.<br>3. Purge.<br>4. The hazard loads its model at its own update. |
| Placed water | 🟢 | any |  | 1. Its water leaves the water system and the water collision manager.<br>2. Unload.<br>3. Purge.<br>4. Attach, which adds the water back. |
| Generated water (lakes, sea) | 🟢 | path |  | 1. The water system lets go of the water.<br>2. Purge.<br>3. The water system builds it again from the new template. |
| Water templates (displacement, cell water, ripples) | 🟢 | path |  | 1. The water system lets go of its templates.<br>2. Purge.<br>3. It loads them again and rebuilds the water built from them. |
| Destruction stages a base preloads | 🟢 | path |  | 1. Unload the references.<br>2. The base drops its destruction preload.<br>3. Purge.<br>4. Attach.<br>5. The base preloads again for the references that count in it. |
| An object showing a damaged stage | 🟢 | any |  | 1. Unload.<br>2. Purge.<br>3. Attach, which shows the stage. |
| Master particle systems (candle flames, chimney smoke, fire sparks) | 🟢 | path, base (the addon node) |  | 1. The particle system manager lets go of the master.<br>2. Purge.<br>3. The value nodes that showed it register with the manager again. |
| Addon nodes that are not master particle systems | 🟢 | any (base: the addon node) | Every vanilla addon node is a master particle system; tested with one shown nearby made an ordinary one with a model of its own. The objects with a value node for it reload, and their attach clones the new model under it. | 1. Unload the objects with a value node for it.<br>2. Purge.<br>3. Attach, which clones the new model under the value node. |
| Always-loaded addon nodes | 🟢 | path, base (the addon node) | None in the vanilla game; tested with an addon node flagged so. | 1. TES lets go of its always-loaded preload.<br>2. Purge.<br>3. TES preloads again, as a save load does. |
| Grass | 🟢 | path, base (the grass type) | A cell whose grass instances are not in memory has its grass generated again. Grass a plugin keeps on cells of its own, which no list of the world holds (No Grass In Objects NG loading only from its grass cache), comes down and loads again with the grass of the whole grass radius, through the engine's grass grid disable and enable, which the player's cell change runs; such a plugin follows them. | 1. Each changed grass type comes down, with a copy of its cells' instance groups (retried each frame while a loader thread still creates a cell's grass, which takes a few frames, and given up after a minute).<br>2. Purge.<br>3. It is built from the new file and gets the groups back, fading in; a cell without its instances in memory generates its grass again.<br>4. When a changed type is on a plugin's own cells: the grass grid's disable before the purge, its enable after. |
| Object and terrain LOD blocks (`.bto`, `.btr`) | 🔴 | — | Not reloaded: the blocks the LOD system loaded keep the old file until it loads them again (a restart does). | — |
| Tree LOD (`.btt`) | 🔴 | — | Not reloaded, as the other LOD blocks. Its blocks place billboards from the worldspace's tree LOD texture, so no tree mesh shows in them. | — |
| A mesh merged into an object LOD `.bto` | 🔴 | — | Part of the `.bto`, which keeps it as it was merged, and the `.bto` is not reloaded (above). | — |
| **Actors** | | | 1. |. |
| Armor and weapon parts, first person too | 🟢 | any (base: the armor, addon or weapon) | A background helmet and the player's weapons show up a frame later, as after an equipment change; a part still loading is rebuilt once it has loaded. | 1. The changed parts come off both bipeds.<br>2. Purge.<br>3. The actor's model update builds them again, as at an equipment change. |
| Facegen heads | 🟢 | any (base: the NPC) | An actor too far away to have high process data gets its head built again as the console's `mfg` builds one. | 1. The head and its facegen handle come off.<br>2. Purge.<br>3. The actor's model update builds the head again (`mfg`'s build for an actor without high process data). |
| Heads built from head parts (hair, eyes, brows) | 🟢 | any (base: the head part or NPC) | The old head lets go of its parts a frame later, and the head is built again then; an actor far away too. | 1. The head comes off; the face-gen manager's cached models of the parts are erased.<br>2. Purge (the old head keeps its parts a frame longer).<br>3. A frame later the head is built again. |
| Skeletons, of living and dead actors and the player's first person | 🟢 | any (base: the race or NPC) | The whole 3D reloads, as a race change does, and goes on with its animation state, as after a save load; an actor far away too. A follower keeps following. A dead body lies where it lay. | 1. A living actor's animation graph state is saved, as a save saves it, and its links to other graphs are undone.<br>2. Unload the whole 3D.<br>3. Purge.<br>4. The model update's skeleton step loads it again (a dead body: loaded first, then attached as the model loader attaches one, so it keeps its process and its saved ragdoll state).<br>5. A living actor's havok is set up again, as the attach of a loaded one does: the skeleton step leaves the character controller out of the havok world.<br>6. The graph state is restored and the links made again.<br>7. SKSE's NiNodeUpdateEvent. |
| Animation objects (mugs, brooms, axes) | 🟢 | any (base: the animation object) | They show up a frame later; one still loading is rebuilt once it has loaded. | 1. The actor's animation objects are removed.<br>2. Purge.<br>3. They are requested again, as its animation graph requests them. |
| An actor riding a horse | 🟢 | any | The rider stays on while the horse reloads. A horse or rider in the middle of mounting or dismounting reloads a few frames later, once that ended: the two play a paired animation, which a new graph is no partner of. | 1. Waits until a mount or dismount ends.<br>2. The horse's graph link to the rider's is undone, as a dismount undoes it.<br>3. Unload.<br>4. Purge.<br>5. Load.<br>6. The horse's new graph is linked to the rider's again, as mounting links them. |
| Decapitated heads and necks (the race's decapitation armor) | 🟢 | path (a reference or base rebuilds the worn part, not the race's copies) | A decapitated actor wears it as an armor part, and the copies a race keeps for the session once an actor of it lost its head are loaded again. The races whose actors wear the same armor share its models, which the race decapitated last holds; the others keep empty copies, and so they do after the reload. | 1. The worn part comes off, as armor parts; the race's session copies let go.<br>2. Purge.<br>3. The race preloads the armor again and fills the copies, each with the new models of the ones it held. |
| Beast-form preloads (NPCs changed into a werewolf or vampire lord) | 🟢 | any | An NPC that changed into a beast race keeps the models of its own race's skin and of its armor preloaded, to change back; the engine builds that preload at a save load, and the player keeps none. Tested with a guard changed into a werewolf. | 1. Purge.<br>2. When a changed path stayed loaded, the NPCs' beast-form preloads let go.<br>3. Purge again.<br>4. They are made again from the new file, as a save load makes them. |
| Dismembered limbs (a body part's limb model) | 🟢 | path | Nothing shows it: cutting a part off hides the actor's own skin partitions, and a decapitated actor wears the race's decapitation armor (above). TES preloads it for the session with the body part data's other models; no vanilla body part data has one, so a head was given one. | 1. Purge.<br>2. When a changed path stayed loaded, TES's preload of the body part data's models lets go.<br>3. Purge again.<br>4. TES preloads again, as a save load does. |
| The skeever mange (`creatures\rat\mange.nif`) | — | — | The engine names it only to spare the file the NIF loader's old skin warning, and loads it nowhere. A mod that shows it does so as one of the models above. | — |
| Head part morphs (`.tri`) | 🟢 | path | Every loaded head with the part is built again. The face-gen manager's cached model of the part goes, and the face morph database reads the file again. | 1. The heads with the part come off; the face-gen manager's cached models of the part are erased.<br>2. Purge; a `.tri` a head still holds is retired from the face morph database.<br>3. The heads are built again. |
| **Effects and magic** | | | 1. |. |
| Art effects on references (hit, script, enchantment art) | 🟢 | path, base (the art object) |  | 1. The effects' art comes off before anything unloads.<br>2. Purge.<br>3. The effects go on the new 3D; one whose art changed gets a new clone task. |
| Light spells (Candlelight) | 🟢 | path, base (the art object) |  | 1. The effect's light comes off with its art.<br>2. Purge.<br>3. Both come back with the new art. |
| Shader effects and their addon models | 🟢 | path |  | 1. The effect's emitters and addon models come down.<br>2. Purge.<br>3. The effect's own initialization builds them again on the 3D. |
| Summon portals | 🟢 | path, base (the art object) | One already playing gets its art cloned again, as one still cloning it does. | 1. A portal showing its art lets go of it.<br>2. Purge.<br>3. It gets a new clone task. |
| Casting art on readied hands | 🟢 | path, base (the art object) |  | 1. The art is detached from the hand.<br>2. Purge.<br>3. It is set again, and the caster's update clones the new model. |
| Models equipped spells preload | 🟢 | path, base (an art object) |  | 1. The spell's preload lets go of its models.<br>2. Purge.<br>3. It preloads them again. |
| Bound weapons | 🟢 | any (base: the weapon) |  | 1. The weapon part comes off.<br>2. Purge.<br>3. The actor's model update builds it again, as armor and weapon parts. |
| Projectiles | 🟢 | path | One already in flight shows the new mesh, with its speed, target, light and sounds. | 1. The clone pools actors keep for their arrows let go.<br>2. Purge.<br>3. Each projectile's 3D is replaced in place by a clone of the new model through Set3D, which keeps the transform; its light, sounds and havok follow.<br>4. Its animation graph (a fireball's) is let go of and built for the new model, as at a launch. |
| Projectile muzzle flashes | 🟢 | path | A flash showing goes, as a weapon change ends it; the next shot shows the new mesh. | 1. A flash showing is cleared.<br>2. Purge.<br>3. The next shot clones the new model. |
| Explosions | 🟢 | path | One already playing shows the new mesh and keeps its age. | 1. Purge.<br>2. Each explosion's 3D is replaced in place by a clone of the new model through Set3D; its light, sounds and controllers follow.<br>3. An animation graph is built for the new model. |
| Impact effects (blood sprays, sparks, arrow impacts) | 🟢 | path | Ones already playing show the new mesh and keep their age. | 1. Purge.<br>2. Each playing particle's object is replaced under its parent by a clone of the new model, with the old one's local transform. |
| Default water splash (the engine's particle pool) | 🟢 | path | Splashes already playing show the new mesh. | 1. The particle pool's entry lets go of the master.<br>2. Purge.<br>3. The pool is filled from the new model.<br>4. The clones it lent out are replaced, as impact effects. |
| Default blood and splash particles (`sBloodParticleDefault`, `sSplashParticles`) | 🟢 | path | TES preloads them for the session; the vanilla game sets only the splash, the blood setting is empty. Other preloads of the splash keep the old file in memory, retired, until they let go; they show nothing, and the next splash loads the new file. | 1. TES lets go of its session preload.<br>2. Purge.<br>3. TES preloads again, as a save load does. |
| Arrows stuck in the world | 🟢 | path | They show the new mesh where they are. | 1. Purge.<br>2. Each arrow's 3D is replaced in place by a clone of the new model, as projectiles. |
| Arrows stuck in actors | 🟢 | path | They show the new mesh on the same bone, with the time they had left. | 1. Purge.<br>2. Each arrow is replaced on its bone by a clone of the new model, its collision stripped as the engine strips it. |
| Debris | 🟢 | path | A piece already falling is spawned again with the new mesh where it is, moving as it moved, with the time it had left. | 1. Purge.<br>2. A new piece is spawned through the debris constructor at the old piece's body transform, with its velocities and the time it had left.<br>3. The old piece is killed. |
| Decals on objects and blood on weapons | 🟢 | any (with what they are on) | They go on the new 3D, as a save load puts saved decals back, with the time they had left. | 1. Each decal is recorded, as a save records it.<br>2. Unload.<br>3. Purge.<br>4. Attach.<br>5. The decals are applied to the new 3D as a save load applies them, with their age and lifetime; weapon blood goes on the new weapon with the old one's alpha and time left. |
| Blood on actors' armor and skin | 🟡 | any (with the part) | Blood on a rebuilt part goes with it, as at an equipment change. The engine keeps it as a copy of the part's vertices it covers, and the box it was projected through in the part's own space, which meets the body only in the pose of the hit, so it cannot be applied to the new part as it was. | 1. Goes with the part, as armor and weapon parts. |
| **Camera** | | | 1. |. |
| Camera shake (`actors\character\camerashake.nif`, `Game.ShakeCamera`) | 🟢 | path | The player camera loads it once; it is loaded again. | 1. The camera resets its shake model and lets go of its handle.<br>2. Purge.<br>3. The camera's own init loads it again. |
| Camera paths of kill cams and loading screens (`meshes\cameras\`) | 🟢 | path | Loaded while one plays and let go of after, so the next one reads the new file. Checked between kill cams, not while one plays. | 1. Purge; one playing keeps the old file, retired, until it ends.<br>2. The next one reads the new file. |
| **Sky and map** | | | 1. |. |
| Atmosphere and clouds | 🟢 | path |  | 1. The sky lets go of them.<br>2. Purge.<br>3. The sky's own init builds them again. |
| Stars | 🟢 | path |  | 1. The stars let go of their model.<br>2. Purge.<br>3. The sky loads it again at its next exterior update. |
| Aurora | 🟢 | path |  | 1. The sky lets go of it.<br>2. Purge.<br>3. The sky builds it again. |
| World map cloud bank | 🟢 | path |  | 1. The world map lets go of it.<br>2. Purge.<br>3. The world map loads it again. |
| **Menus** | | | 1. |. |
| A menu's 3D item preview (inventory, magic, crafting) | 🟢 | path | The preview shows the new mesh while the menu is open. | 1. The preview ends.<br>2. Purge.<br>3. It is set up again, loading the selected item. |
| Models a menu loads while open (the skills menu's sky) | 🟢 | path |  | 1. Purge; an open menu keeps the old model, retired, until it closes.<br>2. The next opening reads the new file. |
| Lockpicking models | 🟢 | path | The preload the first game load makes is loaded again too. | 1. The preload the first game load makes lets go of its handles.<br>2. Purge.<br>3. It preloads again. |
| **Loaded on demand** | | | 1. |. |
| Models the engine loads when it needs them (menu fog, logo, loading screen models, explosion water splashes, dragon crash furrows) | 🟢 | path |  | 1. Purge; a holder keeps the old model, retired, until it lets go.<br>2. The next load reads the new file. |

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
for a mesh, reloads it and checks what the game shows, with the cases in it, one file each, and a PowerShell runner
that sets an MO2 instance up, starts a run and puts the instance back afterwards. Every export, Papyrus function, mod event and console command in the tables above has a case
too: the Papyrus ones call the script as a script does, the console ones type in the console. Build with
`-DMRF_BUILD_TESTS=ON` to get the plugin; `./test/Invoke-MRFTests.ps1 -Coverage` checks, without the game, that every
matrix row and every entry of those tables has a case.
