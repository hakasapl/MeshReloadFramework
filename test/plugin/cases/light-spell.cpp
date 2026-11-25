// Candlelight's light and art on the player.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lightSpell(Run&)
{
    invoke("cast " + std::string(Forms::CANDLELIGHT) + "|" + PLAYER);
    sleep(2);
    for (const auto& line : probeLines("effects model art")) {
        if (const auto match = groups(line, R"(model art [0-9A-F]{8} (\S.+?\.nif) target 00000014)"); !match.empty()) {
            return swap({meshPath(match[1])}, "effects target " + PLAYER, {.shows = showsIceMesh});
        }
    }
    return fail("Candlelight shows no art");
}

}
// NOLINTEND
