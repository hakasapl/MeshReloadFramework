// The done callback reports a base once it shows, and the MRF_BaseReloaded mod event is sent.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result doneBase(Run&)
{
    const auto found = subject("FURN");
    if (!found) {
        return skip("no furniture nearby");
    }
    return testDone(found->path, "find " + found->id + "|icemesh", {"base " + found->base}, "base " + found->base,
                    {.event = "MRF_BaseReloaded||" + found->base});
}

}
// NOLINTEND
