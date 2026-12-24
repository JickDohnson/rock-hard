// The player's controls on the Windows ports. SPDX-License-Identifier: GPL-3.0-or-later
//
// The controller is taken where GTA takes it: from its GameInput, which the port provides. The way in is PandaMart's
// (GPL-3.0-or-later, crates/phonemod-hle/src/title.rs and src/input/gameinput.rs): the port's GameInputCreate is called
// through GTA's own import of it, and the object's methods are wrapped.
// The ports read the keyboard with GetAsyncKeyState and the mouse from the window's messages, and make a controller of
// both. So while Rock Hard has the controls, those two are kept from them as well.
#pragma once
#include <windows.h>
#include <psapi.h>
#include "MinHook.h"
#include "../pengvin_abi.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace input {
inline std::function<void(const std::string&)> say = [](const std::string&) {};
inline Callbacks* mod = nullptr;            // who hears of it all
inline std::atomic<bool> captured{false};   // Rock Hard has the controls
inline std::atomic<bool> pointer_shown{false};
inline std::atomic<HWND> window{nullptr};
inline std::atomic<int64_t> mouse_moved{0};
inline int64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ---------------------------------------------------------------- the controller
using This = void*;
using Current = HRESULT(WINAPI*)(This, uint32_t kind, void* device, This* out);
using Other = HRESULT(WINAPI*)(This, This from, uint32_t kind, void* device, This* out);
using GetState = bool(WINAPI*)(This, Pad*);
using Count = uint32_t(WINAPI*)(This);
using Keys = uint32_t(WINAPI*)(This, uint32_t, void*);
using Stamp = uint64_t(WINAPI*)(This);
using Release = ULONG(WINAPI*)(This);
enum { CURRENT = 4, NEXT = 5, PREVIOUS = 6, TIMESTAMP = 5, KEY_COUNT = 14, KEY_STATE = 15, GAMEPAD_STATE = 22 };
constexpr uint32_t KIND_GAMEPAD = 0x00040000;
inline This object = nullptr;
inline Current was_current;
inline Other was_next, was_previous;
inline GetState was_state;
inline Count was_count;
inline Keys was_keys;
inline std::atomic<bool> wrapped{false};
inline std::atomic<uint64_t> newest{0};
inline void** table(void* o) { return *static_cast<void***>(o); }

inline bool readable(const void* at, size_t n) {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(at, &m, sizeof m) || m.State != MEM_COMMIT || m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return static_cast<const char*>(at) + n <= static_cast<const char*>(m.BaseAddress) + m.RegionSize;
}
// One at a time. GTA's thread and ours both come here, for tables that can lie on one page: the one that was done first
// made the page read-only again under the other, and GTA crashed. Seen on VODKA 0.9.2.
inline std::mutex swap_mx;
template <class F> bool swap_slot(void** slot, F ours, F& was) {
    std::lock_guard l(swap_mx);
    if (!readable(slot, 8)) return false;
    DWORD old = 0;
    if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) return false;
    was = reinterpret_cast<F>(*slot);
    std::atomic_thread_fence(std::memory_order_release);
    InterlockedExchangePointer(slot, reinterpret_cast<void*>(ours));
    VirtualProtect(slot, 8, old, &old);
    return true;
}
inline bool WINAPI my_state(This r, Pad* p) {
    const bool ok = was_state(r, p);
    if (!ok || !p || !mod->on_gamepad) return ok;
    if (captured) { *p = {}; return ok; }    // Rock Hard reads it by itself (poll)
    // GTA also looks back at readings it had. Those must not count as a press again.
    const uint64_t at = reinterpret_cast<Stamp>(table(r)[TIMESTAMP])(r);
    if (at < newest && newest - at < 1000000000) return ok;
    newest = at;
    mod->on_gamepad(mod->user, 0, true, p);
    return ok;
}
inline uint32_t WINAPI my_count(This r) { return captured ? 0 : was_count(r); }
inline uint32_t WINAPI my_keys(This r, uint32_t n, void* out) { return captured ? 0 : was_keys(r, n, out); }
inline void wrap_reading(This* out) {       // one table serves every reading
    if (wrapped || !out || !*out || wrapped.exchange(true)) return;
    void** t = table(*out);
    const bool keys = swap_slot(&t[KEY_COUNT], &my_count, was_count) && swap_slot(&t[KEY_STATE], &my_keys, was_keys);
    const bool pad = swap_slot(&t[GAMEPAD_STATE], &my_state, was_state);
    say(std::string("controls: the controller is ") + (pad ? "" : "NOT ") + "shared with Rock Hard" + (keys ? "" : ", the keyboard's readings are not"));
}
inline HRESULT WINAPI my_current(This t, uint32_t kind, void* device, This* out) { const HRESULT hr = was_current(t, kind, device, out); if (SUCCEEDED(hr)) wrap_reading(out); return hr; }
inline HRESULT WINAPI my_next(This t, This from, uint32_t kind, void* device, This* out) { const HRESULT hr = was_next(t, from, kind, device, out); if (SUCCEEDED(hr)) wrap_reading(out); return hr; }
inline HRESULT WINAPI my_previous(This t, This from, uint32_t kind, void* device, This* out) { const HRESULT hr = was_previous(t, from, kind, device, out); if (SUCCEEDED(hr)) wrap_reading(out); return hr; }

// The place in GTA's image where its GameInputCreate is, or null.
inline void** import_slot(char* base) {
    if (!readable(base, 0x1000)) return nullptr;
    const auto u32 = [](const char* at) { uint32_t v; std::memcpy(&v, at, 4); return v; };
    if (base[0] != 'M' || base[1] != 'Z') return nullptr;
    const char* pe = base + u32(base + 0x3c);
    if (!readable(pe, 256) || std::memcmp(pe, "PE\0\0", 4)) return nullptr;
    const uint32_t dir = u32(pe + 24 + 112 + 8), size = u32(pe + 24 + 56);
    if (!dir || dir + 20 > size) return nullptr;
    const auto name_of = [&](const char* d) -> const char* {    // null: not an import's entry
        if (d < base || d + 20 > base + size || !readable(d, 20)) return nullptr;
        const uint32_t name = u32(d + 12);
        if (!name || name >= size - 64 || !u32(d + 16) || u32(d + 16) >= size || !readable(base + name, 16)) return nullptr;
        const size_t n = strnlen(base + name, 64);
        return n > 4 && n < 64 && !_strnicmp(base + name + n - 4, ".dll", 4) ? base + name : nullptr;
    };
    for (int step : {20, -20})              // the port may have moved the start of the list, so both ways
        for (const char* d = base + dir + (step < 0 ? step : 0); const char* name = name_of(d); d += step) {
            if (_stricmp(name, "gameinput.dll")) continue;
            const uint32_t names = u32(d) ? u32(d) : u32(d + 16), slots = u32(d + 16);
            for (uint32_t k = 0; k < 64 && readable(base + names + k * 8, 8); ++k) {
                uint64_t e;
                std::memcpy(&e, base + names + k * 8, 8);
                if (!e) break;
                const bool by_number = e >> 63 && uint16_t(e) == 1;
                const char* n = base + (e & 0x7fffffff) + 2;
                if (by_number || (!(e >> 63) && (e & 0x7fffffff) < size - 32 && readable(n, 16) && !strncmp(n, "GameInputCreate", 16))) return reinterpret_cast<void**>(base + slots + k * 8);
            }
        }
    return nullptr;
}
inline bool find_pad() {                    // from our thread, until it works
    HMODULE all[1024];
    DWORD bytes = 0;
    if (!EnumProcessModules(GetCurrentProcess(), all, sizeof all, &bytes)) return false;
    for (DWORD i = 0; i < std::min<DWORD>(bytes / sizeof(HMODULE), 1024); ++i) {
        void** slot = import_slot(reinterpret_cast<char*>(all[i]));
        if (!slot || !readable(slot, 8)) continue;
        void* create = *slot;
        if (!create || uintptr_t(create) < 0x100000000 || !readable(create, 1)) continue;   // not bound yet
        const HRESULT hr = reinterpret_cast<HRESULT(WINAPI*)(This*)>(create)(&object);
        if (FAILED(hr) || !object) { object = nullptr; say("controls: GTA's GameInput says " + std::to_string(uint32_t(hr))); continue; }
        void** t = table(object);
        const bool ok = swap_slot(&t[CURRENT], &my_current, was_current);
        if (ok) { swap_slot(&t[NEXT], &my_next, was_next); swap_slot(&t[PREVIOUS], &my_previous, was_previous); }
        say(ok ? "controls: found GTA's GameInput" : "controls: GTA's GameInput can't be wrapped");
        return ok;                          // the object is kept, for poll
    }
    return false;
}
// GTA asks only once for each of its frames. While Rock Hard has the controls they are read as they come, by going from
// one reading to the next.
inline void poll(const std::atomic<bool>& on) {
    This last = nullptr;
    const auto drop = [&] { if (last) reinterpret_cast<Release>(table(last)[2])(last); last = nullptr; };
    int64_t looked = 0, told = 0;
    while (on) {
        if (!captured || !object || !wrapped || !was_next) { drop(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
        bool any = false;
        if (!last || ms() - looked > 400) { // the first, and now and then whether another controller is in use
            looked = ms();
            This r = nullptr;
            if (SUCCEEDED(was_current(object, KIND_GAMEPAD, nullptr, &r)) && r) {
                const auto at = [](This x) { return reinterpret_cast<Stamp>(table(x)[TIMESTAMP])(x); };
                if (!last || at(r) > at(last)) { drop(); last = r; any = true; } else reinterpret_cast<Release>(table(r)[2])(r);
            }
        } else if (This r = nullptr; SUCCEEDED(was_next(object, last, KIND_GAMEPAD, nullptr, &r)) && r) { drop(); last = r; any = true; }
        const bool again = !any && last && ms() - told > 30;      // buttons that are held make no new readings, but how long matters
        if (any || again) {
            told = ms();
            Pad p{};
            if (was_state(last, &p)) {
                if (ms() - mouse_moved < 250) p.right_x = p.right_y = 0;     // the port's mouse look
                if (captured && mod->on_gamepad) mod->on_gamepad(mod->user, 0, true, &p);
            }
            if (any) continue;              // there may be more of them
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    drop();
}

// ---------------------------------------------------------------- the keyboard, as the ports ask for it
inline SHORT(WINAPI* was_async)(int) = nullptr;
inline std::atomic<bool> held[256]{};       // when Rock Hard took over: GTA sees those until they are let go
inline std::atomic<bool> hidden[256]{};     // when it gave back: GTA doesn't see those until they are let go
inline std::atomic<bool> eaten[256]{};      // kept from GTA by the mod while GTA has the rest
inline std::atomic<bool> pressed[256]{};    // by the mod, for the player
inline thread_local bool own = false;
inline bool really(int vk) { return (was_async ? was_async(vk) : GetAsyncKeyState(vk)) & 0x8000; }
inline SHORT WINAPI my_async(int vk) {
    const SHORT s = was_async(vk);
    if (own || vk < 1 || vk > 254) return s;
    const bool down = s & 0x8000;
    if (held[vk] && !down) held[vk] = false;
    if (hidden[vk] && !down) hidden[vk] = false;
    const int plain = vk == 0xA0 || vk == 0xA1 ? 0x10 : vk == 0xA2 || vk == 0xA3 ? 0x11 : vk == 0xA4 || vk == 0xA5 ? 0x12 : vk;   // as the messages have them
    if (captured ? !held[vk] : hidden[vk] || eaten[vk] || eaten[plain]) return 0;
    return pressed[vk] ? SHORT(0x8000) : s;
}
// The mouse's raw movement. VODKA asks for it on a thread and a window of its own, so nothing of it passes GTA's window.
// Whichever way a port has, it fetches the numbers with one of these two. A button that is let go is still told, or it
// would stick in GTA.
inline UINT(WINAPI* was_raw)(HRAWINPUT, UINT, LPVOID, PUINT, UINT) = nullptr;
inline UINT(WINAPI* was_raws)(PRAWINPUT, PUINT, UINT) = nullptr;
inline void keep_still(RAWINPUT& r) {
    if (r.header.dwType != RIM_TYPEMOUSE) return;
    RAWMOUSE& m = r.data.mouse;
    const USHORT ups = m.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP | RI_MOUSE_MIDDLE_BUTTON_UP | RI_MOUSE_BUTTON_4_UP | RI_MOUSE_BUTTON_5_UP);
    m.usFlags = MOUSE_MOVE_RELATIVE; m.lLastX = m.lLastY = 0; m.ulRawButtons = 0; m.usButtonData = 0; m.usButtonFlags = ups;
}
inline UINT WINAPI my_raw(HRAWINPUT h, UINT what, LPVOID to, PUINT size, UINT header) {
    const UINT n = was_raw(h, what, to, size, header);
    if (captured && to && what == RID_INPUT && n != UINT(-1) && n >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) keep_still(*static_cast<RAWINPUT*>(to));
    return n;
}
inline UINT WINAPI my_raws(PRAWINPUT to, PUINT size, UINT header) {
    const UINT n = was_raws(to, size, header);
    if (captured && to && n != UINT(-1)) { PRAWINPUT r = to; for (UINT i = 0; i < n; ++i) { keep_still(*r); r = reinterpret_cast<PRAWINPUT>((reinterpret_cast<uintptr_t>(r) + r->header.dwSize + 7) & ~uintptr_t(7)); } }
    return n;
}
// The pointer is the player's meanwhile: the port can't put it back in the middle or lock it in. It gets its lock after.
inline BOOL(WINAPI* was_place)(int, int) = nullptr;
inline BOOL(WINAPI* was_clip)(const RECT*) = nullptr;
inline std::mutex clip_mx;
inline RECT clip_wanted{};
inline bool clip_waits = false;
inline BOOL WINAPI my_place(int x, int y) { return captured ? TRUE : was_place(x, y); }
inline BOOL WINAPI my_clip(const RECT* r) {
    std::lock_guard l(clip_mx);
    if (!captured) { clip_waits = false; return was_clip(r); }
    clip_waits = r != nullptr;
    if (r) { clip_wanted = *r; return TRUE; }
    return was_clip(nullptr);
}
inline void clip_again() { std::lock_guard l(clip_mx); if (clip_waits && !captured && was_clip) was_clip(&clip_wanted); clip_waits = false; }
inline void hook_mouse() {
    const auto hook = [](const char* name, void* ours, void** was) {
        void* f = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("user32.dll"), name));
        MH_STATUS e = MH_CreateHook(f, ours, was);
        if (e == MH_OK) e = MH_EnableHook(f);
        say(std::string("controls: the mouse, ") + name + ": " + MH_StatusToString(e));
    };
    hook("GetRawInputData", reinterpret_cast<void*>(&my_raw), reinterpret_cast<void**>(&was_raw));
    hook("GetRawInputBuffer", reinterpret_cast<void*>(&my_raws), reinterpret_cast<void**>(&was_raws));
    hook("SetCursorPos", reinterpret_cast<void*>(&my_place), reinterpret_cast<void**>(&was_place));
    hook("ClipCursor", reinterpret_cast<void*>(&my_clip), reinterpret_cast<void**>(&was_clip));
}
inline void hook_keys() {
    void* f = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("user32.dll"), "GetAsyncKeyState"));
    MH_STATUS e = MH_CreateHook(f, reinterpret_cast<void*>(&my_async), reinterpret_cast<void**>(&was_async));
    if (e == MH_OK) e = MH_EnableHook(f);
    say(std::string("controls: the keyboard: ") + MH_StatusToString(e));
}

// ---------------------------------------------------------------- the window's messages
inline WNDPROC was_proc = nullptr;
inline UINT changed = 0;                    // our own message: the controls went over
inline std::atomic<uint8_t> toggle_key{0};
inline std::function<void()> on_toggle = [] {};
inline uint8_t mouse_buttons = 0;
inline std::atomic<bool> mouse_was_caught{false};
inline uint8_t modifiers() { return uint8_t((GetKeyState(VK_CONTROL) & 0x8000 ? 1 : 0) | (GetKeyState(VK_SHIFT) & 0x8000 ? 2 : 0) | (GetKeyState(VK_MENU) & 0x8000 ? 4 : 0)); }
inline LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    const auto on = [&] { return CallWindowProcW(was_proc, w, m, wp, lp); };
    if (m == changed && changed) {
        if (wp) {                           // the port lets go of the mouse as it does when another window comes to the front
            RECT clip{}, mine{};
            GetClipCursor(&clip);
            GetClientRect(w, &mine);
            mouse_was_caught = clip.right - clip.left < (mine.right - mine.left) * 9 / 10;
            CallWindowProcW(was_proc, w, WM_KILLFOCUS, 0, 0);
        } else if (GetForegroundWindow() == w) {
            CallWindowProcW(was_proc, w, WM_SETFOCUS, 0, 0);
            clip_again();
            if (mouse_was_caught.exchange(false)) {     // and takes it again with a click, which does nothing else
                POINT p{};
                GetCursorPos(&p);
                ScreenToClient(w, &p);
                CallWindowProcW(was_proc, w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
                CallWindowProcW(was_proc, w, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y));
            }
        }
        return 0;
    }
    const auto mouse = [&](int wheel) {
        if (!captured || !mod->on_mouse) return false;
        return mod->on_mouse(mod->user, mouse_buttons, 0, 0, wheel);
    };
    const auto button = [&](uint8_t bit, bool down) { mouse_buttons = down ? mouse_buttons | bit : mouse_buttons & uint8_t(~bit); return mouse(0) ? LRESULT(0) : on(); };
    switch (m) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            const uint8_t vk = uint8_t(wp);
            const bool down = m == WM_KEYDOWN || m == WM_SYSKEYDOWN, again = lp & (1 << 30);
            if (vk == VK_F4 && GetKeyState(VK_MENU) & 0x8000) return on();       // Alt+F4 stays what it is
            if (vk && vk == toggle_key) { if (down && !again) on_toggle(); eaten[vk] = down; return 0; }
            const bool keep = mod->on_key && mod->on_key(mod->user, vk, down, down && again ? 2 : 1, modifiers());
            if (!captured) eaten[vk] = keep && down;
            return keep ? 0 : on();
        }
        case WM_CHAR: case WM_SYSCHAR: case WM_DEADCHAR: if (captured) return 0; break;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: return button(1, true);
        case WM_LBUTTONUP: return button(1, false);
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: return button(2, true);
        case WM_RBUTTONUP: return button(2, false);
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: return button(4, true);
        case WM_MBUTTONUP: return button(4, false);
        case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_MOUSEHWHEEL: if (captured) return 0; break;
        case WM_MOUSEMOVE: mouse_moved = ms(); if (mouse(0)) return 0; break;
        case WM_MOUSEWHEEL: if (mouse(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)) return 0; break;
        case WM_INPUT: mouse_moved = ms(); if (captured) return DefWindowProcW(w, m, wp, lp); break;
        case WM_SETCURSOR: if (captured && LOWORD(lp) == HTCLIENT) { SetCursor(pointer_shown ? LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)) : nullptr); return TRUE; } break;
        case WM_KILLFOCUS: mouse_buttons = 0; break;
        default: break;
    }
    return on();
}
inline HWND game_window() {                 // the largest of this program's
    struct Found { HWND w; long area; } f{nullptr, 640L * 360};
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        auto& f = *reinterpret_cast<Found*>(p);
        DWORD pid = 0;
        RECT r{};
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(w) && GetClientRect(w, &r) && r.right * r.bottom >= f.area) { f.w = w; f.area = r.right * r.bottom; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&f));
    return f.w;
}
inline void follow_window() {               // from our thread, once a second
    const HWND now = game_window();
    if (!now || now == window) return;
    if (!changed) changed = RegisterWindowMessageW(L"RockHard.Controls");
    window = now;
    was_proc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(now, GWLP_WNDPROC));
    SetWindowLongPtrW(now, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&proc));
    say("controls: hears the window's keys and mouse");
}

// From the mod: it takes the controls, or gives them back.
inline void capture(bool on) {
    if (captured == on) return;
    own = true;
    for (int vk = 1; vk < 255; ++vk) { const bool d = really(vk); held[vk] = on && d; hidden[vk] = !on && d; }
    own = false;
    if (on) mouse_moved = 0;
    captured = on;
    if (window) PostMessageW(window, changed, on, 0);
}
inline size_t key_text(uint8_t vk, uint8_t mods, uint8_t* out, size_t cap) {
    BYTE state[256]{};
    if (mods & 1) state[VK_CONTROL] = 0x80;
    if (mods & 2) state[VK_SHIFT] = 0x80;
    if (mods & 4) state[VK_MENU] = 0x80;
    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
    wchar_t w[8];
    const int n = ToUnicodeEx(vk, MapVirtualKeyW(vk, MAPVK_VK_TO_VSC), state, w, 8, 4, GetKeyboardLayout(0));    // 4: leaves dead keys alone
    if (n <= 0 || w[0] < 32) return 0;
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, w, n, reinterpret_cast<char*>(out), int(cap), nullptr, nullptr);
    return bytes > 0 ? size_t(bytes) : 0;
}
inline bool inject(uint8_t vk, bool down) { // as if the player pressed it
    pressed[vk] = down;
    if (window && was_proc) {
        const LPARAM scan = LPARAM(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
        const HWND w = window;
        CallWindowProcW(was_proc, w, down ? WM_KEYDOWN : WM_KEYUP, vk, down ? scan | 1 : scan | 0xC0000001);
    }
    return true;
}
inline bool focused() { return window && GetForegroundWindow() == window; }
}  // namespace input
