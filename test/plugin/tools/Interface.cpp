// Menus, controls, the camera, the console, game settings and the clock, and screenshots.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

namespace MRFTest::Tools {

void showMenu(const std::string& menu, bool isShown)
{
    if (auto* const queue = RE::UIMessageQueue::GetSingleton()) {
        queue->AddMessage(menu, isShown ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide, nullptr);
    }
}

std::string screenshot(const std::string& file)
{
    auto* const data = RE::BSGraphics::Renderer::GetRendererDataSingleton();
    if (data == nullptr) {
        return "no renderer";
    }
    auto* const texture = reinterpret_cast<ID3D11Texture2D*>(data->renderTargets[RE::RENDER_TARGETS::kFRAMEBUFFER].texture);
    auto* const context = reinterpret_cast<ID3D11DeviceContext*>(data->context);
    if (texture == nullptr || context == nullptr) {
        return "no framebuffer";
    }
    D3D11_TEXTURE2D_DESC desc {};
    texture->GetDesc(&desc);
    ID3D11Device* device = nullptr;
    texture->GetDevice(&device);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.SampleDesc.Count = 1;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging))) {
        device->Release();
        return "staging failed";
    }
    context->CopyResource(staging, texture);
    D3D11_MAPPED_SUBRESOURCE mapped {};
    std::string result;
    if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
        const std::uint32_t width = desc.Width;
        const std::uint32_t height = desc.Height;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 3);
        for (std::uint32_t y = 0; y < height; y++) {
            const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch;
            for (std::uint32_t x = 0; x < width; x++) {
                std::uint8_t r = 0;
                std::uint8_t g = 0;
                std::uint8_t b = 0;
                if (desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM) {
                    const auto value = reinterpret_cast<const std::uint32_t*>(row)[x];
                    r = static_cast<std::uint8_t>(((value >> 0) & 0x3FF) >> 2);
                    g = static_cast<std::uint8_t>(((value >> 10) & 0x3FF) >> 2);
                    b = static_cast<std::uint8_t>(((value >> 20) & 0x3FF) >> 2);
                } else if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
                    b = row[x * 4];
                    g = row[x * 4 + 1];
                    r = row[x * 4 + 2];
                } else {
                    r = row[x * 4];
                    g = row[x * 4 + 1];
                    b = row[x * 4 + 2];
                }
                auto* const pixel = &pixels[(static_cast<std::size_t>(height - 1 - y) * width + x) * 3];
                pixel[0] = b;
                pixel[1] = g;
                pixel[2] = r;
            }
        }
        context->Unmap(staging, 0);
        const std::uint32_t rowSize = width * 3;
        const std::uint32_t padded = (rowSize + 3) & ~3U;
        std::ofstream bmp(folder() / file, std::ios::binary);
        const std::uint32_t imageSize = padded * height;
        const std::uint32_t fileSize = 54 + imageSize;
        const std::uint8_t header[54] = {'B', 'M', static_cast<std::uint8_t>(fileSize), static_cast<std::uint8_t>(fileSize >> 8),
                                         static_cast<std::uint8_t>(fileSize >> 16), static_cast<std::uint8_t>(fileSize >> 24),
                                         0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0,
                                         static_cast<std::uint8_t>(width), static_cast<std::uint8_t>(width >> 8),
                                         static_cast<std::uint8_t>(width >> 16), static_cast<std::uint8_t>(width >> 24),
                                         static_cast<std::uint8_t>(height), static_cast<std::uint8_t>(height >> 8),
                                         static_cast<std::uint8_t>(height >> 16), static_cast<std::uint8_t>(height >> 24),
                                         1, 0, 24, 0};
        bmp.write(reinterpret_cast<const char*>(header), 54);
        const std::vector<char> pad(padded - rowSize, 0);
        for (std::uint32_t y = 0; y < height; y++) {
            bmp.write(reinterpret_cast<const char*>(&pixels[static_cast<std::size_t>(y) * rowSize]), rowSize);
            bmp.write(pad.data(), static_cast<std::streamsize>(pad.size()));
        }
        result = std::format("screenshot {} {}x{} format {}", file, width, height, static_cast<int>(desc.Format));
    } else {
        result = "map failed";
    }
    staging->Release();
    device->Release();
    return result;
}

// What decides whether the player's controls act: the enabled control groups, the ready-weapon handler, pauses and
// the open menus.
std::string probeControls()
{
    std::string text = "controls";
    if (const auto* const map = RE::ControlMap::GetSingleton()) {
        text += std::format(" fighting {} movement {} activate {} enabled {:08X}", map->IsFightingControlsEnabled(),
                            map->IsMovementControlsEnabled(), map->IsActivateControlsEnabled(),
                            map->GetRuntimeData().enabledControls.underlying());
    }
    if (const auto* const controls = RE::PlayerControls::GetSingleton()) {
        text += std::format(" ready handler {}", controls->readyWeaponHandler != nullptr
                                                     && controls->readyWeaponHandler->IsInputEventHandlingEnabled());
    }
    if (auto* const ui = RE::UI::GetSingleton()) {
        text += std::format(" paused {}", ui->GameIsPaused());
        for (const auto& menu : ui->menuStack) {
            if (menu) {
                text += std::format(" menu flags {:08X}", menu->menuFlags.underlying());
            }
        }
    }
    if (auto* const main = RE::Main::GetSingleton()) {
        text += std::format(" active {} freeze {}", main->GetRuntimeData().gameActive, main->GetRuntimeData().freezeTime);
    }
    if (const auto* const lists = RE::ProcessLists::GetSingleton()) {
        text += std::format(" ai high {} middle high {} low {} schedules {} movement {} animations {} detection {}",
                            lists->processHigh, lists->processMHigh, lists->processLow, lists->runSchedules,
                            lists->runMovement, lists->runAnimations, lists->runDetection);
    }
    return text;
}

std::string probeSetting(const std::string& name)
{
    auto* const settings = RE::GameSettingCollection::GetSingleton();
    const auto* const setting = settings ? settings->GetSetting(name.c_str()) : nullptr;
    const char* const value = setting ? setting->GetString() : nullptr;
    return std::format("setting {} {}", name, value ? value : "none");
}

// Types a line in the console as its menu does: through the ExecuteCommand callback of the menu's delegate.
std::string typeInConsole(const std::string& line)
{
    auto* const ui = RE::UI::GetSingleton();
    const auto menu = ui ? ui->GetMenu(RE::Console::MENU_NAME) : nullptr;
    if (!menu || !menu->fxDelegate) {
        return "no console menu: open it first";
    }
    for (auto& entry : menu->fxDelegate->callbacks) {
        if (std::string_view(entry.first.c_str()) != "ExecuteCommand") {
            continue;
        }
        RE::GFxValue value;
        value.SetString(line.c_str());
        const RE::FxDelegateArgs args(RE::GFxValue(), entry.second.handler.get(), menu->uiMovie.get(), &value, 1);
        entry.second.callback(args);
        return "typed " + line;
    }
    return "the console menu has no ExecuteCommand callback";
}

// The game hour global: the calendar's day count stands still while the console pauses the game.
std::string probeGameHour()
{
    const auto* const calendar = RE::Calendar::GetSingleton();
    const auto* const hour = calendar ? calendar->gameHour : nullptr;
    return hour ? std::format("gamehour {:.2f}", hour->value) : "gamehour none";
}

// The camera that circles the player after fAutoVanityModeDelay seconds without input, which is always in a game no one
// plays: the player camera never goes into it. TESCamera::SetState (1.7.99 0x140558F90) is hooked as
// NoIdleVanityCameraSKSE hooks it, which covers whatever starts it (PlayerCamera::Update's idle timer,
// bForceAutoVanityMode): the switch is dropped, and the camera's allowance and idle timer start over.
namespace {

using SetCameraState = void (*)(RE::TESCamera*, RE::TESCameraState*);
SetCameraState s_setCameraState = nullptr;

// mov [rsp + 8], rbx: one whole instruction, which the hook moves to its gateway.
constexpr std::array<std::uint8_t, 5> SET_STATE_PROLOGUE {0x48, 0x89, 0x5C, 0x24, 0x08};

void setCameraState(RE::TESCamera* camera, RE::TESCameraState* state)
{
    auto* const player = RE::PlayerCamera::GetSingleton();
    if (player != nullptr && camera == player && state != nullptr && state->id == RE::CameraState::kAutoVanity) {
        auto& data = player->GetRuntimeData2();
        data.allowAutoVanityMode = false;
        data.idleTimer = 0.0F;
        return;
    }
    s_setCameraState(camera, state);
}

RE::Setting* cameraSetting(const char* name)
{
    auto* const settings = RE::INISettingCollection::GetSingleton();
    auto* const prefs = RE::INIPrefSettingCollection::GetSingleton();
    auto* setting = settings ? settings->GetSetting(name) : nullptr;
    if (setting == nullptr && prefs != nullptr) {
        setting = prefs->GetSetting(name);
    }
    return setting;
}

}

std::string installStillCamera()
{
    const REL::Relocation<std::uintptr_t> target {RELOCATION_ID(32290, 33026)};
    const auto address = target.address();
    auto& trampoline = SKSE::GetTrampoline();
    if (*reinterpret_cast<const std::uint8_t*>(address) == 0xE9) {
        // Another plugin's hook is there: this one goes in front of it.
        s_setCameraState = reinterpret_cast<SetCameraState>(trampoline.write_branch<5>(address, setCameraState));
        return "@camera auto vanity off, in front of another TESCamera::SetState hook";
    }
    if (std::memcmp(reinterpret_cast<const void*>(address), SET_STATE_PROLOGUE.data(), SET_STATE_PROLOGUE.size()) != 0) {
        return "@camera auto vanity on: TESCamera::SetState does not start as 1.7.99's does";
    }
    // The gateway runs the moved instruction, then jumps (jmp [rip]) to the one after it.
    auto* const gateway = static_cast<std::uint8_t*>(trampoline.allocate(SET_STATE_PROLOGUE.size() + 6 + 8));
    constexpr std::array<std::uint8_t, 6> JUMP {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    const std::uintptr_t back = address + SET_STATE_PROLOGUE.size();
    std::memcpy(gateway, SET_STATE_PROLOGUE.data(), SET_STATE_PROLOGUE.size());
    std::memcpy(gateway + SET_STATE_PROLOGUE.size(), JUMP.data(), JUMP.size());
    std::memcpy(gateway + SET_STATE_PROLOGUE.size() + JUMP.size(), &back, sizeof(back));
    s_setCameraState = reinterpret_cast<SetCameraState>(gateway);
    trampoline.write_branch<5>(address, setCameraState);
    return "@camera auto vanity off";
}

std::string probeCamera()
{
    const auto* const camera = RE::PlayerCamera::GetSingleton();
    if (camera == nullptr) {
        return "camera none";
    }
    const auto& state = camera->currentState;
    const auto& data = camera->GetRuntimeData2();
    const auto* const disable = cameraSetting("bDisableAutoVanityMode:Camera");
    const auto* const delay = cameraSetting("fAutoVanityModeDelay:Camera");
    return std::format("camera state {} idle {:.1f} allow auto vanity {} disable setting {} delay {:.0f}",
                       state ? static_cast<int>(state->id) : -1, data.idleTimer, data.allowAutoVanityMode,
                       disable ? (disable->data.b ? "true" : "false") : "none", delay ? delay->data.f : -1.0F);
}

namespace {

// AE asks a new game (a coc from the main menu among them) whether to turn Survival Mode on, in a message box that
// pauses the game, and keeps it from saving, until it is answered: the plugin answers No as soon as it shows. Every
// message box that shows is reported, with its buttons.
void answerSurvivalPrompt()
{
    auto* const data = RE::MessageBoxMenu::GetCurrentMessageBoxData();
    if (data == nullptr) {
        return;
    }
    const std::string body = data->bodyText.c_str() != nullptr ? data->bodyText.c_str() : "";
    std::string buttons;
    std::int32_t no = -1;
    std::string noText;
    for (std::uint32_t i = 0; i < data->buttonText.size(); i++) {
        const std::string text = data->buttonText[i].c_str() != nullptr ? data->buttonText[i].c_str() : "";
        buttons += (buttons.empty() ? "" : "|") + text;
        if (const auto label = lower(text); label == "no" || label.starts_with("no ") || label.starts_with("not ")) {
            no = static_cast<std::int32_t>(i);
            noText = text;
        }
    }
    auto shown = body.substr(0, 120);
    std::ranges::replace(shown, '\n', ' ');
    out(std::format("@message box \"{}\" [{}]", shown, buttons));
    if (lower(body).find("survival mode") == std::string::npos) {
        return;
    }
    if (no < 0) {
        out("@survival mode prompt left open: it has no No button");
        return;
    }
    RE::MessageBoxMenu::SelectOption(no); // Lets go of the message's data.
    out("@survival mode prompt answered " + noText);
}

class MessageBoxSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event != nullptr && event->opening && event->menuName == RE::MessageBoxMenu::MENU_NAME) {
            // Once the menu has its message, outside the menu's own event.
            SKSE::GetTaskInterface()->AddTask(answerSurvivalPrompt);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}

std::string answerSurvivalPrompts()
{
    static MessageBoxSink sink;
    auto* const ui = RE::UI::GetSingleton();
    if (ui == nullptr) {
        return "@survival mode prompt: no UI";
    }
    ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
    return "@survival mode prompt answered No when it shows";
}
}
// NOLINTEND
