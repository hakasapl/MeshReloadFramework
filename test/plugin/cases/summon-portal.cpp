// A summon portal: the one playing and the next one show the new art.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result summonPortal(Run&)
{
    const auto conjure = [] { invoke("cast " + std::string(Forms::CONJURE_FAMILIAR) + "|" + PLAYER); };
    // The familiar comes at a navmesh point in front of the caster that it can see (1.7.99 0x1405E3A10): the casts are
    // made from where the player stands, then from where NPCs stand, facing four ways, until one has room. The portal
    // plays for a moment, which the probe catches within its wait.
    std::vector<std::string> spots {""};
    for (const auto& actor : actors()) {
        if (actor.has3D && actor.isHigh && !actor.isChild && spots.size() < 4) {
            spots.push_back(actor.id);
        }
    }
    std::string line;
    for (const auto& spot : spots) {
        if (!spot.empty()) {
            invoke("console player.moveto " + spot);
            sleep(1);
        }
        for (const int heading : {0, 90, 180, 270}) {
            if (!spot.empty() || heading != 0) {
                invoke(std::format("console player.setangle z {}", heading));
            }
            conjure();
            const auto found = waitProbe("effects summon", [](const std::string& text) { return has(text, R"(summon art [0-9A-F]{8} \S)"); }, 3);
            for (const auto& each : lines(found.value_or(""))) {
                if (has(each, R"(summon art [0-9A-F]{8} \S)")) {
                    line = each;
                    break;
                }
            }
            if (!line.empty()) {
                break;
            }
        }
        if (!line.empty()) {
            break;
        }
    }
    if (line.empty()) {
        return skip("no summon portal playing");
    }
    const auto path = meshPath(groups(line, R"(summon art [0-9A-F]{8} (\S.+?\.nif) )").at(1));
    // A portal already playing keeps its 3D; one still cloning, and the next ones, get the new art.
    serve({path});
    const bool isPlaying = waitProbe("effects summon", showsIceMesh, 2).has_value();
    sleep(3);
    conjure();
    const auto next = waitProbe("effects summon", showsIceMesh, 3);
    restore({path});
    if (!isPlaying) {
        return fail(path + ": the playing portal kept the old mesh");
    }
    if (!next) {
        return fail(path + ": the next portal showed the old mesh");
    }
    return pass(path + ": the playing portal and the next one showed the new mesh");
}

}
// NOLINTEND
