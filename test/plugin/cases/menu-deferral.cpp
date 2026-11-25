// A reload requested with a menu open reloads the world behind it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result menuDeferral(Run&)
{
    const auto found = subject("MISC", SUBJECT_EXCLUDE, true, "", "lockpick");
    if (!found) {
        return skip("no clutter nearby");
    }
    invoke("menu open|InventoryMenu");
    sleep(2);
    serve({found->path});
    const auto inMenu = waitProbe("find " + found->id + "|icemesh", [](const std::string& text) { return has(text, "3rd [1-9]"); }, 4);
    auto preview = probe("preview");
    invoke("menu close|InventoryMenu");
    sleep(1);
    restore({found->path});
    if (!inMenu) {
        return fail(found->path + " did not reload while the inventory was open");
    }
    std::ranges::replace(preview, '\n', ';');
    return pass(found->path + " reloaded with the inventory open; preview: " + preview);
}

}
// NOLINTEND
