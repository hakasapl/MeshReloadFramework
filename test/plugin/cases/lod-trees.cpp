// A tree LOD block (.btt), from another block.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lodTrees(Run&)
{
    std::vector<LodBlock> blocks;
    for (auto& block : lodBlocks()) {
        if (block.hasTrees) {
            blocks.push_back(block);
        }
    }
    if (blocks.size() < 2) {
        return skip("fewer than two level 4 tree LOD blocks loaded");
    }
    // Compared by what the block shows: a new block can come back at the old one's address.
    return change({blocks[0].trees}, blocks[0].probe, {.source = blocks[1].trees, .timeoutSeconds = 10});
}

}
// NOLINTEND
