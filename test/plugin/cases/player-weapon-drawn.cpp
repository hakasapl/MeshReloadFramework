// The player's drawn weapon: drawn as the ready-weapon control draws it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerWeaponDrawn(Run&)
{
    const auto part = equippedPart(Forms::IRON_SWORD, R"(\\weapons\\iron\\)");
    const Finally cleanup {[] { hands(false); }};
    if (!hands(true)) {
        return skip("the player did not draw: " + probe("casting " + PLAYER) + "; " + probe("playerflags"));
    }
    auto result = swap({part}, "find " + PLAYER + "|icemesh");
    result.detail = part + " drawn: " + result.detail;
    return result;
}

}
// NOLINTEND
