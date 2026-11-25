// MeshReloadFramework.MRF_WatchBase and MRF_UnwatchBase, through the VM.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchPapyrusBase(Run&)
{
    return testPapyrusWatch("MRF_WatchBase|{base}", "MRF_UnwatchBase|{base}", "base");
}

}
// NOLINTEND
