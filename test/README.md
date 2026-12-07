# In-game tests

The framework works on the running game, so it is tested there, by a small SKSE plugin, `MRFTest`: it serves
substitute bytes for a mesh, calls the framework's exports, makes actors act and reports what the game shows, and runs
the cases. A PowerShell runner sets the game up, starts a run and writes the results down. Every row of the reload
matrix in the main README is backed by at least one case here, so is every export, Papyrus function, mod event and
console command it lists, and the `audit` probe looks for models something holds that the framework does not know
about.

## Setup

- A Mod Organizer 2 instance with SKSE, the Address Library and the framework's mod folder. The tests have only run
  on AE 1.7; the plugin builds for SE too, but `audit`, `held`, `poolpaths`, `camerashake` and `lockpickpreload`
  read AE's model database.
- A vanilla game: the cases assume the vanilla meshes and where the game reads them from. Disable mods that replace,
  patch or serve them, a runtime patcher such as PGLite above all: its streams outrank the archives, so the watch
  cases that need a mesh only an archive has get one from its stream instead and fail.
- The save: `save\MRFTest.ess` (with its `.skse`), in the repo, which the run copies into the saves folder each time
  (the profile's, with MO2's local saves) and removes afterwards. It is a new game's player put at `WhiterunOrigin`
  (`coc` from the main menu) and saved by name. `New-MRFSave` makes it again, from a game started with
  `Start-MRFGame -NoLoad`. The cases pick their subjects near the player and skip when there is none, so another save
  (`Save` in the config, kept in the saves folder) works in another town with fewer cases.
- Build with the test plugin: configure with `-DMRF_BUILD_TESTS=ON`, then build as usual. The runner takes
  `buildRel\MeshReloadFramework.dll` and `buildRel\test\plugin\MRFTest.dll` (`BuildDir` changes the folder).
- Copy `MRFTest.config.example.psd1` to `MRFTest.config.psd1` and fill it in. That file is ignored by git.

## Running

```powershell
./test/Invoke-MRFTests.ps1                          # everything: set up, run, restore
./test/Invoke-MRFTests.ps1 -Name skeleton*, facegen  # some cases
./test/Invoke-MRFTests.ps1 -Scene Tundra            # one scene
./test/Invoke-MRFTests.ps1 -Attach -Name grass      # against a game that is already running both plugins
./test/Invoke-MRFTests.ps1 -Coverage                # check the cases against the README's matrix; no game
```

Name patterns take `*` and `?`. The runner starts the run with the plugin's `runcases` command and follows
`MRFTest\cases.txt`, where the plugin writes each result as it is done; it gives up when the game exits, or when no
result came for `-StallMinutes` (10).

Every row of the reload matrix in the [README](../README.md) has at least one case, but a 🔴 row, which the framework
does not reload, and each case's `Row` in
`plugin/Cases.cpp` says which: it
starts a matrix row's text, names an export, a Papyrus function (`MeshReloadFramework.MRF_ReloadMesh`), a mod event or
a console command (`mrf watch <target>`), is `(audit)`, or is `Not in the table: <item>` for something the text of
the matrix's section names outside the table (the cell buffer). So does every entry the README's Exports, Papyrus and Console tables list (the first cell of a row):
a case's `Row` names it, or its `Covers`, the list of the other entries a case exercises (a watch case's unwatch). The
Papyrus cases call the script through the VM as a script does, and the console cases type in the console through its
menu. `-Coverage` lists matrix rows and API entries no case covers and cases that name nothing, and fails if there are
any; run it after adding a row, an export, a Papyrus function, a console command or a case.

Without `-Attach`, the runner closes Mod Organizer, backs up the profile and the framework mod's `SKSE\Plugins` folder
to the temp folder, deploys the build, adds a temporary `MRFTest` mod that also carries the committed
`papyrus\Scripts\MeshReloadFramework.pex`, starts the game through MO2's `moshortcut://`, loads the save, runs the
cases scene by scene, quits and puts everything back. Nothing is saved in game; the cases travel with `cow`, never
`coc`. With `-Attach`, the framework's script has to be in the game's data already, as a release installs it. The
game loads only the loose files it had at startup, so the watch cases watch `meshes\mrftest\watch.nif`, which the
runner puts in the test mod before the game starts, from a copy of a vanilla mesh an earlier run kept in the command
folder: on a fresh setup they skip once, keep the copy, and run from the next run on. Loose files a case writes
elsewhere land in MO2's overwrite folder; the case removes them, and the restore removes the folders they leave empty.

The test plugin starts the game windowed at 1280x720 whatever the display settings say (it changes what the engine's init
hands the renderer), as the cases read what the engine holds, not what it shows. The window is left to Windows: a
click on it or its title bar activates it and brings it in front, and it moves, minimizes and closes, as any window.
The game takes no input through it, whichever window has the focus, as the plugin cuts the game off where it reads its
input: DirectInput's keyboard and mouse are never acquired (their `Acquire` fails, as while another application has
them), so they read nothing and the mouse never takes the cursor; XInput's gamepads are not connected and get no
vibration; `GetAsyncKeyState`, `GetKeyState` and `GetKeyboardState` see no key down (the main loop reads alt-tab with
the first); and the window's keyboard, client-area mouse and raw input messages are taken out of the engine's message
loop (`PeekMessageA`) before any window procedure sees them, the game's or a plugin's, with the system keys left to
Windows (alt-F4, alt-space). The plugins and other modules of the process that are not Windows' own get the same key
and gamepad imports, and none of them can clip the cursor to the window (a `ClipCursor` with a rectangle does
nothing; SSE Display Tweaks' `LockCursor` does that). Over the window, the system's cursor shows. `probe input` says
whether the game's keyboard and mouse can be acquired and the message loop is filtered; `probe window` says whether
the window is the foreground one, how the cursor is clipped and where the menus' cursor is, which moves only with
mouse input the game reads. The plugin sets `bAlwaysActive:General`, without which the engine's main loop sleeps while
its window is not the active one. It turns off the camera that circles the player after two minutes without input: it
hooks `TESCamera::SetState` as NoIdleVanityCameraSKSE does and drops the switch to the auto vanity camera. A new game
(the `coc` that makes the save) asks whether to turn Survival Mode on, in a message box that keeps the game from
saving: the plugin answers No as it shows, and reports every message box (`@message box` in `results.txt`).

Cases that need an actor to act make it act through the calls the controls and the AI make, so the game needs no
input: the player draws and readies its hands as the ready-weapon control does (`draw`), nocks an arrow with the attack
control's action (`action`) and sits on a chair placed at it; an NPC draws in combat started as the engine starts it
(`combat`).

Each run writes `test/results/<time>/`: `results.md` with one line per case (pass, fail, skip with the reason, or
info), the framework's log lines from the run, `run.log` with every command the cases sent and what it returned, and
the audit reports.

## Cases

A case is a file of its own in `plugin/cases/`, a C++ function that takes the run (`Harness::Run`, which holds the
actors earlier cases used up) and returns a `Harness::Result`: pass, fail, skip (nothing to test here; the detail says
why) or info (a report, no verdict). `plugin/Cases.cpp` is the main file: it declares every case and lists them in the
order they run, each with its `Row`, the other API entries it `Covers`, and its scene, and it lists the scenes in the
order they run with the commands that travel there. The cases of a scene run together.

A case runs on the runner's thread, never the main one, and does what a person would type: each step is a command line
of the plugin (the commands and probes below), which `Harness::invoke` and `Harness::probe` post to the main thread
and wait for, so a case can sleep and wait for the game in between. `plugin/Harness.h` has the rest: swapping a mesh
and checking the probe shows it (`swap`, `change`), picking subjects (`findReferences`, `selectActor`, `forms`...),
acting (`draw`, `enterCombat`), the done callback and watch checks, and `Finally` for what a case puts back however it
ends. Cases pick their subjects near the player, skip when there is none, and put back what they change (served bytes,
camera, time scale; equipment they added stays).

To add one: a file in `plugin/cases/` with the function, its declaration and its line in `Cases.cpp`, then a build and
`-Coverage`.

The commands and probes are in `plugin/tools/`, a file per component (the model database, the world, actors, effects,
preloads, the framework's API, the window...), declared in `tools/Tools.h`; `tools/Commands.cpp` holds the tables that
name them, and `plugin/MRFTest.cpp` the plugin's entry and the command file.

## How a case checks a reload

Most cases serve a mesh with the bytes of `magic\frostbarrier01.nif`, whose shapes are named `IceMesh`, reload it,
and look for those shapes where the mesh shows (`probe find <ref>|icemesh` counts them in a reference's 3D). Then
they serve the original again, reload, and check that the shapes are gone. Where a probe shows content rather than
names (sky, water, grass), the case compares the probe's output before and after instead. Facegen heads are
checked by a one-letter edit of a texture path in the actor's own facegen file, as another file fails the engine's
head-part check and the head is then built from parts.

## Commands

The plugin reads `commands.txt` and appends to `results.txt` in `Documents\My Games\<game>\SKSE\MRFTest\`, which is
how the runner starts a run and how a command can be tried by hand (`Invoke-MRF`, `Get-MRFProbe` in `MRFTest.psm1`);
the cases run the same commands in the plugin. A line is a verb and arguments separated by `|` (paths may hold spaces).
`help` lists everything; the main ones:

| Command | Does |
| --- | --- |
| `runcases <names>\|<scenes>\|<setup>` | Runs the cases (comma-separated name patterns and scenes, all when empty; setup 1 turns god mode on first) on a thread of their own, writing each result to `cases.txt`. `listcases` lists them in order. |
| `serve <path>\|<source>` | Serves `path` with the bytes `source` has, through the resource registry. `restore <path>` serves the original again. |
| `servefile <path>\|<file>` | Serves `path` with a local file's bytes. `dump <path>\|<file>` writes what the game reads. |
| `mesh <path>`, `ref <ref>`, `base <form>` | Call `MRF_ReloadMesh`, `MRF_ReloadReference` and `MRF_ReloadBase`. |
| `watch <path>`, `unwatch <path>`, `watchref <ref>`, `unwatchref <ref>`, `watchbase <form>`, `unwatchbase <form>` | Call `MRF_WatchMesh`, `MRF_UnwatchMesh`, `MRF_WatchReference`, `MRF_UnwatchReference`, `MRF_WatchBase` and `MRF_UnwatchBase`. |
| `servenew <path>\|<source>` | As `serve`, for a path no file is at; `restore` then serves nothing. |
| `addonflags <addon>\|<hex>` | Sets an addon node's DNAM flags (1 master particle system, 2 always loaded): every vanilla addon node is a master particle system, so the addon node cases make one an ordinary or an always-loaded one, as a mod's would be, and set it back. |
| `preloadalways`, `preloadbodyparts`, `preloadblood` | TES lets go of its preload of the always-loaded addon nodes, of every body part data's models, or of the default blood and splash particles, and makes it again, as a load does. |
| `setlimb <body part data>\|<part>\|<model>` | Sets a body part's limb model (NAM1), which no vanilla body part data sets. |
| `switchrace <actor>\|<race>` | Changes an actor's race as `Actor.SetRace` does (an editor ID or a form ID). |
| `beastform <actor>\|[off]` | Builds an NPC's beast-form preload, as its AI update does for an NPC that changed into a beast race after a save load (`Actor::FinishLoadGame` flags it), or with `off` removes it. |
| `setmodel <form>\|<model>` | Sets a form's model path, as records spell it (relative to `meshes\`): the watch cases point a static's base at the loose file they watch, and set it back. |
| `donereset` | Forgets what the done callback and the `MRF_` mod events reported; `probe done` and `probe modevents` list what came since. |
| `provide <path>`, `unprovide <path>` | The test plugin is a watch provider: it takes the watches of the paths `provide` lists (serve them too) and declines the rest. `probe provided` lists the paths MRF asked it to watch and it took. |
| `providerstop`, `providerstart` | Unregister and register again that provider, through `MRF_UnregisterWatchProvider` and `MRF_RegisterWatchProvider`. |
| `servechange <path>\|<source>` | Serves the path the source's bytes and calls `MRF_NotifyStreamChanged`, as a provider does once it rebuilt a stream. |
| `listen <path>`, `unlisten <path>`, `changesreset` | Call `MRF_WatchFile` and `MRF_UnwatchFile` with a callback that records the changes `probe changes` lists, and forget them. |
| `donestop`, `donestart` | Unregister and register again the done callback `probe done` reads, through `MRF_UnregisterReloadDoneCallback` and `MRF_RegisterReloadDoneCallback`. |
| `consoletype <line>` | Types the line in the open console through its menu's own callback, as the player does (`menu open\|Console` first). `mrf` writes what it prints to the framework's log too, which the cases read. |
| `writeloose <path>\|<file>`, `removeloose <path>` | Copies a local file to `Data\<path>` through the game's file system (MO2's overwrite), and removes it again with the folders it leaves empty. `probe loose <path>` says whether one is there. |
| `papyrus <function>\|<argument>` | Calls a function of the `MeshReloadFramework` script through the VM, as a script does. The VM answers a frame or more later; `probe papyrus <function>` shows what it returned, `pending` until then. |
| `console <command>` | Runs a console command, e.g. `console player.placeatme 000999E6`. |
| `cast <spell>\|<target>` | The player casts at once. |
| `menu open\|<menu>`, `camera first`, `movemiddle <actor>`, `decapitate <actor>`, `shake <strength>\|<seconds>`, `dismount <actor>`, `grab <ref>`, `showpreview <form>` | Set up a state. |
| `push <ref>\|<x>\|<y>\|<z>` | Sets the velocity of a reference's bodies in game units a second, freeing a body the cell keeps fixed first, as a knock does. |
| `spawnparticle <path>`, `spawndebris <path>`, `attacharrow <actor>\|<projectile>`, `weaponblood <actor>`, `bloodhit <actor>\|<ammo>\|<bow>`, `decal <ref>` | Make what an impact, a hit or a destruction makes: a playing particle, a debris piece with a body, an arrow stuck in an actor, blood on its weapons, an arrow shot into it for blood on its body, a decal. |
| `kill <actor>`, `knock <actor>`, `resurrect <actor>` | Kill, knock into its ragdoll and resurrect through the engine: the console's `kill` compiled on the player does not reach another actor. A body killed after a knock lies as a dead body does. |
| `recruit [actor]` | Makes the actor the player's follower through the follower quest's script, as the dialogue does; without one, dismisses the follower. `probe following <actor>` shows whether it comes along. |
| `draw <actor>\|1 or 0` | Draws or sheathes the actor's weapon, or readies or lowers its hands, through `Actor::DrawWeaponMagicHands`, which the ready-weapon control calls for the player. An actor other than the player sheathes again at once outside combat. |
| `action <actor>\|<action>` | Performs an action (`ActionRightAttack`, `ActionRightRelease`, an editor ID or a form ID) as a control or the AI does: with the bow drawn, the attack nocks an arrow and holds it. |
| `combat <actor>\|[target or stop]` | Starts combat with the target (the player by default) through `Actor::StartCombat`, or stops it; the console's `startcombat` starts none in this game. |
| `newscol <model>` | Makes a static collection form with the model, as a mod's record is (the vanilla game has none), and places it at the player. |
| `control ready\|keyboard\|0x13\|1\|0\|Ready Weapon` | Hands a button event to one of the player's control handlers. |
| `probe <kind> ...` | Reports state: `find`, `names`, `ref`, `face`, `headparts`, `casting`, `effects`, `sky`, `water`, `waterupdates`, `grass`, `masters`, `masterholders`, `poolpaths`, `held`, `handleholders`, `entry`, `loaded`, `papyrus`, `done`, `modevents`, `loose`, `served`, `gamehour`, `provided`, `changes`, `addons`, `addonrefs`, `withaddons`, `setting`, `beastpreload`, `playerflags`, `enchantart`, `audit`, `unvisited`, `controls`, `camerashake`, `lockpickpreload`, `decapitation`, `buffer`, `particles`, `debris`, `arrows`, `weaponblood`, `decals`, `decalowners`, `skindecals`, `place`, `grabbed`, `preview`, `trientry`, `projectiles` (every projectile the manager keeps, pending ones too), `window`, `input`, `camera` and more. |

`probe audit` lists every model the database holds (a handle, or a node reference besides its own) that
`MRF_ForEachLoadedModel` does not report, named from the records and a list of paths the engine hard-codes; copies the
engine keeps per scale or directional material are tagged. Some of those the framework reloads without reporting them
(sky, water, grass, particle masters); anything else is a holder to look at, and `handleholders`,
`masterholders` and `waterupdates` narrow down who holds it.
