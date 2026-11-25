// A reload keeps the cell buffer, as vanilla play does, unless a buffered cell shows the changed model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result cellBuffer(Run&)
{
    const auto before = probe("buffer");
    if (!has(before, "(interior|exterior) [1-9]")) {
        return skip("the cell buffer is empty: " + before);
    }
    const auto found = findReference("STAT", 4096, "marker|fx|water");
    if (!found) {
        return skip("no static nearby");
    }
    const auto logStart = logCount();
    invoke("mesh " + found->path);
    sleep(2);
    const auto after = probe("buffer");
    if (anyMatch(logLines(logStart), "cell buffer is emptied")) {
        return info("a buffered cell showed " + found->path + "; emptied: " + before + " -> " + after);
    }
    if (!equalsIgnoreCase(after, before)) {
        return fail("the buffer changed: " + before + " -> " + after);
    }
    return pass(before + " kept");
}

}
// NOLINTEND
