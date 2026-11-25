// Models the engine and its menus load when they need them: the next load reads the new bytes.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result onDemandModels(Run&)
{
    std::vector<std::string> paths {"meshes\\clutter\\books\\book01\\character assets\\book01.nif", "meshes\\interface\\logo\\logo.nif",
                                    "meshes\\interface\\intmenufogparticles.nif", "meshes\\effects\\explosionsplash.nif",
                                    "meshes\\effects\\dragoncrash\\fxdragoncrashfurrow01.nif"};
    if (const auto screens = forms("STAT", "loadscreen"); !screens.empty()) {
        paths.push_back(screens.front().path);
    }
    std::vector<std::string> results;
    bool isFailed = false;
    for (const auto& path : paths) {
        if (has(probe("entry " + path), "demand failed")) {
            results.push_back(path + " missing");
            continue;
        }
        const auto result = swap({path}, "entry " + path, {.shows = [](const std::string& text) { return has(text, "'FrostBarrier01"); }});
        isFailed = isFailed || result.status == "fail";
        results.push_back(path + " " + result.status);
    }
    return isFailed ? fail(join(results, "; ")) : pass(join(results, "; "));
}

}
// NOLINTEND
