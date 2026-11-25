// A scaled static with a directional material.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result materialStaticScaled(Run&)
{
    const auto found = Harness::materialStatic(true);
    if (!found) {
        return skip("no scaled static with a directional material here, nor a record with one to place");
    }
    const Finally cleanup {[&] {
        if (found->isPlaced) {
            invoke("console " + found->id + ".disable");
        }
    }};
    auto result = swap({found->path}, "find " + found->id + "|icemesh");
    result.detail = found->id + (found->isPlaced ? " (placed) " : " ") + found->path + ": " + result.detail;
    return result;
}

}
// NOLINTEND
