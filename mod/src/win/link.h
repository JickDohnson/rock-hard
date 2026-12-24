// The game's program on Windows: starts it, and talks to it. SPDX-License-Identifier: GPL-3.0-or-later
// Electron can't read what comes in on its standard input there, so it is three named pipes: lines to it, lines from it,
// and its pictures. Their names can't be guessed, and only the program that was started here may open them.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace win {
inline std::wstring wide(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
inline std::string narrow(const std::wstring& w) {
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
inline std::wstring quoted(const std::wstring& a) {     // as programs take their command line apart
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; continue; }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    return out.append(slashes * 2, L'\\') + L"\"";
}

class Link {
public:
    enum { TO = 0, FROM = 1, PICTURES = 2 };
    // 0, or Windows' error. The program's pid goes to pid.
    DWORD start(const std::string& exe, const std::vector<std::string>& args, DWORD& pid) {
        stop();
        if (before) { WaitForSingleObject(before, 2000); CloseHandle(before); before = nullptr; }   // both would keep their songs in one place
        quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BYTE random[16]{};
        BCryptGenRandom(nullptr, random, sizeof random, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        std::wstring name = L"\\\\.\\pipe\\rock-hard-";
        for (BYTE b : random) { wchar_t t[3]; swprintf(t, 3, L"%02x", b); name += t; }
        static constexpr const wchar_t* END[3] = {L"-in", L"-out", L"-pictures"};
        for (int i = 0; i < 3; ++i) {
            // Both ways, though each is used in one: Node hangs up on a pipe that it can't also read.
            pipe[i] = CreateNamedPipeW((name + END[i]).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                       PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, i == PICTURES ? 1 << 23 : 1 << 16, 0, nullptr);
            if (pipe[i] == INVALID_HANDLE_VALUE) { const DWORD e = GetLastError(); stop(); return e; }
            ready[i] = false;
        }
        std::wstring line = quoted(wide(exe));
        for (const auto& a : args) line += L" " + quoted(wide(a));
        line += L" " + quoted(L"--rh-pipe=" + name);
        SetEnvironmentVariableW(L"ELECTRON_RUN_AS_NODE", nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        const std::wstring folder = wide(exe.substr(0, exe.find_last_of("\\/")));
        if (!CreateProcessW(wide(exe).c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, folder.c_str(), &si, &pi)) { const DWORD e = GetLastError(); stop(); return e; }
        job = CreateJobObjectW(nullptr, nullptr);       // it ends with GTA, however that ends
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        id = pid = pi.dwProcessId;
        closing = false;
        writer = std::thread([this] { write_loop(); });
        return 0;
    }
    // Never waits. A program that stopped listening must not hold up the game's input.
    void send(const std::string& s) {
        std::lock_guard l(mx);
        if (closing || !process || waiting > 1 << 18) return;
        queue.push_back(s);
        waiting += s.size();
        more.notify_one();
    }
    // Waits for something. 0 or less: it is over.
    int64_t read(int which, void* to, size_t n) {
        if (!connect(which)) return -1;
        OVERLAPPED o{};
        o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD got = 0;
        BOOL ok = ReadFile(pipe[which], to, DWORD(std::min<size_t>(n, 1 << 22)), nullptr, &o);
        ok = finish(which, ok, o, got);
        CloseHandle(o.hEvent);
        return ok ? int64_t(got) : -1;
    }
    void hang_up() {                        // whoever reads hears that it is over
        { std::lock_guard l(mx); closing = true; more.notify_one(); }
        if (quit) SetEvent(quit);
    }
    // After whoever reads has stopped. The program quits by itself when its input ends. If it doesn't, it is ended.
    void stop() {
        hang_up();
        if (writer.joinable()) writer.join();
        for (HANDLE& p : pipe) { if (p != INVALID_HANDLE_VALUE) CloseHandle(p); p = INVALID_HANDLE_VALUE; }
        if (process) {
            if (before) CloseHandle(before);
            DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &before, 0, FALSE, DUPLICATE_SAME_ACCESS);
            std::thread([p = process, j = job] { if (WaitForSingleObject(p, 1500) != WAIT_OBJECT_0) TerminateJobObject(j, 0); CloseHandle(p); CloseHandle(j); }).detach();
        }
        process = job = nullptr;
        if (quit) CloseHandle(quit);
        quit = nullptr;
        std::lock_guard l(mx);
        queue.clear();
        waiting = 0;
    }
    // GTA fills the card and the processor, and its port's threads go before a usual program's. A song's pictures are
    // little work, but each is for one of GTA's frames and worth nothing after it. So all of the program's processes go
    // a step ahead, on the processor and on the card, and Windows doesn't slow them for having no window in front.
    // Again now and then, as new ones may have come. Returns how many it could do it for.
    int hurry(bool on) {
        if (!job) return 0;
        struct { JOBOBJECT_BASIC_PROCESS_ID_LIST list; ULONG_PTR more[31]; } ids{};
        if (!QueryInformationJobObject(job, JobObjectBasicProcessIdList, &ids, sizeof ids, nullptr) && GetLastError() != ERROR_MORE_DATA) return 0;
        // A documented call of gdi32 (d3dkmthk.h). 2 is normal, 3 a step above.
        static const auto on_card = reinterpret_cast<LONG(WINAPI*)(HANDLE, int)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTSetProcessSchedulingPriorityClass")));
        int done = 0;
        for (DWORD i = 0; i < ids.list.NumberOfProcessIdsInList; ++i) {
            const HANDLE p = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(ids.list.ProcessIdList[i]));
            if (!p) continue;
            const bool cpu = SetPriorityClass(p, on ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
            const bool card = on_card && on_card(p, on ? 3 : 2) >= 0;
            PROCESS_POWER_THROTTLING_STATE t{PROCESS_POWER_THROTTLING_CURRENT_VERSION, on ? 5u : 0u, 0};   // 1: speed, 4: timers. Both kept as asked for
            SetProcessInformation(p, ProcessPowerThrottling, &t, sizeof t);
            done += cpu && card;
            CloseHandle(p);
        }
        return done;
    }
    DWORD exit_code() const { DWORD c = 0; return process && GetExitCodeProcess(process, &c) ? c : 0; }

private:
    HANDLE pipe[3] = {INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE}, process = nullptr, job = nullptr, quit = nullptr, before = nullptr;
    bool ready[3]{};
    DWORD id = 0;
    std::mutex mx;
    std::condition_variable more;
    std::deque<std::string> queue;
    size_t waiting = 0;
    bool closing = true;
    std::thread writer;

    bool finish(int which, BOOL ok, OVERLAPPED& o, DWORD& got) {
        if (!ok && GetLastError() != ERROR_IO_PENDING) return false;
        const HANDLE wait[3] = {o.hEvent, process, quit};
        const DWORD w = WaitForMultipleObjects(3, wait, FALSE, INFINITE);
        if (w != WAIT_OBJECT_0 && !(w == WAIT_OBJECT_0 + 1 && GetOverlappedResult(pipe[which], &o, &got, FALSE))) { CancelIoEx(pipe[which], &o); GetOverlappedResult(pipe[which], &o, &got, TRUE); return false; }
        return GetOverlappedResult(pipe[which], &o, &got, FALSE);
    }
    bool connect(int which) {
        if (ready[which]) return true;
        if (pipe[which] == INVALID_HANDLE_VALUE) return false;
        OVERLAPPED o{};
        o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD got = 0;
        const BOOL now = ConnectNamedPipe(pipe[which], &o);
        const bool ok = now || GetLastError() == ERROR_PIPE_CONNECTED || finish(which, FALSE, o, got);
        CloseHandle(o.hEvent);
        ULONG who = 0;
        if (!ok || !GetNamedPipeClientProcessId(pipe[which], &who) || who != id) return false;
        return ready[which] = true;
    }
    void write_loop() {
        const bool there = connect(TO);
        std::unique_lock l(mx);
        while (there) {
            more.wait(l, [this] { return closing || !queue.empty(); });
            if (queue.empty()) return;      // closing, and all is said
            std::string all;
            for (auto& s : queue) all += s;
            queue.clear();
            waiting = 0;
            l.unlock();
            OVERLAPPED o{};
            o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            DWORD got = 0;
            const BOOL ok = WriteFile(pipe[TO], all.data(), DWORD(all.size()), nullptr, &o);
            const bool done = finish(TO, ok, o, got);
            CloseHandle(o.hEvent);
            l.lock();
            if (!done) return;
        }
    }
};
}  // namespace win
