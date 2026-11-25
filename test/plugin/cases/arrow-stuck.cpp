// An arrow projectile placed at the player flies off and sticks; the next one is placed after the reload.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result arrowStuck(Run&)
{
    const auto arrows = forms("PROJ", "ironarrowflight");
    if (arrows.empty()) {
        return skip("no iron arrow projectile");
    }
    const auto& arrow = arrows.front();
    invoke("console player.placeatme " + arrow.id);
    sleep(3);
    const auto stuck = findReference("ironarrowflight", 6000);
    if (!stuck) {
        return skip("the arrow did not stay");
    }
    serve({arrow.path});
    const auto old = waitProbe("find " + stuck->id + "|icemesh", [](const std::string& text) { return has(text, "3rd [1-9]"); }, 3);
    invoke("console player.placeatme " + arrow.id);
    const auto next = waitProbe("find all|icemesh", [](const std::string& text) { return has(text, "count [1-9]"); }, 4);
    restore({arrow.path});
    if (!old) {
        return fail(arrow.path + ": the stuck arrow kept the old mesh");
    }
    if (!next) {
        return fail(arrow.path + ": the next arrow showed the old mesh");
    }
    return pass(arrow.path + ": the stuck arrow and the next one showed the new mesh");
}

}
// NOLINTEND
