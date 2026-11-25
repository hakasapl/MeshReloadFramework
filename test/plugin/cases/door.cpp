// A door.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result door(Run&)
{
    return testReference("DOOR", SUBJECT_EXCLUDE, {}, 6, false);
}

}
// NOLINTEND
