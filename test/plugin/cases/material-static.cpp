// A static with a directional material (snow, moss), which Clone3D builds from a processed copy it caches.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result materialStatic(Run&)
{
    const auto found = Harness::materialStatic(false);
    if (!found) {
        return skip("no unscaled static with a directional material here, nor a record with one to place");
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
