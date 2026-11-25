// A destructible web showing its damaged stage.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result destructionDamaged(Run&)
{
    const auto web = placeWeb();
    if (!web) {
        return skip("the web did not appear");
    }
    const auto& id = web->id;
    const auto& stagePath = web->stages.front();
    invoke({"console " + id + ".damageobject 100", "console " + id + ".damageobject 100"});
    sleep(2);
    auto result = swap({stagePath}, "find " + id + "|icemesh");
    invoke("console " + id + ".disable");
    result.detail = id + " " + stagePath + ": " + result.detail;
    return result;
}

}
// NOLINTEND
