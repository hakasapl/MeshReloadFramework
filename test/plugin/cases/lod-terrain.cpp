// A terrain LOD block (.btr), from another block.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lodTerrain(Run&)
{
    std::vector<LodBlock> blocks;
    for (auto& block : lodBlocks()) {
        if (block.hasTerrain) {
            blocks.push_back(block);
        }
    }
    if (blocks.size() < 2) {
        return skip("fewer than two level 4 terrain LOD blocks loaded");
    }
    return change({blocks[0].terrain}, blocks[0].probe, {.source = blocks[1].terrain, .comparePointers = true, .timeoutSeconds = 10});
}

}
// NOLINTEND
