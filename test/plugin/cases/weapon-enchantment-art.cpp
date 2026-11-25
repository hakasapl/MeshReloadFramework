// A weapon whose enchantment has enchant art (Chillrend, Dragonbane) shows it while drawn: the player draws one.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <array>

namespace MRFTest::Cases {
using namespace Harness;

Result weaponEnchantmentArt(Run&)
{
    std::optional<std::array<std::string, 3>> weapon; // Form, name, art.
    for (const auto& line : probeLines("enchantart")) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) \[(.*?)\] art [0-9A-F]{8} (\S.*\.nif)$)"); !match.empty() && !match[1].starts_with("FF")) {
            weapon = std::array {match[1], match[2], meshPath(match[3])};
            break;
        }
    }
    if (!weapon) {
        return skip("no weapon whose enchantment has enchant art");
    }
    const auto& [id, name, art] = *weapon;
    invoke({"console player.additem " + id + " 1", "console player.equipitem " + id});
    sleep(2);
    const Finally cleanup {[&] {
        hands(false);
        invoke("console player.removeitem " + id + " 1");
    }};
    if (!hands(true)) {
        return skip("the player did not draw: " + probe("casting " + PLAYER) + "; " + probe("playerflags"));
    }
    const auto shown = waitProbe("effects target " + PLAYER, [&](const std::string& text) { return lower(text).find(art.substr(7)) != std::string::npos; }, 4);
    if (!shown) {
        return fail(name + " drawn shows no " + art + ": " + join(probeLines("effects target " + PLAYER), " / "));
    }
    auto result = swap({art}, "effects target " + PLAYER, {.shows = showsIceMesh});
    result.detail = name + " drawn, " + art + ": " + result.detail;
    return result;
}

}
// NOLINTEND
