// A race keeps the models of its decapitation armor once an actor of it lost its head; the actor wears the armor. The
// case swaps the head's files for the neck's and checks the race's copies change. The races whose actors wear the same
// armor share its masters, which the race of the actor decapitated last holds while the others keep empty copies: a
// helper of the first such race in the record order (BretonRace) loses its head after the subject, so that its race
// holds them and races after it have copies, and the reload has to leave them with it.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <algorithm>

namespace MRFTest::Cases {
using namespace Harness;

Result decapitation(Run& run)
{
    const auto actor = selectActor(run, "decapitation");
    if (!actor) {
        return skip("no actor nearby");
    }
    const std::string bretonRace = "00013741";
    const auto race = groups(probe("decapitation " + actor->id), R"(race ([0-9A-F]{8}))");
    invoke("kill " + actor->id);
    sleep(2);
    invoke("decapitate " + actor->id);
    sleep(3);

    std::optional<ActorInfo> helper;
    if (!race.empty() && race[1] > bretonRace) {
        helper = placeActor(actor->npc);
    }
    const Finally removeHelper([&] {
        if (helper) {
            invoke({"resurrect " + helper->id, "disable " + helper->id});
        }
    });
    if (helper) {
        invoke({"switchrace " + helper->id + "|" + bretonRace, "kill " + helper->id});
        sleep(2);
        invoke("decapitate " + helper->id);
        sleep(3);
    }

    // The race whose copies hold the masters: the helper's when its fill took them.
    const auto holds = [](const std::string& text) { return has(text, R"(cache 0 0x[0-9a-f]+'[^']*' nodes=[2-9])"); };
    auto what = "decapitation " + actor->id;
    if (helper && holds(probe("decapitation " + helper->id))) {
        what = "decapitation " + helper->id;
    }
    const auto text = probe(what);
    std::string head;
    std::string neck;
    for (const auto& line : lines(text)) {
        if (const auto match = groups(line, R"(^\s+model (\S.+\.nif)$)"); !match.empty()) {
            if (head.empty() && has(match[1], "head")) {
                head = match[1];
            }
            if (neck.empty() && has(match[1], "neck")) {
                neck = match[1];
            }
        }
    }
    if (head.empty() || neck.empty() || has(text, "cache 0 null")) {
        invoke("resurrect " + actor->id);
        return skip("the race keeps no head and neck models: " + text);
    }
    if (!holds(text)) {
        invoke("resurrect " + actor->id);
        return skip("neither race's copies hold the models: a race decapitated earlier in this session holds them: " + text);
    }
    const auto paths = weightPaths(head);
    const auto sources = weightPaths(neck);
    SourceMap map;
    for (std::size_t i = 0; i < paths.size(); i++) {
        map[paths[i]] = sources[std::min(i, sources.size() - 1)];
    }
    const auto logStart = logCount();
    // An actor further off rebuilds its parts later than one nearby.
    auto result = change(paths, what, {.timeoutSeconds = 15, .sources = map});
    invoke("resurrect " + actor->id);
    std::vector<std::string> handleLines;
    for (const auto& line : probeLines(what)) {
        if (has(line, R"(handles \d)")) {
            handleLines.push_back(line);
        }
    }
    const auto handles = join(handleLines, "; ");
    const bool isRetired = anyMatch(logLines(logStart), "decapitated.*what the reload does not reach");
    if (result.status == "pass" && (isRetired || has(handles, "retired [1-9]"))) {
        result = fail("the race's preload kept the old files: " + handles);
    }
    const bool isHelperRace = helper && what == "decapitation " + helper->id;
    result.detail = actor->name + (isHelperRace ? " and a Breton helper, whose race holds the masters, " : " ") + join(paths, ", ") +
                    ": " + result.detail + "; " + handles;
    return result;
}

}
// NOLINTEND
