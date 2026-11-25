// The player mounts a horse placed next to it (activating it mounts), then the horse's skeleton reloads.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result riding(Run&)
{
    std::optional<Form> horse;
    for (auto& form : forms("NPC_", "horse")) {
        if (equalsIgnoreCase(form.name, "Horse")) {
            horse = form;
            break;
        }
    }
    if (!horse) {
        return skip("no horse form");
    }
    invoke("console player.placeatme " + horse->id);
    sleep(3);
    std::optional<ActorInfo> mount;
    for (auto& actor : actors(1500)) {
        if (equalsIgnoreCase(actor.npc, horse->id)) {
            mount = actor;
            break;
        }
    }
    if (!mount) {
        return skip("the horse did not appear");
    }
    // Activating it mounts; a second try when the first did not take.
    bool isMounted = false;
    for (int attempt = 0; attempt < 2 && !isMounted; attempt++) {
        invoke("console " + mount->id + ".activate player");
        isMounted = waitProbe("state", [](const std::string& text) { return has(text, "sit [1-9]"); }, 8).has_value();
    }
    const auto rootMatch = groups(probe("ref " + mount->id), R"(3D 0x[0-9a-f]+'([^']+)')");
    const auto skeleton = rootMatch.empty() ? std::string() : rootMatch[1];
    const std::string path = "meshes\\actors\\horse\\character assets\\skeleton.nif";
    // The horse's animation needs its own bones, so the skeleton reloads with the same bytes: the horse gets a new 3D
    // (another root) and keeps its rider.
    auto result = !isMounted ? skip("the player did not mount")
                             : change({path}, "ref " + mount->id, {.source = path, .comparePointers = true, .timeoutSeconds = 8});
    if (result.status == "pass" && !has(probe("state"), "sit [1-9]")) {
        result = fail("the horse reloaded but the player is no longer mounted");
    }
    // A ridden horse's graph follows the rider's (as mounting links them), and the reload gave the horse a new graph.
    const auto mounted = probe("graphs " + mount->id);
    if (result.status == "pass" && !has(mounted, R"(follows [1-9]\d* stale 0)")) {
        result = fail("the horse's new graph does not follow the rider's: " + mounted + "; " + probe("graphs " + PLAYER));
    }
    const auto state = probe("state");
    // Off the horse before it goes: a player left in the horse camera on a disabled horse crashes at the next travel
    // (the camera reads the horse's process).
    invoke("dismount " + PLAYER);
    if (!waitProbe("state", [](const std::string& text) { return has(text, "sit 0"); }, 8)) {
        result = fail("the player did not dismount after the case: " + probe("state"));
    } else if (const auto off = probe("graphs " + PLAYER) + "; " + probe("graphs " + mount->id);
               result.status == "pass" && has(off, R"(stale [1-9])")) {
        result = fail("after the dismount, a graph follows one its holder replaced: " + off);
    }
    invoke({"console player.moveto player", "console " + mount->id + ".disable"});
    sleep(2);
    result.detail += "; horse root '" + skeleton + "', after: " + state;
    return result;
}

}
// NOLINTEND
