// MeshReloadFramework.MRF_WatchReference and MRF_UnwatchReference, through the VM.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchPapyrusReference(Run&)
{
    return testPapyrusWatch("MRF_WatchReference|{id}", "MRF_UnwatchReference|{id}", "reference");
}

}
// NOLINTEND
