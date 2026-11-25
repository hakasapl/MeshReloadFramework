// What the model database holds that the framework does not report, with an enchanted weapon worn.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result wornEnchantment(Run&)
{
    const auto weapons = forms("WEAP", "of embers");
    if (weapons.empty()) {
        return skip("no enchanted weapon form");
    }
    equippedPart(weapons.front().id, "weapons");
    sleep(2);
    return info(join(probeLines("audit"), "\n"));
}

}
// NOLINTEND
