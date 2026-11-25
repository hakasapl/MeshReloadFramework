// What the model database holds that the framework does not report, in the tundra.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result auditTundra(Run&)
{
    return info(join(probeLines("audit"), "\n"));
}

}
// NOLINTEND
