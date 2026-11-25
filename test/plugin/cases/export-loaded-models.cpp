// MRF_ForEachLoadedModel lists the model a static nearby shows.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result exportLoadedModels(Run&)
{
    const auto found = findReference("STAT", 4096, "marker");
    if (!found) {
        return skip("no static nearby");
    }
    const auto text = probe("loaded " + found->path.substr(7));
    const auto total = groups(text, R"(total (\d+))");
    if (!total.empty() && std::stoi(total[1]) > 0 && text.find(found->path.substr(7)) != std::string::npos) {
        return pass(total[0] + ", lists " + found->path);
    }
    return fail("does not list " + found->path + ": " + text);
}

}
// NOLINTEND
