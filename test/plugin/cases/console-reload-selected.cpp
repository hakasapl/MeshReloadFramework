// mrf reload with a reference selected in the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleReloadSelected(Run&)
{
    const auto found = subject("MISC", SUBJECT_EXCLUDE, true);
    if (!found) {
        return skip("no clutter nearby");
    }
    return inConsole([&] {
        invoke("console prid " + found->id);
        const auto logStart = logCount();
        auto result = swap({found->path}, "find " + found->id + "|icemesh", {.reload = {"consoletype mrf reload"}});
        const auto printed = consoleLines(logStart);
        if (result.status == "pass" && !containsLine(printed, "mrf: reloaded the reference " + found->id)) {
            return fail("the console did not print that it reloaded " + found->id + ": " + join(printed, "; "));
        }
        result.detail = found->id + " " + result.detail;
        return result;
    });
}

}
// NOLINTEND
