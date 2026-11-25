// A path no file is at: the console says so and reloads nothing.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleReloadMissing(Run&)
{
    const std::string path = "meshes\\mrftest\\nothing.nif";
    if (has(probe("loose " + path), "exists$")) {
        return skip("a file is at " + path);
    }
    return inConsole([&] {
        const auto logStart = logCount();
        invoke({"donereset", "consoletype mrf reload " + path});
        sleep(1);
        const auto printed = consoleLines(logStart);
        if (!containsLine(printed, "mrf: no file is at " + path + ", loose or in an archive: nothing to reload")) {
            return fail("no error: " + join(printed, "; "));
        }
        if (anyMatch(printed, "^mrf: reload(ing|ed) ")) {
            return fail("it reloaded anyway: " + join(printed, "; "));
        }
        if (hasLine(probe("done"), "path " + path)) {
            return fail("a reload was requested");
        }
        return pass(join(printed, "; "));
    });
}

}
// NOLINTEND
