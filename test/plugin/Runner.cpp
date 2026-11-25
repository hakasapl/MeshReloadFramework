// NOLINTBEGIN
#include "PCH.h"

#include "Runner.h"

#include <atomic>
#include <chrono>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace MRFTest::Runner {

namespace {

    std::atomic<bool> s_isRunning = false;
    std::mutex s_fileMutex;

    void write(const std::string& line)
    {
        const std::scoped_lock lock(s_fileMutex);
        std::ofstream file(commandFolder() / "cases.txt", std::ios::app);
        file << line << '\n';
    }

    // One line per result: tabs and line breaks in the detail escaped.
    std::string escaped(const std::string& text)
    {
        std::string result;
        for (const char c : text) {
            switch (c) {
            case '\\':
                result += "\\\\";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                break;
            case '\t':
                result += "\\t";
                break;
            default:
                result += c;
            }
        }
        return result;
    }

    std::vector<std::string> splitList(const std::string& text)
    {
        std::vector<std::string> parts;
        std::istringstream stream(text);
        for (std::string part; std::getline(stream, part, ',');) {
            part = Harness::trim(part);
            if (!part.empty()) {
                parts.push_back(part);
            }
        }
        return parts;
    }

    // A name pattern with * and ?, ignoring case, as PowerShell's -like.
    bool isLike(const std::string& text, const std::string& pattern)
    {
        const auto t = Harness::lower(text);
        const auto p = Harness::lower(pattern);
        std::size_t ti = 0, pi = 0, star = std::string::npos, mark = 0;
        while (ti < t.size()) {
            if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
                ti++;
                pi++;
            } else if (pi < p.size() && p[pi] == '*') {
                star = pi++;
                mark = ti;
            } else if (star != std::string::npos) {
                pi = star + 1;
                ti = ++mark;
            } else {
                return false;
            }
        }
        while (pi < p.size() && p[pi] == '*') {
            pi++;
        }
        return pi == p.size();
    }

    const Scene* sceneNamed(const std::string& name)
    {
        for (const auto& scene : scenes()) {
            if (Harness::equalsIgnoreCase(scene.name, name)) {
                return &scene;
            }
        }
        return nullptr;
    }

    void run(std::vector<const Case*> selected, bool isSetup)
    {
        Harness::Run state;
        std::map<std::string, int> counts;
        try {
            Harness::invoke(isSetup ? std::vector<std::string> {"console set gamehour to 12", "console tgm"}
                                    : std::vector<std::string> {"console set gamehour to 12"});
        } catch (const std::exception& exception) {
            write(std::string("@error ") + escaped(exception.what()));
        }
        // The save starts in the first scene.
        std::string scene = scenes().empty() ? std::string() : scenes().front().name;
        for (const auto* entry : selected) {
            if (!Harness::equalsIgnoreCase(entry->scene, scene)) {
                scene = entry->scene;
                const auto* target = sceneNamed(scene);
                std::string where;
                try {
                    where = target != nullptr && !target->commands.empty() ? Harness::enterScene(target->commands) : Harness::probe("state");
                } catch (const std::exception& exception) {
                    where = std::string("error ") + exception.what();
                }
                write("@scene\t" + scene + "\t" + escaped(where));
            }
            const auto started = std::chrono::steady_clock::now();
            Harness::Result result;
            try {
                result = entry->test(state);
                if (result.status.empty()) {
                    result = Harness::fail("the case returned nothing");
                }
            } catch (const std::exception& exception) {
                result = Harness::fail(std::string("error: ") + exception.what());
            }
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count();
            counts[result.status]++;
            write(std::format("@case\t{}\t{}\t{}\t{}\t{}\t{}", entry->name, entry->row, scene, result.status, seconds, escaped(result.detail)));
        }
        std::string summary;
        for (const auto& [status, count] : counts) {
            summary += std::format("{}{} {}", summary.empty() ? "" : ", ", count, status);
        }
        write("@done\t" + summary);
        s_isRunning = false;
    }

}

std::string start(const std::string& arguments)
{
    if (s_isRunning.exchange(true)) {
        return "runcases: a run is going";
    }
    std::vector<std::string> fields;
    std::istringstream stream(arguments);
    for (std::string field; std::getline(stream, field, '|');) {
        fields.push_back(field);
    }
    fields.resize(3);
    const auto names = splitList(fields[0]);
    const auto sceneNames = splitList(fields[1]);
    const bool isSetup = Harness::trim(fields[2]) == "1";

    std::vector<const Case*> selected;
    for (const auto& entry : cases()) {
        const bool isNamed = names.empty() || std::ranges::any_of(names, [&](const std::string& pattern) { return isLike(entry.name, pattern); });
        const bool isInScene = sceneNames.empty() || std::ranges::any_of(sceneNames, [&](const std::string& name) { return Harness::equalsIgnoreCase(name, entry.scene); });
        if (isNamed && isInScene) {
            selected.push_back(&entry);
        }
    }
    if (selected.empty()) {
        s_isRunning = false;
        return "runcases: no case matches";
    }
    {
        const std::scoped_lock lock(s_fileMutex);
        std::error_code error;
        std::filesystem::remove(commandFolder() / "cases.txt", error);
        std::filesystem::remove(commandFolder() / "run.log", error);
    }
    write(std::format("@start\t{}", selected.size()));
    std::thread(run, selected, isSetup).detach();
    return std::format("runcases: {} cases", selected.size());
}

std::string list()
{
    std::string text = std::format("cases {}", cases().size());
    for (const auto& entry : cases()) {
        std::string covers;
        for (const auto* cover : entry.covers) {
            covers += std::string(covers.empty() ? "" : ", ") + cover;
        }
        text += std::format("\n  {} | {} | {} | {}", entry.name, entry.row, entry.scene, covers);
    }
    return text;
}

}
// NOLINTEND
