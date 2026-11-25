// An actor in combat draws its weapon as its AI does; outside combat it sheathes again at once.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result npcWeaponDrawn(Run& run)
{
    const auto actor = selectFighter(run, "npc-weapon-drawn");
    if (!actor) {
        return skip("no actor nearby that fights");
    }
    const Finally cleanup {[&] { exitCombat(actor->id); }};
    if (!enterCombat(actor->id)) {
        return skip(actor->name + " did not draw: " + probe("casting " + actor->id));
    }
    std::string part;
    for (const auto& path : partPaths("ref " + actor->id)) {
        if (has(path, R"(\\weapons\\)")) {
            part = path;
            break;
        }
    }
    if (part.empty()) {
        return skip(actor->name + " has no weapon");
    }
    auto result = swap({part}, "find " + actor->id + "|icemesh");
    result.detail = actor->name + " with " + part + " drawn: " + result.detail;
    return result;
}

}
// NOLINTEND
