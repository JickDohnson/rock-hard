// A stand-in for GTA's phone, as mod/src/grid.h knows it: an image with the build's time stamp, the eleven functions it uses in
// their places and with their first bytes, and a script that opens the home screen, fills its list of apps and asks for messages.
#pragma once
#include "../../mod/src/win/natives.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <thread>
#include <vector>
namespace fake_phone {
using natives::Context; using natives::Handler;
constexpr uint32_t APP = 0x524B4844, HOME = 0x5AF9E133, CHANNEL = 0xC44A10D7, FOCUS = 0x984750E7, PRESSED = 0xB841988C;
inline uint8_t* image; inline std::atomic<bool> home{false}; inline std::atomic<int> focus{-1}, apps{14}; inline std::atomic<int> calls[5], locks{0}, told{0}, wrong{0};
inline uint64_t wrapper_class[16], item_class[16], home_class[16], other_class[16], object[16], list[4], storage[5 + 64], items[16][6], wrappers[16][4], arena[4096]; inline size_t used = 0;
inline uint64_t p(const void* a) { return reinterpret_cast<uint64_t>(a); }
inline void u32(uint64_t* at, size_t offset, uint32_t v) { std::memcpy(reinterpret_cast<uint8_t*>(at) + offset, &v, 4); }
inline uint32_t g32(const uint64_t* at, size_t offset) { uint32_t v; std::memcpy(&v, reinterpret_cast<const uint8_t*>(at) + offset, 4); return v; }
// The first bytes as in the game, then a call to f with the first three arguments as they came, then back.
inline void put(uint32_t at, std::initializer_list<uint8_t> begins, void* f, std::initializer_list<uint8_t> back, size_t skip = 0) {
    uint8_t* c = image + at; std::memcpy(c, begins.begin(), begins.size()); c += begins.size();
    if (c[-1] == 0xE8) { const int32_t to = 0x40; std::memcpy(c, &to, 4); c[4] = 0xEB; c[5] = 0; uint8_t* t = c + 4 + to; t[0] = 0x48; t[1] = 0xB8; std::memcpy(t + 2, &f, 8); t[10] = 0xFF; t[11] = 0xE0; c += 6; std::memcpy(c, back.begin(), back.size()); return; }
    uint8_t body[64]; size_t n = 0; body[n++] = 0x48; body[n++] = 0xB8; std::memcpy(body + n, &f, 8); n += 8; body[n++] = 0xFF; body[n++] = 0xD0; std::memcpy(body + n, back.begin(), back.size()); n += back.size();
    std::memcpy(c, body, n); if (skip) std::memcpy(c + skip, body, n);
}
inline void WINAPI opened(Context* c) { ++calls[0]; if (c->argc != 2) ++wrong; }
inline void WINAPI closed(Context*) { ++calls[1]; }
inline void WINAPI cleared(Context*) { ++calls[2]; }
inline void WINAPI text(Context*) { ++calls[3]; }
inline void WINAPI peek(Context* c) {
    ++calls[4]; c->results[0] = 0; static int was = -1; const int f = focus;
    if (f == was) return; was = f; if (f < 0) return;
    auto* m = reinterpret_cast<uint32_t*>(c->args[1]); const uint64_t w = storage[5 + f];
    m[0] = FOCUS; m[1] = uint32_t(f); m[2] = w ? g32(reinterpret_cast<uint64_t*>(reinterpret_cast<uint64_t*>(w)[1]), 8) : 0; m[3] = 0; c->results[0] = 1;
}
inline void WINAPI make(uint64_t* out, uint64_t kind) { if (used + 8 > 4096) used = 0; uint64_t* o = arena + used; used += 8; std::memset(o, 0, 64); o[0] = kind; *out = p(o); }
inline void WINAPI store(uint64_t array, uint32_t i, uint64_t v) { if (array != p(storage) || i >= 16) ++wrong; else storage[5 + i] = v; }
inline void WINAPI tell(uint64_t) { if (locks != 1) ++wrong; ++told; }
inline void WINAPI lock(uint64_t o) { if (o != p(image) + 0xAAD44E0) ++wrong; ++locks; }
inline void WINAPI unlock(uint64_t) { --locks; }

inline void make_image(uint32_t stamp) {
    image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0xB06D000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    const auto w32 = [](size_t at, uint32_t v) { std::memcpy(image + at, &v, 4); }; const auto w16 = [](size_t at, uint16_t v) { std::memcpy(image + at, &v, 2); };
    w16(0, 0x5A4D); w32(0x3C, 0x80); w32(0x80, 0x4550); w16(0x86, 1); w32(0x88, stamp); w16(0x80 + 20, 0xF0); w16(0x80 + 24, 0x20B); w32(0x80 + 24 + 56, 0xB06D000); std::memcpy(image + 0x80 + 24 + 0xF0, ".xbld", 5);
    const auto f = [](auto x) { return reinterpret_cast<void*>(x); };
    put(0x44CCEE0, {0x48, 0x83, 0xEC, 0x28, 0x90, 0x90, 0x90}, f(&opened), {0x48, 0x83, 0xC4, 0x28, 0xC3});
    put(0x44CE460, {0x48, 0x83, 0xEC, 0x28, 0x90, 0x90, 0x90}, f(&closed), {0x48, 0x83, 0xC4, 0x28, 0xC3});
    put(0x44CCBA0, {0x48, 0x83, 0xEC, 0x28, 0x90, 0x90, 0x90}, f(&peek), {0x48, 0x83, 0xC4, 0x28, 0xC3});
    put(0x44CC860, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x28}, f(&cleared), {0x48, 0x83, 0xC4, 0x28, 0x5F, 0x5E, 0xC3});
    put(0x37589B0, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x44}, f(&text), {0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xC3});
    put(0x7CD470, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x5C, 0x24, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD7}, f(&make), {0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xC3});
    // (no frame of its own before the jump: a small one is made around the call)
    { const uint8_t b[] = {0x4C, 0x8B, 0x49, 0x20, 0x48, 0x89, 0xC8, 0x45, 0x8B, 0x51, 0x6C, 0x41, 0xF6, 0xC2, 0x1C, 0x74, 0x50}; std::memcpy(image + 0x3DFDBB0, b, sizeof b); void* s = f(&store);
      for (size_t o : {sizeof b, sizeof b + 0x50}) { uint8_t* c = image + 0x3DFDBB0 + o; const uint8_t a[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0xB8}; std::memcpy(c, a, 6); std::memcpy(c + 6, &s, 8); const uint8_t z[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x28, 0xC3}; std::memcpy(c + 14, z, 7); } }
    put(0x1517F10, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x89, 0xCE, 0xE8}, f(&tell), {0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xC3});
    put(0x44D1310, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x8D, 0x54, 0x24, 0x20, 0x48, 0xC7, 0x02, 0x00, 0x00, 0x00, 0x00, 0xE8}, f(&tell), {0x48, 0x83, 0xC4, 0x60, 0x5B, 0x5F, 0x5E, 0xC3});
    put(0x4B40, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x69, 0x1C}, f(&lock), {0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0x41, 0x5F, 0xC3});
    { const uint8_t b[] = {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00}; std::memcpy(image + 0x4D9DAB0, b, sizeof b); void* s = f(&unlock);
      for (size_t o : {size_t(18), size_t(0x32)}) { uint8_t* c = image + 0x4D9DAB0 + o; c[0] = 0x48; c[1] = 0xB8; std::memcpy(c + 2, &s, 8); c[10] = 0xFF; c[11] = 0xE0; } }
}
inline void call(uint32_t at, std::initializer_list<uint64_t> a) {
    uint64_t args[8]{}, results[4]{}; int n = 0; for (uint64_t v : a) args[n++] = v;
    Context c{args, results, n, 0}; reinterpret_cast<Handler>(image + at)(&c);
}
inline int ours() { for (uint32_t i = 0; i < g32(list, 0x10) && i < 16; ++i) if (g32(reinterpret_cast<uint64_t*>(reinterpret_cast<uint64_t*>(storage[5 + i])[1]), 8) == APP) return int(i); return -1; }
inline int count() { return int(g32(list, 0x10)); }
inline void script() {
    u32(wrapper_class, 0x18, 0x3300F2B0); u32(item_class, 0x18, 0x5E564F80); u32(home_class, 0x18, 0x910D6A0F);
    object[0] = p(home_class); object[6] = p(list); list[1] = p(storage); storage[4] = p(other_class);
    std::thread([] {
        bool open = false; uint32_t message[4]{};
        for (;; Sleep(20)) {
            if (home && !open) {
                call(0x44CCEE0, {HOME, p(object)}); u32(list, 0x10, 0); call(0x44CC860, {p(object) + 0x30});
                const int n = apps; std::memset(&storage[5], 0, 16 * 8);
                for (int i = 0; i < n; ++i) { items[i][0] = p(item_class); items[i][1] = 0x1000u + uint32_t(i); items[i][2] = 0x77; wrappers[i][0] = p(wrapper_class); wrappers[i][1] = p(items[i]); wrappers[i][2] = 5; storage[5 + i] = p(wrappers[i]); }
                u32(storage, 8, uint32_t(n)); u32(storage, 0xC, 16); u32(list, 0x10, uint32_t(n));
                call(0x37589B0, {0x12345678, 1}); call(0x37589B0, {0xA7853678, 1, 2}); open = true;
            } else if (!home && open) { call(0x44CE460, {p(object)}); open = false; }
            if (open) call(0x44CCBA0, {CHANNEL, p(message)});
        }
    }).detach();
}
}  // namespace fake_phone
