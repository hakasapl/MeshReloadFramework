// The water templates (displacement, cell water, ripples) the water system builds water from.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result waterTemplates(Run&)
{
    return checkWater(change({"meshes\\water\\defaultwaterripples.nif"}, "water", {.source = "meshes\\water\\water2048.nif"}));
}

}
// NOLINTEND
