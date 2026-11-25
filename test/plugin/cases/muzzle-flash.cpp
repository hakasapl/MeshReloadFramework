// A projectile's muzzle flash: reloaded right after a launch, while the projectile holds the flash's entry (often still
// in the projectile manager's pending list, without 3D), the database holds the new mesh once the reload is done.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result muzzleFlash(Run&)
{
    std::string line;
    for (const auto& each : probeLines("muzzleflashes")) {
        if (has(each, "spell [0-9A-F]{8} .* type 0 ")) {
            line = each;
            break;
        }
    }
    if (line.empty()) {
        return skip("no spell fires a projectile with a muzzle flash");
    }
    const auto spell = groups(line, "spell ([0-9A-F]{8})").at(1);
    const auto flash = meshPath(groups(line, R"(muzzle (\S.+\.nif)$)").at(1));
    // The live projectile holds the flash's entry for its life: the entry has to hold the new model right after the
    // reload, which the next launch clones (the flash itself shows only for an instant). A projectile that loaded no
    // flash yet (its first launch) leaves a second launch to try.
    std::string before;
    std::string projectiles;
    std::string entry;
    std::string after;
    bool isDone = false;
    for (int attempt = 0; attempt < 2; attempt++) {
        invoke({"console sgtm 0.1", "cast " + spell + "|" + PLAYER});
        // The projectile launches a frame or more after the cast, and loads its flash then: the reload comes as soon as
        // it did, as a reload can come at any moment of a projectile's life.
        bool isLoaded = false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            const auto text = invoke({"probe held " + flash, "probe projectiles"});
            isLoaded = !has(text, "not loaded");
            before = groups(text, R"((held [^\n]*))").at(1);
            projectiles = text.substr(text.find("projectiles"));
        } while (!isLoaded && std::chrono::steady_clock::now() < deadline);
        if (isLoaded || attempt == 1) {
            // The database is read once the framework reports the reload done: its pass runs a frame or more after
            // the request, and the entry is the old one until then.
            invoke("donereset");
            serve({flash});
            isDone = waitProbe("done " + flash, [&](const std::string& text) { return hasLine(text, "path " + flash); }, 5).has_value();
            entry = probe("entry " + flash);
            after = probe("projectiles");
            invoke("console sgtm 1");
            sleep(2);
            restore({flash});
            break;
        }
        invoke("console sgtm 1");
        sleep(2);
    }
    if (has(before, "not loaded")) {
        return skip("the projectile loaded no muzzle flash: " + before);
    }
    if (!isDone) {
        return fail(flash + ": the framework did not report the reload done within 5 s");
    }
    if (!has(entry, "'FrostBarrier01")) {
        return fail(flash + ": the database kept the old model while the projectile lived: " + entry + "; at the reload " +
                    projectiles + "; after it " + after);
    }
    return pass(flash + ": while the projectile lived (" + before + "), the database took the new model");
}

}
// NOLINTEND
