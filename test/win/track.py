# How far the overlay is from the phone under it, seen on the screen. Beside fake_port.exe with track.txt, on Windows:
#   python track.py <seconds>      the game is one flat colour (hooks.js, ?flat), the phone has a black rim around it
# The gap to the phone's edge on the left and on the right must be the same. Half of the difference is how far it is off.
import ctypes as C, sys, time
from ctypes import wintypes as T
u, g = C.windll.user32, C.windll.gdi32
u.SetProcessDpiAwarenessContext(C.c_void_p(-4))
for f, r, a in ((u.GetDC, T.HDC, [T.HWND]), (g.CreateCompatibleDC, T.HDC, [T.HDC]), (g.CreateDIBSection, T.HBITMAP, [T.HDC, C.c_void_p, T.UINT, C.POINTER(C.c_void_p), T.HANDLE, T.DWORD]),
                (g.SelectObject, T.HGDIOBJ, [T.HDC, T.HGDIOBJ]), (g.BitBlt, T.BOOL, [T.HDC, C.c_int, C.c_int, C.c_int, C.c_int, T.HDC, C.c_int, C.c_int, T.DWORD])):
    f.restype, f.argtypes = r, a
class Info(C.Structure): _fields_ = [("size", T.DWORD), ("w", C.c_long), ("h", C.c_long), ("planes", T.WORD), ("bits", T.WORD), ("rest", T.DWORD * 6)]
W, Y = 1280, 380
screen, dc, at = u.GetDC(None), g.CreateCompatibleDC(None), C.c_void_p()
g.SelectObject(dc, g.CreateDIBSection(dc, C.byref(Info(40, W, -1, 1, 32)), 0, C.byref(at), None, 0))
flat = lambda p: p[2] > 200 and p[1] < 60 and p[0] > 200           # the overlay
sky = lambda p: abs(p[2] - 115) < 12 and abs(p[1] - 128) < 12 and abs(p[0] - 107) < 12
out, last, end = [], None, time.perf_counter() + float(sys.argv[1])
while time.perf_counter() < end:
    g.BitBlt(dc, 0, 0, W, 1, screen, 0, Y, 0x00CC0020)
    row = C.string_at(at, W * 4)
    if row == last: time.sleep(0.001); continue
    last, now = row, time.perf_counter()
    px = [row[i:i + 3] for i in range(0, W * 4, 4)]
    on = [i for i, p in enumerate(px) if flat(p)]; body = [i for i, p in enumerate(px) if not sky(p)]
    if len(on) > 100 and len(body) > 100: out.append((now, ((on[0] - body[0]) - (body[-1] - on[-1])) / 2, (body[0] + body[-1]) / 2))
if len(sys.argv) > 2: open(sys.argv[2], 'w').writelines(f'{a:.5f} {b} {c}\n' for a, b, c in out)
if len(out) < 20: sys.exit(f"only {len(out)} pictures with the overlay on the phone")
mid = sorted(o[1] for o in out)[len(out) // 2]
off = sorted(abs(o[1] - mid) for o in out)
speed = sorted(abs(b[2] - a[2]) / (b[0] - a[0]) for a, b in zip(out, out[4:]) for a, b in [(a, b)])
# In which direction: with the movement (ahead) or against it (behind)?
lean = [(o[1] - mid) * (1 if q[2] > p[2] else -1) for p, o, q in zip(out, out[6:], out[12:]) if abs(q[2] - p[2]) > 2]
print(f"{len(out)} pictures, resting place {mid:+.1f} px, off by {sum(off) / len(off):.2f} px on average, {off[len(off) * 95 // 100]:.1f} at the 95th percentile, {off[-1]:.1f} at most; {'ahead' if sum(lean) > 0 else 'behind'} by {abs(sum(lean)) / max(1, len(lean)):.2f}; the phone moved at up to {speed[-1]:.0f} px/s")
