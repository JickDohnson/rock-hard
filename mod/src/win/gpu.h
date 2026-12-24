// GTA's screens and frames on the Windows ports. SPDX-License-Identifier: GPL-3.0-or-later
//
// What PengVIn does for a mod on Linux with `screens`, `texture_layers` and `frames`, done here with hooks in Direct3D 12:
//   - GTA draws the phone's screen, and the console's, as a texture of its own. With a "barrier" it says that it is done
//     drawing. Just before that, what a mod wants to see is copied out, and its pictures are copied over it. The method is
//     PandaMart's (GPL-3.0-or-later, crates/phonemod-hle/src/phonescreen.rs), which follows larp's.
//   - Before a frame is shown, a part of it is copied out when a mod asks.
// Tried in GTA VI with larp-more-better 0.8.1 on 2026-12-23: the phone is 512 x 1024 and the console 2048 x 2048, both
// R8G8B8A8_UNORM_SRGB, once for each of GTA's frames. Other textures of 2048 x 2048 have other formats.
#pragma once
#include <windows.h>
#include <directx/d3d12.h>
#include <dxgi1_4.h>
#include "MinHook.h"
#include "../pengvin_abi.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef __CRT_UUID_DECL  // this compiler does not take the ids from the headers
__CRT_UUID_DECL(ID3D12Device, 0x189819f1, 0x1db6, 0x4b57, 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7)
__CRT_UUID_DECL(ID3D12CommandAllocator, 0x6102dee4, 0xaf59, 0x4b09, 0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24)
__CRT_UUID_DECL(ID3D12GraphicsCommandList, 0x5b160d0f, 0xac1b, 0x4185, 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55)
__CRT_UUID_DECL(ID3D12CommandQueue, 0x0ec870a6, 0x5d7e, 0x4c22, 0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed)
__CRT_UUID_DECL(ID3D12GraphicsCommandList7, 0xdd171223, 0x8b61, 0x4769, 0x90, 0xe3, 0x16, 0x0c, 0xcd, 0xe4, 0xe2, 0xc1)
__CRT_UUID_DECL(ID3D12Resource, 0x696442be, 0xa72e, 0x4059, 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad)
__CRT_UUID_DECL(ID3D12Fence, 0x0a753dcf, 0xc4d8, 0x4b91, 0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76)
#endif

namespace gpu {

inline std::function<void(const std::string&)> say = [](const std::string&) {};
inline std::string hex(HRESULT h) { char t[16]; std::snprintf(t, sizeof t, "%08lx", static_cast<unsigned long>(h)); return t; }
inline int64_t ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ---------------------------------------------------------------- Direct3D's methods, by their place in the table
// Read by hand, as this compiler returns structures from methods in another way than Direct3D does.
inline void** table(void* object) { return *static_cast<void***>(object); }
enum { RESOURCE_GETDESC = 10, LIST_RESET = 10, LIST_BARRIERS = 26, LIST7_BARRIER = 80, QUEUE_EXECUTE = 10, SWAP_PRESENT = 8, SWAP_PRESENT1 = 22 };
inline D3D12_RESOURCE_DESC desc_of(ID3D12Resource* r) {
    D3D12_RESOURCE_DESC d{};
    using F = D3D12_RESOURCE_DESC*(STDMETHODCALLTYPE*)(ID3D12Resource*, D3D12_RESOURCE_DESC*);
    reinterpret_cast<F>(table(r)[RESOURCE_GETDESC])(r, &d);
    return d;
}
constexpr uint32_t pitch_of(uint32_t width, uint32_t bytes = 4) { return (width * bytes + 255) & ~255u; }

// ---------------------------------------------------------------- memory both sides can reach
struct Buffer {
    ID3D12Resource* res = nullptr;
    uint8_t* at = nullptr;
    size_t size = 0;
    int recorded = 0;                       // in lists not given to the card yet
    ID3D12Fence* fence = nullptr;           // and until when the card uses it
    uint64_t until = 0;
    bool free() const { return !recorded && (!fence || fence->GetCompletedValue() >= until); }
    ~Buffer() { if (res) res->Release(); }
};
inline std::shared_ptr<Buffer> make_buffer(ID3D12Device* device, size_t size, bool read) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = read ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = size;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    auto b = std::make_shared<Buffer>();
    b->size = size;
    HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, read ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&b->res));
    if (SUCCEEDED(hr)) hr = b->res->Map(0, nullptr, reinterpret_cast<void**>(&b->at));   // stays mapped
    if (SUCCEEDED(hr)) return b;
    static std::atomic<int> told{0};
    if (told++ < 5) say("no memory of the card's for " + std::to_string(size) + " bytes: " + hex(hr));
    return nullptr;
}
inline std::shared_ptr<Buffer> from_pool(std::vector<std::shared_ptr<Buffer>>& pool, ID3D12Device* device, size_t size, bool read, size_t most, const Buffer* not_this = nullptr) {
    for (auto& b : pool) if (b.use_count() == 1 && b.get() != not_this && b->size >= size && b->size < size * 4 + 65536 && b->free()) return b;
    if (pool.size() >= most) {              // of other sizes, and at rest
        for (size_t i = 0; i < pool.size(); ++i) if (pool[i].use_count() == 1 && pool[i].get() != not_this && pool[i]->free()) { pool.erase(pool.begin() + ptrdiff_t(i)); break; }
        if (pool.size() >= most) return nullptr;
    }
    auto b = make_buffer(device, (size + 65535) & ~size_t(65535), read);
    if (b) pool.push_back(b);
    return b;
}

// ---------------------------------------------------------------- what the mod asked for
struct Spot { uint32_t x, y; uint8_t colour[3], tolerance; };
struct Layer {
    uint64_t handle = 0;
    uint32_t w = 0, h = 0;                  // of the screens it is for
    // reads
    uint32_t rx = 0, ry = 0, rw = 0, rh = 0, every = 0;
    void (*on_read)(uintptr_t, uint64_t, const uint8_t*, size_t) = nullptr;
    uintptr_t user = 0;
    int64_t read_at = -1000000;
    // a picture
    uint32_t x = 0, y = 0, pw = 0, ph = 0;
    uint64_t screen = 0;                    // 0: any of that size
    uint32_t version = 0;                   // of the picture, so that what was read for an older one is not taken for this
    std::shared_ptr<Buffer> shown;
    std::vector<std::shared_ptr<Buffer>> pool;
    std::vector<Spot> when;                 // painted only while GTA's own picture has these colours there
    uint32_t needed = 0;
    bool there = true;
    std::vector<std::array<uint32_t, 4>> parts;      // only these of it: left, top, right, bottom. None: all
    std::vector<uint8_t> blend, under;      // the picture with its alpha, and GTA's beneath it, last seen
    int64_t under_at = -1000000;
};
// A texture layer: a whole picture, or parts of one. Both stay when they are not shown, as the card may still be reading them.
struct Count { uint32_t w = 0, h = 0; bool set = false; uint64_t laid = 0; std::shared_ptr<Layer> whole, parted; Layer* on = nullptr; };
struct Seen { uint64_t id = 0; uint32_t w = 0, h = 0; uint64_t draws = 0; int64_t last = 0; };

inline std::mutex mx;                       // all of these
inline std::vector<std::shared_ptr<Layer>> layers;   // the later ones on top
inline std::map<ID3D12Resource*, Seen> seen;
inline Count counts[2];
inline uint64_t next_handle = 1, next_screen = 1;
inline ID3D12Device* device = nullptr;      // the one the screens are drawn with
inline std::vector<std::shared_ptr<Buffer>> read_pool;

struct Read { std::shared_ptr<Buffer> from; std::weak_ptr<Layer> layer; enum { USER, WHEN, UNDER } what; uint32_t version, x, y, w, h; uint64_t screen; };
struct Recorded { std::vector<std::shared_ptr<Buffer>> used; std::vector<Read> reads; };
inline std::map<ID3D12CommandList*, Recorded> recorded;
inline std::atomic<int> recorded_n{0};
inline std::deque<Read> waiting;            // for the card
inline std::condition_variable work;
inline std::mutex heard_mx;                 // held while the mod hears of a read, so that none comes after unwatch

// ---------------------------------------------------------------- hooks
constexpr int MOST = 6;                     // Direct3D may have several versions of a method. Each gets a hook of its own
struct Slots { void* target[MOST]{}; void* original[MOST]{}; std::atomic<int> used{0}; };
inline Slots barrier_slots, old_slots, reset_slots, execute_slots, present_slots, present1_slots;
inline std::mutex hook_mx;
inline thread_local bool inside = false;    // our own calls go straight through
template <class F> bool hook(Slots& s, void* target, F* const (&ours)[MOST], const char* what) {
    std::lock_guard l(hook_mx);
    if (!target) return false;
    const int n = s.used;
    for (int i = 0; i < n; ++i) if (s.target[i] == target) return true;
    if (n == MOST) return false;
    s.target[n] = target;
    MH_STATUS e = MH_CreateHook(target, reinterpret_cast<void*>(ours[n]), &s.original[n]);
    if (e == MH_OK) { ++s.used; e = MH_EnableHook(target); }
    say(std::string("hook ") + what + " #" + std::to_string(n + 1) + ": " + MH_StatusToString(e));
    return e == MH_OK;
}
struct Wanted { void *reset, *old_barrier, *new_barrier; };
inline std::mutex wanted_mx;
inline std::vector<Wanted> wanted;          // methods seen on a list that have no hook yet: hooked from our own thread
inline bool has(const Slots& s, void* target) { const int n = s.used; for (int i = 0; i < n; ++i) if (s.target[i] == target) return true; return false; }
inline void look_at(void* object) {
    void** t = table(object);
    ID3D12GraphicsCommandList7* seven = nullptr;
    void* newer = nullptr;
    if (SUCCEEDED(static_cast<IUnknown*>(object)->QueryInterface(IID_PPV_ARGS(&seven)))) { newer = table(seven)[LIST7_BARRIER]; seven->Release(); }
    const Wanted w{t[LIST_RESET], t[LIST_BARRIERS], newer};
    if (has(reset_slots, w.reset) && has(old_slots, w.old_barrier) && (!newer || has(barrier_slots, newer))) return;
    std::lock_guard l(wanted_mx);
    if (wanted.size() < 32) wanted.push_back(w);
}

// ---------------------------------------------------------------- GTA is done drawing a screen
enum Use { TARGET, SOURCE, DEST };
using BarrierFn = void STDMETHODCALLTYPE(ID3D12GraphicsCommandList7*, UINT32, const D3D12_BARRIER_GROUP*);
using OldBarrierFn = void STDMETHODCALLTYPE(ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*);
struct Mover {                              // from one use of the texture to another, in the game's own kind of barrier
    ID3D12GraphicsCommandList* list;
    ID3D12Resource* r;
    BarrierFn* newer;
    OldBarrierFn* older;
    Use now = TARGET;
    void to(Use u) {
        if (u == now) return;
        if (newer) {
            constexpr D3D12_BARRIER_SYNC SYNC[] = {D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_SYNC_COPY};
            constexpr D3D12_BARRIER_ACCESS ACCESS[] = {D3D12_BARRIER_ACCESS_COMMON, D3D12_BARRIER_ACCESS_COPY_SOURCE, D3D12_BARRIER_ACCESS_COPY_DEST};
            constexpr D3D12_BARRIER_LAYOUT LAYOUT[] = {D3D12_BARRIER_LAYOUT_RENDER_TARGET, D3D12_BARRIER_LAYOUT_COPY_SOURCE, D3D12_BARRIER_LAYOUT_COPY_DEST};
            const D3D12_TEXTURE_BARRIER b{SYNC[now], SYNC[u], ACCESS[now], ACCESS[u], LAYOUT[now], LAYOUT[u], r, {}, D3D12_TEXTURE_BARRIER_FLAG_NONE};
            D3D12_BARRIER_GROUP g{};
            g.Type = D3D12_BARRIER_TYPE_TEXTURE;
            g.NumBarriers = 1;
            g.pTextureBarriers = &b;
            newer(static_cast<ID3D12GraphicsCommandList7*>(list), 1, &g);
        } else {
            constexpr D3D12_RESOURCE_STATES STATE[] = {D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST};
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {r, 0, STATE[now], STATE[u]};
            older(list, 1, &b);
        }
        now = u;
    }
};

inline void copy_out(ID3D12GraphicsCommandList* list, ID3D12Resource* from, DXGI_FORMAT format, uint32_t x, uint32_t y, uint32_t w, uint32_t h, Buffer& to, size_t offset = 0) {
    D3D12_TEXTURE_COPY_LOCATION a{}, b{};
    a.pResource = to.res;
    a.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    a.PlacedFootprint.Offset = offset;
    a.PlacedFootprint.Footprint = {format, w, h, 1, pitch_of(w)};
    b.pResource = from;
    b.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    const D3D12_BOX box{x, y, 0, x + w, y + h, 1};
    list->CopyTextureRegion(&a, 0, 0, 0, &b, &box);
}
inline void copy_in(ID3D12GraphicsCommandList* list, ID3D12Resource* to, DXGI_FORMAT format, const Layer& l) {
    D3D12_TEXTURE_COPY_LOCATION a{}, b{};
    a.pResource = to;
    a.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    b.pResource = l.shown->res;
    b.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    b.PlacedFootprint.Footprint = {format, l.pw, l.ph, 1, pitch_of(l.pw)};
    if (l.parts.empty()) return list->CopyTextureRegion(&a, l.x, l.y, 0, &b, nullptr);
    for (const auto& p : l.parts) { const D3D12_BOX box{p[0], p[1], 0, p[2], p[3], 1}; list->CopyTextureRegion(&a, l.x + p[0], l.y + p[1], 0, &b, &box); }
}

inline bool is_screen(const D3D12_RESOURCE_DESC& d) {
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.SampleDesc.Count != 1 || d.DepthOrArraySize != 1) return false;
    if (d.Width == 2048 && d.Height == 2048) return d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;    // the formats 27 and 28 are not the console
    return d.Width == 512 && d.Height == 1024 && (d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM);
}

inline void drawn(ID3D12GraphicsCommandList* list, ID3D12Resource* r, const D3D12_RESOURCE_DESC& d, BarrierFn* newer, OldBarrierFn* older) {
    const uint32_t w = uint32_t(d.Width), h = d.Height;
    const int64_t now = ms();
    Mover move{list, r, newer, older};
    std::lock_guard l(mx);
    if (!device) { if (FAILED(list->GetDevice(IID_PPV_ARGS(&device)))) return; }
    Seen& s = seen[r];
    if (!s.id || s.w != w || s.h != h) {
        if (seen.size() > 64) for (auto i = seen.begin(); i != seen.end();) i = now - i->second.last > 5000 && i->first != r ? seen.erase(i) : std::next(i);
        Seen& fresh = seen[r];
        fresh = {next_screen++, w, h, 0, now};
        if (fresh.id < 40) say("GTA draws a screen of " + std::to_string(w) + " x " + std::to_string(h) + ", format " + std::to_string(int(d.Format)) + (newer ? ", new barriers" : ", old barriers"));
    }
    Seen& me = seen[r];
    ++me.draws;
    me.last = now;
    Recorded rec;
    const auto read = [&](const std::shared_ptr<Layer>& layer, decltype(Read::what) what, uint32_t x, uint32_t y, uint32_t rw, uint32_t rh) {
        auto b = from_pool(read_pool, device, size_t(pitch_of(rw)) * rh, true, 48);
        if (!b) return false;
        move.to(SOURCE);
        copy_out(list, r, d.Format, x, y, rw, rh, *b);
        rec.used.push_back(b);
        rec.reads.push_back({b, layer, what, layer->version, x, y, rw, rh, me.id});
        return true;
    };
    std::vector<Layer*> paint;
    for (Count& c : counts) if (c.set && c.w == w && c.h == h) { ++c.laid; if (c.on && c.on->shown) paint.push_back(c.on); }
    for (const auto& layer : layers) {
        if (layer->w != w || layer->h != h) continue;
        if (layer->on_read && layer->rw && now - layer->read_at >= int64_t(layer->every) && read(layer, Read::USER, layer->rx, layer->ry, layer->rw, layer->rh)) layer->read_at = now;
        if (!layer->pw || (layer->screen && layer->screen != me.id)) continue;
        for (size_t i = 0; i < layer->when.size(); ++i) {        // one read for each line the spots are on
            const uint32_t y = layer->when[i].y;
            bool first = true;
            uint32_t x0 = layer->when[i].x, x1 = x0;
            for (size_t k = 0; k < layer->when.size(); ++k) if (layer->when[k].y == y) { first &= k >= i; x0 = std::min(x0, layer->when[k].x); x1 = std::max(x1, layer->when[k].x); }
            if (first) read(layer, Read::WHEN, x0, y, x1 - x0 + 1, 1);
        }
        if (!layer->there) continue;
        if (!layer->blend.empty() && now - layer->under_at > 80 && read(layer, Read::UNDER, layer->x, layer->y, layer->pw, layer->ph)) layer->under_at = now;
        if (layer->shown) paint.push_back(layer.get());
    }
    for (Layer* p : paint) {
        move.to(DEST);
        copy_in(list, r, d.Format, *p);
        rec.used.push_back(p->shown);
    }
    move.to(TARGET);
    if (rec.used.empty()) return;
    for (auto& b : rec.used) ++b->recorded;
    Recorded& all = recorded[list];
    all.used.insert(all.used.end(), rec.used.begin(), rec.used.end());
    all.reads.insert(all.reads.end(), rec.reads.begin(), rec.reads.end());
    recorded_n = int(recorded.size());
}

// ---------------------------------------------------------------- frames, before they are shown
struct Shot {
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    uint64_t value = 0;
    std::shared_ptr<Buffer> to;
    uint32_t seq = 0, x = 0, y = 0, w = 0, h = 0, full_w = 0, full_h = 0;
    bool part = false, busy = false;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint64_t order = 0, number = 0;
};
inline std::mutex shot_mx;                  // all below
inline Shot shots[4];
inline bool asked = false, asked_part = false;
inline uint32_t asked_seq = 0, asked_rect[4]{};
inline uint64_t shot_order = 0;
// Whoever asks again and again wants every frame. While it looks at one it can't ask, and one in five was missed.
inline ULONGLONG asked_at = 0, asked_until = 0;
inline std::atomic<uint64_t> shot_number{0}, shot_ns{0};   // of the one taken last: which of GTA's frames, and when it was done
inline std::vector<std::shared_ptr<Buffer>> shot_pool;
inline ID3D12Device* shot_device = nullptr;
inline std::atomic<uint32_t> frame_w{0}, frame_h{0};
inline std::atomic<uint64_t> presents{0}, taken{0};
inline std::atomic<ID3D12Resource*> back[8]{};       // the swap chain's own pictures
inline std::atomic<ID3D12CommandQueue*> present_queue{nullptr}, any_queue{nullptr};
inline thread_local ID3D12CommandQueue* thread_queue = nullptr;
inline std::atomic<ID3D12CommandList*> present_list{nullptr};
inline std::atomic<int> refresh{0};

inline uint32_t bytes_of(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_R10G10B10A2_UNORM: return 4;
        case DXGI_FORMAT_R16G16B16A16_FLOAT: return 8;
        default: return 0;
    }
}
inline void before_present(IDXGISwapChain* any) {
    IDXGISwapChain3* sc = nullptr;
    if (FAILED(any->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc)))) return;
    struct Drop { IUnknown* u; ~Drop() { u->Release(); } } drop{sc};
    ++presents;
    ID3D12Resource* r = nullptr;
    const UINT index = sc->GetCurrentBackBufferIndex();
    if (FAILED(sc->GetBuffer(index, IID_PPV_ARGS(&r)))) return;
    Drop drop_r{r};
    const D3D12_RESOURCE_DESC d = desc_of(r);
    if (d.Width < 640 || d.Height < 360 || uint64_t(d.Width) * d.Height < uint64_t(frame_w) * frame_h / 4) return;    // a small window of something else
    if (index < 8) back[index] = r;                  // only to know it again: never used through this
    frame_w = uint32_t(d.Width);
    frame_h = d.Height;
    std::lock_guard l(shot_mx);
    if (!asked && GetTickCount64() > asked_until) return;
    ID3D12CommandQueue* queue = present_queue;        // the one that made such a picture ready for showing
    if (!queue && presents < 200) return;
    if (!queue) queue = thread_queue ? thread_queue : any_queue.load();
    const uint32_t bytes = bytes_of(d.Format);
    static int told = 0;
    if (!queue || !bytes || d.SampleDesc.Count != 1) { if (!told++) say("GTA's frames can't be read: format " + std::to_string(int(d.Format)) + (queue ? "" : ", no queue")); return; }
    Shot* s = nullptr;
    for (Shot& one : shots) if (!one.busy) { s = &one; break; }
    if (!s) return;
    if (!shot_device && FAILED(queue->GetDevice(IID_PPV_ARGS(&shot_device)))) return;
    uint32_t x = 0, y = 0, w = uint32_t(d.Width), h = d.Height;
    if (asked_part) {
        x = std::min(asked_rect[0], w - 1); y = std::min(asked_rect[1], h - 1);
        w = std::min(asked_rect[2], w - x); h = std::min(asked_rect[3], h - y);
        if (!w || !h) return;
    }
    inside = true;
    struct Out { ~Out() { inside = false; } } out;
    if (!s->list) {
        HRESULT hr = shot_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s->allocator));
        if (SUCCEEDED(hr)) hr = shot_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s->allocator, nullptr, IID_PPV_ARGS(&s->list));
        if (SUCCEEDED(hr)) hr = shot_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s->fence));
        if (FAILED(hr)) { if (!told++) say("no command list for GTA's frames: " + hex(hr)); return; }
        s->list->Close();
    }
    s->to = from_pool(shot_pool, shot_device, size_t(pitch_of(w, bytes)) * h, true, 8);
    if (!s->to || FAILED(s->allocator->Reset()) || FAILED(s->list->Reset(s->allocator, nullptr))) { s->to = nullptr; return; }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {r, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE};
    s->list->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = s->to->res;
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint.Footprint = {d.Format, w, h, 1, pitch_of(w, bytes)};
    from.pResource = r;
    const D3D12_BOX box{x, y, 0, x + w, y + h, 1};
    s->list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    s->list->ResourceBarrier(1, &b);
    if (FAILED(s->list->Close())) return;
    ID3D12CommandList* one[] = {s->list};
    queue->ExecuteCommandLists(1, one);
    if (FAILED(queue->Signal(s->fence, ++s->value))) return;
    s->seq = asked_seq; s->part = asked_part; s->x = x; s->y = y; s->w = w; s->h = h;
    s->full_w = uint32_t(d.Width); s->full_h = d.Height; s->format = d.Format; s->busy = true; s->order = ++shot_order; s->number = presents;
    asked = false;
    if (taken++ == 0) say("GTA's frames are " + std::to_string(d.Width) + " x " + std::to_string(d.Height) + ", format " + std::to_string(int(d.Format)) + (present_queue.load() ? "" : ", by the other way to the queue"));
}

// Makes the frame's pixels 8 bits RGBA, whatever they were.
inline void to_rgba(const uint8_t* in, uint32_t pitch, DXGI_FORMAT f, uint32_t w, uint32_t h, std::vector<uint8_t>& out) {
    out.resize(size_t(w) * h * 4);
    static std::vector<uint8_t> light;      // half floats, linear, 1 is white
    if (f == DXGI_FORMAT_R16G16B16A16_FLOAT && light.empty()) {
        light.resize(65536);
        for (uint32_t i = 0; i < 65536; ++i) {
            const uint32_t e = i >> 10 & 31, m = i & 1023;
            const double v = i & 0x8000 || e == 31 ? (e == 31 && !(i & 0x8000) ? 1 : 0) : e ? std::ldexp(1.0 + m / 1024.0, int(e) - 15) : std::ldexp(double(m), -24);
            light[i] = uint8_t(std::lround(255 * std::pow(std::min(1.0, v), 1 / 2.2)));
        }
    }
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* s = in + size_t(y) * pitch;
        uint8_t* o = &out[size_t(y) * w * 4];
        switch (f) {
            case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: std::memcpy(o, s, size_t(w) * 4); break;
            case DXGI_FORMAT_R10G10B10A2_UNORM: {
                const auto* v = reinterpret_cast<const uint32_t*>(s);
                for (uint32_t x = 0; x < w; ++x, o += 4) { o[0] = uint8_t(v[x] >> 2); o[1] = uint8_t(v[x] >> 12); o[2] = uint8_t(v[x] >> 22); o[3] = 255; }
                break;
            }
            case DXGI_FORMAT_R16G16B16A16_FLOAT: {
                const auto* v = reinterpret_cast<const uint16_t*>(s);
                for (uint32_t x = 0; x < w; ++x, o += 4, v += 4) { o[0] = light[v[0]]; o[1] = light[v[1]]; o[2] = light[v[2]]; o[3] = 255; }
                break;
            }
            default: for (uint32_t x = 0; x < w; ++x, o += 4, s += 4) { o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255; }
        }
    }
}
inline Shot* ready_shot() {                 // shot_mx held. The newest: where the phone was before doesn't matter
    Shot* best = nullptr;
    for (Shot& s : shots) if (s.busy && s.fence->GetCompletedValue() >= s.value && (!best || s.order > best->order)) best = &s;
    return best;
}
inline bool last_extent(uint32_t* w, uint32_t* h) { *w = frame_w; *h = frame_h; return *w != 0; }
inline void request(uint32_t seq, bool part, const uint32_t (*rect)[4]) {
    std::lock_guard l(shot_mx);
    const ULONGLONG now = GetTickCount64();
    asked_until = now - asked_at < 40 ? now + 100 : 0; asked_at = now;
    asked = true; asked_seq = seq; asked_part = part && rect;
    if (asked_part) std::memcpy(asked_rect, *rect, sizeof asked_rect);
}
inline bool has_ready() { std::lock_guard l(shot_mx); return ready_shot() != nullptr; }
inline bool take(void (*give)(uintptr_t, uint32_t, uint32_t, uint32_t, bool, const uint32_t (*)[4], const uint8_t*, size_t), uintptr_t user) {
    Shot* s;
    {
        std::lock_guard l(shot_mx);
        s = ready_shot();
        if (s) for (Shot& old : shots) if (old.busy && old.order < s->order) { old.to = nullptr; old.busy = false; }
    }
    if (!s) return false;                   // one thread takes, so it stays ours until busy is off
    LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
    shot_ns = uint64_t(c.QuadPart) / uint64_t(f.QuadPart) * 1000000000u + uint64_t(c.QuadPart) % uint64_t(f.QuadPart) * 1000000000u / uint64_t(f.QuadPart);
    shot_number = s->number;
    static thread_local std::vector<uint8_t> rgba;
    to_rgba(s->to->at, pitch_of(s->w, bytes_of(s->format)), s->format, s->w, s->h, rgba);
    const uint32_t rect[1][4] = {{s->x, s->y, s->w, s->h}}, seq = s->seq, w = s->w, h = s->h;
    const bool part = s->part;
    { std::lock_guard l(shot_mx); s->to = nullptr; s->busy = false; }
    give(user, seq, w, h, part, part ? rect : nullptr, rgba.data(), rgba.size());
    return true;
}

// ---------------------------------------------------------------- the hooks themselves
inline bool is_direct(ID3D12GraphicsCommandList* list) { return list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT; }
inline void maybe_present(ID3D12CommandList* list, ID3D12Resource* r) { for (auto& b : back) if (b.load(std::memory_order_relaxed) == r) { present_list = list; return; } }

template <int I> void STDMETHODCALLTYPE on_barrier(ID3D12GraphicsCommandList7* list, UINT32 count, const D3D12_BARRIER_GROUP* groups) {
    const auto original = reinterpret_cast<BarrierFn*>(barrier_slots.original[I]);
    if (!inside && groups) {
        inside = true;
        for (UINT32 i = 0; i < count; ++i) {
            const D3D12_BARRIER_GROUP& g = groups[i];
            if (g.Type != D3D12_BARRIER_TYPE_TEXTURE || !g.pTextureBarriers) continue;
            for (UINT32 k = 0; k < g.NumBarriers; ++k) {
                const D3D12_TEXTURE_BARRIER& b = g.pTextureBarriers[k];
                if (!b.pResource || b.LayoutAfter == b.LayoutBefore) continue;
                if (b.LayoutAfter == D3D12_BARRIER_LAYOUT_PRESENT) maybe_present(list, b.pResource);
                if (b.LayoutBefore != D3D12_BARRIER_LAYOUT_RENDER_TARGET || b.SyncBefore == D3D12_BARRIER_SYNC_SPLIT) continue;
                const D3D12_RESOURCE_DESC d = desc_of(b.pResource);
                if (is_screen(d) && is_direct(list)) drawn(list, b.pResource, d, original, nullptr);
            }
        }
        inside = false;
    }
    original(list, count, groups);
}
template <int I> void STDMETHODCALLTYPE on_old_barrier(ID3D12GraphicsCommandList* list, UINT count, const D3D12_RESOURCE_BARRIER* barriers) {
    const auto original = reinterpret_cast<OldBarrierFn*>(old_slots.original[I]);
    if (!inside && barriers) {
        inside = true;
        for (UINT i = 0; i < count; ++i) {
            const D3D12_RESOURCE_BARRIER& b = barriers[i];
            if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !b.Transition.pResource || b.Flags & D3D12_RESOURCE_BARRIER_FLAG_END_ONLY) continue;
            if (b.Transition.StateAfter == b.Transition.StateBefore) continue;
            if (b.Transition.StateAfter == D3D12_RESOURCE_STATE_PRESENT) maybe_present(list, b.Transition.pResource);
            if (b.Transition.StateBefore != D3D12_RESOURCE_STATE_RENDER_TARGET) continue;
            if (b.Transition.Subresource != 0 && b.Transition.Subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) continue;
            const D3D12_RESOURCE_DESC d = desc_of(b.Transition.pResource);
            if (is_screen(d) && is_direct(list)) drawn(list, b.Transition.pResource, d, nullptr, original);
        }
        inside = false;
    }
    original(list, count, barriers);
}
inline std::atomic<uint64_t> resets{0}, executes{0};
using ResetFn = HRESULT STDMETHODCALLTYPE(ID3D12GraphicsCommandList*, ID3D12CommandAllocator*, ID3D12PipelineState*);
template <int I> HRESULT STDMETHODCALLTYPE on_reset(ID3D12GraphicsCommandList* list, ID3D12CommandAllocator* allocator, ID3D12PipelineState* state) {
    const HRESULT hr = reinterpret_cast<ResetFn*>(reset_slots.original[I])(list, allocator, state);
    if (inside || FAILED(hr)) return hr;
    if (recorded_n) {                       // it was never given to the card
        std::lock_guard l(mx);
        if (const auto i = recorded.find(list); i != recorded.end()) { for (auto& b : i->second.used) --b->recorded; recorded.erase(i); recorded_n = int(recorded.size()); }
    }
    if (resets++ < 5000 || resets % 64 == 0) look_at(list);
    return hr;
}
using ExecuteFn = void STDMETHODCALLTYPE(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
template <int I> void STDMETHODCALLTYPE on_execute(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
    const auto original = reinterpret_cast<ExecuteFn*>(execute_slots.original[I]);
    if (inside || !lists) return original(queue, count, lists);
    if (executes++ < 5000)
        for (UINT i = 0; i < count; ++i) {
            ID3D12GraphicsCommandList* g = nullptr;
            if (lists[i] && SUCCEEDED(lists[i]->QueryInterface(IID_PPV_ARGS(&g)))) { look_at(g); g->Release(); }
        }
    if (count && lists[0] && lists[0]->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        thread_queue = queue;
        any_queue = queue;
        if (ID3D12CommandList* p = present_list) for (UINT i = 0; i < count; ++i) if (lists[i] == p) { present_queue = queue; present_list = nullptr; }
    }
    std::vector<Recorded> mine;
    if (recorded_n) {
        std::lock_guard l(mx);
        for (UINT i = 0; i < count; ++i) if (const auto f = recorded.find(lists[i]); f != recorded.end()) { mine.push_back(std::move(f->second)); recorded.erase(f); }
        recorded_n = int(recorded.size());
    }
    original(queue, count, lists);
    if (mine.empty()) return;
    static std::map<ID3D12CommandQueue*, std::pair<ID3D12Fence*, uint64_t>> fences;
    std::lock_guard l(mx);
    auto& [fence, value] = fences[queue];
    if (!fence && (!device || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))) return;   // the buffers stay out of use then
    if (FAILED(queue->Signal(fence, value + 1))) return;
    ++value;
    for (Recorded& r : mine) {
        for (auto& b : r.used) { --b->recorded; b->fence = fence; b->until = value; }
        for (Read& one : r.reads) waiting.push_back(std::move(one));
    }
    if (!waiting.empty()) work.notify_one();
}
inline thread_local bool in_present = false;     // Present may go through Present1, or the other way
using PresentFn = HRESULT STDMETHODCALLTYPE(IDXGISwapChain*, UINT, UINT);
template <int I> HRESULT STDMETHODCALLTYPE on_present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    const bool first = !in_present && !inside && !(flags & DXGI_PRESENT_TEST);
    if (first) { in_present = true; before_present(sc); }
    const HRESULT hr = reinterpret_cast<PresentFn*>(present_slots.original[I])(sc, sync, flags);
    if (first) in_present = false;
    return hr;
}
using Present1Fn = HRESULT STDMETHODCALLTYPE(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
template <int I> HRESULT STDMETHODCALLTYPE on_present1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    const bool first = !in_present && !inside && !(flags & DXGI_PRESENT_TEST);
    if (first) { in_present = true; before_present(sc); }
    const HRESULT hr = reinterpret_cast<Present1Fn*>(present1_slots.original[I])(sc, sync, flags, p);
    if (first) in_present = false;
    return hr;
}
#define SIX(f) {f<0>, f<1>, f<2>, f<3>, f<4>, f<5>}
inline BarrierFn* const BARRIERS[MOST] = SIX(on_barrier);
inline OldBarrierFn* const OLD_BARRIERS[MOST] = SIX(on_old_barrier);
inline ResetFn* const RESETS[MOST] = SIX(on_reset);
inline ExecuteFn* const EXECUTES[MOST] = SIX(on_execute);
inline PresentFn* const PRESENTS[MOST] = SIX(on_present);
inline Present1Fn* const PRESENTS1[MOST] = SIX(on_present1);
#undef SIX

inline void hook_wanted() {                 // our own thread, now and then
    std::vector<Wanted> now;
    { std::lock_guard l(wanted_mx); now.swap(wanted); }
    for (const Wanted& w : now) { hook(barrier_slots, w.new_barrier, BARRIERS, "Barrier"); hook(old_slots, w.old_barrier, OLD_BARRIERS, "ResourceBarrier"); hook(reset_slots, w.reset, RESETS, "Reset"); }
}

// ---------------------------------------------------------------- what was read, to whoever asked
inline void unpack(const Read& r, std::vector<uint8_t>& out) {
    out.resize(size_t(r.w) * r.h * 4);
    for (uint32_t y = 0; y < r.h; ++y) std::memcpy(&out[size_t(y) * r.w * 4], r.from->at + size_t(y) * pitch_of(r.w), size_t(r.w) * 4);
}
inline void upload(Layer& l, const uint8_t* px, uint32_t stride, std::shared_ptr<Buffer>& to) {    // mx not held: the copy takes a while
    for (uint32_t y = 0; y < l.ph; ++y) std::memcpy(to->at + size_t(y) * pitch_of(l.pw), px + size_t(y) * stride, size_t(l.pw) * 4);
}
// The picture with its see-through parts filled from GTA's own beneath it. mx held.
inline void compose(Layer& l) {
    std::vector<uint8_t> all(l.blend.size());
    for (size_t i = 0; i < all.size(); i += 4) {
        const uint32_t a = l.blend[i + 3];
        for (int c = 0; c < 3; ++c) all[i + size_t(c)] = uint8_t((l.blend[i + size_t(c)] * a + l.under[i + size_t(c)] * (255 - a) + 127) / 255);
        all[i + 3] = 255;
    }
    if (auto b = from_pool(l.pool, device, size_t(pitch_of(l.pw)) * l.ph, false, 8, l.shown.get())) { upload(l, all.data(), l.pw * 4, b); l.shown = b; }
}
inline void work_loop(const std::atomic<bool>& on) {
    std::vector<uint8_t> px;
    std::map<const Layer*, std::pair<uint32_t, uint32_t>> spots;   // of a draw's lines: how many matched, how many lines are in
    while (on) {
        Read r;
        {
            std::unique_lock l(mx);
            if (waiting.empty()) { work.wait_for(l, std::chrono::milliseconds(50)); continue; }
            if (waiting.front().from->free()) { r = std::move(waiting.front()); waiting.pop_front(); }
        }
        if (!r.from) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
        const auto layer = r.layer.lock();
        if (!layer) continue;
        unpack(r, px);
        if (r.what == Read::USER) {
            std::lock_guard l(heard_mx);
            void (*tell)(uintptr_t, uint64_t, const uint8_t*, size_t);
            { std::lock_guard l2(mx); tell = layer->on_read; }
            if (tell) tell(layer->user, r.screen, px.data(), px.size());
            continue;
        }
        std::lock_guard l(mx);
        if (layer->version != r.version) { spots.erase(layer.get()); continue; }
        if (r.what == Read::WHEN) {
            std::vector<uint32_t> lines;
            auto& [ok, in] = spots[layer.get()];
            for (const Spot& s : layer->when) {
                if (std::find(lines.begin(), lines.end(), s.y) == lines.end()) lines.push_back(s.y);
                if (s.y != r.y) continue;
                const uint8_t* p = &px[size_t(s.x - r.x) * 4];
                ok += std::abs(p[0] - s.colour[0]) <= s.tolerance && std::abs(p[1] - s.colour[1]) <= s.tolerance && std::abs(p[2] - s.colour[2]) <= s.tolerance;
            }
            if (r.y == layer->when[0].y && in) { ok = 0; in = 0; continue; }     // a line got lost: from the start
            if (++in < lines.size()) continue;
            layer->there = ok >= layer->needed;
            ok = in = 0;
        } else {
            int most = layer->under.size() == px.size() && layer->shown ? 0 : 255;
            for (size_t i = 0; most < 6 && i < px.size(); i += 4) if (layer->blend[i + 3] < 250) for (int c = 0; c < 3; ++c) most = std::max(most, std::abs(px[i + size_t(c)] - layer->under[i + size_t(c)]));
            if (most < 6) continue;
            layer->under = px;
            compose(*layer);
        }
    }
}

// ---------------------------------------------------------------- for the Host table
inline uint64_t watch(const ScreenWatcher* w, uintptr_t user) {
    std::lock_guard l(mx);
    if (!w || layers.size() >= 64) return 0;
    auto n = std::make_shared<Layer>();
    n->handle = next_handle++;
    n->w = w->width; n->h = w->height;
    if (w->read_x + w->read_width > n->w || w->read_y + w->read_height > n->h) return 0;
    n->rx = w->read_x; n->ry = w->read_y; n->rw = w->read_width; n->rh = w->read_height; n->every = w->read_every_ms; n->on_read = w->on_read; n->user = user;
    layers.push_back(n);
    return n->handle;
}
inline std::shared_ptr<Layer> find(uint64_t handle) { for (auto& l : layers) if (l->handle == handle) return l; return nullptr; }
inline bool unwatch(uint64_t handle) {
    std::lock_guard heard(heard_mx);
    std::lock_guard l(mx);
    const auto one = find(handle);
    if (!one) return false;
    one->on_read = nullptr;
    layers.erase(std::find(layers.begin(), layers.end(), one));
    return true;
}
inline bool set_picture(const std::shared_ptr<Layer>& l, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t stride, const uint8_t* px, uint64_t screen, bool blend, const ScreenPoint* when, uint32_t n, uint32_t needed, const std::vector<std::array<uint32_t, 4>>& parts = {}) {
    std::shared_ptr<Buffer> to;
    ID3D12Device* d;
    { std::lock_guard g(mx); d = device; }
    if (!d) return true;                    // none of them was drawn yet, so there is nothing to lay it on
    // Only the thread that paints takes from this pool, except where alpha is mixed in, and there it is under the lock.
    if (!blend) {
        for (int tries = 0; !to && tries < 20; ++tries) {
            { std::lock_guard g(mx); to = from_pool(l->pool, d, size_t(pitch_of(w)) * h, false, tries < 10 ? 6 : 16, l->shown.get()); }
            if (!to) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!to) return false;
        for (uint32_t row = 0; row < h; ++row) std::memcpy(to->at + size_t(row) * pitch_of(w), px + size_t(row) * stride, size_t(w) * 4);
    }
    std::lock_guard g(mx);
    ++l->version;
    l->x = x; l->y = y; l->pw = w; l->ph = h; l->screen = screen; l->parts = parts;
    l->when.clear();
    for (uint32_t i = 0; i < n; ++i) l->when.push_back({when[i].x, when[i].y, {when[i].colour[0], when[i].colour[1], when[i].colour[2]}, when[i].tolerance});
    l->needed = needed;
    if (n) l->there = false;                // until it was looked at
    else l->there = true;
    l->shown = to;
    l->blend.clear();
    l->under.clear();
    if (blend) {
        l->blend.resize(size_t(w) * h * 4);
        for (uint32_t row = 0; row < h; ++row) std::memcpy(&l->blend[size_t(row) * w * 4], px + size_t(row) * stride, size_t(w) * 4);
        l->under_at = -1000000;
    }
    return true;
}
inline bool paint(uint64_t handle, const ScreenPaint* p) {
    std::shared_ptr<Layer> l;
    { std::lock_guard g(mx); l = find(handle); if (l && p && !p->pixels) { ++l->version; l->pw = l->ph = 0; l->shown = nullptr; l->blend.clear(); l->under.clear(); l->when.clear(); return true; } }
    if (!l || !p || !p->width || !p->height || p->x + p->width > l->w || p->y + p->height > l->h || p->stride < p->width * 4) return false;
    return set_picture(l, p->x, p->y, p->width, p->height, p->stride, p->pixels, p->screen, p->flags & 1, static_cast<const ScreenPoint*>(p->when), p->when ? p->when_count : 0, p->when_needed);
}
inline Count* count_of(uint32_t w, uint32_t h) { for (Count& c : counts) if (c.w == w && c.h == h) return &c; for (Count& c : counts) if (!c.w) { c.w = w; c.h = h; return &c; } return nullptr; }
inline bool set_layer(const TextureLayer* t) {
    Count* c;
    std::shared_ptr<Layer> to;
    std::vector<std::array<uint32_t, 4>> parts;
    {
        std::lock_guard g(mx);
        c = count_of(t->width, t->height);
        if (!c || t->rgba_len < size_t(t->width) * t->height * 4) return false;
        c->set = true;
        if (t->box_count == 1) { c->on = nullptr; return true; }    // a single dark pixel, only there to count GTA's draws
        for (uint32_t i = 0; i < t->box_count; ++i) {               // one box for boxes under each other that are as wide
            const uint32_t* b = t->boxes[i];
            if (b[0] >= b[2] || b[1] >= b[3] || b[2] > t->width || b[3] > t->height) continue;
            if (!parts.empty() && parts.back()[0] == b[0] && parts.back()[2] == b[2] && parts.back()[3] == b[1]) parts.back()[3] = b[3];
            else parts.push_back({b[0], b[1], b[2], b[3]});
        }
        if (t->box_count && (parts.empty() || !device)) return false;       // GTA hasn't drawn a screen yet: to be tried again
        std::shared_ptr<Layer>& mine = t->box_count ? c->parted : c->whole;
        if (!mine) mine = std::make_shared<Layer>();
        to = mine;
        if (c->on != to.get()) { to->shown = nullptr; c->on = to.get(); }           // not the one from before
    }
    return set_picture(to, 0, 0, t->width, t->height, t->width * 4, t->rgba, 0, false, nullptr, 0, 0, parts);
}
inline bool clear_layer(uint32_t w, uint32_t h) { std::lock_guard g(mx); Count* c = count_of(w, h); if (!c) return false; c->set = false; c->on = nullptr; return true; }
inline uint64_t laid(uint32_t w, uint32_t h) { std::lock_guard g(mx); const Count* c = count_of(w, h); return c ? c->laid : 0; }

// ---------------------------------------------------------------- setting up
// From our own thread, once GTA's window has been there for a while: a device made before GTA's own could upset it.
inline bool install() {
    if (const MH_STATUS e = MH_Initialize(); e != MH_OK && e != MH_ERROR_ALREADY_INITIALIZED) { say("MinHook doesn't start"); return false; }
    const HMODULE d3d = GetModuleHandleA("d3d12.dll");
    const auto create = d3d ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d3d, "D3D12CreateDevice"))) : nullptr;
    if (!create) { say("no Direct3D 12 here"); return false; }
    ID3D12Device* dev = nullptr;
    ID3D12CommandAllocator* allocator = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    D3D12_COMMAND_QUEUE_DESC q{};
    HRESULT hr = create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev));
    if (SUCCEEDED(hr)) hr = dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
    if (SUCCEEDED(hr)) hr = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list));
    if (SUCCEEDED(hr)) hr = dev->CreateCommandQueue(&q, IID_PPV_ARGS(&queue));
    if (FAILED(hr)) { say("Direct3D 12 gives no command list: " + hex(hr)); return false; }
    look_at(list);                          // open, and closed
    list->Close();
    look_at(list);
    hook_wanted();
    hook(execute_slots, table(queue)[QUEUE_EXECUTE], EXECUTES, "ExecuteCommandLists");
    // Present's place is in the table of any swap chain, so a small one of our own is made for a moment.
    const HMODULE x = LoadLibraryA("dxgi.dll");
    using Make = HRESULT(WINAPI*)(UINT, REFIID, void**);
    const auto make = x ? reinterpret_cast<Make>(reinterpret_cast<void*>(GetProcAddress(x, "CreateDXGIFactory2"))) : nullptr;
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"rock-hard-moment";
    RegisterClassW(&wc);
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    IDXGIFactory2* factory = nullptr;
    IDXGISwapChain1* chain = nullptr;
    hr = make ? make(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory)) : E_FAIL;
    if (SUCCEEDED(hr)) {
        DXGI_SWAP_CHAIN_DESC1 s{};
        s.Width = s.Height = 64;
        s.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        s.SampleDesc.Count = 1;
        s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        s.BufferCount = 2;
        s.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        hr = factory->CreateSwapChainForHwnd(queue, window, &s, nullptr, nullptr, &chain);
    }
    if (SUCCEEDED(hr)) {
        hook(present_slots, table(chain)[SWAP_PRESENT], PRESENTS, "Present");
        hook(present1_slots, table(chain)[SWAP_PRESENT1], PRESENTS1, "Present1");
        chain->Release();
    } else say("GTA's frames can't be read, so no showing over GTA: " + hex(hr));
    if (factory) factory->Release();
    if (window) DestroyWindow(window);
    list->Release();
    allocator->Release();                   // the queue and the device stay, so that nothing they brought in goes away
    return old_slots.used + barrier_slots.used > 0;
}
}  // namespace gpu
