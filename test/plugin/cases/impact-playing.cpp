// A playing impact particle shows the new mesh: one placed at the player as an impact places it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result impactPlaying(Run&)
{
    const std::string path = "meshes\\effects\\impacteffects\\impactarrowdust01.nif";
    invoke("spawnparticle " + path + "|20");
    if (!waitProbe("particles", [](const std::string& text) { return has(text, "particle 0x"); }, 3)) {
        return skip("no particle playing");
    }
    serve({path});
    const auto playing = waitProbe("particles icemesh", [](const std::string& text) { return has(text, "named [1-9]"); }, 3);
    restore({path});
    if (!playing) {
        return fail(path + ": the playing particle kept the old mesh: " + probe("particles icemesh"));
    }
    return pass(path + ": the playing particle showed the new mesh");
}

}
// NOLINTEND
