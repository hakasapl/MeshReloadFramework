// An NPC that changed into a beast race (a werewolf, a vampire lord) keeps the models of its own race's skin and of its
// armor preloaded, to change back; the engine builds that preload for one in a beast race at a save load, and the player
// keeps none (1.7.99 0x14069A340, 0x1406B7060). The case changes an NPC into a werewolf and builds the preload as that
// load does. A reload of one of its models has to let go of the preload and make it again, or the old file stays retired
// in it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result beastFormPreload(Run& run)
{
    const auto actor = selectActor(run, "beast-form-preload");
    if (!actor) {
        return skip("no actor nearby");
    }
    const auto parts = partPaths("ref " + actor->id);
    const auto raceMatch = groups(probe("beastpreload " + actor->id), " race ([0-9A-F]{8}) ");
    const auto race = raceMatch.empty() ? std::string() : raceMatch[1];
    const Finally cleanup {[&] {
        std::vector<std::string> commands {"beastform " + actor->id + "|off"};
        if (!race.empty()) {
            commands.push_back("switchrace " + actor->id + "|" + race);
        }
        commands.push_back("console tcai");
        invoke(commands);
        sleep(3);
    }};
    invoke({"console tcai", "switchrace " + actor->id + "|WerewolfBeastRace"});
    sleep(4);
    auto state = probe("beastpreload " + actor->id);
    if (race.empty() || !has(state, "original " + race + "$")) {
        return skip(actor->name + " did not change into a werewolf: " + state);
    }
    invoke("beastform " + actor->id);
    state = probe("beastpreload " + actor->id);
    if (!has(state, R"(^beast preload \S+ true)")) {
        return fail("the engine built no beast-form preload: " + state);
    }
    // A model of its own form, which the preload holds; one that nothing shows now, when there is one.
    const auto shown = lower(probe("loaded"));
    std::vector<std::string> held;
    for (const auto& path : parts) {
        if (has(probe("held " + path), "handles [1-9]")) {
            held.push_back(path);
        }
    }
    const auto unshown = std::ranges::find_if(held, [&](const std::string& path) { return shown.find(path.substr(7)) == std::string::npos; });
    const auto path = unshown != held.end() ? *unshown : held.empty() ? std::string() : held.front();
    if (path.empty()) {
        return skip("the preload holds none of the models of its own form: " + join(parts, ", "));
    }
    const auto before = probe("held " + path);
    const auto logStart = logCount();
    invoke("mesh " + path);
    sleep(3);
    const auto retired = retiredLine(logStart, {path});
    state = probe("beastpreload " + actor->id);
    const auto after = probe("held " + path);
    if (retired) {
        return fail("the preload kept the old file: " + *retired);
    }
    if (!has(state, R"(^beast preload \S+ true)")) {
        return fail("the preload was not made again: " + state);
    }
    if (!has(after, "handles [1-9]")) {
        return fail("the preload made again does not hold " + path + ": " + after);
    }
    return pass(actor->name + " as a werewolf: its preload let go of " + path + " and preloaded it again; " + before + " -> " + after);
}

}
// NOLINTEND
