// MeshReloadFramework.MRF_ReloadReference, through the VM as a script calls it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusReference(Run&)
{
    return testPapyrus("MRF_ReloadReference", "{id}", "MISC", true);
}

}
// NOLINTEND
