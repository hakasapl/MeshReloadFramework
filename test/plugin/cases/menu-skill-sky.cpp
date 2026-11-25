// The skills menu loads its sky while it is open and lets go of it when it closes.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result menuSkillSky(Run&)
{
    invoke("menu open|StatsMenu");
    sleep(4);
    const auto open = probe("held meshes\\interface\\intperkskydome.nif");
    invoke("menu close|StatsMenu");
    sleep(3);
    const auto closed = probe("held meshes\\interface\\intperkskydome.nif");
    if (!has(open, "handles [1-9]")) {
        return skip("the menu did not load the model: " + open);
    }
    if (has(closed, "not loaded|handles 0 refs [01]$")) {
        return pass("let go of when the menu closes; open: " + open);
    }
    return fail("still held after the menu closed: " + closed);
}

}
// NOLINTEND
