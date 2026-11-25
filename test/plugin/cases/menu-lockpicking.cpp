// The lockpicking menu's models stay loaded all session; a reload has to replace what the next lock shows.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result menuLockpicking(Run&)
{
    const std::string path = "meshes\\interface\\lockpicking\\lockpick01.nif";
    if (has(probe("held " + path), "not loaded")) {
        return skip(path + " is not loaded");
    }
    // The next load of the path, as the next lock demands it.
    auto result = swap({path}, "entry " + path, {.shows = [](const std::string& text) { return has(text, "'FrostBarrier01"); }});
    if (result.status == "fail") {
        result.detail += "; " + probe("held " + path);
    }
    return result;
}

}
// NOLINTEND
