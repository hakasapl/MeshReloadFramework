#pragma once

// Runs the in-game cases in the order Cases.cpp lists them, on a thread of its own, and writes each result to
// MRFTest\cases.txt as it is done (test/README.md). The PowerShell runner starts a run with the "runcases" command and
// follows that file.

#include "Harness.h"

#include <string>
#include <vector>

namespace MRFTest::Runner {

using CaseFunction = Harness::Result (*)(Harness::Run&);

struct Case {
    const char* name;
    const char* row;    // The README matrix row or API entry it backs (test/README.md, Coverage).
    const char* scene;
    std::vector<const char*> covers; // The other API entries it exercises.
    CaseFunction test;
};

struct Scene {
    const char* name;
    std::vector<std::string> commands; // How the run gets there; none for where the save starts.
};

/// @brief The scenes, in the order they run (Cases.cpp).
const std::vector<Scene>& scenes();

/// @brief The cases, in the order they run (Cases.cpp).
const std::vector<Case>& cases();

/// @brief The "runcases" command: "<names>|<scenes>|<setup>", comma-separated name patterns (* and ?) and scenes, all
/// when empty; setup 1 turns god mode on first. Starts the run and returns at once.
std::string start(const std::string& arguments);

/// @brief The "listcases" command: every case with its row, scene and covers, in order.
std::string list();

}
