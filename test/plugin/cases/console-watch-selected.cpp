// mrf watch and mrf unwatch with the reference selected.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleWatchSelected(Run&)
{
    return testConsoleWatch({"console prid {id}", "consoletype mrf watch"}, {"console prid {id}", "consoletype mrf unwatch"}, "reference");
}

}
// NOLINTEND
