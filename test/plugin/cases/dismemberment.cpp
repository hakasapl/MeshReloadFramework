// A body part's limb model (NAM1), which no vanilla body part data sets: the case sets the head's and cuts the head off.
// Cutting a part off hides the actor's own skin partitions and loads no limb model; TES preloads it with the body part
// data's other models for the session, which a reload of it has to let go of and make again.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result dismemberment(Run& run)
{
    if (has(probe("held meshes\\sky\\stars.nif"), "AE only")) {
        return skip("the held probe is AE only");
    }

    const auto actor = selectActor(run, "dismemberment");
    if (!actor) {
        return skip("no actor nearby");
    }
    const auto dataMatch = groups(probe("bodyparts " + actor->id), R"(race data ([0-9A-F]{8}))");
    const auto data = dataMatch.empty() ? std::string() : dataMatch[1];
    if (data.empty() || data == "00000000") {
        return skip(actor->name + "'s race has no body part data");
    }
    const auto models = unusedModels();
    if (models.empty()) {
        return skip("no model that nothing shows to give the head");
    }
    const auto& limb = models.front();
    const auto set = invoke("setlimb " + data + "|head|" + recordPath(limb));
    const auto oldMatch = groups(set, R"(\(was (.*)\))");
    if (oldMatch.empty()) {
        return skip("no head part in " + data + ": " + set);
    }
    const auto old = oldMatch[1];
    const Finally cleanup {[&] { invoke({"setlimb " + data + "|head|" + old, "preloadbodyparts", "resurrect " + actor->id}); }};
    invoke("kill " + actor->id);
    sleep(2);
    invoke("decapitate " + actor->id);
    sleep(3);
    if (!has(probe("bodyparts " + actor->id), "limbs extra true")) {
        return skip(actor->name + " did not lose the head");
    }
    const auto held = probe("held " + limb);
    if (!has(held, "not loaded$")) {
        return fail("cutting the head off loaded its limb model: " + held);
    }
    // As at a load, which preloads it.
    invoke("preloadbodyparts");
    const auto preloaded = probe("held " + limb);
    if (!has(preloaded, "handles [1-9]")) {
        return fail("TES's preload of the body part data does not hold the limb model: " + preloaded);
    }
    const auto logStart = logCount();
    auto result = swap({limb}, "master " + limb);
    const auto retired = retiredLine(logStart, {limb});
    if (result.status == "pass" && retired) {
        return fail("the preload kept the old file: " + *retired);
    }
    if (result.status != "pass") {
        result.detail = "preloaded " + limb + ": " + result.detail;
        return result;
    }
    return pass(actor->name + " lost the head, which loaded no limb model; TES preloaded " + limb + ", and it reloaded: " + preloaded);
}

}
// NOLINTEND
