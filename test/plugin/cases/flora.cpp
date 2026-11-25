// Flora, placed at the player when there is none.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result flora(Run&)
{
    return testReference("FLOR", SUBJECT_EXCLUDE, {}, 6, true);
}

}
// NOLINTEND
