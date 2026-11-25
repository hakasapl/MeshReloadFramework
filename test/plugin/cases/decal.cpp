// A decal on a static moves to its new mesh: put on the new 3D as a game load puts a saved one. A static that real
// impacts left decals on; Firebolt scorches a few statics near the player if none has one.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result decal(Run&)
{
    const auto findOwner = []() -> std::optional<std::pair<std::string, std::string>> {
        for (const auto& line : probeLines("decalowners")) {
            if (const auto match = groups(line, R"(owner ([0-9A-F]{8}) decals \d+ STAT (\S.+\.nif)$)"); !match.empty()) {
                return std::pair {match[1], meshPath(match[2])};
            }
        }
        return std::nullopt;
    };
    auto owner = findOwner();
    if (!owner) {
        auto statics = findReferences("STAT", 2000, "marker|fx|water|lod", 40);
        if (statics.size() > 6) {
            statics.resize(6);
        }
        for (const auto& candidate : statics) {
            invoke("cast " + std::string(Forms::FIREBOLT) + "|" + candidate.id);
            sleep(1.5);
            owner = findOwner();
            if (owner) {
                break;
            }
        }
    }
    if (!owner) {
        return skip("no static has a decal: " + join(probeLines("decalowners"), "; "));
    }
    const auto& [id, path] = *owner;
    // The same bytes again, so the decal reaches the same faces of the new 3D.
    const auto before = probe("decals " + id);
    const auto rootMatch = groups(before, R"(root (\S+))");
    const auto oldRoot = rootMatch.empty() ? std::string() : rootMatch[1];
    invoke("mesh " + path);
    auto after = waitProbe("decals " + id, [&](const std::string& text) {
        const auto match = groups(text, R"(root (\S+))");
        return !match.empty() && !equalsIgnoreCase(match[1], oldRoot) && has(text, "on [1-9]");
    }, 4).value_or(probe("decals " + id));
    if (const auto match = groups(after, R"(root (\S+))"); !match.empty() && equalsIgnoreCase(match[1], oldRoot)) {
        return fail(path + ": the static did not reload: " + after);
    }
    if (!has(after, "on [1-9]")) {
        return fail(path + ": the decal went away with the old 3D: before " + before + ", after " + after);
    }
    return pass(path + ": the decal is on the new 3D (before " + before + ", after " + after + ")");
}

}
// NOLINTEND
