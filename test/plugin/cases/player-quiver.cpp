// The player's quiver.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerQuiver(Run&)
{
    invoke({"console player.additem " + std::string(Forms::IRON_ARROW) + " 20", "console player.equipitem " + std::string(Forms::IRON_ARROW)});
    // The quiver is the arrows' own model on the quiver slot.
    equippedPart(Forms::HUNTING_BOW, "bow");
    for (const auto& path : partPaths("ref " + PLAYER)) {
        if (has(path, "arrow")) {
            return swap({path}, "find " + PLAYER + "|icemesh");
        }
    }
    return skip("the quiver shows no part");
}

}
// NOLINTEND
