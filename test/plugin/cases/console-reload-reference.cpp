// mrf reload <reference form ID>, typed in the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleReloadReference(Run&)
{
    const auto found = subject("MISC", SUBJECT_EXCLUDE, true);
    if (!found) {
        return skip("no clutter nearby");
    }
    return inConsole([&] {
        const auto logStart = logCount();
        auto result = swap({found->path}, "find " + found->id + "|icemesh", {.reload = {"consoletype mrf reload " + found->id}});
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
