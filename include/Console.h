#pragma once

// The console command mrf. It takes over no command of the game's: the console menu's ExecuteCommand callback (the one
// its Scaleform delegate calls with the line typed) is wrapped each time the menu opens, a line that starts with mrf is
// run here and every other line goes on to the game. A line the console menu does not run (a batch file's, one a plugin
// compiles itself) never reaches it. What the command asked for is printed once it is done.
namespace MRF::Console {

/// @brief At data load: wraps the callback whenever the console menu opens, and prints the command's requests when done.
void install();

}
