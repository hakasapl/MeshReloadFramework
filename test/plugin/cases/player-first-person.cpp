// The weapon in first person, as a first-person armor part is skinned to the first-person skeleton and takes no other
// mesh.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result playerFirstPerson(Run&)
{
    const auto part = equippedPart(Forms::IRON_SWORD, R"(\\weapons\\iron\\)");
    invoke("camera first");
    sleep(2);
    auto result = swap({part}, "find " + PLAYER + "|icemesh", {.shows = [](const std::string& text) { return has(text, "1st [1-9]"); }});
    invoke("camera third");
    return result;
}

}
// NOLINTEND
