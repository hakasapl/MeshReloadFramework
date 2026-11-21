#pragma once

#include <functional>

// Work for the next frame. SKSE runs a task added from inside a task in the same pass, so a retry needs a frame hook:
// tasks queued here are posted as SKSE tasks at the start of the next frame's interface draw, after the present.
namespace MRF::Frame {

/// @brief Hooks Main::Render's call of MenuManager::DrawInterface. At plugin load.
void install();

/// @brief Whether the hook is in place; without it addTask() posts at once.
[[nodiscard]] auto isHooked() -> bool;

/// @brief Thread-safe: runs the task on the main thread once the current frame was presented.
void addTask(std::function<void()> task);

}
