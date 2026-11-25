// A dead actor's skeleton, from the beast skeleton.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skeletonDead(Run& run)
{
    const auto actor = selectActor(run, "skeleton-dead");
    if (!actor) {
        return skip("no actor nearby");
    }
    invoke("kill " + actor->id);
    sleep(3);
    auto result = swap({"meshes\\actors\\character\\character assets\\skeleton.nif", "meshes\\actors\\character\\character assets female\\skeleton_female.nif"}, "ref " + actor->id,
                       {.shows = [](const std::string& text) { return has(text, "'skeletonBeast"); }, .source = "meshes\\actors\\character\\character assets\\skeletonbeast.nif", .timeoutSeconds = 12});
    invoke("resurrect " + actor->id);
    return result;
}

}
// NOLINTEND
