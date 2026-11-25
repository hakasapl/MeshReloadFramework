// The console watches a path a plugin's stream serves through that plugin, and says so.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchProvided(Run&)
{
    const auto found = unservedStatic();
    if (!found) {
        return skip("no static nearby without a loose file whose mesh was not served");
    }
    const auto& path = found->path;
    const auto what = "find " + found->id + "|icemesh";
    const auto shows = [](const std::string& text) { return has(text, "(3rd|1st) [1-9]"); };
    const Finally cleanup {[&] {
        invoke({"unprovide " + path, "unwatch " + path, "servechange " + path + "|" + path, "mesh " + path});
        waitProbe(what, [&](const std::string& text) { return !shows(text); });
    }};
    return inConsole([&] {
        invoke({"serve " + path + "|" + path, "provide " + path});
        auto logStart = logCount();
        invoke("consoletype mrf watch " + path);
        sleep(0.5);
        auto printed = consoleLines(logStart);
        const auto watching = "mrf: watching " + path + " through the stream MRFTest.dll registered, which watches what it is made of; mrf unwatch " + path + " stops";
        if (!containsLine(printed, watching)) {
            return fail("not printed: " + watching + " -- printed: " + join(printed, " | "));
        }
        invoke("servechange " + path + "|" + REPLACEMENT);
        if (!waitProbe(what, shows, 8)) {
            return fail("the stream changed, but " + found->id + " did not reload");
        }
        sleep(0.5);
        printed = consoleLines(logStart);
        if (!containsLine(printed, "mrf: reloaded " + path + " after its file changed")) {
            return fail("the reload was not printed: " + join(printed, " | "));
        }
        logStart = logCount();
        invoke("consoletype mrf unwatch " + path);
        sleep(0.5);
        if (!containsLine(consoleLines(logStart), "mrf: no longer watching " + path)) {
            return fail("the unwatch was not printed");
        }
        return pass(watching);
    });
}

}
// NOLINTEND
