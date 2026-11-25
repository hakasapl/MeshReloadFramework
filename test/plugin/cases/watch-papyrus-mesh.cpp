// MeshReloadFramework.MRF_WatchMesh and MRF_UnwatchMesh, through the VM.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchPapyrusMesh(Run&)
{
    return testPapyrusWatch("MRF_WatchMesh|{path}", "MRF_UnwatchMesh|{path}", "mesh");
}

}
// NOLINTEND
