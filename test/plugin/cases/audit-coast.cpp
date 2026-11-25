// What the model database holds that the framework does not report, on the coast.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result auditCoast(Run&)
{
    return info(join(probeLines("audit"), "\n"));
}

}
// NOLINTEND
