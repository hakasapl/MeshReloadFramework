// The player's head is built again from a changed head part (its hair).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result headParts(Run&)
{
    std::string hair;
    for (const auto& line : probeLines("headparts " + PLAYER)) {
        if (const auto match = groups(line, R"(type 3 (\S.+\.nif)$)"); !match.empty()) {
            hair = meshPath(match[1]);
            break;
        }
    }
    if (hair.empty()) {
        return skip("the player has no hair part");
    }

    return change({hair}, "face " + PLAYER, {.source = spareFormPath("HDPT", "hair", hair), .timeoutSeconds = 8});
}

}
// NOLINTEND
