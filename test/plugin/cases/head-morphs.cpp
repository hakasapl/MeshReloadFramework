// A head part's morphs load through the face morph database. Reloading one has the player's head built again and the
// database read the file again: a new entry, and a new face node.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result headMorphs(Run&)
{
    std::string morph;
    for (const auto& line : probeLines("headparts " + PLAYER)) {
        if (const auto match = groups(line, R"(morph 1 [0-9A-F]{8} (\S.+\.tri)$)"); !match.empty()) {
            morph = meshPath(match[1]);
            break;
        }
    }
    if (morph.empty()) {
        return skip("the player's head parts have no morph file");
    }
    const auto entry = probe("trientry " + morph);
    if (has(entry, " none$")) {
        return skip(morph + " is not loaded: " + entry);
    }
    const std::string entryPattern = R"(tri entry .+? (0x[0-9a-f]+) state)";
    const auto oldMatch = groups(entry, entryPattern);
    const auto old = oldMatch.empty() ? std::string() : oldMatch[1];
    const auto face = probe("face " + PLAYER);
    invoke("mesh " + morph);
    const auto after = waitProbe("trientry " + morph, [&](const std::string& text) {
        const auto match = groups(text, entryPattern);
        return !match.empty() && !equalsIgnoreCase(match[1], old);
    }, 6);
    const auto newFace = probe("face " + PLAYER);
    if (!after) {
        return fail("the face morph database kept its entry: " + probe("trientry " + morph));
    }
    if (equalsIgnoreCase(newFace, face)) {
        return fail("the head was not built again");
    }
    return pass(morph + " read again");
}

}
// NOLINTEND
