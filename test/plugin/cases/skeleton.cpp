// A living actor's skeleton, from the beast skeleton.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skeleton(Run& run)
{
    const auto actor = selectActor(run, "skeleton");
    if (!actor) {
        return skip("no actor nearby");
    }
    return swap({"meshes\\actors\\character\\character assets\\skeleton.nif", "meshes\\actors\\character\\character assets female\\skeleton_female.nif"}, "ref " + actor->id,
                {.shows = [](const std::string& text) { return has(text, "'skeletonBeast"); }, .source = "meshes\\actors\\character\\character assets\\skeletonbeast.nif", .timeoutSeconds = 8});
}

}
// NOLINTEND
