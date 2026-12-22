// Follows the phone's glass by the picture on it. The mod knows just what it laid there, and roughly where the glass
// was a moment ago, so it bends that picture a little this way and that until it lies on what GTA shows (inverse
// compositional image alignment). A phone doesn't bend, so it may only shift, turn and come closer: four parameters,
// from the tilt it was found with by its colour. Glare is broad and text is fine, so
// only the fine detail is compared, each place against its surroundings. For the pointer in the menus, where no colour can be shown.
#pragma once
#include "glass.h"
#include <array>

struct Align {
    using M = std::array<double, 9>;                 // from the picture, -1 to 1 both ways, to GTA's frame
    struct Level { int w = 0, h = 0; std::vector<float> t; std::vector<std::array<float, 8>> j; double H[8][8]{}; bool ok = false; };
    struct Page { Level level[2]; };                 // a picture made ready: coarse, then fine

    static M times(const M& a, const M& b) { M r{}; for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) r[size_t(i * 3 + j)] += a[size_t(i * 3 + k)] * b[size_t(k * 3 + j)]; return r; }
    static M turned(const M& f) {
        M r{f[4] * f[8] - f[5] * f[7], f[2] * f[7] - f[1] * f[8], f[1] * f[5] - f[2] * f[4], f[5] * f[6] - f[3] * f[8], f[0] * f[8] - f[2] * f[6], f[2] * f[3] - f[0] * f[5], f[3] * f[7] - f[4] * f[6], f[1] * f[6] - f[0] * f[7], f[0] * f[4] - f[1] * f[3]};
        const double d = f[0] * r[0] + f[1] * r[3] + f[2] * r[6]; for (double& v : r) v /= d; return r;
    }
    static Point at(const M& m, double u, double v) { const double w = m[6] * u + m[7] * v + m[8]; return {(m[0] * u + m[1] * v + m[2]) / w, (m[3] * u + m[4] * v + m[5]) / w}; }
    // The corners are the whole picture's: top left, top right, bottom right, bottom left.
    static M from(const Point (&c)[4]) {
        const Aim a = Aim::from(c, -1, -1, 1, 1); M m; for (size_t i = 0; i < 9; ++i) m[i] = a.m[i]; return turned(m);
    }
    static void corners(const M& m, Point (&c)[4]) { c[0] = at(m, -1, -1); c[1] = at(m, 1, -1); c[2] = at(m, 1, 1); c[3] = at(m, -1, 1); }

    static Page ready(const uint8_t* rgba, uint32_t w, uint32_t h) {
        Page p;
        for (int n = 0; n < 2; ++n) {
            Level& l = p.level[n]; const uint32_t f = n ? 4 : 8;
            l.w = int(w / f); l.h = int(h / f); l.t.resize(size_t(l.w) * size_t(l.h)); l.j.resize(l.t.size());
            for (int y = 0; y < l.h; ++y) for (int x = 0; x < l.w; ++x) { uint32_t s = 0; for (uint32_t b = 0; b < f; b += 2) for (uint32_t a = 0; a < f; a += 2) { const uint8_t* c = rgba + ((size_t(y) * f + b) * w + size_t(x) * f + a) * 4; s += c[0] * 2u + c[1] * 5u + c[2]; } l.t[size_t(y * l.w + x)] = float(s) / float(f * f / 4 * 8); }
            if (!even(l.t, l.w, l.h)) continue;
            auto& H = l.H;
            for (int y = 0; y < l.h; ++y) for (int x = 0; x < l.w; ++x) {
                const auto t = [&](int a, int b) { return l.t[size_t(std::clamp(b, 0, l.h - 1) * l.w + std::clamp(a, 0, l.w - 1))]; };
                const float gu = (t(x + 1, y) - t(x - 1, y)) * float(l.w) / 4, gv = (t(x, y + 1) - t(x, y - 1)) * float(l.h) / 4;      // per unit of -1..1
                const float u = float((x + 0.5) * 2 / l.w - 1), v = float((y + 0.5) * 2 / l.h - 1), g = gu * u + gv * v;
                auto& j = l.j[size_t(y * l.w + x)]; j = {gu * u, gu * v, gu, gv * u, gv * v, gv, -g * u, -g * v};
                for (size_t a = 0; a < 8; ++a) for (size_t b = a; b < 8; ++b) H[a][b] += double(j[a]) * double(j[b]);
            }
            for (int a = 0; a < 8; ++a) for (int b = 0; b < a; ++b) H[a][b] = H[b][a];
            l.ok = true;
        }
        return p;
    }

    // In place it is 0.45 to 0.7 in what was recorded, with glare too. Another menu's picture is at about 0.
    static constexpr double ALIKE = 0.35;
    // Still a phone of that size? Between one look and the next it moves, but hardly grows or bends.
    static bool same_shape(const M& a, const M& b) {
        Point p[4], q[4]; corners(a, p); corners(b, q);
        for (int i = 0; i < 4; ++i) { const int k = (i + 1) % 4; const double u = std::hypot(p[k].x - p[i].x, p[k].y - p[i].y), v = std::hypot(q[k].x - q[i].x, q[k].y - q[i].y); if (!(v > u * 0.88 && v < u * 1.14)) return false; }
        return true;
    }
    // How alike the picture and the frame are there, -1 to 1.
    static double alike(const Level& l, const uint8_t* px, int w, int h, const M& m) { std::vector<float> s; return sample(l, px, w, h, m, s) && even(s, l.w, l.h) ? dot(l.t, s) : -1; }

    // Betters m. Says how alike they are in the end.
    static double fit(const Page& p, const uint8_t* px, int w, int h, M& m, bool coarse = true) {
        std::vector<float> s;
        for (int n = coarse ? 0 : 1; n < 2; ++n) {
            const Level& l = p.level[n];
            if (!l.ok) return -1;
            for (int round = 0; round < (n ? 10 : 14); ++round) {
                if (!sample(l, px, w, h, m, s) || !even(s, l.w, l.h)) return -1;
                double b[8]{}, d[8]{}, c[4][8];
                for (size_t i = 0; i < s.size(); ++i) { const float e = std::clamp(s[i] - l.t[i], -1.2f, 1.2f); for (size_t a = 0; a < 8; ++a) b[a] += double(l.j[i][a]) * double(e); }
                // Each of the four, about the phone's middle in the frame, as a change of the eight in the picture.
                const Point o = at(m, 0, 0); const M back = turned(m); const double z = 200;
                const M way[4] = {{0, 0, 1, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 1, 0, 0, 0}, {0, -1 / z, o.y / z, 1 / z, 0, -o.x / z, 0, 0, 0}, {1 / z, 0, -o.x / z, 0, 1 / z, -o.y / z, 0, 0, 0}};
                for (int k = 0; k < 4; ++k) { const M a = times(times(back, way[k]), m); const double e[8] = {a[0] - a[8], a[1], a[2], a[3], a[4] - a[8], a[5], a[6], a[7]}; std::copy(e, e + 8, c[k]); }
                double h4[4][5]{};
                for (int i = 0; i < 4; ++i) { for (int k = 0; k < 4; ++k) for (int a = 0; a < 8; ++a) for (int q = 0; q < 8; ++q) h4[i][k] += c[i][a] * l.H[a][q] * c[k][q]; for (int a = 0; a < 8; ++a) h4[i][4] += c[i][a] * b[a]; }
                if (!solve(h4)) return -1;
                double most = 0;
                for (int k = 0; k < 4; ++k) for (int a = 0; a < 8; ++a) d[a] += c[k][a] * h4[k][4];
                for (const double v : d) most = std::max(most, std::fabs(v));
                if (!(most < 0.6)) return -1;
                m = times(m, turned({1 + d[0], d[1], d[2], d[3], 1 + d[4], d[5], d[6], d[7], 1}));
                for (double& v : m) v /= m[8];
                if (most < 2e-4) break;
            }
        }
        return alike(p.level[1], px, w, h, m);
    }
    // When it is lost: looks around, then betters the best.
    static double search(const Page& p, const uint8_t* px, int w, int h, M& m, double reach) {
        // The best few places apart from each other, each bettered, and the best of those.
        struct Try { double a, x, y; }; std::vector<Try> all, few;
        for (double y = -reach; y <= reach; y += 5) for (double x = -reach; x <= reach; x += 5) if (const double a = alike(p.level[0], px, w, h, times({1, 0, x, 0, 1, y, 0, 0, 1}, m)); a > 0.12) all.push_back({a, x, y});
        std::sort(all.begin(), all.end(), [](const Try& a, const Try& b) { return a.a > b.a; });
        for (const Try& t : all) { if (std::none_of(few.begin(), few.end(), [&](const Try& f) { return std::hypot(f.x - t.x, f.y - t.y) < 12; })) few.push_back(t); if (few.size() == 5) break; }
        M best = m; double top = -1;
        for (const Try& t : few) { M g = times({1, 0, t.x, 0, 1, t.y, 0, 0, 1}, m); if (const double a = fit(p, px, w, h, g); a > top && same_shape(m, g)) { top = a; best = g; } }
        if (top > 0) m = best;
        return top;
    }
    // One look: from where it was. Lists have rows alike, so a middling match is held against what else is near.
    static double follow(const Page& p, const uint8_t* px, int w, int h, M& m, double reach, bool wary = true) {
        M a = m, b = m;
        double one = fit(p, px, w, h, a); if (!same_shape(m, a)) one = -1;
        if (one < (wary ? 0.55 : ALIKE)) { double two = search(p, px, w, h, b, reach); if (!same_shape(m, b)) two = -1; if (two > one + 0.02) { a = b; one = two; } }
        if (one < ALIKE) return -1;
        m = a;
        return one;
    }

private:
    static bool even(std::vector<float>& v, int w, int h) {      // what is left without the surroundings, at an even strength
        const int r = std::max(2, w / 14);
        std::vector<double> sum(size_t(w + 1) * size_t(h + 1), 0);
        for (int y = 0; y < h; ++y) { double row = 0; for (int x = 0; x < w; ++x) { row += double(v[size_t(y * w + x)]); sum[size_t((y + 1) * (w + 1) + x + 1)] = sum[size_t(y * (w + 1) + x + 1)] + row; } }
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const int a = std::max(0, x - r), b = std::min(w, x + r + 1), c = std::max(0, y - r), d = std::min(h, y + r + 1);
            const auto at = [&](int i, int k) { return sum[size_t(k * (w + 1) + i)]; };
            v[size_t(y * w + x)] -= float((at(b, d) - at(a, d) - at(b, c) + at(a, c)) / ((b - a) * (d - c)));
        }
        double s = 0, q = 0; for (const float x : v) { s += double(x); q += double(x) * double(x); }
        const double n = double(v.size()), mean = s / n, dev = std::sqrt(std::max(0.0, q / n - mean * mean));
        if (dev < 0.4) return false;
        for (float& x : v) x = float(std::clamp((double(x) - mean) / dev, -4.0, 4.0));
        return true;
    }
    static double dot(const std::vector<float>& a, const std::vector<float>& b) { double s = 0; for (size_t i = 0; i < a.size(); ++i) s += double(a[i]) * double(b[i]); return s / double(a.size()); }
    static bool sample(const Level& l, const uint8_t* px, int w, int h, const M& m, std::vector<float>& out) {
        out.resize(l.t.size());
        size_t outside = 0;
        for (int y = 0; y < l.h; ++y) for (int x = 0; x < l.w; ++x) {
            int s = 0;
            for (int k = 0; k < 4; ++k) {            // four looks into each cell, as a cell is a few pixels
                const Point p = at(m, (x + (k & 1 ? 0.75 : 0.25)) * 2 / l.w - 1, (y + (k & 2 ? 0.75 : 0.25)) * 2 / l.h - 1);
                int a = int(p.x + 0.5), b = int(p.y + 0.5);
                if (!(p.x > -1e6 && p.x < 1e6 && p.y > -1e6 && p.y < 1e6) || a < 0 || b < 0 || a >= w || b >= h) { ++outside; a = std::clamp(a, 0, w - 1); b = std::clamp(b, 0, h - 1); }
                const uint8_t* c = px + (size_t(b) * size_t(w) + size_t(a)) * 4; s += c[0] * 2 + c[1] * 5 + c[2];
            }
            out[size_t(y * l.w + x)] = float(s) / 32;
        }
        return outside < out.size();                 // a quarter of the looks
    }
    static bool solve(double (&t)[4][5]) {           // the answer ends up in the last column
        for (int i = 0; i < 4; ++i) {
            int p = i; for (int k = i + 1; k < 4; ++k) if (std::fabs(t[k][i]) > std::fabs(t[p][i])) p = k;
            if (std::fabs(t[p][i]) < 1e-9) return false;
            std::swap(t[i], t[p]);
            const double d = t[i][i]; for (double& v : t[i]) v /= d;
            for (int k = 0; k < 4; ++k) if (k != i) { const double f = t[k][i]; for (int c = 0; c < 5; ++c) t[k][c] -= f * t[i][c]; }
        }
        return true;
    }
};
