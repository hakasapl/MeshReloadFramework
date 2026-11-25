// The first game load preloads the lockpicking models for the session, apart from the menu's own loads. A reload loads
// the preload again, so it holds the database's live entry, not a retired one.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lockpickPreload(Run&)
{
    const std::string path = "meshes\\interface\\lockpicking\\lockpickshiv01.nif";
    const auto pattern = escape(path) + R"( model (0x[0-9a-f]+) handle live)";
    const auto before = probe("lockpickpreload");
    const auto oldMatch = groups(before, pattern);
    if (oldMatch.empty()) {
        return skip("the preload does not hold " + path + ": " + before);
    }
    const auto old = oldMatch[1];
    invoke("mesh " + path);
    const auto after = waitProbe("lockpickpreload", [&](const std::string& text) {
        const auto match = groups(text, pattern);
        return !match.empty() && !equalsIgnoreCase(match[1], old);
    });
    if (!after) {
        return fail("the preload kept its model: " + probe("lockpickpreload"));
    }
    return pass(path + " preloaded again");
}

}
// NOLINTEND
