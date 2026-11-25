// The world map's cloud bank.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result mapClouds(Run&)
{
    if (has(probe("mapclouds"), "null")) {
        return skip("the world map was not opened yet");
    }
    return change({"meshes\\sky\\skyrimworldmapcloudbank.nif"}, "mapclouds", {.source = "meshes\\sky\\clouds.nif"});
}

}
// NOLINTEND
