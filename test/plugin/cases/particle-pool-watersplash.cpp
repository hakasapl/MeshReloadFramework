// The pool fills its splash entry with the first splash.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result particlePoolWatersplash(Run&)
{
    if (!has(probe("poolpaths"), "watersplash")) {
        return skip("the pool holds no splash yet");
    }
    return change({"meshes\\effects\\watersplash.nif"}, "poolpaths", {.source = REPLACEMENT});
}

}
// NOLINTEND
