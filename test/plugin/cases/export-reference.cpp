// MRF_ReloadReference reloads the reference.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result exportReference(Run&)
{
    return testReference("MISC", SUBJECT_EXCLUDE, {"ref {id}"}, 6, true);
}

}
// NOLINTEND
