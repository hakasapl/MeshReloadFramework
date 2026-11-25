// An animated container.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result container(Run&)
{
    return testReference("CONT", SUBJECT_EXCLUDE, {}, 10, false);
}

}
// NOLINTEND
