// The stars.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skyStars(Run&)
{
    return change({"meshes\\sky\\stars.nif"}, "sky", {.source = "meshes\\sky\\clouds.nif"});
}

}
// NOLINTEND
