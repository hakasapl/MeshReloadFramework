// A reference the model loader is still loading (disabled and enabled again) is reloaded once it has loaded.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result stillLoading(Run&)
{
    return testReference("MISC", SUBJECT_EXCLUDE, {"console {id}.disable", "console {id}.enable", "mesh {path}"}, 6, true);
}

}
// NOLINTEND
