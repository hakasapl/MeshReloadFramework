// A file's changes reach its callback, its creation, a write and its removal alike, and reload nothing. The file need
// not exist, nor have been there at startup: the callback reads the disk, not the game's index.
// NOLINTBEGIN
#include "PCH.h"

#include "Harness.h"
#include <chrono>
#include <format>
#include <tuple>

namespace MRFTest::Cases {
using namespace Harness;

Result watchFile(Run&)
{
    const std::string path = "meshes\\mrftest\\listen.nif";
    if (has(probe("loose " + path), "exists$")) {
        return skip("a file is at " + path);
    }
    const auto found = findReference("STAT", 4096, SUBJECT_EXCLUDE);
    if (!found) {
        return skip("no static nearby to copy a mesh from");
    }
    const auto first = (commandFolder() / "listen-first.nif").string();
    const auto second = (commandFolder() / "listen-second.nif").string();
    const auto countOf = [&] {
        std::size_t count = 0;
        for (const auto& line : probeLines("changes")) {
            count += equalsIgnoreCase(trim(line), path) ? 1 : 0;
        }
        return count;
    };
    const Finally cleanup {[&] { invoke({"unlisten " + path, "removeloose " + path}); }};
    invoke({"dump " + found->path + "|" + first, "dump " + REPLACEMENT + "|" + second, "changesreset", "donereset"});
    const auto listening = invoke({"listen " + path, "listen " + path});
    if (!has(listening, R"(= true[\s\S]*= true)")) {
        return fail("listening twice: " + listening);
    }
    const std::vector<std::tuple<std::string, std::size_t, std::string>> steps {
        {"writeloose " + path + "|" + first, 1, "created"}, {"writeloose " + path + "|" + second, 2, "written"}, {"removeloose " + path, 3, "removed"}};
    for (const auto& [command, count, what] : steps) {
        invoke(command);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (countOf() < count && std::chrono::steady_clock::now() < deadline) {
            sleep(0.3);
        }
        if (const auto now = countOf(); now != count) {
            return fail(std::format("the file was {}, but the callback had {} changes, not {}", what, now, count));
        }
    }
    if (hasLine(probe("done"), "path " + path)) {
        return fail("a change of a listened file reloaded");
    }
    const auto stopped = invoke({"unlisten " + path, "unlisten " + path});
    if (!has(stopped, R"(= true[\s\S]*= false)")) {
        return fail("unlistening twice: " + stopped);
    }
    invoke({"changesreset", "writeloose " + path + "|" + first});
    sleep(2);
    if (countOf() != 0) {
        return fail("the callback was called after MRF_UnwatchFile");
    }
    return pass("the callback had the file's creation, write and removal, and nothing after MRF_UnwatchFile");
}

}
// NOLINTEND
