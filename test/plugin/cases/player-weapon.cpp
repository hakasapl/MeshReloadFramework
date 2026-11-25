// The player's sheathed weapon.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerWeapon(Run&)
{
    const auto part = equippedPart(Forms::IRON_SWORD, R"(\\weapons\\iron\\)");
    if (part.empty()) {
        return fail("the iron sword shows no part");
    }
    return swap({part}, "find " + PLAYER + "|icemesh");
}

}
// NOLINTEND
