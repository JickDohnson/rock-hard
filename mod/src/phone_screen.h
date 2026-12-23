// The phone's own screen, 512 x 1024, with a picture of ours on it.
//
// By PengVIn's `screens`, which keeps the picture on the card. A texture layer carries it anew with each of GTA's draws,
// and PengVIn keeps room for that in every list it draws with: 850 to 930 MB of the card's memory in every session the
// phone was used in, until GTA ends (its logs, 2026-12-22 and 23). On a card of 8 GB that slows GTA down. The layer is
// still there with a single pixel, to count GTA's draws, and as the way out where `screens` doesn't see the phone.
#pragma once
#include "pengvin_abi.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

class PhoneScreen {
public:
    static constexpr uint32_t W = 512, H = 1024;
    void start(const Host* h) {                      // during the mod's entry
        host = h;
        if (!h->screens.watch || !h->screens.paint) return;
        // A pixel, a few times a second: whether `screens` sees the phone.
        const ScreenWatcher w{sizeof w, W, H, 0, 0, 1, 1, 100, [](uintptr_t self, uint64_t, const uint8_t*, size_t) { reinterpret_cast<PhoneScreen*>(self)->seen = ms(); }};
        handle = h->screens.watch(h->screens.ctx, &w, reinterpret_cast<uintptr_t>(this));
    }
    void stop() { if (handle) host->screens.unwatch(host->screens.ctx, handle); handle = 0; }
    bool painted() const { return by_screens; }

    // One thread at a time (Program::lay_mx). px: RGBA. false: refused.
    bool put(const std::vector<uint8_t>& px) {
        if (!by_screens && handle && ms() - seen < 1000) {
            const uint32_t corner[1][4] = {{0, 0, 1, 1}}; const std::vector<uint8_t> none(size_t(W) * H * 4, 0);
            const TextureLayer count{sizeof count, W, H, 1, none.data(), none.size(), corner};
            if (paint(px.data())) { by_screens = true; return host->texture_layers.set(host->texture_layers.ctx, &count); }
        }
        if (by_screens) return paint(px.data());
        const TextureLayer t{sizeof t, W, H, 0, px.data(), px.size(), nullptr};
        return host->texture_layers.set(host->texture_layers.ctx, &t);
    }
    void clear() {
        if (by_screens) paint(nullptr);
        by_screens = false;
        host->texture_layers.clear(host->texture_layers.ctx, W, H);
    }

private:
    const Host* host = nullptr;
    uint64_t handle = 0;
    std::atomic<bool> by_screens{false};
    std::atomic<int64_t> seen{-100000};
    static int64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    bool paint(const uint8_t* px) const {            // on every screen of that size: there is only the phone's
        ScreenPaint p{}; p.size = sizeof p;
        if (px) { p.width = W; p.height = H; p.stride = W * 4; p.pixels = px; }
        return host->screens.paint(host->screens.ctx, handle, &p);
    }
};
