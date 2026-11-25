// Generated water (lakes, sea): the water system builds it again from the new template.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result generatedWater(Run&)
{
    if (!anyMatch(probeLines("water"), "temp=True")) {
        return skip("no generated water here");
    }
    // The generation makes new references, so the check looks for the source's shape on them.
    return checkWater(swap({"meshes\\water\\defaultproceduralwater.nif"}, "water",
                           {.shows = [](const std::string& text) { return has(text, R"(temp=True.*\[Water2048)"); },
                            .source = "meshes\\water\\water2048.nif",
                            .timeoutSeconds = 10}));
}

}
// NOLINTEND
