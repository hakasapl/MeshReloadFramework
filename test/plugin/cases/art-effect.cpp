// A spell's art effect on the player (Healing).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result artEffect(Run&)
{
    invoke("cast " + std::string(Forms::HEALING) + "|" + PLAYER);
    sleep(0.5);
    for (const auto& line : probeLines("effects model art")) {
        if (has(line, "lightspell")) {
            continue;
        }
        if (const auto match = groups(line, R"(model art [0-9A-F]{8} (\S.+?\.nif) target)"); !match.empty()) {
            invoke("cast " + std::string(Forms::HEALING) + "|" + PLAYER);
            return swap({meshPath(match[1])}, "effects model art", {.shows = showsIceMesh, .timeoutSeconds = 3});
        }
    }
    return skip("no art effect playing");
}

}
// NOLINTEND
