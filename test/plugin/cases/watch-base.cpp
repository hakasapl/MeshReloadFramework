// MRF_WatchBase: a change reloads what comes from the base, until MRF_UnwatchBase.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchBase(Run&)
{
    return testWatch({"watchbase {base}"}, {"unwatchbase {base}"}, "base", [](const std::string& step, const std::string& text, std::size_t) -> std::string {
        return has(text, "= true") ? std::string() : step + " returned: " + text;
    });
}

}
// NOLINTEND
