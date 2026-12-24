// Stand-ins for what a Windows port has around GTA VI: its GameInput, ViceHook's scripts and VISE's phone.
// Compiled three times: -DGAMEINPUT, -DVICEHOOK, -DVISE.
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include "../../mod/src/pengvin_abi.h"
#define OUT extern "C" __declspec(dllexport)
#ifdef GAMEINPUT
struct Reading { void** table; std::atomic<int> refs{0}; uint64_t at = 0, n = 0; Pad pad{}; };
static std::mutex mx; static Reading ring[64]; static uint64_t newest = 0;
static HRESULT WINAPI none(void*) { return E_NOTIMPL; }
static ULONG WINAPI add(void* r) { return ULONG(++static_cast<Reading*>(r)->refs); }
static ULONG WINAPI drop(void* r) { return ULONG(--static_cast<Reading*>(r)->refs); }
static uint64_t WINAPI stamp(void* r) { return static_cast<Reading*>(r)->at; }
static uint32_t WINAPI count(void*) { return 1; }
static uint32_t WINAPI keys(void*, uint32_t, void*) { return 1; }
static bool WINAPI state(void* r, Pad* p) { *p = static_cast<Reading*>(r)->pad; return true; }
static void* rt[32]; static void* it[32]; static struct { void** table; } object;
static HRESULT give(uint64_t n, void** out) { Reading& r = ring[n % 64]; ++r.refs; *out = &r; return S_OK; }
static HRESULT WINAPI current(void*, uint32_t kind, void*, void** out) { std::lock_guard l(mx); *out = nullptr; if (!(kind & 0x40000)) return E_FAIL; return give(newest, out); }
static HRESULT WINAPI next(void*, void* from, uint32_t, void*, void** out) { std::lock_guard l(mx); *out = nullptr; const uint64_t n = static_cast<Reading*>(from)->n; return n < newest ? give(n + 1, out) : E_FAIL; }
static HRESULT WINAPI previous(void*, void* from, uint32_t, void*, void** out) { std::lock_guard l(mx); *out = nullptr; const uint64_t n = static_cast<Reading*>(from)->n; return n > 1 ? give(n - 1, out) : E_FAIL; }
static ULONG WINAPI one(void*) { return 1; }
OUT void fake_pad(const Pad* p) { std::lock_guard l(mx); ++newest; Reading& r = ring[newest % 64]; r.table = rt; r.n = newest; LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); r.at = uint64_t(double(c.QuadPart) * 1e6 / double(f.QuadPart)); r.pad = *p; }
OUT HRESULT GameInputCreate(void** out) {
    static std::once_flag once;
    std::call_once(once, [] {
        for (auto& t : rt) t = reinterpret_cast<void*>(&none); for (auto& t : it) t = reinterpret_cast<void*>(&none);
        rt[1] = reinterpret_cast<void*>(&add); rt[2] = reinterpret_cast<void*>(&drop); rt[5] = reinterpret_cast<void*>(&stamp); rt[14] = reinterpret_cast<void*>(&count); rt[15] = reinterpret_cast<void*>(&keys); rt[22] = reinterpret_cast<void*>(&state);
        it[1] = it[2] = reinterpret_cast<void*>(&one); it[4] = reinterpret_cast<void*>(&current); it[5] = reinterpret_cast<void*>(&next); it[6] = reinterpret_cast<void*>(&previous);
        object.table = it;
        const Pad p{}; fake_pad(&p);
    });
    *out = &object; return S_OK;
}
#elif defined VICEHOOK
OUT void scriptRegister(HMODULE, void (*f)()) { CreateThread(nullptr, 0, [](void* p) -> DWORD { Sleep(500); reinterpret_cast<void (*)()>(p)(); return 0; }, reinterpret_cast<void*>(f), 0, nullptr); }
OUT void scriptWait(DWORD ms) { Sleep(ms ? ms : 25); }
#else
static std::atomic<int> phone{0}, taps{0}, apps{0}; static std::atomic<bool> held{false};
static int32_t app_add(void*, const char* name, const char* label, uint64_t icon, uint32_t* id) { std::printf("VISE: app_add %s \"%s\" %llx\n", name, label, static_cast<unsigned long long>(icon)); ++apps; *id = 7; return 0; }
static int32_t is_open(void*, int32_t* o) { *o = phone; return 0; }
static int32_t app_poll(void*, uint32_t, uint32_t* o) { *o = uint32_t(taps.exchange(0)); return 0; }
static int32_t picture(void*, const char*, uint32_t w, uint32_t h, const uint8_t*, size_t, uint64_t* k) { std::printf("VISE: picture %u x %u\n", w, h); *k = 0x1234; return 0; }
static int32_t overlay(void*, uint32_t, int32_t on, const char*) { held = on; return 0; }
static int32_t notice(void*, int32_t, const char* title, const char* body, uint64_t, float, const char* const*, uint32_t, uint32_t*) { std::printf("VISE: message \"%s\" \"%s\"\n", title, body); return 0; }
OUT void fake_phone(int on) { phone = on; }
OUT void fake_tap() { taps = 1; }
OUT int __cdecl vise_core_get_gameui_api(void* out, uint32_t size) {
    static GameUi t{}; t.size = sizeof t; t.version = t.available = 1; t.status_to_page[1] = reinterpret_cast<void*>(&notice); t.app_add = app_add; t.is_open = is_open; t.app_poll = app_poll; t.picture_rgba = picture; t.overlay_set = overlay;
    std::memcpy(out, &t, size < sizeof t ? size : sizeof t); return 1;
}
#endif
