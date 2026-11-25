// A lasting fire hazard placed at the player.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result hazard(Run&)
{
    invoke(std::string("console player.placeatme ") + Forms::HAZARD);
    sleep(2);
    auto result = testReference("HAZD", "^$");
    if (const auto hazard = findReference("HAZD")) {
        invoke("console " + hazard->id + ".disable");
    }
    return result;
}

}
// NOLINTEND
