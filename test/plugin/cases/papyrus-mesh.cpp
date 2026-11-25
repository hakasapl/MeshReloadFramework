// MeshReloadFramework.MRF_ReloadMesh, through the VM as a script calls it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusMesh(Run&)
{
    return testPapyrus("MRF_ReloadMesh", "{path}", "STAT");
}

}
// NOLINTEND
