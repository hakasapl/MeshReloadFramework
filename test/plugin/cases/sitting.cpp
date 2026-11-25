// A chair placed at the player, so the activation sits it down at once: one further off has the engine walk the player
// there under AI control, which refuses drawing until it ends.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result sitting(Run&)
{
    const auto form = modelForm("FURN", "chair", "marker|invisible");
    if (!form) {
        return skip("no chair form");
    }
    invoke("console player.placeatme " + form->id);
    sleep(2);
    std::optional<Reference> chair;
    for (auto& found : findReferences("FURN", 1500, "", 50)) {
        if (equalsIgnoreCase(found.base, form->id)) {
            chair = found;
            break;
        }
    }
    if (!chair) {
        return skip("the chair did not appear");
    }
    const Finally cleanup {[&] {
        // Standing up: a move to where the player is lets go of the furniture.
        invoke("console player.moveto player");
        waitProbe("state", [](const std::string& text) { return has(text, "sit 0 "); }, 4);
        // Getting up is AI-controlled too, which refuses the next cases' drawing and grabbing until it ends.
        waitProbe("playerflags", [](const std::string& text) { return has(text, "ai to pos false from pos false package false"); }, 4);
        invoke("console " + chair->id + ".disable");
    }};
    invoke("console " + chair->id + ".activate player");
    if (!waitProbe("state", [](const std::string& text) { return has(text, "sit 3 "); }, 8)) {
        return skip("the player did not sit down on " + chair->path + ": " + probe("playerflags"));
    }
    serve({chair->path});
    const auto whileSitting = waitProbe("find " + chair->id + "|icemesh", [](const std::string& text) { return has(text, "3rd [1-9]"); }, 4);
    const auto state = probe("state");
    restore({chair->path});
    if (!whileSitting) {
        return fail(chair->path + " kept the old mesh while the player sat on it");
    }
    if (!has(state, "sit 3 ")) {
        return fail(chair->path + " reloaded but the player stood up: " + state);
    }
    return pass(chair->path + " reloaded while the player sat on it, who stayed seated");
}

}
// NOLINTEND
