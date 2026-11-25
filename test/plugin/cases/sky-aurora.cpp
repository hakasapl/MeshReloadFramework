// The aurora, under a weather that has one, at night.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result skyAurora(Run&)
{
    const auto weather = groups(probe("sky"), R"(weather ([0-9A-F]{8}))");
    std::vector<std::pair<std::string, std::string>> auroras; // Weather, model.
    for (const auto& line : probeLines("weathers")) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) flags \S+ (.+)$)"); !match.empty()) {
            auroras.emplace_back(match[1], meshPath(match[2]));
        }
    }
    const auto aurora = std::ranges::find_if(auroras, [](const auto& each) { return equalsIgnoreCase(each.first, Forms::AURORA_WEATHER); });
    const auto source = aurora == auroras.end() ? auroras.end()
                                                : std::ranges::find_if(auroras, [&](const auto& each) { return !equalsIgnoreCase(each.second, aurora->second); });
    if (aurora == auroras.end() || source == auroras.end()) {
        return skip("no two aurora models");
    }
    invoke({"console fw " + aurora->first, "console set gamehour to 23"});
    sleep(5);
    auto result = change({aurora->second}, "sky", {.source = source->second});
    invoke({"console fw " + (weather.empty() ? std::string() : weather[1]), "console set gamehour to 12"});
    return result;
}

}
// NOLINTEND
