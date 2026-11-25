// mrf watch <reference form ID> and mrf unwatch <reference form ID>.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchReference(Run&)
{
    return testConsoleWatch({"consoletype mrf watch {id}"}, {"consoletype mrf unwatch {id}"}, "reference");
}

}
// NOLINTEND
