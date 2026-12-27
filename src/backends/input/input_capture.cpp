#include "input_capture_backend.hpp"
#include "retrocc/input_capture.hpp"
#include "retrocc/input_capture_logic.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_set>

#include <imgui.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/config.hpp"
#include "retrocc/log.hpp"
#include "retrocc/profile_host.hpp"

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace retrocc::backends::input {
namespace {
using namespace retrocc::input_capture;

// ---------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------

thread_local bool t_in_overlay{false};

std::atomic<bool> g_captured{false};
std::atomic<bool> g_block_game_buttons{true};
std::atomic<bool> g_suppress_buttons_until_up{false};
std::atomic<bool> g_flush_di8_state_once{false};
std::atomic<bool> g_flush_di8_data_once{false};
std::atomic<bool> g_debug{false};
std::atomic<bool> g_wnd_wheel_seen{false};
std::atomic<bool> g_wnd_char_seen{false};
std::atomic<bool> g_wnd_key_seen{false};
bool g_prev_text_vks[256]{};
bool g_was_text_input{false};
std::atomic<int> g_owner{static_cast<int>(CursorOwner::System)};

struct LastRawPacket {
    HRAWINPUT handle{nullptr};
    LONG dx{0};
    LONG dy{0};
    USHORT flags{0};
    USHORT data{0};
    std::chrono::steady_clock::time_point at{};
};
LastRawPacket g_last_raw{};

// Snapshot taken on capture (written on the render thread before g_captured is published).
POINT g_frozen_pos{};
RECT g_saved_clip{};
bool g_has_saved_clip{false};
bool g_restore_cursor_pos{true};

// ShowCursor bookkeeping: we force the cursor visible while captured and replay the game's
// own ShowCursor calls on release so its display counter ends up where the game expects.
std::mutex g_show_mtx;
int g_forced_shows{0};
int g_game_show_count{0};
int g_pending_show_delta{0};

// Overlay-side mouse fed by relative sources (Raw Input / DirectInput8).
std::mutex g_mouse_mtx;
VirtualMouse g_vmouse;
bool g_raw_buttons[3]{};
bool g_di8_buttons[3]{};

// Render-thread only.
CursorModeResolver g_resolver;
CursorMode g_configured_mode{CursorMode::Auto};
POINT g_last_screen_pos{};
bool g_has_last_screen_pos{false};

std::atomic<WNDPROC> g_orig_wndproc{nullptr};
HWND g_hooked_hwnd{};

bool g_hooks_attempted{false};

// Intentionally leaked so CRT static destruction never calls ~InlineHook() under OS Loader Lock on process exit.
struct HookSlots {
    safetyhook::InlineHook set_cursor_pos;
    safetyhook::InlineHook clip_cursor;
    safetyhook::InlineHook get_cursor_pos;
    safetyhook::InlineHook get_physical_cursor_pos;
    safetyhook::InlineHook get_cursor_info;
    safetyhook::InlineHook set_cursor;
    safetyhook::InlineHook show_cursor;
    safetyhook::InlineHook get_async_key_state;
    safetyhook::InlineHook get_key_state;
    safetyhook::InlineHook get_keyboard_state;
    safetyhook::InlineHook get_raw_input_data;
    safetyhook::InlineHook get_raw_input_buffer;

    safetyhook::InlineHook di8_create;
    safetyhook::InlineHook di8_create_device;
    safetyhook::InlineHook di8_get_device_state;
    safetyhook::InlineHook di8_get_device_data;
    safetyhook::InlineHook di8a_get_device_state;
    safetyhook::InlineHook di8a_get_device_data;
};

HookSlots& hk() {
    static HookSlots& s = *new HookSlots;
    return s;
}
std::mutex g_di8_mtx;
std::unordered_set<void*> g_di8_mouse_devs;
std::unordered_set<void*> g_di8_nonmouse_devs;

constexpr GUID kGuidSysMouse{0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
constexpr GUID kIidDirectInput8A{0xBF798030, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
constexpr GUID kIidDirectInput8W{0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};

struct Diag {
    std::atomic<std::uint32_t> setpos{0};
    std::atomic<std::uint32_t> getpos{0};
    std::atomic<std::uint32_t> getphyspos{0};
    std::atomic<std::uint32_t> getcurinfo{0};
    std::atomic<std::uint32_t> clip{0};
    std::atomic<std::uint32_t> setcursor{0};
    std::atomic<std::uint32_t> showcursor{0};
    std::atomic<std::uint32_t> keystate{0};
    std::atomic<std::uint32_t> kbdstate{0};
    std::atomic<std::uint32_t> raw{0};
    std::atomic<std::uint32_t> rawbuf{0};
    std::atomic<std::uint32_t> di8_state{0};
    std::atomic<std::uint32_t> di8_data{0};
    std::atomic<std::uint32_t> wnd_mouse{0};
};
Diag g_diag;

void diag_hit(std::atomic<std::uint32_t>& counter, const char* what) {
    if (counter.fetch_add(1, std::memory_order_relaxed) == 0 && g_debug.load(std::memory_order_relaxed)) {
        log("mouse_diag: first {} intercepted", what);
    }
}

bool game_blocked() { return !t_in_overlay && g_captured.load(std::memory_order_acquire); }

// ---------------------------------------------------------------------------------------------
// Real (un-hooked) Win32 calls
// ---------------------------------------------------------------------------------------------

// Calls the trampoline when the hook is installed, otherwise the original Win32 function.
template <typename Ret, typename Fn, typename... Args>
Ret call_real(safetyhook::InlineHook& hook, Fn original, Args... args) {
    return hook ? hook.stdcall<Ret>(args...) : original(args...);
}

BOOL real_get_cursor_pos(POINT* pt) { return call_real<BOOL>(hk().get_cursor_pos, &GetCursorPos, pt); }
BOOL real_set_cursor_pos(int x, int y) { return call_real<BOOL>(hk().set_cursor_pos, &SetCursorPos, x, y); }
BOOL real_clip_cursor(const RECT* rc) { return call_real<BOOL>(hk().clip_cursor, &ClipCursor, rc); }
HCURSOR real_set_cursor(HCURSOR c) { return call_real<HCURSOR>(hk().set_cursor, &SetCursor, c); }
int real_show_cursor(BOOL show) { return call_real<int>(hk().show_cursor, &ShowCursor, show); }
SHORT real_async_key_state(int vk) { return call_real<SHORT>(hk().get_async_key_state, &GetAsyncKeyState, vk); }

HCURSOR arrow_cursor() {
    static const HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW);
    return arrow;
}

bool is_mouse_vk(int vk) {
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

bool is_passthrough_vk(int vk) {
    return vk == VK_F8 || vk == VK_F10 || vk == VK_F4 || vk == VK_TAB ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU;
}

bool any_real_mouse_button_down() {
    return (real_async_key_state(VK_LBUTTON) & 0x8000) != 0 || (real_async_key_state(VK_RBUTTON) & 0x8000) != 0 ||
           (real_async_key_state(VK_MBUTTON) & 0x8000) != 0;
}

bool should_hide_mouse_button_from_game() {
    if (t_in_overlay) return false;
    if (g_captured.load(std::memory_order_acquire) && g_block_game_buttons.load(std::memory_order_relaxed)) return true;
    if (g_suppress_buttons_until_up.load(std::memory_order_acquire)) {
        // A click that closed the overlay must not leak into the game until it is released.
        if (any_real_mouse_button_down()) return true;
        g_suppress_buttons_until_up.store(false, std::memory_order_release);
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// user32 hooks
// ---------------------------------------------------------------------------------------------

BOOL WINAPI hk_SetCursorPos(int x, int y) {
    if (game_blocked()) {
        diag_hit(g_diag.setpos, "SetCursorPos");
        return TRUE;
    }
    return hk().set_cursor_pos.stdcall<BOOL>(x, y);
}

BOOL WINAPI hk_ClipCursor(const RECT* rect) {
    if (game_blocked()) {
        diag_hit(g_diag.clip, "ClipCursor");
        return TRUE;
    }
    return hk().clip_cursor.stdcall<BOOL>(rect);
}

BOOL WINAPI hk_GetCursorPos(LPPOINT pt) {
    const BOOL ok = hk().get_cursor_pos.stdcall<BOOL>(pt);
    if (ok && pt && game_blocked()) {
        diag_hit(g_diag.getpos, "GetCursorPos");
        *pt = g_frozen_pos;
    }
    return ok;
}

BOOL WINAPI hk_GetPhysicalCursorPos(LPPOINT pt) {
    const BOOL ok = hk().get_physical_cursor_pos.stdcall<BOOL>(pt);
    if (ok && pt && game_blocked()) {
        diag_hit(g_diag.getphyspos, "GetPhysicalCursorPos");
        *pt = g_frozen_pos;
    }
    return ok;
}

BOOL WINAPI hk_GetCursorInfo(PCURSORINFO pci) {
    const BOOL ok = hk().get_cursor_info.stdcall<BOOL>(pci);
    if (ok && pci && game_blocked()) {
        diag_hit(g_diag.getcurinfo, "GetCursorInfo");
        pci->ptScreenPos = g_frozen_pos;
    }
    return ok;
}

HCURSOR WINAPI hk_SetCursor(HCURSOR cursor) {
    if (game_blocked()) {
        diag_hit(g_diag.setcursor, "SetCursor");
        return nullptr;
    }
    return hk().set_cursor.stdcall<HCURSOR>(cursor);
}

int WINAPI hk_ShowCursor(BOOL show) {
    if (game_blocked()) {
        diag_hit(g_diag.showcursor, "ShowCursor");
        std::scoped_lock lock(g_show_mtx);
        const int step = show ? 1 : -1;
        g_game_show_count += step;
        g_pending_show_delta += step;
        return g_game_show_count;
    }
    return hk().show_cursor.stdcall<int>(show);
}

SHORT WINAPI hk_GetAsyncKeyState(int vk) {
    if (is_mouse_vk(vk) && should_hide_mouse_button_from_game()) {
        diag_hit(g_diag.keystate, "GetAsyncKeyState(mouse)");
        return 0;
    }
    if (!is_mouse_vk(vk) && !is_passthrough_vk(vk) && game_blocked()) {
        diag_hit(g_diag.kbdstate, "GetAsyncKeyState(key)");
        return 0;
    }
    return hk().get_async_key_state.stdcall<SHORT>(vk);
}

SHORT WINAPI hk_GetKeyState(int vk) {
    if (is_mouse_vk(vk) && should_hide_mouse_button_from_game()) {
        diag_hit(g_diag.keystate, "GetKeyState(mouse)");
        return 0;
    }
    if (!is_mouse_vk(vk) && !is_passthrough_vk(vk) && game_blocked()) {
        diag_hit(g_diag.kbdstate, "GetKeyState(key)");
        return 0;
    }
    return hk().get_key_state.stdcall<SHORT>(vk);
}

BOOL WINAPI hk_GetKeyboardState(PBYTE lpKeyState) {
    const BOOL ok = hk().get_keyboard_state.stdcall<BOOL>(lpKeyState);
    if (ok && lpKeyState && game_blocked()) {
        diag_hit(g_diag.kbdstate, "GetKeyboardState");
        for (int vk = 0; vk < 256; ++vk) {
            if (is_passthrough_vk(vk)) continue;
            if (is_mouse_vk(vk) && !g_block_game_buttons.load(std::memory_order_relaxed)) continue;
            lpKeyState[vk] &= 0x01; // preserve toggle bit, clear down bit
        }
    }
    return ok;
}

void consume_raw_mouse_locked(RAWMOUSE& m) {
    if ((m.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
        g_vmouse.add_delta(static_cast<float>(m.lLastX), static_cast<float>(m.lLastY));
    }
    const USHORT f = m.usButtonFlags;
    if (f & RI_MOUSE_LEFT_BUTTON_DOWN) g_raw_buttons[0] = true;
    if (f & RI_MOUSE_LEFT_BUTTON_UP) g_raw_buttons[0] = false;
    if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) g_raw_buttons[1] = true;
    if (f & RI_MOUSE_RIGHT_BUTTON_UP) g_raw_buttons[1] = false;
    if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) g_raw_buttons[2] = true;
    if (f & RI_MOUSE_MIDDLE_BUTTON_UP) g_raw_buttons[2] = false;
    if (f & RI_MOUSE_WHEEL) {
        g_vmouse.add_wheel(static_cast<float>(static_cast<SHORT>(m.usButtonData)) / static_cast<float>(WHEEL_DELTA));
    }
}

UINT WINAPI hk_GetRawInputData(HRAWINPUT raw_input, UINT cmd, LPVOID data, PUINT size, UINT header_size) {
    const UINT res = hk().get_raw_input_data.stdcall<UINT>(raw_input, cmd, data, size, header_size);
    if (res == static_cast<UINT>(-1) || data == nullptr || cmd != RID_INPUT || !game_blocked()) return res;
    if (res < offsetof(RAWINPUT, data.mouse) + sizeof(RAWMOUSE)) return res;
    auto* raw = static_cast<RAWINPUT*>(data);
    if (raw->header.dwType != RIM_TYPEMOUSE) return res;

    diag_hit(g_diag.raw, "GetRawInputData(mouse)");
    RAWMOUSE& m = raw->data.mouse;
    // The same WM_INPUT can be read by several consumers (game + dinput8 internals) within ~1ms:
    // deduplicate by handle + payload + short window so Windows HRAWINPUT handle reuse never drops events.
    {
        std::scoped_lock lock(g_mouse_mtx);
        const auto now = std::chrono::steady_clock::now();
        const bool same_packet = (g_last_raw.handle == raw_input && g_last_raw.dx == m.lLastX &&
                                  g_last_raw.dy == m.lLastY && g_last_raw.flags == m.usButtonFlags &&
                                  g_last_raw.data == m.usButtonData &&
                                  (now - g_last_raw.at) < std::chrono::milliseconds(2));
        if (!same_packet) {
            g_last_raw = {raw_input, m.lLastX, m.lLastY, m.usButtonFlags, m.usButtonData, now};
            consume_raw_mouse_locked(m);
        }
    }
    m.lLastX = 0;
    m.lLastY = 0;
    m.usButtonFlags = 0;
    m.usButtonData = 0;
    return res;
}

UINT WINAPI hk_GetRawInputBuffer(PRAWINPUT data, PUINT size, UINT header_size) {
    const UINT count = hk().get_raw_input_buffer.stdcall<UINT>(data, size, header_size);
    if (count == 0 || count == static_cast<UINT>(-1) || data == nullptr || !game_blocked()) return count;

    std::scoped_lock lock(g_mouse_mtx);
    PRAWINPUT cur = data;
    for (UINT i = 0; i < count; ++i) {
        if (cur->header.dwSize < sizeof(RAWINPUTHEADER)) break;
        if (cur->header.dwType == RIM_TYPEMOUSE &&
            cur->header.dwSize >= offsetof(RAWINPUT, data.mouse) + sizeof(RAWMOUSE)) {
            diag_hit(g_diag.rawbuf, "GetRawInputBuffer(mouse)");
            RAWMOUSE& m = cur->data.mouse;
            consume_raw_mouse_locked(m);
            m.lLastX = 0;
            m.lLastY = 0;
            m.usButtonFlags = 0;
            m.usButtonData = 0;
        } else if (cur->header.dwType == RIM_TYPEKEYBOARD &&
                   cur->header.dwSize >= offsetof(RAWINPUT, data.keyboard) + sizeof(RAWKEYBOARD)) {
            diag_hit(g_diag.kbdstate, "GetRawInputBuffer(key)");
            const USHORT vk = cur->data.keyboard.VKey;
            if (!is_passthrough_vk(vk)) {
                cur->data.keyboard.VKey = 0;
                cur->data.keyboard.MakeCode = 0;
            }
        }
        const std::size_t step = (cur->header.dwSize + (sizeof(std::uintptr_t) - 1)) & ~(sizeof(std::uintptr_t) - 1);
        cur = reinterpret_cast<PRAWINPUT>(reinterpret_cast<std::byte*>(cur) + step);
    }
    return count;
}

// ---------------------------------------------------------------------------------------------
// DirectInput8 hooks
// ---------------------------------------------------------------------------------------------

struct DiMouseState {
    LONG lX;
    LONG lY;
    LONG lZ;
    BYTE rgbButtons[4];
};

struct DiDeviceObjectData {
    DWORD dwOfs;
    DWORD dwData;
    DWORD dwTimeStamp;
    DWORD dwSequence;
    UINT_PTR uAppData;
};

struct DiDevCaps {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwDevType;
    DWORD dwAxes;
    DWORD dwButtons;
    DWORD dwPOVs;
    DWORD dwFFSamplePeriod;
    DWORD dwFFMinTimeResolution;
    DWORD dwFirmwareRevision;
    DWORD dwHardwareRevision;
    DWORD dwFFDriverVersion;
};

constexpr DWORD kDiOfsX = 0;
constexpr DWORD kDiOfsY = 4;
constexpr DWORD kDiOfsZ = 8;
constexpr DWORD kDiOfsBtn0 = 12;
constexpr DWORD kDiDevTypeMouse = 0x12;
constexpr DWORD kDigddPeek = 1;

bool is_di8_mouse_device(void* dev, DWORD cb_data_hint = 0) {
    if (!dev) return false;
    {
        std::scoped_lock lock(g_di8_mtx);
        if (g_di8_mouse_devs.contains(dev)) return true;
        if (g_di8_nonmouse_devs.contains(dev)) return false;
    }
    bool caps_ok = false;
    bool is_mouse = false;
    void** vtable = *reinterpret_cast<void***>(dev);
    if (vtable && vtable[3]) {
        using PFN_GetCapabilities = HRESULT(WINAPI*)(void*, DiDevCaps*);
        auto get_caps = reinterpret_cast<PFN_GetCapabilities>(vtable[3]);
        DiDevCaps caps{.dwSize = sizeof(DiDevCaps)};
        if (SUCCEEDED(get_caps(dev, &caps))) {
            caps_ok = true;
            is_mouse = ((caps.dwDevType & 0xFFu) == kDiDevTypeMouse);
        }
    }
    if (!caps_ok) {
        is_mouse = (cb_data_hint == 16 || cb_data_hint == 20);
    }
    std::scoped_lock lock(g_di8_mtx);
    if (is_mouse) {
        g_di8_nonmouse_devs.erase(dev);
        g_di8_mouse_devs.insert(dev);
    } else if (caps_ok) {
        g_di8_mouse_devs.erase(dev);
        g_di8_nonmouse_devs.insert(dev);
    }
    return is_mouse;
}

void handle_di8_device_state(void* dev, DWORD cb_data, LPVOID data) {
    if (data == nullptr) return;
    const bool is_mouse = is_di8_mouse_device(dev, cb_data);
    if (!game_blocked()) {
        if (is_mouse) {
            if (g_flush_di8_state_once.exchange(false, std::memory_order_acq_rel)) {
                std::memset(data, 0, cb_data);
            } else if (should_hide_mouse_button_from_game() && cb_data >= sizeof(DiMouseState)) {
                std::memset(static_cast<DiMouseState*>(data)->rgbButtons, 0, sizeof(DiMouseState::rgbButtons));
            }
        }
        return;
    }
    if (!is_mouse) return;
    diag_hit(g_diag.di8_state, "DI8 GetDeviceState(mouse)");
    if (cb_data >= sizeof(DiMouseState)) {
        const auto* ms = static_cast<const DiMouseState*>(data);
        std::scoped_lock lock(g_mouse_mtx);
        g_vmouse.add_delta(static_cast<float>(ms->lX), static_cast<float>(ms->lY));
        if (ms->lZ != 0) g_vmouse.add_wheel(static_cast<float>(ms->lZ) / static_cast<float>(WHEEL_DELTA));
        for (int b = 0; b < 3; ++b) g_di8_buttons[b] = (ms->rgbButtons[b] & 0x80) != 0;
    }
    std::memset(data, 0, cb_data);
}

void handle_di8_device_data(void* dev, DWORD cb_obj_data, void* rgdod, LPDWORD pdw_in_out, DWORD flags) {
    if (pdw_in_out == nullptr) return;
    if (!game_blocked()) {
        if ((flags & kDigddPeek) == 0 && is_di8_mouse_device(dev) &&
            g_flush_di8_data_once.exchange(false, std::memory_order_acq_rel)) {
            *pdw_in_out = 0;
        }
        return;
    }
    if (!is_di8_mouse_device(dev)) return;
    diag_hit(g_diag.di8_data, "DI8 GetDeviceData(mouse)");
    if (rgdod != nullptr && *pdw_in_out > 0 && cb_obj_data >= sizeof(DiDeviceObjectData) && (flags & kDigddPeek) == 0) {
        std::scoped_lock lock(g_mouse_mtx);
        const auto* base = static_cast<const std::byte*>(rgdod);
        for (DWORD i = 0; i < *pdw_in_out; ++i) {
            const auto* item = reinterpret_cast<const DiDeviceObjectData*>(base + static_cast<std::size_t>(i) * cb_obj_data);
            const auto value = static_cast<float>(static_cast<LONG>(item->dwData));
            if (item->dwOfs == kDiOfsX) g_vmouse.add_delta(value, 0.0f);
            else if (item->dwOfs == kDiOfsY) g_vmouse.add_delta(0.0f, value);
            else if (item->dwOfs == kDiOfsZ) g_vmouse.add_wheel(value / static_cast<float>(WHEEL_DELTA));
            else if (item->dwOfs >= kDiOfsBtn0 && item->dwOfs < kDiOfsBtn0 + 3) {
                g_di8_buttons[item->dwOfs - kDiOfsBtn0] = (item->dwData & 0x80u) != 0;
            }
        }
    }
    *pdw_in_out = 0;
}

// One detour instantiation per interface variant (0 = W, 1 = A); each calls its own trampoline.
template <int Variant>
HRESULT WINAPI hk_di8_get_device_state(void* dev, DWORD cb_data, LPVOID data) {
    auto& h = (Variant == 0) ? hk().di8_get_device_state : hk().di8a_get_device_state;
    const HRESULT hr = h.stdcall<HRESULT>(dev, cb_data, data);
    if (SUCCEEDED(hr)) handle_di8_device_state(dev, cb_data, data);
    return hr;
}

template <int Variant>
HRESULT WINAPI hk_di8_get_device_data(void* dev, DWORD cb_obj_data, void* rgdod, LPDWORD pdw_in_out, DWORD flags) {
    auto& h = (Variant == 0) ? hk().di8_get_device_data : hk().di8a_get_device_data;
    const HRESULT hr = h.stdcall<HRESULT>(dev, cb_obj_data, rgdod, pdw_in_out, flags);
    if (SUCCEEDED(hr)) handle_di8_device_data(dev, cb_obj_data, rgdod, pdw_in_out, flags);
    return hr;
}

struct Di8Variant {
    const GUID& iid;
    safetyhook::InlineHook& hk_state;
    safetyhook::InlineHook& hk_data;
    void* state_detour;
    void* data_detour;
};

// [0] = DirectInput8W, [1] = DirectInput8A.
const std::array<Di8Variant, 2>& di8_variants() {
    auto& h = hk();
    static const std::array<Di8Variant, 2> variants{{
        {kIidDirectInput8W, h.di8_get_device_state, h.di8_get_device_data,
         reinterpret_cast<void*>(&hk_di8_get_device_state<0>),
         reinterpret_cast<void*>(&hk_di8_get_device_data<0>)},
        {kIidDirectInput8A, h.di8a_get_device_state, h.di8a_get_device_data,
         reinterpret_cast<void*>(&hk_di8_get_device_state<1>),
         reinterpret_cast<void*>(&hk_di8_get_device_data<1>)},
    }};
    return variants;
}

bool is_di8_detour(void* fn) {
    for (const auto& v : di8_variants()) {
        if (fn == v.state_detour || fn == v.data_detour) return true;
    }
    return false;
}

HRESULT WINAPI hk_DI8_CreateDevice(void* self, const GUID& rguid, void** out_dev, void* unk) {
    const HRESULT hr = hk().di8_create_device.stdcall<HRESULT>(self, &rguid, out_dev, unk);
    if (SUCCEEDED(hr) && out_dev && *out_dev) {
        std::scoped_lock lock(g_di8_mtx);
        if (std::memcmp(&rguid, &kGuidSysMouse, sizeof(GUID)) == 0) {
            g_di8_nonmouse_devs.erase(*out_dev);
            g_di8_mouse_devs.insert(*out_dev);
        } else {
            g_di8_mouse_devs.erase(*out_dev);
            g_di8_nonmouse_devs.insert(*out_dev);
        }
        void** vtable = *reinterpret_cast<void***>(*out_dev);
        if (vtable) {
            for (const auto& v : di8_variants()) {
                if (!v.hk_state && vtable[9] && !is_di8_detour(vtable[9])) {
                    install_inline_hook(v.hk_state, vtable[9], v.state_detour);
                    break;
                }
            }
            for (const auto& v : di8_variants()) {
                if (!v.hk_data && vtable[10] && !is_di8_detour(vtable[10])) {
                    install_inline_hook(v.hk_data, vtable[10], v.data_detour);
                    break;
                }
            }
        }
    }
    return hr;
}

HRESULT WINAPI hk_DirectInput8Create(HINSTANCE hinst, DWORD ver, const GUID& riid, LPVOID* out_di, void* unk) {
    const HRESULT hr = hk().di8_create.stdcall<HRESULT>(hinst, ver, &riid, out_di, unk);
    if (SUCCEEDED(hr) && out_di && *out_di) {
        std::scoped_lock lock(g_di8_mtx);
        if (!hk().di8_create_device) {
            void** vtable = *reinterpret_cast<void***>(*out_di);
            if (vtable && vtable[3]) {
                install_inline_hook(hk().di8_create_device, vtable[3], reinterpret_cast<void*>(&hk_DI8_CreateDevice));
            }
        }
    }
    return hr;
}

// Hooks GetDeviceState / GetDeviceData of the already-created devices' shared vtable by
// creating a throw-away system mouse device (W or A interface).
void hook_di8_vtable(void* create_fn, const Di8Variant& v) {
    using PFN_DirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, const GUID&, LPVOID*, void*);
    using PFN_CreateDevice = HRESULT(WINAPI*)(void*, const GUID&, void**, void*);
    using PFN_Release = ULONG(WINAPI*)(void*);
    auto create_di8 = reinterpret_cast<PFN_DirectInput8Create>(create_fn);
    void* tmp_di = nullptr;
    if (FAILED(create_di8(GetModuleHandleW(nullptr), 0x0800, v.iid, &tmp_di, nullptr)) || !tmp_di) return;
    void** di_vt = *reinterpret_cast<void***>(tmp_di);
    if (di_vt && di_vt[3]) {
        auto create_dev = reinterpret_cast<PFN_CreateDevice>(di_vt[3]);
        void* tmp_dev = nullptr;
        if (SUCCEEDED(create_dev(tmp_di, kGuidSysMouse, &tmp_dev, nullptr)) && tmp_dev) {
            void** dev_vt = *reinterpret_cast<void***>(tmp_dev);
            if (dev_vt) {
                std::scoped_lock lock(g_di8_mtx);
                if (!v.hk_state && dev_vt[9] && !is_di8_detour(dev_vt[9])) {
                    install_inline_hook(v.hk_state, dev_vt[9], v.state_detour);
                }
                if (!v.hk_data && dev_vt[10] && !is_di8_detour(dev_vt[10])) {
                    install_inline_hook(v.hk_data, dev_vt[10], v.data_detour);
                }
            }
            reinterpret_cast<PFN_Release>(dev_vt[2])(tmp_dev);
        }
    }
    reinterpret_cast<PFN_Release>(di_vt[2])(tmp_di);
}

void ensure_di8_hooks() {
    auto& h = hk();
    if (h.di8_create) return;
    HMODULE di8 = GetModuleHandleW(L"dinput8.dll");
    if (!di8) return;
    void* p = reinterpret_cast<void*>(GetProcAddress(di8, "DirectInput8Create"));
    if (!p) return;
    for (const auto& v : di8_variants()) hook_di8_vtable(p, v);
    install_inline_hook(h.di8_create, p, reinterpret_cast<void*>(&hk_DirectInput8Create));
    log("input_capture: hooked dinput8 mouse (W={}/{} A={}/{})", static_cast<bool>(h.di8_get_device_state),
        static_cast<bool>(h.di8_get_device_data), static_cast<bool>(h.di8a_get_device_state),
        static_cast<bool>(h.di8a_get_device_data));
}

// ---------------------------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------------------------

LRESULT CALLBACK hk_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_captured.load(std::memory_order_acquire)) {
        {
            OverlayScope scope;
            if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) g_wnd_wheel_seen.store(true, std::memory_order_relaxed);
            if (msg == WM_CHAR) g_wnd_char_seen.store(true, std::memory_order_relaxed);
            if (msg == WM_KEYDOWN || msg == WM_KEYUP) g_wnd_key_seen.store(true, std::memory_order_relaxed);
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            }
            if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
                const bool system = g_owner.load(std::memory_order_relaxed) == static_cast<int>(CursorOwner::System);
                real_set_cursor(system ? arrow_cursor() : nullptr);
                return TRUE;
            }
        }
        if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
            diag_hit(g_diag.wnd_mouse, "WndProc mouse message");
            return 0;
        }
        if (msg == WM_INPUT) {
            // Hide raw input from the game but let the system release the input buffer.
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        const bool is_sys_key = (msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP || msg == WM_SYSCHAR || msg == WM_SYSDEADCHAR);
        if (msg >= WM_KEYFIRST && msg <= WM_KEYLAST && !is_sys_key) return 0;
    }
    WNDPROC orig = g_orig_wndproc.load(std::memory_order_acquire);
    return orig ? CallWindowProcW(orig, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void attach_window(HWND hwnd) {
    if (!hwnd || hwnd == g_hooked_hwnd) return;
    WNDPROC prev_orig = g_orig_wndproc.load(std::memory_order_acquire);
    if (g_hooked_hwnd && prev_orig && IsWindow(g_hooked_hwnd)) {
        SetWindowLongPtrW(g_hooked_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prev_orig));
    }
    // Publish current WNDPROC before installing hk_WndProc so concurrent messages never observe nullptr.
    auto cur_proc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
    if (cur_proc && cur_proc != &hk_WndProc) {
        g_orig_wndproc.store(cur_proc, std::memory_order_release);
    }
    auto installed_prev =
        reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hk_WndProc)));
    if (installed_prev && installed_prev != &hk_WndProc) {
        g_orig_wndproc.store(installed_prev, std::memory_order_release);
    }
    g_hooked_hwnd = installed_prev ? hwnd : nullptr;
}

// ---------------------------------------------------------------------------------------------
// Capture transitions
// ---------------------------------------------------------------------------------------------

void begin_capture(HWND hwnd) {
    const Config& cfg = config();
    g_block_game_buttons.store(cfg.block_game_mouse_buttons, std::memory_order_relaxed);
    g_debug.store(cfg.mouse_debug_log, std::memory_order_relaxed);
    g_restore_cursor_pos = cfg.restore_cursor_pos;
    g_suppress_buttons_until_up.store(false, std::memory_order_relaxed);
    g_flush_di8_state_once.store(false, std::memory_order_relaxed);
    g_flush_di8_data_once.store(false, std::memory_order_relaxed);
    g_wnd_wheel_seen.store(false, std::memory_order_relaxed);
    g_wnd_char_seen.store(false, std::memory_order_relaxed);
    g_wnd_key_seen.store(false, std::memory_order_relaxed);
    std::memset(g_prev_text_vks, 0, sizeof(g_prev_text_vks));
    g_was_text_input = false;
    {
        std::scoped_lock lock(g_mouse_mtx);
        g_last_raw = {};
    }

    real_get_cursor_pos(&g_frozen_pos);
    g_has_saved_clip = (GetClipCursor(&g_saved_clip) != FALSE);
    real_clip_cursor(nullptr);

    {
        std::scoped_lock lock(g_show_mtx);
        int count = real_show_cursor(TRUE);
        g_forced_shows = 1;
        while (count < 0 && g_forced_shows < 64) {
            count = real_show_cursor(TRUE);
            ++g_forced_shows;
        }
        g_game_show_count = count - g_forced_shows;
        g_pending_show_delta = 0;
    }

    POINT client = g_frozen_pos;
    const bool has_client = hwnd && ScreenToClient(hwnd, &client);
    {
        std::scoped_lock lock(g_mouse_mtx);
        if (has_client) g_vmouse.reset(static_cast<float>(client.x), static_cast<float>(client.y));
        else g_vmouse.reset(g_vmouse.width() * 0.5f, g_vmouse.height() * 0.5f);
        for (int b = 0; b < 3; ++b) g_raw_buttons[b] = g_di8_buttons[b] = false;
    }

    g_configured_mode = parse_cursor_mode(cfg.overlay_cursor);
    g_resolver.configure(g_configured_mode);
    g_last_screen_pos = g_frozen_pos;
    g_has_last_screen_pos = true;
    g_owner.store(static_cast<int>(g_resolver.owner()), std::memory_order_relaxed);

    attach_window(hwnd);
    g_captured.store(true, std::memory_order_release);
    if (g_debug.load(std::memory_order_relaxed)) {
        log("mouse_diag: capture begin pos=({},{}) mode={} game_show_count={}", g_frozen_pos.x, g_frozen_pos.y,
            to_string(g_resolver.mode()), g_game_show_count);
    }
}

void end_capture() {
    g_captured.store(false, std::memory_order_release);
    g_flush_di8_state_once.store(true, std::memory_order_release);
    g_flush_di8_data_once.store(true, std::memory_order_release);
    g_suppress_buttons_until_up.store(true, std::memory_order_release);

    g_has_last_screen_pos = false;
    {
        std::scoped_lock lock(g_mouse_mtx);
        for (int b = 0; b < 3; ++b) g_raw_buttons[b] = g_di8_buttons[b] = false;
    }
    if (g_hooked_hwnd && GetCapture() == g_hooked_hwnd) {
        ReleaseCapture();
    }

    if (g_has_saved_clip) real_clip_cursor(&g_saved_clip);
    if (g_restore_cursor_pos) real_set_cursor_pos(g_frozen_pos.x, g_frozen_pos.y);

    {
        std::scoped_lock lock(g_show_mtx);
        for (int i = 0; i < g_forced_shows; ++i) real_show_cursor(FALSE);
        for (; g_pending_show_delta > 0; --g_pending_show_delta) real_show_cursor(TRUE);
        for (; g_pending_show_delta < 0; ++g_pending_show_delta) real_show_cursor(FALSE);
        g_forced_shows = 0;
    }

    if (ImGui::GetCurrentContext() != nullptr) {
        ImGuiIO& io = ImGui::GetIO();
        for (int b = 0; b < 3; ++b) io.AddMouseButtonEvent(b, false);
    }

    if (g_debug.load(std::memory_order_relaxed)) {
        log("mouse_diag: capture end setpos={} getpos={} phys={} curinfo={} clip={} setcur={} show={} keys={} kbd={} raw={} rawbuf={} di8_s={} di8_d={} wnd={}",
            g_diag.setpos.load(), g_diag.getpos.load(), g_diag.getphyspos.load(), g_diag.getcurinfo.load(),
            g_diag.clip.load(), g_diag.setcursor.load(), g_diag.showcursor.load(), g_diag.keystate.load(),
            g_diag.kbdstate.load(), g_diag.raw.load(), g_diag.rawbuf.load(), g_diag.di8_state.load(),
            g_diag.di8_data.load(), g_diag.wnd_mouse.load());
    }
}

bool cursor_at_screen_edge(const POINT& pt) {
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return pt.x <= vx || pt.y <= vy || pt.x >= vx + vw - 1 || pt.y >= vy + vh - 1;
}

bool enter_overlay_scope() {
    const bool prev = t_in_overlay;
    t_in_overlay = true;
    return prev;
}

void leave_overlay_scope(bool prev) { t_in_overlay = prev; }

void ensure_hooks() {
    if (!g_hooks_attempted) {
        g_hooks_attempted = true;
        auto& h = hk();
        if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
            auto hook_u32 = [u32](safetyhook::InlineHook& slot, const char* name, auto detour) {
                if (void* p = reinterpret_cast<void*>(GetProcAddress(u32, name))) {
                    install_inline_hook(slot, p, reinterpret_cast<void*>(detour));
                }
            };
            hook_u32(h.set_cursor_pos, "SetCursorPos", &hk_SetCursorPos);
            hook_u32(h.clip_cursor, "ClipCursor", &hk_ClipCursor);
            hook_u32(h.get_cursor_pos, "GetCursorPos", &hk_GetCursorPos);
            hook_u32(h.get_physical_cursor_pos, "GetPhysicalCursorPos", &hk_GetPhysicalCursorPos);
            hook_u32(h.get_cursor_info, "GetCursorInfo", &hk_GetCursorInfo);
            hook_u32(h.set_cursor, "SetCursor", &hk_SetCursor);
            hook_u32(h.show_cursor, "ShowCursor", &hk_ShowCursor);
            hook_u32(h.get_async_key_state, "GetAsyncKeyState", &hk_GetAsyncKeyState);
            hook_u32(h.get_key_state, "GetKeyState", &hk_GetKeyState);
            hook_u32(h.get_keyboard_state, "GetKeyboardState", &hk_GetKeyboardState);
            hook_u32(h.get_raw_input_data, "GetRawInputData", &hk_GetRawInputData);
            hook_u32(h.get_raw_input_buffer, "GetRawInputBuffer", &hk_GetRawInputBuffer);
            log("input_capture: user32 hooks cursor={} phys={} info={} show={} keys={} kbd={} raw={} rawbuf={}",
                static_cast<bool>(h.get_cursor_pos), static_cast<bool>(h.get_physical_cursor_pos),
                static_cast<bool>(h.get_cursor_info), static_cast<bool>(h.show_cursor),
                static_cast<bool>(h.get_async_key_state) && static_cast<bool>(h.get_key_state),
                static_cast<bool>(h.get_keyboard_state), static_cast<bool>(h.get_raw_input_data),
                static_cast<bool>(h.get_raw_input_buffer));
        }
    }
    ensure_di8_hooks();
}

bool is_captured() { return g_captured.load(std::memory_order_acquire); }

void set_captured(bool captured, void* hwnd_ptr) {
    HWND hwnd = static_cast<HWND>(hwnd_ptr);
    const bool was = g_captured.load(std::memory_order_acquire);
    if (captured && !was) begin_capture(hwnd);
    else if (!captured && was) end_capture();

    if (captured) {
        // Keep the cursor free even if the system re-applies a clip (e.g. on activation).
        real_clip_cursor(nullptr);
        attach_window(hwnd);
    }
}

void feed_imgui(ImGuiIO& io) {
    {
        std::scoped_lock lock(g_mouse_mtx);
        g_vmouse.set_bounds(io.DisplaySize.x, io.DisplaySize.y);
    }
    if (!g_captured.load(std::memory_order_acquire)) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        io.MouseDrawCursor = false;
        return;
    }
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NoMouseCursorChange;

    // Apply live overlay_cursor changes (from F8 UI or F10 reload) without closing the menu.
    if (const CursorMode desired = parse_cursor_mode(config().overlay_cursor); desired != g_configured_mode) {
        g_configured_mode = desired;
        g_resolver.configure(desired);
    }

    HWND hwnd = static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandle);

    POINT screen{};
    const bool has_screen = real_get_cursor_pos(&screen) != FALSE;
    const bool system_moved = has_screen && g_has_last_screen_pos &&
                              (screen.x != g_last_screen_pos.x || screen.y != g_last_screen_pos.y);
    if (has_screen) {
        g_last_screen_pos = screen;
        g_has_last_screen_pos = true;
    }
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    OverlayScope ci_scope;
    const bool system_visible = GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) != 0;
    const bool at_edge = has_screen && cursor_at_screen_edge(screen);

    POINT client = screen;
    const bool has_client = has_screen && hwnd && ScreenToClient(hwnd, &client);

    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float wheel = 0.0f;
    bool rel_buttons[3]{};
    const CursorOwner prev_owner = g_resolver.owner();
    const bool prev_tracks = g_resolver.system_tracks();
    CursorOwner owner{};
    {
        std::scoped_lock lock(g_mouse_mtx);
        owner = g_resolver.update(system_moved, system_visible, at_edge, g_vmouse.take_motion());
        if (g_resolver.system_tracks() && has_client) {
            g_vmouse.sync_position(static_cast<float>(client.x), static_cast<float>(client.y));
        }
        pos_x = g_vmouse.x();
        pos_y = g_vmouse.y();
        wheel = g_vmouse.take_wheel();
        for (int b = 0; b < 3; ++b) rel_buttons[b] = g_raw_buttons[b] || g_di8_buttons[b];
    }
    g_owner.store(static_cast<int>(owner), std::memory_order_relaxed);

    io.AddMousePosEvent(pos_x, pos_y);

    const bool focused = hwnd && GetForegroundWindow() == hwnd;
    const int vks[3] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
    for (int b = 0; b < 3; ++b) {
        const bool async_down = focused && (real_async_key_state(vks[b]) & 0x8000) != 0;
        io.AddMouseButtonEvent(b, async_down || rel_buttons[b]);
    }
    if (wheel != 0.0f && !g_wnd_wheel_seen.load(std::memory_order_relaxed)) io.AddMouseWheelEvent(0.0f, wheel);

    // Fallback for games (e.g. DirectInput8) whose message loop skips TranslateMessage / WM_CHAR.
    if (focused && io.WantTextInput) {
        if (!g_was_text_input) {
            // Seed currently-held keys so clicking into a box while holding a key never fires a bogus press.
            for (int vk = 0; vk < 256; ++vk) {
                g_prev_text_vks[vk] = (real_async_key_state(vk) & 0x8000) != 0;
            }
            g_was_text_input = true;
        }
        const bool need_char = !g_wnd_char_seen.load(std::memory_order_relaxed);
        const bool need_key = !g_wnd_key_seen.load(std::memory_order_relaxed);
        if (need_char || need_key) {
            auto poll_edge = [&](int vk) -> bool {
                const bool down = (real_async_key_state(vk) & 0x8000) != 0;
                const bool fired = down && !g_prev_text_vks[vk];
                g_prev_text_vks[vk] = down;
                return fired;
            };
            auto poll_key = [&](int vk, ImGuiKey key) {
                const bool down = (real_async_key_state(vk) & 0x8000) != 0;
                if (down != g_prev_text_vks[vk]) {
                    g_prev_text_vks[vk] = down;
                    if (need_key) io.AddKeyEvent(key, down);
                }
            };
            if (need_char) {
                for (int d = 0; d <= 9; ++d) {
                    const bool k0 = poll_edge('0' + d);
                    const bool k1 = poll_edge(VK_NUMPAD0 + d);
                    if (k0 || k1) io.AddInputCharacter(static_cast<unsigned int>('0' + d));
                }
                const bool p0 = poll_edge(VK_OEM_PERIOD);
                const bool p1 = poll_edge(VK_DECIMAL);
                const bool p2 = poll_edge(VK_OEM_COMMA);
                const bool is_ru = (PRIMARYLANGID(LOWORD(GetKeyboardLayout(0))) == LANG_RUSSIAN);
                const bool p3 = is_ru && poll_edge(VK_OEM_2);
                if (p0 || p1 || p2 || p3) io.AddInputCharacter('.');
                const bool m0 = poll_edge(VK_OEM_MINUS);
                const bool m1 = poll_edge(VK_SUBTRACT);
                if (m0 || m1) io.AddInputCharacter('-');
            }
            if (need_key) {
                poll_key(VK_BACK, ImGuiKey_Backspace);
                poll_key(VK_DELETE, ImGuiKey_Delete);
                poll_key(VK_LEFT, ImGuiKey_LeftArrow);
                poll_key(VK_RIGHT, ImGuiKey_RightArrow);
                poll_key(VK_HOME, ImGuiKey_Home);
                poll_key(VK_END, ImGuiKey_End);
                poll_key(VK_RETURN, ImGuiKey_Enter);
                poll_key(VK_ESCAPE, ImGuiKey_Escape);
            }
        }
    } else {
        g_was_text_input = false;
    }

    io.MouseDrawCursor = (owner == CursorOwner::Software);
    if (has_client && client.x >= 0 && client.y >= 0 && client.x < static_cast<LONG>(io.DisplaySize.x) &&
        client.y < static_cast<LONG>(io.DisplaySize.y)) {
        real_set_cursor(owner == CursorOwner::System ? arrow_cursor() : nullptr);
    }

    if (g_debug.load(std::memory_order_relaxed)) {
        if (owner != prev_owner || g_resolver.system_tracks() != prev_tracks) {
            log("mouse_diag: cursor owner={} position_source={} visible={}", to_string(owner),
                g_resolver.system_tracks() ? "system" : "relative", system_visible);
        }
        static auto s_last = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        if (now - s_last >= std::chrono::milliseconds(500)) {
            s_last = now;
            log("mouse_diag: tick owner={} pos=({:.0f},{:.0f}) real=({},{}) raw={} di8_s={} di8_d={} keys={} wnd={}",
                to_string(owner), pos_x, pos_y, screen.x, screen.y, g_diag.raw.load(), g_diag.di8_state.load(),
                g_diag.di8_data.load(), g_diag.keystate.load(), g_diag.wnd_mouse.load());
        }
    }
}

void shutdown_input_capture() {
    if (g_captured.load(std::memory_order_acquire)) {
        set_captured(false, nullptr);
    }
    WNDPROC orig = g_orig_wndproc.load(std::memory_order_acquire);
    if (g_hooked_hwnd && orig && IsWindow(g_hooked_hwnd)) {
        SetWindowLongPtrW(g_hooked_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
    }
    g_hooked_hwnd = nullptr;
    g_orig_wndproc.store(nullptr, std::memory_order_release);

    auto& h = hk();
    h.di8a_get_device_data = {};
    h.di8a_get_device_state = {};
    h.di8_get_device_data = {};
    h.di8_get_device_state = {};
    h.di8_create_device = {};
    h.di8_create = {};
    h.get_raw_input_buffer = {};
    h.get_raw_input_data = {};
    h.get_keyboard_state = {};
    h.get_key_state = {};
    h.get_async_key_state = {};
    h.show_cursor = {};
    h.set_cursor = {};
    h.get_cursor_info = {};
    h.get_physical_cursor_pos = {};
    h.get_cursor_pos = {};
    h.clip_cursor = {};
    h.set_cursor_pos = {};
}

} // namespace

void register_input_capture() {
    retrocc::input_capture::register_backend({
        .ensure_hooks = &ensure_hooks,
        .set_captured = &set_captured,
        .is_captured = &is_captured,
        .feed_imgui = &feed_imgui,
        .enter_overlay_scope = &enter_overlay_scope,
        .leave_overlay_scope = &leave_overlay_scope,
    });
    retrocc::ProfileHost::register_shutdown_hook(&shutdown_input_capture);
}

} // namespace retrocc::backends::input
