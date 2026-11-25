// The next projectile shows the new mesh.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result projectile(Run&)
{
    const auto spell = groups(probe("form " + std::string(Forms::FIREBOLT)), R"(projectile [0-9A-F]{8} (\S.+?\.nif) )");
    const auto path = spell.empty() ? std::string() : meshPath(spell[1]);
    if (path.empty()) {
        return skip("Firebolt has no projectile model");
    }

    invoke({"console sgtm 0.1", "cast " + std::string(Forms::FIREBOLT) + "|" + PLAYER});
    serve({path});
    invoke("cast " + std::string(Forms::FIREBOLT) + "|" + PLAYER);
    const auto after = waitProbe("find all|icemesh", [](const std::string& text) { return has(text, "count [1-9]"); }, 3);
    invoke("console sgtm 1");
    restore({path});
    if (!after) {
        return fail(path + ": the next projectile showed the old mesh");
    }
    return pass(path + ": the next projectile showed the new mesh");
}

}
// NOLINTEND
