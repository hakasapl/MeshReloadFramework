// Blood on the player's weapon stays on it when the weapon's mesh reloads.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result weaponBlood(Run&)
{
    const auto part = equippedPart(Forms::IRON_SWORD, R"(\\weapons\\iron\\)");
    if (part.empty()) {
        return fail("the iron sword shows no part");
    }
    const auto blood = invoke("weaponblood " + PLAYER + "|0.8");
    if (!has(blood, R"(blood 3rd slot (\d+) alpha 0\.80)")) {
        return skip("no blood on the weapon: " + blood);
    }
    return swap({part}, "weaponblood " + PLAYER, {.shows = [](const std::string& text) {
        return has(text, R"(blood 3rd slot \d+ alpha 0\.80 .* part (?!-))") && has(probe("find " + PLAYER + "|icemesh"), "3rd [1-9]");
    }});
}

}
// NOLINTEND
