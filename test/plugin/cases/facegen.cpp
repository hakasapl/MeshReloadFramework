// An actor's facegen head, from a copy of it with a texture path changed by one letter.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result facegen(Run& run)
{
    const auto actor = selectActor(run, "facegen", true);
    if (!actor) {
        return skip("no actor nearby");
    }
    const auto match = groups(probe("headparts " + actor->id), R"(facegen (\S+\.nif))");
    const auto facegen = match.empty() ? std::string() : match[1];
    const auto edit = facegen.empty() ? std::nullopt : editTexturePath(facegen);
    if (!edit) {
        return skip(facegen + " has no texture path");
    }

    const auto marker = edit->marker;
    auto result = swap({facegen}, "face " + actor->id,
                       {.shows = [=](const std::string& text) { return contains(text, marker); }, .source = "file:" + edit->file});
    result.detail = actor->name + " " + facegen + ": " + result.detail;
    return result;
}

}
// NOLINTEND
