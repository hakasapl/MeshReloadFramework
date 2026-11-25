// Clone3D keeps a scaled reference's copy in the model database as <model>.<scale> (1.7.99 0x1402760A0).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <cmath>
#include <format>

namespace MRFTest::Cases {
using namespace Harness;

Result scaledStatic(Run&)
{
    const auto material = directionalMaterialStatics();
    for (const auto& found : findReferences("STAT", 4096, "marker|fx|water", 400)) {
        if (std::abs(found.scale - 1) <= 0.01 || containsLine(material, found.id)) {
            continue;
        }
        auto result = swap({found.path}, "find " + found.id + "|icemesh");
        result.detail = found.id + " scale " + std::format("{}", found.scale) + " " + found.path + ": " + result.detail;
        return result;
    }
    return skip("no scaled static nearby");
}

}
// NOLINTEND
