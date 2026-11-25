// The reload walks the attached cells and the worldspace's sky cell: no reference with 3D is outside them, and a static
// far off reloads as one nearby does.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result largeReferences(Run&)
{
    const auto unvisited = probe("unvisited");
    if (!has(unvisited, "^unvisited 0")) {
        return fail("references with 3D the reload does not walk: " + unvisited);
    }
    auto statics = findReferences("STAT", 100000, SUBJECT_EXCLUDE, 5000);
    if (statics.empty() || statics.back().distance < 8192) {
        return pass(unvisited + "; no static beyond the nearby cells to reload");
    }
    const auto& farthest = statics.back();
    auto result = swap({farthest.path}, "find " + farthest.id + "|icemesh");
    result.detail = unvisited + "; " + farthest.id + " " + farthest.path + " at " + std::to_string(static_cast<int>(farthest.distance)) + ": " + result.detail;
    return result;
}

}
// NOLINTEND
