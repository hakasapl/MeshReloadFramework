// The in-game cases, in the order they run: the main file of the suite. Each case is in cases\<name>.cpp; a new
// one is a file there, its declaration and its line here. A case backs a row of the README's reload matrix or an
// entry of its API tables (Row), may exercise more of those (Covers), and runs in a scene (Scenes). The cases of a
// scene run together, the scenes in the order they are listed.
// NOLINTBEGIN
#include "PCH.h"

#include "Runner.h"

namespace MRFTest::Cases {
using Harness::Result;
using Harness::Run;

Result auditStart(Run& run);
Result staticObject(Run& run);
Result scaledStatic(Run& run);
Result clutter(Run& run);
Result havokObject(Run& run);
Result furniture(Run& run);
Result door(Run& run);
Result activator(Run& run);
Result lightObject(Run& run);
Result movableStatic(Run& run);
Result container(Run& run);
Result exportMesh(Run& run);
Result exportReference(Run& run);
Result exportBase(Run& run);
Result exportLoadedModels(Run& run);
Result papyrusMesh(Run& run);
Result papyrusReference(Run& run);
Result papyrusBase(Run& run);
Result papyrusNothingQueued(Run& run);
Result papyrusLoadedModels(Run& run);
Result papyrusLoadedForms(Run& run);
Result doneMesh(Run& run);
Result doneReference(Run& run);
Result doneBase(Run& run);
Result doneHeadPart(Run& run);
Result doneUnregister(Run& run);
Result watchMesh(Run& run);
Result watchReference(Run& run);
Result watchBase(Run& run);
Result watchArchive(Run& run);
Result watchPapyrusMesh(Run& run);
Result watchPapyrusReference(Run& run);
Result watchPapyrusBase(Run& run);
Result consoleReloadMesh(Run& run);
Result consoleReloadMissing(Run& run);
Result consoleReloadReference(Run& run);
Result consoleReloadBase(Run& run);
Result consoleReloadSelected(Run& run);
Result consoleWatchMesh(Run& run);
Result consoleWatchReference(Run& run);
Result consoleWatchBase(Run& run);
Result consoleWatchSelected(Run& run);
Result consoleUnwatchSelected(Run& run);
Result consoleUnwatchall(Run& run);
Result consoleWatchUnsupported(Run& run);
Result watchProvider(Run& run);
Result consoleWatchProvided(Run& run);
Result watchFile(Run& run);
Result consolePassesOn(Run& run);
Result stillLoading(Run& run);
Result addonNode(Run& run);
Result addonAlwaysLoaded(Run& run);
Result sitting(Run& run);
Result grabbed(Run& run);
Result hazard(Run& run);
Result destructionDamaged(Run& run);
Result destructionPreload(Run& run);
Result placedWater(Run& run);
Result waterTemplates(Run& run);
Result masterParticles(Run& run);
Result bloodPreload(Run& run);
Result skyAtmosphere(Run& run);
Result skyClouds(Run& run);
Result skyStars(Run& run);
Result skyAurora(Run& run);
Result mapClouds(Run& run);
Result exportLoadedSky(Run& run);
Result npcArmor(Run& run);
Result npcWeapon(Run& run);
Result npcWeaponDrawn(Run& run);
Result weaponEnchantmentArt(Run& run);
Result npcCastingArt(Run& run);
Result playerWeapon(Run& run);
Result playerWeaponDrawn(Run& run);
Result playerShield(Run& run);
Result playerHelmet(Run& run);
Result playerQuiver(Run& run);
Result nockedArrow(Run& run);
Result playerFirstPerson(Run& run);
Result facegen(Run& run);
Result facegenFar(Run& run);
Result headParts(Run& run);
Result headMorphs(Run& run);
Result skeleton(Run& run);
Result skeletonDead(Run& run);
Result skeletonDeadPose(Run& run);
Result riding(Run& run);
Result skeletonFirstPerson(Run& run);
Result animationObject(Run& run);
Result dismemberment(Run& run);
Result decapitation(Run& run);
Result skeeverMange(Run& run);
Result lightSpell(Run& run);
Result artEffect(Run& run);
Result shaderAddons(Run& run);
Result summonPortal(Run& run);
Result castingArt(Run& run);
Result spellPreload(Run& run);
Result boundWeapon(Run& run);
Result projectile(Run& run);
Result projectileInFlight(Run& run);
Result impactPlaying(Run& run);
Result arrowInActor(Run& run);
Result debris(Run& run);
Result weaponBlood(Run& run);
Result decal(Run& run);
Result actorBlood(Run& run);
Result arrowStuck(Run& run);
Result onDemandModels(Run& run);
Result cameraShake(Run& run);
Result muzzleFlash(Run& run);
Result explosion(Run& run);
Result impactEffect(Run& run);
Result wornEnchantment(Run& run);
Result menuDeferral(Run& run);
Result menuPreview(Run& run);
Result menuLockpicking(Run& run);
Result lockpickPreload(Run& run);
Result beastFormPreload(Run& run);
Result cameraShots(Run& run);
Result menuSkillSky(Run& run);
Result particlePoolWatersplash(Run& run);
Result cellBuffer(Run& run);
Result auditTown(Run& run);
Result flora(Run& run);
Result tree(Run& run);
Result treeReal(Run& run);
Result staticCollection(Run& run);
Result largeReferences(Run& run);
Result lodMerged(Run& run);
Result grass(Run& run);
Result lodObjects(Run& run);
Result lodTerrain(Run& run);
Result lodTrees(Run& run);
Result auditTundra(Run& run);
Result generatedWater(Run& run);
Result materialStatic(Run& run);
Result materialStaticScaled(Run& run);
Result auditCoast(Run& run);
}

namespace MRFTest::Runner {

const std::vector<Scene>& scenes()
{
    static const std::vector<Scene> list {
        // Where the save starts: the cases were written in Whiterun's market.
        {"Town", {}},
        // Grass, trees, flora and LOD south-west of Whiterun.
        {"Tundra", {"console cow tamriel 2 -4"}},
        // Generated water and snowy statics on the north coast.
        {"Coast", {"console cow tamriel 10 30"}},
    };
    return list;
}

const std::vector<Case>& cases()
{
    using namespace Cases;
    static const std::vector<Case> list {
        // ---- The reload matrix: objects and the world
        {"audit-start", "(audit)", "Town", {}, auditStart},
        {"static", "Placed objects", "Town", {}, staticObject},
        {"scaled-static", "Scaled objects", "Town", {}, scaledStatic},
        {"clutter", "Placed objects", "Town", {}, clutter},
        {"havok-object", "Placed objects", "Town", {}, havokObject},
        {"furniture", "Placed objects", "Town", {}, furniture},
        {"door", "Placed objects", "Town", {}, door},
        {"activator", "Placed objects", "Town", {}, activator},
        {"light-object", "Lights and movable statics with a model", "Town", {}, lightObject},
        {"movable-static", "Lights and movable statics with a model", "Town", {}, movableStatic},
        {"container", "Animated containers and objects", "Town", {}, container},
        // ---- The exports, Papyrus functions, mod events and console command
        {"export-mesh", "MRF_ReloadMesh", "Town", {}, exportMesh},
        {"export-reference", "MRF_ReloadReference", "Town", {}, exportReference},
        {"export-base", "MRF_ReloadBase", "Town", {}, exportBase},
        {"export-loaded-models", "MRF_ForEachLoadedModel", "Town", {}, exportLoadedModels},
        {"papyrus-mesh", "MeshReloadFramework.MRF_ReloadMesh", "Town", {}, papyrusMesh},
        {"papyrus-reference", "MeshReloadFramework.MRF_ReloadReference", "Town", {}, papyrusReference},
        {"papyrus-base", "MeshReloadFramework.MRF_ReloadBase", "Town", {}, papyrusBase},
        {"papyrus-nothing-queued", "MeshReloadFramework.MRF_ReloadMesh", "Town", {}, papyrusNothingQueued},
        {"papyrus-loaded-models", "MeshReloadFramework.MRF_GetLoadedModels", "Town", {}, papyrusLoadedModels},
        {"papyrus-loaded-forms", "MeshReloadFramework.MRF_GetLoadedModelForms", "Town", {}, papyrusLoadedForms},
        {"done-mesh", "MRF_RegisterReloadDoneCallback", "Town", {"MRF_MeshReloaded"}, doneMesh},
        {"done-reference", "MRF_ReferenceReloaded", "Town", {}, doneReference},
        {"done-base", "MRF_BaseReloaded", "Town", {}, doneBase},
        {"done-head-part", "MRF_MeshReloaded", "Town", {}, doneHeadPart},
        {"done-unregister", "MRF_UnregisterReloadDoneCallback", "Town", {"MRF_RegisterReloadDoneCallback"}, doneUnregister},
        {"watch-mesh", "MRF_WatchMesh", "Town", {"MRF_UnwatchMesh"}, watchMesh},
        {"watch-reference", "MRF_WatchReference", "Town", {"MRF_UnwatchReference"}, watchReference},
        {"watch-base", "MRF_WatchBase", "Town", {"MRF_UnwatchBase"}, watchBase},
        {"watch-archive", "MRF_WatchMesh", "Town", {"MRF_UnwatchMesh", "MRF_WatchReference", "MRF_UnwatchReference"}, watchArchive},
        {"watch-papyrus-mesh", "MeshReloadFramework.MRF_WatchMesh", "Town", {"MeshReloadFramework.MRF_UnwatchMesh"}, watchPapyrusMesh},
        {"watch-papyrus-reference", "MeshReloadFramework.MRF_WatchReference", "Town", {"MeshReloadFramework.MRF_UnwatchReference"}, watchPapyrusReference},
        {"watch-papyrus-base", "MeshReloadFramework.MRF_WatchBase", "Town", {"MeshReloadFramework.MRF_UnwatchBase"}, watchPapyrusBase},
        {"console-reload-mesh", "mrf reload <target>", "Town", {}, consoleReloadMesh},
        {"console-reload-missing", "mrf reload <target>", "Town", {}, consoleReloadMissing},
        {"console-reload-reference", "mrf reload <target>", "Town", {}, consoleReloadReference},
        {"console-reload-base", "mrf reload <target>", "Town", {}, consoleReloadBase},
        {"console-reload-selected", "mrf reload", "Town", {}, consoleReloadSelected},
        {"console-watch-mesh", "mrf watch <target>", "Town", {"mrf unwatch <target>"}, consoleWatchMesh},
        {"console-watch-reference", "mrf watch <target>", "Town", {"mrf unwatch <target>"}, consoleWatchReference},
        {"console-watch-base", "mrf unwatch <target>", "Town", {"mrf watch <target>"}, consoleWatchBase},
        {"console-watch-selected", "mrf watch", "Town", {"mrf unwatch"}, consoleWatchSelected},
        {"console-unwatch-selected", "mrf unwatch", "Town", {}, consoleUnwatchSelected},
        {"console-unwatchall", "mrf unwatchall", "Town", {"mrf watch <target>"}, consoleUnwatchall},
        {"console-watch-unsupported", "mrf watch <target>", "Town", {}, consoleWatchUnsupported},
        {"watch-provider", "MRF_RegisterWatchProvider", "Town", {"MRF_NotifyStreamChanged", "MRF_UnregisterWatchProvider"}, watchProvider},
        {"console-watch-provided", "mrf watch <target>", "Town", {"mrf unwatch <target>"}, consoleWatchProvided},
        {"watch-file", "MRF_WatchFile", "Town", {"MRF_UnwatchFile"}, watchFile},
        {"console-passes-on", "mrf", "Town", {}, consolePassesOn},
        // ---- More objects and the world
        {"still-loading", "An object the model loader is still loading", "Town", {}, stillLoading},
        {"addon-node", "Addon nodes that are not master particle systems", "Town", {}, addonNode},
        {"addon-always-loaded", "Always-loaded addon nodes", "Town", {}, addonAlwaysLoaded},
        {"grabbed", "An object the player holds or an actor sits on", "Town", {}, grabbed},
        {"sitting", "An object the player holds or an actor sits on", "Town", {}, sitting},
        {"hazard", "Hazards", "Town", {}, hazard},
        {"destruction-damaged", "An object showing a damaged stage", "Town", {}, destructionDamaged},
        {"destruction-preload", "Destruction stages a base preloads", "Town", {}, destructionPreload},
        {"placed-water", "Placed water", "Town", {}, placedWater},
        {"water-templates", "Water templates", "Town", {}, waterTemplates},
        {"master-particles", "Master particle systems", "Town", {}, masterParticles},
        {"blood-preload", "Default blood and splash particles", "Town", {}, bloodPreload},
        {"sky-atmosphere", "Atmosphere and clouds", "Town", {}, skyAtmosphere},
        {"sky-clouds", "Atmosphere and clouds", "Town", {}, skyClouds},
        {"sky-stars", "Stars", "Town", {}, skyStars},
        {"sky-aurora", "Aurora", "Town", {}, skyAurora},
        {"map-clouds", "World map cloud bank", "Town", {}, mapClouds},
        {"export-loaded-sky", "MRF_ForEachLoadedModel", "Town", {}, exportLoadedSky},
        // ---- Actors
        {"npc-armor", "Armor and weapon parts", "Town", {}, npcArmor},
        {"npc-weapon", "Armor and weapon parts", "Town", {}, npcWeapon},
        {"npc-weapon-drawn", "Armor and weapon parts", "Town", {}, npcWeaponDrawn},
        {"weapon-enchantment-art", "Art effects on references", "Town", {}, weaponEnchantmentArt},
        {"npc-casting-art", "Casting art on readied hands", "Town", {}, npcCastingArt},
        {"player-weapon", "Armor and weapon parts", "Town", {}, playerWeapon},
        {"player-weapon-drawn", "Armor and weapon parts", "Town", {}, playerWeaponDrawn},
        {"player-shield", "Armor and weapon parts", "Town", {}, playerShield},
        {"player-helmet", "Armor and weapon parts", "Town", {}, playerHelmet},
        {"player-quiver", "Armor and weapon parts", "Town", {}, playerQuiver},
        {"nocked-arrow", "Armor and weapon parts", "Town", {}, nockedArrow},
        {"player-first-person", "Armor and weapon parts", "Town", {}, playerFirstPerson},
        {"facegen", "Facegen heads", "Town", {}, facegen},
        {"facegen-far", "Facegen heads", "Town", {}, facegenFar},
        {"head-parts", "Heads built from head parts", "Town", {}, headParts},
        {"head-morphs", "Head part morphs", "Town", {}, headMorphs},
        {"skeleton", "Skeletons", "Town", {}, skeleton},
        {"skeleton-dead", "Skeletons", "Town", {}, skeletonDead},
        {"skeleton-dead-pose", "Skeletons", "Town", {}, skeletonDeadPose},
        {"riding", "An actor riding a horse", "Town", {}, riding},
        {"skeleton-first-person", "Skeletons", "Town", {}, skeletonFirstPerson},
        {"animation-object", "Animation objects", "Town", {}, animationObject},
        {"dismemberment", "Dismembered limbs", "Town", {}, dismemberment},
        {"decapitation", "Decapitated heads", "Town", {}, decapitation},
        {"skeever-mange", "The skeever mange", "Town", {}, skeeverMange},
        // ---- Effects and magic
        {"light-spell", "Light spells", "Town", {}, lightSpell},
        {"art-effect", "Art effects on references", "Town", {}, artEffect},
        {"shader-addons", "Shader effects", "Town", {}, shaderAddons},
        {"summon-portal", "Summon portals", "Town", {}, summonPortal},
        {"casting-art", "Casting art on readied hands", "Town", {}, castingArt},
        {"spell-preload", "Models equipped spells preload", "Town", {}, spellPreload},
        {"bound-weapon", "Bound weapons", "Town", {}, boundWeapon},
        {"projectile", "Projectiles", "Town", {}, projectile},
        {"projectile-in-flight", "Projectiles", "Town", {}, projectileInFlight},
        {"impact-playing", "Impact effects", "Town", {}, impactPlaying},
        {"arrow-in-actor", "Arrows stuck in actors", "Town", {}, arrowInActor},
        {"debris", "Debris", "Town", {}, debris},
        {"weapon-blood", "Decals on objects and blood on weapons", "Town", {}, weaponBlood},
        {"decal", "Decals on objects and blood on weapons", "Town", {}, decal},
        {"actor-blood", "Blood on actors' armor and skin", "Town", {}, actorBlood},
        {"arrow-stuck", "Arrows stuck in the world", "Town", {}, arrowStuck},
        {"on-demand-models", "Models the engine loads when it needs them", "Town", {}, onDemandModels},
        {"camera-shake", "Camera shake", "Town", {}, cameraShake},
        {"muzzle-flash", "Projectile muzzle flashes", "Town", {}, muzzleFlash},
        {"explosion", "Explosions", "Town", {}, explosion},
        {"impact-effect", "Impact effects", "Town", {}, impactEffect},
        {"worn-enchantment", "(audit)", "Town", {}, wornEnchantment},
        // ---- Menus, preloads and the cell buffer
        {"menu-deferral", "A menu's 3D item preview", "Town", {}, menuDeferral},
        {"menu-preview", "A menu's 3D item preview", "Town", {}, menuPreview},
        {"menu-lockpicking", "Lockpicking models", "Town", {}, menuLockpicking},
        {"lockpick-preload", "Lockpicking models", "Town", {}, lockpickPreload},
        {"beast-form-preload", "Beast-form preloads", "Town", {}, beastFormPreload},
        {"camera-shots", "Camera paths of kill cams and loading screens", "Town", {}, cameraShots},
        {"menu-skill-sky", "Models a menu loads while open", "Town", {}, menuSkillSky},
        {"particle-pool-watersplash", "Default water splash", "Town", {}, particlePoolWatersplash},
        {"cell-buffer", "Not in the table: the cell buffer", "Town", {}, cellBuffer},
        {"audit-town", "(audit)", "Town", {}, auditTown},
        // ---- The tundra: plants, trees, collections, grass and LOD
        {"flora", "Placed objects", "Tundra", {}, flora},
        {"tree", "Placed objects", "Tundra", {}, tree},
        {"tree-real", "Placed objects", "Tundra", {}, treeReal},
        {"static-collection", "Static collections", "Tundra", {}, staticCollection},
        {"large-references", "Large references and distant stand-ins", "Tundra", {}, largeReferences},
        {"lod-merged", "A mesh merged into an object LOD", "Tundra", {}, lodMerged},
        {"grass", "Grass", "Tundra", {}, grass},
        {"lod-objects", "Object and terrain LOD blocks", "Tundra", {}, lodObjects},
        {"lod-terrain", "Object and terrain LOD blocks", "Tundra", {}, lodTerrain},
        {"lod-trees", "Tree LOD", "Tundra", {}, lodTrees},
        {"audit-tundra", "(audit)", "Tundra", {}, auditTundra},
        // ---- The coast: generated water and directional materials
        {"generated-water", "Generated water", "Coast", {}, generatedWater},
        {"material-static", "Statics with a directional material", "Coast", {}, materialStatic},
        {"material-static-scaled", "Statics with a directional material", "Coast", {}, materialStaticScaled},
        {"audit-coast", "(audit)", "Coast", {}, auditCoast},
    };
    return list;
}

}
// NOLINTEND
