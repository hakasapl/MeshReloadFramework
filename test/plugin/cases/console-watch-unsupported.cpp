// A mesh the game does not read from a loose file: the console says why, path by path. Only in an archive, for the
// static and for the reference; then the static's path served through the test plugin's stream, which outranks any
// file, as a runtime patcher's does: the console names the plugin.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>
#include <format>

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchUnsupported(Run&)
{
    const auto found = unservedStatic();
    if (!found) {
        return skip("no static nearby without a loose file whose mesh was not served");
    }
    const auto& path = found->path;
    return inConsole([&] {
        const auto logStart = logCount();
        invoke({"consoletype mrf watch " + path, "consoletype mrf watch " + found->id});
        sleep(0.5);
        invoke({"serve " + path + "|" + path, "consoletype mrf watch " + path});
        sleep(0.5);
        const auto printed = consoleLines(logStart);
        // The reference may show addon nodes besides its mesh, each with its reason.
        const std::vector<std::string> expected {
            "^" + escape("mrf: watching " + path + " is unsupported: it is only in an archive, not a loose file") + "$",
            "^" + escape("mrf: watching the reference " + found->id + " is unsupported, as the game reads none of its meshes from a loose file: ")
                + ".*" + escape(path + ": it is only in an archive, not a loose file"),
            "^" + escape("mrf: watching " + path + " is unsupported: the game reads it from a stream MRFTest.dll registered, which declined to watch it") + "$",
        };
        const auto missing = std::ranges::count_if(expected, [&](const std::string& pattern) { return !anyMatch(printed, pattern); });
        if (missing != 0) {
            return fail(std::format("missing {} of the 3 messages -- printed: {}", missing, join(printed, " | ")));
        }
        return pass(join(printed, "; "));
    });
}

}
// NOLINTEND
