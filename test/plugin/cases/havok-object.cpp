// Clutter that physics moved stays where it came to rest, at the same angle, when its 3D is reloaded.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace MRFTest::Cases {
using namespace Harness;

namespace {
using Vector = std::array<double, 3>;

struct Place {
    std::string root;
    Vector reference {};
    Vector at {};
    Vector up {};
    int motion = -1;
    std::string text;
};

struct Moved {
    Reference subject;
    Place start;
    Place rest;
    double pushed = 0;
};

std::optional<Place> readPlace(const std::string& id)
{
    const auto text = probe("place " + id);
    const std::string n = "(-?[\\d.]+)";
    const auto match = groups(text, "^place (\\S+) reference " + n + " " + n + " " + n + " angle \\S+ \\S+ \\S+ root " + n + " " + n + " " + n
                                        + " up " + n + " " + n + " " + n);
    if (match.empty()) {
        return std::nullopt;
    }
    Place place {.root = match[1],
                 .reference = {std::stod(match[2]), std::stod(match[3]), std::stod(match[4])},
                 .at = {std::stod(match[5]), std::stod(match[6]), std::stod(match[7])},
                 .up = {std::stod(match[8]), std::stod(match[9]), std::stod(match[10])},
                 .text = text};
    if (const auto motion = groups(text, R"(motion (\d+))"); !motion.empty()) {
        place.motion = std::stoi(motion[1]);
    }
    return place;
}

double distance(const Vector& a, const Vector& b)
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// At rest: two samples half a second apart within half a unit.
std::optional<Place> atRest(const std::string& id)
{
    std::optional<Place> last;
    for (int attempt = 0; attempt < 24; attempt++) {
        auto now = readPlace(id);
        if (!now) {
            return std::nullopt;
        }
        if (last && distance(now->at, last->at) < 0.5 && distance(now->up, last->up) < 0.002) {
            return now;
        }
        last = now;
        sleep(0.5);
    }
    return std::nullopt;
}
}

Result havokObject(Run&)
{
    std::vector<std::string> tried;
    // Clutter with a body: the cell's own, or a plate placed at the player when none of those moves. The cell keeps
    // its clutter fixed (motion 5) until something touches it; the push frees it first, as a knock does. Some bodies
    // do not move (a crate's), and the next is tried.
    const auto tryPush = [&](const Reference& candidate) -> std::optional<Moved> {
        const auto start = readPlace(candidate.id);
        if (!start || start->motion < 1 || start->motion > 5) {
            return std::nullopt;
        }
        invoke("push " + candidate.id + "|90|60|220");
        sleep(1);
        const auto rest = atRest(candidate.id);
        const double pushed = rest ? distance(rest->at, start->at) : 0;
        tried.push_back(candidate.path + " " + number(pushed));
        if (rest && pushed >= 5) {
            return Moved {candidate, *start, *rest, pushed};
        }
        return std::nullopt;
    };
    std::vector<Reference> candidates;
    for (const auto* type : {"MISC", "INGR", "ALCH"}) {
        for (auto& found : findReferences(type, 8000, "marker|fx|water", 30)) {
            if (!found.id.starts_with("FF")) {
                candidates.push_back(found);
            }
        }
    }
    std::ranges::stable_sort(candidates, {}, &Reference::distance);
    if (candidates.size() > 8) {
        candidates.resize(8);
    }
    std::optional<Moved> moved;
    for (const auto& candidate : candidates) {
        moved = tryPush(candidate);
        if (moved) {
            break;
        }
    }
    if (!moved) {
        auto plates = forms("MISC", "plate");
        const auto common = forms("MISC", "clutter\\common\\");
        plates.insert(plates.end(), common.begin(), common.end());
        const auto form = std::ranges::find_if(plates, [](const Form& each) { return has(each.path, "\\.nif$"); });
        if (form != plates.end()) {
            invoke("console player.placeatme " + form->id);
            sleep(2);
            std::optional<Reference> placed;
            for (auto& found : findReferences(form->path.substr(7), 1500, "", 20)) {
                if (equalsIgnoreCase(found.base, form->id)) {
                    placed = found;
                    break;
                }
            }
            // Away from the player, whose body holds down what is placed at its feet.
            const auto player = readPlace(PLAYER);
            if (placed && player) {
                invoke({"console " + placed->id + ".setpos x " + std::format("{}", player->at[0] + 120),
                        "console " + placed->id + ".setpos z " + std::format("{}", player->at[2] + 40)});
                sleep(1);
                atRest(placed->id);
            }
            if (placed) {
                moved = tryPush(*placed);
            }
        }
    }
    if (!moved) {
        return skip("no clutter moved and came to rest: " + join(tried, ", "));
    }
    const auto& found = moved->subject;
    std::vector<std::string> notes {found.id + " motion " + std::to_string(moved->start.motion) + " pushed " + number(moved->pushed)
                                    + " units; its reference is " + number(distance(moved->rest.reference, moved->rest.at)) + " from its 3D"};
    for (const auto& reload : {"ref " + found.id, "mesh " + found.path}) {
        const auto before = atRest(found.id);
        if (!before) {
            return fail(found.path + " was not at rest before " + reload);
        }
        invoke(reload);
        const auto rebuilt = waitProbe("place " + found.id, [&](const std::string& text) {
            const auto match = groups(text, R"(^place (\S+))");
            return !match.empty() && !equalsIgnoreCase(match[1], before->root);
        }, 4);
        if (!rebuilt) {
            return fail(reload + " did not rebuild " + found.path + "'s 3D");
        }
        const auto first = readPlace(found.id);
        sleep(1);
        const auto after = atRest(found.id);
        if (!after) {
            return fail(found.path + " did not come to rest after " + reload + ": " + (first ? first->text : std::string()));
        }
        const double jump = first ? distance(first->at, before->at) : 0;
        const double shift = distance(after->at, before->at);
        const double tilt = distance(after->up, before->up);
        notes.push_back(reload.substr(0, reload.find(' ')) + ": shown " + number(jump) + " from where it lay, at rest " + number(shift)
                        + " away, up axis off by " + number(tilt, 3) + ", motion " + std::to_string(after->motion));
        if (shift > 2 || tilt > 0.05) {
            return fail(found.path + " moved on reload: " + join(notes, "; ") + ". Before: " + before->text + ". After: " + after->text);
        }
    }
    return pass(found.path + " stayed where physics left it: " + join(notes, "; "));
}

}
// NOLINTEND
