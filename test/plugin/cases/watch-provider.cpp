// A path the game reads from a plugin's stream is watched through that plugin when it takes the watch. The test plugin
// serves a static's mesh as a runtime patcher would, takes its watch, and says when the stream changed; MRF reloads what
// watches the path. Declined, or with the provider gone, the watch is refused.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchProvider(Run&)
{
    const auto found = unservedStatic();
    if (!found) {
        return skip("no static nearby without a loose file whose mesh was not served");
    }
    const auto& path = found->path;
    const auto what = "find " + found->id + "|icemesh";
    const auto shows = [](const std::string& text) { return has(text, "(3rd|1st) [1-9]"); };
    const Finally cleanup {[&] {
        invoke({"unprovide " + path, "unwatch " + path, "providerstart", "servechange " + path + "|" + path, "mesh " + path});
        waitProbe(what, [&](const std::string& text) { return !shows(text); });
    }};
    invoke("serve " + path + "|" + path);
    const auto declined = invoke("watch " + path);
    if (!has(declined, R"(MRF_WatchMesh\(.+\) = false)")) {
        return fail("the provider declined, but the watch was taken: " + declined);
    }
    const auto taken = invoke({"provide " + path, "watch " + path});
    if (!has(taken, R"(MRF_WatchMesh\(.+\) = true)")) {
        return fail("the provider took the watch, but it returned: " + taken);
    }
    if (!hasLine(probe("provided"), path)) {
        return fail("the provider was not asked to watch " + path);
    }

    invoke({"donereset", "servechange " + path + "|" + REPLACEMENT});
    if (!waitProbe(what, shows, 8)) {
        return fail("the stream changed, but " + found->id + " did not reload");
    }
    if (!waitProbe("done", [&](const std::string& text) { return hasLine(text, "path " + path); }, 4)) {
        return fail("the reload was not reported done");
    }
    invoke("servechange " + path + "|" + path);
    if (!waitProbe(what, [&](const std::string& text) { return !shows(text); }, 8)) {
        return fail("the stream changed back, but " + found->id + " did not reload");
    }

    const auto unwatched = invoke("unwatch " + path);
    if (!has(unwatched, "= true")) {
        return fail("unwatching returned: " + unwatched);
    }
    if (hasLine(probe("provided"), path)) {
        return fail("unwatched, the provider was not told");
    }
    const auto quiet = invoke("servechange " + path + "|" + REPLACEMENT);
    if (!has(quiet, R"(MRF_NotifyStreamChanged\(.+\) = false)")) {
        return fail("a change of an unwatched stream returned: " + quiet);
    }
    sleep(2);
    if (shows(probe(what))) {
        return fail(found->id + " reloaded after the watch ended");
    }

    const auto stopped = invoke({"servechange " + path + "|" + path, "providerstop", "providerstop", "watch " + path});
    if (!has(stopped, R"(Provider = true[\s\S]*Provider = false[\s\S]*MRF_WatchMesh\(.+\) = false)")) {
        return fail("unregistering twice, then watching: " + stopped);
    }
    const auto started = invoke({"providerstart", "providerstart"});
    if (!has(started, R"(= true[\s\S]*= false)")) {
        return fail("registering twice: " + started);
    }
    return pass(found->id + " reloaded on each change of the stream the provider took the watch of, not after; declined and unregistered, no watch");
}

}
// NOLINTEND
