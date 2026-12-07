// A follower keeps following the player once it reloaded, its skeleton with it: the reload of an actor's whole 3D takes
// its character controller out of the havok world, and an actor whose controller stays out walks in place.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

#include <array>
#include <cmath>
#include <format>

namespace MRFTest::Cases {
using namespace Harness;

Result skeletonFollowing(Run&)
{
    // Two places in Whiterun a follower walks between in a few seconds: where the save starts, and up the street.
    using Place = std::array<int, 3>;
    constexpr Place HERE {19487, -7458, -3632};
    constexpr Place THERE {20717, -6873, -3594};
    constexpr double WALK_SECONDS = 25; // It takes 5 to 14.

    const auto position = groups(probe("state"), R"(pos (-?\d+) (-?\d+) (-?\d+))");
    if (position.empty() || std::hypot(std::stod(position[1]) - HERE[0], std::stod(position[2]) - HERE[1]) > 3000) {
        return skip("the player is not where the save of the cases starts: " + probe("state"));
    }
    const auto goTo = [](const Place& place) {
        invoke({std::format("console player.setpos x {}", place[0]), std::format("console player.setpos y {}", place[1]),
                std::format("console player.setpos z {}", place[2])});
    };

    goTo(HERE);
    const auto follower = placeActor(Forms::FOLLOWER);
    if (!follower) {
        return skip("the follower did not appear");
    }
    const Finally cleanup {[&] {
        invoke("recruit");
        sleep(1);
        invoke("console " + follower->id + ".disable");
        goTo({std::stoi(position[1]), std::stoi(position[2]), std::stoi(position[3]) + 10});
        sleep(2);
    }};
    const auto what = "following " + follower->id;
    invoke("recruit " + follower->id);
    if (!waitProbe(what, [](const std::string& text) { return has(text, "teammate true"); })) {
        return skip("the placed actor did not become a follower: " + probe(what));
    }
    const auto comesTo = [&](const Place& place) {
        goTo(place);
        return waitProbe(what, [](const std::string& text) { return !has(text, R"(distance \d{1,3} )"); }).has_value()
            && waitProbe(what, [](const std::string& text) { return has(text, R"(distance [12]?\d?\d )"); }, WALK_SECONDS).has_value();
    };
    if (!comesTo(THERE)) {
        return skip("the follower does not follow here before any reload: " + probe(what));
    }

    invoke("donereset");
    invoke("ref " + follower->id);
    if (!waitProbe("done", [&](const std::string& text) { return hasLine(text, "reference " + follower->id); }, 8)) {
        return fail("the reload was not reported done: " + probe("done"));
    }
    const auto after = probe(what);
    if (!has(after, "havok true controller in world true")) {
        return fail("the reloaded follower's character controller is not in the havok world: " + after);
    }
    if (!comesTo(HERE)) {
        return fail("the reloaded follower does not follow: " + probe(what));
    }
    return pass("the follower came along before the reload and after it");
}

}
// NOLINTEND
