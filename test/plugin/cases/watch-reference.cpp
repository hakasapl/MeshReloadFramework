// MRF_WatchReference: a change reloads only that reference, until MRF_UnwatchReference.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchReference(Run&)
{
    return testWatch({"watchref {id}"}, {"unwatchref {id}"}, "reference", [](const std::string& step, const std::string& text, std::size_t) -> std::string {
        return has(text, "= true") ? std::string() : step + " returned: " + text;
    });
}

}
// NOLINTEND
