// An explosion already playing and the next one show the new mesh.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result explosion(Run&)
{
    const auto form = groups(probe("form " + std::string(Forms::EXPLOSION)), R"(model (\S.+\.nif))");
    const auto path = form.empty() ? std::string() : meshPath(form[1]);
    if (path.empty()) {
        return skip("the explosion has no model");
    }
    invoke({"console sgtm 0.05", "console player.placeatme " + std::string(Forms::EXPLOSION)});
    sleep(0.5);
    serve({path});
    const auto playing = waitProbe("find all|icemesh", [](const std::string& text) { return has(text, "count [1-9]"); }, 2);
    invoke("console sgtm 1");
    sleep(4);
    invoke({"console sgtm 0.05", "console player.placeatme " + std::string(Forms::EXPLOSION)});
    const auto after = waitProbe("find all|icemesh", [](const std::string& text) { return has(text, "count [1-9]"); }, 3);
    invoke("console sgtm 1");
    sleep(3);
    restore({path});
    if (!playing) {
        return fail(path + ": the playing explosion kept the old mesh");
    }
    if (!after) {
        return fail(path + ": the next explosion showed the old mesh");
    }
    return pass(path + ": the playing explosion and the next one showed the new mesh");
}

}
// NOLINTEND
