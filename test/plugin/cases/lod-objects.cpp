// An object LOD block (.bto), from another block.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result lodObjects(Run&)
{
    std::vector<LodBlock> blocks;
    for (auto& block : lodBlocks()) {
        if (block.hasObjects) {
            blocks.push_back(block);
        }
    }
    if (blocks.size() < 2) {
        return skip("fewer than two level 4 object LOD blocks loaded");
    }
    return change({blocks[0].objects}, blocks[0].probe, {.source = blocks[1].objects, .comparePointers = true, .timeoutSeconds = 10});
}

}
// NOLINTEND
