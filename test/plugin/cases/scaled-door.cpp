// Scaled doors, one of each model nearby. Clone3D keeps a scaled reference's copy in the model database as
// <model>.<scale>; some doors' models and copies stay held through the purge (Whiterun's shack door), and a held copy has
// to be retired as the model is, or the door shows it again.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <cmath>
#include <format>
#include <set>

namespace MRFTest::Cases {
using namespace Harness;

Result scaledDoor(Run&)
{
    std::set<std::string> paths;
    std::vector<std::string> details;
    for (const auto& found : findReferences("DOOR", 4096, SUBJECT_EXCLUDE, 400)) {
        if (std::abs(found.scale - 1) <= 0.01 || !paths.insert(found.path).second) {
            continue;
        }
        auto result = swap({found.path}, "find " + found.id + "|icemesh");
        const auto subject = found.id + " scale " + std::format("{}", found.scale) + " " + found.path;
        if (result.status != "pass") {
            result.detail = subject + ": " + result.detail;
            return result;
        }
        details.push_back(subject);
    }
    return details.empty() ? skip("no scaled door nearby") : pass(join(details, ", "));
}

}
// NOLINTEND
