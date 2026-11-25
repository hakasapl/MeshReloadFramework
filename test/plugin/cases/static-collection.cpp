// The vanilla game has no static collection form: the test plugin makes one with a static's model, as a mod's record
// is, and places it at the player.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result staticCollection(Run&)
{
    const auto model = spareFormPath("STAT", "clutter", "");
    if (model.empty()) {
        return skip("no static model to give the collection");
    }
    const auto placed = invoke("newscol " + recordPath(model));
    const auto match = groups(placed, "newscol ([0-9A-F]{8}) placed ([0-9A-F]{8})");
    if (match.empty() || match[2] == "00000000") {
        return skip("no static collection placed: " + placed);
    }
    const auto id = match[2];
    const Finally cleanup {[&] { invoke("console " + id + ".disable"); }};
    if (!waitProbe("ref " + id, [](const std::string& text) { return has(text, "nodes=[1-9]"); }, 6)) {
        return skip("the static collection " + id + " has no 3D: " + probe("ref " + id));
    }
    auto result = swap({model}, "find " + id + "|icemesh");
    result.detail = id + " with " + model + ": " + result.detail;
    return result;
}

}
// NOLINTEND
