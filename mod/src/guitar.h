// Guitars with a modkit (Santroller and the like), read from Linux itself while Rock Hard is open. SPDX-License-Identifier: GPL-3.0-or-later
//
// Such a guitar is a plain gamepad to Linux, with the usual codes for its buttons, but has no stick clicks. PengVIn takes a
// pad like that for one that numbers its buttons without gaps: blue comes as Y, yellow as LB, orange as View, and Select and
// Start not at all. So the frets had to be bound by hand, and star power and pause could not be. Everything else, guitars
// for the Xbox 360 too, is right as PengVIn has it, and is left to it.
//
// PengVIn hears the guitar as well. Which of its pads that is shows by what that pad says: is_it.
#pragma once
#include "pengvin_abi.h"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <linux/input.h>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>
#include <utility>
#include <vector>

class Guitar {
    using Clock = std::chrono::steady_clock;
    static constexpr uint32_t MENU = 1, VIEW = 2, A = 4, B = 8, X = 16, Y = 32, UP = 64, DOWN = 128, LEFT = 256, RIGHT = 512, LB = 1024, RB = 2048, LS = 4096, RS = 8192;
    static constexpr int AXES[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_HAT0X, ABS_HAT0Y};
    struct Axis { int value = 0, min = 0, max = 0; bool there = false, moved = false; };
    struct Was { Clock::time_point until; uint32_t theirs, right; };       // what PengVIn makes of it, by its table or by the right one

    int fd = -1;
    std::string at;                                  // its event file
    bool down[KEY_CNT]{}, dropped = false;
    Axis axis[6];
    std::deque<Was> lately;
    int slot = -1, wrong = 0;                        // PengVIn's number for it, once known

    static bool bit(const std::vector<uint64_t>& w, int n) { return size_t(n / 64) < w.size() && w[size_t(n / 64)] >> (n % 64) & 1; }
    // The guitar's event file, or nothing: from the list of input devices. The one connected last, if there are more.
    static std::string look() {
        FILE* f = std::fopen("/proc/bus/input/devices", "r");
        if (!f) return "";
        std::string found, handler, name; bool kit = false, codes = false;
        char line[1024];
        while (true) {
            const bool more = std::fgets(line, sizeof line, f);
            const std::string l = more ? line : "\n";
            if (l == "\n") {
                for (char& c : name) c = char(std::tolower(uint8_t(c)));
                if ((kit || name.find("guitar") != std::string::npos) && codes && !handler.empty()) found = "/dev/input/" + handler;
                handler = name = ""; kit = codes = false;
                if (!more) break;
            } else if (l.rfind("I:", 0) == 0) kit = l.find("Vendor=1209 Product=2882") != std::string::npos;       // Santroller
            else if (l.rfind("N:", 0) == 0) name = l;
            else if (l.rfind("H:", 0) == 0) { if (const size_t e = l.find("event"); e != std::string::npos) handler = l.substr(e, l.find_first_of(" \n", e) - e); }
            else if (l.rfind("B: KEY=", 0) == 0) {   // the highest first, 64 bits each
                std::vector<uint64_t> w; char* p = line + 7;
                for (char* end; ; p = end) { const uint64_t v = std::strtoull(p, &end, 16); if (end == p) break; w.insert(w.begin(), v); }
                codes = bit(w, BTN_SOUTH) && bit(w, BTN_C) && !bit(w, BTN_THUMBL);       // when PengVIn reads it wrong
            }
        }
        std::fclose(f);
        return found;
    }
    void ask() {                                     // how it is now
        uint8_t keys[KEY_CNT / 8 + 1]{};
        if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0) for (int k = 0; k < KEY_CNT; ++k) down[k] = keys[k / 8] >> (k % 8) & 1;
        for (int i = 0; i < 6; ++i) { input_absinfo a{}; if (ioctl(fd, EVIOCGABS(AXES[i]), &a) >= 0 && a.maximum > a.minimum) { axis[i].there = true; axis[i].value = a.value; axis[i].min = a.minimum; axis[i].max = a.maximum; } }
    }
    uint32_t hat() const { const int x = axis[4].value, y = axis[5].value; return (y < 0 ? UP : y > 0 ? DOWN : 0) | (x < 0 ? LEFT : x > 0 ? RIGHT : 0) | (down[BTN_DPAD_UP] ? UP : 0) | (down[BTN_DPAD_DOWN] ? DOWN : 0) | (down[BTN_DPAD_LEFT] ? LEFT : 0) | (down[BTN_DPAD_RIGHT] ? RIGHT : 0); }
    uint32_t right() const {
        constexpr std::pair<int, uint32_t> T[] = {{BTN_SOUTH, A}, {BTN_EAST, B}, {BTN_NORTH, X}, {BTN_WEST, Y}, {BTN_TL, LB}, {BTN_TR, RB}, {BTN_SELECT, VIEW}, {BTN_START, MENU}};
        uint32_t b = hat(); for (const auto& [k, v] : T) if (down[k]) b |= v; return b;
    }
    uint32_t theirs() const {                        // pengvin-linux/src/input/evdev.rs, "gapless"
        constexpr std::pair<int, uint32_t> T[] = {{BTN_SOUTH, A}, {BTN_EAST, B}, {BTN_C, X}, {BTN_NORTH, Y}, {BTN_WEST, LB}, {BTN_Z, RB}, {BTN_TL, VIEW}, {BTN_TR, MENU}, {BTN_TL2, LS}, {BTN_TR2, RS}};
        uint32_t b = hat(); for (const auto& [k, v] : T) if (down[k]) b |= v; return b;
    }
    // An axis stands at 0 until the guitar tells of it for the first time. That isn't a stick held over.
    float place(int i) const { const Axis& a = axis[i]; return !a.there || (!a.moved && a.value == a.min) ? 0 : float(2.0 * (a.value - a.min) / (a.max - a.min) - 1); }
    Pad state() {
        const auto now = Clock::now();
        if (!lately.empty()) lately.back().until = now;
        lately.push_back({Clock::time_point::max(), theirs(), right()});
        while (lately.size() > 1 && now - lately.front().until > std::chrono::milliseconds(300)) lately.pop_front();
        return held();
    }

public:
    static constexpr uint32_t SLOT = 1000;           // its own among PengVIn's pads
    int file() const { return fd; }
    int pengvins() const { return slot; }
    uint32_t pengvins_buttons() const { return theirs(); }
    Pad held() const { return {right(), 0, 0, place(0), -place(1), place(2), -place(3)}; }        // as it is now

    // Looks for one, if there is none yet. True when it is new.
    bool find() {
        if (fd >= 0) return false;
        const std::string path = look();
        if (path.empty() || (fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) return false;
        const bool other = path != at;
        at = path; std::memset(down, 0, sizeof down); for (Axis& a : axis) a = {}; dropped = false; lately.clear();
        if (other) { slot = -1; wrong = 0; }
        ask(); state();
        return true;
    }
    void leave() { if (fd >= 0) close(fd); fd = -1; }
    // What it did since the last time, one state for each of its reports.
    void read(std::vector<Pad>& to) {
        input_event e[64];
        while (fd >= 0) {
            const ssize_t n = ::read(fd, e, sizeof e);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) return;
            if (n <= 0) { leave(); at.clear(); slot = -1; to.push_back(Pad{}); return; }      // pulled out: nothing is held any more
            for (size_t i = 0; i < size_t(n) / sizeof *e; ++i) {
                if (e[i].type == EV_SYN && e[i].code == SYN_DROPPED) dropped = true;
                else if (e[i].type == EV_SYN && e[i].code == SYN_REPORT) { if (dropped) { dropped = false; ask(); } to.push_back(state()); }
                else if (dropped) continue;
                else if (e[i].type == EV_KEY && e[i].code < KEY_CNT) down[e[i].code] = e[i].value != 0;
                else if (e[i].type == EV_ABS) for (int k = 0; k < 6; ++k) if (AXES[k] == e[i].code) { axis[k].value = e[i].value; axis[k].moved = true; }
            }
        }
    }
    // Is this pad of PengVIn's the guitar? Read what is new first: Linux told both at the same time.
    bool is_it(uint32_t s, uint32_t buttons) {
        if (fd < 0) return false;
        const auto now = Clock::now();
        bool same = false;
        for (const Was& w : lately) same |= (w.theirs == buttons || w.right == buttons) && (w.until == Clock::time_point::max() || now - w.until < std::chrono::milliseconds(300));
        if (int(s) == slot) {                        // held to it, unless it says something else again and again
            if (same) wrong = 0; else if (++wrong > 20) { slot = -1; wrong = 0; return false; }
            return true;
        }
        if (!same || !buttons) return false;
        slot = int(s); wrong = 0;
        return true;
    }
};
