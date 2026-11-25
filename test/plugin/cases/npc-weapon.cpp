// An actor's sheathed weapon.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result npcWeapon(Run&)
{
    for (const auto& actor : actors()) {
        if (!actor.isHigh) {
            continue;
        }
        for (const auto& path : partPaths("ref " + actor.id)) {
            if (has(path, R"(\\weapons\\)")) {
                return swap({path}, "find " + actor.id + "|icemesh");
            }
        }
    }
    return skip("no actor with a weapon nearby");
}

}
// NOLINTEND
