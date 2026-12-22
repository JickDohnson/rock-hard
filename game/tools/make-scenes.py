#!/usr/bin/env python3
"""Draws the theme backdrops (Settings -> Customize -> Menu theme / Gameplay theme).

Everything is drawn here from scratch: sky, sea, skyline, palms. No outside art is used.
Writes Bridge/wwwroot/scenes/<theme>.svg (upright, for the phone) and <theme>-wide.svg (16:9).
Run it again after changing a color:  python3 tools/make-scenes.py
"""
import math
import random
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "Bridge" / "wwwroot" / "scenes"
W = H = HZ = 0      # picture size, and the horizon (where the highway ends)


def palm(x, base, h, lean, s, c, seed):
    r = random.Random(seed)
    tx, ty = x + lean, base - h
    o = (f'<path d="M{x-4*s:.0f} {base:.0f} Q{x+lean*.2:.0f} {base-h*.55:.0f} {tx-1.5*s:.0f} {ty:.0f} L{tx+1.5*s:.0f} {ty:.0f} '
         f'Q{x+lean*.35+5*s:.0f} {base-h*.5:.0f} {x+5*s:.0f} {base:.0f}Z" fill="{c}"/>')
    for k in range(9):
        a = math.radians(-168 + k * 39 + r.uniform(-7, 7))
        ln = (44 + r.uniform(-6, 8)) * s
        ex, ey = tx + math.cos(a) * ln, ty + math.sin(a) * ln * .55 + ln * .38
        cx, cy = tx + math.cos(a) * ln * .55, ty + math.sin(a) * ln * .75 - ln * .22
        nx, ny, w = -(ey - ty) / ln, (ex - tx) / ln, 7 * s
        o += (f'<path d="M{tx:.0f} {ty:.0f} Q{cx:.0f} {cy:.0f} {ex:.0f} {ey:.0f} '
              f'Q{cx+nx*w:.0f} {cy+abs(ny)*w+w:.0f} {tx:.0f} {ty+3*s:.0f}Z" fill="{c}"/>')
    return o


def grad(i, stops):
    return f'<linearGradient id="{i}" x1="0" y1="0" x2="0" y2="1">' + "".join(f'<stop offset="{a}" stop-color="{c}"/>' for a, c in stops) + "</linearGradient>"


def glow(c):
    return f'<radialGradient id="g"><stop offset="0" stop-color="{c}" stop-opacity=".85"/><stop offset="1" stop-color="{c}" stop-opacity="0"/></radialGradient>'


def skyline(seed, c, lit, hmin, hmax, wins):
    r = random.Random(seed)
    x, o = -10, ""
    while x < W + 10:
        w = r.randint(20, 46)
        mid = min(1, abs((x + w / 2) - W / 2) / min(W / 2, 520))
        h = r.randint(hmin, hmax) * (.45 + .75 * mid)
        o += f'<rect x="{x}" y="{HZ-h:.0f}" width="{w}" height="{h:.0f}" fill="{c}"/>'
        if r.random() < .35:
            o += f'<rect x="{x+w/2-1:.0f}" y="{HZ-h-14:.0f}" width="2" height="14" fill="{c}"/>'
        for yy in range(int(HZ - h) + 7, HZ - 6, 9):
            for xx in range(x + 5, x + w - 5, 7):
                if r.random() < wins:
                    o += f'<rect x="{xx}" y="{yy}" width="3" height="4" fill="{r.choice(lit)}" opacity="{r.uniform(.45, 1):.2f}"/>'
        x += w + r.randint(0, 5)
    return o


def ripples(seed, c, cx, spread, n, op):
    r = random.Random(seed)
    y0, y1, o = HZ + 5, HZ + (H - HZ) * .65, ""
    for _ in range(n):
        y = y0 + (y1 - y0) * r.random() ** 1.5
        k = (y - y0) / (y1 - y0)
        w = (18 + 70 * k) * r.uniform(.5, 1.2)
        x = cx + r.uniform(-1, 1) * (26 + spread * k) - w / 2
        o += f'<rect x="{x:.0f}" y="{y:.0f}" width="{w:.0f}" height="{1.5+2.5*k:.1f}" rx="1.5" fill="{c}" opacity="{op*r.uniform(.4, 1)*(1-k*.6):.2f}"/>'
    return o


def clouds(seed, c, y0, y1, n, op):
    r = random.Random(seed)
    o = ""
    for _ in range(round(n * max(1, W / 700))):
        x, y, w = r.uniform(-60, W), HZ * r.uniform(y0, y1), r.uniform(90, 240)
        o += f'<ellipse cx="{x+w/2:.0f}" cy="{y:.0f}" rx="{w/2:.0f}" ry="{r.uniform(3, 8):.0f}" fill="{c}" opacity="{op*r.uniform(.4, 1):.2f}"/>'
    return o


def stars(n):
    r = random.Random(1)
    return "".join(f'<circle cx="{r.uniform(0, W):.0f}" cy="{r.uniform(0, HZ*.64):.0f}" r="{r.choice([.7, 1, 1.4])}" fill="#fff" opacity=".7"/>' for _ in range(round(n * max(1, W / 700))))


def beachfront():
    """Pastel hotels with rounded corners and a fin, tallest at the edges, open sea in the middle."""
    r, o = random.Random(4), ""
    colors = ["#ff9d92", "#fff0d6", "#8fdccf", "#ffd0a6", "#f7a3b6", "#fdeccf"]
    reach = W / 2 - 78
    for side in (0, 1):
        x, i = -12, side * 3
        while x < reach - 30:
            w = r.randint(48, 92)
            h = (62 + 74 * (1 - x / reach)) * r.uniform(.8, 1.05)
            bx, y, c = (x if side == 0 else W - x - w), HZ - h, colors[i % len(colors)]
            o += f'<path d="M{bx} {HZ} V{y+10:.0f} Q{bx} {y:.0f} {bx+10} {y:.0f} H{bx+w-10} Q{bx+w} {y:.0f} {bx+w} {y+10:.0f} V{HZ}Z" fill="{c}"/>'
            o += f'<rect x="{bx+w/2-5:.0f}" y="{y-20:.0f}" width="10" height="{h+20:.0f}" fill="{c}"/><rect x="{bx+w/2-1.5:.0f}" y="{y-14:.0f}" width="3" height="{h:.0f}" fill="#1b8f96" opacity=".55"/>'
            for yy in range(int(y) + 14, HZ - 10, 16):
                for wx in (bx + 7, bx + w / 2 + 7):
                    o += f'<rect x="{wx:.0f}" y="{yy}" width="{w/2-14:.0f}" height="7" rx="2" fill="#17707c" opacity=".6"/>'
                o += f'<rect x="{bx}" y="{yy+9}" width="{w}" height="2" fill="#fff" opacity=".55"/>'
            x += w + r.randint(-2, 4)
            i += 1
    return o


def palms(c, seeds, near):
    """One big palm each side, and a second one further out on wide pictures."""
    base = HZ + (H - HZ) * .54
    o = palm(38, base, near * .97, 34, 1.7, c, seeds[0]) + palm(W - 26, base, near * .85, -30, 1.6, c, seeds[1])
    if W > H:
        o += palm(210, base * .96, near * .66, 26, 1.25, c, seeds[1] + 1) + palm(W - 190, base * .96, near * .74, -30, 1.3, c, seeds[0] + 1)
    return o


SEA = lambda: f'<rect y="{HZ}" width="{W}" height="{H-HZ}" fill="url(#w)"/>'
SKY = lambda: f'<rect width="{W}" height="{HZ+1}" fill="url(#s)"/>'


def sunset():
    d = (grad("s", [(0, "#2a1358"), (.3, "#7b2682"), (.58, "#e0447f"), (.8, "#ff7f57"), (1, "#ffc977")])
         + grad("w", [(0, "#c8466f"), (.12, "#7a2a6b"), (.45, "#33124a"), (1, "#170826")]) + glow("#ffe2a0"))
    c = W / 2
    return d, (SKY() + clouds(3, "#ffb08a", .32, .85, 13, .32) + clouds(8, "#5b1f74", .13, .5, 7, .35)
               + f'<circle cx="{c}" cy="{HZ-14}" r="190" fill="url(#g)"/><circle cx="{c}" cy="{HZ-22}" r="62" fill="#fff0c4"/>'
               + skyline(5, "#6a2468", ["#ffd98a"], 8, 52, .05) + SEA() + ripples(2, "#ffd08a", c, 150, 46, .5) + palms("#1b0a2c", (4, 12), 420))


def night():
    d = (grad("s", [(0, "#050316"), (.45, "#150a38"), (.8, "#4a1270"), (1, "#c41f86")])
         + grad("w", [(0, "#3a0f5c"), (.2, "#190a38"), (1, "#050316")]) + glow("#ff3fa4"))
    return d, (SKY() + stars(60) + f'<ellipse cx="{W/2}" cy="{HZ}" rx="{W*.64:.0f}" ry="150" fill="url(#g)" opacity=".7"/>'
               + skyline(11, "#1d0d45", ["#ff6ec0", "#36e9e0"], 40, 150, .08) + skyline(21, "#0c0626", ["#ffd98a", "#36e9e0", "#ff5fb0", "#fff3d0"], 20, 105, .3)
               + SEA() + ripples(6, "#ff4fae", W * .29, W * .23, 40, .6) + ripples(7, "#2ff0e4", W * .72, W * .23, 40, .55) + palms("#040210", (5, 14), 390))


def beach():
    d = (grad("s", [(0, "#0b8ea6"), (.45, "#3cc3c4"), (.8, "#a9e6d3"), (1, "#ffe3bf")])
         + grad("w", [(0, "#1fb0b0"), (.2, "#128391"), (.55, "#0b4f63"), (1, "#062a3a")]) + glow("#fff6d8"))
    return d, (SKY() + clouds(2, "#ffffff", .19, .8, 14, .6) + f'<circle cx="{W/2}" cy="{HZ-40}" r="170" fill="url(#g)"/>'
               + beachfront() + SEA() + ripples(3, "#e9fff6", W / 2, W * .37, 60, .6) + palms("#0a4c50", (4, 12), 400))


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    for suffix, size in (("", (512, 1024, 470)), ("-wide", (1600, 900, 387))):
        W, H, HZ = size
        for name, draw in (("sunset", sunset), ("night", night), ("beach", beach)):
            defs, body = draw()
            (OUT / f"{name}{suffix}.svg").write_text(
                f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}"><defs>{defs}</defs>{body}</svg>\n', encoding="utf-8")
            print(f"{name}{suffix}.svg")
