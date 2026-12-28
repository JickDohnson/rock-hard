// The mod's settings, for the tab "In the title" in Rock Hard's own settings. PengVIn keeps them and shows them in GTA's menu as well,
// but that one takes the controls only while Rock Hard is closed. SPDX-License-Identifier: GPL-3.0-or-later
//
// PengVIn saves each change, and calls the setting's own function for it, so both menus stay the same.
#pragma once
#include "pengvin_abi.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class Settings {
    enum Kind { BOOL, INT, CHOICE };
    struct One { uint32_t id; Kind kind; std::string key, label, about; int64_t min, max, step; std::vector<std::string> options; };
    const Host* host = nullptr;
    std::vector<One> all;                            // filled while the mod loads, only read after that
    std::mutex mx;                                   // guards wishes
    std::map<std::string, int64_t> wishes;           // the newest of each: a slider that is dragged sends many

    static std::string str(Utf8 s) { return {reinterpret_cast<const char*>(s.data), s.len}; }
    static std::string quoted(const std::string& t) { std::string o = "\""; for (const char c : t) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; }
    int64_t value(const One& s) const {
        const auto& c = host->config;
        return s.kind == BOOL ? c.get_bool(c.ctx, s.id) : s.kind == INT ? c.get_int(c.ctx, s.id) : int64_t(c.get_choice(c.ctx, s.id));
    }

public:
    // As PengVIn's own functions. offered: also in Rock Hard.
    void start(const Host* h) { host = h; }
    uint32_t add_bool(Utf8 key, Utf8 label, Utf8 about, bool usual, void (*f)(uintptr_t, uint32_t, bool), bool offered = true) {
        const uint32_t id = host->config.register_bool(host->config.ctx, key, label, about, usual, f, 0);
        if (id && offered) all.push_back({id, BOOL, str(key), str(label), str(about), 0, 1, 1, {}});
        return id;
    }
    uint32_t add_int(Utf8 key, Utf8 label, Utf8 about, int64_t usual, int64_t min, int64_t max, int64_t step, void (*f)(uintptr_t, uint32_t, int64_t)) {
        const uint32_t id = host->config.register_int(host->config.ctx, key, label, about, usual, min, max, step, f, 0);
        if (id) all.push_back({id, INT, str(key), str(label), str(about), min, max, step, {}});
        return id;
    }
    uint32_t add_choice(Utf8 key, Utf8 label, Utf8 about, const Utf8* options, size_t n, uint32_t usual, void (*f)(uintptr_t, uint32_t, uint32_t)) {
        const uint32_t id = host->config.register_choice(host->config.ctx, key, label, about, options, n, usual, f, 0);
        if (id) { all.push_back({id, CHOICE, str(key), str(label), str(about), 0, int64_t(n) - 1, 1, {}}); for (size_t i = 0; i < n; ++i) all.back().options.push_back(str(options[i])); }
        return id;
    }

    std::string list() const {                       // as JSON, for ui.js
        std::string t = "[";
        for (const One& s : all) {
            t += (t.size() > 1 ? ",{\"key\":" : "{\"key\":") + quoted(s.key) + ",\"label\":" + quoted(s.label) + ",\"about\":" + quoted(s.about)
               + ",\"kind\":" + (s.kind == BOOL ? "\"bool\"" : s.kind == INT ? "\"int\"" : "\"choice\"") + ",\"value\":" + std::to_string(value(s))
               + ",\"min\":" + std::to_string(s.min) + ",\"max\":" + std::to_string(s.max) + ",\"step\":" + std::to_string(s.step) + ",\"options\":[";
            for (size_t i = 0; i < s.options.size(); ++i) t += (i ? "," : "") + quoted(s.options[i]);
            t += "]}";
        }
        return t + "]";
    }
    // Any thread: the player set one, on Rock Hard's page. Only what is in the list counts.
    void wish(const std::string& key, int64_t v) {
        for (const One& s : all) if (s.key == key) { std::lock_guard l(mx); wishes[key] = std::clamp(v, s.min, s.max); return; }
    }
    // Script thread, every tick.
    void follow() {
        std::map<std::string, int64_t> now;
        { std::lock_guard l(mx); if (wishes.empty()) return; now.swap(wishes); }
        const auto& c = host->config;
        for (const One& s : all) if (const auto i = now.find(s.key); i != now.end() && i->second != value(s)) {
            if (s.kind == BOOL) c.set_bool(c.ctx, s.id, i->second != 0);
            else if (s.kind == INT) c.set_int(c.ctx, s.id, i->second);
            else c.set_choice(c.ctx, s.id, uint32_t(i->second));
        }
    }
};
