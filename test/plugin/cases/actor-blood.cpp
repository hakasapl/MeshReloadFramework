// Blood on an actor is a skinned decal on the shapes it hit, kept relative to the pose it was hit in. A rebuilt part goes
// without it, as at an equipment change: the case checks the part reloads with blood on the actor and reports what is left
// of the blood.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result actorBlood(Run& run)
{
    // Real blood: arrows shot into the actor, dead so that it starts no fight. Not every outfit takes blood where the
    // arrows land, so up to three actors are tried.
    std::optional<ActorInfo> actor;
    std::string before;
    std::vector<std::string> tried;
    for (int attempt = 0; attempt < 3; attempt++) {
        const auto candidate = selectActor(run, "actor-blood");
        if (!candidate) {
            break;
        }
        invoke("kill " + candidate->id);
        sleep(3);
        for (const auto* bone : {"NPC Spine2 [Spn2]", "NPC Pelvis [Pelv]", "NPC L Thigh [LThg]", "NPC R UpperArm [RUar]", "NPC Head [Head]"}) {
            invoke("bloodhit " + candidate->id + "|" + Forms::IRON_ARROW + "|" + Forms::HUNTING_BOW + "|" + bone);
            sleep(0.3);
        }
        if (const auto found = waitProbe("skindecals " + candidate->id, [](const std::string& text) { return has(text, "skindecals [1-9]"); }, 3)) {
            actor = candidate;
            before = *found;
            break;
        }
        tried.push_back(candidate->name + ": " + probe("skindecals " + candidate->id));
        invoke("resurrect " + candidate->id);
    }
    if (!actor) {
        return skip("no blood stayed on an actor: " + join(tried, "; "));
    }
    // The torso, where the arrows hit, swapped for another armor's model of the kind, as npc-armor swaps one.
    std::vector<std::string> parts;
    for (const auto& path : partPaths("ref " + actor->id)) {
        if (has(path, R"(\\(armor|clothes)\\)")) {
            parts.push_back(path);
        }
    }
    std::vector<std::string> ordered;
    for (const auto& path : parts) {
        if (has(path, "cuirass|body|outfit|robes|torso")) {
            ordered.push_back(path);
        }
    }
    ordered.insert(ordered.end(), parts.begin(), parts.end());
    const auto part = ordered.empty() ? std::string() : ordered.front();
    const auto map = part.empty() ? SourceMap {} : armorSource(part);
    if (map.empty()) {
        invoke("resurrect " + actor->id);
        return skip("no other armor model like " + part);
    }
    std::vector<std::string> paths;
    for (const auto& [path, source] : map) {
        paths.push_back(path);
    }
    const auto shown = content(probe("ref " + actor->id));
    serve(paths, REPLACEMENT, {}, map);
    const auto reloaded = waitProbe("ref " + actor->id, [&](const std::string& text) { return !equalsIgnoreCase(content(text), shown); }, 8);
    const auto after = probe("skindecals " + actor->id);
    restore(paths);
    invoke("resurrect " + actor->id);
    if (!reloaded) {
        return fail(part + " did not reload with blood on the actor");
    }
    return pass(part + " reloaded; blood before: " + before + "; after: " + after);
}

}
// NOLINTEND
