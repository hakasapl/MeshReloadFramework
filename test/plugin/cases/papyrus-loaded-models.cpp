// MeshReloadFramework.MRF_GetLoadedModels lists a static nearby by a filter spelled otherwise, once.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusLoadedModels(Run&)
{
    const auto found = findReference("STAT", 4096, "marker");
    if (!found) {
        return skip("no static nearby");
    }
    // Spelled otherwise than the reported paths, which the filter has to match anyway.
    auto filter = upper(found->path.substr(7));
    std::ranges::replace(filter, '\\', '/');
    const auto models = papyrusResult("MRF_GetLoadedModels", filter).value_or("");
    std::vector<std::string> listed;
    auto all = lines(models);
    for (std::size_t i = 1; i < all.size(); i++) {
        const auto line = trim(all[i]);
        if (!line.empty() && !has(line, "^total ")) {
            listed.push_back(line);
        }
    }
    if (!containsLine(listed, found->path)) {
        return fail("MRF_GetLoadedModels(" + filter + ") does not list " + found->path + ": " + models);
    }
    auto unique = listed;
    std::ranges::sort(unique);
    if (std::ranges::adjacent_find(unique) != unique.end()) {
        return fail("MRF_GetLoadedModels lists a path twice: " + models);
    }
    const auto everything = papyrusResult("MRF_GetLoadedModels").value_or("");
    const auto total = groups(everything, R"(total (\d+))");
    if (total.empty() || static_cast<std::size_t>(std::stoi(total[1])) < listed.size()) {
        return fail("MRF_GetLoadedModels() lists fewer: " + everything);
    }
    return pass("lists " + found->path + " for " + filter + ", " + total[0] + " in all");
}

}
// NOLINTEND
