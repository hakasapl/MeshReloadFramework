// A debris piece already falling shows the new mesh, where the old one was.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result debris(Run&)
{
    const auto source = modelForm("MISC", "clutter\\common");
    if (!source) {
        return skip("no clutter model with a body");
    }
    const auto spawned = invoke("spawndebris " + source->path + "|30");
    if (!waitProbe("debris", [](const std::string& text) { return has(text, "killed False"); }, 3)) {
        return skip("no debris playing: " + spawned);
    }
    serve({source->path});
    const auto playing = waitProbe("debris icemesh", [](const std::string& text) { return has(text, R"(killed False age \S+ named [1-9])"); }, 3);
    restore({source->path});
    if (!playing) {
        return fail(source->path + ": the debris kept the old mesh: " + probe("debris icemesh"));
    }
    return pass(source->path + ": the debris showed the new mesh");
}

}
// NOLINTEND
