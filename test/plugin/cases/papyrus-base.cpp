// MeshReloadFramework.MRF_ReloadBase, through the VM as a script calls it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusBase(Run&)
{
    return testPapyrus("MRF_ReloadBase", "{base}", "FURN");
}

}
// NOLINTEND
