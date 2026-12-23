// The screen of the in-game games console (JoySystem). While the console is on, GTA draws it as one picture of
// 2048 x 2048, anew each frame, and shows that on a 16:9 screen. PengVIn's `screens` lays a picture of ours over it.
// Tried in the game 2026-12-23. Not with a texture layer: at this size each laying takes 16 MiB of the card's memory
// and gives it back too late, until none is left.
//
// A whole picture is 16 MiB to stretch, copy and send to the card, and that slows GTA down. So the screen is laid in 24
// pieces, and only those that changed are made anew: in a song about a third, the highway, in a menu next to nothing.
#pragma once
#include "pengvin_abi.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <vector>

class Console {
public:
    static constexpr uint32_t W = 1280, H = 720;     // the game's picture
    static constexpr uint32_t S = 2048;              // GTA's
    static constexpr size_t BYTES = size_t(S) * S * 4;
    static constexpr int ROWS = 8, PIECES = ROWS * 3;

    // During the mod's entry. false: this PengVIn can't.
    bool start(const Host* h) {
        host = h;
        for (uint32_t i = 0; i < S; ++i) { across[i] = step(i, W); down[i] = step(i, H); }
        if (!h->screens.watch || !h->screens.paint) return false;
        // One pixel, a few times a second, tells that the console is on and by which id the picture goes.
        const ScreenWatcher w{sizeof w, S, S, 0, 0, 1, 1, 100, [](uintptr_t self, uint64_t screen, const uint8_t*, size_t) { reinterpret_cast<Console*>(self)->heard(screen); }};
        handle = h->screens.watch(h->screens.ctx, &w, reinterpret_cast<uintptr_t>(this));
        if (!handle) return false;
        // Each piece needs a watcher of its own to be laid by itself. PengVIn has 64 for all mods: with too few left, one
        // lays the whole.
        const ScreenWatcher quiet{sizeof quiet, S, S, 0, 0, 0, 0, 0, nullptr};
        for (int k = 0; k < PIECES; ++k) {
            const uint64_t got = h->screens.watch(h->screens.ctx, &quiet, 0);
            if (got) { piece.push_back(got); continue; }
            for (const uint64_t one : piece) h->screens.unwatch(h->screens.ctx, one);
            piece.clear();
            break;
        }
        return true;
    }
    size_t pieces() const { return piece.size(); }
    void stop() {
        end();
        for (const uint64_t one : piece) host->screens.unwatch(host->screens.ctx, one);
        if (handle) host->screens.unwatch(host->screens.ctx, handle);
        piece.clear(); handle = 0;
    }

    // The console is on: its picture was drawn several times, and just now.
    bool on() const { std::lock_guard l(mx); return times >= 3 && since(last) < 1.0; }

    // While Rock Hard is on it. A layer of a single black pixel, in the corner under the screen's frame, is there only to
    // count GTA's draws as they happen: what `screens` reads comes frames later.
    void begin() {
        { std::lock_guard l(mx); open = true; painted = 0; shown.clear(); sent = 0; }
        std::vector<uint8_t> none(BYTES, 0); none[3] = 255;
        const uint32_t corner[1][4] = {{0, 0, 1, 1}};
        const TextureLayer t{sizeof t, S, S, 1, none.data(), none.size(), corner};
        host->texture_layers.set(host->texture_layers.ctx, &t);
    }
    void end() {
        std::lock_guard l(mx);
        if (!open) return;
        open = false;
        clear(); shown.clear();
        host->texture_layers.clear(host->texture_layers.ctx, S, S);
    }
    uint64_t draws() const { return host->texture_layers.laid(host->texture_layers.ctx, S, S); }

    // GTA made its picture anew under another id, or it was not there yet: ours is laid on that. false: refused.
    bool follow() { std::lock_guard l(mx); return !open || !id || id == painted || shown.empty() || lay_changes(nullptr); }

    // px: W x H, BGRA. It is swapped for another of that size, or an empty one. false: refused.
    bool put(std::vector<uint8_t>& px) {
        std::lock_guard l(mx);
        if (!open || px.size() != size_t(W) * H * 4) return true;
        shown.swap(px);
        return !id || lay_changes(painted == id && px.size() == shown.size() ? px.data() : nullptr);
    }
    double sent_since() { std::lock_guard l(mx); const double was = double(sent) / 1048576; sent = 0; return was; }   // MiB

private:
    using Clock = std::chrono::steady_clock;
    static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
    const Host* host = nullptr;
    uint64_t handle = 0;
    std::vector<uint64_t> piece;
    struct Step { uint16_t at, part; };              // the pixel before, and how much of the next, of 256
    Step across[S]{}, down[S]{};
    static Step step(uint32_t i, uint32_t size) {
        const float at = std::max(0.f, (float(i) + 0.5f) * float(size) / float(S) - 0.5f); const uint32_t a = std::min(uint32_t(at), size - 2);
        return {uint16_t(a), uint16_t(std::min(256.f, (at - float(a)) * 256 + 0.5f))};
    }
    mutable std::mutex mx;                           // all below
    uint64_t id = 0, painted = 0;
    int times = 0;
    Clock::time_point last{};
    bool open = false;
    std::vector<uint8_t> shown, big, row[2];         // ours as it came; a piece stretched; two lines of it
    uint64_t sent = 0;

    // PengVIn's thread for reads.
    void heard(uint64_t screen) {
        std::lock_guard l(mx);
        // Something else of that size, drawn once, must not take the place of the one that is drawn all the time.
        if (screen != id && id && since(last) < 0.5) return;
        if (screen != id || since(last) > 1.0) { id = screen; times = 0; }
        ++times; last = Clock::now();
    }
    struct Box { uint32_t x, y, w, h; };
    // Of S x S: eight rows of a side, the middle and a side. The highway is in the middle ones.
    static Box box(int k) { constexpr uint32_t X[4] = {0, S / 4, S * 3 / 4, S}; return {X[k % 3], uint32_t(k / 3) * (S / ROWS), X[k % 3 + 1] - X[k % 3], S / ROWS}; }
    // Whether anything that piece is made of differs: its own part, and the pixels next to it.
    bool differs(const Box& b, const uint8_t* before) const {
        const size_t x0 = across[b.x].at, x1 = across[b.x + b.w - 1].at + 2u, y1 = down[b.y + b.h - 1].at + 2u;
        for (size_t y = down[b.y].at; y < y1; ++y) if (std::memcmp(&shown[(y * W + x0) * 4], before + (y * W + x0) * 4, (x1 - x0) * 4)) return true;
        return false;
    }
    // With before, what was laid until now, only what changed.
    bool lay_changes(const uint8_t* before) {
        if (painted && painted != id) clear();
        painted = id;
        bool ok = true;
        const int all = piece.empty() ? 1 : PIECES;
        for (int k = 0; k < all; ++k) {
            const Box b = piece.empty() ? Box{0, 0, S, S} : box(k);
            if (before && !differs(b, before)) continue;
            stretch(b);
            ScreenPaint p{}; p.size = sizeof p; p.screen = id; p.x = b.x; p.y = b.y; p.width = b.w; p.height = b.h; p.stride = b.w * 4; p.pixels = big.data();
            ok &= host->screens.paint(host->screens.ctx, piece.empty() ? handle : piece[size_t(k)], &p);
            sent += size_t(b.w) * b.h * 4;
        }
        return ok;
    }
    void clear() {
        if (!painted) return;
        ScreenPaint p{}; p.size = sizeof p; p.screen = painted;
        if (piece.empty()) host->screens.paint(host->screens.ctx, handle, &p);
        for (const uint64_t one : piece) host->screens.paint(host->screens.ctx, one, &p);
        painted = 0;
    }
    // That part of shown, smoothly, as RGBA into big.
    __attribute__((optimize("O3"))) void stretch(const Box& b) {
        big.resize(size_t(b.w) * b.h * 4);
        int have[2] = {-1, -1};
        const auto line = [&](int y) -> const uint8_t* {
            const int k = y & 1;
            if (have[k] == y) return row[k].data();
            have[k] = y; row[k].resize(size_t(S) * 4);
            const uint8_t* src = shown.data() + size_t(y) * W * 4; uint8_t* out = row[k].data();
            for (uint32_t x = 0; x < b.w; ++x) {
                const Step s = across[b.x + x]; const uint8_t* p = src + size_t(s.at) * 4; const int f = s.part, e = 256 - f;
                out[x * 4] = uint8_t((p[2] * e + p[6] * f) >> 8); out[x * 4 + 1] = uint8_t((p[1] * e + p[5] * f) >> 8);
                out[x * 4 + 2] = uint8_t((p[0] * e + p[4] * f) >> 8); out[x * 4 + 3] = 255;
            }
            return out;
        };
        for (uint32_t y = 0; y < b.h; ++y) {
            const Step s = down[b.y + y]; const uint16_t f = s.part, e = uint16_t(256 - f);
            const uint8_t *__restrict a = line(s.at), *__restrict c = line(s.at + 1); uint8_t* __restrict out = big.data() + size_t(y) * b.w * 4;
            const uint32_t n = b.w * 4;
            for (uint32_t i = 0; i < n; ++i) out[i] = uint8_t((uint16_t(a[i]) * e + uint16_t(c[i]) * f) >> 8);
        }
    }
};
