// A tree record's reference, placed at the player when there is none.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result tree(Run&)
{
    return testReference("TREE", SUBJECT_EXCLUDE, {}, 6, true);
}

}
// NOLINTEND
