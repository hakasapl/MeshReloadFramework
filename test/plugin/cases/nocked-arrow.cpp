// The attack control's action draws the bowstring with an arrow nocked, which stays while the attack is held.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <chrono>

namespace MRFTest::Cases {
using namespace Harness;

Result nockedArrow(Run&)
{
    invoke({"console player.additem " + std::string(Forms::IRON_ARROW) + " 20", "console player.equipitem " + std::string(Forms::IRON_ARROW)});
    equippedPart(Forms::HUNTING_BOW, "bow");
    const auto model = groups(probe("form " + std::string(Forms::IRON_ARROW)), R"(model (\S+\.nif))");
    const auto arrow = model.empty() ? std::string() : meshPath(model[1]);
    const auto arrows = [] {
        const auto match = groups(probe("find " + PLAYER + "|arrow"), R"(3rd (\d+))");
        return match.empty() ? 0 : std::stoi(match[1]);
    };
    bool isHeld = false;
    const Finally cleanup {[&] {
        if (isHeld) {
            invoke("action " + PLAYER + "|ActionRightRelease");
            sleep(1);
        }
        hands(false);
    }};
    if (!hands(true)) {
        return skip("the player did not draw the bow: " + probe("casting " + PLAYER) + "; " + probe("playerflags"));
    }
    sleep(1);
    const auto quivered = arrows();
    // An attack while the bow is still being drawn is not taken: it is made again until an arrow is nocked.
    for (int attempt = 0; attempt < 3; attempt++) {
        invoke("action " + PLAYER + "|ActionRightAttack");
        isHeld = true;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (arrows() <= quivered && std::chrono::steady_clock::now() < deadline) {
            sleep(0.3);
        }
        if (arrows() > quivered) {
            break;
        }
    }
    if (arrows() <= quivered) {
        return skip("no arrow was nocked: " + probe("find " + PLAYER + "|arrow"));
    }
    const auto before = probe("find " + PLAYER + "|icemesh");
    serve({arrow});
    const auto after = waitProbe("find " + PLAYER + "|icemesh", [](const std::string& text) { return has(text, "(3rd|1st) [1-9]"); }, 4);
    restore({arrow});
    if (!after) {
        return fail(arrow + ": the nocked arrow kept the old mesh (" + before + ")");
    }
    return pass(arrow + " on the drawn bow");
}

}
// NOLINTEND
