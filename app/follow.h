// Where GTA's window is, from KDE's window manager: a Wayland program is not told where another's window is. KWin runs
// small scripts, though, and one of those can say so, over D-Bus, each time it moves, changes size or monitor.
// Nothing is left behind: the script is taken out again when the game ends. Just enough D-Bus for that is written
// out here, so that nothing has to be installed.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

struct Spot { int x = 0, y = 0, w = 0, h = 0, screen_x = 0, screen_y = 0, screen_w = 0, screen_h = 0; };   // the window's inside, and its monitor

class Follow {
    int fd = -1;
    std::string in, me, room, plugin;
    uint32_t serial = 0;
    std::function<void(const Spot&)> moved;

    static void pad(std::string& s, size_t to) { while (s.size() % to) s.push_back('\0'); }
    static void u32(std::string& s, uint32_t v) { pad(s, 4); s.append(reinterpret_cast<const char*>(&v), 4); }
    static void str(std::string& s, const std::string& v) { u32(s, uint32_t(v.size())); s += v; s.push_back('\0'); }
    static void field(std::string& s, uint8_t code, char type, const std::string& v) {
        pad(s, 8); s.push_back(char(code)); s.push_back(1); s.push_back(type); s.push_back('\0');
        if (type == 'g') { s.push_back(char(v.size())); s += v; s.push_back('\0'); } else str(s, v);
    }
    struct Message { uint8_t type = 0; uint32_t serial = 0, reply_to = 0; std::string member, sender, body; };

    void send(uint8_t type, const std::vector<std::pair<uint8_t, std::string>>& fields, uint32_t reply_to, const std::string& body) {
        std::string f;
        for (const auto& [code, v] : fields) field(f, code, code == 1 ? 'o' : code == 8 ? 'g' : 's', v);
        if (reply_to) { pad(f, 8); f += std::string("\x05\x01u\0", 4); u32(f, reply_to); }
        std::string m = std::string("l") + char(type) + char(0) + char(1);
        u32(m, uint32_t(body.size())); u32(m, ++serial); u32(m, uint32_t(f.size())); m += f; pad(m, 8); m += body;
        for (size_t at = 0; at < m.size();) { const ssize_t n = ::send(fd, m.data() + at, m.size() - at, MSG_NOSIGNAL); if (n <= 0) return; at += size_t(n); }
    }
    static uint32_t at32(const std::string& s, size_t at) { uint32_t v = 0; if (at + 4 <= s.size()) std::memcpy(&v, s.data() + at, 4); return v; }
    bool next(Message& m) {                          // takes a whole message off `in`
        if (in.size() < 16 || in[0] != 'l') return false;
        const size_t body = at32(in, 4), fields = at32(in, 12), head = (16 + fields + 7) / 8 * 8;
        if (in.size() < head + body) return false;
        m = {}; m.type = uint8_t(in[1]); m.serial = at32(in, 8); m.body = in.substr(head, body);
        for (size_t at = 16; at + 4 < 16 + fields;) {
            at = (at + 7) / 8 * 8;
            const uint8_t code = uint8_t(in[at]), len = uint8_t(in[at + 1]); const char type = in[at + 2];
            at += 2 + size_t(len) + 1;
            if (type == 'u') { at = (at + 3) / 4 * 4; if (code == 5) m.reply_to = at32(in, at); at += 4; }
            else if (type == 's' || type == 'o') { at = (at + 3) / 4 * 4; const uint32_t n = at32(in, at); if (at + 4 + n > in.size()) break; const std::string v = in.substr(at + 4, n); if (code == 3) m.member = v; if (code == 7) m.sender = v; at += 4 + size_t(n) + 1; }
            else if (type == 'g') at += 1 + size_t(uint8_t(in[at])) + 1;
            else break;
        }
        in.erase(0, head + body);
        return true;
    }
    bool more(int ms) {
        pollfd p{fd, POLLIN, 0};
        if (poll(&p, 1, ms) <= 0) return false;
        char buf[8192]; const ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0) { ::close(fd); fd = -1; return false; }
        in.append(buf, size_t(n));
        return true;
    }
    // Calls and waits for the answer. False on an error or none.
    bool call(const std::string& to, const std::string& path, const std::string& face, const std::string& what, const std::string& kinds, const std::string& body, std::string* out = nullptr) {
        std::vector<std::pair<uint8_t, std::string>> f{{1, path}, {2, face}, {3, what}, {6, to}};
        if (!kinds.empty()) f.push_back({8, kinds});
        send(1, f, 0, body);
        const uint32_t mine = serial;
        for (int tries = 0; tries < 40 && fd >= 0; ++tries) {
            Message m;
            while (next(m)) {
                if (m.reply_to == mine) { if (out) *out = m.body; return m.type == 2; }
                heard(m);
            }
            more(50);
        }
        return false;
    }
    void heard(const Message& m) {
        if (m.type != 1) return;
        if (m.member == "window") {
            const std::string s = m.body.size() > 4 ? m.body.substr(4, at32(m.body, 0)) : "";
            double v[8];
            if (std::sscanf(s.c_str(), "%lf %lf %lf %lf %lf %lf %lf %lf", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) == 8) {
                Spot p; int* to[] = {&p.x, &p.y, &p.w, &p.h, &p.screen_x, &p.screen_y, &p.screen_w, &p.screen_h};
                for (int i = 0; i < 8; ++i) *to[i] = int(v[i] < 0 ? v[i] - 0.5 : v[i] + 0.5);
                if (p.w > 0 && p.h > 0) moved(p);
            }
        }
        send(2, {{6, m.sender}}, m.serial, "");
    }
    static int bus() {
        const char *a = std::getenv("DBUS_SESSION_BUS_ADDRESS"), *r = std::getenv("XDG_RUNTIME_DIR");
        std::string s = a ? a : "", path; bool abstract = false;
        if (const size_t i = s.find("unix:path="); i != s.npos) path = s.substr(i + 10); else if (const size_t j = s.find("unix:abstract="); j != s.npos) { path = s.substr(j + 14); abstract = true; }
        else if (r) path = std::string(r) + "/bus";
        path = path.substr(0, path.find_first_of(",;"));
        sockaddr_un u{}; u.sun_family = AF_UNIX;
        if (path.empty() || path.size() + 1 >= sizeof u.sun_path) return -1;
        std::memcpy(u.sun_path + abstract, path.data(), path.size());
        const int f = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        const socklen_t n = socklen_t(offsetof(sockaddr_un, sun_path) + path.size() + 1);
        if (f >= 0 && connect(f, reinterpret_cast<sockaddr*>(&u), n) == 0) return f;
        if (f >= 0) ::close(f);
        return -1;
    }

public:
    int socket_fd() const { return fd; }

    // pid: GTA's. folder: one of ours, for the script. False where there is no KWin.
    bool start(int pid, const std::string& folder, std::function<void(const Spot&)> tell) {
        moved = std::move(tell); room = folder;
        if ((fd = bus()) < 0) return false;
        std::string hello = std::string("\0", 1) + "AUTH EXTERNAL ", hex;
        for (const char c : std::to_string(getuid())) { char h[3]; std::snprintf(h, sizeof h, "%02x", c); hex += h; }
        hello += hex + "\r\n";
        if (::send(fd, hello.data(), hello.size(), MSG_NOSIGNAL) < 0) return false;
        for (int i = 0; i < 20 && in.find("\r\n") == in.npos && fd >= 0; ++i) more(100);
        if (in.compare(0, 2, "OK")) return false;
        in.clear();
        if (::send(fd, "BEGIN\r\n", 7, MSG_NOSIGNAL) < 0) return false;
        std::string out;
        if (!call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "Hello", "", "", &out) || out.size() < 5) return false;
        me = out.substr(4, at32(out, 0));
        plugin = "rock-hard-" + std::to_string(getpid());
        const std::string file = room + "/follow.js";
        FILE* f = std::fopen(file.c_str(), "w");
        if (!f) return false;
        // The window of that program, or, if the number means nothing here, the one PengVIn names so.
        std::fprintf(f, "const pid = %d, to = \"%s\";\n%s", pid, me.c_str(), R"(
let mine = null;
function tell() {
    if (!mine || !mine.output) return;
    const g = mine.clientGeometry, o = mine.output.geometry;
    callDBus(to, "/", "org.rockhard", "window", [g.x, g.y, g.width, g.height, o.x, o.y, o.width, o.height].join(" "));
}
function take(w) {
    if (!w || mine || !(w.pid === pid || w.resourceClass === "pengvin-title") || w.clientGeometry.width < 100) return;
    mine = w;
    for (const s of [w.frameGeometryChanged, w.clientGeometryChanged, w.outputChanged, w.fullScreenChanged]) if (s) s.connect(tell);
    w.closed.connect(() => { mine = null; });
    tell();
}
workspace.windowList().filter((w) => w.pid === pid).forEach(take);
workspace.windowList().forEach(take);
workspace.windowAdded.connect(take);
workspace.screensChanged.connect(tell);
)");
        std::fclose(f);
        std::string body; str(body, file); str(body, plugin);
        if (!call("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "loadScript", "ss", body, &out)) return false;
        const int id = int(at32(out, 0));
        return id >= 0 && call("org.kde.KWin", "/Scripting/Script" + std::to_string(id), "org.kde.kwin.Script", "run", "", "");
    }
    void listen() { if (fd < 0 || !more(0)) return; Message m; while (next(m)) heard(m); }
    void stop() {
        if (fd < 0) return;
        std::string body; str(body, plugin);
        if (!me.empty()) call("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", "unloadScript", "s", body);
        if (fd >= 0) ::close(fd);
        fd = -1; unlink((room + "/follow.js").c_str());
    }
};
