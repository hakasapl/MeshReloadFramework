// A line that is not mrf goes on to the game's own command.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consolePassesOn(Run&)
{
    return inConsole([] {
        invoke("console set gamehour to 13");
        invoke("consoletype set gamehour to 15");
        sleep(1);
        const auto hour = probe("gamehour");
        invoke("console set gamehour to 12");
        if (!equalsIgnoreCase(hour, "gamehour 15.00")) {
            return fail("the game hour did not change through the console: " + hour);
        }
        return pass("set gamehour went on to the game: " + hour);
    });
}

}
// NOLINTEND
