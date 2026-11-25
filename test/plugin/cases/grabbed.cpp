// An object the player holds reloads in the hand and stays held.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result grabbed(Run&)
{
    const auto form = modelForm("MISC", "lockpick");
    if (!form) {
        return skip("no lockpick form");
    }
    invoke("console player.placeatme " + form->id);
    sleep(2);
    std::optional<Reference> found;
    for (auto& each : findReferences(form->path.substr(7), 1500, "", 20)) {
        if (equalsIgnoreCase(each.base, form->id)) {
            found = each;
            break;
        }
    }
    if (!found) {
        return skip("the lockpick did not appear");
    }
    // The grab lets go of an object it cannot hold where it put it: a second and third try.
    std::string held;
    for (int attempt = 0; attempt < 3; attempt++) {
        invoke("grab " + found->id + "|90");
        sleep(1);
        held = probe("grabbed");
        if (has(held, "grabbed " + found->id)) {
            break;
        }
    }
    if (!has(held, "grabbed " + found->id)) {
        return skip("the player did not keep hold of it: " + held);
    }
    // Another clutter model with a body, as only a body can be held.
    std::optional<Form> source;
    for (auto& each : forms("MISC", "clutter\\common")) {
        if (has(each.path, "\\.nif$") && !equalsIgnoreCase(each.path, found->path)) {
            source = each;
            break;
        }
    }
    if (!source) {
        return skip("no other clutter model");
    }
    const auto before = content(probe("names " + found->id));
    serve({found->path}, source->path);
    const auto after = waitProbe("names " + found->id, [&](const std::string& text) { return !equalsIgnoreCase(content(text), before); }, 4);
    sleep(0.5);
    const auto stillHeld = probe("grabbed");
    restore({found->path});
    invoke("console " + found->id + ".disable");
    if (!after) {
        return fail(found->path + ": the held object kept the old mesh");
    }
    if (!has(stillHeld, "grabbed " + found->id)) {
        return fail("the object reloaded but the player let go of it: " + stillHeld);
    }
    return pass(found->path + " reloaded in the player's hand");
}

}
// NOLINTEND
