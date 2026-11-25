// The player's shield, from another shield's model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerShield(Run&)
{
    const auto part = equippedPart(Forms::IRON_SHIELD, "shield");
    if (part.empty()) {
        return fail("the iron shield shows no part");
    }
    const auto map = armorSource(part);
    if (map.empty()) {
        return skip("no other shield model");
    }
    std::vector<std::string> paths;
    for (const auto& [path, source] : map) {
        paths.push_back(path);
    }
    return change(paths, "ref " + PLAYER, {.timeoutSeconds = 8, .sources = map});
}

}
// NOLINTEND
