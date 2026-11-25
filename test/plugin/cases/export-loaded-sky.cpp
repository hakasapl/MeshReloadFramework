// The aurora and the world map's cloud bank are shown and reloaded, so MRF_ForEachLoadedModel lists them.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result exportLoadedSky(Run&)
{
    std::vector<std::string> missing;
    const auto loaded = probe("loaded sky\\");
    if (!has(probe("mapclouds"), "null") && !has(loaded, "worldmapcloudbank")) {
        missing.push_back("the map cloud bank");
    }
    if (has(probe("sky"), "aurora root 0x") && !has(loaded, R"(aurora|sky\\[^\s]+\.nif form)")) {
        missing.push_back("the aurora");
    }
    if (!missing.empty()) {
        return fail("not listed: " + join(missing, ", ") + "\n" + loaded);
    }
    auto flat = loaded;
    std::ranges::replace(flat, '\n', ';');
    return pass(flat);
}

}
// NOLINTEND
