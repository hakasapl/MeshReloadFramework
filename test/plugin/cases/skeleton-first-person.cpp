// The player's first-person skeleton, from the beast skeleton (whose tail shows it).
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result skeletonFirstPerson(Run&)
{
    return swap({"meshes\\actors\\character\\_1stperson\\skeleton.nif"}, "find " + PLAYER + "|tail",
                {.shows = [](const std::string& text) { return has(text, "1st [1-9]"); },
                 .source = "meshes\\actors\\character\\character assets\\skeletonbeast.nif",
                 .timeoutSeconds = 8});
}

}
// NOLINTEND
