// Rock Hard on the in-game phone. SPDX-License-Identifier: GPL-3.0-or-later
//
// Opening the app starts the bundled game (app/rock-hard) as its own program, shows its pictures on the
// phone and hands it the pad and keyboard. Closing the app gives them back to GTA.
//
// Threads: tick runs on the title's script thread, on_key/on_gamepad on PengVIn's input thread, and one
// thread of ours reads the program's pictures and messages, and puts the pictures on the phone.
#include "pengvin_abi.h"
#include "glass.h"
#include "align.h"
#include "grid.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr uint32_t W = 512, H = 1024;                 // the phone's screen
constexpr uint32_t PAD_MENU = 1, PAD_VIEW = 2, PAD_A = 4;
constexpr int OK = 0, UNAVAILABLE = 7;
constexpr uint64_t STOCK_ICON = 0x59f80cd85776d231;   // only if VISE can't take our picture

const Host* host;
uint32_t set_offset, set_fps, set_keep, set_nosandbox, set_over, set_over_offset, set_over_fps, set_over_screen, set_over_ahead, set_icon, act_toggle;
std::atomic<bool> toggle{false}, settings_changed{false};

Utf8 u(const std::string& s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }
Utf8 u(const char* s) { return {reinterpret_cast<const uint8_t*>(s), std::strlen(s)}; }
std::string str(Utf8 s) { return {reinterpret_cast<const char*>(s.data), s.len}; }
void say(const std::string& s, int level = 2) { host->log(host->ctx, uint8_t(level), u(s)); }
void toast(const std::string& s, uint32_t ms = 5000) { host->toast(host->ctx, u(s), ms); }
uint64_t now_ns() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return uint64_t(t.tv_sec) * 1000000000u + uint64_t(t.tv_nsec); }

// ---------------------------------------------------------------- the game's program
struct Program {
    std::mutex mx;                       // guards socket
    int socket = -1;                     // to the program; its input closing ends it
    // Each picture goes on the phone from the reader's thread, as it comes. GTA's scripts tick only about 30
    // times a second, fewer than it draws. PengVIn's layers have a lock of their own and need no title thread.
    std::mutex lay_mx;                   // guards live, and the order of set and clear
    bool live = false;                   // the app is open: pictures may go on the phone
    std::atomic<bool> pictured{false}, refused{false};
    std::atomic<int> pictures{0};
    // In a song every picture says which of GTA's draws it was begun at, and is for the second one after: with
    // GTA keeping the card busy, one in five is not ready for the first. It waits here until its turn.
    uint32_t drawn = 0, held_for = 0, last_for = 0;
    std::vector<uint8_t> held;

    // From opening until the game shows: the loading picture is on the phone. It stands on the colour the glass is found
    // by, so that is done by the time the game is ready, and the bare colour is never seen.
    std::atomic<bool> waiting{false};
    std::atomic<int> colour{0};
    void game_shows() { waiting = false; }

    void open_screen() { std::lock_guard l(lay_mx); live = waiting = true; pictured = refused = false; finding = !over; held_for = last_for = 0; }
    // GTA drew the phone, for the nth time: on with the picture for the next draw. True if this draw had its own.
    bool drew(uint32_t n) {
        std::lock_guard l(lay_mx);
        const bool on_time = last_for && last_for + 2 == n;
        drawn = n;
        if (held_for && live) { last_for = held_for; held_for = 0; put(held); }
        return on_time;
    }
    void arrived(std::vector<uint8_t>& rgba, uint32_t made_at) {
        std::lock_guard l(lay_mx);
        if (!live) return;
        if (made_at && made_at >= drawn && !finding) { held.swap(rgba); rgba.resize(held.size()); held_for = made_at; return; }
        if (made_at && made_at < last_for) return;   // a newer one is on already
        held_for = 0; last_for = made_at;
        if (!made_at) { plain = rgba; ++plain_number; }
        if (!finding) { waiting = false; put(rgba); }
    }
    void put(const std::vector<uint8_t>& rgba) {
        TextureLayer t{sizeof t, W, H, 0, rgba.data(), rgba.size(), nullptr};
        if (!host->texture_layers.set(host->texture_layers.ctx, &t)) refused = true;
        pictured = true; ++pictures;
    }
    // The page writes the draw's number into the last corner as three 2 x 2 blocks (play.js, tagPicture): a mark,
    // the number, the number inverted. Read, then painted over with the row above. 0: not in a song.
    static uint32_t made_at(std::vector<uint8_t>& p) {
        const auto at = [&](size_t x) { const uint8_t* c = &p[(size_t(H - 1) * W + x) * 4]; return uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | c[2]; };
        const uint32_t n = at(W - 3);
        if (at(W - 5) != 0x5a3c96 || at(W - 1) != (~n & 0xffffff)) return 0;
        for (size_t y = H - 2; y < H; ++y) std::memcpy(&p[(y * W + W - 6) * 4], &p[(size_t(H - 3) * W + W - 6) * 4], 6 * 4);
        return n;
    }
    void close_screen() { std::lock_guard l(lay_mx); live = false; host->texture_layers.clear(host->texture_layers.ctx, W, H); }
    // For the pointer in the menus on the phone's own screen: the newest picture, by which the glass is followed, and
    // first a colour in place of it, by which it is found.
    std::atomic<bool> menus{true}, finding{false};
    std::vector<uint8_t> plain;
    std::atomic<uint32_t> plain_number{0};
    void find(const std::vector<uint8_t>& rgba) { std::lock_guard l(lay_mx); if (live) { finding = true; held_for = 0; if (!waiting) { put(rgba); --pictures; } } }
    void found() { std::lock_guard l(lay_mx); if (finding.exchange(false) && live && !plain.empty()) { waiting = false; put(plain); } }
    bool newest(std::vector<uint8_t>& to, uint32_t& number) {
        std::lock_guard l(lay_mx);
        if (plain.empty() || number == plain_number) return false;
        to = plain; number = plain_number;
        return true;
    }

    void key(const std::vector<uint8_t>& rgba) {     // the colour the glass is found by, in place of the splash
        std::lock_guard l(lay_mx);
        if (live && !waiting) put(rgba);
    }
    void splash(const std::vector<uint8_t>& rgba) {
        std::lock_guard l(lay_mx);
        if (!live || !waiting) return;
        TextureLayer t{sizeof t, W, H, 0, rgba.data(), rgba.size(), nullptr};
        if (!host->texture_layers.set(host->texture_layers.ctx, &t)) refused = true;
    }
    std::thread reader;
    std::atomic<bool> alive{false}, booted{false}, sandbox{false}, unpacked{false}, exit_pressed{false};

    void send(const std::string& line) {
        std::lock_guard l(mx);
        // Never waits: a program that stopped reading must not hold up the game's input.
        if (socket >= 0) (void)!::send(socket, line.data(), line.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
    }

    // The program is started for one of two places. Over GTA: drawn on top of the game, just where the phone's
    // glass is in the picture, at the monitor's speed. Otherwise the phone's own screen, at GTA's.
    bool over = false;
    static bool over_wanted() { return host->config.get_bool(host->config.ctx, set_over); }

    bool start() {
        stop();
        over = over_wanted();
        const std::string dir = str(host->mod_dir) + "/app", exe = dir + "/rock-hard", data = "--rh-data=" + str(host->data_dir);
        chmod(exe.c_str(), 0755);        // unpacking may have lost it
        chmod((dir + "/chrome_crashpad_handler").c_str(), 0755);
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) < 0) return false;
        std::vector<const char*> argv{exe.c_str(), data.c_str()};
        if (host->config.get_bool(host->config.ctx, set_nosandbox)) argv.push_back("--no-sandbox");
        const std::string pid = "--rh-pid=" + std::to_string(getpid()), starter = dir + "/over", screen = "--rh-screen=" + std::to_string(host->config.get_int(host->config.ctx, set_over_screen));
        if (over) { chmod(starter.c_str(), 0755); argv[0] = starter.c_str(); argv.push_back("--rh-over=1"); argv.push_back(screen.c_str()); argv.push_back(pid.c_str()); }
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
        alive = true; booted = false; menus = true; { std::lock_guard l(lay_mx); plain.clear(); finding = false; } sandbox = unpacked = false; exit_pressed = false;
        reader = std::thread([this, got] { read_all(got.extra[0], got.output, got.errors); });
        say("started the game, pid " + std::to_string(got.pid));
        return true;
    }

    void stop() {                        // the program quits when its input closes
        { std::lock_guard l(mx); if (socket >= 0) { ::shutdown(socket, SHUT_RDWR); ::close(socket); socket = -1; } }
        quit = true;
        if (reader.joinable()) reader.join();
        quit = false;
    }

private:
    std::atomic<bool> quit{false};

    void line(const std::string& s, bool error) {
        if (!error && s == "RH ready") booted = true;
        else if (!error && s == "RH exit") exit_pressed = true;
        else if (!error && s.compare(0, 9, "RH menus ") == 0) menus = s[9] == '1';
        else if (!s.empty()) {
            if (s.find("sandbox") != std::string::npos) sandbox = true;
            if (s.find("the game is not packed in") != std::string::npos) unpacked = true;
            say("game: " + s.substr(0, 400), error ? 3 : 2);
        }
    }

    // Pictures: "RHFR", width, height, bytes, then the bytes as BGRA, top row first.
    void read_all(int pictures, int out, int err) {
        std::string text[2];
        std::vector<uint8_t> bgra(size_t(W) * H * 4), rgba(bgra.size());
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
                if (std::memcmp(head, "RHFR", 4) || h[0] != W || h[1] != H || h[2] != bgra.size()) { say("the game sent a bad picture", 0); break; }
            }
            if (have < sizeof head + bgra.size()) continue;
            have = 0;
            for (size_t i = 0; i < bgra.size(); i += 4) { rgba[i] = bgra[i + 2]; rgba[i + 1] = bgra[i + 1]; rgba[i + 2] = bgra[i]; rgba[i + 3] = 255; }
            arrived(rgba, made_at(rgba));
        }
        for (int fd : {pictures, out, err}) ::close(fd);
        alive = false;
    }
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
                const uint64_t n = host->texture_layers.laid(host->texture_layers.ctx, W, H);
                if (n == laid) continue;
                const bool known = laid && n > laid;
                laid = n;
                if (!known) continue;
                const uint32_t number = uint32_t(++draws) & 0xffffff;
                if (game.drew(number)) ++on_time;
                const double now = double(now_ns()), gap = now - last;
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
constexpr uint32_t RIM = 20;                         // as in app/glass.js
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
        std::vector<uint8_t> px(size_t(W) * H * 4, 0);
        for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
            uint8_t* p = &px[(size_t(y) * W + x) * 4]; p[3] = 255;
            if (x >= RIM && x < W - RIM && y >= RIM && y < H - RIM) std::memcpy(p, KEYS[k], 3);
        }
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
    static Glass look_near(const Frame& f, int k, const Point (&was)[4]) {
        if (f.px.size() < size_t(f.w) * f.h * 4) return {};
        Point near[4]; for (int i = 0; i < 4; ++i) near[i] = {was[i].x - f.x, was[i].y - f.y};
        const auto find = [&](auto key) { return find_edges(f.px.data(), f.w, f.h, near, key); };
        if (k < 2) return find([](const uint8_t* c) { return c[2] - (c[0] + c[1]) / 2; });
        if (k == 2) return find([](const uint8_t* c) { return (c[0] + c[2]) / 2 - c[1]; });
        return find([](const uint8_t* c) { return c[1] - (c[0] + c[2]) / 2; });
    }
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
        Frames in;
        lay(k);
        while (on) {
            // The phone isn't drawn any more: put away, or a menu of GTA's is over it. The game goes with it at once.
            if (const uint64_t n = host->texture_layers.laid(host->texture_layers.ctx, W, H); n != drawn) { drawn = n; drawn_at = Clock::now(); away = false; }
            else if (!away && ever && Clock::now() - drawn_at > milliseconds(300)) { away = true; game.send("glass gone\n"); }
            if (!in.next(3, ever ? 100 : 30)) continue;
            if (away) { last_found = Clock::now(); continue; }
            const uint64_t ns = now_ns();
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
            if (!g.ok) {
                if (++missed == 4) { in.part = false; in.asked = {}; }
                // At first each colour gets half a second. Later it was fine, so something is just in the way.
                if (Clock::now() - last_found > milliseconds(ever ? 2500 : 500)) {
                    last_found = Clock::now() - milliseconds(ever ? 1700 : 0); k = (k + 1) % COLOURS; lay(k);
                    if (++tried == COLOURS && !told) { say(t0_now() + "the phone's glass isn't found in any colour"); told = true; }
                }
                continue;
            }
            Point c[4]; for (int i = 0; i < 4; ++i) c[i] = {g.corner[i].x + in.f.x, g.corner[i].y + in.f.y};
            if (!ever || told || k != good) say(t0_now() + "found the phone's glass, colour " + std::to_string(k));
            missed = tried = 0; ++found; told = false; ever = true; good = k; last_found = Clock::now();
            if (const double dt = double(ns - before) / 1e9; before && dt < 0.2 && dt > 0.005)
                for (int i = 0; i < 4; ++i) fastest = std::max<int>(fastest, int(std::hypot(c[i].x - was[i].x, c[i].y - was[i].y) / dt));
            before = ns; std::copy(c, c + 4, was);
            char line[260]; int n = std::snprintf(line, sizeof line, "glass");
            for (const Point& p : c) n += std::snprintf(line + n, sizeof line - size_t(n), " %.2f %.2f", p.x, p.y);
            std::snprintf(line + n, sizeof line - size_t(n), " %u %u %llu\n", in.full_w, in.full_h, static_cast<unsigned long long>(ns));
            game.send(line);
            if (game.booted && !told_at) told_at = now_ms();
            const auto u = [](double t, double size) { return (t - 10) * size / (size - 20); };    // as in glass.js
            aim_at(c, u(RIM, W), u(RIM, H), u(W - RIM, W), u(H - RIM, H), in);
            in.only(c);
        }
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
            for (int t = 0; t < COLOURS && on && !known; ++t) {
                const int k = (good + t) % COLOURS;
                lay(k);
                for (const auto from = Clock::now(); on && !known && Clock::now() - from < milliseconds(400);) {
                    if (!in.next(3, 3)) continue;
                    ++frames;
                    const Glass g = look(in.f, k);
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
        return to.x >= 0 && to.y >= 0 && to.x < W && to.y < H;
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

    void take() { std::lock_guard l(mx); ours = true; ignore = raw; latch = 0; sticks_latched = false; chording = false; close_pressed = false;
        sent = {}; sent.left_x = 9;      // so the game hears of the pad at once, not with its first press
    }
    void give_back() { std::lock_guard l(mx); if (ours) { ours = false; latch = raw; sticks_latched = true; } }

    void pad(uint32_t s, bool connected, Pad* p) {
        std::lock_guard l(mx);
        if (!connected) { if (s == slot) raw = 0; return; }
        if (p->buttons && s != slot) { slot = s; ignore = latch = 0; }
        if (s != slot) { if (ours) *p = {}; return; }
        raw = p->buttons;
        if (!ours) {
            // A on Rock Hard's icon opens it. GTA doesn't get that press.
            const uint32_t pressed = raw & ~before;
            before = raw;
            if (pressed & PAD_A && grid.picked()) { grid.pick(); latch |= PAD_A; }
            latch &= raw;
            p->buttons &= ~latch;
            if (sticks_latched) {
                const auto off = [](float v) { return std::fabs(v) < 0.25f; };
                if (off(p->left_x) && off(p->left_y) && off(p->right_x) && off(p->right_y) && p->left_trigger < 0.1f && p->right_trigger < 0.1f) sticks_latched = false;
                else { const uint32_t b = p->buttons; *p = {}; p->buttons = b; }
            }
            return;
        }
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
        std::snprintf(line, sizeof line, "pad %llu %u %.3f %.3f %.3f %.3f %.3f %.3f\n", static_cast<unsigned long long>(now_ns()), now.buttons,
                      double(now.left_x), double(now.left_y), double(now.right_x), double(now.right_y), double(now.left_trigger), double(now.right_trigger));
        game.send(line);
    }

    bool key(uint8_t vk, bool down, uint16_t repeats, uint8_t mods) {   // true keeps it from GTA
        std::lock_guard l(mx);
        KeyChord bound{};
        if (host->actions_ext.get_binding(host->actions_ext.ctx, act_toggle, &bound, nullptr) && bound.vk == vk) return false;
        if (!ours) {
            if (app_down[vk]) { if (!down) app_down[vk] = false; return true; }
            if (down && !title_down[vk] && vk == 0x0D && grid.picked()) { grid.pick(); app_down[vk] = true; return true; }    // Enter, as A
            title_down[vk] = down;
            return false;
        }
        if (title_down[vk]) { if (!down) title_down[vk] = false; return down; }   // let GTA see it go up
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
    bool open = false, phone_seen = false, away = false;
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
        std::snprintf(line, sizeof line, "%s%s: %.0f script ticks, %.0f pictures, phone drawn %.0f times a second, %.0f of them with their own picture", t0().c_str(), what, ticks / s,
                      (pictures - pictures_noted) / s, (draws - draws_noted) / s, (on_time - on_time_noted) / s);
        say(line);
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
        game.send("set " + std::to_string(get(game.over ? set_over_offset : set_offset)) + " " + std::to_string(get(game.over ? set_over_fps : set_fps)) + " " + std::to_string(get(set_over_ahead)) + "\n");
    }

    void start() {
        if (game.alive && game.over != Program::over_wanted()) game.stop();     // the setting was changed
        if (!game.alive && !game.start()) return;
        open = true; phone_seen = false; away = false;
        note("before opening");
        opened_at = seen = Clock::now(); splash_at = {};
        laid = host->texture_layers.laid(host->texture_layers.ctx, W, H);
        game.open_screen();
        if (!game.over) beat.start();
        focused_at = Clock::now();
        game.exit_pressed = false;
        send_settings();
        game.send("show\n");
        controls.take();
        tile.hold(true);
    }
    void close() {
        if (!open) return;
        note("open, until now");
        open = false; after_close = 2;
        controls.give_back();
        game.send("hide\n");
        beat.stop(); track.stop();
        show_pointer(false);
        game.close_screen();
        tile.hold(false);
        closed_at = Clock::now();
    }

    void show_pointer(bool on) {
        if (controls.pointer.exchange(on) != on && host->input.set_cursor_visible) host->input.set_cursor_visible(host->input.ctx, on);
    }

    void splash(double t) {              // five frets lighting up in turn while the game loads
        screen.assign(size_t(W) * H * 4, 0);
        const uint8_t* ground = Track::KEYS[game.colour];                          // with its black rim: see Track::lay
        for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
            uint8_t* p = &screen[(size_t(y) * W + x) * 4]; p[3] = 255;
            if (x >= RIM && x < W - RIM && y >= RIM && y < H - RIM) std::memcpy(p, ground, 3);
        }
        constexpr uint8_t colour[5][3] = {{46, 232, 74}, {255, 52, 52}, {255, 210, 31}, {44, 123, 255}, {255, 138, 20}};
        for (int k = 0; k < 5; ++k) {
            const double glow = 0.3 + 0.7 * std::pow(std::max(0.0, std::cos(t * 5 - k * 0.8)), 3);
            const int cx = 96 + k * 80, cy = 512, r = 28;
            for (int y = -r; y <= r; ++y)
                for (int x = -r; x <= r; ++x)
                    if (x * x + y * y <= r * r)
                        for (int c = 0; c < 3; ++c) screen[(size_t(cy + y) * W + size_t(cx + x)) * 4 + size_t(c)] = uint8_t(colour[k][c] * glow);
        }
    }

    void tick(bool player_ready) {
        const auto now = Clock::now();
        count(now);
        if (player_ready && !grid.trouble.empty()) { toast(grid.trouble, 9000); grid.trouble.clear(); }
        const bool from_grid = grid.tick(!open), tapped = tile.opened() || from_grid, key = toggle.exchange(false);
        if (!open) {
            if ((tapped || key) && player_ready) start();
            else if (game.alive && now - closed_at > std::chrono::minutes(host->config.get_int(host->config.ctx, set_keep))) { say("quitting the game: not used for a while"); game.stop(); }
            return;
        }
        if (settings_changed.exchange(false)) send_settings();
        if (!game.alive) {
            toast(game.unpacked ? "Rock Hard's game isn't packed in. Build it with build-game.sh first." : game.sandbox && !game.booted ? "Rock Hard's sandbox isn't allowed on this system. See the mod's README." : "Rock Hard stopped. Open the app to start it again.", 8000);
            return close();
        }
        if (key || game.exit_pressed || controls.close_pressed || !player_ready) return close();

        if (game.over) {                 // over GTA only while GTA is the window in use
            const auto state = host->keyboard.window_state;
            if (!state || state(host->keyboard.ctx) & WINDOW_FOCUSED) focused_at = now;
            const bool gone = now - focused_at > milliseconds(250);
            if (gone != away) { away = gone; game.send(away ? "hide\n" : "show\n"); }
            if (away) seen = now;                    // GTA may not draw the phone meanwhile
        }
        if (!track.on) track.start();
        // Over GTA the game covers the loading picture as soon as it is told where. A moment later that can go.
        if (game.over && game.waiting && game.booted && track.told_at && Track::now_ms() - track.told_at > 350) { game.game_shows(); Track::lay(game.colour); }
        show_pointer(game.booted && game.menus && !away);

        // Closed when the phone is put away. VISE says so at once; without it, the screen is no longer drawn.
        const int phone = tile.phone_open();
        if (phone == 1) phone_seen = true;
        if (phone == 0 && phone_seen) return close();
        const uint64_t n = host->texture_layers.laid(host->texture_layers.ctx, W, H);
        if (n != laid) { laid = n; seen = now; phone_seen = true; }
        if (phone < 0 && now - seen > milliseconds(phone_seen ? 1500 : 3000)) {
            if (!phone_seen) toast("Take out your phone first, then open Rock Hard.");
            return close();
        }

        if (game.waiting && now - splash_at > milliseconds(33)) {
            splash_at = now;
            splash(std::chrono::duration<double>(now - opened_at).count());
            game.splash(screen);
        }
        if (game.refused) { say("PengVIn refused the phone picture", 0); close(); }
    }
} app;
}  // namespace

extern "C" __attribute__((visibility("default"))) bool pengvin_mod_entry(const Host* h, Callbacks* c) noexcept {
    if (!h || !c || h->abi_version != 1 || h->size < sizeof(Host) || c->size < sizeof(Callbacks)) return false;
    host = h;
    const auto changed = [](uintptr_t, uint32_t, int64_t) { settings_changed = true; };
    set_offset = h->config.register_int(h->config.ctx, u("video_offset_ms"), u("Phone's own screen: picture delay (ms)"),
        u("Raise it if notes reach the frets after you hear them."), 50, 0, 250, 5, changed, 0);
    set_fps = h->config.register_int(h->config.ctx, u("fps"), u("Phone's own screen: frame rate"), u("Lower it if GTA slows down."), 60, 20, 60, 10, changed, 0);
    set_keep = h->config.register_int(h->config.ctx, u("keep_minutes"), u("Keep ready (minutes)"),
        u("How long Rock Hard stays loaded after you close it. 0 quits at once."), 5, 0, 60, 1, changed, 0);
    set_nosandbox = h->config.register_bool(h->config.ctx, u("no_sandbox"), u("Run without browser sandbox"),
        u("Only if Rock Hard won't start on your system. Less protection if a downloaded song file is malicious."), false, [](uintptr_t, uint32_t, bool) {}, 0);
    set_over = h->config.register_bool(h->config.ctx, u("window"), u("Show over GTA"),
        u("On the phone at your monitor's speed, following it as it moves. Off: on the phone's own screen, at GTA's frame rate."), true, [](uintptr_t, uint32_t, bool) {}, 0);
    set_over_fps = h->config.register_int(h->config.ctx, u("window_fps"), u("Over GTA: frame rate"), u("The most it draws. Lower it if GTA slows down."), 165, 30, 240, 15, changed, 0);
    set_over_offset = h->config.register_int(h->config.ctx, u("window_offset_ms"), u("Over GTA: picture delay (ms)"),
        u("Raise it if notes reach the frets after you hear them."), 15, 0, 250, 5, changed, 0);
    set_over_ahead = h->config.register_int(h->config.ctx, u("glass_ahead_ms"), u("Over GTA: tracking (ms)"), u("Raise it if the picture trails the phone as it moves, lower it if it runs ahead."), 10, -40, 60, 5, changed, 0);
    set_over_screen = h->config.register_int(h->config.ctx, u("window_monitor"), u("Over GTA: monitor"), u("Not needed on KDE, where it follows GTA's window. The one GTA fills, 0 is your fastest. Changes the next time Rock Hard starts."), 0, 0, 6, 1, [](uintptr_t, uint32_t, int64_t) {}, 0);
    set_icon = h->config.register_bool(h->config.ctx, u("icon"), u("Icon on the phone"),
        u("Rock Hard among the phone's apps. VISE's way where VISE is, its own otherwise. Changes the next time GTA starts."), true, [](uintptr_t, uint32_t, bool on) { if (on) grid.again(); }, 0);
    ActionDesc a{};
    a.size = sizeof a;
    a.id = u("toggle"); a.label = u("Open or close Rock Hard"); a.description = u("With the phone out.");
    a.default_key = {0x77, 0};           // F8
    a.consume = true;
    a.callback = [](uintptr_t, uint32_t) { toggle = true; };
    act_toggle = h->actions.register_action(h->actions.ctx, &a);
    tile.look();
    if (h->config.get_bool(h->config.ctx, set_icon)) grid.start(h, [](const std::string& s) { say(s); }, [] { return tile.api.load() != 0; });

    c->tick = [](uintptr_t, uint32_t, double, bool player_ready) { app.tick(player_ready); };
    c->on_key = [](uintptr_t, uint8_t vk, bool down, uint16_t repeats, uint8_t mods) { return controls.key(vk, down, repeats, mods); };
    c->on_mouse = [](uintptr_t, uint8_t buttons, int32_t, int32_t, int32_t wheel) { return controls.mouse(buttons, wheel); };
    c->on_gamepad = [](uintptr_t, uint32_t slot, bool connected, Pad* p) -> uint32_t { if (p) controls.pad(slot, connected, p); return 0; };
    c->shutdown = [](uintptr_t) { controls.give_back(); app.show_pointer(false); beat.stop(); track.stop(); game.stop(); grid.stop(); };
    say("loaded");
    return true;
}
