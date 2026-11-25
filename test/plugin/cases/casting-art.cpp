// The casting art on the player's readied hand (Flames), readied as the ready-weapon control readies it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result castingArt(Run&)
{
    invoke({"console player.addspell " + std::string(Forms::FLAMES), "equipspell " + std::string(Forms::FLAMES) + "|" + PLAYER + "|right"});
    const auto art = Harness::castingArt(Forms::FLAMES);
    if (art.empty()) {
        return fail("Flames has no casting art");
    }
    const Finally cleanup {[] { hands(false); }};
    if (!hands(true)) {
        return skip("the player did not ready its hands: " + probe("casting " + PLAYER) + "; " + probe("playerflags"));
    }
    if (!waitProbe("casting " + PLAYER, [](const std::string& text) { return has(text, "attached 0x"); }, 4)) {
        return fail("the readied hand shows no casting art: " + probe("casting " + PLAYER));
    }
    auto result = swap({art}, "casting " + PLAYER, {.shows = showsIceMesh});
    result.detail = art + ": " + result.detail;
    return result;
}

}
// NOLINTEND
