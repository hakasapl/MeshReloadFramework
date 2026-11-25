// A placed water reference.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result placedWater(Run&)
{
    if (!anyMatch(probeLines("water"), "water ref .* temp=False")) {
        return skip("no placed water nearby");
    }
    return checkWater(change({"meshes\\water\\water2048.nif"}, "water", {.source = "meshes\\water\\defaultproceduralwater.nif"}));
}

}
// NOLINTEND
