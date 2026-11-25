// MRF_WatchMesh: a change of the watched loose file reloads everything that shows it, until MRF_UnwatchMesh.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result watchMesh(Run&)
{
    return testWatch({"watch {path}"}, {"unwatch {path}"}, "mesh", [](const std::string& step, const std::string& text, std::size_t) -> std::string {
        return has(text, "= true") ? std::string() : step + " returned: " + text;
    });
}

}
// NOLINTEND
