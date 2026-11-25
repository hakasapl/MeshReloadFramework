// An effect shader's addon models on the player.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result shaderAddons(Run&)
{
    for (const auto& line : probeLines("shaders")) {
        if (!has(line, R"(^\s+[0-9A-F]{8} debris [0-9A-F]{8} \S+\.nif)")) {
            continue;
        }
        const auto fields = groups(trim(line), R"(^(\S+))");
        const auto id = fields.at(1);
        std::vector<std::string> paths;
        for (const auto& path : allGroups(trim(line), R"((\S+\.nif)(?=\s|$))")) {
            if (std::ranges::find(paths, meshPath(path)) == paths.end()) {
                paths.push_back(meshPath(path));
            }
        }
        invoke("console player.pms " + id);
        if (!waitProbe("effects shader " + id, [](const std::string& text) { return has(text, "addons [1-9]"); }, 5)) {
            invoke("console player.sms " + id);
            return skip("shader " + id + " shows no addon models");
        }
        auto result = swap(paths, "effects shader " + id, {.shows = showsIceMesh});
        invoke("console player.sms " + id);
        return result;
    }
    return skip("no effect shader with addon models");
}

}
// NOLINTEND
