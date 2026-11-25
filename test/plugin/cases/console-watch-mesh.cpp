// mrf watch <path> and mrf unwatch <path>, typed in the console.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchMesh(Run&)
{
    return testConsoleWatch({"consoletype mrf watch {path}"}, {"consoletype mrf unwatch {path}"}, "mesh");
}

}
// NOLINTEND
