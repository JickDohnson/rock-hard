#include <algorithm>
#include <sys/uio.h>
#include <array>
#include <sys/mman.h>
// A stand-in for PengVIn 0.3.1, VISE's phone and a player. Loads the real mod and plays through it.
//   fake_host <mods/rock-hard folder> <data folder> [no-vise]
#include "../mod/src/pengvin_abi.h"
#include "../mod/src/glass.h"
#include <atomic>
#include <cstdlib>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
using namespace std::chrono_literals;
static std::string mod_dir, data_dir, logs;
static std::mutex log_mx;
static std::map<uint32_t, int64_t> values;
static std::vector<uint8_t> phone;
static std::atomic<int> sets;
static int clears, adds, holds, failures;
static std::atomic<uint64_t> laid;
// The phone's glass in GTA's frame: held at an angle, in perspective, and swaying.
static Aim glass_now() {
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), x = 14 * std::sin(t * 2.2), y = 9 * std::sin(t * 1.7);
    const Point c[4] = {{981 + x, 139 + y}, {1347 + x, 155 + y}, {1250 + x, 877 + y}, {874 + x, 828 + y}};
    return Aim::from(c, 0, 0, 512, 1024);            // from the frame to its 512 x 1024
}
static Point on_frame(double u, double v) {          // the other way, by closing in on it
    const Aim a = glass_now(); Point p{1110, 500};
    for (int i = 0; i < 60; ++i) { const Point q = a(p.x, p.y), qx = a(p.x + 1, p.y), qy = a(p.x, p.y + 1); const double A = qx.x - q.x, B = qy.x - q.x, C = qx.y - q.y, D = qy.y - q.y, d = A * D - B * C, e = u - q.x, f = v - q.y; p.x += (e * D - B * f) / d; p.y += (A * f - e * C) / d; }
    return p;
}
// GTA's data is mapped by the graphics driver, where the kernel's copy fails. Only its code can be read that way. This
// takes the place of the C library's, for the mod too (-rdynamic in run.sh).
static uint8_t* title_image;
extern "C" __attribute__((visibility("default"))) ssize_t process_vm_readv(pid_t, const iovec* to, unsigned long, const iovec* from, unsigned long, unsigned long) {
    const auto* at = static_cast<const uint8_t*>(from->iov_base);
    if (!title_image || at < title_image || at >= title_image + 0xB000000) { errno = EFAULT; return -1; }
    memcpy(to->iov_base, at, from->iov_len);
    return ssize_t(from->iov_len);
}
// ---------------------------------------------------------------- the phone's home screen, as GTA's script keeps it
// The same layout as in the game, and functions that begin with the same bytes. Each allocation also moves the list and
// spoils the old one, as the script's memory may be tidied then.
namespace fake_phone {
constexpr uint64_t OPEN = 0xA6F162820AC173A1, CLOSE = 0x74EC2C525D399F5C, CLEARED = 0xE8F92156D811AA3F, TEXT = 0x2383CE86E9D52467, PEEK = 0x0D8086C86FDC8EFC;
static uint8_t* image; static std::map<uint64_t, NativeWatch> watches; static uint64_t home[8], list[4]; static uint32_t kinds[4][32]; static int told_field, told_append, locks, moved; static bool lucia;
static std::vector<std::array<uint32_t, 4>> boxes; static std::vector<uint8_t> laid_px; static int icon_clears;
static uint64_t* make(size_t words) { return static_cast<uint64_t*>(calloc(words, 8)); }
static uint32_t& w32(uint64_t at) { return *reinterpret_cast<uint32_t*>(at); }
static uint64_t& w64(uint64_t at) { return *reinterpret_cast<uint64_t*>(at); }
static void tidy() { const uint64_t old = list[1]; auto* n = make(5 + 16); memcpy(n, reinterpret_cast<void*>(old), (5 + 16) * 8); list[1] = reinterpret_cast<uint64_t>(n); memset(reinterpret_cast<void*>(old), 0xDD, (5 + 16) * 8); ++moved; }
__attribute__((ms_abi)) static void f_new(uint64_t* out, uint64_t kind) { auto* o = make(6); o[0] = kind; *out = reinterpret_cast<uint64_t>(o); tidy(); }
__attribute__((ms_abi)) static void f_store(uint64_t storage, uint32_t i, uint64_t v) { w64(storage + 0x28 + i * 8ull) = v; }
__attribute__((ms_abi)) static void f_field(uint64_t) { ++told_field; assert(locks == 1); }
__attribute__((ms_abi)) static void f_append(uint64_t at) { ++told_append; assert(locks == 1 && at == reinterpret_cast<uint64_t>(home) + 8 + 0x28); }
__attribute__((ms_abi)) static void f_lock(uint64_t) { ++locks; }
__attribute__((ms_abi)) static void f_unlock(uint64_t) { --locks; }
static void code(uint32_t at, std::vector<uint8_t> begins, std::vector<uint8_t> undo, void* to, std::vector<size_t> also = {}) {
    if (begins.back() == 0xE8) { begins.insert(begins.end(), {0x40, 0, 0, 0}); image[at + begins.size() + 0x40] = 0xC3; }       // its first call: straight back
    for (const uint8_t b : {0x48, 0xB8}) undo.push_back(b);                                                                 // mov rax, to; jmp rax
    for (int i = 0; i < 8; ++i) undo.push_back(uint8_t(reinterpret_cast<uint64_t>(to) >> (i * 8)));
    undo.push_back(0xFF); undo.push_back(0xE0);
    also.push_back(begins.size());
    for (const size_t p : also) memcpy(image + at + p, undo.data(), undo.size());
    memcpy(image + at, begins.data(), begins.size());
}
static void build(Host& h) {
    image = static_cast<uint8_t*>(mmap(nullptr, 0xB000000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    const std::vector<uint8_t> pop3{0x5B, 0x5F, 0x5E};
    const auto undo = [&](uint8_t room, std::vector<uint8_t> pops) { std::vector<uint8_t> u{0x48, 0x83, 0xC4, room}; u.insert(u.end(), pops.begin(), pops.end()); return u; };
    code(0x7CD470, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x5C, 0x24, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD7}, undo(0x30, pop3), reinterpret_cast<void*>(f_new));
    code(0x3DFDBB0, {0x4C, 0x8B, 0x49, 0x20, 0x48, 0x89, 0xC8, 0x45, 0x8B, 0x51, 0x6C, 0x41, 0xF6, 0xC2, 0x1C, 0x74, 0x50}, {}, reinterpret_cast<void*>(f_store), {17 + 0x50});
    code(0x1517F10, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x89, 0xCE, 0xE8}, undo(0x30, pop3), reinterpret_cast<void*>(f_field));
    code(0x44D1310, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x8D, 0x54, 0x24, 0x20, 0x48, 0xC7, 0x02, 0x00, 0x00, 0x00, 0x00, 0xE8}, undo(0x60, pop3), reinterpret_cast<void*>(f_append));
    code(0x4B40, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C}, undo(0x28, {0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0x41, 0x5F}), reinterpret_cast<void*>(f_lock));
    code(0x4D9DAB0, {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF}, {}, reinterpret_cast<void*>(f_unlock), {8 + 0x2A});
    if (std::getenv("RH_OTHER_BUILD")) image[0x44D1310 + 5] ^= 1;
    kinds[0][6] = 0x910D6A0F; kinds[1][6] = 0x3300F2B0; kinds[2][6] = 0x5E564F80;
    h.title_base = reinterpret_cast<uintptr_t>(image); title_image = image;
    h.memory.read = [](uintptr_t at, uint8_t* to, size_t n) { if (at < 0x10000) return false; memcpy(to, reinterpret_cast<void*>(at), n); return true; };
    h.native_watch.watch = [](uintptr_t, const NativeWatch* w) -> uint64_t { assert(w->size == 40); watches[w->hash] = *w; return watches.size(); };
    h.natives.invoke = [](uint64_t hash, const uint64_t*, size_t, uint64_t* out, size_t) { assert(hash == 0x6BB683FC651CCE47); out[0] = lucia ? 0xD058819F : 1; return true; };
}
// As the game's scripts call one: heard before and after it. What it answers may take the place of what it was given.
static bool overwrites = true;
static void native(uint64_t hash, std::vector<uint64_t> args, uint64_t result = 0) {
    const auto w = watches.find(hash); if (w == watches.end()) return;
    uint64_t apart = 0, *results = overwrites ? args.data() : &apart;
    if (w->second.before) w->second.before(w->second.user, hash, args.data(), uint32_t(args.size()), results);
    results[0] = result;
    if (w->second.after) w->second.after(w->second.user, hash, args.data(), uint32_t(args.size()), results);
}
static void message(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { static uint32_t m[4]; m[0] = a; m[1] = b; m[2] = c; m[3] = d; native(PEEK, {0xC44A10D7, reinterpret_cast<uint64_t>(m)}, 1); }
static void quiet() { native(PEEK, {0xC44A10D7, 0}, 0); }
static uint32_t count() { return w32(reinterpret_cast<uint64_t>(list) + 0x10); }
static uint32_t id(uint32_t i) { return w32(w64(w64(list[1] + 0x28 + i * 8ull) + 8) + 8); }
static bool clears_first = true;                     // the list may be emptied before the home screen is announced
static void show(uint32_t apps, uint32_t last = 0) {                     // the home screen opens and is filled
    home[0] = reinterpret_cast<uint64_t>(kinds[0]); home[1 + 5] = reinterpret_cast<uint64_t>(list); told_field = told_append = 0;
    const auto announce = [] { native(OPEN, {0x5AF9E133, reinterpret_cast<uint64_t>(home)}); };
    if (!clears_first) announce();
    auto* st = make(5 + 16); list[1] = reinterpret_cast<uint64_t>(st); w32(list[1] + 0xC) = 16; w64(list[1] + 0x20) = reinterpret_cast<uint64_t>(kinds[3]);
    w32(reinterpret_cast<uint64_t>(list) + 0x10) = 0;
    native(CLEARED, {reinterpret_cast<uint64_t>(home) + 8 + 0x28});
    for (uint32_t i = 0; i < apps; ++i) { auto *w = make(3), *it = make(5); w[0] = reinterpret_cast<uint64_t>(kinds[1]); w[1] = reinterpret_cast<uint64_t>(it); w[2] = 7; it[0] = reinterpret_cast<uint64_t>(kinds[2]); w32(reinterpret_cast<uint64_t>(it) + 8) = last && i == apps - 1 ? last : 100 + i; w32(reinterpret_cast<uint64_t>(it) + 12) = 900 + i; it[2] = 0xABC0 + i; it[3] = 1; st[5 + i] = reinterpret_cast<uint64_t>(w); }
    w32(list[1] + 8) = apps; w32(reinterpret_cast<uint64_t>(list) + 0x10) = apps; native(TEXT, {5, 6}); native(TEXT, {1, 0xA7853678});
    if (clears_first) announce();
}
static void away() { native(CLOSE, {reinterpret_cast<uint64_t>(home)}); }
}  // namespace fake_phone
// The colour the glass is found by: first seen with the loading dots on it, and with nothing on it. ms, 0: not yet.
static std::atomic<int64_t> dotted{0}, bare{0};
static void note_colour() {
    const auto at = [](int x, int y) { return &phone[(size_t(y) * 512 + size_t(x)) * 4]; };
    const uint8_t *rim = at(5, 5), *ground = at(60, 300), *dot = at(256, 512);
    if (rim[0] | rim[1] | rim[2] || std::max({ground[0], ground[1], ground[2]}) < 100 || memcmp(ground, at(60, 800), 3) || memcmp(ground, at(450, 300), 3)) return;
    auto& when = memcmp(ground, dot, 3) ? dotted : bare;
    if (!when) when = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static std::atomic<bool> sun{false};                  // low sun on the lens, as recorded: a haze from the right, and flares
static std::atomic<bool> cursor; static std::atomic<double> point_x{-50}, point_y{-50};
static int asked; static bool part; static uint32_t rect[4]; static std::chrono::steady_clock::time_point asked_at;
static std::mutex phone_mx;                       // the mod sets pictures from a thread of its own
static std::atomic<bool> layer_on;
static bool phone_out = true;
static std::atomic<uint32_t> focused{1};              // GTA's window is the one in use
static uint32_t launched;
static pid_t child;
static void (*on_toggle)(uintptr_t, uint32_t);
static std::function<void(const char*)> ready;
static std::atomic<uint64_t> vise_ticks{1};
static std::string s(Utf8 t) { return {reinterpret_cast<const char*>(t.data), t.len}; }
static Utf8 u(const char* t) { return {reinterpret_cast<const uint8_t*>(t), strlen(t)}; }
static void note(const std::string& l) { std::lock_guard g(log_mx); logs += l + "\n"; printf("   %s\n", l.c_str()); fflush(stdout); }
static bool logged(const char* t) { std::lock_guard g(log_mx); return logs.find(t) != std::string::npos; }
#define CHECK(what, ...) do { const bool ok = (__VA_ARGS__); printf("%s %s\n", ok ? "PASS" : "FAIL", what); fflush(stdout); failures += !ok; } while (0)

// As crates/pengvin-linux/src/programs.rs: only these descriptors, outputs past errors from 3 on.
static int32_t run(uintptr_t, const ProgramRun* r, ProgramStarted* got) {
    int out[2], err[2], ex[2];
    if (pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC) || pipe2(ex, O_CLOEXEC)) return errno;
    std::vector<char*> argv;
    for (uint32_t i = 0; i < r->argc; ++i) argv.push_back(const_cast<char*>(r->argv[i]));
    argv.push_back(nullptr);
    if (access(argv[0], F_OK)) return ENOENT;
    child = fork();
    if (!child) { dup2(r->input, 0); dup2(out[1], 1); dup2(err[1], 2); int a = fcntl(ex[1], F_DUPFD_CLOEXEC, 11); dup2(a, 3); execvp(argv[0], argv.data()); _exit(127); }
    close(out[1]); close(err[1]); close(ex[1]);
    got->pid = uint32_t(child); got->output = out[0]; got->errors = err[0]; got->extra[0] = ex[0];
    return 0;
}

int main(int argc, char** argv) {
    mod_dir = argv[1]; data_dir = argv[2];
    const bool vise = argc < 4;
    Host h{};
    h.abi_version = 1; h.size = sizeof h; h.mod_dir = u(argv[1]); h.data_dir = u(argv[2]);
    h.log = [](uintptr_t, uint8_t, Utf8 t) { note(s(t)); };
    h.toast = [](uintptr_t, Utf8 t, uint32_t) { note("TOAST " + s(t)); };
    h.actions.register_action = [](uintptr_t, const ActionDesc* a) { on_toggle = a->callback; assert(s(a->id) == "toggle"); return 1u; };
    h.config.register_int = [](uintptr_t, Utf8, Utf8, Utf8, int64_t v, int64_t, int64_t, int64_t, void (*)(uintptr_t, uint32_t, int64_t), uintptr_t) { const uint32_t id = uint32_t(values.size()) + 1; values[id] = v; return id; };
    h.config.register_bool = [](uintptr_t, Utf8 key, Utf8, Utf8, bool, void (*)(uintptr_t, uint32_t, bool), uintptr_t) { const uint32_t id = uint32_t(values.size()) + 1; values[id] = std::string(reinterpret_cast<const char*>(key.data), key.len) == "window" ? std::getenv("RH_OVER") != nullptr : std::string(reinterpret_cast<const char*>(key.data), key.len) == "icon" ? true : getuid() == 0; return id; };   // root has no sandbox
    h.config.get_int = [](uintptr_t, uint32_t id) { return values[id]; };
    h.config.get_bool = [](uintptr_t, uint32_t id) { return values[id] != 0; };
    h.actions_ext.get_binding = [](uintptr_t, uint32_t, KeyChord* k, PadChord*) { *k = {0x77, 0}; return true; };
    // The frame GTA shows: a wall, and the phone's screen on it, swaying.
    h.frames.last_extent = [](uintptr_t, uint32_t* w, uint32_t* hh) { *w = 1920; *hh = 1080; return true; };
    h.frames.request = [](uintptr_t, uint32_t, bool has, const uint32_t (*r)[4]) { std::lock_guard g(phone_mx); if (asked) return; asked = 1; part = has; if (has) std::memcpy(rect, *r, sizeof rect); asked_at = std::chrono::steady_clock::now(); };
    h.frames.has_ready = [](uintptr_t) { std::lock_guard g(phone_mx); return asked && layer_on && std::chrono::steady_clock::now() - asked_at > 25ms; };
    h.frames.take = [](uintptr_t, void (*cb)(uintptr_t, uint32_t, uint32_t, uint32_t, bool, const uint32_t (*)[4], const uint8_t*, size_t), uintptr_t user) {
        std::vector<uint8_t> px; uint32_t w, hh, x0, y0;
        { std::lock_guard g(phone_mx);
          if (!asked) return false;
          asked = 0; x0 = part ? rect[0] : 0; y0 = part ? rect[1] : 0; w = part ? rect[2] : 1920; hh = part ? rect[3] : 1080;
          const Aim to = glass_now();
          px.assign(size_t(w) * hh * 4, 90);
          for (uint32_t y = 0; y < hh; ++y) for (uint32_t x = 0; x < w; ++x) {
              const Point p = to(x + x0, y + y0);
              if (p.x < 0 || p.y < 0 || p.x >= 512 || p.y >= 1024 || phone.size() < 512 * 1024 * 4) continue;
              const uint8_t* c = &phone[(size_t(p.y) * 512 + size_t(p.x)) * 4]; uint8_t* o = &px[(size_t(y) * w + x) * 4];
              for (int k = 0; k < 3; ++k) o[k] = uint8_t(24 + c[k] * 0.62);      // dimmer, and never quite black
              if (sun) { const double a = 0.28 + 0.60 * p.x / 512, light[3] = {214, 200, 178}; for (int k = 0; k < 3; ++k) o[k] = uint8_t(o[k] * (1 - a) + light[k] * a); }
          } }
        cb(user, 1, w, hh, part, &rect, px.data(), px.size()); return true; };
    h.input.set_cursor_visible = [](uintptr_t, bool on) { cursor = on; };
    // The player's pointer, held on a place on the page as the phone sways, as a fraction of the window.
    h.input_more.pointer_view = [](uintptr_t, PointerView* v) {
        // Over GTA the page ends 10 inside the glass (glass.js). On the phone's own screen it is all of it.
        const double edge = std::getenv("RH_OVER") ? 10 : 0;
        const Point p = point_x < 0 ? Point{300, 300} : on_frame(edge + point_x * (512 - 2 * edge) / 512, edge + point_y * (1024 - 2 * edge) / 1024);
        v->x = float(p.x / 1920); v->y = float(p.y / 1080);
        v->flags = 3; v->picture[0] = v->picture[1] = 0; v->picture[2] = v->picture[3] = 1; return true; };
    h.keyboard.window_state = [](uintptr_t) -> uint32_t { return focused; };
    h.keyboard.key_text = [](uintptr_t, uint8_t vk, uint8_t, uint8_t* out, size_t) -> size_t { if (vk < 0x41 || vk > 0x5a) return 0; *out = uint8_t(vk + 32); return 1; };
    h.programs.run = run;
    h.texture_layers.set = [](uintptr_t, const TextureLayer* l) { std::lock_guard g(phone_mx); if (l->box_count) { fake_phone::boxes.clear(); for (uint32_t i = 0; i < l->box_count; ++i) fake_phone::boxes.push_back({l->boxes[i][0], l->boxes[i][1], l->boxes[i][2], l->boxes[i][3]}); fake_phone::laid_px.assign(l->rgba, l->rgba + l->rgba_len); return true; } fake_phone::boxes.clear(); assert(l->width == 512 && l->height == 1024 && l->rgba_len == 512 * 1024 * 4); phone.assign(l->rgba, l->rgba + l->rgba_len); note_colour(); ++sets; layer_on = true; return true; };
    h.texture_layers.clear = [](uintptr_t, uint32_t, uint32_t) { std::lock_guard g(phone_mx); ++clears; layer_on = false; fake_phone::boxes.clear(); return true; };
    h.texture_layers.laid = [](uintptr_t, uint32_t, uint32_t) { return laid.load(); };
    static GameUi ui{};
    ui.size = sizeof ui; ui.version = 1; ui.available = 1;
    ui.app_add = [](void*, const char* n, const char* l, uint64_t icon, uint32_t* id) { note(std::string("VISE tile: ") + n + " / " + l + (icon == 77 ? " with our icon" : " with a stock icon")); ++adds; *id = 9; return phone_out ? 0 : 7; };
    ui.is_open = [](void*, int32_t* o) { *o = phone_out; return 0; };
    ui.app_poll = [](void*, uint32_t id, uint32_t* o) { *o = launched == id ? id : 0; launched = 0; return 0; };
    ui.picture_rgba = [](void*, const char*, uint32_t w, uint32_t, const uint8_t*, size_t n, uint64_t* k) { assert(n == size_t(w) * w * 4); *k = 77; return 0; };
    ui.overlay_set = [](void*, uint32_t, int32_t on, const char*) { holds += on ? 1 : -1; return 0; };
    static void (*subscriber)(uintptr_t, Utf8, Utf8); static uintptr_t sub_user; static bool with_vise = vise;
    h.events.subscribe = [](uintptr_t, Utf8, void (*f)(uintptr_t, Utf8, Utf8), uintptr_t user) { subscriber = f; sub_user = user; return uint64_t(1); };
    h.events.emit = [](uintptr_t, Utf8 n, Utf8, uint32_t) { if (with_vise && s(n) == "vise.gameui.query") { char b[128]; snprintf(b, sizeof b, "{\"api\":\"%#zx\",\"ticks\":\"%#zx\"}", size_t(&ui), size_t(&vise_ticks)); subscriber(sub_user, u("vise.gameui.ready"), u(b)); } return true; };

    fake_phone::build(h);
    void* so = dlopen((mod_dir + "/rock_hard.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!so) { puts(dlerror()); return 1; }
    Callbacks c{}; c.size = sizeof c;
    CHECK("the mod loads", reinterpret_cast<bool (*)(const Host*, Callbacks*)>(dlsym(so, "pengvin_mod_entry"))(&h, &c));

    Pad title{};                                   // what GTA would read
    Pad hands{};                                   // what the player holds
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) { title = hands; c.on_gamepad(c.user, 0, true, &title); ++vise_ticks; if (phone_out) ++laid; c.tick(c.user, 0, 0.016, true); std::this_thread::sleep_for(16ms); } };
    const auto until = [&](auto done, int seconds) { for (int i = 0; i < seconds * 60 && !done(); ++i) frames(1); return done(); };
    const auto tap = [&](uint32_t b) { hands.buttons |= b; frames(4); hands.buttons &= ~b; frames(8); };
    const auto key = [&](uint8_t vk) { const bool d = c.on_key(c.user, vk, true, 1, 0); frames(3); const bool up = c.on_key(c.user, vk, false, 0, 0); frames(3); return d && up; };
    const auto shot = [&](const char* name) { std::lock_guard g(phone_mx); FILE* f = fopen(name, "wb"); fprintf(f, "P6 512 1024 255\n"); for (size_t i = 0; i < phone.size(); i += 4) fwrite(&phone[i], 1, 3, f); fclose(f); };
    constexpr uint32_t A = 4, MENU = 1, VIEW = 2, UP = 64, DOWN = 128;

    // Rock Hard among the phone's apps, added without VISE.
    const auto icon_test = [&] {
        using namespace fake_phone;
        constexpr uint32_t OURS = 0x524B4844, FOCUS = 0x984750E7;
        const auto look = [&](int n) { for (int i = 0; i < n; ++i) { quiet(); frames(1); } };
        const std::string mark = data_dir + "/adding-the-icon";
        CHECK("icon: the phone is listened to", watches.size() == 5);
        show(14); const uint32_t n = count();
        CHECK("icon: added at the end, the others as they were", n == 15 && id(14) == OURS && [&] { for (uint32_t i = 0; i < 14; ++i) if (id(i) != 100 + i) return false; return true; }());
        CHECK("icon: the list moved meanwhile, and the phone was told", moved == 2 && told_field == 4 && told_append == 1 && locks == 0 && w32(list[1] + 8) == 15);
        CHECK("icon: a crash now would be known", access(mark.c_str(), F_OK) == 0);
        look(4);
        const auto spans = [&] { uint32_t x0 = 999, y0 = 9999, x1 = 0, y1 = 0; for (auto& b : boxes) { x0 = std::min(x0, b[0]); y0 = std::min(y0, b[1]); x1 = std::max(x1, b[2]); y1 = std::max(y1, b[3]); } return std::array<uint32_t, 4>{x0, y0, x1, y1}; };
        CHECK("icon: drawn over its place", spans() == (std::array<uint32_t, 4>{269, 682, 347, 769}));
        message(FOCUS, 14, OURS, 0); look(3);
        CHECK("icon: its name is under the apps when it is chosen", spans()[3] > 900);
        if (FILE* f = fopen("/tmp/rh_icon.ppm", "wb")) { fprintf(f, "P6 512 1024 255\n"); std::vector<uint8_t> o(512 * 1024 * 3, 120); for (auto& b : boxes) for (uint32_t y = b[1]; y < b[3]; ++y) for (uint32_t x = b[0]; x < b[2]; ++x) memcpy(&o[(y * 512 + x) * 3], &laid_px[(y * 512 + x) * 4], 3); fwrite(o.data(), 1, o.size(), f); fclose(f); }
        message(FOCUS, 3, 103, 0); look(3);
        hands.buttons = A; frames(1); const bool theirs = title.buttons == A; frames(2); hands = {}; look(3);
        CHECK("icon: A on another app is GTA's", theirs && !logged("started the game"));
        native(OPEN, {0xFACE6FBE, reinterpret_cast<uint64_t>(kinds[3])}); look(3);
        CHECK("icon: gone while an app is open", boxes.empty());
        native(CLOSE, {reinterpret_cast<uint64_t>(kinds[3])}); look(3);
        CHECK("icon: back after it", !boxes.empty());
        away(); frames(3); CHECK("icon: gone with the phone", boxes.empty());
        lucia = true; show(15, 0x53484F50); look(4);
        CHECK("icon: beside PandaMart's, on Lucia's phone", count() == 16 && id(14) == 0x53484F50 && id(15) == OURS && spans() == (std::array<uint32_t, 4>{374, 691, 451, 777}));
        away(); show(16); look(2); CHECK("icon: a full home screen is left alone", count() == 16 && id(15) == 115 && told_field == 0 && boxes.empty());
        away(); lucia = false; clears_first = overwrites = false; show(14); look(2);
        CHECK("icon: also when the home screen is announced first", count() == 15 && id(14) == OURS && !boxes.empty());
        for (int i = 0; i < 390; ++i) { quiet(); frames(1); }
        CHECK("icon: all went well, that is known too", access(mark.c_str(), F_OK) != 0);
        message(FOCUS, 14, OURS, 0); look(2);
        hands.buttons = A; frames(1); const bool kept = title.buttons == 0; look(3); hands = {}; look(3);
        CHECK("icon: A on it opens Rock Hard, and GTA doesn't get it", kept && layer_on && logged("started the game"));
        CHECK("icon: not drawn over the app", boxes.empty());
        on_toggle(0, 1); look(6);
        CHECK("icon: there again after closing", !layer_on && !boxes.empty());
        away(); frames(3);
    };
    // The menus by mouse: from the main menu to the settings and back. hooks.js says where things are.
    const auto mouse_test = [&] {
        const auto go = [&](const char* what) { double x = -1, y = -1; { std::lock_guard g(log_mx); const size_t at = logs.rfind(std::string("TEST spot ") + what + " "); if (at != std::string::npos) std::sscanf(logs.c_str() + at + 11 + std::strlen(what), "%lf %lf", &x, &y); } point_x = x; point_y = y; for (int i = 0; i < 25; ++i) { c.on_mouse(c.user, 0, 1, 1, 0); frames(1); } return x >= 0; };
        const auto click = [&](uint8_t b) { c.on_mouse(c.user, b, 0, 0, 0); frames(4); c.on_mouse(c.user, 0, 0, 0, 0); frames(12); };
        CHECK("mouse: the pointer is shown for the menus", until([] { return bool(cursor); }, 3));
        frames(40);
        CHECK("mouse: lights what it is over", go("settings") && until([] { return logged("TEST lit settings"); }, 3));
        click(1);
        CHECK("mouse: a click opens the settings", until([] { return logged("TEST in settings"); }, 3)); frames(20);
        go("lyrics"); click(1);
        CHECK("mouse: ticks a box", until([] { return logged("TEST lyrics true"); }, 3));
        go("graphics"); click(1);
        CHECK("mouse: steps a list", until([] { return logged("TEST graphics high"); }, 3));
        click(2);
        CHECK("mouse: the right button goes back", until([] { std::lock_guard g(log_mx); return logs.rfind("TEST main") > logs.rfind("TEST in settings"); }, 3)); frames(20);
        go("play"); point_x = point_y = -50; frames(5);
        c.on_mouse(c.user, 1, 0, 0, 0); frames(4); c.on_mouse(c.user, 0, 0, 0, 0); frames(10);
        CHECK("mouse: a click beside the phone does nothing", !logged("TEST songs"));
    };
    if (std::getenv("RH_OVER")) {                  // over GTA, in place of the phone's own screen
        const auto said = [](const char* what) { std::lock_guard g(log_mx); int k = 0; for (size_t p = 0; (p = logs.find(what, p)) != std::string::npos; ++p) ++k; return k; };
        frames(20);
        if (!vise) { icon_test(); frames(30); }
        on_toggle(0, 1); frames(3);
        CHECK("over: GTA gets nothing", (hands.buttons = A, frames(2), title.buttons == 0));
        hands = {};
        CHECK("over: the game starts", until([] { return logged("TEST menu"); }, 40)); frames(60);
        mouse_test();
        CHECK("over: keys go to the game", key(0x0d) && until([] { return logged("TEST songs"); }, 5));
        frames(30); tap(A);
        CHECK("over: opens the song", until([] { return logged("TEST setup"); }, 10));
        frames(30); tap(A);
        CHECK("over: starts the song", until([] { return logged("TEST song started"); }, 15));
        frames(100); CHECK("mouse: no pointer in a song", !cursor); tap(A); tap(DOWN);
        CHECK("over: frets and strum", logged("TEST input 0 true") && logged("TEST input 7 true"));
        frames(640);
        // The bare colour comes only once the game has covered the loading picture, and that stood on it from the start.
        CHECK("over: no flash of colour on opening", dotted && bare > dotted + 300);
        CHECK("over: the page is as wide as it should be", logged("TEST wide 512"));
        CHECK("over: the glass is found in the picture", logged("glass found in 2") || logged("glass found in 3") || logged("glass found in 4"));
        CHECK("over: the first colour does", logged("found the phone's glass, colour 0"));
        CHECK("over: its pace is in the log", until([] { return logged("frames a second"); }, 15));
        const auto lines = [] { std::lock_guard g(log_mx); int k = 0; for (size_t p = 0; (p = logs.find("glass found in", p)) != std::string::npos; ++p) ++k; return k; };
        const int seen = lines(); sun = true; size_t before; { std::lock_guard g(log_mx); before = logs.size(); }
        until([&] { return lines() >= seen + 2; }, 25); sun = false;
        { std::lock_guard g(log_mx); const std::string last = logs.substr(logs.rfind("glass found in") + 15, 40); const int n = std::atoi(last.c_str()); printf("   (in the sun: %s)\n", last.substr(0, last.find('\n')).c_str()); const bool lost = logs.find("found the phone's glass, colour", before) != std::string::npos; CHECK("over: low sun on the lens doesn't lose the phone", n >= 20 && !lost); }
        focused = 0; frames(40);
        CHECK("over: leaving GTA pauses the song", until([] { return logged("TEST paused true"); }, 3));
        focused = 1; frames(40); tap(A);
        CHECK("over: back in GTA, it goes on", until([&] { return said("TEST playing") > 1; }, 8));
        const pid_t was = child;
        hands.buttons = MENU | VIEW; frames(60); hands = {}; frames(5); hands.buttons = A; frames(2);
        CHECK("over: Back + Start closes it, GTA has the pad", title.buttons == A);
        hands = {}; on_toggle(0, 1); frames(40);
        CHECK("over: opens again without a new start", child == was);
        kill(child, SIGKILL); frames(40);
        CHECK("over: a crash says so", logged("TOAST Rock Hard stopped"));
        on_toggle(0, 1); frames(60);
        const pid_t end = child; int state;
        c.shutdown(c.user);
        CHECK("over: ends with GTA", waitpid(end, &state, 0) == end);
        printf("%d failed\n", failures);
        return failures != 0;
    }
    if (vise) { fake_phone::show(14); CHECK("icon: with VISE there, the list is left to it", until([] { return adds == 1; }, 4) && (fake_phone::away(), fake_phone::show(14), fake_phone::count() == 14)); fake_phone::away(); frames(3); }
    else if (std::getenv("RH_OTHER_BUILD")) { fake_phone::show(14); frames(5); CHECK("icon: another build of the game is left alone", fake_phone::watches.empty() && fake_phone::count() == 14); printf("%d failed\n", failures); return failures != 0; }
    else if (std::getenv("RH_CRASHED")) { fake_phone::show(14); frames(5); CHECK("icon: after a crash it is left alone", fake_phone::watches.empty() && fake_phone::count() == 14 && logged("GTA ended right after")); printf("%d failed\n", failures); return failures != 0; }
    else icon_test();
    hands.buttons = DOWN; hands.left_x = 0.8f; frames(20);
    CHECK("closed: GTA gets the pad", title.buttons == DOWN && title.left_x > 0.7f && !layer_on);
    CHECK("closed: GTA gets the keys", !c.on_key(c.user, 'W', true, 1, 0) && !c.on_mouse(c.user, 0, 5, 5, 0));
    if (vise) CHECK("VISE has the tile", until([] { return adds == 1; }, 4));
    hands = {}; hands.buttons = A; frames(3);      // A opens the tile, and is still down as the app opens
    if (vise) launched = 9; else on_toggle(0, 1);
    frames(3);
    CHECK("open: loading picture at once", layer_on && sets > 0);
    CHECK("open: GTA gets nothing", title.buttons == 0 && title.left_x == 0);
    CHECK("a key held since before still comes up for GTA", !c.on_key(c.user, 'W', false, 0, 0));
    const auto t0 = std::chrono::steady_clock::now();
    CHECK("the game starts by itself", until([] { return logged("TEST menu"); }, 40));
    hands = {}; frames(60);
    printf("   (%.1f s to the menu)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    CHECK("the A that opened the app pressed nothing in it", !logged("TEST songs"));
    // The loading picture has 6 colours. The game's own has hundreds.
    const auto colours = [] { std::lock_guard g(phone_mx); std::set<uint32_t> c; for (size_t i = 0; i + 3 < phone.size(); i += 4) c.insert(phone[i] << 16 | phone[i + 1] << 8 | phone[i + 2]); return c.size(); };
    CHECK("the menu is on the phone", until([&] { return colours() > 200; }, 5));
    shot("/tmp/rh_menu.ppm");
    CHECK("no other address can be reached", until([] { return logged("refused https://example.com"); }, 5));
    CHECK("the phone is found for the pointer", until([] { return logged("found the phone for the pointer"); }, 3));
    CHECK("the page is as wide as it should be", logged("TEST wide 512"));
    CHECK("no flash of colour on opening", dotted && !bare);
    mouse_test();
    CHECK("keys go to the game, not GTA", key(0x0d) && until([] { return logged("TEST songs"); }, 5));   // Enter: Play
    frames(30); tap(A);                            // the test song, then its Play button
    CHECK("pad: opens the song", until([] { return logged("TEST setup"); }, 10));
    frames(30); tap(A);
    CHECK("pad: starts the song", until([] { return logged("TEST song started"); }, 15));
    frames(100);
    const int before = sets;
    const auto t1 = std::chrono::steady_clock::now();
    tap(A); tap(DOWN); frames(100);
    printf("   (%.0f pictures a second)\n", (sets - before) / std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count());
    CHECK("pad: green fret pressed and let go", logged("TEST input 0 true") && logged("TEST input 0 false"));
    CHECK("pad: strum", logged("TEST input 7 true"));
    CHECK("the song has sound", logged("TEST audio running"));
    CHECK("picture delay setting is in", logged("TEST lead 0.05"));
    CHECK("the song is on the phone", colours() > 200);
    shot("/tmp/rh_song.ppm");
    // Back + Start held closes from anywhere; the buttons must not reach GTA until let go.
    hands.buttons = MENU | VIEW; frames(60);
    CHECK("Back + Start closes the app", !layer_on);
    CHECK("the closing press stays out of GTA", title.buttons == 0);
    hands.buttons = 0; frames(3); hands.buttons = A; frames(2);
    CHECK("closed: GTA has the pad again", title.buttons == A);
    hands = {};
    CHECK("closed: GTA has the keys again", !c.on_key(c.user, 'D', true, 1, 0) && !c.on_key(c.user, 'D', false, 0, 0));
    CHECK("closed: the pointer is GTA's again", !cursor);
    CHECK("closed: the song is paused", until([] { return logged("TEST paused true"); }, 3));
    const pid_t first = child; const int quiet = sets; frames(30);
    CHECK("closed: no pictures sent", sets == quiet);
    // Again: the same program, straight away.
    on_toggle(0, 1); frames(30);
    CHECK("opens again without a new start", layer_on && child == first && sets > quiet);
    phone_out = false; frames(130);
    CHECK("putting the phone away closes the app", !layer_on);
    phone_out = true; frames(5); on_toggle(0, 1); frames(30);
    kill(child, SIGKILL); frames(30);
    CHECK("a crash gives GTA the controls and says so", !layer_on && logged("TOAST Rock Hard stopped"));
    hands.buttons = A; frames(3); hands = {}; frames(3);
    on_toggle(0, 1); frames(10);
    CHECK("opens again after a crash", layer_on && child != first);
    const auto menus = [] { std::lock_guard g(log_mx); int k = 0; for (size_t p = 0; (p = logs.find("TEST menu", p)) != std::string::npos; ++p) ++k; return k; };
    until([&] { return menus() > 1; }, 40); frames(60);
    tap(UP);                                       // from Play, up wraps round to Exit
    tap(A);
    CHECK("the menu's Exit closes the app", until([] { return !layer_on; }, 5));
    values[3] = 0; frames(20);                     // keep ready: 0 minutes
    int st; CHECK("quits when not kept ready", waitpid(child, &st, 0) == child);
    values[3] = 5; on_toggle(0, 1); frames(60);
    const pid_t last = child;
    c.shutdown(c.user);
    CHECK("ends with GTA", waitpid(last, &st, 0) == last);
    CHECK("home screen hold is balanced", holds == (vise ? 1 : 0));   // GTA ended with the app open
    printf("%d failed\n", failures);
    return failures != 0;
}
