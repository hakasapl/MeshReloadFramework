// A movable static.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result movableStatic(Run&)
{
    return testReference("MSTT", SUBJECT_EXCLUDE, {}, 6, false);
}

}
// NOLINTEND
