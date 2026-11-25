// The player camera loads the shake once and keeps it. The shake's update reads the model's controller, so the case loads
// the same bytes again rather than other ones, and checks the camera holds the database's live entry and a new model
// afterwards.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result cameraShake(Run&)
{
    const std::string path = "meshes\\actors\\character\\camerashake.nif";
    const std::string pattern = R"(model (0x[0-9a-f]+) handle live)";
    const auto before = probe("camerashake");
    const auto oldMatch = groups(before, pattern);
    if (oldMatch.empty()) {
        return skip("no camera shake loaded: " + before);
    }
    const auto old = oldMatch[1];
    invoke("mesh " + path);
    const auto after = waitProbe("camerashake", [&](const std::string& text) {
        const auto match = groups(text, pattern);
        return !match.empty() && !equalsIgnoreCase(match[1], old);
    });
    if (!after) {
        return fail("the camera kept its model: " + probe("camerashake"));
    }
    invoke("shake 0.3|0.5");
    sleep(1);
    if (!has(probe("camerashake"), "handle live")) {
        return fail("the shake lost its model after shaking");
    }
    return pass(path + " loaded again");
}

}
// NOLINTEND
