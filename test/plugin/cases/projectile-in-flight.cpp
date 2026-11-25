// A projectile already flying shows the new mesh, without a second launch, and its own again when the original is
// reloaded while it still flies. A fireball's 3D comes with an animation graph (BeginLoopEnd), which must not be left
// driving the 3D the swap replaced.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result projectileInFlight(Run&)
{
    const auto spell = groups(probe("form " + std::string(Forms::FIREBOLT)), R"(projectile [0-9A-F]{8} (\S.+?\.nif) )");
    const auto path = spell.empty() ? std::string() : meshPath(spell[1]);
    if (path.empty()) {
        return skip("Firebolt has no projectile model");
    }

    const auto targets = findReferences("STAT", 3000, "marker|fx|water", 20);
    if (targets.empty()) {
        return skip("no static to aim at");
    }
    invoke({"console sgtm 0.02", "cast " + std::string(Forms::FIREBOLT) + "|" + targets.back().id});
    Finally normalTime([] { invoke("console sgtm 1"); });
    sleep(0.3);
    const auto launched = probe("projectiles");
    serve({path});
    const auto flying = waitProbe("find all|icemesh", [](const std::string& text) { return has(text, "count [1-9]"); }, 2);
    const auto swapped = probe("projectiles");
    restore({path});
    const auto restored = waitProbe("find all|icemesh", [](const std::string& text) { return !has(text, "count [1-9]"); }, 2);
    const auto back = probe("projectiles");
    if (!flying) {
        return fail(path + ": the projectile in flight kept the old mesh");
    }
    if (!restored) {
        return fail(path + ": the projectile in flight kept the new mesh after the original was reloaded");
    }
    for (const auto& [text, when] : {std::pair {swapped, "the reload"}, std::pair {back, "the restore"}}) {
        if (has(text, "unbound [1-9]")) {
            return fail(path + ": after " + when + ", an animation graph of the projectile still drives the 3D it was "
                        "built on, which it no longer shows: " + text + "; at the launch " + launched);
        }
    }
    return pass(path + ": the projectile in flight showed the new mesh, and its own again after the restore");
}

}
// NOLINTEND
