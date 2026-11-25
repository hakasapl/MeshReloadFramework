// mrf reload <base form ID>, typed in the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleReloadBase(Run&)
{
    const auto found = subject("FURN");
    if (!found) {
        return skip("no furniture nearby");
    }
    return inConsole([&] {
        const auto logStart = logCount();
        auto result = swap({found->path}, "find " + found->id + "|icemesh", {.reload = {"consoletype mrf reload " + found->base}});
        const auto printed = consoleLines(logStart);
        if (result.status == "pass" && !containsLine(printed, "mrf: reloaded the base " + found->base)) {
            return fail("the console did not print that it reloaded " + found->base + ": " + join(printed, "; "));
        }
        result.detail = found->id + " base " + found->base + ": " + result.detail;
        return result;
    });
}

}
// NOLINTEND
