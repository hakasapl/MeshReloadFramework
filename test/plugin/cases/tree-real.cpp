// A tree with a trunk, branches and wind, not a plant made a tree record.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result treeReal(Run&)
{
    const auto found = subject("landscape\\trees", "marker|fx|water|_far|\\.bto$", true, "TREE", "landscape\\trees");
    if (!found) {
        return skip("no tree nearby");
    }
    auto result = swap({found->path}, "find " + found->id + "|icemesh");
    result.detail = found->id + " " + found->path + ": " + result.detail;
    return result;
}

}
// NOLINTEND
