// MRF_ReloadMesh reloads every reference that shows the mesh.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result exportMesh(Run&)
{
    return testReference("STAT", SUBJECT_EXCLUDE, {"mesh {path}"}, 6, false);
}

}
// NOLINTEND
