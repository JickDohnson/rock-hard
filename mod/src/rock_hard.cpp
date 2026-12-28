// Rock Hard on the in-game phone, and on the in-game console. SPDX-License-Identifier: GPL-3.0-or-later
//
// Opening the app starts the bundled game (app/rock-hard) as its own program, shows its pictures on the
// phone and hands it the pad and keyboard. Closing the app gives them back to GTA.
//
// Threads: tick runs on the title's script thread, on_key/on_gamepad on PengVIn's input thread, and one
// thread of ours reads the program's pictures and messages, and puts the pictures on the phone.
#include "pengvin_abi.h"
#ifdef _WIN32
#include "win/shim.h"                       // what is missing there, before anything uses it
#endif
#include "glass.h"
#include "align.h"
#include "grid.h"
#include "console.h"
#include "phone_screen.h"
#include "console_menu.h"
#include "settings.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include "win/link.h"
#else
#include "guitar.h"
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr uint32_t W = 512, H = 1024;                 // the phone's screen
constexpr uint32_t PAD_MENU = 1, PAD_VIEW = 2, PAD_A = 4, PAD_LEFT = 256, PAD_RIGHT = 512;
constexpr int OK = 0, UNAVAILABLE = 7;
constexpr uint64_t STOCK_ICON = 0x59f80cd85776d231;   // only if VISE can't take our picture

const Host* host;
[[maybe_unused]] uint32_t set_first = 0;               // only on Windows
uint32_t set_offset, set_fps, set_keep, set_nosandbox, set_over_steps = 0, set_over, set_over_offset, set_over_fps, set_over_screen, set_over_ahead, set_icon, set_console_offset, set_console_over, set_console_place, act_toggle;
std::atomic<bool> toggle{false}, settings_changed{false};

Utf8 u(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }
Utf8 u(const char* s) { return {reinterpret_cast<const uint8_t*>(s), std::strlen(s)}; }
std::string str(Utf8 s) { return {reinterpret_cast<const char*>(s.data), s.len}; }
void say(const std::string& s, int level = 2) { host->log(host->ctx, uint8_t(level), u(s)); }
void toast(const std::string& s, uint32_t ms = 5000) { host->toast(host->ctx, u(s), ms); }
#ifdef _WIN32
uint64_t now_ns() { return win::now_ns(); }
#else
uint64_t now_ns() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return uint64_t(t.tv_sec) * 1000000000u + uint64_t(t.tv_nsec); }
#endif

Console console;
PhoneScreen phone_screen;
ConsoleMenu console_menu;
Settings settings;

// ---------------------------------------------------------------- the game's program
struct Program {
#ifdef _WIN32
    win::Link link;                      // to the program, and from it
#else
    std::mutex mx;                       // guards socket
    int socket = -1;                     // to the program; its input closing ends it
#endif
    // Each picture goes on the phone from the reader's thread, as it comes. GTA's scripts tick only about 30
    // times a second, fewer than it draws. PengVIn's layers have a lock of their own and need no title thread.
    std::mutex lay_mx;                   // guards live, and the order of set and clear
    std::atomic<bool> live{false};       // the app is open: pictures may go on the phone
    std::atomic<bool> pictured{false}, refused{false};
    std::atomic<int> pictures{0};
    // In a song every picture says which of GTA's draws it was begun at, and is for the second one after: with
    // GTA keeping the card busy, one in five is not ready for the first. It waits here until its turn.
    uint32_t drawn = 0, held_for = 0, last_for = 0;
    std::vector<uint8_t> held;
    bool menu_waits = false;

    // From opening until the game shows: the loading picture is on the phone. It stands on the colour the glass is found
    // by, so that is done by the time the game is ready, and the bare colour is never seen.
    std::atomic<bool> waiting{false};
    std::atomic<int> colour{0};
    void game_shows() { waiting = false; }

    void open_screen() { std::lock_guard l(lay_mx); live = waiting = true; pictured = refused = false; finding = !over && !on_console; held_for = last_for = 0; menu_waits = false; }
    // GTA drew the phone, for the nth time: on with the picture for the next draw. True if this draw had its own.
    bool drew(uint32_t n) {
        std::lock_guard l(lay_mx);
        const bool on_time = last_for && last_for + 2 == n;
        drawn = n;
        if (held_for && live) { last_for = held_for; held_for = 0; put(held); }
        else if (menu_waits && live) { menu_waits = false; put(held); }
        return on_time;
    }
    void arrived(std::vector<uint8_t>& rgba, uint32_t made_at) {
        std::lock_guard l(lay_mx);
        if (!live) return;
        if (on_console && !made_at) {                // a menu: the newest, once for each of GTA's draws
            held.swap(rgba); rgba.resize(held.size()); held_for = last_for = 0; menu_waits = true; waiting = false;
            return;
        }
        menu_waits = false;
        if (on_console && made_at == last_for) return;    // the same one again, with some number on it drawn anew
        if (made_at && made_at >= drawn && !finding) { held.swap(rgba); rgba.resize(held.size()); held_for = made_at; return; }
        if (made_at && made_at < last_for) return;   // a newer one is on already
        held_for = 0; last_for = made_at;
        if (!made_at && !on_console) { plain = rgba; ++plain_number; }
        if (!finding) { waiting = false; put(rgba); }
    }
    void put(std::vector<uint8_t>& rgba) {           // the console's is swapped for another
        if (!(on_console ? console.put(rgba) : phone_screen.put(rgba))) refused = true;
        pictured = true; ++pictures;
    }
    // The page writes the draw's number into the last corner as three 2 x 2 blocks (play.js, tagPicture): a mark,
    // the number, the number inverted. Read, then painted over with the row above. 0: not in a song.
    uint32_t made_at(std::vector<uint8_t>& p) const {
        const uint32_t W = wide, H = high;
        const int r = on_console ? 2 : 0;
        const auto at = [&](size_t x) { const uint8_t* c = &p[(size_t(H - 1) * W + x) * 4]; return uint32_t(c[r]) << 16 | uint32_t(c[1]) << 8 | c[2 - r]; };
        const uint32_t n = at(W - 3);
        if (at(W - 5) != 0x5a3c96 || at(W - 1) != (~n & 0xffffff)) return 0;
        for (size_t y = H - 2; y < H; ++y) std::memcpy(&p[(y * W + W - 6) * 4], &p[(size_t(H - 3) * W + W - 6) * 4], 6 * 4);
        return n;
    }
    void close_screen() { std::lock_guard l(lay_mx); live = false; if (on_console) console.end(); else phone_screen.clear(); }
    uint64_t draws() const { return on_console ? console.draws() : host->texture_layers.laid(host->texture_layers.ctx, W, H); }   // of the phone, or the console
    // For the pointer in the menus on the phone's own screen: the newest picture, by which the glass is followed, and
    // first a colour in place of it, by which it is found.
    std::atomic<bool> menus{true}, finding{false};
    std::vector<uint8_t> plain;
    std::atomic<uint32_t> plain_number{0};
    void find(std::vector<uint8_t>& rgba) { std::lock_guard l(lay_mx); if (live) { finding = true; held_for = 0; if (!waiting) { put(rgba); --pictures; } } }
    void found() { std::lock_guard l(lay_mx); if (finding.exchange(false) && live && !plain.empty()) { waiting = false; put(plain); } }
    bool newest(std::vector<uint8_t>& to, uint32_t& number) {
        std::lock_guard l(lay_mx);
        if (plain.empty() || number == plain_number) return false;
        to = plain; number = plain_number;
        return true;
    }

    void key(std::vector<uint8_t>& rgba) {     // the colour the glass is found by, in place of the splash
        std::lock_guard l(lay_mx);
        if (live && !waiting) put(rgba);
    }
    void splash(std::vector<uint8_t>& rgba) {
        std::lock_guard l(lay_mx);
        if (!live || !waiting) return;
        if (!(on_console ? console.put(rgba) : phone_screen.put(rgba))) refused = true;
    }
    std::thread reader;
    std::atomic<bool> alive{false}, booted{false}, sandbox{false}, unpacked{false}, exit_pressed{false};
    Clock::time_point begun;             // when the program was started: the log says how long it took to load

    void send(const std::string& line) {
#ifdef _WIN32
        link.send(line);
#else
        std::lock_guard l(mx);
        // Never waits: a program that stopped reading must not hold up the game's input.
        if (socket >= 0) (void)!::send(socket, line.data(), line.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
#endif
    }

    // The program is started for one of two places. Over GTA: drawn on top of the game, just where the phone's
    // glass is in the picture, at the monitor's speed. Otherwise the phone's own screen, at GTA's, or the console's: that
    // is as the phone's own, but wide.
    bool over = false, on_console = false;
    bool lost_console = false;                       // over GTA didn't work there: its own screen, until GTA ends
    bool lost_phone = false;                         // the same, until it is closed: the light may be another the next time
    uint32_t wide = W, high = H;                      // the program's pictures, and what is laid
    // Over GTA, the page, and in its pixels where on the glass the colour begins and the page ends. The console's stands
    // still, so the page can go nearly to its edge.
    struct Place { double w, h, rim, edge; };
    static constexpr Place PHONE{512, 1024, 20, 10}, SCREEN{1600, 900, 15, 3};
    Place place = PHONE;
    bool over_wanted(bool for_console) const { return host->config.get_bool(host->config.ctx, for_console ? set_console_over : set_over) && !(for_console ? lost_console : lost_phone); }
    bool fits(bool for_console) const { return on_console == for_console && over == over_wanted(for_console); }
    // A flat colour with the black rim around it, as it is laid.
    void ground(std::vector<uint8_t>& px, const uint8_t (&rgb)[3]) const {
        const uint32_t rx = uint32_t(std::lround(place.rim * wide / place.w)), ry = uint32_t(std::lround(place.rim * high / place.h));
        px.assign(size_t(wide) * high * 4, 0);
        for (uint32_t y = 0; y < high; ++y) for (uint32_t x = 0; x < wide; ++x) {
            uint8_t* p = &px[(size_t(y) * wide + x) * 4]; p[3] = 255;
            if (x >= rx && x < wide - rx && y >= ry && y < high - ry) for (int c = 0; c < 3; ++c) p[c] = rgb[on_console ? 2 - c : c];     // the console's is BGRA
        }
    }

    bool start(bool for_console) {
        stop();
        on_console = for_console; over = over_wanted(on_console); place = on_console ? SCREEN : PHONE;
        wide = on_console ? Console::W : W; high = on_console ? Console::H : H;
#ifdef _WIN32
        const std::string dir = str(host->mod_dir) + "\\app", exe = dir + "\\rock-hard.exe";
        std::vector<std::string> args{"--rh-data=" + str(host->data_dir)};
        if (host->config.get_bool(host->config.ctx, set_nosandbox)) args.push_back("--no-sandbox");
        char glass[60]; std::snprintf(glass, sizeof glass, "--rh-glass=%.0f,%.0f,%.0f,%.0f", place.w, place.h, place.rim, place.edge);
        if (over) { args.push_back("--rh-over=1"); args.push_back(glass); }
        else if (on_console) args.push_back("--rh-console=1");
        struct { DWORD pid = 0; } got;
        window_told.clear();
        if (const DWORD e = link.start(exe, args, got.pid)) {
            say("could not start the game's program, Windows' error " + std::to_string(e), 0);
            toast(e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? "Rock Hard's app folder is missing. Copy the whole mod folder again." : "Rock Hard could not start. Its log says why.");
            return false;
        }
#else
        const std::string dir = str(host->mod_dir) + "/app", exe = dir + "/rock-hard", data = "--rh-data=" + str(host->data_dir);
        chmod(exe.c_str(), 0755);        // unpacking may have lost it
        chmod((dir + "/chrome_crashpad_handler").c_str(), 0755);
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) < 0) return false;
        std::vector<const char*> argv{exe.c_str(), data.c_str()};
        if (host->config.get_bool(host->config.ctx, set_nosandbox)) argv.push_back("--no-sandbox");
        const std::string pid = "--rh-pid=" + std::to_string(getpid()), starter = dir + "/over", screen = "--rh-screen=" + std::to_string(host->config.get_int(host->config.ctx, set_over_screen));
        if (over) { chmod(starter.c_str(), 0755); argv[0] = starter.c_str(); argv.push_back("--rh-over=1"); argv.push_back(screen.c_str()); argv.push_back(pid.c_str()); }
        char glass[60]; std::snprintf(glass, sizeof glass, "--rh-glass=%.0f,%.0f,%.0f,%.0f", place.w, place.h, place.rim, place.edge);
        if (over) argv.push_back(glass);
        else if (on_console) argv.push_back("--rh-console=1");
        // On Wayland, Electron ignores the hidden window's double sharpness and draws at half size. It has to be
        // on the command line: set from main.js it comes too late and the graphics process crashes.
        if (const char* x11 = std::getenv("DISPLAY"); !over && x11 && *x11) argv.push_back("--ozone-platform=x11");
        ProgramRun run{sizeof run, uint32_t(argv.size()), argv.data(), pair[1], 1, PROGRAM_NETWORK};
        ProgramStarted got{};
        got.size = sizeof got;
        const int e = host->programs.run(host->programs.ctx, &run, &got);
        ::close(pair[1]);
        if (e) {
            ::close(pair[0]);
            say("could not start " + exe + ": " + std::strerror(e), 0);
            toast(e == ENOENT ? "Rock Hard's app folder is missing. Copy the whole mod folder again." : "Rock Hard could not start. Its log says why.");
            return false;
        }
        fcntl(got.extra[0], F_SETPIPE_SZ, 1 << 20);
        { std::lock_guard l(mx); socket = pair[0]; }
#endif
        begun = Clock::now(); settings_told.clear();
        alive = true; booted = false; menus = true; { std::lock_guard l(lay_mx); plain.clear(); finding = false; } sandbox = unpacked = false; exit_pressed = false;
#ifdef _WIN32
        reader = std::thread([this] { read_all(); });
#else
        reader = std::thread([this, got] { read_all(got.extra[0], got.output, got.errors); });
#endif
        say("started the game, pid " + std::to_string(got.pid));
        return true;
    }

    void stop() {                        // the program quits when its input closes
#ifdef _WIN32
        link.hang_up();
        if (reader.joinable()) reader.join();
        link.stop();
#else
        { std::lock_guard l(mx); if (socket >= 0) { ::shutdown(socket, SHUT_RDWR); ::close(socket); socket = -1; } }
        quit = true;
        if (reader.joinable()) reader.join();
        quit = false;
#endif
    }
    std::string settings_told;           // the list the page's settings screen shows
    Clock::time_point settings_at{};
    void tell_settings(Clock::time_point now) {
        if (!booted || now - settings_at < milliseconds(300)) return;
        settings_at = now;
#ifdef _WIN32
        const std::string list = win::settings_list();
#else
        const std::string list = settings.list();
#endif
        if (list == settings_told) return;
        settings_told = list;
        std::string hex;
        for (const char c : list) { char t[3]; std::snprintf(t, sizeof t, "%02x", uint8_t(c)); hex += t; }
        send("setup " + hex + "\n");
    }
#ifdef _WIN32
    Clock::time_point hurried{};
    int hurried_for = -1;
    void hurry(Clock::time_point now) {  // on the game's thread, as start and stop are
        if (now - hurried < std::chrono::seconds(2)) return;
        hurried = now;
        static bool was = false;
        const bool on = host->config.get_bool(host->config.ctx, set_first);
        if (!on && !was) return;
        was = on;
        const int n = link.hurry(on);
        if (n != hurried_for) { hurried_for = n; say(std::string("goes ") + (on ? "ahead of GTA" : "along with GTA") + ", processes: " + std::to_string(n)); }
    }
    std::string window_told;             // where GTA's window is on the screens, as the app last heard it
    void tell_window() {
        const std::string now = win::window_place();
        if (now.empty() || now == window_told) return;
        window_told = now;
        send("window " + now + "\n");
    }
#endif

private:
#ifndef _WIN32
    std::atomic<bool> quit{false};
#endif

    void line(const std::string& s, bool error) {
        if (!error && s == "RH ready") { booted = true; say("the game is loaded, " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begun).count()) + " ms after its start"); }
        else if (!error && s == "RH exit") exit_pressed = true;
        else if (!error && s.compare(0, 10, "RH config ") == 0) {
            if (const size_t e = s.find(' ', 10); e != std::string::npos) {
#ifdef _WIN32
                win::wish(s.substr(10, e - 10), std::strtoll(s.c_str() + e, nullptr, 10));
#else
                settings.wish(s.substr(10, e - 10), std::strtoll(s.c_str() + e, nullptr, 10));
#endif
            }
        }
        else if (!error && s.compare(0, 9, "RH menus ") == 0) menus = s[9] == '1';
        else if (!s.empty()) {
            if (s.find("sandbox") != std::string::npos) sandbox = true;
            if (s.find("the game is not packed in") != std::string::npos) unpacked = true;
            say("game: " + s.substr(0, 400), error ? 3 : 2);
        }
    }

    void picture(std::vector<uint8_t>& bgra, std::vector<uint8_t>& rgba) {
        if (on_console) {                            // stays as it is: Console wants it so
            const uint32_t n = made_at(bgra);
            arrived(bgra, n); bgra.resize(size_t(wide) * high * 4);
            return;
        }
        for (size_t i = 0; i < bgra.size(); i += 4) { rgba[i] = bgra[i + 2]; rgba[i + 1] = bgra[i + 1]; rgba[i + 2] = bgra[i]; rgba[i + 3] = 255; }
        arrived(rgba, made_at(rgba));
    }

    // Pictures: "RHFR", width, height, bytes, then the bytes as BGRA, top row first.
#ifdef _WIN32
    void read_all() {
        std::thread lines([this] {
            std::string t;
            char buf[4096];
            for (int64_t n; (n = link.read(win::Link::FROM, buf, sizeof buf)) > 0;) {
                t.append(buf, size_t(n));
                for (size_t at; (at = t.find('\n')) != std::string::npos; t.erase(0, at + 1)) { const bool error = t[0] == '!'; line(t.substr(error, at - error), error); }
                if (t.size() > 8192) t.clear();
            }
        });
        std::vector<uint8_t> bgra(size_t(wide) * high * 4), rgba(on_console ? 0 : bgra.size());
        const auto fill = [this](void* to, size_t n) {
            for (size_t have = 0; have < n;) { const int64_t got = link.read(win::Link::PICTURES, static_cast<uint8_t*>(to) + have, n - have); if (got <= 0) return false; have += size_t(got); }
            return true;
        };
        for (uint32_t head[4]; fill(head, sizeof head) && fill(bgra.data(), bgra.size());) {
            if (std::memcmp(head, "RHFR", 4) || head[1] != wide || head[2] != high || head[3] != bgra.size()) { say("the game sent a bad picture", 0); break; }
            picture(bgra, rgba);
        }
        link.hang_up();
        lines.join();
        if (const DWORD code = link.exit_code(); code && code != STILL_ACTIVE) say("the game's program ended with " + std::to_string(code), 1);
        alive = false;
    }
#else
    void read_all(int pictures, int out, int err) {
        std::string text[2];
        std::vector<uint8_t> bgra(size_t(wide) * high * 4), rgba(on_console ? 0 : bgra.size());
        uint8_t head[16];
        size_t have = 0;
        pollfd p[3] = {{pictures, POLLIN, 0}, {out, POLLIN, 0}, {err, POLLIN, 0}};
        while (!quit && p[0].fd >= 0) {
            if (poll(p, 3, 100) < 0 && errno != EINTR) break;
            for (int i = 1; i < 3; ++i) {
                if (p[i].fd < 0 || !(p[i].revents & (POLLIN | POLLHUP))) continue;
                char buf[4096];
                const ssize_t n = ::read(p[i].fd, buf, sizeof buf);
                if (n <= 0) { p[i].fd = -1; continue; }
                std::string& t = text[i - 1];
                t.append(buf, size_t(n));
                for (size_t at; (at = t.find('\n')) != std::string::npos; t.erase(0, at + 1)) line(t.substr(0, at), i == 2);
                if (t.size() > 8192) t.clear();
            }
            if (!(p[0].revents & (POLLIN | POLLHUP))) continue;
            const bool heading = have < sizeof head;
            const ssize_t n = heading ? ::read(pictures, head + have, sizeof head - have)
                                      : ::read(pictures, bgra.data() + (have - sizeof head), bgra.size() - (have - sizeof head));
            if (n <= 0) break;
            have += size_t(n);
            if (heading && have == sizeof head) {
                uint32_t h[3];
                std::memcpy(h, head + 4, sizeof h);
                if (std::memcmp(head, "RHFR", 4) || h[0] != wide || h[1] != high || h[2] != bgra.size()) { say("the game sent a bad picture", 0); break; }
            }
            if (have < sizeof head + bgra.size()) continue;
            have = 0;
            picture(bgra, rgba);
        }
        for (int fd : {pictures, out, err}) ::close(fd);
        alive = false;
    }
#endif
} game;

// ---------------------------------------------------------------- in step with GTA
// The phone is part of GTA's picture, so it changes only when GTA draws it, 30 to 40 times a second. Pictures
// made at a rate of their own do not divide into that, and the notes move in uneven steps. So the app is told
// of each draw, smoothed, and makes one picture for each: "beat <number> <ns> <ns between draws>".
struct Beat {
    std::thread thread;
    std::atomic<bool> on{false};
    std::atomic<int> draws{0}, on_time{0};           // times drawn, and how many of them had the picture made for them

    void start() {
        stop();
        on = true;
        thread = std::thread([this] {
            uint64_t laid = 0;
            double at = 0, period = 0, last = 0;     // ns
            while (on) {
                std::this_thread::sleep_for(std::chrono::microseconds(700));
                const uint64_t n = game.draws();
                if (n == laid) continue;
                const double now = double(now_ns()), gap = now - last;           // before a picture is laid, which takes a while
                const bool known = laid && n > laid;
                laid = n;
                if (!known) { last = now; continue; }
                const uint32_t number = uint32_t(++draws) & 0xffffff;
                if (game.drew(number)) ++on_time;
                last = now;
                if (gap > 2e8) { at = now; period = 0; continue; }             // GTA stood still: start over
                period = period ? period + 0.05 * (gap - period) : gap;
                const double off = now - (at + period);
                at = std::fabs(off) > period * 0.5 ? now : at + period + 0.12 * off;
                game.send("beat " + std::to_string(number) + " " + std::to_string(uint64_t(at)) + " " + std::to_string(uint64_t(period)) + "\n");
            }
        });
    }
    void stop() { on = false; if (thread.joinable()) thread.join(); }
} beat;

// ---------------------------------------------------------------- where the glass is
// Lays a plain colour with a black rim on the phone, reads back every frame GTA shows, finds the colour in it and
// tells the app where: "glass <eight numbers: the coloured part's corners> <frame's width> <height> <ns>".
// Sway, walking and cars all come out in that. The app draws there, over GTA (app/glass.js).
constexpr uint32_t RIM = uint32_t(Program::PHONE.rim);
struct Track {
    std::thread thread;
    std::atomic<bool> on{false};
    std::atomic<int> frames{0}, found{0}, fastest{0};   // fastest: a corner's most pixels a second since the last note

    struct Frame { uint32_t w = 0, h = 0, x = 0, y = 0; std::vector<uint8_t> px; };
    static bool take(Frame& f) {
        return host->frames.take(host->frames.ctx, [](uintptr_t user, uint32_t, uint32_t w, uint32_t h, bool has, const uint32_t (*r)[4], const uint8_t* px, size_t n) {
            auto& f = *reinterpret_cast<Frame*>(user);
            f.w = w; f.h = h; f.x = has && r ? (*r)[0] : 0; f.y = has && r ? (*r)[1] : 0;
            f.px.assign(px, px + n);
        }, reinterpret_cast<uintptr_t>(&f));
    }
    // Dark blue shows least where it peeps out. The others are for light it gets lost in. The one that did is
    // tried first the next time.
    static constexpr int COLOURS = 4;
    static constexpr uint8_t KEYS[COLOURS][3] = {{40, 0, 110}, {0, 0, 255}, {255, 0, 255}, {0, 200, 0}};
    int good = 0;
    static void lay(int k) {
        game.colour = k;
        std::vector<uint8_t> px;
        game.ground(px, KEYS[k]);
        game.key(px);
    }
    // Glare adds grey, so it is the differences that hold: at least 35 more blue than the rest in what was recorded.
    // The sky and the sea are blue too, but more green than red, which this never is: that counts against them.
    static int dark_blue(const uint8_t* c) { return c[2] - std::max(c[0], c[1]) - 3 * std::max(0, c[1] - c[0] - 5); }
    std::mutex aim_mx;
    Aim aim;                                         // from GTA's frame to the page, for the pointer
    uint32_t aim_w = 0, aim_h = 0;
    Clock::time_point aimed{};

    static Glass look(const Frame& f, int k) {
        if (f.px.size() < size_t(f.w) * f.h * 4) return {};
        if (k == 0) return find_glass(f.px.data(), f.w, f.h, dark_blue);
        if (k == 1) return find_glass(f.px.data(), f.w, f.h, [](const uint8_t* c) { return c[2] - std::max(c[0], c[1]); });
        if (k == 2) return find_glass(f.px.data(), f.w, f.h, [](const uint8_t* c) { return std::min(c[0], c[2]) - c[1]; });
        return find_glass(f.px.data(), f.w, f.h, [](const uint8_t* c) { return c[1] - std::max(c[0], c[2]); });
    }

    // In bad light, by the edges, from where it was. c and was: in the whole frame.
    static Glass look_near(const Frame& f, int k, const Point (&was)[4], double reach = 26) {
        if (f.px.size() < size_t(f.w) * f.h * 4) return {};
        Point near[4]; for (int i = 0; i < 4; ++i) near[i] = {was[i].x - f.x, was[i].y - f.y};
        const auto find = [&](auto key) { return find_edges(f.px.data(), f.w, f.h, near, key, reach); };
        if (k < 2) return find([](const uint8_t* c) { return c[2] - (c[0] + c[1]) / 2; });
        if (k == 2) return find([](const uint8_t* c) { return (c[0] + c[2]) / 2 - c[1]; });
        return find([](const uint8_t* c) { return c[1] - (c[0] + c[2]) / 2; });
    }
    // In light no colour comes through: by what changed when this colour took the last one's place.
    struct Earlier {
        Frame f; int k = 0; Clock::time_point at{};
        void keep(Frame& from, int colour) {         // before another colour is laid. Takes the frame
            at = {};
            if (from.x || from.y || from.px.empty()) return;             // only a part of one
            std::swap(f, from); k = colour; at = Clock::now();
        }
        Glass look(const Frame& now, int colour) const {
            if (Clock::now() - at > milliseconds(700) || now.x || now.y || now.w != f.w || now.h != f.h || now.px.size() != f.px.size() || colour == k) return {};
            const Glass g = find_change(f.px.data(), now.px.data(), now.w, now.h, KEYS[k], KEYS[colour]);
            return g.ok ? look_near(now, colour, g.corner, 16) : g;
        }
    };
    std::atomic<int> by_edges{0};
    std::atomic<int64_t> told_at{0};                 // when the app last heard of the glass, ms

    void start() {
        stop();
        told_at = 0;
        if (!host->frames.request || !host->frames.take || !host->frames.has_ready || !host->frames.last_extent) { say("PengVIn can't read frames back here", 0); on = true; game.found(); return; }
        on = true;
        thread = std::thread([this] { game.over ? follow_glass() : follow_page(); });
    }
    // Asks for GTA's frames, and gives them as they come. part: only that much of them, once it is known.
    struct Frames {
        Frame f;
        uint32_t seq = 0, rect[1][4]{}, full_w = 0, full_h = 0, window[2]{};
        bool part = false;
        Clock::time_point asked{};
        Frames() { while (host->frames.has_ready(host->frames.ctx) && take(f)) {} }
        bool next(int every, int every_whole) {      // ms between two requests
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            // GTA's window has another size, so its frames may too: look at a whole one.
            if (uint32_t w = 0, h = 0; host->frames.last_extent && host->frames.last_extent(host->frames.ctx, &w, &h) && (w != window[0] || h != window[1])) { window[0] = w; window[1] = h; part = false; asked = {}; }
            if (!host->frames.has_ready(host->frames.ctx)) {
                // One request is good for GTA's next frame. Asking again before that changes nothing.
                if (Clock::now() - asked > milliseconds(part ? every : every_whole)) { asked = Clock::now(); host->frames.request(host->frames.ctx, seq = seq % 1000000 + 1, part, part ? rect : nullptr); }
                return false;
            }
            if (!take(f) || f.px.size() < size_t(f.w) * f.h * 4 || f.px.empty()) return false;
            if (!f.x && !f.y && (!part || f.w > rect[0][2])) { full_w = f.w; full_h = f.h; }
            return full_w != 0;
        }
        void only(const Point (&c)[4]) {             // the next ones: around these corners, with room to move
            double x0 = 1e9, y0 = 1e9, x1 = 0, y1 = 0;
            for (const Point& p : c) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
            const double room = 50 + 0.08 * (y1 - y0);
            rect[0][0] = uint32_t(std::max(0.0, x0 - room)); rect[0][1] = uint32_t(std::max(0.0, y0 - room));
            const uint32_t r = uint32_t(std::clamp(x1 + room, 0.0, double(full_w))), b = uint32_t(std::clamp(y1 + room, 0.0, double(full_h)));
            part = r > rect[0][0] + 60 && b > rect[0][1] + 60;
            rect[0][2] = r - rect[0][0]; rect[0][3] = b - rect[0][1];
        }
    };
    // Where on the page the pointer is, from now on: these corners in the frame are those on the page.
    void aim_at(const Point (&c)[4], double x0, double y0, double x1, double y1, const Frames& in) {
        std::lock_guard l(aim_mx);
        aim = Aim::from(c, x0, y0, x1, y1); aim_w = in.full_w; aim_h = in.full_h; aimed = Clock::now();
    }

    void follow_glass() {
        int k = good, missed = 0, tried = 0;
        bool told = false, ever = false;
        Point was[4]; uint64_t before = 0;
        auto last_found = Clock::now(), drawn_at = last_found;
        uint64_t drawn = 0; bool away = false;
        auto moved_at = Clock::now(); Point rest[4];
        Frames in; Earlier earlier; bool changed = false;
        lay(k);
        // To see how a phone really moves: where its corners were in each frame, if there is a file for it in the mod's folder.
        const std::string track_file = str(host->mod_dir) + "/track.txt";
        FILE* track_log = std::fopen(track_file.c_str(), "rb"); int logged = 0;
        if (track_log) { std::fclose(track_log); track_log = std::fopen(track_file.c_str(), "ab"); }
        while (on) {
            // The phone isn't drawn any more: put away, or a menu of GTA's is over it. The game goes with it at once.
            if (const uint64_t n = game.draws(); n != drawn) { drawn = n; drawn_at = Clock::now(); away = false; }
            else if (!away && ever && Clock::now() - drawn_at > milliseconds(300)) { away = true; game.send("glass gone\n"); }
            // The console's screen hardly ever moves. While it doesn't, a look now and then is enough.
            const bool still = game.on_console && ever && Clock::now() - moved_at > milliseconds(700);
            if (!in.next(still ? 60 : 3, ever ? 100 : 30)) continue;
            if (away) { last_found = Clock::now(); continue; }
            uint64_t ns = now_ns(), number = 0;      // number: which of GTA's frames, where that is known
#ifdef _WIN32
            win::frame_taken(ns, number);
#endif
            ++frames;
            Glass g = look(in.f, k);
            // In a haze the first way finds nothing, or something a little off. Where both find it they agree within half a pixel.
            if (ever && Clock::now() - last_found < std::chrono::seconds(3)) {
                const Glass e = look_near(in.f, k, was);
                double apart = 0, jump = 0;
                if (g.ok) for (int i = 0; i < 4; ++i) {
                    apart = std::max(apart, std::hypot(e.corner[i].x - g.corner[i].x, e.corner[i].y - g.corner[i].y));
                    jump = std::max(jump, std::hypot(g.corner[i].x + in.f.x - was[i].x, g.corner[i].y + in.f.y - was[i].y));
                }
                if (e.ok && (!g.ok || apart > 2)) { g = e; ++by_edges; }
                // Half of the glass, or something else that is blue: a phone doesn't jump from one frame to the next. If
                // it is still there after a moment, the view has changed.
                else if (!e.ok && jump > 60 && Clock::now() - last_found < milliseconds(400)) g.ok = false;
            }
            if (!g.ok) { g = earlier.look(in.f, k); changed = g.ok; }
            if (!g.ok) {
                if (++missed == 4) { in.part = false; in.asked = {}; }
                // At first each colour gets half a second. Later it was fine, so something is just in the way.
                if (Clock::now() - last_found > milliseconds(ever ? 2500 : 500)) {
                    last_found = Clock::now() - milliseconds(ever ? 1700 : 0); earlier.keep(in.f, k); k = (k + 1) % COLOURS; lay(k);
                    if (++tried == COLOURS && !told) { say(t0_now() + (game.on_console ? "the console's screen" : "the phone's glass") + " isn't found in any colour"); told = true; }
                }
                continue;
            }
            Point c[4]; for (int i = 0; i < 4; ++i) c[i] = {g.corner[i].x + in.f.x, g.corner[i].y + in.f.y};
            if (!ever || told || k != good) say(t0_now() + (game.on_console ? "found the console's screen, colour " : "found the phone's glass, colour ") + std::to_string(k) + ": " + std::to_string(int(c[0].x)) + "," + std::to_string(int(c[0].y)) + " to " + std::to_string(int(c[2].x)) + "," + std::to_string(int(c[2].y)) + " of " + std::to_string(in.full_w) + " x " + std::to_string(in.full_h) + (changed ? ", by its change" : ""));
            changed = false;
            missed = tried = 0; ++found; told = false; ever = true; good = k; last_found = Clock::now();
            if (const double dt = double(ns - before) / 1e9; before && dt < 0.2 && dt > 0.005)
                for (int i = 0; i < 4; ++i) fastest = std::max<int>(fastest, int(std::hypot(c[i].x - was[i].x, c[i].y - was[i].y) / dt));
            before = ns; std::copy(c, c + 4, was);
            for (int i = 0; i < 4; ++i) if (std::hypot(c[i].x - rest[i].x, c[i].y - rest[i].y) > 0.8) { std::copy(c, c + 4, rest); moved_at = last_found; break; }
            char line[260]; int n = std::snprintf(line, sizeof line, "glass");
            for (const Point& p : c) n += std::snprintf(line + n, sizeof line - size_t(n), " %.2f %.2f", p.x, p.y);
            n += std::snprintf(line + n, sizeof line - size_t(n), " %u %u %llu", in.full_w, in.full_h, static_cast<unsigned long long>(ns));
            std::snprintf(line + n, sizeof line - size_t(n), number ? " %llu\n" : "\n", static_cast<unsigned long long>(number));
            game.send(line);
            if (game.booted && !told_at) told_at = now_ms();
            const Program::Place& g0 = game.place;
            const auto u = [&](double t, double size) { return (t - g0.edge) * size / (size - 2 * g0.edge); };    // as in glass.js
            aim_at(c, u(g0.rim, g0.w), u(g0.rim, g0.h), u(g0.w - g0.rim, g0.w), u(g0.h - g0.rim, g0.h), in);
            in.only(c);
            if (track_log && number && ++logged < 40000) std::fprintf(track_log, "%llu %.3f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f\n", static_cast<unsigned long long>(number), double(ns) / 1e6, c[0].x, c[0].y, c[1].x, c[1].y, c[2].x, c[2].y, c[3].x, c[3].y);
        }
        if (track_log) std::fclose(track_log);
    }

    // The phone's own screen, for the pointer in the menus: found by a colour for a moment, then followed by the menu's
    // own picture (align.h).
    std::atomic<int64_t> pointed{0};                 // when the pointer last moved, ms
    static int64_t now_ms() { return int64_t(now_ns() / 1000000); }
    void follow_page() {
        Frames in;
        Align::M m{}; bool known = false;
        Align::Page page[2]; uint32_t number = 0; int have = 0;
        std::vector<uint8_t> px;
        auto lost = Clock::now(), wary = Clock::time_point{}, flashed = Clock::time_point{};
        const auto see = [&](const Glass& g) {
            Point c[4]; for (int i = 0; i < 4; ++i) c[i] = {g.corner[i].x + in.f.x, g.corner[i].y + in.f.y};
            // The colour's corners are RIM in from the glass's own.
            const double e = 1 + 2.0 * RIM / (W - 2.0 * RIM), h = 1 + 2.0 * RIM / (H - 2.0 * RIM);
            const Align::M inner = Align::from(c);
            const Point all[4] = {Align::at(inner, -e, -h), Align::at(inner, e, -h), Align::at(inner, e, h), Align::at(inner, -e, h)};
            m = Align::from(all); known = true; ++found;
            aim_at(all, 0, 0, W, H, in); in.only(all);
        };
        const auto find = [&] {
            const auto start = Clock::now();
            flashed = start; known = false; in.part = false; in.asked = {};
            Earlier earlier;
            for (int t = 0; t < COLOURS && on && !known; ++t) {
                const int k = (good + t) % COLOURS;
                if (t) earlier.keep(in.f, (good + t - 1) % COLOURS);
                lay(k);
                for (const auto from = Clock::now(); on && !known && Clock::now() - from < milliseconds(400);) {
                    if (!in.next(3, 3)) continue;
                    ++frames;
                    Glass g = look(in.f, k);
                    if (!g.ok) g = earlier.look(in.f, k);
                    if (!g.ok) continue;
                    see(g); good = k;
                }
            }
            game.found();
            say(t0_now() + (known ? "found the phone for the pointer, colour " + std::to_string(good) + ", " : std::string("didn't find the phone for the pointer, ")) + std::to_string(std::chrono::duration_cast<milliseconds>(Clock::now() - start).count()) + " ms");
            lost = Clock::now(); wary = Clock::now() + milliseconds(300);
        };
        find();
        while (on) {
            if (game.waiting) {                      // still loading: the colour is there, so it is easy
                if (!known) { if (Clock::now() - flashed > std::chrono::seconds(2)) find(); else std::this_thread::sleep_for(milliseconds(5)); continue; }
                if (in.next(30, 30)) if (const Glass g = look(in.f, game.colour); g.ok) see(g);
                lost = Clock::now(); wary = lost + milliseconds(300);
                continue;
            }
            if (!game.menus) { lost = Clock::now(); std::this_thread::sleep_for(milliseconds(20)); continue; }
            if (game.newest(px, number)) { page[1] = std::move(page[0]); page[0] = Align::ready(px.data(), W, H); have = std::min(have + 1, 2); }
            if (known && have && in.next(60, 60)) {
                ++frames;
                // From the frame's numbers to the part's, and back. A picture just laid isn't in the frames yet.
                const Align::M to{1, 0, -double(in.f.x), 0, 1, -double(in.f.y), 0, 0, 1}, from{1, 0, double(in.f.x), 0, 1, double(in.f.y), 0, 0, 1};
                const bool check = Clock::now() > wary;
                for (int i = 0; i < have; ++i) {
                    Align::M g = Align::times(to, m);
                    if (Align::follow(page[i], in.f.px.data(), int(in.f.w), int(in.f.h), g, 60, check) < 0) continue;
                    m = Align::times(from, g); for (double& v : m) v /= m[8];
                    Point c[4]; Align::corners(m, c);
                    aim_at(c, 0, 0, W, H, in); in.only(c);
                    ++found; lost = Clock::now();
                    break;
                }
                if (check) wary = Clock::now() + milliseconds(1500);
            } else if (!known) std::this_thread::sleep_for(milliseconds(5));
            // Lost, and the pointer is wanted: the colour again, for a moment.
            const auto now = Clock::now();
            if (now - lost > milliseconds(1500) && now - flashed > std::chrono::seconds(8) && now_ms() - pointed < 1000) find();
        }
    }
    void stop() { on = false; if (thread.joinable()) thread.join(); std::lock_guard l(aim_mx); aim = {}; }
    // The pointer, from a place in GTA's picture (0 to 1) to the page. False when it isn't on the glass.
    bool point(double x, double y, Point& to) {
        std::lock_guard l(aim_mx);
        if (!aim.ok || Clock::now() - aimed > milliseconds(700)) return false;
        to = aim(x * aim_w, y * aim_h);
        return to.x >= 0 && to.y >= 0 && to.x < game.place.w && to.y < game.place.h;
    }
    static std::string t0_now() {
        char t[16]; const std::time_t c = std::time(nullptr); std::tm tm{}; localtime_r(&c, &tm);
        std::strftime(t, sizeof t, "%H:%M:%S ", &tm); return t;
    }
} track;

// ---------------------------------------------------------------- who has the controls
// While the app is open Rock Hard gets every key and button and GTA gets none. At each change-over,
// whatever is still held stays with the side that saw it go down until it is let go, so nothing sticks
// and the press that closes the app does nothing in GTA.
Grid grid;
struct Controls {
    std::mutex mx;
    bool ours = false;
    uint32_t slot = 0, raw = 0, ignore = 0, latch = 0;   // pad: in use, held now, not for the game yet, not for GTA yet
    bool sticks_latched = false;
    uint32_t before = 0;                             // held at the last look, while GTA has the pad
    Pad sent{};
    bool title_down[256]{}, app_down[256]{};
    Clock::time_point chord{};
    bool chording = false;
    std::atomic<bool> close_pressed{false};
    // One press does one thing. The A or Enter that opened or closed Rock Hard may still be down, and a port that makes a
    // controller of the keyboard can tell of it a moment later: so what goes down right after counts for nothing until it
    // is let go, neither in the game nor on the phone's icon.
    // VODKA makes A of a click 150 ms and a few frames later, and it gets a click when Rock Hard closes, to have the mouse
    // again (win/input.h): that A came 370 to 430 ms after, and opened Rock Hard once more.
    // PengVIn makes nothing up, so there GTA hears the next press at once, and only what is still held waits.
#ifdef _WIN32
    static constexpr milliseconds OPENED{350}, CLOSED{700};
#else
    static constexpr milliseconds OPENED{350}, CLOSED{0};
#endif
    Clock::time_point changed{};
    bool swallow[256]{};                             // keys: from before it was opened

    void take() { std::lock_guard l(mx); ours = true; ignore = raw; latch = 0; changed = Clock::now(); std::copy(app_down, app_down + 256, swallow); sticks_latched = false; chording = false; close_pressed = false;
        sent = {}; sent.left_x = 9;      // so the game hears of the pad at once, not with its first press
    }
    void give_back() { std::lock_guard l(mx);
#ifndef _WIN32
        // From here on GTA and PengVIn have the guitar, as that pad and with those buttons.
        if (ours && slot == Guitar::SLOT && guitar.pengvins() >= 0) { slot = uint32_t(guitar.pengvins()); raw = guitar.pengvins_buttons(); }
#endif
        if (ours) { ours = false; latch = before = raw; sticks_latched = true; changed = Clock::now(); } }

#ifndef _WIN32
    Guitar guitar;
    std::thread guitar_thread;
    std::atomic<bool> guitar_on{false};
    void hear_guitar() {                             // mx held
        std::vector<Pad> news;
        guitar.read(news);
        if (!ours) return;
        for (Pad& p : news) hear(Guitar::SLOT, true, &p);
        // It tells of changes only, but how long two buttons are held closes the game.
        if (news.empty() && guitar.file() >= 0 && slot == Guitar::SLOT) { Pad p = guitar.held(); hear(Guitar::SLOT, true, &p); }
    }
    void follow_guitar() {                           // a thread of its own: a press counts from when it was made
        guitar_on = true;
        guitar_thread = std::thread([this] {
            Clock::time_point looked{};
            while (guitar_on) {
                int fd = -1; bool open = false;
                {
                    std::lock_guard l(mx);
                    open = ours;
                    if (!ours) guitar.leave();
                    else if (guitar.file() < 0 && Clock::now() - looked > milliseconds(1000)) { looked = Clock::now(); if (guitar.find()) say("a guitar is read by Rock Hard itself"); }
                    if (ours) hear_guitar();
                    fd = guitar.file();
                }
                if (!open) looked = {};
                pollfd f{fd, POLLIN, 0};
                if (fd >= 0) poll(&f, 1, 50); else std::this_thread::sleep_for(milliseconds(50));
            }
        });
    }
    void leave_guitar() { guitar_on = false; if (guitar_thread.joinable()) guitar_thread.join(); guitar.leave(); }
    ~Controls() { leave_guitar(); }                  // GTA may end without a word: a thread left running would end it with a crash
#endif
    void pad(uint32_t s, bool connected, Pad* p) {
        std::lock_guard l(mx);
#ifndef _WIN32
        if (ours && connected && guitar.file() >= 0) { hear_guitar(); if (guitar.is_it(s, p->buttons)) { *p = {}; return; } }
#endif
        hear(s, connected, p);
    }
    void hear(uint32_t s, bool connected, Pad* p) {  // mx held
        if (!connected) { if (s == slot) raw = 0; return; }
        if (p->buttons && s != slot) { slot = s; ignore = latch = 0; }
        if (s != slot) { if (ours) *p = {}; return; }
        raw = p->buttons;
        if (!ours) {
            // A on Rock Hard's icon opens it. GTA doesn't get that press.
            const uint32_t pressed = raw & ~before;
            before = raw;
            const bool settling = Clock::now() - changed < CLOSED;
            if (settling) latch |= pressed;
            else if (pressed & PAD_A && grid.picked()) { grid.pick(); latch |= PAD_A; }
            if (console_menu.showing()) {            // or in the console's menu
                const bool moving = raw & (PAD_LEFT | PAD_RIGHT) || std::fabs(p->left_x) > 0.4f;
                if (console_menu.waiting()) { p->buttons &= ~(PAD_LEFT | PAD_RIGHT); p->left_x = 0; }
                else if (moving) console_menu.moved();
                if (pressed & PAD_A && !settling && !console_menu.press(true)) latch |= PAD_A;
            }
            latch &= raw;
            p->buttons &= ~latch;
            if (console_menu.gives_pad()) p->buttons |= PAD_A;
            if (sticks_latched) {
                const auto off = [](float v) { return std::fabs(v) < 0.25f; };
                if (off(p->left_x) && off(p->left_y) && off(p->right_x) && off(p->right_y) && p->left_trigger < 0.1f && p->right_trigger < 0.1f) sticks_latched = false;
                else { const uint32_t b = p->buttons; *p = {}; p->buttons = b; }
            }
            return;
        }
        if (Clock::now() - changed < OPENED) ignore |= raw;
        ignore &= raw;
        Pad now = *p;
        now.buttons &= ~ignore;
        *p = {};
        // Back + Start held for 0.7 s closes the app from anywhere in it.
        const bool both = (raw & (PAD_MENU | PAD_VIEW)) == (PAD_MENU | PAD_VIEW);
        if (both && !chording) chord = Clock::now();
        if (both && Clock::now() - chord > milliseconds(700)) close_pressed = true;
        chording = both;
        const auto moved = [](float a, float b) { return std::fabs(a - b) > 0.01f; };
        if (now.buttons == sent.buttons && !moved(now.left_x, sent.left_x) && !moved(now.left_y, sent.left_y) && !moved(now.right_x, sent.right_x)
            && !moved(now.right_y, sent.right_y) && !moved(now.left_trigger, sent.left_trigger) && !moved(now.right_trigger, sent.right_trigger)) return;
        sent = now;
        char line[200];
#ifdef _WIN32
        const int guitar_too = 0;
#else
        const int guitar_too = s == Guitar::SLOT;    // the page then takes its tilt for star power
#endif
        std::snprintf(line, sizeof line, "pad %llu %u %.3f %.3f %.3f %.3f %.3f %.3f %d\n", static_cast<unsigned long long>(now_ns()), now.buttons,
                      double(now.left_x), double(now.left_y), double(now.right_x), double(now.right_y), double(now.left_trigger), double(now.right_trigger), guitar_too);
        game.send(line);
    }

    bool key(uint8_t vk, bool down, uint16_t repeats, uint8_t mods) {   // true keeps it from GTA
        std::lock_guard l(mx);
        KeyChord bound{};
        if (host->actions_ext.get_binding(host->actions_ext.ctx, act_toggle, &bound, nullptr) && bound.vk == vk) return false;
        if (!ours) {
            if (app_down[vk]) { if (!down) app_down[vk] = false; return true; }
            if (down && !title_down[vk] && vk == 0x0D && grid.picked()) { grid.pick(); app_down[vk] = true; return true; }    // Enter, as A
            if (down && !title_down[vk] && console_menu.showing()) {
                if (vk == 0x25 || vk == 0x27 || vk == 'A' || vk == 'D') { if (console_menu.waiting()) { app_down[vk] = true; return true; } console_menu.moved(); }
                if (vk == 0x0D && !console_menu.press(false)) { app_down[vk] = true; return true; }
            }
            title_down[vk] = down;
            return false;
        }
        if (title_down[vk]) { if (!down) title_down[vk] = false; return down; }   // let GTA see it go up
        if (swallow[vk]) { if (!down) swallow[vk] = app_down[vk] = false; return true; }
        app_down[vk] = down;
        uint8_t text[16];
        const size_t n = down ? host->keyboard.key_text(host->keyboard.ctx, vk, mods, text, sizeof text) : 0;
        char line[120];
        int at = std::snprintf(line, sizeof line, "key %u %d %d %u ", vk, down, repeats > 1, mods);
        for (size_t i = 0; i < n && i < sizeof text; ++i) at += std::snprintf(line + at, sizeof line - size_t(at), "%02x", text[i]);
        std::snprintf(line + at, sizeof line - size_t(at), "\n");
        game.send(line);
        return true;
    }

    // The mouse works the menus: what it points at on the phone. The pointer is asked for only then (App::tick).
    std::atomic<bool> pointer{false};
    int sent_x = -1, sent_y = -1; uint32_t sent_buttons = 0, buttons_before = 0;
    float seen_x = 0, seen_y = 0;
    bool mouse(uint8_t buttons, int32_t wheel) {
        std::lock_guard l(mx);
        if (!ours) return false;
        if (!pointer) { buttons_before = buttons; return true; }
        PointerView v{}; v.size = sizeof v;
        Point p;
        const float *b = v.picture;
        const bool there = host->input_more.pointer_view && host->input_more.pointer_view(host->input_more.ctx, &v);
        if (there && (v.x != seen_x || v.y != seen_y || buttons)) { seen_x = v.x; seen_y = v.y; track.pointed = Track::now_ms(); }
        const bool on = there && b[2] > b[0] && b[3] > b[1]
            && track.point((v.x - b[0]) / (b[2] - b[0]), (v.y - b[1]) / (b[3] - b[1]), p);
        // A press counts where it is made. One held since before, or begun beside the phone, does nothing.
        const uint32_t pressed = buttons & ~buttons_before;
        buttons_before = buttons;
        const uint32_t now = (sent_buttons & buttons) | (on ? pressed : 0);
        const int x = on ? int(std::lround(p.x)) : sent_x, y = on ? int(std::lround(p.y)) : sent_y;
        if (x == sent_x && y == sent_y && now == sent_buttons && !(wheel && on)) return true;
        sent_x = x; sent_y = y; sent_buttons = now;
        game.send("mouse " + std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(now) + " " + std::to_string(on ? wheel : 0) + "\n");
        return true;
    }
} controls;

// ---------------------------------------------------------------- the tile on the home screen (VISE)
struct Tile {
    std::atomic<uintptr_t> api{0}, ticks{0};
    uint32_t id = 0;
    uint64_t last_tick = 0, icon = 0;
    Clock::time_point tried{};

    static void found(uintptr_t self, Utf8, Utf8 payload) {
        const std::string s = str(payload);
        const auto field = [&](const char* key) -> uintptr_t {
            const size_t at = s.find(std::string("\"") + key + "\":\"0x");
            return at == std::string::npos ? 0 : std::strtoull(s.c_str() + at + std::strlen(key) + 6, nullptr, 16);
        };
        Tile& t = *reinterpret_cast<Tile*>(self);
        t.ticks = field("ticks");
        t.api = field("api");
    }
    void look() {
        host->events.subscribe(host->events.ctx, u("vise.gameui.ready"), found, reinterpret_cast<uintptr_t>(this));
        host->events.emit(host->events.ctx, u("vise.gameui.query"), u("{}"), EVENT_EXCLUDE_SELF);
    }
    const GameUi* ui() const {
        const auto* a = reinterpret_cast<const GameUi*>(api.load());
        return a && a->size >= offsetof(GameUi, mission_to_messages) && a->version == 1 && a->available && a->app_add && a->app_poll && a->is_open ? a : nullptr;
    }
    // Script thread, every tick. True when the player opened the app from its tile.
    bool opened() {
        const GameUi* a = ui();
        if (!a) return false;
        if (const auto* t = reinterpret_cast<const std::atomic<uint64_t>*>(ticks.load())) {
            const uint64_t n = t->load();
            if (n < last_tick) { id = 0; icon = 0; }     // VISE started over
            last_tick = n;
        }
        if (!id) {
            if (Clock::now() - tried < milliseconds(2000)) return false;
            tried = Clock::now();
            if (!icon) icon = load_icon(*a);
            uint32_t got = 0;
            const int e = a->app_add(a->ctx, "rockhard.phone", "Rock Hard", icon, &got);
            if ((e == OK || e == UNAVAILABLE) && got) { id = got; say("the app is on the phone's home screen list"); }
            return false;
        }
        uint32_t which = 0;
        return a->app_poll(a->ctx, id, &which) == OK && which;
    }
    int phone_open() const {             // 1, 0, or -1 when VISE isn't there to say
        const GameUi* a = ui();
        int32_t open = 0;
        return a && a->is_open(a->ctx, &open) == OK ? open != 0 : -1;
    }
    void hold(bool on) const {           // stops the home screen turning pages under the app
        const GameUi* a = ui();
        if (a && id && a->size >= sizeof(GameUi) && a->overlay_set) a->overlay_set(a->ctx, id, on, "Rock Hard");
    }

private:
    static uint64_t load_icon(const GameUi& a) {
        if (a.size < offsetof(GameUi, grid_to_state) || !a.picture_rgba) return STOCK_ICON;
        std::vector<uint8_t> px(256 * 256 * 4);
        FILE* f = std::fopen((str(host->mod_dir) + "/icon.rgba").c_str(), "rb");
        const bool whole = f && std::fread(px.data(), 1, px.size(), f) == px.size();
        if (f) std::fclose(f);
        uint64_t key = 0;
        return whole && a.picture_rgba(a.ctx, "rockhard_phone_icon", 256, 256, px.data(), px.size(), &key) == OK && key ? key : STOCK_ICON;
    }
} tile;

// ---------------------------------------------------------------- the app
struct App {
    bool open = false, phone_seen = false, away = false, hinted = false;
    int64_t unfound = 0;                             // since when, ms
    Clock::time_point focused_at{};
    std::vector<uint8_t> screen;
    Clock::time_point opened_at{}, closed_at{}, seen{}, splash_at{};
    uint64_t laid = 0;
    // For finding slowdowns, in the log: script ticks (fewer than GTA's frames), pictures put on the phone,
    // and times GTA drew the phone with one, all per second.
    Clock::time_point noted_at{};
    int ticks = 0, pictures_noted = 0, draws_noted = 0, on_time_noted = 0, after_close = 0;

    static std::string t0() { return Track::t0_now(); }
    int frames_noted = 0, found_noted = 0;
    void note(const char* what) {
        const auto now = Clock::now();
        const double s = std::max(0.001, std::chrono::duration<double>(now - noted_at).count());
        if (game.over && open) {
            const int f = track.frames, g = track.found, e = track.by_edges.exchange(0);
            const auto per = [&](int n) { return std::to_string(int(std::lround(n / s))); };
            say(t0() + what + ": " + per(ticks) + " script ticks" + ", " + per(f - frames_noted) + " frames read, glass found in " + per(g - found_noted) + (e ? ", " + per(e) + " of them by its edges" : "") + ", a second, moving up to " + std::to_string(track.fastest.exchange(0)) + " pixels a second");
            noted_at = now; ticks = 0; frames_noted = f; found_noted = g; return;
        }
        const int pictures = game.pictures, draws = beat.draws, on_time = beat.on_time;
        char line[200];
        std::snprintf(line, sizeof line, "%s%s: %.0f script ticks, %.0f pictures, %s drawn %.0f times a second, %.0f of them with their own picture", t0().c_str(), what, ticks / s,
                      (pictures - pictures_noted) / s, game.on_console ? "console" : "phone", (draws - draws_noted) / s, (on_time - on_time_noted) / s);
        say(line + (game.on_console && open ? ", " + std::to_string(int(std::lround(console.sent_since() / s))) + " MiB a second to the card" : std::string()));
        noted_at = now; ticks = 0; pictures_noted = pictures; draws_noted = draws; on_time_noted = on_time;
    }
    // Every ten seconds while open, and for twenty after closing.
    void count(Clock::time_point now) {
        ++ticks;
        if (now - noted_at < std::chrono::seconds(10)) return;
        if (open) note("open");
        else if (after_close > 0) { --after_close; note("closed"); }
        else { noted_at = now; ticks = 0; }
    }

    void send_settings() const {
        const auto get = [](uint32_t id) { return host->config.get_int(host->config.ctx, id); };
        game.send("set " + std::to_string(get(game.over ? set_over_offset : game.on_console ? set_console_offset : set_offset)) + " " + std::to_string(get(game.over ? set_over_fps : set_fps)) + " " + std::to_string(get(set_over_ahead)) + (set_over_steps && host->config.get_bool(host->config.ctx, set_over_steps) ? " 1" : " 0") + "\n");
    }

    void start(bool on_console) {
        if (game.alive && !game.fits(on_console)) game.stop();                  // the other screen, or the setting was changed
        if (!game.alive && !game.start(on_console)) return;
        open = true; phone_seen = false; away = false; unfound = 0;
        note("before opening");
        opened_at = seen = Clock::now(); splash_at = {};
        if (on_console) console.begin();
        laid = game.draws();
        game.open_screen();
        if (!game.over) beat.start();
        focused_at = Clock::now();
        game.exit_pressed = false;
        send_settings();
        game.send("show\n");
        controls.take();
#ifdef _WIN32
        win::capture(true);
#endif
        if (!on_console) tile.hold(true);
    }
    void close() {
        if (!open) return;
        note("open, until now");
        if (!game.on_console && game.pictured && phone_seen && !phone_screen.painted()) say("PengVIn's screens don't see the phone, so its picture was laid the old way, which takes much of the card's memory", 1);
        open = false; after_close = 2; game.lost_phone = false;
        controls.give_back();
#ifdef _WIN32
        win::capture(false);
#endif
        game.send("hide\n");
        beat.stop(); track.stop();
        show_pointer(false);
        game.close_screen();
        if (!game.on_console) tile.hold(false);
        closed_at = Clock::now();
    }

    void show_pointer(bool on) {
        if (controls.pointer.exchange(on) != on && host->input.set_cursor_visible) host->input.set_cursor_visible(host->input.ctx, on);
    }

    void splash(double t) {              // five frets lighting up in turn while the game loads
        const uint32_t W = game.wide, H = game.high;
        constexpr uint8_t night[3] = {8, 10, 20};
        game.ground(screen, game.on_console && !game.over ? night : Track::KEYS[game.colour]);       // the colour it is found by
        constexpr uint8_t colour[5][3] = {{46, 232, 74}, {255, 52, 52}, {255, 210, 31}, {44, 123, 255}, {255, 138, 20}};
        for (int k = 0; k < 5; ++k) {
            const double glow = 0.3 + 0.7 * std::pow(std::max(0.0, std::cos(t * 5 - k * 0.8)), 3);
            const int cx = int(W) / 2 + (k - 2) * 80, cy = int(H) / 2, r = 28;
            for (int y = -r; y <= r; ++y)
                for (int x = -r; x <= r; ++x)
                    if (x * x + y * y <= r * r)
                        for (int c = 0; c < 3; ++c) screen[(size_t(cy + y) * W + size_t(cx + x)) * 4 + size_t(game.on_console ? 2 - c : c)] = uint8_t(colour[k][c] * glow);
        }
    }

    void tick(bool player_ready) {
        const auto now = Clock::now();
        count(now);
        settings.follow();
        if (player_ready && !grid.trouble.empty()) { toast(grid.trouble, 9000); grid.trouble.clear(); }
        const bool from_menu = console_menu.tick(int(host->config.get_choice(host->config.ctx, set_console_place)) - 1, !open);
        const bool from_grid = grid.tick(!open), tapped = tile.opened() || from_grid, key = toggle.exchange(false);
        if (!open) {
            const bool there = console.on();
            if (there && !hinted && player_ready) { hinted = true; toast(host->config.get_choice(host->config.ctx, set_console_place) ? "Rock Hard is among the console's games. Page Up opens it too." : "Press Page Up to play Rock Hard on the console.", 6000); say("the console is on"); }
            if ((tapped || key || from_menu) && player_ready) start(!tapped && (there || from_menu));
            else if (game.alive && now - closed_at > std::chrono::minutes(host->config.get_int(host->config.ctx, set_keep))) { say("quitting the game: not used for a while"); game.stop(); }
            return;
        }
        if (settings_changed.exchange(false)) send_settings();
        if (!game.alive) {
            toast(game.unpacked ? "Rock Hard's game isn't packed in. Build it with build-game.sh first." : game.sandbox && !game.booted ? "Rock Hard's sandbox isn't allowed on this system. See the mod's README." : "Rock Hard stopped. Open the app to start it again.", 8000);
            return close();
        }
        if (key || game.exit_pressed || controls.close_pressed || !player_ready) return close();

#ifdef _WIN32
        game.hurry(now);
#endif
        game.tell_settings(now);
        if (game.over) {                 // over GTA only while GTA is the window in use
#ifdef _WIN32
            game.tell_window();
#endif
            const auto state = host->keyboard.window_state;
            if (!state || state(host->keyboard.ctx) & WINDOW_FOCUSED) focused_at = now;
            const bool gone = now - focused_at > milliseconds(250);
            if (gone != away) { away = gone; game.send(away ? "hide\n" : "show\n"); }
            if (away) seen = now;                    // GTA may not draw the phone meanwhile
        }
        if (!track.on && (game.over || !game.on_console)) track.start();
        // Over GTA, but the glass isn't found: on the console's or the phone's own screen, then.
        if (game.over && game.booted && !track.told_at && !away && phone_seen) {
            if (!unfound) unfound = Track::now_ms();
            else if (Track::now_ms() - unfound > 7000) {
                const bool console = game.on_console;
                say(std::string(console ? "the console's screen" : "the phone's glass") + " wasn't found, so Rock Hard goes on that itself");
                toast(console ? "Rock Hard can't follow the TV here, so it plays on the TV's own screen."
                              : "The light hides the phone, so Rock Hard plays on the phone's own screen this time.", 6000);
                close(); (console ? game.lost_console : game.lost_phone) = true; return start(console);
            }
        } else unfound = 0;
        // Over GTA the game covers the loading picture as soon as it is told where. A moment later that can go.
        if (game.over && game.waiting && game.booted && track.told_at && Track::now_ms() - track.told_at > 350) { game.game_shows(); Track::lay(game.colour); }
        show_pointer(game.booted && game.menus && !away && (game.over || !game.on_console));
        if (game.on_console && !console.follow()) game.refused = true;

        // Closed when the phone is put away, or the console turned off. VISE says so of the phone at once; without it, the
        // screen is no longer drawn.
        const int phone = game.on_console ? -1 : tile.phone_open();
        if (phone == 1) phone_seen = true;
        if (phone == 0 && phone_seen) return close();
        const uint64_t n = game.draws();
        if (n != laid) { laid = n; seen = now; phone_seen = true; }
        if (phone < 0 && now - seen > milliseconds(phone_seen ? 1500 : 3000)) {
            if (!phone_seen) toast("Take out your phone or turn on the console first, then open Rock Hard.");
            return close();
        }

        if (game.waiting && now - splash_at > milliseconds(game.on_console ? 66 : 33)) {
            splash_at = now;
            splash(std::chrono::duration<double>(now - opened_at).count());
            game.splash(screen);
        }
        if (game.refused) { say("PengVIn refused the picture", 0); close(); }
    }
} app;
}  // namespace

extern "C" __attribute__((visibility("default"))) bool pengvin_mod_entry(const Host* h, Callbacks* c) noexcept {
    if (!h || !c || h->abi_version != 1 || h->size < sizeof(Host) || c->size < sizeof(Callbacks)) return false;
    host = h;
    settings.start(h);
    const auto changed = [](uintptr_t, uint32_t, int64_t) { settings_changed = true; };
    set_offset = settings.add_int(u("video_offset_ms"), u("Phone's own screen: picture delay (ms)"),
        u("Raise it if notes reach the frets after you hear them."), 50, 0, 250, 5, changed);
    set_fps = settings.add_int(u("fps"), u("Phone's own screen, and the console: frame rate"), u("Lower it if the title slows down."), 60, 20, 60, 10, changed);
    set_keep = settings.add_int(u("keep_minutes"), u("Keep ready (minutes)"),
        u("How long Rock Hard stays loaded after you close it. 0 quits at once."), 5, 0, 60, 1, changed);
    set_nosandbox = settings.add_bool(u("no_sandbox"), u("Run without browser sandbox"),
        u("Only if Rock Hard won't start on your system. Less protection if a downloaded song file is malicious."), false, [](uintptr_t, uint32_t, bool) {}, false);      // not in Rock Hard: its page plays the songs this protects from
#ifdef _WIN32
    set_first = settings.add_bool(u("go_first"), u("Go ahead of the title"),
        u("Rock Hard's pictures are drawn before the title's next frame, on the processor and the card. Off if the title stutters."), true, [](uintptr_t, uint32_t, bool) {});
#endif
    set_over = settings.add_bool(u("window"), u("On the phone: show over the title"),
        u("At your monitor's speed, following the phone as it moves. Off: on the phone's own screen, at the title's frame rate."), true, [](uintptr_t, uint32_t, bool) {});
    set_over_fps = settings.add_int(u("window_fps"), u("Over the title: frame rate"), u("The most it draws. Lower it if the title slows down."), 165, 30, 240, 15, changed);
    set_over_offset = settings.add_int(u("window_offset_ms"), u("Over the title: picture delay (ms)"),
        u("Raise it if notes reach the frets after you hear them."), 15, 0, 250, 5, changed);
    set_over_ahead = settings.add_int(u("glass_ahead_ms"), u("Over the title: tracking (ms)"), u("Raise it if the picture trails the phone as it moves, lower it if it runs ahead."), 10, -40, 60, 5, changed);
#ifdef _WIN32
    set_over_steps = settings.add_bool(u("glass_steps"), u("Over the title: move in the title's steps"),
        u("On: the picture moves only when the title's phone does. Off: it glides in between. Keep the one that sways less for you."), false, [](uintptr_t, uint32_t, bool) { settings_changed = true; });
#endif
    set_over_screen = settings.add_int(u("window_monitor"), u("Over the title: monitor"), u("Not needed on KDE, where it follows the title's window. The one the title fills, 0 is your fastest. Changes the next time Rock Hard starts."), 0, 0, 6, 1, [](uintptr_t, uint32_t, int64_t) {});
    set_icon = settings.add_bool(u("icon"), u("Icon on the phone"),
        u("Rock Hard among the phone's apps. VISE's way where VISE is, its own otherwise. Changes the next time the title starts."), true, [](uintptr_t, uint32_t, bool on) { if (on) grid.again(); });
    set_console_offset = settings.add_int(u("console_offset_ms"), u("On the console's own screen: picture delay (ms)"),
        u("Raise it if notes reach the frets after you hear them."), 50, 0, 250, 5, changed);
    set_console_over = settings.add_bool(u("console_window"), u("On the console: show over the title"),
        u("Over the TV at your monitor's speed. Off: on the TV's own screen, at the title's frame rate."), true, [](uintptr_t, uint32_t, bool on) { if (on) game.lost_console = false; });
    const Utf8 places[] = {u("Off"), u("Instead of Street Trash III"), u("Instead of Time Jackers"), u("Instead of Tenebrae Lux")};
    set_console_place = settings.add_choice(u("console_menu"), u("In the console's games"),
        u("Where Rock Hard is in the in-game console's menu. The game in its place can't be opened meanwhile."), places, 4, 3, [](uintptr_t, uint32_t, uint32_t) {});
    ActionDesc a{};
    a.size = sizeof a;
    a.id = u("toggle"); a.label = u("Open or close Rock Hard"); a.description = u("With the phone out, or the in-game console on.");
    a.default_key = {0x21, 0};           // Page Up
    a.consume = true;
    a.callback = [](uintptr_t, uint32_t) { toggle = true; };
    act_toggle = h->actions.register_action(h->actions.ctx, &a);
    console_menu.start(h, str(h->mod_dir), str(h->data_dir), [](const std::string& s) { say(s); });
    phone_screen.start(h);
#ifndef _WIN32
    controls.follow_guitar();
#endif
    if (!console.start(h)) say("the in-game console's screen can't be used with this PengVIn", 1);
    else if (!console.pieces()) say("PengVIn has no room for the console's screen in pieces, so it is laid whole, which costs more");
    tile.look();
    if (h->config.get_bool(h->config.ctx, set_icon)) grid.start(h, [](const std::string& s) { say(s); }, [] { return tile.api.load() != 0; });

    c->tick = [](uintptr_t, uint32_t, double, bool player_ready) { app.tick(player_ready); };
    c->on_key = [](uintptr_t, uint8_t vk, bool down, uint16_t repeats, uint8_t mods) { return controls.key(vk, down, repeats, mods); };
    c->on_mouse = [](uintptr_t, uint8_t buttons, int32_t, int32_t, int32_t wheel) { return controls.mouse(buttons, wheel); };
    c->on_gamepad = [](uintptr_t, uint32_t slot, bool connected, Pad* p) -> uint32_t { if (p) controls.pad(slot, connected, p); return 0; };
    c->shutdown = [](uintptr_t) {
#ifndef _WIN32
        controls.leave_guitar();
#endif
        controls.give_back(); app.show_pointer(false); beat.stop(); track.stop(); game.stop(); grid.stop(); console.stop(); console_menu.stop(); phone_screen.stop(); };
    say("loaded");
    return true;
}
