// The sky's atmosphere.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skyAtmosphere(Run&)
{
    return change({"meshes\\sky\\atmosphere.nif"}, "sky", {.source = "meshes\\sky\\clouds.nif"});
}

}
// NOLINTEND
