// TES preloads the always-loaded addon nodes for the session; no vanilla addon node is one. The case gives one that no
// loaded reference shows a model of its own and the flag, and has TES preload again, as a load does. A reload has to let
// go of that preload and make it again for the new file to load.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result addonAlwaysLoaded(Run&)
{
    if (has(probe("held meshes\\sky\\stars.nif"), "AE only")) {
        return skip("the held probe is AE only");
    }

    std::optional<Form> addon;
    for (auto& form : forms("ADDN")) {
        if (probeLines("addonrefs " + form.id).size() == 1) {
            addon = form;
            break;
        }
    }
    if (!addon) {
        return skip("every addon node with a model is shown nearby");
    }
    const auto models = unusedModels();
    if (models.empty()) {
        return skip("no model that nothing shows to give the addon node");
    }
    const auto& model = models.back();
    std::string flags;
    const Finally cleanup {[&] {
        std::vector<std::string> commands {"setmodel " + addon->id + "|" + recordPath(addon->path)};
        if (!flags.empty()) {
            commands.push_back("addonflags " + addon->id + "|" + flags);
        }
        commands.push_back("preloadalways");
        commands.push_back("mesh " + model);
        invoke(commands);
    }};
    const auto set = invoke({"setmodel " + addon->id + "|" + recordPath(model), "addonflags " + addon->id + "|02", "preloadalways"});
    if (const auto match = groups(set, R"(flags 02 \(was ([0-9A-F]{2})\))"); !match.empty()) {
        flags = match[1];
    }
    const auto held = probe("held " + model);
    if (!has(held, "handles [1-9]")) {
        return fail("TES's preload does not hold the addon node's model: " + held);
    }
    const auto logStart = logCount();
    for (const std::string how : {"by path", "by the addon node"}) {
        SwapOptions options;
        if (how != "by path") {
            options.reload = {"base " + addon->id};
        }
        auto result = swap({model}, "master " + model, options);
        if (result.status != "pass") {
            result.detail = how + ": " + result.detail;
            return result;
        }
    }
    if (const auto retired = retiredLine(logStart, {model})) {
        return fail("the preload kept the old file: " + *retired);
    }
    return pass("addon node " + addon->id + " with " + model + ", by path and by the addon node; " + held);
}

}
// NOLINTEND
