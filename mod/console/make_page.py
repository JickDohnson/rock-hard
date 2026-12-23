"""Makes Rock Hard's place in the in-game console's menu: python3 make_page.py <folder>
console-page.bgr (1280 x 990, what the menu shows above the games while Rock Hard is chosen) and console-tile.rgba
(648 x 396, its picture among the games), and console-marks.a8 (1280 x 990, how white: the bar at the top and "Single
Player", until the mod has read the console's own). All are squeezed as the console's square picture is, which the TV evens out.
highway.png is Rock Hard's own highway, posed and rendered by the game, as logo.png. The bar at the top is drawn after the
console's own, nothing is taken from GTA. Needs Pillow and rsvg-convert."""
import base64, io, os, subprocess, sys
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); out = sys.argv[1]
road = "data:image/png;base64," + base64.b64encode(open(here + "/highway.png", "rb").read()).decode()
DEFS = """<defs><linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#2b0f5e"/><stop offset=".3" stop-color="#b52a7c"/><stop offset=".62" stop-color="#ff5d72"/><stop offset="1" stop-color="#ffbe6b"/></linearGradient>
<linearGradient id="sea" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#7a1f6a"/><stop offset="1" stop-color="#12061f"/></linearGradient>
<linearGradient id="hard" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#ff6f91"/><stop offset="1" stop-color="#ffc36b"/></linearGradient>
<linearGradient id="left" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#07040d"/><stop offset=".3" stop-color="#07040d" stop-opacity=".94"/><stop offset=".62" stop-color="#07040d" stop-opacity=".35"/><stop offset="1" stop-color="#07040d" stop-opacity="0"/></linearGradient>
<linearGradient id="foot" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#07040d" stop-opacity="0"/><stop offset="1" stop-color="#07040d" stop-opacity=".92"/></linearGradient>
<linearGradient id="top" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#07040d" stop-opacity=".6"/><stop offset="1" stop-color="#07040d" stop-opacity="0"/></linearGradient>
<linearGradient id="tab" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".62"/><stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient>
<radialGradient id="glow"><stop offset="0" stop-color="#ffe9a8" stop-opacity=".9"/><stop offset="1" stop-color="#ffb35e" stop-opacity="0"/></radialGradient>
<filter id="soft" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="9"/></filter></defs>"""
def scene(x, w, sun, horizon, width, height):       # the highway w wide, its far end at the horizon
    h = w / 2
    return f"""<rect width="{width}" height="{horizon + 2}" fill="url(#sky)"/><circle cx="{x + w / 2}" cy="{horizon - sun * .35}" r="{sun * 2.3}" fill="url(#glow)"/><circle cx="{x + w / 2}" cy="{horizon - sun * .35}" r="{sun}" fill="#ffe28c"/>
<rect y="{horizon}" width="{width}" height="{height - horizon}" fill="url(#sea)"/>""" + "".join(f'<rect x="{x + w / 2 - sun * (1.25 - i * .13)}" y="{horizon + 8 + i * i * 2.6}" width="{sun * 2 * (1.25 - i * .13)}" height="{2 + i * .5}" fill="#ffc77a" opacity="{.5 - i * .05}"/>' for i in range(8)) + f'<image href="{road}" x="{x}" y="{horizon - h * .345}" width="{w}" height="{h}"/>'
def name(x, y, size, anchor="start"):
    t = lambda extra: f'<text x="{x}" y="{y}" font-family="Adwaita Sans" font-weight="900" font-size="{size}" letter-spacing="{-size * .035}" text-anchor="{anchor}" {extra}'
    return t('fill="#000" opacity=".55" filter="url(#soft)">Rock Hard</text>') + t('fill="#fff">Rock <tspan fill="url(#hard)">Hard</tspan></text>')
word = lambda x, y, size, text, more="": f'<text x="{x}" y="{y}" font-family="Adwaita Sans" font-size="{size}" fill="#fff" {more}>{text}</text>'
line = 'fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"'
bar = f"""<rect x="78" width="103" height="54" fill="url(#tab)"/><rect x="78" width="103" height="3.4" fill="#fff"/>
<path {line} d="M28 51 L40 40 L52 51 M30 50 V65 H36 V56 H44 V65 H50 V50"/>{word(94, 60, 21.5, 'Games', 'font-weight="700"')}{word(207, 60, 21.5, 'Videos')}{word(317, 60, 21.5, 'Downloads')}{word(470, 60, 21.5, 'Friends')}
<g {line}><rect x="1179" y="47" width="20" height="18" rx="3"/><path d="M1183 47 V41 H1195 V47 M1192 53 H1187 V56 H1191 V59 H1186"/><circle cx="1254" cy="49" r="8.5"/><path d="M1260 55 L1270 64"/>
<path d="M1314 60 H1337 C1333 56 1333 53 1333 49 C1333 43 1330 40 1325.500 40 C1321 40 1318 43 1318 49 C1318 53 1318 56 1314 60 Z M1322 64 C1323 66 1328 66 1329 64"/>
<circle cx="1393" cy="51" r="5"/><path d="M1384 65 C1384 58 1402 58 1402 65 Z M1386 49 C1382 48 1382 40 1387 40 C1390 40 1391 42 1391 44 M1400 49 C1404 48 1404 40 1399 40 C1396 40 1395 42 1395 44"/>
<circle cx="1461" cy="52" r="4"/><circle cx="1461" cy="52" r="9.500"/><circle cx="1461" cy="52" r="11.500" stroke-dasharray="4 5.030" stroke-width="3"/></g>
"""
smile = f"""<circle cx="1545" cy="52" r="28" fill="#5b6066" stroke="#35d6a8" stroke-width="2.600"/><circle cx="1535.500" cy="45" r="2.800" fill="#fff"/><circle cx="1554.500" cy="45" r="2.800" fill="#fff"/><path fill="none" stroke="#fff" stroke-width="3" stroke-linecap="round" d="M1532 57 C1537 67 1553 67 1558 57"/>"""
def like(x, y, size, text, weight, wide, gap):       # set as the console sets its text: a little narrower, with more room
    return f'<g transform="translate({x} {y}) scale({wide} 1)"><text font-family="Adwaita Sans" font-size="{size}" font-weight="{weight}" letter-spacing="{gap}" fill="#fff">{text}</text></g>'
page = f"""{DEFS}{scene(500, 1240, 104, 262, 1600, 900)}<rect width="1250" height="900" fill="url(#left)"/><rect width="1600" height="130" fill="url(#top)"/><rect y="520" width="1600" height="180" fill="url(#foot)"/><rect y="699" width="1600" height="201" fill="#07040d"/>
{name(26, 300, 118)}{like(29, 495, 21, 'Rock Hard', 740, .95, .5)}{like(28.5, 533.5, 18, 'Five frets, one guitar and far too many notes. Play along', 480, .95, .22)}{like(28.5, 557, 18, 'to your own Clone Hero and YARG songs, and find more', 480, .95, .22)}{like(28.5, 580.5, 18, 'of them without leaving the couch.', 480, .95, .22)}{smile}"""
marks = f"""{DEFS}<rect width="1600" height="900" fill="#000"/><g {line}><circle cx="40" cy="611" r="4.500"/><path d="M32.500 626 C32.500 616 47.500 616 47.500 626 Z"/></g>{word(61, 623, 20.5, 'Single Player')}{bar}"""
tile = f"""{DEFS}{scene(-40, 584, 44, 62, 504, 174)}<rect width="504" height="174" fill="#07040d" opacity=".16"/><rect x=".5" y=".5" width="503" height="173" rx="5" fill="none" stroke="#fff" opacity=".22"/>{name(252, 112, 74, 'middle')}"""
def draw(body, w, h, to):
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" viewBox="0 0 {w} {h}" width="{w * 2}" height="{h * 2}">{body}</svg>'
    png = subprocess.run(["rsvg-convert", "--unlimited"], input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGB").resize(to, Image.LANCZOS)
p = draw(page, 1600, 900, (1280, 1280)).crop((0, 0, 1280, 990)); r, g, b = p.split()
open(out + "/console-page.bgr", "wb").write(Image.merge("RGB", (b, g, r)).tobytes())
m = draw(marks, 1600, 900, (1280, 1280)).crop((0, 0, 1280, 990)).convert("L"); open(out + "/console-marks.a8", "wb").write(m.tobytes())
t = draw(tile, 504, 174, (648, 396)); edge = Image.new("L", (648 * 4, 396 * 4), 0)
from PIL import ImageDraw
ImageDraw.Draw(edge).rounded_rectangle((0, 0, 648 * 4 - 1, 396 * 4 - 1), radius=26, fill=255); t.putalpha(edge.resize((648, 396), Image.LANCZOS))
open(out + "/console-tile.rgba", "wb").write(t.tobytes())
if len(sys.argv) > 2: p.save(sys.argv[2] + "/page.png"); t.save(sys.argv[2] + "/tile.png")
