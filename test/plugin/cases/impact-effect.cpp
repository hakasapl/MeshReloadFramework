// Impact data sets that actors and forms preload hold their impact models for as long as they stay loaded.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result impactEffect(Run&)
{
    const std::string path = "meshes\\effects\\impacteffects\\impactarrowdust01.nif";
    if (has(probe("held " + path), "not loaded")) {
        return skip(path + " is not loaded");
    }
    // The next load of the path, as the next impact demands it.
    auto result = swap({path}, "entry " + path, {.shows = [](const std::string& text) { return has(text, "'FrostBarrier01"); }});
    if (result.status == "fail") {
        result.detail += "; " + probe("held " + path);
    }
    return result;
}

}
// NOLINTEND
