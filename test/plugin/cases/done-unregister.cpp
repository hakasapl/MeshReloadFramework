// Unregistered, the callback hears nothing; registered again, it does. A second call of either changes nothing and
// says so.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result doneUnregister(Run&)
{
    const auto found = subject("STAT");
    if (!found) {
        return skip("no static nearby");
    }
    const auto line = "path " + found->path;
    const auto event = escape("MRF_MeshReloaded|" + found->path + "|");
    const Finally cleanup {[] { invoke("donestart"); }};
    const auto stopped = invoke({"donestop", "donestop"});
    if (!has(stopped, R"(= true[\s\S]*= false)")) {
        return fail("unregistering twice did not return true, then false: " + stopped);
    }
    invoke({"donereset", "mesh " + found->path});
    // The mod events come from the framework's own callback: they show the request was reported.
    if (!waitProbe("modevents", [&](const std::string& text) { return has(text, event); })) {
        return fail("the reload was not reported at all");
    }
    if (hasLine(probe("done"), line)) {
        return fail("the unregistered callback was called");
    }
    const auto started = invoke({"donestart", "donestart"});
    if (!has(started, R"(= true[\s\S]*= false)")) {
        return fail("registering twice did not return true, then false: " + started);
    }
    invoke({"donereset", "mesh " + found->path});
    if (!waitProbe("done", [&](const std::string& text) { return hasLine(text, line); })) {
        return fail("registered again, the callback was not called");
    }
    return pass("unregistered, the callback missed " + found->path + "; registered again, it got it");
}

}
// NOLINTEND
