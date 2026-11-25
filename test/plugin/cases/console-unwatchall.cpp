// mrf unwatchall stops every watch.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleUnwatchall(Run&)
{
    return testConsoleWatch({"consoletype mrf watch {path}", "consoletype mrf watch {id}"}, {"consoletype mrf unwatchall"}, "mesh",
                            R"(^mrf: no longer watching anything \([1-9])");
}

}
// NOLINTEND
