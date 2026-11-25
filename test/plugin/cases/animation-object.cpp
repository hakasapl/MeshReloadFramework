// An animation object an actor holds (a mug, a broom, an axe).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result animationObject(Run&)
{
    for (const auto& line : probeLines("animobjects")) {
        if (!has(line, R"(object [0-9A-F]{8} (\S.+?\.nif) visible True 3D 0x)")) {
            continue;
        }
        const auto owner = trim(line).substr(0, trim(line).find(' '));
        const auto path = meshPath(groups(line, R"(object [0-9A-F]{8} (\S.+?\.nif) )").at(1));
        return swap({path}, "animobjects " + owner, {.shows = showsIceMesh});
    }
    return skip("no actor holds an animation object");
}

}
// NOLINTEND
