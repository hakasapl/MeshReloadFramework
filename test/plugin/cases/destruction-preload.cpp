// The destruction stage a base preloads: reloaded before the damage, the web breaks into the new stage.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result destructionPreload(Run&)
{
    const auto web = placeWeb();
    if (!web) {
        return skip("the web did not appear");
    }
    const auto& id = web->id;
    const auto& stagePath = web->stages.front();
    // Reloaded before the damage: the stage the base preloaded has to be the new one.
    serve({stagePath});
    sleep(1);
    invoke({"console " + id + ".damageobject 100", "console " + id + ".damageobject 100"});
    const auto after = waitProbe("find " + id + "|icemesh", [](const std::string& text) { return has(text, "3rd [1-9]"); });
    restore({stagePath});
    invoke("console " + id + ".disable");
    if (!after) {
        return fail(id + " broke into the old stage " + stagePath);
    }
    return pass(id + " broke into the new " + stagePath);
}

}
// NOLINTEND
