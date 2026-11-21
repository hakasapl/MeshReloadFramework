# In-game tests

The framework works on the running game, so it is tested there: a small SKSE plugin, `MRFTest`, serves substitute
bytes for a mesh, calls the framework's exports and reports what the game shows, and a PowerShell runner drives it
through a command file. Every row of the reload matrix in the main README is backed by at least one case here, and
the `audit` probe looks for models something holds that the framework does not know about.

## Setup

- A Mod Organizer 2 instance with SKSE, the Address Library and the framework's mod folder. The tests have only run
  on AE 1.7; the plugin builds for SE too, but `audit`, `held`, `poolpaths`, `camerashake` and `lockpickpreload`
  read AE's model database.
- A save in a town. The cases were written in Whiterun's market; they pick their subjects near the player and skip
  when there is none, so another town works with fewer cases.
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

Every row of the reload matrix in the [README](../README.md) has at least one case, and each case's `Row` says which:
it starts a matrix row's text, names an export, is `(audit)`, or is `Not in the table: <item>` for something the notes
under the matrix name. `-Coverage` lists matrix rows no case covers and cases whose `Row` names nothing, and fails if
there are any; run it after adding a row or a case.

Without `-Attach`, the runner closes Mod Organizer, backs up the profile and the framework mod's `SKSE\Plugins` folder
to the temp folder, deploys the build, adds a temporary `MRFTest` mod, starts the game through MO2's `moshortcut://`,
loads the save, runs the cases scene by scene, quits and puts everything back. Nothing is saved in game; the cases
travel with `cow`, never `coc`.

A few cases need an actor to act (drawing a weapon, readying hands, nocking an arrow, sitting down, riding). They try
the player's control handlers, then real keys with `SendInput` once the game window is in front, or `startcombat` for an
NPC, and skip when nobody acts; `probe controls` shows what decides it.

Each run writes `test/results/<time>/`: `results.md` with one line per case (pass, fail, skip with the reason, or
info), the framework's log lines from the run, and the audit reports.

## How a case checks a reload

Most cases serve a mesh with the bytes of `magic\frostbarrier01.nif`, whose shapes are named `IceMesh`, reload it,
and look for those shapes where the mesh shows (`probe find <ref>|icemesh` counts them in a reference's 3D). Then
they serve the original again, reload, and check that the shapes are gone. Where a probe shows content rather than
names (sky, water, grass, LOD), the case compares the probe's output before and after instead. Facegen heads are
checked by a one-letter edit of a texture path in the actor's own facegen file, as another file fails the engine's
head-part check and the head is then built from parts.

## Commands

The plugin reads `commands.txt` and appends to `results.txt` in `Documents\My Games\<game>\SKSE\MRFTest\`. A line
is a verb and arguments separated by `|` (paths may hold spaces). `help` lists everything; the main ones:

| Command | Does |
| --- | --- |
| `serve <path>\|<source>` | Serves `path` with the bytes `source` has, through the resource registry. `restore <path>` serves the original again. |
| `servefile <path>\|<file>` | Serves `path` with a local file's bytes. `dump <path>\|<file>` writes what the game reads. |
| `mesh <path>`, `ref <ref>`, `base <form>` | Call `MRF_ReloadMesh`, `MRF_ReloadReference` and `MRF_ReloadBase`. |
| `console <command>` | Runs a console command, e.g. `console player.placeatme 000999E6`. |
| `cast <spell>\|<target>` | The player casts at once. |
| `menu open\|<menu>`, `camera first`, `movemiddle <actor>`, `decapitate <actor>`, `shake <strength>\|<seconds>`, `dismount <actor>`, `grab <ref>`, `showpreview <form>` | Set up a state. |
| `push <ref>\|<x>\|<y>\|<z>` | Sets the velocity of a reference's bodies in game units a second, freeing a body the cell keeps fixed first, as a knock does. |
| `spawnparticle <path>`, `spawndebris <path>`, `attacharrow <actor>\|<projectile>`, `weaponblood <actor>`, `bloodhit <actor>\|<ammo>\|<bow>`, `decal <ref>` | Make what an impact, a hit or a destruction makes: a playing particle, a debris piece with a body, an arrow stuck in an actor, blood on its weapons, an arrow shot into it for blood on its body, a decal. |
| `kill <actor>`, `knock <actor>`, `resurrect <actor>` | Kill, knock into its ragdoll and resurrect through the engine: the console's `kill` compiled on the player does not reach another actor. A body killed after a knock lies as a dead body does. |
| `control ready\|keyboard\|0x13\|1\|0\|Ready Weapon` | Hands a button event to one of the player's control handlers. |
| `probe <kind> ...` | Reports state: `find`, `names`, `ref`, `face`, `headparts`, `casting`, `effects`, `sky`, `water`, `waterupdates`, `grass`, `lod`, `masters`, `masterholders`, `poolpaths`, `held`, `handleholders`, `entry`, `loaded`, `audit`, `unvisited`, `controls`, `camerashake`, `lockpickpreload`, `decapitation`, `buffer`, `particles`, `debris`, `arrows`, `weaponblood`, `decals`, `decalowners`, `skindecals`, `place`, `grabbed`, `preview`, `trientry` and more. |

`probe audit` lists every model the database holds (a handle, or a node reference besides its own) that
`MRF_ForEachLoadedModel` does not report, named from the records and a list of paths the engine hard-codes; copies the
engine keeps per scale or directional material are tagged. Some of those the framework reloads without reporting them
(sky, water, grass, LOD, particle masters); anything else is a holder to look at, and `handleholders`,
`masterholders` and `waterupdates` narrow down who holds it.
