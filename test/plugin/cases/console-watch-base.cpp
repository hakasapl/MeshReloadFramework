// mrf watch <base form ID> and mrf unwatch <base form ID>.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchBase(Run&)
{
    return testConsoleWatch({"consoletype mrf watch {base}"}, {"consoletype mrf unwatch {base}"}, "base");
}

}
// NOLINTEND
