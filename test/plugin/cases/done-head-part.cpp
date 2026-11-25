// A head part is requested again a few frames later, once the old head let go of it: done waits for that.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result doneHeadPart(Run&)
{
    std::string hair;
    for (const auto& line : probeLines("headparts " + PLAYER)) {
        if (const auto match = groups(line, R"(type 3 (\S.+\.nif)$)"); !match.empty()) {
            hair = meshPath(match[1]);
            break;
        }
    }
    if (hair.empty()) {
        return skip("the player has no hair part");
    }
    const auto source = spareFormPath("HDPT", "hair", hair);
    return testDone(hair, "face " + PLAYER, {"mesh " + hair}, "path " + hair,
                    {.event = "MRF_MeshReloaded|" + hair + "|00000000",
                     .source = source,
                     .shows = [](const std::string& text, const std::string& before) { return !equalsIgnoreCase(content(text), content(before)); }});
}

}
// NOLINTEND
