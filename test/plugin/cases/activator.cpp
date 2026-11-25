// An activator.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result activator(Run&)
{
    return testReference("ACTI", SUBJECT_EXCLUDE, {}, 6, false);
}

}
// NOLINTEND
