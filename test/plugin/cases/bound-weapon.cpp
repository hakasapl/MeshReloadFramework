// A bound weapon the player casts.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result boundWeapon(Run&)
{
    invoke("cast " + std::string(Forms::BOUND_SWORD) + "|" + PLAYER);
    sleep(3);
    for (const auto& path : partPaths("ref " + PLAYER)) {
        if (has(path, "bound")) {
            return swap({path}, "find " + PLAYER + "|icemesh");
        }
    }
    return skip("the bound sword did not appear");
}

}
// NOLINTEND
