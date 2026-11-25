// The player's helmet, from another helmet's model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerHelmet(Run&)
{
    const auto part = equippedPart(Forms::IRON_HELMET, "helmet");
    if (part.empty()) {
        return fail("the iron helmet shows no part");
    }
    const auto map = armorSource(part);
    if (map.empty()) {
        return skip("no other helmet model");
    }
    std::vector<std::string> paths;
    for (const auto& [path, source] : map) {
        paths.push_back(path);
    }
    return change(paths, "ref " + PLAYER, {.timeoutSeconds = 8, .sources = map});
}

}
// NOLINTEND
