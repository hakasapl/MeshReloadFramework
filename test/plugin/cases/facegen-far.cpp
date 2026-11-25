// An actor too far away to have high process data gets its head built again, and keeps it once close.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result facegenFar(Run& run)
{
    const auto actor = selectActor(run, "facegen-far", true);
    if (!actor) {
        return skip("no actor nearby");
    }
    const auto match = groups(probe("headparts " + actor->id), R"(facegen (\S+\.nif))");
    const auto facegen = match.empty() ? std::string() : match[1];
    const auto edit = facegen.empty() ? std::nullopt : editTexturePath(facegen);
    if (!edit) {
        return skip(facegen + " has no texture path");
    }

    invoke("movemiddle " + actor->id);
    serve({facegen}, "file:" + edit->file);
    sleep(2);
    const auto& marker = edit->marker;
    const bool isFar = contains(probe("face " + actor->id), marker);
    invoke("movehigh " + actor->id);
    const auto nearHead = waitProbe("face " + actor->id, [&](const std::string& text) { return contains(text, marker); }, 8);
    restore({facegen});
    if (!isFar) {
        return fail(actor->name + " kept the old head while far away");
    }
    if (!nearHead) {
        return fail(actor->name + " kept the old head after coming close");
    }
    return pass(actor->name + ": new head while far away and after coming close");
}

}
// NOLINTEND
