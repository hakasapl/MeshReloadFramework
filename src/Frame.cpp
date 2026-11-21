#include "PCH.h"

#include "Frame.h"

#include <array>
#include <cstring>
#include <exception>
#include <iterator>
#include <mutex>
#include <vector>

namespace MRF::Frame {

namespace {

    // The plugin's state for the session.
    // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
    std::mutex s_mutex;
    std::vector<std::function<void()>> s_tasks;
    REL::Relocation<void (*)(RE::UI*)> s_drawInterface;
    // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

    void post()
    {
        std::vector<std::function<void()>> tasks;
        {
            const std::scoped_lock lock(s_mutex);
            tasks.swap(s_tasks);
        }

        const auto* const taskInterface = SKSE::GetTaskInterface();
        std::size_t posted = 0;
        try {
            for (; taskInterface != nullptr && posted < tasks.size(); posted++) {
                taskInterface->AddTask(tasks.at(posted));
                // The posted copy is the only holder now, so what it holds goes on the main thread.
                tasks.at(posted) = nullptr;
            }
        } catch (const std::exception& e) {
            Logger::error("A task for the next frame waits for the frame after: {}", e.what());
        }

        if (posted < tasks.size()) {
            const std::scoped_lock lock(s_mutex);
            s_tasks.insert(s_tasks.begin(),
                           std::make_move_iterator(tasks.begin() + static_cast<std::ptrdiff_t>(posted)),
                           std::make_move_iterator(tasks.end()));
        }
    }

    void drawInterface(RE::UI* ui)
    {
        post();
        s_drawInterface(ui);
    }

}

void install()
{
    // The DrawInterface call inside Main::Render (SE 35556 +0x3AB, AE 36555 +0x371).
    const auto site = REL::RelocationID(35556, 36555).address() + (REL::Module::IsAE() ? 0x371 : 0x3AB);
    std::array<std::uint8_t, 2> code {};
    // NOLINTNEXTLINE(performance-no-int-to-ptr)
    std::memcpy(code.data(), reinterpret_cast<const void*>(site), code.size());
    // The engine's call, or another plugin's 6-byte call through a pointer, which the hook chains to.
    const bool isCall = code.at(0) == 0xE8;
    const bool isPointerCall = code.at(0) == 0xFF && code.at(1) == 0x15;
    if (!isCall && !isPointerCall) {
        Logger::error("Main::Render's interface draw at {:#x} is not a call; reloads that wait a frame run at once",
                      site);
        return;
    }

    SKSE::AllocTrampoline(14);
    auto& trampoline = SKSE::GetTrampoline();
    s_drawInterface
        = isCall ? trampoline.write_call<5>(site, &drawInterface) : trampoline.write_call<6>(site, &drawInterface);
}

auto isHooked() -> bool { return s_drawInterface.address() != 0; }

void addTask(std::function<void()> task)
{
    if (isHooked()) {
        const std::scoped_lock lock(s_mutex);
        s_tasks.push_back(std::move(task));
    } else if (const auto* const tasks = SKSE::GetTaskInterface()) {
        tasks->AddTask(std::move(task));
    }
}

}
