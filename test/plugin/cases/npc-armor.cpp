// An actor's armor part, from another armor addon's model of the same kind.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result npcArmor(Run& run)
{
    // The torso first: most armor sets have another torso model of the kind, fewer have another helmet. An actor whose
    // part has no other model like it (a dress) leaves the next one to try.
    std::vector<std::string> tried;
    for (const auto& actor : actors()) {
        if (!actor.isHigh || !actor.has3D || !actor.hasFace || actor.isChild || isUsed(run, actor.id) || actor.name.empty()) {
            continue;
        }
        std::vector<std::string> parts;
        for (const auto& path : partPaths("ref " + actor.id)) {
            if (has(path, R"(\\(armor|clothes)\\)")) {
                parts.push_back(path);
            }
        }
        std::vector<std::string> ordered;
        for (const auto& path : parts) {
            if (has(path, "cuirass|body|outfit|robes|torso")) {
                ordered.push_back(path);
            }
        }
        ordered.insert(ordered.end(), parts.begin(), parts.end());
        if (ordered.empty()) {
            tried.push_back(actor.name + " wears no armor part");
            continue;
        }
        const auto& part = ordered.front();
        const auto map = armorSource(part);
        if (map.empty()) {
            tried.push_back("no other armor model like " + part);
            continue;
        }
        std::vector<std::string> paths;
        for (const auto& [path, source] : map) {
            paths.push_back(path);
        }
        auto result = change(paths, "ref " + actor.id, {.timeoutSeconds = 8, .sources = map});
        result.detail = actor.name + " " + part + " from " + map.begin()->second + ": " + result.detail;
        return result;
    }
    return skip(tried.empty() ? std::string("no actor nearby") : join(tried, "; "));
}

}
// NOLINTEND
