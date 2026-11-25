// Every vanilla addon node is a master particle system, which the 3D's addon attach skips (the particle system manager
// shows it). The case makes the addon node of an object nearby (a candle's flame, a chimney's smoke) an ordinary one with
// a model of its own, as a mod's would be: the attach clones that model under each value node for it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <array>

namespace MRFTest::Cases {
using namespace Harness;

Result addonNode(Run&)
{
    std::optional<std::array<std::string, 4>> found; // Reference, addon node, flags, model.
    for (const auto& line : probeLines("withaddons")) {
        if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) d=\d+ addon ([0-9A-F]{8}) flags ([0-9A-F]{2}) model (\S.*)$)"); !match.empty()) {
            found = std::array {match[1], match[2], match[3], match[4]};
            break;
        }
    }
    if (!found) {
        return skip("no object with an addon node nearby: " + probe("withaddons"));
    }
    const auto models = unusedModels();
    if (models.empty()) {
        return skip("no model that nothing shows to give the addon node");
    }
    const auto& model = models.front();
    const auto& [id, addon, flags, oldModel] = *found;
    const auto what = "find " + id + "|icemesh";
    const Finally cleanup {[&] {
        // Every reference that shows the addon node attached the model: their 3D is built again with the flame's master.
        std::vector<std::string> commands {"setmodel " + addon + "|" + oldModel, "addonflags " + addon + "|" + flags};
        for (const auto& line : probeLines("addonrefs " + addon)) {
            if (const auto match = groups(line, R"(^\s+([0-9A-F]{8}) attached)"); !match.empty()) {
                commands.push_back("ref " + match[1]);
            }
        }
        invoke(commands);
        sleep(1);
    }};
    invoke({"setmodel " + addon + "|" + recordPath(model), "addonflags " + addon + "|00", "ref " + id});
    const auto attached = "form " + addon + " flags 00 model .+ children [1-9]";
    if (!waitProbe("addons " + id, [&](const std::string& text) { return has(text, attached); })) {
        return fail("reloaded with an ordinary addon node, " + id + " attached nothing under it: " + probe("addons " + id));
    }
    auto byPath = swap({model}, what);
    if (byPath.status != "pass") {
        byPath.detail = "by path: " + byPath.detail;
        return byPath;
    }
    auto byBase = swap({model}, what, {.reload = {"base " + addon}});
    if (byBase.status != "pass") {
        byBase.detail = "by the addon node: " + byBase.detail;
        return byBase;
    }
    return pass(id + ", addon node " + addon + " with " + model + ", by path and by the addon node");
}

}
// NOLINTEND
