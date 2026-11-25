// TES preloads the particles the two settings name for the session (1.7.99 0x1401A8650). A reload has to let go of that
// preload and make it again, or the preload keeps the old file: after one, the preload holds the file loaded again.
// Other holders may keep the old one (the splash's impact data, which shows nothing), so the retire is not checked. The
// vanilla game has no file for the blood spray: the test plugin serves one, as a mod's would be, and has TES preload
// again.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result bloodPreload(Run&)
{
    if (has(probe("held meshes\\sky\\stars.nif"), "AE only")) {
        return skip("the held probe is AE only");
    }

    std::vector<std::string> passed;
    std::vector<std::string> skipped;
    std::vector<std::string> served;
    const Finally cleanup {[&] {
        if (!served.empty()) {
            std::vector<std::string> commands;
            for (const auto& path : served) {
                commands.push_back("restore " + path);
            }
            commands.push_back("preloadblood");
            invoke(commands);
        }
    }};
    for (const std::string setting : {"sBloodParticleDefault", "sSplashParticles"}) {
        const auto match = groups(probe("setting " + setting), R"(^setting \S+ (.+)$)");
        const auto value = match.empty() ? std::string() : trim(match[1]);
        if (value.empty() || equalsIgnoreCase(value, "none")) {
            skipped.push_back(setting + " is not set");
            continue;
        }
        const auto path = meshPath(value);
        if (has(probe("entry " + path), "demand failed")) {
            invoke({"servenew " + path + "|meshes\\effects\\watersplash.nif", "preloadblood"});
            served.push_back(path);
        }
        const auto held = probe("held " + path);
        if (!has(held, "handles [1-9]")) {
            skipped.push_back(setting + " " + path + " is not held: " + held);
            continue;
        }
        auto result = swap({path}, "master " + path);
        const auto after = probe("held " + path);
        if (result.status == "pass" && !has(after, "handles [1-9]")) {
            result = fail("TES's preload kept the old file, not the one loaded again: " + after);
        }
        if (result.status != "pass") {
            result.detail = setting + " " + path + ": " + result.detail;
            return result;
        }
        passed.push_back(setting + " " + path + (containsLine(served, path) ? " (served)" : "") + ": " + held + " -> " + after);
    }
    if (passed.empty()) {
        return skip(join(skipped, "; "));
    }
    passed.insert(passed.end(), skipped.begin(), skipped.end());
    return pass(join(passed, "; "));
}

}
// NOLINTEND
