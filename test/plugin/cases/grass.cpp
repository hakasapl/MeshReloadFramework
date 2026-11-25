// A grass type the cells around show, from another grass type's model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result grass(Run&)
{
    std::vector<std::string> grass;
    for (const auto& line : probeLines("grass")) {
        if (const auto match = groups(line, R"(^\s+cell [0-9A-F]{8} (\S+\.nif))"); !match.empty() && !containsLine(grass, meshPath(match[1]))) {
            grass.push_back(meshPath(match[1]));
        }
    }
    if (grass.empty()) {
        return skip("no grass here");
    }
    return change({grass.front()}, "grass", {.source = spareFormPath("GRAS", "", grass.front()), .timeoutSeconds = 10});
}

}
// NOLINTEND
