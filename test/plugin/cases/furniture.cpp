// Furniture.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result furniture(Run&)
{
    return testReference("FURN", SUBJECT_EXCLUDE, {}, 6, false);
}

}
// NOLINTEND
