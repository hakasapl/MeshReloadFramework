// A master particle system (a candle flame, chimney smoke), from another master's model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result masterParticles(Run&)
{
    std::vector<std::string> rows;
    std::vector<std::string> all;
    for (const auto& line : probeLines("masters")) {
        if (has(line, "emitters [1-9]")) {
            rows.push_back(line);
        }
        if (const auto match = groups(line, R"(index \d+ (\S+\.nif) )"); !match.empty()) {
            all.push_back(meshPath(match[1]));
        }
    }
    if (rows.empty()) {
        return skip("no master particle system with emitters nearby");
    }
    const auto path = meshPath(groups(rows.front(), R"(index \d+ (\S+\.nif) )").at(1));
    // A master is its model's root, named as the file: the source's name on it shows the new model.
    const auto source = std::ranges::find_if(all, [&](const std::string& each) { return !equalsIgnoreCase(each, path); });
    if (source == all.end()) {
        return skip("no other master particle system to take the model from");
    }
    const auto sourceName = escape("'" + source->substr(source->find_last_of('\\') + 1));
    auto result = swap({path}, "master " + path, {.shows = [=](const std::string& text) { return has(text, sourceName); }, .source = *source});
    if (result.status == "fail") {
        result.detail += "; " + probe("masterholders " + path);
    }
    result.detail = path + " from " + *source + ": " + result.detail;
    return result;
}

}
// NOLINTEND
