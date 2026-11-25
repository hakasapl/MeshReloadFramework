// MRF_ReloadBase reloads what comes from the base.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result exportBase(Run&)
{
    return testReference("FURN", SUBJECT_EXCLUDE, {"base {base}"}, 6, false);
}

}
// NOLINTEND
