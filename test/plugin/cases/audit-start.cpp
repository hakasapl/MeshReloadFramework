// Held models nobody accounts for, right after the load (loading screen, main menu leftovers).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result auditStart(Run&)
{
    return info(join(probeLines("audit"), "\n"));
}

}
// NOLINTEND
