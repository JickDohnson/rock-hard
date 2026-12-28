// Rock Hard as a real app on the phone's home screen, without VISE. Where VISE is, its own way is used and this one adds
// nothing (Tile in rock_hard.cpp).
//
// The way is PandaMart's (github.com/Leejangh/PandaMart, v6.6, GPL-3.0-or-later: apps/larp/src/phonegrid.rs,
// shopphonepage.rs, shop.rs, crates/larp-gpu/src/phonescreen/page.rs), which has it in part from VISE
// (github.com/letilav0/VISE, MIT, Copyright (c) 2026 letilav0). Every address, hash and measure here is from there and
// for 1.0.2.1. The phone's script fills a list of apps each time the home screen opens. At the end of that one more is
// added, with the game's own functions. The phone then treats it like any other: its cursor goes there. The game knows
// no app of that number, so A on it does nothing there, and opens Rock Hard here.
//
// The phone is only listened to, through PengVIn's native_watch, so other mods that do the same are not in the way.
// On the Windows ports win/natives.h is in its place.
#pragma once
#include "pengvin_abi.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <utility>
#include <vector>

class Grid {
    using Clock = std::chrono::steady_clock;
    static constexpr uint64_t OPEN = 0xA6F162820AC173A1, CLOSE = 0x74EC2C525D399F5C, CLEARED = 0xE8F92156D811AA3F, TEXT = 0x2383CE86E9D52467,
                              PEEK = 0x0D8086C86FDC8EFC;                                                    // PengVIn's native_catalog.rs has them all
    static constexpr uint32_t HOME = 0x5AF9E133, HOME_CLASS = 0x910D6A0F, WRAPPER_CLASS = 0x3300F2B0, ITEM_CLASS = 0x5E564F80;
    static constexpr uint32_t CHANNEL = 0xC44A10D7, FOCUS = 0x984750E7, FOCUS_LOST = 0xDA4D50F6, PRESSED = 0xB841988C, REMINDERS = 0x42AB4B87, BACK = 0x728E4B44, REMINDER_LIST = 0x2F365538;
    static constexpr uint64_t LIST = 0x28;           // of the home object's fields, which begin 8 in

    const Host* host = nullptr;
    std::function<void(const std::string&)> say;
    std::function<bool()> vise;                      // it is there: leave the list to it
    std::string mark;                                // a file that is there while an app was just added
    bool on = false;
    uintptr_t image = 0;

    std::recursive_mutex mx;                         // on Windows the ticks may come on another thread than the script's
#ifdef _WIN32
    static bool is_there(const std::string& path) { return win::there(path); }
    static void forget(const std::string& path) { win::drop(path); }
#else
    static bool is_there(const std::string& path) { return access(path.c_str(), F_OK) == 0; }
    static void forget(const std::string& path) { unlink(path.c_str()); }
#endif

    // Under the lock, but for the atomics.
    struct Screen { uint64_t object, kind; uint32_t hash; };
    std::vector<Screen> screens;                     // oldest first
    uint64_t home = 0;
    bool filling = false, reminders = false, marked = false;
    int slot = -1;
    Clock::time_point heard{}, added{};
    std::atomic<bool> chosen{false}, launch{false};

    // The icon and the name, over the stock ones.
    std::vector<uint8_t> icon, label;                // 256 x 256, and LABEL_W x LABEL_H
    static constexpr int LABEL_W = 184, LABEL_H = 64;
    Clock::time_point again_at{};                    // when to try once more
    int shown = -1;                                  // what is laid now: slot * 2 + chosen

    // PengVIn's own reader: false, never a fault. Not process_vm_readv, which reads the game's code but not its data:
    // that is mapped by the graphics driver, and the kernel refuses to copy from there.
    static bool read(uint64_t at, void* to, size_t n) { return at >= 0x10000 && !(at >> 47) && reader(at, static_cast<uint8_t*>(to), n); }
    static inline bool (*reader)(uintptr_t, uint8_t*, size_t) = nullptr;
    static uint64_t r64(uint64_t at) { uint64_t v = 0; return read(at, &v, 8) ? v : 0; }
    static uint32_t r32(uint64_t at) { uint32_t v = 0; return read(at, &v, 4) ? v : 0; }
    template <class T> static void put(uint64_t at, T v) { std::memcpy(reinterpret_cast<void*>(at), &v, sizeof v); }

    // The game's own functions, and how each begins.
    enum { NEW, STORE, FIELD_TOLD, APPEND_TOLD, LOCK, UNLOCK, FUNCTIONS };
    static constexpr uint32_t AT_LOCK_OBJECT = 0xAAD44E0;
    struct Function { uint32_t at; uint8_t length, begins[21]; };
    static constexpr Function FUNCTION[FUNCTIONS] = {
        {0x7CD470, 18, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x5C, 0x24, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD7}},
        {0x3DFDBB0, 17, {0x4C, 0x8B, 0x49, 0x20, 0x48, 0x89, 0xC8, 0x45, 0x8B, 0x51, 0x6C, 0x41, 0xF6, 0xC2, 0x1C, 0x74, 0x50}},
        {0x1517F10, 11, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x89, 0xCE, 0xE8}},
        {0x44D1310, 20, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x8D, 0x54, 0x24, 0x20, 0x48, 0xC7, 0x02, 0x00, 0x00, 0x00, 0x00, 0xE8}},
        {0x4B40, 15, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C}},
        {0x4D9DAB0, 16, {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF}}};
    template <class F> F function(int which) const { return reinterpret_cast<F>(image + FUNCTION[which].at); }

    struct List { bool ok = false; uint64_t list = 0, storage = 0, wrapper_class = 0, item_class = 0, item = 0, word = 0, icon = 0; uint32_t length = 0, count = 0, changes = 0, room = 0; int ours = -1; };
    List look() const {
        List g;
        g.list = r64(home + LIST); g.storage = g.list ? r64(g.list + 8) : 0;
        if (!g.storage) return g;
        g.length = r32(g.storage + 8); g.room = r32(g.storage + 0xC); g.count = r32(g.list + 0x10); g.changes = r32(g.list + 0x14);
        if (!g.count || g.count > g.room || g.room > 64 || g.length < g.count || g.length > 64) return g;
        for (uint32_t i = g.count; i-- > 0;) {
            const uint64_t wrapper = r64(g.storage + 0x28 + i * 8ull), wc = wrapper ? r64(wrapper) : 0, item = wrapper ? r64(wrapper + 8) : 0, ic = item ? r64(item) : 0;
            if (!wc || !ic || r32(wc + 0x18) != WRAPPER_CLASS || r32(wc + 0x6C) & 0x405C || r32(ic + 0x18) != ITEM_CLASS) continue;
            if (r32(item + 8) == APP) g.ours = int(i);
            const uint64_t picture = r64(item + 0x10);
            if (!g.ok || (!g.icon && picture)) { g.wrapper_class = wc; g.item_class = ic; g.item = item; g.word = r64(wrapper + 0x10); g.icon = picture; g.ok = true; }
        }
        return g;
    }
    void tell(int which, uint64_t field) const {     // the phone's picture hears of a change
        using One = void(__attribute__((ms_abi)) *)(uint64_t);
        function<One>(LOCK)(image + AT_LOCK_OBJECT); function<One>(which)(field); function<One>(UNLOCK)(image + AT_LOCK_OBJECT);
    }
    // Adds Rock Hard at the end of the list. Everything is read again after each allocation: the script's memory may
    // have been tidied by it.
    int add(std::string& why) {
        using New = void(__attribute__((ms_abi)) *)(uint64_t*, uint64_t);
        using Store = void(__attribute__((ms_abi)) *)(uint64_t, uint32_t, uint64_t);
        List g = look();
        if (!g.ok) { why = "the list could not be read"; return -1; }
        if (g.ours >= 0) return g.ours;
        if (g.count >= g.room || g.count >= 16) { why = "the home screen is full, " + std::to_string(g.count) + " apps"; return -1; }
        uint64_t wrapper = 0;
        function<New>(NEW)(&wrapper, g.wrapper_class);
        g = look();
        if (!wrapper || !g.ok || g.count >= g.room) { why = "no room was made"; return -1; }
        function<Store>(STORE)(g.storage, g.count, wrapper);
        put<uint32_t>(g.storage + 8, std::max(g.length, g.count + 1));
        const uint32_t count = g.count;
        uint64_t item = 0;
        function<New>(NEW)(&item, g.item_class);
        g = look();
        const uint64_t live = g.ok ? r64(g.storage + 0x28 + g.count * 8ull) : 0;
        uint8_t fields[0x20];
        if (!item || !live || g.count != count || !read(g.item + 8, fields, sizeof fields)) { why = "the new app could not be made"; return -1; }
        std::memcpy(reinterpret_cast<void*>(item + 8), fields, sizeof fields);      // a neighbour's name and picture; ours go over them
        put<uint32_t>(item + 8, APP);
        put<uint8_t>(item + 8 + 0x10, 0);                                           // no red dot
        put<uint64_t>(live + 8, item);
        put<uint64_t>(live + 0x10, g.word);
        for (const uint64_t off : {0, 8, 0x10, 4}) tell(FIELD_TOLD, item + 8 + off);
        g = look();
        const uint64_t w = g.storage ? r64(g.storage + 0x28 + count * 8ull) : 0, i = w ? r64(w + 8) : 0;
        if (!g.ok || g.count != count || !i || r32(i + 8) != APP) { why = "the list changed meanwhile"; return -1; }
        put<uint32_t>(g.storage + 8, std::max(g.length, count + 1));
        put<uint32_t>(g.list + 0x10, count + 1);
        put<uint32_t>(g.list + 0x14, g.changes + 1);
        tell(APPEND_TOLD, home + LIST);
        return int(count);
    }

    static bool is_home(uint64_t object) { const uint64_t c = r64(object); return c && r32(c + 0x18) == HOME_CLASS; }
    // The first few steps of each kind, in the log: where it stops, if it does.
    std::vector<std::pair<std::string, int>> traced;
    void trace(const std::string& what) {
        for (auto& t : traced) if (t.first == what) { if (++t.second <= 2) say("phone: " + what); return; }
        if (traced.size() < 24) { traced.push_back({what, 1}); say("phone: " + what); }
    }
    // A list is emptied. The script may do that before it announces the home screen the list is on, so the list itself
    // says whose it is.
    void cleared(uint64_t field) {
        const bool known = home && field == home + LIST;
        if (!known && !is_home(field - LIST - 8)) return;
        trace(known ? "its app list is being filled" : "its app list is being filled, before the home screen is announced");
        home = field - LIST;
        slot = -1; filling = true; chosen = false;
    }
    void opened(uint32_t hash, uint64_t object) {
        if (Clock::now() - heard > std::chrono::seconds(3)) screens.clear();          // the phone was away: nothing is left open
        screens.push_back({object, r64(object), hash});
        if (screens.size() > 32) screens.erase(screens.begin());
        if (hash != HOME) return;
        if (is_home(object)) home = object + 8;
        else { char t[120]; std::snprintf(t, sizeof t, "the home screen isn't as known: object %llx, class %llx, kind %08x", static_cast<unsigned long long>(object), static_cast<unsigned long long>(r64(object)), r32(r64(object) + 0x18)); trace(t); }
        reminders = false;
    }
    void closed(uint64_t object) {
        // It may come with another object of the same kind: then the newest of that kind it is. But a new home screen opens
        // before the old one closes, so those go by the object itself.
        const uint64_t kind = r64(object);
        for (size_t i = screens.size(); i-- > 0;) {
            const Screen& s = screens[i];
            if (s.hash == HOME ? s.object != object : s.kind != kind) continue;
            screens.erase(screens.begin() + long(i));
            break;
        }
        if (home == object + 8) { home = 0; slot = -1; filling = false; chosen = false; }
    }
    void text(const uint64_t* args, uint32_t n) {
        if (!filling) return;
        bool end = false;
        for (uint32_t i = 0; i < n && i < 3; ++i) end |= uint32_t(args[i]) == 0xA7853678 || uint32_t(args[i]) == 0xCC808DDD || uint32_t(args[i]) == 0xB779D600;
        if (!end) { char t[80]; std::snprintf(t, sizeof t, "a text while it is filled: %08x %08x %08x", n > 0 ? uint32_t(args[0]) : 0, n > 1 ? uint32_t(args[1]) : 0, n > 2 ? uint32_t(args[2]) : 0); trace(t); return; }
        filling = false;
        if (vise()) return trace("filled, and left to VISE");
        if (!home) return;
        if (!marked && !mark.empty()) { if (FILE* f = std::fopen(mark.c_str(), "w")) { std::fclose(f); marked = true; } }
        added = Clock::now();
        std::string why;
        const int got = add(why);
        if (got != slot || got < 0) say(got < 0 ? "the icon is not on the phone: " + why : "the icon is on the phone, place " + std::to_string(got + 1));
        slot = got < 16 ? got : -1;
    }
    void message(const uint64_t* args, uint32_t n, const uint64_t* results) {
        if (n < 1 || uint32_t(args[0]) != CHANNEL) return;
        heard = Clock::now();
        uint32_t m[4];                               // what, where, which app, which list. Of a button: what, which button
        if (n < 2 || !results || !(results[0] & 0xFF) || !read(args[1], m, sizeof m)) return;
        if (m[0] == PRESSED && (m[1] == REMINDERS || m[2] == REMINDERS)) reminders = true;
        else if (m[0] == PRESSED && (m[1] == BACK || m[2] == BACK)) reminders = false;
        else if (m[0] == FOCUS) { reminders = m[3] == REMINDER_LIST; chosen = !reminders && slot >= 0 && m[2] == APP && int(m[1]) == slot; }
        else if (m[0] == FOCUS_LOST ? m[2] == APP : m[0] == 0) chosen = false;       // VISE blanks the messages of its own
        if (m[0] == PRESSED && m[2] == APP && at_home()) launch = true;
    }

    // What a call was given is taken before the game handles it: the answer may be put in the same place.
    static constexpr uint32_t KEPT = 4;
    struct Call { uint64_t hash = 0, args[KEPT]{}; uint32_t n = 0; } call;
    static bool before(uintptr_t self, uint64_t hash, const uint64_t* args, uint32_t n, uint64_t*) {
        Grid& g = *reinterpret_cast<Grid*>(self);
        std::lock_guard l(g.mx);
        g.call.hash = args ? hash : 0; g.call.n = args ? std::min(n, KEPT) : 0;
        for (uint32_t i = 0; i < g.call.n; ++i) g.call.args[i] = args[i];
        if (hash == CLOSE && g.call.n >= 1) g.closed(g.call.args[0]);              // while it is still there
        return false;                                // the game goes on as ever
    }
    static void after(uintptr_t self, uint64_t hash, const uint64_t*, uint32_t, const uint64_t* results) {
        Grid& g = *reinterpret_cast<Grid*>(self);
        std::lock_guard l(g.mx);
        const Call c = g.call;
        if (c.hash != hash || !c.n) return;
        g.call.hash = 0;
        if (hash == PEEK) g.message(c.args, c.n, results);
        else if (hash == TEXT) g.text(c.args, c.n);
        else if (hash == OPEN && c.n >= 2) g.opened(uint32_t(c.args[0]), c.args[1]);
        else if (hash == CLEARED) g.cleared(c.args[0]);
    }

    // The home screen is in front: the last screen opened, and the phone still asks for messages.
    bool at_home() const { return !screens.empty() && screens.back().hash == HOME && Clock::now() - heard < std::chrono::milliseconds(500); }

    void lay(int what) {
        shown = what;
        if (what < 0) { host->texture_layers.clear(host->texture_layers.ctx, 512, 1024); return; }
        const int place = what / 2; const bool name = what & 1;
        // Measured on flattened screenshots: the game's icons are 38 x 42.3 there, which is round on the phone. One more
        // all round, or the edge of the tile below shows. Jason's phone and Lucia's have the same rows.
        constexpr double X[4] = {98.5, 203.2, 307.9, 412.5}, Y[4] = {372.5, 490, 607.5, 725.3}, rx = 39, ry = 43.5;
        const double cx = X[place % 4], cy = Y[std::min(place / 4, 3)];
        std::vector<uint8_t> px(512 * 1024 * 4, 0);
        std::vector<std::array<uint32_t, 4>> parts;  // a box for each line of a round thing: the wallpaper stays around it
        for (int y = int(cy - ry); y <= int(cy + ry); ++y) {
            const double v = (y + 0.5 - cy) / ry; if (v * v >= 1) continue;
            const double half = rx * std::sqrt(1 - v * v); const int a = int(std::lround(cx - half)), b = int(std::lround(cx + half));
            if (b <= a) continue;
            for (int x = a; x < b; ++x) {            // each pixel is the mean of what it covers in the larger picture
                int sum[3]{};
                for (int k = 0; k < 16; ++k) {
                    const double uu = (((x + (k % 4 + 0.5) / 4) - cx) / rx * 0.97 + 1) * 128, vv = (((y + (k / 4 + 0.5) / 4) - cy) / ry * 0.97 + 1) * 128;
                    const uint8_t* c = &icon[(size_t(std::clamp(int(vv), 0, 255)) * 256 + size_t(std::clamp(int(uu), 0, 255))) * 4];
                    for (int i = 0; i < 3; ++i) sum[i] += c[i];
                }
                uint8_t* to = &px[(size_t(y) * 512 + size_t(x)) * 4];
                for (int i = 0; i < 3; ++i) to[i] = uint8_t(sum[i] / 16);
                to[3] = 255;
            }
            parts.push_back({uint32_t(a), uint32_t(y), uint32_t(b), uint32_t(y + 1)});
        }
        if (name) for (int y = 0; y < LABEL_H; ++y) {
            int a = -1, b = -1; const int left = 256 - LABEL_W / 2, top = 886 - LABEL_H / 2;
            for (int x = 0; x < LABEL_W; ++x) { const uint8_t* c = &label[size_t(y * LABEL_W + x) * 4]; if (c[3] < 128) continue; if (a < 0) a = x; b = x + 1; uint8_t* to = &px[(size_t(top + y) * 512 + size_t(left + x)) * 4]; std::memcpy(to, c, 3); to[3] = 255; }
            if (b > a) parts.push_back({uint32_t(left + a), uint32_t(top + y), uint32_t(left + b), uint32_t(top + y + 1)});
        }
        TextureLayer t{sizeof t, 512, 1024, uint32_t(parts.size()), px.data(), px.size(), reinterpret_cast<const uint32_t(*)[4]>(parts.data())};
        if (!host->texture_layers.set(host->texture_layers.ctx, &t)) { shown = -1; again_at = Clock::now() + std::chrono::milliseconds(50); }    // the phone may not have been drawn yet
    }
    static bool load(const std::string& path, std::vector<uint8_t>& to, size_t n) {
        to.resize(n); FILE* f = std::fopen(path.c_str(), "rb"); const bool ok = f && std::fread(to.data(), 1, n, f) == n; if (f) std::fclose(f); return ok;
    }

public:
    static constexpr uint32_t APP = 0x524B4844;      // "RKHD": no app of the game's or PandaMart's ("SHOP") has it

    void start(const Host* h, std::function<void(const std::string&)> log, std::function<bool()> vise_there) {
        host = h; say = std::move(log); vise = std::move(vise_there); image = h->title_base; reader = h->memory.read;
        if (!reader) return;
        const auto path = [](Utf8 s, const char* name) { return std::string(reinterpret_cast<const char*>(s.data), s.len) + name; };
        if (!load(path(h->mod_dir, "/icon.rgba"), icon, 256 * 256 * 4) || !load(path(h->mod_dir, "/label.rgba"), label, size_t(LABEL_W * LABEL_H) * 4)) return say("no icon on the phone: its pictures are missing");
        mark = path(h->data_dir, "/adding-the-icon");
        // Still there from the last time: GTA ended within seconds of an app being added.
        if (is_there(mark)) { trouble = "Rock Hard's phone icon is off: the title closed right after it was added last time. Page Up still works. To try again, turn Icon on the phone off and on."; return say("no icon on the phone: GTA ended right after it was added the last time"); }
        for (const Function& f : FUNCTION) { uint8_t b[21]{}; if (!image || !read(image + f.at, b, f.length) || std::memcmp(b, f.begins, f.length)) return say("no icon on the phone: this isn't the game version it is made for"); }
        if (!h->native_watch.watch) return;
        for (const uint64_t hash : {OPEN, CLOSE, CLEARED, TEXT, PEEK}) {
            const NativeWatch w{sizeof w, hash, before, after, reinterpret_cast<uintptr_t>(this)};
            if (!h->native_watch.watch(h->native_watch.ctx, &w)) return say("no icon on the phone: the phone's calls can't be heard here");
        }
        on = true;
        say("the phone's home screen is followed");
    }
    std::string trouble;                             // for the player, once they are in the game
    void again() { if (!mark.empty()) forget(mark); }      // the setting was turned on again
    // Script thread, every tick. free: the phone's screen isn't in use by Rock Hard. True when it was picked on the phone.
    bool tick(bool free) {
        if (!on) return false;
        bool here; int what;
        {
            std::lock_guard l(mx);
            if (marked && Clock::now() - added > std::chrono::seconds(6)) { marked = false; forget(mark); }
            here = free && slot >= 0 && !reminders && at_home() && !vise();
            what = here ? slot * 2 + chosen : -1;
        }
        if (!free) shown = -1;                       // its own pictures are there now, and it clears them
        else if (what != shown && (what < 0 || Clock::now() >= again_at)) lay(what);
        return launch.exchange(false) && here;
    }
    // Input thread: would A open Rock Hard now?
    bool picked() const { return on && chosen; }
    void pick() { launch = true; }
    void stop() { std::lock_guard l(mx); if (marked) { marked = false; forget(mark); } }            // GTA ends as it should
};
