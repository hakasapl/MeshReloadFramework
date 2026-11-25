// The game's window: 1280x720 and windowed, a window like any other (it activates, comes in front, moves, sizes and
// closes as they do), through which the game takes no input, and the game runs while it is in the background.
// NOLINTBEGIN
#include "PCH.h"

#include "Tools.h"

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <psapi.h>
#include <Xinput.h>

extern "C" IMAGE_DOS_HEADER __ImageBase; // This plugin's module.

namespace MRFTest::Tools {

namespace {

// The game runs windowed at 1280x720: the cases read what the engine holds, not what it shows, and need no input, while
// a full-size game that takes the cursor and the keys takes the desk of whoever runs them. The renderer takes its size
// and mode from the display settings once, in the call the engine's init makes to Renderer::Init (1.7.99 0x140653499),
// which the test plugin goes through to change them. The window is left to Windows: a click on it or its title bar
// activates it and brings it in front, as any window. What the game reads of the keyboard, the mouse and gamepads is
// cut off where it reads it, whichever window has the focus:
// - DirectInput's keyboard and mouse (BSWin32KeyboardDevice, BSWin32MouseDevice; 1.7.99 0x140E12490, 0x140E12E20)
//   are never acquired, so they read nothing and the mouse never takes the cursor (an exclusive one hides it).
// - XInput's gamepads are not connected, and get no vibration.
// - GetAsyncKeyState and GetKeyState, which the main loop reads for alt-tab (Main::Update) and the keyboard for caps
//   lock, see no key down.
// - The keyboard and mouse messages to the window are taken out of the engine's message loop (its PeekMessageA)
//   before any window procedure sees them, the game's and the plugins' that subclass it: the system keys still go to
//   Windows (alt-F4, alt-space), and the title bar and borders still work, as they are not the client area's.
// The modules of the process that are not Windows' own get the same imports. The system's cursor shows over the
// window, and no module clips it there. AE only.
constexpr std::uint32_t WINDOW_WIDTH = 1280;
constexpr std::uint32_t WINDOW_HEIGHT = 720;

using RendererInit = void (*)(RE::BSGraphics::Renderer*, RE::BSGraphics::RendererInitOSData*, RE::BSGraphics::ApplicationWindowProperties*, void*);
RendererInit s_rendererInit = nullptr;

std::atomic<HWND> s_window = nullptr; // The game's window, once made.
WNDPROC s_gameProc = nullptr;

bool isOurs(HWND window)
{
    DWORD process = 0;
    return window != nullptr && GetWindowThreadProcessId(window, &process) != 0 && process == GetCurrentProcessId();
}

bool isGameWindow(HWND window)
{
    HWND game = s_window;
    return window != nullptr && game != nullptr && (window == game || GetAncestor(window, GA_ROOT) == game);
}

// ---- the window's messages

bool isKeyboardMessage(UINT message) { return message >= WM_KEYFIRST && message <= WM_KEYLAST; }

bool isClientMouseMessage(UINT message) { return message >= WM_MOUSEFIRST && message <= WM_MOUSELAST; }

bool isSystemKeyMessage(UINT message)
{
    return message == WM_SYSKEYDOWN || message == WM_SYSKEYUP || message == WM_SYSCHAR || message == WM_SYSDEADCHAR;
}

decltype(&PeekMessageA) s_peekMessage = nullptr;
std::vector<void**> s_inputTables; // The DirectInput device tables whose Acquire was replaced.

// The engine's message loop (WinMain and its loading loop, 1.7.99 0x140651137, 0x140654220) removes each message and
// dispatches it. The game window's keyboard, client-area mouse and raw input messages never reach it: Windows handles
// the system keys, as it does a window's that leaves them to it, and the others go nowhere.
BOOL WINAPI peekMessage(LPMSG message, HWND window, UINT first, UINT last, UINT remove)
{
    for (;;) {
        const BOOL isMessage = s_peekMessage(message, window, first, last, remove);
        if (isMessage == FALSE || (remove & PM_REMOVE) == 0 || !isGameWindow(message->hwnd)) {
            return isMessage;
        }
        const UINT id = message->message;
        if (isSystemKeyMessage(id)) {
            TranslateMessage(message); // Alt-space's menu comes from the WM_SYSCHAR it makes.
            DefWindowProcA(message->hwnd, id, message->wParam, message->lParam);
            continue;
        }
        if (isKeyboardMessage(id) || isClientMouseMessage(id) || id == WM_INPUT) {
            DefWindowProcA(message->hwnd, id, message->wParam, message->lParam);
            continue;
        }
        return isMessage;
    }
}

// The game hides the cursor over its window: its window class has none, and its thread's display count (ShowCursor),
// which decides over that thread's windows, stays below zero. Over the client area the system's arrow shows instead.
LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
        auto count = ShowCursor(TRUE);
        while (count < 0) {
            count = ShowCursor(TRUE);
        }
        while (count > 0) {
            count = ShowCursor(FALSE);
        }
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return TRUE;
    }
    return CallWindowProcA(s_gameProc, window, message, wParam, lParam);
}

void initRenderer(RE::BSGraphics::Renderer* renderer, RE::BSGraphics::RendererInitOSData* data,
                  RE::BSGraphics::ApplicationWindowProperties* window, void* created)
{
    window->screenSize = {.width = WINDOW_WIDTH, .height = WINDOW_HEIGHT};
    window->appFullScreen = false;
    window->borderlessWindow = false;
    s_rendererInit(renderer, data, window, created);
    HWND made = data->className != nullptr ? FindWindowA(data->className, nullptr) : nullptr;
    if (isOurs(made)) {
        s_window = made;
        s_gameProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(made, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(windowProc)));
    }
}

// ---- input the game reads itself

HRESULT STDMETHODCALLTYPE acquire(IDirectInputDevice8A*)
{
    return DIERR_OTHERAPPHASPRIO; // As while another application has the device.
}

DWORD WINAPI xinputGetState(DWORD, XINPUT_STATE*) { return ERROR_DEVICE_NOT_CONNECTED; }
DWORD WINAPI xinputSetState(DWORD, XINPUT_VIBRATION*) { return ERROR_DEVICE_NOT_CONNECTED; }
DWORD WINAPI xinputGetCapabilities(DWORD, DWORD, XINPUT_CAPABILITIES*) { return ERROR_DEVICE_NOT_CONNECTED; }
DWORD WINAPI xinputGetKeystroke(DWORD, DWORD, void*) { return ERROR_DEVICE_NOT_CONNECTED; }

SHORT WINAPI getAsyncKeyState(int) { return 0; }
SHORT WINAPI getKeyState(int) { return 0; }

BOOL WINAPI getKeyboardState(PBYTE state)
{
    if (state != nullptr) {
        std::memset(state, 0, 256);
    }
    return TRUE;
}

// A plugin can lock the cursor to the game's window (SSE Display Tweaks' LockCursor), which moves the cursor into it and
// keeps it there.
BOOL WINAPI clipCursor(const RECT* rect)
{
    return rect == nullptr ? ClipCursor(nullptr) : TRUE;
}

// What a module's imports of a function become: by its DLL (a prefix of the name, lower case), its name and, for those
// imported by number, its ordinal.
struct Replacement {
    const char* dll;
    const char* name;
    WORD ordinal;
    void* function;
};

const std::array REPLACEMENTS {
    Replacement {"user32.dll", "ClipCursor", 0, reinterpret_cast<void*>(&clipCursor)},
    Replacement {"user32.dll", "GetAsyncKeyState", 0, reinterpret_cast<void*>(&getAsyncKeyState)},
    Replacement {"user32.dll", "GetKeyState", 0, reinterpret_cast<void*>(&getKeyState)},
    Replacement {"user32.dll", "GetKeyboardState", 0, reinterpret_cast<void*>(&getKeyboardState)},
    Replacement {"xinput", "XInputGetState", 2, reinterpret_cast<void*>(&xinputGetState)},
    Replacement {"xinput", "XInputSetState", 3, reinterpret_cast<void*>(&xinputSetState)},
    Replacement {"xinput", "XInputGetCapabilities", 4, reinterpret_cast<void*>(&xinputGetCapabilities)},
    Replacement {"xinput", "XInputGetKeystroke", 8, reinterpret_cast<void*>(&xinputGetKeystroke)},
};

// Replaces the module's imports of REPLACEMENTS; the number replaced.
int replaceImports(HMODULE module)
{
    auto* const base = reinterpret_cast<std::uint8_t*>(module);
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (nt->Signature != IMAGE_NT_SIGNATURE || directory.VirtualAddress == 0 || directory.Size == 0) {
        return 0;
    }
    int replaced = 0;
    for (auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); import->Name != 0; import++) {
        if (import->OriginalFirstThunk == 0) {
            continue;
        }
        const auto dll = lower(reinterpret_cast<const char*>(base + import->Name));
        const auto* const names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + import->OriginalFirstThunk);
        auto* const addresses = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + import->FirstThunk);
        for (std::size_t i = 0; names[i].u1.AddressOfData != 0; i++) {
            const bool isOrdinal = IMAGE_SNAP_BY_ORDINAL64(names[i].u1.Ordinal);
            const auto ordinal = static_cast<WORD>(IMAGE_ORDINAL64(names[i].u1.Ordinal));
            const char* const name =
                isOrdinal ? nullptr : reinterpret_cast<const char*>(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData)->Name);
            for (const auto& replacement : REPLACEMENTS) {
                const bool isFunction = isOrdinal ? replacement.ordinal != 0 && ordinal == replacement.ordinal
                                                  : std::strcmp(name, replacement.name) == 0;
                auto* const slot = &addresses[i].u1.Function;
                if (dll.starts_with(replacement.dll) && isFunction && *slot != reinterpret_cast<ULONGLONG>(replacement.function)) {
                    REL::safe_write(reinterpret_cast<std::uintptr_t>(slot), reinterpret_cast<std::uintptr_t>(replacement.function));
                    replaced++;
                }
            }
        }
    }
    return replaced;
}

// DirectInput's devices share their function tables: the ones of a keyboard and a mouse made here are the game's. SKSE
// hands the game its own wrappers of the devices (their tables are SKSE's), which call the devices' own Acquire.
// IDirectInputDevice8A's Acquire is the eighth function (IUnknown's three, GetCapabilities, EnumObjects, GetProperty,
// SetProperty); the game's SetDataFormat and SetCooperativeLevel calls (the twelfth and fourteenth) place it.
std::string blockDirectInput()
{
    constexpr GUID IID_DIRECTINPUT8A {0xBF798030, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    constexpr GUID GUID_KEYBOARD {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
    constexpr GUID GUID_MOUSE {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
    constexpr std::size_t ACQUIRE = 7;
    HMODULE dinput = GetModuleHandleA("dinput8.dll");
    if (dinput == nullptr) {
        dinput = LoadLibraryA("dinput8.dll");
    }
    using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    const auto create = dinput != nullptr ? reinterpret_cast<CreateFn>(GetProcAddress(dinput, "DirectInput8Create")) : nullptr;
    IDirectInput8A* input = nullptr;
    if (create == nullptr || FAILED(create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_DIRECTINPUT8A, reinterpret_cast<LPVOID*>(&input), nullptr))) {
        return "DirectInput not blocked: no DirectInput";
    }
    int blocked = 0;
    for (const auto& guid : {GUID_KEYBOARD, GUID_MOUSE}) {
        IDirectInputDevice8A* device = nullptr;
        if (FAILED(input->CreateDevice(guid, &device, nullptr)) || device == nullptr) {
            continue;
        }
        auto** const table = *reinterpret_cast<void***>(device);
        if (std::ranges::find(s_inputTables, table) == s_inputTables.end()) {
            s_inputTables.push_back(table);
        }
        if (table[ACQUIRE] != reinterpret_cast<void*>(&acquire)) {
            REL::safe_write(reinterpret_cast<std::uintptr_t>(&table[ACQUIRE]), reinterpret_cast<std::uintptr_t>(&acquire));
        }
        blocked++;
        device->Release();
    }
    input->Release();
    return blocked == 2 ? "DirectInput's keyboard and mouse never acquired" : "DirectInput not blocked: no keyboard or mouse device";
}

// Whether the cursor is held in the window's client area.
bool isCursorHeld(HWND window)
{
    RECT clip {};
    RECT client {};
    if (!GetClipCursor(&clip) || !GetClientRect(window, &client)) {
        return false;
    }
    POINT topLeft {client.left, client.top};
    POINT bottomRight {client.right, client.bottom};
    ClientToScreen(window, &topLeft);
    ClientToScreen(window, &bottomRight);
    return clip.left == topLeft.x && clip.top == topLeft.y && clip.right == bottomRight.x && clip.bottom == bottomRight.y;
}

}

std::string blockInput()
{
    std::array<HMODULE, 1024> modules {};
    DWORD size = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules.data(), static_cast<DWORD>(sizeof(modules)), &size)) {
        return "@input: the modules could not be listed";
    }
    std::array<char, MAX_PATH> windows {};
    GetWindowsDirectoryA(windows.data(), static_cast<UINT>(windows.size()));
    const auto windowsFolder = lower(windows.data()) + "\\";
    std::string modulesText;
    for (std::size_t i = 0; i < std::min<std::size_t>(size / sizeof(HMODULE), modules.size()); i++) {
        std::array<char, MAX_PATH> path {};
        GetModuleFileNameA(modules[i], path.data(), static_cast<DWORD>(path.size()));
        if (lower(path.data()).starts_with(windowsFolder) || modules[i] == reinterpret_cast<HMODULE>(&__ImageBase)) {
            continue;
        }
        if (const int replaced = replaceImports(modules[i]); replaced > 0) {
            modulesText += std::format(" {} ({})", std::filesystem::path(path.data()).filename().string(), replaced);
        }
    }
    return "@input: none; " + blockDirectInput() + "; key, gamepad and cursor clip imports replaced in" +
           (modulesText.empty() ? " no module" : modulesText);
}

void keepCursorFree()
{
    if (HWND window = s_window; window != nullptr && isCursorHeld(window)) {
        ClipCursor(nullptr);
    }
}

// The engine's main loop (1.7.99 WinMain, 0x1406511A3) runs a frame only while its window is the active one, TES is
// loading, or bAlwaysActive:General is set (off by default); otherwise it sleeps. The setting is set, as at load: the
// game keeps running, and its timer and controls stay on, while the window is in the background (Main::SetActive,
// 0x14065C0BA).
std::string keepActive()
{
    auto* const settings = RE::INISettingCollection::GetSingleton();
    auto* const setting = settings ? settings->GetSetting("bAlwaysActive:General") : nullptr;
    if (setting == nullptr) {
        return "@active: no bAlwaysActive:General setting";
    }
    setting->data.b = true;
    return "@active in the background";
}

std::string probeWindow()
{
    HWND window = s_window;
    if (window == nullptr) {
        return "window none";
    }
    RECT rect {};
    GetWindowRect(window, &rect);
    RECT client {};
    GetClientRect(window, &client);
    RECT clip {};
    GetClipCursor(&clip);
    // The menus' cursor moves only with the mouse the game reads.
    const auto* const cursor = RE::MenuCursor::GetSingleton();
    return std::format("window {}x{} at {},{} foreground {} cursor clip {},{} {},{} menu cursor {:.0f},{:.0f}",
                       client.right - client.left, client.bottom - client.top, rect.left, rect.top,
                       GetForegroundWindow() == window, clip.left, clip.top, clip.right, clip.bottom,
                       cursor ? cursor->cursorPosX : -1.0F, cursor ? cursor->cursorPosY : -1.0F);
}

std::string probeInput()
{
    // Acquired or not, as the device reads its state: DIERR_NOTACQUIRED while it is not.
    const auto state = [](void* pointer, DWORD size) -> std::string {
        auto* const device = static_cast<IDirectInputDevice8A*>(pointer);
        if (device == nullptr) {
            return "none";
        }
        auto** const table = *reinterpret_cast<void***>(device);
        HMODULE owner = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(table[7]), &owner);
        std::array<char, MAX_PATH> path {};
        if (owner != nullptr) {
            GetModuleFileNameA(owner, path.data(), static_cast<DWORD>(path.size()));
        }
        std::array<std::uint8_t, 256> buffer {};
        const HRESULT read = device->GetDeviceState(size, buffer.data());
        return std::format("{} (table {}, Acquire in {}{})",
                           read == DIERR_NOTACQUIRED || read == DIERR_INPUTLOST ? "not acquired" : read == DI_OK ? "ACQUIRED" : std::format("read {:08X}", static_cast<std::uint32_t>(read)),
                           std::ranges::find(s_inputTables, table) != s_inputTables.end() ? "blocked" : "other",
                           std::filesystem::path(path.data()).filename().string(), table[7] == reinterpret_cast<void*>(&acquire) ? ", the block's" : "");
    };
    auto* const manager = RE::BSInputDeviceManager::GetSingleton();
    auto* const keyboard = manager ? manager->GetKeyboard() : nullptr;
    auto* const mouse = manager ? manager->GetMouse() : nullptr;
    return std::format("input keyboard {} mouse {} message loop {} window foreground {}",
                       keyboard ? state(keyboard->GetRuntimeData().dInputDevice, 256) : "none",
                       mouse ? state(mouse->GetRuntimeData().dInputDevice, sizeof(DIMOUSESTATE2)) : "none",
                       s_peekMessage ? "filtered" : "not filtered", s_window.load() != nullptr && GetForegroundWindow() == s_window.load());
}

void installSmallWindow()
{
    if (!REL::Module::IsAE()) {
        return;
    }
    s_peekMessage = reinterpret_cast<decltype(&PeekMessageA)>(SKSE::PatchIAT(&peekMessage, "user32.dll", "PeekMessageA"));
    if (s_peekMessage == nullptr) {
        out("@input: the engine's message loop is not filtered: the game imports no PeekMessageA");
    }
    // The engine's init calls Renderer::Init once; the call is found by its target, which stays across versions.
    const REL::Relocation<std::uintptr_t> caller {REL::ID(36547)};
    const REL::Relocation<std::uintptr_t> init {REL::ID(77226)};
    for (std::size_t offset = 0; offset < 0x2000; offset++) {
        const auto at = caller.address() + offset;
        if (*reinterpret_cast<const std::uint8_t*>(at) != 0xE8) {
            continue;
        }
        if (at + 5 + *reinterpret_cast<const std::int32_t*>(at + 1) == init.address()) {
            s_rendererInit = reinterpret_cast<RendererInit>(SKSE::GetTrampoline().write_call<5>(at, initRenderer));
            out(std::format("@window {}x{} windowed", WINDOW_WIDTH, WINDOW_HEIGHT));
            return;
        }
    }
    out("@window as the settings say: no call to Renderer::Init found");
}

}
// NOLINTEND
