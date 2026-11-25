// Watched by its form ID, unwatched as the selected reference: the same watch.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result consoleUnwatchSelected(Run&)
{
    return testConsoleWatch({"consoletype mrf watch {id}"}, {"console prid {id}", "consoletype mrf unwatch"}, "reference");
}

}
// NOLINTEND
