// Finds the phone's glass in a frame of GTA's, by the colour the mod lays on it: a flat key colour with a black rim.
// Each side of the coloured part is found to a fraction of a pixel in many places, a line is put through each
// side, and where the lines meet are the corners. A finger over part of a side is left out as not fitting.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

struct Point { double x = 0, y = 0; };
struct Glass { bool ok = false; Point corner[4]; double miss = 0; int used = 0; };   // of the coloured part: top left, top right, bottom right, bottom left

namespace glass_detail {
struct Line { double a = 0, b = 0; int used = 0; double miss = 0; };     // v = a * u + b
inline Line through(std::vector<Point>& p) {                             // p: x is u, y is v
    Line best;
    const size_t n = p.size();
    if (n < 12) return best;
    // Try lines between points far apart, keep the one most agree with, then fit those.
    for (size_t i = 0; i < n / 2; i += std::max<size_t>(1, n / 24)) for (size_t j = n / 2; j < n; j += std::max<size_t>(1, n / 24)) {
        const double du = p[j].x - p[i].x;
        if (std::fabs(du) < 4) continue;
        const double a = (p[j].y - p[i].y) / du, b = p[i].y - a * p[i].x;
        int used = 0;
        for (const Point& q : p) used += std::fabs(a * q.x + b - q.y) < 1.5;
        if (used > best.used) best = {a, b, used, 0};
    }
    for (int round = 0; round < 3 && best.used >= 12; ++round) {
        double su = 0, sv = 0, uu = 0, uv = 0; int k = 0;
        for (const Point& q : p) if (std::fabs(best.a * q.x + best.b - q.y) < 1.5) { su += q.x; sv += q.y; uu += q.x * q.x; uv += q.x * q.y; ++k; }
        const double d = k * uu - su * su;
        if (k < 12 || std::fabs(d) < 1e-6) { best.used = 0; break; }
        best.a = (k * uv - su * sv) / d; best.b = (sv - best.a * su) / k; best.used = k;
        double m = 0; for (const Point& q : p) { const double e = best.a * q.x + best.b - q.y; if (std::fabs(e) < 1.5) m += e * e; }
        best.miss = std::sqrt(m / k);
    }
    return best;
}
}  // namespace glass_detail

// keyness: how much of the key colour a pixel has, 0 on the rim. px: RGBA, w x h, top row first.
template <class Key> Glass find_glass(const uint8_t* px, uint32_t w, uint32_t h, Key keyness) {
    using namespace glass_detail;
    Glass g;
    if (w < 60 || h < 60) return g;
    const auto at = [&](uint32_t x, uint32_t y) { return double(keyness(px + (size_t(y) * w + x) * 4)); };
    // Roughly where, and how strong: the longest stretch of colour in every eighth row.
    std::vector<double> inside;
    uint32_t top = h, bottom = 0, left = w, right = 0; double area = 0;
    for (uint32_t y = 0; y < h; y += 8) {
        uint32_t from = 0, len = 0, best_from = 0, best = 0;
        for (uint32_t x = 0; x < w; x += 2) { if (at(x, y) > 40) { if (!len) from = x; len += 2; if (len > best) { best = len; best_from = from; } } else len = 0; }
        if (best < 40) continue;
        top = std::min(top, y); bottom = std::max(bottom, y); left = std::min(left, best_from); right = std::max(right, best_from + best); area += best * 8.0;
        for (uint32_t x = best_from + best / 4; x < best_from + best * 3 / 4; x += 16) inside.push_back(at(x, y));
    }
    if (inside.size() < 40 || bottom < top + 60 || right < left + 40) return g;
    std::nth_element(inside.begin(), inside.begin() + long(inside.size() / 4), inside.end());
    const double half = inside[inside.size() / 4] / 2;                   // glare lifts parts of it: go by the plainer ones
    if (half < 18) return g;
    // From outside in: the first place it rises past half and stays there.
    std::vector<Point> side[4];                                          // top, right, bottom, left
    const auto cross = [&](bool across, bool forward, uint32_t line, uint32_t from, uint32_t to) -> double {
        const auto v = [&](long i) { return across ? at(uint32_t(i), line) : at(line, uint32_t(i)); };
        const long s = forward ? 1 : -1, end = to;
        for (long i = from; forward ? i + 8 < end : i - 8 > end; i += s) {
            if (v(i) < half) continue;
            bool stays = true; for (int k = 2; k <= 8 && stays; k += 2) stays = v(i + k * s) > half * 0.8;
            if (!stays) continue;
            if (i == long(from)) return -1;                              // coloured up to the edge: cut off
            const double a = v(i - s), b = v(i);
            return double(i) - double(s) * (b > a ? (b - half) / (b - a) : 0);
        }
        return -1;
    };
    const uint32_t x0 = left > 24 ? left - 24 : 0, x1 = std::min(w - 1, right + 24), y0 = top > 24 ? top - 24 : 0, y1 = std::min(h - 1, bottom + 24);
    for (uint32_t y = top + (bottom - top) / 12; y < bottom - (bottom - top) / 12; y += 4) {
        if (const double x = cross(true, true, y, x0, x1); x >= 0) side[3].push_back({double(y), x});
        if (const double x = cross(true, false, y, x1, x0); x >= 0) side[1].push_back({double(y), x});
    }
    for (uint32_t x = left + (right - left) / 6; x < right - (right - left) / 6; x += 3) {
        if (const double y = cross(false, true, x, y0, y1); y >= 0) side[0].push_back({double(x), y});
        if (const double y = cross(false, false, x, y1, y0); y >= 0) side[2].push_back({double(x), y});
    }
    Line l[4];
    for (int i = 0; i < 4; ++i) {
        const size_t n = side[i].size();
        l[i] = through(side[i]);
        if (l[i].used < 12 || size_t(l[i].used) * 5 < n * 2) return g;  // under two in five agree: no straight side
        g.miss = std::max(g.miss, l[i].miss); g.used += l[i].used;
    }
    // top and bottom: y = a x + b. left and right: x = c y + d.
    const auto meet = [](const Line& flat, const Line& tall) { const double y = (flat.a * tall.b + flat.b) / (1 - flat.a * tall.a); return Point{tall.a * y + tall.b, y}; };
    g.corner[0] = meet(l[0], l[3]); g.corner[1] = meet(l[0], l[1]); g.corner[2] = meet(l[2], l[1]); g.corner[3] = meet(l[2], l[3]);
    // A phone's shape, the right way round, and mostly filled with the colour.
    double size = 0;
    for (int i = 0; i < 4; ++i) {
        const Point &a = g.corner[i], &b = g.corner[(i + 1) % 4], &c = g.corner[(i + 2) % 4];
        size += (a.x * b.y - b.x * a.y) / 2;
        if ((b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x) <= 0) return g;
    }
    g.ok = size > 4000 && area > size * 0.6 && area < size * 1.25;
    return g;
}

// The same when the light is bad, from where the glass was a moment ago. Sun on the lens lays a haze over the picture,
// stronger on one side, and the colour is then nowhere near even. But a haze has no edges, and the glass's rim still
// does: along each side the colour's sharpest rise is looked for, a little way out and in, and a line is put through.
template <class Key> Glass find_edges(const uint8_t* px, uint32_t w, uint32_t h, const Point (&was)[4], Key keyness, double reach = 26) {
    using namespace glass_detail;
    Glass g;
    constexpr int SPOTS = 72, WIDE = 3;              // places along a side; how many pixels each way are told apart
    const auto at = [&](double x, double y) -> double {
        const long a = long(std::floor(x)), b = long(std::floor(y));
        if (a < 0 || b < 0 || a + 1 >= long(w) || b + 1 >= long(h)) return -1e9;
        const double u = x - double(a), v = y - double(b); const uint8_t* p = px + (size_t(b) * w + size_t(a)) * 4;
        return (keyness(p) * (1 - u) + keyness(p + 4) * u) * (1 - v) + (keyness(p + w * 4) * (1 - u) + keyness(p + w * 4 + 4) * u) * v;
    };
    struct Side { Point o, along, in; double length; Line line; } side[4];
    std::vector<double> profile, rises;
    for (int i = 0; i < 4; ++i) {
        const Point &a = was[i], &b = was[(i + 1) % 4]; Side& s = side[i];
        s.length = std::hypot(b.x - a.x, b.y - a.y);
        if (s.length < 40) return g;
        s.o = a; s.along = {(b.x - a.x) / s.length, (b.y - a.y) / s.length}; s.in = {-s.along.y, s.along.x};
        std::vector<Point> found; rises.clear();
        for (int k = 0; k < SPOTS; ++k) {
            const double t = s.length * (0.07 + 0.86 * k / (SPOTS - 1)); const Point c{a.x + s.along.x * t, a.y + s.along.y * t};
            const int n = int(reach) + WIDE + 1; profile.assign(size_t(2 * n + 1), 0); bool whole = true;
            for (int d = -n; d <= n && whole; ++d) {
                double v = 0; for (int e = -2; e <= 2; ++e) v += at(c.x + s.in.x * d + s.along.x * e, c.y + s.in.y * d + s.along.y * e);     // a little along the side too: less noise
                profile[size_t(d + n)] = v / 5; whole = v > -1e8;
            }
            if (!whole) continue;
            const auto rise = [&](int d) { double r = 0; for (int e = 1; e <= WIDE; ++e) r += profile[size_t(d + n + e)] - profile[size_t(d + n - e)]; return r / WIDE; };
            int best = 0; double top = 0;
            for (int d = -int(reach); d <= int(reach); ++d) if (const double r = rise(d); r > top) { top = r; best = d; }
            if (top < 4.5 || std::abs(best) >= int(reach)) continue;
            const double l = rise(best - 1), r = rise(best + 1), bend = l - 2 * top + r;
            found.push_back({t, best + (bend < 0 ? std::clamp(0.5 * (l - r) / bend, -0.5, 0.5) : 0)}); rises.push_back(top);
        }
        if (found.size() < SPOTS / 3) return g;
        s.line = through(found);
        if (s.line.used < SPOTS / 4 || size_t(s.line.used) * 2 < found.size()) return g;
        g.miss = std::max(g.miss, s.line.miss); g.used += s.line.used;
    }
    for (int i = 0; i < 4; ++i) {                    // corner i: where the side before it and its own meet
        const auto ends = [&](const Side& s) { const auto on = [&](double t) { const double d = s.line.a * t + s.line.b; return Point{s.o.x + s.along.x * t + s.in.x * d, s.o.y + s.along.y * t + s.in.y * d}; }; return std::pair{on(0), on(s.length)}; };
        const auto [p, q] = ends(side[(i + 3) % 4]); const auto [r, u] = ends(side[i]);
        const double d = (q.x - p.x) * (u.y - r.y) - (q.y - p.y) * (u.x - r.x);
        if (std::fabs(d) < 1e-6) return g;
        const double t = ((r.x - p.x) * (u.y - r.y) - (r.y - p.y) * (u.x - r.x)) / d;
        g.corner[i] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
    }
    // Still that phone: it moves from one look to the next, but hardly grows or bends.
    for (int i = 0; i < 4; ++i) {
        const int k = (i + 1) % 4; const double now = std::hypot(g.corner[k].x - g.corner[i].x, g.corner[k].y - g.corner[i].y);
        if (now < side[i].length * 0.92 || now > side[i].length * 1.09) return g;
    }
    g.ok = true;
    return g;
}

// The first time in light so bright that no colour is left to go by: from what changed when the mod laid another colour. The
// light is the same before and after, so it cancels out, and next to nothing but the glass changes its hue. before, now: two
// whole frames, from and to: the colours. Only about right, as the phone moves in between: find_edges makes it exact.
inline Glass find_change(const uint8_t* before, const uint8_t* now, uint32_t w, uint32_t h, const uint8_t (&from)[3], const uint8_t (&to)[3]) {
    double way[3], mean = 0, most = 1;               // which way the colour goes, without getting lighter or darker
    for (int c = 0; c < 3; ++c) mean += (double(to[c]) - from[c]) / 3;
    for (int c = 0; c < 3; ++c) { way[c] = double(to[c]) - from[c] - mean; most = std::max(most, std::fabs(way[c])); }
    for (const double times : {1.0, 3.0, 7.0}) {     // the stronger the light, the less is left of it
        const double k[3] = {way[0] / most * times, way[1] / most * times, way[2] / most * times};
        const Glass g = find_glass(now, w, h, [&](const uint8_t* p) { const uint8_t* q = before + (p - now); return (p[0] - q[0]) * k[0] + (p[1] - q[1]) * k[1] + (p[2] - q[2]) * k[2]; });
        if (g.ok) return g;
    }
    return {};
}

// From four corners in the frame to a page's own pixels, for the pointer. page: where those corners are on the page.
struct Aim {
    bool ok = false; double m[9]{};
    static Aim from(const Point (&c)[4], double x0, double y0, double x1, double y1) {
        // Unit square to the four corners, then turned round.
        const double px = c[1].x - c[2].x, qx = c[3].x - c[2].x, sx = c[0].x - c[1].x + c[2].x - c[3].x, py = c[1].y - c[2].y, qy = c[3].y - c[2].y, sy = c[0].y - c[1].y + c[2].y - c[3].y;
        const double det = px * qy - qx * py;
        Aim a;
        if (std::fabs(det) < 1e-9) return a;
        const double g = (sx * qy - qx * sy) / det, h = (px * sy - sx * py) / det;
        const double f[9] = {c[1].x - c[0].x + g * c[1].x, c[3].x - c[0].x + h * c[3].x, c[0].x, c[1].y - c[0].y + g * c[1].y, c[3].y - c[0].y + h * c[3].y, c[0].y, g, h, 1};
        const double r[9] = {f[4] * f[8] - f[5] * f[7], f[2] * f[7] - f[1] * f[8], f[1] * f[5] - f[2] * f[4], f[5] * f[6] - f[3] * f[8], f[0] * f[8] - f[2] * f[6], f[2] * f[3] - f[0] * f[5], f[3] * f[7] - f[4] * f[6], f[1] * f[6] - f[0] * f[7], f[0] * f[4] - f[1] * f[3]};
        for (int i = 0; i < 3; ++i) { a.m[i] = r[i] * (x1 - x0) + r[6 + i] * x0; a.m[3 + i] = r[3 + i] * (y1 - y0) + r[6 + i] * y0; a.m[6 + i] = r[6 + i]; }
        a.ok = true;
        return a;
    }
    Point operator()(double x, double y) const { const double w = m[6] * x + m[7] * y + m[8]; return {(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w}; }
};
