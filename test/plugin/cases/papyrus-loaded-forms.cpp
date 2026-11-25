// MeshReloadFramework.MRF_GetLoadedModelForms names the base that shows a static nearby, and none for a path nothing shows.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result papyrusLoadedForms(Run&)
{
    const auto found = findReference("STAT", 4096, "marker");
    if (!found) {
        return skip("no static nearby");
    }
    // Without the leading meshes\, as MRF_ReloadMesh takes it.
    const auto owners = papyrusResult("MRF_GetLoadedModelForms", found->path.substr(7)).value_or("");
    if (!anyMatch(lines(owners), "^\\s+" + found->base + "$")) {
        return fail("MRF_GetLoadedModelForms(" + found->path + ") lacks " + found->base + ": " + owners);
    }
    const auto none = papyrusResult("MRF_GetLoadedModelForms", "mrftest\\nothing.nif").value_or("");
    if (!has(none, "total 0")) {
        return fail("a path nothing shows returned forms: " + none);
    }
    return pass(found->path + " is owned by " + found->base);
}

}
// NOLINTEND
