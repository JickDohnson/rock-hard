// Rock Hard on the Windows ports of GTA VI. SPDX-License-Identifier: GPL-3.0-or-later
//
// ../rock_hard.cpp was written for PengVIn on Linux and asks everything of one table, Host. This file fills that table
// on Windows: the screens and frames come from gpu.h, the controls from input.h, the phone's icon and the messages from
// VISE if it is there, the settings from an ini file. The port loads rock-hard.dll from its mods folder.
#include "gpu.h"
#include "input.h"
#include "natives.h"
#include "shim.h"
#include <deque>
#include <sstream>

extern "C" bool pengvin_mod_entry(const Host* h, Callbacks* c) noexcept;

namespace {
HMODULE self;
std::wstring folder;                        // the port's mods folder, with a \ at its end
std::string mod_dir, data_dir;
std::wstring wide(const std::string& s) { std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size())); return w; }
std::string narrow(const std::wstring& w) { std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr); return s; }
std::string str(Utf8 s) { return {reinterpret_cast<const char*>(s.data), s.len}; }
Utf8 u(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

// ---------------------------------------------------------------- the log
std::mutex log_mx;
FILE* log_file;
int log_lines = 0;
void say(const std::string& s) {
    std::lock_guard l(log_mx);
    if (!log_file || ++log_lines > 20000) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(log_file, "%02d:%02d:%02d.%03d  %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, s.c_str());
    std::fflush(log_file);
}

// ---------------------------------------------------------------- the settings: rock-hard.ini, read again when it is changed
struct Setting {
    std::string key, label, about;
    std::vector<std::string> options;       // a choice's
    enum Kind { BOOL, INT, CHOICE } kind;
    int64_t value, usual, min = 0, max = 1, step = 1;
    void (*on_bool)(uintptr_t, uint32_t, bool) = nullptr;
    void (*on_int)(uintptr_t, uint32_t, int64_t) = nullptr;
    void (*on_choice)(uintptr_t, uint32_t, uint32_t) = nullptr;
    uintptr_t user = 0;
};
std::mutex set_mx;
std::deque<Setting> settings;
FILETIME ini_time{};
std::wstring ini() { return folder + L"rock-hard.ini"; }
FILETIME time_of(const std::wstring& path) { WIN32_FILE_ATTRIBUTE_DATA d{}; GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d); return d.ftLastWriteTime; }
std::map<std::string, std::string> read_ini() {
    std::map<std::string, std::string> m;
    FILE* f = _wfopen(ini().c_str(), L"rb");
    if (!f) return m;
    std::string all;
    char b[4096];
    for (size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) all.append(b, n);
    std::fclose(f);
    const auto trim = [](const std::string& s) { const char* W = " \t\r\n"; const size_t a = s.find_first_not_of(W); return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(W) - a + 1); };
    std::istringstream in(all);
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        const size_t e = line.find('=');
        if (!line.empty() && line[0] != ';' && line[0] != '#' && e != std::string::npos) m[trim(line.substr(0, e))] = trim(line.substr(e + 1));
    }
    return m;
}
bool parse(const Setting& s, const std::string& t, int64_t& v) {
    if (s.kind == Setting::BOOL) { v = t == "on" || t == "true" || t == "1" || t == "yes"; return v || t == "off" || t == "false" || t == "0" || t == "no"; }
    char* end = nullptr;
    v = std::strtoll(t.c_str(), &end, 10);
    if (end == t.c_str()) return false;
    v = std::clamp(v, s.min, s.max);
    return true;
}
uint32_t add_setting(Setting s) {
    std::lock_guard l(set_mx);
    static const auto kept = read_ini();
    s.usual = s.value;
    if (const auto i = kept.find(s.key); i != kept.end()) if (int64_t v; parse(s, i->second, v)) s.value = v;
    settings.push_back(std::move(s));
    return uint32_t(settings.size());
}
void write_ini() {
    std::lock_guard l(set_mx);
    std::string t = "; Rock Hard's settings. Change one and save: it is read again while GTA runs.\r\n; In the game itself, Settings has the looks, the controls and the calibration.\r\n";
    for (const Setting& s : settings) {
        if (s.key == "window_monitor") continue;         // it follows GTA's window by itself here
        t += "\r\n; " + s.label + "\r\n; " + s.about + "\r\n";
        if (s.kind == Setting::BOOL) t += "; on or off. Usually " + std::string(s.usual ? "on" : "off") + ".\r\n" + s.key + " = " + (s.value ? "on" : "off") + "\r\n";
        else {
            for (size_t i = 0; i < s.options.size(); ++i) t += ";   " + std::to_string(i) + ": " + s.options[i] + "\r\n";
            t += "; " + std::to_string(s.min) + " to " + std::to_string(s.max) + ". Usually " + std::to_string(s.usual) + ".\r\n" + s.key + " = " + std::to_string(s.value) + "\r\n";
        }
    }
    if (FILE* f = _wfopen(ini().c_str(), L"wb")) { std::fwrite(t.data(), 1, t.size(), f); std::fclose(f); }
    ini_time = time_of(ini());
}
void follow_ini() {
    const FILETIME now = time_of(ini());
    if (!CompareFileTime(&now, &ini_time) || !now.dwHighDateTime) return;
    ini_time = now;
    const auto read = read_ini();
    std::vector<std::pair<Setting, uint32_t>> changed;
    {
        std::lock_guard l(set_mx);
        for (size_t i = 0; i < settings.size(); ++i) {
            Setting& s = settings[i];
            const auto f = read.find(s.key);
            int64_t v;
            if (f == read.end() || !parse(s, f->second, v) || v == s.value) continue;
            s.value = v;
            changed.push_back({s, uint32_t(i + 1)});
        }
    }
    for (auto& [s, id] : changed) {
        say("setting " + s.key + " is " + std::to_string(s.value) + " now");
        if (s.on_bool) s.on_bool(s.user, id, s.value != 0);
        if (s.on_int) s.on_int(s.user, id, s.value);
        if (s.on_choice) s.on_choice(s.user, id, uint32_t(s.value));
    }
}
// PengVIn shows these in GTA's own menu. Here the game's settings screen has them (its tab "In the title"): it gets the list, and
// says what was changed. That comes on another thread, and is done on ours.
// Not the browser's sandbox: the page plays downloaded songs, which it protects from. That one is only in rock-hard.ini.
bool in_game(const Setting& s) { return s.key != "window_monitor" && s.key != "no_sandbox"; }
std::mutex wish_mx;
std::deque<std::pair<std::string, int64_t>> wishes;
void follow_wishes() {
    std::deque<std::pair<std::string, int64_t>> all;
    { std::lock_guard l(wish_mx); all.swap(wishes); }
    bool any = false;
    for (const auto& [key, v] : all) {
        Setting s;
        uint32_t id = 0;
        {
            std::lock_guard l(set_mx);
            for (size_t i = 0; i < settings.size() && !id; ++i) if (settings[i].key == key && in_game(settings[i])) {
                const int64_t to = std::clamp(v, settings[i].min, settings[i].max);
                if (to == settings[i].value) break;
                settings[i].value = to; s = settings[i]; id = uint32_t(i + 1);
            }
        }
        if (!id) continue;
        any = true;
        say("setting " + key + " is " + std::to_string(s.value) + " now");
        if (s.on_bool) s.on_bool(s.user, id, s.value != 0);
        if (s.on_int) s.on_int(s.user, id, s.value);
        if (s.on_choice) s.on_choice(s.user, id, uint32_t(s.value));
    }
    if (any) write_ini();
}
int64_t value_of(uint32_t id) { std::lock_guard l(set_mx); return id && id <= settings.size() ? settings[id - 1].value : 0; }

// ---------------------------------------------------------------- VISE, if it is there
alignas(16) uint8_t ui_table[4096];         // its GameUI table (core/include/vise/game_ui.hpp, MIT)
std::atomic<bool> ui_there{false};
void (*ui_heard)(uintptr_t, Utf8, Utf8) = nullptr;
uintptr_t ui_user = 0;
std::mutex toast_mx;
std::deque<std::pair<std::string, uint32_t>> toasts;
void vise_tick() {                          // on the game's script thread
    static ULONGLONG tried = 0;
    const auto* t = reinterpret_cast<const GameUi*>(ui_table);
    if (!ui_there && GetTickCount64() - tried > 1000) {
        tried = GetTickCount64();
        const HMODULE core = GetModuleHandleW(L"vise_core.dll");
        const auto get = core ? reinterpret_cast<int(__cdecl*)(void*, uint32_t)>(reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_gameui_api"))) : nullptr;
        if (get && get(ui_table, sizeof ui_table) == 1 && t->version == 1 && t->available) {
            ui_there = true;
            say("VISE is here, its GameUI table has " + std::to_string(t->size) + " bytes");
            char p[80];
            std::snprintf(p, sizeof p, "{\"api\":\"0x%llx\",\"ticks\":\"0x0\"}", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ui_table)));
            const std::string name = "vise.gameui.ready", payload = p;
            if (ui_heard) ui_heard(ui_user, u(name), u(payload));
        }
    }
    if (!ui_there) return;
    std::pair<std::string, uint32_t> one;
    { std::lock_guard l(toast_mx); if (toasts.empty()) return; one = toasts.front(); toasts.pop_front(); }
    using Notice = int32_t (*)(void*, int32_t kind, const char* title, const char* body, uint64_t picture, float seconds, const char* const* answers, uint32_t n, uint32_t* id);
    uint32_t id = 0;
    if (const auto show = reinterpret_cast<Notice>(t->status_to_page[1])) show(t->ctx, 1, "Rock Hard", one.first.c_str(), 0, float(one.second) / 1000, nullptr, 0, &id);
}

// ---------------------------------------------------------------- the mod's tick: on the game's script thread, by ViceHook's way
Callbacks mod{};
std::mutex tick_mx;
std::atomic<ULONGLONG> scripted{0};
uint32_t frame = 0;
void tick() { mod.tick(mod.user, frame++, 0, true); }
void (*script_wait)(DWORD) = nullptr;
void script() {
    say("the script runs");
    while (true) {
        scripted = GetTickCount64();
        if (tick_mx.try_lock()) { vise_tick(); tick(); tick_mx.unlock(); }
        script_wait(0);
    }
}

// ---------------------------------------------------------------- the table
Host host{};
void fill() {
    host.abi_version = 1;
    host.size = sizeof host;
    host.mod_id = {reinterpret_cast<const uint8_t*>("rock-hard"), 9};
    host.data_dir = u(data_dir);
    host.mod_dir = u(mod_dir);
    host.log = [](uintptr_t, uint8_t level, Utf8 t) { say((level == 0 ? "ERROR: " : level == 1 ? "warning: " : "") + str(t)); };
    host.toast = [](uintptr_t, Utf8 t, uint32_t ms) { say("message: " + str(t)); std::lock_guard l(toast_mx); if (toasts.size() < 5) toasts.push_back({str(t).substr(0, 250), ms}); };
    host.actions.register_action = [](uintptr_t, const ActionDesc* a) -> uint32_t {     // there is only the one, on Page Up
        input::toggle_key = a->default_key.vk;
        input::on_toggle = [f = a->callback, user = a->user] { f(user, 1); };
        return 1;
    };
    host.actions_ext.get_binding = [](uintptr_t, uint32_t, KeyChord* k, PadChord* p) { if (k) *k = {input::toggle_key, 0}; if (p) *p = {}; return true; };
    host.config.register_bool = [](uintptr_t, Utf8 key, Utf8 label, Utf8 about, bool v, void (*f)(uintptr_t, uint32_t, bool), uintptr_t user) {
        Setting s{str(key), str(label), str(about), {}, Setting::BOOL, v, v};
        s.on_bool = f; s.user = user;
        return add_setting(std::move(s));
    };
    host.config.register_int = [](uintptr_t, Utf8 key, Utf8 label, Utf8 about, int64_t v, int64_t min, int64_t max, int64_t step, void (*f)(uintptr_t, uint32_t, int64_t), uintptr_t user) {
        Setting s{str(key), str(label), str(about), {}, Setting::INT, v, v, min, max, step};
        s.on_int = f; s.user = user;
        return add_setting(std::move(s));
    };
    host.config.register_choice = [](uintptr_t, Utf8 key, Utf8 label, Utf8 about, const Utf8* o, size_t n, uint32_t v, void (*f)(uintptr_t, uint32_t, uint32_t), uintptr_t user) {
        Setting s{str(key), str(label), str(about), {}, Setting::CHOICE, v, v, 0, int64_t(n) - 1};
        for (size_t i = 0; i < n; ++i) s.options.push_back(str(o[i]));
        s.on_choice = f; s.user = user;
        return add_setting(std::move(s));
    };
    host.config.get_bool = [](uintptr_t, uint32_t id) { return value_of(id) != 0; };
    host.config.get_int = [](uintptr_t, uint32_t id) { return value_of(id); };
    host.config.get_choice = [](uintptr_t, uint32_t id) { return uint32_t(value_of(id)); };
    host.input.set_cursor_visible = [](uintptr_t, bool on) { input::pointer_shown = on; };
    host.events.subscribe = [](uintptr_t, Utf8 name, void (*f)(uintptr_t, Utf8, Utf8), uintptr_t user) -> uint64_t { if (str(name) == "vise.gameui.ready") { ui_heard = f; ui_user = user; } return 1; };
    host.events.unsubscribe = [](uintptr_t, uint64_t) { ui_heard = nullptr; return true; };
    host.events.emit = [](uintptr_t, Utf8, Utf8, uint32_t) { return true; };
    host.frames.last_extent = [](uintptr_t, uint32_t* w, uint32_t* h) { return gpu::last_extent(w, h); };
    host.frames.request = [](uintptr_t, uint32_t seq, bool part, const uint32_t (*r)[4]) { gpu::request(seq, part, r); };
    host.frames.has_ready = [](uintptr_t) { return gpu::has_ready(); };
    host.frames.take = [](uintptr_t, void (*f)(uintptr_t, uint32_t, uint32_t, uint32_t, bool, const uint32_t (*)[4], const uint8_t*, size_t), uintptr_t user) { return gpu::take(f, user); };
    // The icon on the phone. VISE has a way of its own for that, and needs the phone's calls to itself.
    natives::say = say;
    if (GetModuleHandleW(L"vise_core.dll")) say("the icon on the phone is VISE's to add");
    else if (!(natives::title = natives::find_title())) say("no icon on the phone: GTA isn't found in here");
    else { host.title_base = natives::title; host.memory.read = natives::read; host.native_watch.watch = natives::watch; }
    host.input_ext.inject_key = [](uintptr_t, uint8_t vk, bool down) { return input::inject(vk, down); };
    host.texture_layers.set = [](uintptr_t, const TextureLayer* t) { return gpu::set_layer(t); };
    host.texture_layers.clear = [](uintptr_t, uint32_t w, uint32_t h) { return gpu::clear_layer(w, h); };
    host.texture_layers.laid = [](uintptr_t, uint32_t w, uint32_t h) { return gpu::laid(w, h); };
    host.screens.watch = [](uintptr_t, const ScreenWatcher* w, uintptr_t user) { return gpu::watch(w, user); };
    host.screens.unwatch = [](uintptr_t, uint64_t h) { return gpu::unwatch(h); };
    host.screens.paint = [](uintptr_t, uint64_t h, const ScreenPaint* p) { return gpu::paint(h, p); };
    host.input_more.pointer_view = [](uintptr_t, PointerView* v) {
        const HWND w = input::window;
        POINT p{};
        RECT r{};
        if (!w || !GetCursorPos(&p) || !ScreenToClient(w, &p) || !GetClientRect(w, &r) || r.right < 1 || r.bottom < 1) return false;
        v->flags = 0;
        v->x = (float(p.x) + 0.5f) / float(r.right);
        v->y = (float(p.y) + 0.5f) / float(r.bottom);
        v->picture[0] = v->picture[1] = 0;
        v->picture[2] = v->picture[3] = 1;
        return true;
    };
    host.keyboard.key_text = [](uintptr_t, uint8_t vk, uint8_t mods, uint8_t* out, size_t cap) { return input::key_text(vk, mods, out, cap); };
    host.keyboard.window_state = [](uintptr_t) -> uint32_t { return input::focused() ? WINDOW_FOCUSED : 0; };
}

void about() {
    using Version = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    if (const auto get = reinterpret_cast<Version>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlGetVersion")))) get(&v);
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* name = wcsrchr(exe, L'\\');              // never the folder: it can hold the player's name
    say("Rock Hard " RH_VERSION " for Windows. Program: " + narrow(name ? name + 1 : exe) + ". Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber));
}

DWORD WINAPI run(void*) {
    about();
    ULONGLONG shown = 0;
    for (;; Sleep(250)) {                   // GTA's own Direct3D device first: ours must not be made before it
        if (!GetModuleHandleA("d3d12.dll") || !input::game_window()) { shown = 0; continue; }
        if (!shown) shown = GetTickCount64();
        if (GetTickCount64() - shown > RH_SETTLE_MS) break;
    }
    if (GetFileAttributesW(wide(mod_dir + "\\app\\rock-hard.exe").c_str()) == INVALID_FILE_ATTRIBUTES) say("ERROR: the rock-hard folder isn't beside rock-hard.dll in the mods folder. Copy both.");
    // Windows' usual timer is too coarse to follow GTA's frames.
    if (const auto set = reinterpret_cast<LONG(NTAPI*)(ULONG, BOOLEAN, ULONG*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtSetTimerResolution")))) { ULONG now; set(5000, TRUE, &now); }
    gpu::say = input::say = say;
    input::mod = &mod;
    mod.size = sizeof mod;
    fill();
    if (!pengvin_mod_entry(&host, &mod)) { say("ERROR: Rock Hard's own part doesn't start"); return 0; }
    write_ini();
    if (!gpu::install()) { say("ERROR: GTA's screens can't be reached, so Rock Hard stays off"); return 0; }
    input::hook_keys();
    input::hook_mouse();
    static std::atomic<bool> on{true};
    std::thread([] { gpu::work_loop(on); }).detach();
    std::thread([] { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); input::poll(on); }).detach();
    say("ready");
    bool pad = false, registered = false, warned = false;
    const ULONGLONG began = GetTickCount64();
    ULONGLONG slow = 0, noted = began;
    int minutes = 0;
    for (;; Sleep(16)) {
        const ULONGLONG now = GetTickCount64();
        follow_wishes();
        if (now - slow > 1000) {
            slow = now;
            gpu::hook_wanted();
            input::follow_window();
            follow_ini();
            if (!pad) pad = input::find_pad();
            if (!pad && !warned && now - began > 60000) { warned = true; say("warning: GTA's GameInput isn't found, so a controller doesn't work in Rock Hard. The keyboard does."); }
            if (!registered) if (const HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) {
                registered = true;
                const auto add = reinterpret_cast<void(__cdecl*)(HMODULE, void (*)())>(reinterpret_cast<void*>(GetProcAddress(vh, "scriptRegister")));
                script_wait = reinterpret_cast<void(__cdecl*)(DWORD)>(reinterpret_cast<void*>(GetProcAddress(vh, "scriptWait")));
                if (add && script_wait) { add(self, script); say("the script is given to ViceHook"); }
            }
            if (now - noted > 60000 && minutes++ < 120) {
                noted = now;
                std::string s = "so far: " + std::to_string(gpu::presents.load()) + " frames shown, " + std::to_string(gpu::taken.load()) + " read; screens:";
                std::lock_guard l(gpu::mx);
                for (const auto& [r, one] : gpu::seen) s += " " + std::to_string(one.w) + "x" + std::to_string(one.h) + " drawn " + std::to_string(one.draws) + " times";
                say(s);
            }
        }
        // Without ViceHook or VISE, and while GTA's scripts stand still, the ticks come from here. The icon needs VISE.
        if (now - scripted > 2000 && (now - began > 20000 || scripted) && tick_mx.try_lock()) { tick(); tick_mx.unlock(); }
    }
}
}  // namespace

namespace win {
uint64_t now_ns() {                         // as libuv does for process.hrtime
    static const uint64_t f = [] { LARGE_INTEGER i; QueryPerformanceFrequency(&i); return uint64_t(i.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const uint64_t n = uint64_t(c.QuadPart);
    return n / f * 1000000000u + n % f * 1000000000u / f;
}
void capture(bool on) { input::capture(on); }
bool there(const std::string& path) { return GetFileAttributesW(wide(path).c_str()) != INVALID_FILE_ATTRIBUTES; }
void drop(const std::string& path) { DeleteFileW(wide(path).c_str()); }
std::string settings_list() {
    const auto q = [](const std::string& t) { std::string o = "\""; for (char c : t) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; };
    std::string t = "[";
    std::lock_guard l(set_mx);
    for (const Setting& s : settings) {
        if (!in_game(s)) continue;
        t += std::string(t.size() > 1 ? "," : "") + "{\"key\":" + q(s.key) + ",\"label\":" + q(s.label) + ",\"about\":" + q(s.about) + ",\"kind\":" + (s.kind == Setting::BOOL ? "\"bool\"" : s.kind == Setting::INT ? "\"int\"" : "\"choice\"")
           + ",\"value\":" + std::to_string(s.value) + ",\"min\":" + std::to_string(s.min) + ",\"max\":" + std::to_string(s.max) + ",\"step\":" + std::to_string(s.step) + ",\"options\":[";
        for (size_t i = 0; i < s.options.size(); ++i) t += (i ? "," : "") + q(s.options[i]);
        t += "]}";
    }
    return t + "]";
}
void wish(const std::string& key, int64_t value) { std::lock_guard l(wish_mx); if (wishes.size() < 100) wishes.push_back({key, value}); }
std::string window_place() {
    const HWND w = input::window;
    if (!w) return "";
    const auto was = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    RECT r{};
    POINT p{};
    const bool ok = GetClientRect(w, &r) && ClientToScreen(w, &p) && !IsIconic(w) && r.right > 0;
    if (was) SetThreadDpiAwarenessContext(was);
    return ok ? std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(r.right) + " " + std::to_string(r.bottom) : "";
}
void frame_taken(uint64_t& ns, uint64_t& number) { ns = gpu::shot_ns; number = gpu::shot_number; }
FILE* open_file(const char* path, const char* mode) { return _wfopen(wide(path).c_str(), wide(mode).c_str()); }
}  // namespace win

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    self = module;
    DisableThreadLibraryCalls(module);
    std::wstring path(32768, 0);
    path.resize(GetModuleFileNameW(module, path.data(), DWORD(path.size())));
    folder = path.substr(0, path.find_last_of(L'\\') + 1);
    mod_dir = narrow(folder + L"rock-hard");
    wchar_t local[MAX_PATH] = L"";
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    data_dir = narrow(n && n < MAX_PATH - 16 ? std::wstring(local) + L"\\Rock Hard" : folder + L"rock-hard-data");
    CreateDirectoryW(wide(data_dir).c_str(), nullptr);
    log_file = _wfopen((folder + L"rock-hard.log").c_str(), L"w");
    HMODULE pin;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&DllMain), &pin);
    if (const HANDLE t = CreateThread(nullptr, 0, run, nullptr, 0, nullptr)) CloseHandle(t);
    return TRUE;
}
