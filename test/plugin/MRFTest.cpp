// In-game test plugin for MeshReloadFramework, not shipped: its commands and probes (tools\, a file per component) set
// the game up and report what it shows, read from a file and run on the main thread, with what they return appended to
// another file, next to SKSE's logs in MRFTest\. The cases (cases\, in the order Cases.cpp lists them) run in the plugin
// through them: "runcases" starts a run. test/README.md describes the commands and the PowerShell runner that starts
// the game and the run. This file is the plugin's entry and the command file's poll.
// NOLINTBEGIN
#include "PCH.h"

#include "Runner.h"
#include "tools/Tools.h"

using namespace MRFTest::Tools;

namespace {

std::atomic<bool> s_isDataLoaded = false;

void poll()
{
    std::error_code error;
    std::filesystem::create_directories(folder(), error);
    const auto commandFile = folder() / "commands.txt";
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        keepCursorFree();
        if (!s_isDataLoaded || !std::filesystem::exists(commandFile, error)) {
            continue;
        }
        const auto taken = folder() / "commands.taken";
        std::filesystem::rename(commandFile, taken, error);
        if (error) {
            continue;
        }
        std::vector<std::string> lines;
        {
            std::ifstream file(taken);
            for (std::string line; std::getline(file, line);) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (!line.empty()) {
                    lines.push_back(line);
                }
            }
        }
        std::filesystem::remove(taken, error);
        SKSE::GetTaskInterface()->AddTask([lines] {
            for (const auto& line : lines) {
                std::string result;
                try {
                    result = run(line);
                } catch (const std::exception& exception) {
                    result = std::string("exception ") + exception.what();
                }
                out("> " + line + "\n" + result);
            }
            out("@done");
        });
    }
}

void onMessage(SKSE::MessagingInterface::Message* message)
{
    if (message == nullptr) {
        return;
    }
    if (message->type == SKSE::MessagingInterface::kPostLoad) {
        out(blockInput()); // The plugins loaded after this one.
    } else if (message->type == SKSE::MessagingInterface::kDataLoaded) {
        listenForDone();
        out(keepActive()); // Again, after the INI files.
        out(installStillCamera());
        out(blockInput()); // The modules the renderer's init loaded.
        out(answerSurvivalPrompts());
        s_isDataLoaded = true;
        out("@dataLoaded");
    } else if (message->type == SKSE::MessagingInterface::kPostLoadGame) {
        out(std::format("@postLoadGame {}", message->data != nullptr));
    }
}

}

namespace MRFTest {

std::string runLine(const std::string& line) { return run(line); }

const std::filesystem::path& commandFolder() { return folder(); }

}

SKSEPluginInfo(.Version = REL::Version {0, 1, 0, 0}, .Name = "MRFTest", .Author = "MeshReloadFramework tests",
               .StructCompatibility = SKSE::StructCompatibility::Independent,
               .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

    SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    const auto logs = SKSE::log::log_directory();
    s_folder = (logs ? *logs : std::filesystem::temp_directory_path()) / "MRFTest";
    std::error_code error;
    std::filesystem::create_directories(s_folder, error);
    std::filesystem::remove(s_folder / "results.txt", error);
    std::filesystem::remove(s_folder / "commands.txt", error);
    out("@loaded");
    SKSE::GetMessagingInterface()->RegisterListener(onMessage);
    // The window's call hook and the camera's branch and gateway.
    SKSE::AllocTrampoline(128);
    installSmallWindow();
    out(blockInput());
    out(keepActive());
    std::thread(poll).detach();
    return true;
}
// NOLINTEND
