// mrf reload <path>, typed in the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleReloadMesh(Run&)
{
    return inConsole([] {
        const auto logStart = logCount();
        auto result = testReference("STAT", SUBJECT_EXCLUDE, {"consoletype mrf reload {path}"});
        const auto printed = consoleLines(logStart);
        if (result.status == "pass" && !anyMatch(printed, R"(^mrf: reloaded meshes\\)")) {
            return fail("the console did not print that it reloaded: " + join(printed, "; "));
        }
        if (anyMatch(printed, "^mrf: no file is at")) {
            return fail("it warned about a path a file is at: " + join(printed, "; "));
        }
        return result;
    });
}

}
// NOLINTEND
