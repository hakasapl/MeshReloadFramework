// A camera shot's path (meshes\cameras\) is loaded while its kill cam plays and let go of after: none is held between
// them, so the next one reads the new file.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <format>

namespace MRFTest::Cases {
using namespace Harness;

Result cameraShots(Run&)
{
    if (has(probe("held meshes\\sky\\stars.nif"), "AE only")) {
        return skip("the held probe is AE only");
    }

    std::vector<std::string> shots;
    for (const auto& form : forms("CAMS")) {
        if (!form.path.empty() && !containsLine(shots, form.path)) {
            shots.push_back(form.path);
        }
        if (shots.size() == 40) {
            break;
        }
    }
    if (shots.empty()) {
        return skip("no camera shot with a path");
    }
    std::vector<std::string> held;
    for (const auto& shot : shots) {
        if (!has(probe("held " + shot), "not loaded$")) {
            held.push_back(shot);
        }
    }
    if (!held.empty()) {
        return fail("held between kill cams: " + join(held, ", "));
    }
    return pass(std::format("none of {} camera shot paths is held between kill cams", shots.size()));
}

}
// NOLINTEND
