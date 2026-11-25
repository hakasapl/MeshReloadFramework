// A dead body through a skeleton reload, measured from the reference, which the reload does not move: it comes back
// dead, lying where it lay.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <array>
#include <cmath>

namespace MRFTest::Cases {
using namespace Harness;

namespace {
using Vector = std::array<double, 3>;

const std::string POSE = R"(at (\S+) (\S+) (\S+) \(reference at (\S+) (\S+) (\S+),.* dead (\w+)\))";

// The head bone's offset from the reference.
std::optional<Vector> offsetOf(const std::string& text)
{
    const auto match = groups(text, POSE);
    if (match.empty()) {
        return std::nullopt;
    }
    return Vector {std::stod(match[1]) - std::stod(match[4]), std::stod(match[2]) - std::stod(match[5]), std::stod(match[3]) - std::stod(match[6])};
}

double distance(const Vector& a, const Vector& b)
{
    return std::sqrt(std::pow(a[0] - b[0], 2) + std::pow(a[1] - b[1], 2) + std::pow(a[2] - b[2], 2));
}
}

Result skeletonDeadPose(Run& run)
{
    const std::string bone = "NPC Head [Head]";
    // An actor that dies and falls: an essential one only kneels, so up to three are tried.
    std::optional<ActorInfo> actor;
    for (int attempt = 0; attempt < 3; attempt++) {
        const auto candidate = selectActor(run, "skeleton-dead-pose");
        if (!candidate) {
            break;
        }
        // Killed in its ragdoll: knocked down first, as a dead body lies (a kill alone leaves it standing).
        invoke("knock " + candidate->id + "|2");
        sleep(0.5);
        invoke("kill " + candidate->id);
        sleep(4);
        const auto text = probe("bone " + candidate->id + "|" + bone);
        const auto match = groups(text, POSE);
        if (!match.empty() && equalsIgnoreCase(match[7], "true") && std::stod(match[3]) - std::stod(match[6]) < 60) {
            actor = candidate;
            break;
        }
        invoke("resurrect " + candidate->id);
    }
    if (!actor) {
        return skip("no actor nearby died and fell");
    }
    // The body at rest: a ragdoll can slide or roll for a while, which is not the reload's doing.
    std::optional<Vector> was;
    std::string before;
    for (int attempt = 0; attempt < 10; attempt++) {
        before = probe("bone " + actor->id + "|" + bone);
        const auto now = offsetOf(before);
        if (!now) {
            break;
        }
        if (was && distance(*now, *was) < 1) {
            break;
        }
        was = now;
        sleep(1);
    }
    was = offsetOf(before);
    const bool isDead = has(before, R"(dead True\))");
    if (!was || !isDead || (*was)[2] > 60) {
        invoke("resurrect " + actor->id);
        return skip(actor->name + " did not die and fall (an essential actor kneels): " + before);
    }
    const auto rootMatch = groups(before, R"(bone (0x[0-9a-f]+))");
    const auto root = rootMatch.empty() ? std::string() : rootMatch[1];
    invoke({"mesh meshes\\actors\\character\\character assets\\skeleton.nif", "mesh meshes\\actors\\character\\character assets female\\skeleton_female.nif"});
    const auto after = waitProbe("bone " + actor->id + "|" + bone, [&](const std::string& text) {
        const auto match = groups(text, R"(bone (0x[0-9a-f]+))");
        return !match.empty() && !equalsIgnoreCase(match[1], root);
    }, 6);
    // At rest again: a new ragdoll that did not get the old one's havok state would fall from the new skeleton's pose.
    std::optional<Vector> last;
    std::string settled;
    for (int attempt = 0; attempt < 10; attempt++) {
        sleep(1);
        settled = probe("bone " + actor->id + "|" + bone);
        const auto now = offsetOf(settled);
        if (!now) {
            break;
        }
        if (last && distance(*now, *last) < 1) {
            break;
        }
        last = now;
    }
    invoke("resurrect " + actor->id);
    if (!after) {
        return fail("the skeleton did not reload: " + before);
    }
    const auto now = offsetOf(settled);
    if (!now) {
        return fail("no head bone after the reload: " + settled);
    }
    // It has to stay dead, lying where it lay.
    const double moved = distance(*now, *was);
    if (!has(settled, R"(dead True\))")) {
        return fail("the body came back alive: " + settled);
    }
    if ((*now)[2] > 60) {
        return fail("the body came back standing: " + settled);
    }
    if (moved > 20) {
        return fail(actor->name + " lies again, shifted: moved " + number(moved) + " units from where it lay");
    }
    return pass(actor->name + " kept its pose: moved " + number(moved) + " units from its reference");
}

}
// NOLINTEND
