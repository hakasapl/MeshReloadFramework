// The done callback reports a path once it shows, and the MRF_MeshReloaded mod event is sent.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result doneMesh(Run&)
{
    const auto found = subject("STAT");
    if (!found) {
        return skip("no static nearby");
    }
    return testDone(found->path, "find " + found->id + "|icemesh", {"mesh " + found->path}, "path " + found->path,
                    {.event = "MRF_MeshReloaded|" + found->path + "|00000000"});
}

}
// NOLINTEND
