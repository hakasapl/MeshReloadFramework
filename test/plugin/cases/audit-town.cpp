// What the model database holds that the framework does not report, after the town's cases.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result auditTown(Run&)
{
    return info(join(probeLines("audit"), "\n"));
}

}
// NOLINTEND
