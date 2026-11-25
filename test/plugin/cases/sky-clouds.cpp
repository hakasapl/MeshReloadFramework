// The sky's clouds.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skyClouds(Run&)
{
    return change({"meshes\\sky\\clouds.nif"}, "sky", {.source = "meshes\\sky\\atmosphere.nif"});
}

}
// NOLINTEND
