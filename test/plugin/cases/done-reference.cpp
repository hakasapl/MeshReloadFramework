// The done callback reports a reference once it shows, and the MRF_ReferenceReloaded mod event is sent.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result doneReference(Run&)
{
    const auto found = subject("MISC", SUBJECT_EXCLUDE, true);
    if (!found) {
        return skip("no clutter nearby");
    }
    return testDone(found->path, "find " + found->id + "|icemesh", {"ref " + found->id}, "reference " + found->id,
                    {.event = "MRF_ReferenceReloaded||" + found->id});
}

}
// NOLINTEND
