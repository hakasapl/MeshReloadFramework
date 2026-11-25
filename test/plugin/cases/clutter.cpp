// Clutter, placed at the player when there is none.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result clutter(Run&)
{
    return testReference("MISC", SUBJECT_EXCLUDE, {}, 6, true);
}

}
// NOLINTEND
