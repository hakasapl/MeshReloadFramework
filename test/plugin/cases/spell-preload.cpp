// An equipped spell preloads its models (projectile, art) while it stays equipped. The reload builds the preload again,
// so the next load reads the new bytes and the preload does not pin the old model.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"

namespace MRFTest::Cases {
using namespace Harness;

Result spellPreload(Run&)
{
    invoke({"console player.addspell " + std::string(Forms::FIREBOLT), "equipspell " + std::string(Forms::FIREBOLT) + "|" + PLAYER + "|right"});
    sleep(1);
    const auto spell = groups(probe("form " + std::string(Forms::FIREBOLT)), R"(projectile [0-9A-F]{8} (\S.+?\.nif) )");
    const auto path = spell.empty() ? std::string() : meshPath(spell[1]);
    if (path.empty()) {
        return skip("Firebolt has no projectile model");
    }

    const auto held = probe("held " + path);
    if (has(held, "not loaded|handles 0 ")) {
        return skip("nothing preloads " + path + ": " + held);
    }
    const auto logStart = logCount();
    auto result = swap({path}, "entry " + path, {.shows = [](const std::string& text) { return has(text, "'FrostBarrier01"); }});
    for (const auto& line : logLines(logStart)) {
        if (result.status == "pass" && has(line, escape(path) + ": what the reload does not reach")) {
            return fail("the preload kept the old model: " + line);
        }
    }
    result.detail = path + " (" + held + "): " + result.detail;
    return result;
}

}
// NOLINTEND
