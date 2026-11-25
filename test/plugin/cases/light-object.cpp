// A light with a model, placed at the player when there is none.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lightObject(Run&)
{
    return testReference("LIGH", SUBJECT_EXCLUDE, {}, 6, true);
}

}
// NOLINTEND
