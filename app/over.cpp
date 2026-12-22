// Starts Rock Hard over GTA, on a Wayland desktop.
//
// A normal Wayland window can't put itself on top or stay out of the keyboard's way. A layer surface can: it is what
// panels and on-screen displays are (wlr-layer-shell: KDE, Sway, Hyprland and others). Electron only knows normal
// windows, so this program sits between it and the desktop and passes everything on as it is, except that its
// window (xdg_wm_base, xdg_surface, xdg_toplevel) becomes a layer surface: in the overlay layer, over all of
// the monitor, without keyboard or mouse. It is see-through where the game isn't (glass.html). The interfaces take one another's place number for number.
//
// On KDE it also tells the game where GTA's window is (follow.h), on descriptor 4: "window <x> <y> <width> <height>"
// on that monitor, and "screen" when it is another monitor and the window has to be made anew.
//
//   over --rh-pid=<GTA's> [--rh-screen=<monitor, 1 on; 0 is the fastest>] [what rock-hard gets]
// The monitor counts only where GTA's window can't be followed: there it is taken to fill it.
// Without Wayland or a layer shell, rock-hard gets an X11 window instead, on top, but at the slowest monitor's speed.
#include "follow.h"
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <map>
#include <poll.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
using Words = std::vector<uint32_t>;                 // a message's arguments

struct Link {                                        // one side: bytes and file descriptors both ways
    int fd = -1;
    std::string in, out;
    std::deque<int> out_fds;

    bool read_into(std::deque<int>& fds) {
        char buf[16384], ctl[CMSG_SPACE(28 * sizeof(int))];
        iovec io{buf, sizeof buf};
        msghdr m{}; m.msg_iov = &io; m.msg_iovlen = 1; m.msg_control = ctl; m.msg_controllen = sizeof ctl;
        const ssize_t n = recvmsg(fd, &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (n < 0) return errno == EAGAIN || errno == EINTR;
        for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
                for (size_t i = 0; i < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++i) { int f; std::memcpy(&f, CMSG_DATA(c) + i * sizeof f, sizeof f); fds.push_back(f); }
        in.append(buf, size_t(n));
        return n > 0;
    }
    bool flush() {
        while (!out.empty()) {
            char ctl[CMSG_SPACE(28 * sizeof(int))];
            iovec io{out.data(), std::min<size_t>(out.size(), 16384)};
            msghdr m{}; m.msg_iov = &io; m.msg_iovlen = 1;
            const size_t k = std::min<size_t>(out_fds.size(), 28);
            if (k) {
                m.msg_control = ctl; m.msg_controllen = CMSG_SPACE(k * sizeof(int));
                cmsghdr* c = CMSG_FIRSTHDR(&m);
                c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(k * sizeof(int));
                for (size_t i = 0; i < k; ++i) std::memcpy(CMSG_DATA(c) + i * sizeof(int), &out_fds[i], sizeof(int));
            }
            const ssize_t n = sendmsg(fd, &m, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (n < 0) return errno == EAGAIN || errno == EINTR;
            for (size_t i = 0; i < k; ++i) { ::close(out_fds.front()); out_fds.pop_front(); }
            out.erase(0, size_t(n));
        }
        return true;
    }
    void put(uint32_t id, uint32_t op, const Words& w) {
        const uint32_t head[2] = {id, uint32_t((8 + w.size() * 4) << 16) | op};
        out.append(reinterpret_cast<const char*>(head), 8);
        out.append(reinterpret_cast<const char*>(w.data()), w.size() * 4);
    }
};

void add(Words& w, const std::string& s) {           // a string argument: length with its NUL, bytes, padding
    const size_t at = w.size();
    w.push_back(uint32_t(s.size() + 1));
    w.resize(at + 1 + (s.size() + 4) / 4, 0);
    std::memcpy(&w[at + 1], s.data(), s.size());
}
std::string text(const Words& w, size_t at) {
    if (at >= w.size() || !w[at] || at + 1 + (w[at] + 3) / 4 > w.size()) return {};
    return {reinterpret_cast<const char*>(&w[at + 1]), w[at] - 1};
}
// Takes the first whole message off `in`. False when there is none.
bool take(std::string& in, uint32_t& id, uint32_t& op, Words& w) {
    if (in.size() < 8) return false;
    uint32_t head[2]; std::memcpy(head, in.data(), 8);
    const size_t size = head[1] >> 16;
    if (size < 8 || size % 4 || in.size() < size) return false;
    id = head[0]; op = head[1] & 0xffff;
    w.resize((size - 8) / 4);
    std::memcpy(w.data(), in.data() + 8, size - 8);
    in.erase(0, size);
    return true;
}

int connect_to(const std::string& path) {
    sockaddr_un a{}; a.sun_family = AF_UNIX;
    if (path.size() >= sizeof a.sun_path) return -1;
    std::memcpy(a.sun_path, path.c_str(), path.size());
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) return fd;
    if (fd >= 0) ::close(fd);
    return -1;
}

// What the desktop has: its layer shell, and the fastest monitor. A global's number is the same for every program.
struct Screen { uint32_t name; int x, y; };
struct Desktop { uint32_t shell = 0, shell_version = 0, output = 0, width = 0, height = 0; std::vector<Screen> screens; };
struct Shared { volatile int known, x, y; };           // the monitor GTA is on, for the processes in between
Desktop look(int fd, uint32_t screen) {
    Desktop d;
    Link l; l.fd = fd;
    std::map<uint32_t, uint32_t> outputs;            // our id → its number
    uint32_t next = 4, fastest = 0, seen = 0; int rounds = 0;
    l.put(1, 1, {2});                                // get_registry
    l.put(1, 0, {3});                                // sync: tells us when all globals have come
    std::deque<int> none;
    while (rounds < 2) {
        if (!l.flush()) break;
        pollfd p{fd, POLLIN, 0};
        if (poll(&p, 1, 3000) <= 0 || !l.read_into(none)) break;
        uint32_t id, op; Words w;
        while (take(l.in, id, op, w)) {
            if (id == 2 && op == 0) {
                const std::string what = text(w, 1); const uint32_t version = w.back();
                if (what == "zwlr_layer_shell_v1") { d.shell = w[0]; d.shell_version = std::min(version, 4u); }
                if (what == "wl_output") { Words b{w[0]}; add(b, what); b.push_back(1); b.push_back(next); outputs[next++] = w[0]; l.put(2, 0, b); }
            } else if (outputs.count(id) && outputs[id] && op == 0 && w.size() >= 2) d.screens.push_back({outputs[id], int(w[0]), int(w[1])});   // geometry
            else if (outputs.count(id) && op == 1 && w.size() >= 4 && w[0] & 1) {   // mode, in use
                if (++seen == screen) w[3] = ~0u;    // the one asked for beats any
                if (w[3] <= fastest) continue;
                fastest = w[3]; d.output = outputs[id]; d.width = w[1]; d.height = w[2];
            } else if (id == 3 && op == 0) { if (++rounds == 1) { l.put(1, 0, {next}); outputs[next++] = 0; } }
            else if (outputs.count(id) && !outputs[id] && op == 0) ++rounds;   // the second sync: the modes are in
        }
    }
    return d;
}

struct Between {
    Desktop desk;
    const Shared* gta;
    std::map<uint32_t, uint32_t> outputs;            // a monitor's number → the app's id for it
    Link app, desktop;
    enum Kind { REGISTRY, COMPOSITOR, SHELL, SURFACE, LAYER, TOP };
    struct Thing { Kind kind; uint32_t other; };     // LAYER: its toplevel; TOP: its layer; SURFACE: the empty region
    std::map<uint32_t, Thing> things;
    uint32_t compositor = 0;

    uint32_t output() {                              // the monitor GTA is on, or else the one looked up at the start
        uint32_t name = desk.output;
        if (gta->known) for (const Screen& s : desk.screens) if (s.x == gta->x && s.y == gta->y) name = s.name;
        return outputs.count(name) ? outputs[name] : 0;
    }


    bool is(uint32_t id, Kind k) const { const auto t = things.find(id); return t != things.end() && t->second.kind == k; }

    // Interfaces that want a normal window's objects, which there are none of.
    static bool hidden(const std::string& s) {
        for (const char* p : {"xdg_", "zxdg_decoration", "zxdg_exporter", "zxdg_importer", "zwlr_layer_shell", "gtk_shell", "org_kde_plasma", "org_kde_kwin_server_decoration", "org_kde_kwin_appmenu", "kde_"})
            if (s.rfind(p, 0) == 0 && s != "xdg_wm_base") return true;
        return false;
    }

    void from_app(uint32_t id, uint32_t op, Words& a) {
        if (id == 1 && op == 1 && a.size() == 1) things[a[0]] = {REGISTRY, 0};
        else if (is(id, REGISTRY) && op == 0 && a.size() >= 4) {
            const std::string what = text(a, 1); const uint32_t made = a.back();
            if (what == "wl_compositor") { compositor = made; things[made] = {COMPOSITOR, 0}; }
            if (what == "wl_output") outputs[a[0]] = made;
            if (what == "xdg_wm_base") {
                things[made] = {SHELL, 0};
                Words b{desk.shell}; add(b, "zwlr_layer_shell_v1"); b.push_back(desk.shell_version); b.push_back(made);
                return desktop.put(id, 0, b);
            }
        } else if (is(id, SHELL)) {
            if (op == 2 && a.size() == 2) {          // get_xdg_surface(new, surface) → get_layer_surface
                things[a[0]] = {LAYER, 0}; things[a[1]] = {SURFACE, 0};
                Words b{a[0], a[1], output(), 3}; add(b, "rock-hard");
                desktop.put(id, 0, b);
                desktop.put(a[0], 0, {0, 0});        // set_size: as large as the edges allow
                desktop.put(a[0], 1, {15});          // set_anchor: every edge
                desktop.put(a[0], 2, {uint32_t(-1)});  // over panels too
                desktop.put(a[0], 4, {0});           // no keyboard
                surface_of[a[0]] = a[1];
            } else if (op == 1 && !a.empty()) desktop.put(compositor, 1, {a[0]});   // a popup's place: never used, but its number is
            return;                                  // pong, destroy: nothing to say
        } else if (is(id, LAYER)) {
            if (op == 1 && !a.empty()) {             // get_toplevel(new): an empty region takes the number
                const uint32_t surface = surface_of[id];
                things[a[0]] = {TOP, id}; things[id].other = a[0];
                desktop.put(compositor, 1, {a[0]});
                things[surface] = {SURFACE, a[0]};
                desktop.put(surface, 5, {a[0]});     // no part of it takes the mouse
            } else if (op == 4) desktop.put(id, 6, a);   // ack_configure
            else if (op == 0) desktop.put(id, 7, {});    // destroy
            else if (op == 2 && !a.empty()) desktop.put(compositor, 1, {a[0]});
            return;
        } else if (is(id, TOP)) {
            if (op == 0) { desktop.put(id, 0, {}); if (is(things[id].other, LAYER)) things[things[id].other].other = 0; }
            return;                                  // titles, sizes, states
        } else if (is(id, SURFACE) && op == 5) {     // set_input_region: stays empty
            if (is(things[id].other, TOP)) return;
        }
        desktop.put(id, op, a);
    }

    void from_desktop(uint32_t id, uint32_t op, Words& a) {
        if (is(id, REGISTRY) && op == 0 && hidden(text(a, 1))) return;
        if (is(id, LAYER)) {
            const uint32_t top = things[id].other;
            if (op == 0 && a.size() == 3) {          // configure(serial, w, h) → the toplevel's (activated), then the surface's
                if (top) app.put(top, 0, {a[1], a[2], 4, 4});
                app.put(id, 0, {a[0]});
            } else if (op == 1 && top) app.put(top, 1, {});   // closed
            return;
        }
        app.put(id, op, a);
        if (id == 1 && op == 1 && a.size() == 1) { things.erase(a[0]); surface_of.erase(a[0]); }   // the number is free again
    }

    void run() {
        uint32_t id, op; Words a;
        for (;;) {
            if (!app.flush() || !desktop.flush()) return;
            pollfd p[2] = {{app.fd, short(POLLIN | (app.out.empty() ? 0 : POLLOUT)), 0}, {desktop.fd, short(POLLIN | (desktop.out.empty() ? 0 : POLLOUT)), 0}};
            if (poll(p, 2, -1) < 0 && errno != EINTR) return;
            if (p[0].revents & (POLLIN | POLLHUP)) { if (!app.read_into(desktop.out_fds)) return; while (take(app.in, id, op, a)) from_app(id, op, a); }
            if (p[1].revents & (POLLIN | POLLHUP)) { if (!desktop.read_into(app.out_fds)) { app.flush(); return; } while (take(desktop.in, id, op, a)) from_desktop(id, op, a); }
        }
    }
    std::map<uint32_t, uint32_t> surface_of;
};
}  // namespace

int main(int argc, char** argv) {
    std::string dir = argv[0];
    dir.erase(dir.rfind('/') == std::string::npos ? 0 : dir.rfind('/') + 1);
    const std::string program = dir + "rock-hard";
    int screen = 0, gta_pid = 0;
    std::vector<char*> args{const_cast<char*>(program.c_str())};
    for (int i = 1; i < argc; ++i) { args.push_back(argv[i]); if (!std::strncmp(argv[i], "--rh-screen=", 12)) screen = std::atoi(argv[i] + 12); if (!std::strncmp(argv[i], "--rh-pid=", 9)) gta_pid = std::atoi(argv[i] + 9); }
    char x11[] = "--ozone-platform=x11", wayland[] = "--ozone-platform=wayland";

    const char *name = std::getenv("WAYLAND_DISPLAY"), *runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::string path = !name || !*name ? "" : *name == '/' ? name : runtime ? std::string(runtime) + "/" + name : "";
    Desktop desk;
    if (const int fd = path.empty() ? -1 : connect_to(path); fd >= 0) { desk = look(fd, uint32_t(std::max(0, screen))); ::close(fd); }
    if (!desk.shell || !desk.height) {
        std::fprintf(stderr, "over: no layer shell on this desktop, using an X11 window\n");
        args.push_back(x11); args.push_back(nullptr);
        execv(program.c_str(), args.data());
        std::perror("over: rock-hard"); return 1;
    }

    char room[] = "/tmp/rock-hard-XXXXXX";
    if (!mkdtemp(room)) { std::perror("over: mkdtemp"); return 1; }
    const std::string door = std::string(room) + "/wayland";
    sockaddr_un a{}; a.sun_family = AF_UNIX; std::memcpy(a.sun_path, door.c_str(), door.size());
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0 || bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(listener, 4)) { std::perror("over: socket"); return 1; }

    int news[2] = {-1, -1};
    if (pipe2(news, O_CLOEXEC)) { std::perror("over: pipe"); return 1; }
    auto* gta = static_cast<Shared*>(mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    if (gta == MAP_FAILED) { std::perror("over: mmap"); return 1; }
    // Before the game starts, so that its window is made on the right monitor at once.
    Follow follow;
    Spot last;
    const auto tell = [&](const Spot& s) {
        char line[120];
        const bool other = gta->known && (gta->x != s.screen_x || gta->y != s.screen_y);
        gta->x = s.screen_x; gta->y = s.screen_y; gta->known = 1;
        const int n = std::snprintf(line, sizeof line, "%swindow %d %d %d %d\n", other ? "screen\n" : "", s.x - s.screen_x, s.y - s.screen_y, s.w, s.h);
        if (write(news[1], line, size_t(n)) != n) {}
        last = s;
    };
    if (!follow.start(gta_pid, room, tell)) std::fprintf(stderr, "over: no KWin to say where GTA's window is, it is taken to fill the monitor\n");

    const pid_t parent = getpid(), child = fork();
    if (child < 0) { std::perror("over: fork"); return 1; }
    if (!child) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);            // if this program is killed, so is the game
        if (getppid() != parent) _exit(1);
        setenv("WAYLAND_DISPLAY", door.c_str(), 1);
        unsetenv("WAYLAND_SOCKET");
        dup2(news[0], 4);
        args.push_back(wayland); args.push_back(nullptr);
        execv(program.c_str(), args.data());
        std::perror("over: rock-hard"); _exit(1);
    }
    ::close(news[0]);
    fcntl(news[1], F_SETFL, O_NONBLOCK);
    for (int fd : {0, 1, 3}) ::close(fd);            // the mod's ends are the game's alone
    signal(SIGPIPE, SIG_IGN);

    int status = 0;
    for (;;) {                                       // each connection gets a process of its own
        pollfd p[2] = {{listener, POLLIN, 0}, {follow.socket_fd(), POLLIN, 0}};
        poll(p, 2, 200);
        if (p[1].revents) follow.listen();
        if (p[0].revents & POLLIN) {
            const int client = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
            if (client >= 0 && !fork()) {
                prctl(PR_SET_PDEATHSIG, SIGTERM);
                Between b; b.desk = desk; b.gta = gta; b.app.fd = client; b.desktop.fd = connect_to(path);
                if (b.desktop.fd >= 0) b.run();
                _exit(0);
            }
            if (client >= 0) ::close(client);
        }
        for (pid_t gone; (gone = waitpid(-1, &status, WNOHANG)) > 0;) if (gone == child) {
            follow.stop(); unlink(door.c_str()); rmdir(room);
            return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
        }
    }
}
