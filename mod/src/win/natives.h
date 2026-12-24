// The phone's script calls on the Windows ports, for ../grid.h: what PengVIn's native_watch gives on Linux.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The way is PandaMart's (github.com/Leejangh/PandaMart, v6.6, GPL-3.0-or-later), whose DLL does the same in the same place:
// how GTA's image is found is crates/phonemod-hle/src/title.rs, the calls and where they are is apps/larp/src/shopphonepage.rs,
// phonegrid.rs and shop.rs, with first bytes from VISE's table (github.com/letilav0/VISE, MIT, Copyright (c) 2026 letilav0).
// They are only listened to: each goes on to the game as it was. Where VISE is, it has these calls to itself.
#pragma once
#include <windows.h>
#include <psapi.h>
#include "MinHook.h"
#include "../pengvin_abi.h"
#include <atomic>
#include <cstring>
#include <functional>
#include <string>

namespace natives {
constexpr uint32_t BUILD = 1794606036;       // the time stamp of 1.0.2.1, which the places are for
struct Context { uint64_t* args; uint64_t* results; int32_t argc; uint32_t reserved; };
using Handler = void(WINAPI*)(Context*);
struct Call { uint64_t hash; uint32_t at; uint8_t length, begins[16]; };
constexpr int CALLS = 5;
constexpr Call CALL[CALLS] = {
    {0xA6F162820AC173A1, 0x44CCEE0, 0, {}},                                                                                     // a screen opens
    {0x74EC2C525D399F5C, 0x44CE460, 0, {}},                                                                                     // and closes
    {0xE8F92156D811AA3F, 0x44CC860, 15, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x28}},        // a list is emptied
    {0x2383CE86E9D52467, 0x37589B0, 16, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x44}},  // a text is made
    {0x0D8086C86FDC8EFC, 0x44CCBA0, 0, {}}};                                                                                    // a message is asked for
inline std::function<void(const std::string&)> say = [](const std::string&) {};
inline uintptr_t title = 0;
inline Handler original[CALLS]{};
inline NativeWatch watcher[CALLS]{};
inline std::atomic<bool> watched[CALLS]{};

// false, never a fault
inline bool read(uintptr_t at, uint8_t* to, size_t n) { SIZE_T got = 0; return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(at), to, n, &got) && got == n; }
template <class T> T value(uintptr_t at) { T v{}; read(at, reinterpret_cast<uint8_t*>(&v), sizeof v); return v; }

// An Xbox title of 64 MB or more: a section named .xbld.
inline bool is_title(uintptr_t base) {
    if (value<uint16_t>(base) != 0x5A4D) return false;
    const uintptr_t pe = base + value<uint32_t>(base + 0x3C);
    if (value<uint32_t>(pe) != 0x4550 || value<uint16_t>(pe + 24) != 0x20B || value<uint32_t>(pe + 24 + 56) < 64u << 20) return false;
    const uintptr_t sections = pe + 24 + value<uint16_t>(pe + 20);
    for (uint32_t i = 0; i < value<uint16_t>(pe + 6) && i < 96; ++i) { char name[8]; if (read(sections + i * 40, reinterpret_cast<uint8_t*>(name), 8) && !std::memcmp(name, ".xbld", 5)) return true; }
    return false;
}
inline uintptr_t find_title() {
    HMODULE all[1024];
    DWORD bytes = 0;
    if (EnumProcessModules(GetCurrentProcess(), all, sizeof all, &bytes))
        for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 1024; ++i) if (is_title(reinterpret_cast<uintptr_t>(all[i]))) return reinterpret_cast<uintptr_t>(all[i]);
    MEMORY_BASIC_INFORMATION m{};               // a port that puts it there by hand
    for (uintptr_t at = 0x10000; at < 0x7FFFFFFF0000 && VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof m); at = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize)
        if (m.BaseAddress == m.AllocationBase && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && is_title(reinterpret_cast<uintptr_t>(m.BaseAddress))) return reinterpret_cast<uintptr_t>(m.BaseAddress);
    return 0;
}

template <int I> void WINAPI ours(Context* c) {
    const bool heard = watched[I].load(std::memory_order_acquire) && c && c->args && c->argc > 0;
    const uint32_t n = heard ? uint32_t(c->argc) : 0;
    if (heard) watcher[I].before(watcher[I].user, CALL[I].hash, c->args, n, c->results);
    original[I](c);
    if (heard) watcher[I].after(watcher[I].user, CALL[I].hash, c->args, n, c->results);
}
constexpr Handler OURS[CALLS] = {ours<0>, ours<1>, ours<2>, ours<3>, ours<4>};

inline bool is_known() { return title && value<uint32_t>(title + value<uint32_t>(title + 0x3C) + 8) == BUILD; }
// All five or none.
inline bool install() {
    static int done = 0;                        // 1: they are in, -1: they can't be
    if (done) return done > 0;
    done = -1;
    if (!is_known()) return false;
    for (const Call& c : CALL) {                // another mod may have been here first: then there is a jump, and that is followed
        uint8_t b[16]{};
        if (!read(title + c.at, b, sizeof b) || (c.length && b[0] != 0xE9 && std::memcmp(b, c.begins, c.length))) return false;
    }
    if (const MH_STATUS e = MH_Initialize(); e != MH_OK && e != MH_ERROR_ALREADY_INITIALIZED) return false;
    MH_STATUS e = MH_OK;
    int made = 0;
    const auto at = [](int i) { return reinterpret_cast<void*>(title + CALL[i].at); };
    for (; made < CALLS && e == MH_OK; ++made) e = MH_CreateHook(at(made), reinterpret_cast<void*>(OURS[made]), reinterpret_cast<void**>(&original[made]));
    for (int i = 0; i < CALLS && e == MH_OK; ++i) e = MH_QueueEnableHook(at(i));
    if (e == MH_OK) e = MH_ApplyQueued();
    say(std::string("the phone's calls: ") + MH_StatusToString(e));
    if (e != MH_OK) { for (int i = 0; i < made; ++i) { MH_DisableHook(at(i)); MH_RemoveHook(at(i)); } return false; }
    done = 1;
    return true;
}
inline uint64_t watch(uintptr_t, const NativeWatch* w) {
    if (!w || !install()) return 0;
    for (int i = 0; i < CALLS; ++i) if (CALL[i].hash == w->hash) { watcher[i] = *w; watched[i].store(true, std::memory_order_release); return uint64_t(i) + 1; }
    return 0;
}
}  // namespace natives
