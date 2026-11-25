// A placed static, one without a directional material (material-static covers those).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result staticObject(Run&)
{
    const auto material = directionalMaterialStatics();
    for (const auto& found : findReferences("STAT", 4096, "marker|fx|water", 20)) {
        if (containsLine(material, found.id)) {
            continue;
        }
        auto result = swap({found.path}, "find " + found.id + "|icemesh");
        result.detail = found.id + " " + found.path + ": " + result.detail;
        return result;
    }
    return skip("no static without a directional material nearby");
}

}
// NOLINTEND
