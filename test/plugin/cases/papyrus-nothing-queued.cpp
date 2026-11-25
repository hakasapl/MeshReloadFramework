// None and an empty path queue nothing, and say so.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusNothingQueued(Run&)
{
    std::vector<std::string> failed;
    for (const auto& [function, argument] : std::vector<std::pair<std::string, std::string>> {
             {"MRF_ReloadMesh", ""}, {"MRF_ReloadReference", "0"}, {"MRF_ReloadBase", "0"}}) {
        const auto returned = papyrusResult(function, argument);
        if (!returned || !has(*returned, "^" + function + " false$")) {
            failed.push_back(function + ": " + returned.value_or(""));
        }
    }
    if (!failed.empty()) {
        return fail(join(failed, "; "));
    }
    return pass("MRF_ReloadMesh(\"\"), MRF_ReloadReference(None) and MRF_ReloadBase(None) returned false");
}

}
// NOLINTEND
