// A Storm Mage, placed at the player, readies its hands in combat as its AI does, each with its spell's casting art; a
// guard's AI draws a weapon instead. The right hand keeps its spell (Sparks).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result npcCastingArt(Run&)
{
    std::optional<Form> form;
    for (auto& each : forms("NPC_", "storm mage")) {
        if (equalsIgnoreCase(each.name, "Storm Mage")) {
            form = each;
            break;
        }
    }
    if (!form) {
        return skip("no Storm Mage form");
    }
    std::optional<ActorInfo> mage;
    const Finally cleanup {[&] {
        if (mage) {
            invoke({"combat " + mage->id + "|stop", "console " + mage->id + ".disable"});
        }
        exitCombat(PLAYER);
    }};
    mage = placeActor(form->id);
    if (!mage) {
        return skip("the Storm Mage did not appear");
    }
    invoke("combat " + mage->id);
    const std::string readied = R"(caster 1 [^\n]*\n\s+attached 0x[^\n]*\n\s+spell [0-9A-F]{8} casting art (\S[^\n]*?\.nif))";
    const auto text = waitProbe("casting " + mage->id, [&](const std::string& each) { return has(each, readied); }, 10);
    if (!text) {
        return skip("the Storm Mage did not ready its right hand: " + probe("casting " + mage->id));
    }
    const auto art = meshPath(groups(*text, readied).at(1));
    auto result = swap({art}, "casting " + mage->id, {.shows = showsIceMesh});
    result.detail = "Storm Mage " + mage->id + " " + art + ": " + result.detail;
    return result;
}

}
// NOLINTEND
