// An arrow stuck in an actor shows the new mesh on the same bone.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result arrowInActor(Run& run)
{
    const auto actor = selectActor(run, "arrow-in-actor");
    if (!actor) {
        return skip("no actor nearby");
    }
    const auto arrows = forms("PROJ", "ironarrowflight");
    if (arrows.empty()) {
        return skip("no iron arrow projectile");
    }
    const auto& arrow = arrows.front();
    const auto stuck = invoke("attacharrow " + actor->id + "|" + arrow.id);
    if (!has(stuck, "arrow [0-9A-F]{8}")) {
        return skip("no arrow stuck: " + stuck);
    }
    return swap({arrow.path}, "arrows " + actor->id + "|icemesh", {.shows = [](const std::string& text) { return has(text, "named [1-9]"); }});
}

}
// NOLINTEND
