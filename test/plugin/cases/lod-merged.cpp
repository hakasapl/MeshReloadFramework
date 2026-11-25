// A .bto is generated from LOD meshes and keeps what was merged into it: a reload of a mesh leaves the loaded blocks as
// they are, and only a .bto generated again and reloaded shows a change.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lodMerged(Run&)
{
    std::optional<LodBlock> block;
    for (auto& each : lodBlocks()) {
        if (each.hasObjects) {
            block = each;
            break;
        }
    }
    if (!block) {
        return skip("no object LOD block loaded");
    }
    const auto found = findReference("STAT", 4096, SUBJECT_EXCLUDE);
    if (!found) {
        return skip("no static nearby");
    }
    const auto before = probe(block->probe);
    invoke("mesh " + found->path);
    sleep(2);
    const auto after = probe(block->probe);
    if (!equalsIgnoreCase(after, before)) {
        return fail("a reload of " + found->path + " changed " + block->objects + ": " + before + " -> " + after);
    }
    return pass(block->objects + " kept as it was through a reload of " + found->path);
}

}
// NOLINTEND
