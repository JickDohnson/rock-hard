// Rock Hard in the in-game console's own menu, in the place of one of its three games.
//
// The menu is part of the console's picture (console.h), so nothing of GTA's is changed: Rock Hard's tile is laid over that
// game's, and its page over the game's while it is the chosen one. The card itself looks at the picture for that, in the same
// frame (`when`): the white line over "Games" says the menu is there, the white bar under a tile that it is chosen. The
// same bar is read back for the A button, which then opens Rock Hard, and GTA doesn't get it.
// The bar at the top and "Single Player" are the same white over every game's page, so they are lifted from GTA's own picture
// as it runs: what is white on all the pages seen is theirs. Until then our own drawing stands in.
// Measured on the menu's picture, 2048 x 2048, in the game 2026-12-23.
#pragma once
#include "pengvin_abi.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

class ConsoleMenu {
public:
    // folder: with the pictures. own: where to keep what was lifted from the menu.
    void start(const Host* h, const std::string& folder, const std::string& own, std::function<void(const std::string&)> log) {
        host = h; say = std::move(log); keep = own + "/console-marks";
        if (!h->screens.watch || !h->screens.paint) return;
        if (!load(folder + "/console-page.bgr", art, size_t(PAGE_W) * PAGE_H * 3) || !load(folder + "/console-tile.rgba", tile, size_t(TILE_W) * TILE_H * 4)
            || !load(folder + "/console-marks.a8", drawn, size_t(PAGE_W) * PAGE_H)) return say("not in the console's menu: its pictures are missing");
        // Before the ones Rock Hard itself is laid with: what is laid later is on top.
        const ScreenWatcher quiet{sizeof quiet, S, S, 0, 0, 0, 0, 0, nullptr};
        on_tile = h->screens.watch(h->screens.ctx, &quiet, 0); on_page = h->screens.watch(h->screens.ctx, &quiet, 0); on_foot = h->screens.watch(h->screens.ctx, &quiet, 0);
        const auto self = reinterpret_cast<uintptr_t>(this);
        const ScreenWatcher bar{sizeof bar, S, S, 0, BAR_Y, S, 1, 0, [](uintptr_t u, uint64_t, const uint8_t* px, size_t n) { reinterpret_cast<ConsoleMenu*>(u)->bars(px, n); }};
        const ScreenWatcher tab{sizeof tab, S, S, TAB_X, TAB_Y, TAB_W, 1, 50, [](uintptr_t u, uint64_t, const uint8_t* px, size_t n) { reinterpret_cast<ConsoleMenu*>(u)->tabs(px, n); }};
        watches[0] = h->screens.watch(h->screens.ctx, &bar, self); watches[1] = h->screens.watch(h->screens.ctx, &tab, self);
        ready = on_tile && on_page && on_foot && watches[0] && watches[1];
        if (!ready) { stop(); return say("not in the console's menu: PengVIn has no room for more pictures"); }
        make_foot();
        if (load(keep, lifted, LIFTED + 1)) { kept = lifted.back() & 7; lifted.pop_back(); } else lifted.clear();
        saved = kept;
        if (kept != 7) {
            const ScreenWatcher all{sizeof all, S, S, 0, 0, S, LIFT_H, 200, [](uintptr_t u, uint64_t, const uint8_t* px, size_t n) { reinterpret_cast<ConsoleMenu*>(u)->picture(px, n); }};
            watches[2] = h->screens.watch(h->screens.ctx, &all, self);
        }
    }
    void stop() {
        for (uint64_t* w : {&watches[0], &watches[1], &watches[2], &on_tile, &on_page, &on_foot}) { if (*w) host->screens.unwatch(host->screens.ctx, *w); *w = 0; }
        ready = false; laid = -1;
    }
    // Script thread, every tick. place: 0 to 2, or -1 for not at all. free: Rock Hard isn't open. True when it was picked.
    bool tick(int place, bool free) {
        if (!ready) return false;
        if (kept != saved && kept & (kept - 1)) save();
        if (kept == 7 && watches[2]) { host->screens.unwatch(host->screens.ctx, watches[2]); watches[2] = 0; }
        if (fresh.exchange(false)) { made_for = -1; laid = -2; }                       // more was lifted: the page anew
        decide();
        wanted = free ? place : -1;
        if (wanted != laid && (wanted < 0 || tab_at)) lay(wanted);     // not before the menu was seen: it is a large picture
        const int now = chosen();
        if (now != told) { told = now; if (now >= 0 && notes++ < 40) say("the console's menu: game " + std::to_string(now + 1) + " is chosen" + (now == place ? ", Rock Hard" : "")); }
        return launch.exchange(false) && free && place >= 0;
    }
    // Input thread. The menu's picture is known only some frames later. So a press right after a move waits until the picture
    // can show where the move went, and then opens Rock Hard or goes to GTA after all.
    bool showing() const { return ready && wanted >= 0 && chosen() >= 0; }
    bool waiting() const { return asked_at != 0; }
    void moved() { moved_at = ms(); }
    bool press(bool by_pad) {                        // A, or Enter. True: it is GTA's
        if (waiting()) return false;
        if (ms() - moved_at > SETTLED) { if (chosen() != wanted) return true; launch = true; return false; }
        pad_asked = by_pad; asked_at = ms();
        return false;
    }
    bool gives_pad() const { return ms() < give_until; }            // A is pressed for the player now

private:
    using Clock = std::chrono::steady_clock;
    static constexpr uint32_t S = 2048, STEP = 667;                                                 // from one game to the next
    static constexpr uint32_t FRAME_X = 28, FRAME_W = 658, FRAME_Y = 1591, BAR_Y = 2044;             // white around the chosen one, and under it
    static constexpr uint32_t TAB_X = 104, TAB_W = 124, TAB_Y = 3;                                   // white over "Games"
    static constexpr uint32_t TILE_X = 33, TILE_Y = 1599, TILE_W = 648, TILE_H = 396;                // a game's picture
    static constexpr uint32_t FACE_X = 1978, FACE_Y = 118, FACE_R = 39, FACE_RY = 69;                // the round face at the right of the bar
    static constexpr uint32_t PAGE_W = 1280, PAGE_H = 990, PAGE_TALL = 1584;                         // ours; how far down it goes
    static constexpr uint32_t SIDE = 6, FOOT_W = TILE_W + SIDE * 2;                                  // the reflection spreads a little to the sides
    static constexpr uint32_t FOOT_Y = TILE_Y + TILE_H, FOOT_H = S - FOOT_Y, LINE_Y = 2041;           // under a game: its reflection, and the bar
    static constexpr uint32_t LIFT_H = 1480;                                                         // as far down as there is something to lift
    static constexpr size_t LIFTED = size_t(S) * LIFT_H + size_t(FACE_R) * 2 * FACE_RY * 2 * 3;
    static constexpr int WHITE = 185;
    static constexpr int64_t SETTLED = 300;          // ms from a move until the picture surely shows it

    const Host* host = nullptr;
    std::function<void(const std::string&)> say;
    std::vector<uint8_t> art, tile, drawn, px;       // px: the page as it is laid
    std::vector<uint8_t> foot, foot_chosen;          // the tile with its reflection; the reflection with the frame's edge and the bar
    std::vector<uint8_t> lifted; std::mutex lift_mx; // the least white seen, S x LIFT_H, then the face as RGB
    std::atomic<bool> fresh{false}, pad_asked{false};
    std::atomic<int64_t> moved_at{0}, asked_at{0}, give_until{0}; int64_t key_up = 0;
    int made_for = -1;
    uint64_t on_tile = 0, on_page = 0, on_foot = 0, watches[3]{};
    bool ready = false;
    int laid = -1, told = -1, notes = 0, saved = 0;
    std::atomic<int> wanted{-1}, choice{-1}, kept{0};
    std::atomic<int64_t> bar_at{0}, tab_at{0}, since{0};
    std::atomic<bool> launch{false};
    std::string keep;

    static int64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
    static bool white(const uint8_t* p) { return std::min({p[0], p[1], p[2]}) >= WHITE; }
    static bool load(const std::string& path, std::vector<uint8_t>& to, size_t n) {
        to.resize(n); FILE* f = std::fopen(path.c_str(), "rb"); const bool ok = f && std::fread(to.data(), 1, n, f) == n; if (f) std::fclose(f); return ok;
    }
    int chosen() const { const int64_t now = ms(); return now - bar_at < 400 && now - tab_at < 400 ? choice.load() : -1; }

    // PengVIn's thread for reads: the row with the bar, and the line over "Games".
    void bars(const uint8_t* px, size_t n) {
        if (!px || n < S * 4) return;
        int found = -1;
        for (int k = 0; k < 3; ++k) {
            const uint32_t x = FRAME_X + uint32_t(k) * STEP; uint32_t in = 0, all = 0;
            for (uint32_t i = x + 12; i < x + FRAME_W - 12; i += 6) { ++all; in += white(px + i * 4); }
            if (in * 100 < all * 92) continue;
            if (found >= 0) return;                  // a white picture, not the menu
            found = k;
        }
        if (found < 0) return;                       // on its way from one to the next: chosen() runs out if it stays so
        if (choice.exchange(found) != found) since = ms();
        bar_at = ms();
    }
    void tabs(const uint8_t* px, size_t n) {
        if (!px || n < TAB_W * 4) return;
        uint32_t in = 0; for (uint32_t i = 0; i < TAB_W; ++i) in += white(px + i * 4);
        if (in * 100 >= TAB_W * 92) tab_at = ms();
    }
    // Where something is to be lifted, on 1600 x 900. The first is a soft light, white over black on every page.
    struct Part { float x0, y0, x1, y1, dark; };     // dark: what is still the page behind it
    static constexpr Part PARTS[] = {{77, 0, 182, 56, 0}, {22, 34, 58, 70, 40}, {90, 34, 170, 70, 40}, {202, 34, 280, 70, 40}, {312, 34, 432, 74, 60}, {464, 34, 550, 70, 60},
        {1174, 34, 1204, 70, 85}, {1240, 34, 1274, 70, 85}, {1308, 34, 1342, 70, 85}, {1376, 34, 1411, 70, 85}, {1444, 34, 1479, 70, 85}, {24, 598, 196, 634, 18}};
    // How white the bar and "Single Player" are there, 0 to 1. x, y: of S x S.
    float mark(uint32_t x, uint32_t y) const {
        const float u = (float(x) + 0.5f) * 1600 / S, v = (float(y) + 0.5f) * 900 / S; float a = 0;
        for (size_t i = 0; i < std::size(PARTS); ++i) { const Part& p = PARTS[i];
            if (u < p.x0 || u >= p.x1 || v < p.y0 || v >= p.y1 || y >= LIFT_H) continue;
            const float w = lifted[size_t(y) * S + x]; a = std::max(a, std::clamp((w - p.dark) / (245 - p.dark), 0.f, 1.f)); }
        return a;
    }
    // PengVIn's thread for reads: a page of the menu, down to LIFT_H.
    void picture(const uint8_t* p, size_t n) {
        const int k = chosen();
        if (!p || n < size_t(S) * LIFT_H * 4 || k < 0 || kept & 1 << k || ms() - since < 300) return;     // the bar is there in full while a page fades in
        std::lock_guard l(lift_mx);
        const bool first = lifted.empty(); if (first) lifted.assign(LIFTED, 255);
        for (size_t i = 0; i < size_t(S) * LIFT_H; ++i) lifted[i] = std::min(lifted[i], std::min({p[i * 4], p[i * 4 + 1], p[i * 4 + 2]}));
        uint8_t* face = &lifted[size_t(S) * LIFT_H];
        for (uint32_t y = 0; y < FACE_RY * 2; ++y) for (uint32_t x = 0; x < FACE_R * 2; ++x) for (int c = 0; c < 3; ++c) *face++ = p[(size_t(FACE_Y - FACE_RY + y) * S + FACE_X - FACE_R + x) * 4 + size_t(c)];
        kept |= 1 << k;
        if (!first) fresh = true;                    // two pages have little but the bar in common
    }
    void save() {
        std::lock_guard l(lift_mx);
        saved = kept;
        if (FILE* f = std::fopen(keep.c_str(), "wb")) { const bool ok = std::fwrite(lifted.data(), 1, lifted.size(), f) == lifted.size() && std::fputc(saved, f) != EOF; if (std::fclose(f) || !ok) std::remove(keep.c_str()); }
        say(saved == 7 ? "the console's menu: its bar is known now, from all three pages" : "the console's menu: its bar is known now");
    }
    // Script thread. What a press that waited comes to.
    void decide() {
        const int64_t now = ms();
        if (key_up && now >= key_up) { host->input_ext.inject_key(host->input_ext.ctx, 0x0D, false); key_up = 0; }
        if (!waiting() || (now - moved_at <= SETTLED && now - asked_at < 800)) return;
        asked_at = 0;
        const int at = chosen();
        if (at >= 0 && at == wanted) { launch = true; return; }
        if (at < 0) return;                          // the menu is gone
        if (pad_asked) give_until = now + 120;
        else if (host->input_ext.inject_key && host->input_ext.inject_key(host->input_ext.ctx, 0x0D, true)) key_up = now + 90;
    }

    // Under the games is a floor that mirrors them, softly and darker. How much, by the console's own.
    void make_foot() {
        constexpr float DARK[] = {.55f, .55f, .60f, .66f, .71f, .75f, .77f, .78f, .78f, .77f, .765f, .755f, .75f, .74f, .735f, .725f, .72f, .71f, .70f, .69f, .68f, .665f, .655f, .645f, .635f, .63f, .62f};
        const uint32_t h = TILE_H + FOOT_H;
        foot.assign(size_t(FOOT_W) * h * 4, 0);
        for (uint32_t y = 0; y < TILE_H; ++y) std::memcpy(&foot[(size_t(y) * FOOT_W + SIDE) * 4], &tile[size_t(y) * TILE_W * 4], TILE_W * 4);
        for (uint32_t y = 0; y < FOOT_H; ++y) for (uint32_t wide = 0; wide < FOOT_W; ++wide) {
            const int x = int(wide) - int(SIDE);
            float sum[3]{}, all = 0; const int reach = 5 + int(y) / 8;                  // blurred the more, the further
            for (int b = -2; b <= 2; ++b) for (int a = -3; a <= 3; ++a) {
                const int sx = std::clamp(x + a * reach / 3, 0, int(TILE_W) - 1), sy = std::clamp(int(TILE_H) - 3 - int(y) + b * reach / 2, 0, int(TILE_H) - 3);
                const float w = float((4 - std::abs(a)) * (3 - std::abs(b))); const uint8_t* q = &tile[(size_t(sy) * TILE_W + size_t(sx)) * 4]; for (int c = 0; c < 3; ++c) sum[c] += q[c] * w; all += w;
            }
            uint8_t* o = &foot[(size_t(TILE_H + y) * FOOT_W + wide) * 4]; const float k = DARK[std::min<size_t>(y / 2, std::size(DARK) - 1)];
            const int out = std::max(-x, x - int(TILE_W) + 1); const float there = std::clamp((3.f - float(out)) / 5, 0.f, 1.f);     // softer to the sides, on a dark floor
            for (int c = 0; c < 3; ++c) o[c] = uint8_t(sum[c] / all * k * there + 11 * (1 - there));
            o[3] = wide < 1 || wide + 1 >= FOOT_W ? 128 : 255;
        }
        // Chosen: the lower edge of its white frame and the bar lie over that, and the bar shines on the floor.
        foot_chosen.assign(size_t(FRAME_W) * FOOT_H * 4, 0);
        const auto edge = [](float x, float y) {     // how far inside the frame's outer line, in the TV's proportions
            constexpr float R = 10, W = float(FRAME_W) / 2, H = 417 * 0.5625f / 2; const float qx = std::fabs(x - W) - W + R, qy = std::fabs(y * 0.5625f - H) - H + R;
            return R - std::min(std::max(qx, qy), 0.f) - std::hypot(std::max(qx, 0.f), std::max(qy, 0.f));
        };
        for (uint32_t y = 0; y < FOOT_H; ++y) for (uint32_t x = 0; x < FRAME_W; ++x) {
            uint8_t* o = &foot_chosen[(size_t(y) * FRAME_W + x) * 4]; const int tx = int(x) - int(TILE_X - FRAME_X); const uint32_t row = FOOT_Y + y;
            float in[4] = {0, 0, 0, 0};
            if (tx >= -int(SIDE) && tx < int(TILE_W + SIDE)) { const uint8_t* q = &foot[(size_t(TILE_H + y) * FOOT_W + size_t(tx + int(SIDE))) * 4]; for (int c = 0; c < 4; ++c) in[c] = q[c]; }
            const float shine = row < LINE_Y ? 0.13f * std::exp(-float(LINE_Y - row) / 16) : 0, d = edge(float(x) + 0.5f, float(row) + 0.5f - 1588);
            const float white = row >= LINE_Y ? 1.f : std::clamp(d + 0.5f, 0.f, 1.f) * std::clamp(4.2f - d, 0.f, 1.f), a = std::max(in[3] / 255, white);
            for (int c = 0; c < 3; ++c) { const float base = in[c] + (255 - in[c]) * shine; o[c] = uint8_t(std::min(255.f, base + (253 - base) * white)); }
            o[3] = uint8_t(255 * a);
        }
    }

    void lay(int place) {
        laid = place;
        ScreenPaint t{}, p{}, b{}; t.size = p.size = b.size = sizeof t;
        if (place < 0) { host->screens.paint(host->screens.ctx, on_tile, &t); host->screens.paint(host->screens.ctx, on_foot, &b); host->screens.paint(host->screens.ctx, on_page, &p); return; }
        const uint32_t dx = uint32_t(place) * STEP;
        ScreenPoint spots[14]; uint32_t n = 0;
        const auto spot = [&](uint32_t x, uint32_t y) { spots[n++] = {x, y, {255, 255, 255}, uint8_t(255 - WHITE)}; };
        for (uint32_t x : {110u, 145u, 180u, 215u}) spot(x, TAB_Y);
        t.x = TILE_X - SIDE + dx; t.y = TILE_Y; t.width = FOOT_W; t.height = TILE_H + FOOT_H; t.stride = FOOT_W * 4; t.pixels = foot.data(); t.flags = 1;     // by its alpha: round corners
        t.when = spots; t.when_count = t.when_needed = n;
        bool ok = host->screens.paint(host->screens.ctx, on_tile, &t);
        for (uint32_t i = 0; i < 6; ++i) spot(FRAME_X + dx + 40 + i * 115, BAR_Y);
        for (uint32_t i = 0; i < 4; ++i) spot(FRAME_X + dx + 90 + i * 160, FRAME_Y);
        b.x = FRAME_X + dx; b.y = FOOT_Y; b.width = FRAME_W; b.height = FOOT_H; b.stride = FRAME_W * 4; b.pixels = foot_chosen.data(); b.flags = 1;
        b.when = spots; b.when_count = n; b.when_needed = n - 1;
        ok &= host->screens.paint(host->screens.ctx, on_foot, &b);
        // The page, as large as it is there, with the glow the chosen game has over it. Made once for each place.
        std::lock_guard l(lift_mx);
        const bool own = kept & (kept - 1);          // two pages at least were seen
        const bool made = made_for == place && px.size() == size_t(S) * PAGE_TALL * 4;
        px.resize(size_t(S) * PAGE_TALL * 4); made_for = place;
        for (uint32_t y = made ? PAGE_TALL : 0; y < PAGE_TALL; ++y) {
            const float v = std::clamp((float(y) + 0.5f) * PAGE_H / PAGE_TALL - 0.5f, 0.f, float(PAGE_H - 1.01f)); const uint32_t a = uint32_t(v); const float f = v - float(a);
            const float up = std::exp(-std::pow(float(PAGE_TALL - y) / 62.f, 2.f)) * 0.5f;
            for (uint32_t x = 0; x < S; ++x) {
                const float w = std::clamp((float(x) + 0.5f) * PAGE_W / S - 0.5f, 0.f, float(PAGE_W - 1.01f)); const uint32_t b = uint32_t(w); const float g = w - float(b);
                const uint8_t *q = &art[(size_t(a) * PAGE_W + b) * 3], *r = q + size_t(PAGE_W) * 3; uint8_t* o = &px[(size_t(y) * S + x) * 4];
                const float side = std::min(float(x) - float(FRAME_X + dx) + 30, float(FRAME_X + dx + FRAME_W) - float(x) + 30) / 60, glow = up * std::clamp(side, 0.f, 1.f);
                for (int c = 0; c < 3; ++c) { const int s = 2 - c; const float m = (q[s] * (1 - g) + q[s + 3] * g) * (1 - f) + (r[s] * (1 - g) + r[s + 3] * g) * f; o[c] = uint8_t(m + (255 - m) * glow); }
                o[3] = 255;
                float white;
                if (own) {
                    white = mark(x, y);
                    const float fx = (float(x) + 0.5f - FACE_X) / FACE_R, fy = (float(y) + 0.5f - FACE_Y) / FACE_RY, in = std::clamp((0.985f - std::hypot(fx, fy)) * 30, 0.f, 1.f);
                    if (in > 0 && std::fabs(fx) < 1 && std::fabs(fy) < 1) { const uint8_t* face = &lifted[size_t(S) * LIFT_H + (size_t(y - (FACE_Y - FACE_RY)) * FACE_R * 2 + (x - (FACE_X - FACE_R))) * 3]; for (int c = 0; c < 3; ++c) o[c] = uint8_t(o[c] + (face[c] - o[c]) * in); white = 0; }
                } else { const uint8_t *e = &drawn[size_t(a) * PAGE_W + b], *h = e + PAGE_W; white = ((e[0] * (1 - g) + e[1] * g) * (1 - f) + (h[0] * (1 - g) + h[1] * g) * f) / 255; }
                for (int c = 0; c < 3; ++c) o[c] = uint8_t(o[c] + (255 - o[c]) * white);
            }
        }
        p.width = S; p.height = PAGE_TALL; p.stride = S * 4; p.pixels = px.data(); p.when = spots; p.when_count = n; p.when_needed = n - 1;     // one of them may be under a pointer
        ok &= host->screens.paint(host->screens.ctx, on_page, &p);
        if (!ok) say("not in the console's menu: PengVIn refused the picture");
    }
};
