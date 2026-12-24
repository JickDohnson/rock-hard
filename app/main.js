// Rock Hard for the in-game phone. Started by the mod, never by hand.
// It draws the web game off screen and sends the pictures to the mod; the mod sends back the pad and keys.
//   in  (stdin)  show | hide | set <offset ms> <fps> | pad <ns> <buttons> <lx> <ly> <rx> <ry> <lt> <rt> <1: a guitar>
//                | glass gone, when GTA doesn't draw the phone | mouse <x> <y> <buttons> <wheel>, on the page | glass <8 corners> <frame w> <h> <ns> [<which frame>] | beat <number> <ns> <ns between draws> | key <vk> <down> <repeat> <mods> <utf-8 hex>.  End of input: quit.
//   out (stdout) "RH ready", "RH exit"
//   out (fd 3)   pictures: "RHFR", width, height, bytes (u32, little endian), then BGRA, top row first
const { app, BrowserWindow, ipcMain, protocol, screen, session } = require("electron");
const fs = require("fs"), path = require("path");
const { keyOf } = require("./keys.js");

// On Windows Electron has no standard input, so the mod gives three named pipes: --rh-pipe=<their name's beginning>.
// A line from here that starts with ! is an error. `window <x> <y> <width> <height>`, over GTA: where its picture is, in pixels.
const WINDOWS = process.platform === "win32";
const pipe = (end) => {
  const s = require("net").connect(process.argv.find((a) => a.startsWith("--rh-pipe=")).slice(10) + end);
  for (const e of ["error", "close"]) s.on(e, () => app.exit(0));       // the mod has gone
  return s;
};
const input = WINDOWS ? pipe("-in") : process.stdin, output = WINDOWS ? pipe("-out") : process.stdout;
if (WINDOWS) {
  console.error = (...a) => output.write(`!${a.join(" ").replaceAll("\n", " ")}\n`);
  const exit = app.exit.bind(app);
  app.exit = (code) => (code ? setTimeout(() => exit(code), 200) : exit(0));      // what went wrong is said first
}

const PICTURES = 3;
const GAME = path.join(__dirname, "game");
const HOME = "rockhard://game/";
const AROUND = "rockhard://around/", OURS = new Set(["/glass.html", "/glass.js"]);   // the page around the game on the phone's glass: beside this file
// The only places the game may reach: Chorus, and GitHub for the Festival songs. Everything else is refused.
const HOSTS = new Set(["api.enchor.us", "files.enchor.us", "raw.githubusercontent.com"]);
const arg = (name) => process.argv.find((a) => a.startsWith(`--${name}=`))?.slice(name.length + 3);
// --rh-over=1: over GTA, at the monitor's speed. The window covers all of the screen, see-through, and glass.html puts
// the game where the phone's glass is, or the console's screen (--rh-glass=<the page's width>,<height>,<rim>,<edge>, see glass.js). Nothing is sent to the mod then. Without it: off screen, for the phone's own.
// --rh-console=1: off screen as well, but wide, for the in-game console.
const [W, H] = arg("rh-console") ? [1280, 720] : [512, 1024];
const onConsole = !!arg("rh-console"), menuRate = () => (onConsole ? Math.min(fps, 40) : fps);   // GTA hardly shows more there
const over = !!arg("rh-over"), pictures = WINDOWS && !over ? pipe("-pictures") : null, glass = arg("rh-glass") || "512,1024,20,10", monitor = Number(arg("rh-screen")) || 0;   // monitor 0: the fastest
const data = arg("rh-data");
if (data) app.setPath("userData", path.join(data, "profile"));   // songs, settings and bests live here
// Chromium keeps a page's zoom there too. The phone's own screen needs one of a half, and over GTA it came back: the
// page was twice as large, and every click landed at half the distance. Setting it later does not hold in a webview,
// so it is forgotten before Chromium reads it.
if (data) try {
  const file = path.join(data, "profile", "Preferences"), kept = JSON.parse(fs.readFileSync(file, "utf8"));
  if (kept.partition?.per_host_zoom_levels) { delete kept.partition.per_host_zoom_levels; fs.writeFileSync(file, JSON.stringify(kept)); }
} catch { /* the first start */ }

app.commandLine.appendSwitch("autoplay-policy", "no-user-gesture-required");
if (!process.argv.some((a) => a.startsWith("--rh-over"))) app.commandLine.appendSwitch("force-device-scale-factor", "1");   // over GTA: the monitor's own
app.commandLine.appendSwitch("disable-renderer-backgrounding");
app.commandLine.appendSwitch("disable-component-update");
if (WINDOWS) app.commandLine.appendSwitch("disable-features", "CalculateNativeWinOcclusion");     // it would stop drawing behind GTA
protocol.registerSchemesAsPrivileged([{ scheme: "rockhard", privileges: { standard: true, secure: true, supportFetchAPI: true, stream: true, codeCache: true } }]);

const say = (line) => output.write(`RH ${line}\n`);
const mouse = { x: -1, y: -1, buttons: 0, count: 0, last: "", when: 0, px: 0, py: 0 };
let steps = false, ahead = 10;                                     // glass.js: how far ahead to place the game
let song = false;                                   // a song is running, in step with GTA's draws
let win = null, page = null, shown = false,          // page: the game's, in the window itself or inside glass.html
     offset = 50, fps = 60, loaded = false, lastPad = null;

// ---------------------------------------------------------------- pictures
// Chromium can hand over more pictures than asked for, and the mod can fall behind: only the newest waits.
let sending = false, next = null, timer = null, sentAt = 0;
const took = { from: 0, painted: 0, sent: 0, copy: 0, send: 0 };       // for the mod's log, every ten seconds of a song
function told() {
  const now = performance.now(), s = (now - took.from) / 1000;
  if (s < 10) return;
  if (s < 11) say(`pictures: ${Math.round(took.painted / s)} painted a second, ${Math.round(took.sent / s)} sent, ${(took.copy / Math.max(1, took.sent)).toFixed(1)} ms to copy and ${(took.send / Math.max(1, took.sent)).toFixed(1)} ms to send each`);
  Object.assign(took, { from: now, painted: 0, sent: 0, copy: 0, send: 0 });
}
function sendPicture(image) { if (song) { took.painted++; told(); } next = image; pump(); }
function pump() {
  if (sending || timer || !next) return;
  const wait = sentAt + (song ? 4 : 1000 / menuRate() - 3) - performance.now();
  if (wait > 0) { timer = setTimeout(() => { timer = null; pump(); }, wait); return; }
  const copying = performance.now();
  const pixels = next.toBitmap();                   // BGRA
  next = null; sending = true;
  const begun = performance.now(); took.copy += begun - copying; took.sent++;
  sentAt = begun;
  const head = Buffer.alloc(16);
  head.write("RHFR"); head.writeUInt32LE(W, 4); head.writeUInt32LE(H, 8); head.writeUInt32LE(pixels.length, 12);
  if (WINDOWS) { pictures.write(head); pictures.write(pixels, () => { took.send += performance.now() - begun; sending = false; pump(); }); return; }
  const write = (buf, done) => fs.write(PICTURES, buf, (err, n) => {
    if (err?.code === "EAGAIN") return setTimeout(() => write(buf, done), 1);
    if (err) return app.exit(0);                    // the mod has gone
    n < buf.length ? write(buf.subarray(n), done) : done();
  });
  write(head, () => write(pixels, () => { took.send += performance.now() - begun; sending = false; pump(); }));
}

// ---------------------------------------------------------------- the page
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".json": "application/json", ".wasm": "application/wasm",
  ".webp": "image/webp", ".png": "image/png", ".jpg": "image/jpeg", ".svg": "image/svg+xml", ".mp3": "audio/mpeg", ".woff2": "font/woff2", ".txt": "text/plain" };
async function serve(request) {
  const file = path.normalize(path.join(GAME, decodeURIComponent(new URL(request.url).pathname)));
  const { host, pathname: own } = new URL(request.url), ours = host === "around";
  if (ours && !OURS.has(own)) return new Response(null, { status: 404 });
  const at = ours ? path.join(__dirname, own) : file === GAME + path.sep || file === GAME ? path.join(GAME, "index.html") : file;
  if (!ours && !at.startsWith(GAME + path.sep)) return new Response(null, { status: 403 });
  try {
    const body = await fs.promises.readFile(at);
    return new Response(body, { headers: { "content-type": TYPES[path.extname(at)] || "application/octet-stream" } });
  } catch { return new Response(null, { status: 404 }); }
}

function leaving(event, url) {
  event.preventDefault();                           // the page never goes anywhere
  if (url.startsWith("rockhard://exit")) say("exit");   // the main menu's Exit
}

async function start() {
  if (!fs.existsSync(path.join(GAME, "index.html"))) { console.error("the game is not packed in"); return app.exit(1); }
  protocol.handle("rockhard", serve);
  session.defaultSession.webRequest.onBeforeRequest((d, answer) => {
    const url = new URL(d.url), web = /^(https?|wss?|ftp):$/.test(url.protocol);
    const ok = !web || (url.protocol === "https:" && HOSTS.has(url.hostname));
    if (!ok) console.error(`refused ${url.protocol}//${url.hostname}`);
    answer({ cancel: !ok });
  });
  // No spell checker, or it downloads a dictionary.
  session.defaultSession.setSpellCheckerLanguages([]);
  session.defaultSession.setSpellCheckerEnabled(false);
  // Nothing the page asks for is granted except keeping its songs.
  session.defaultSession.setPermissionRequestHandler((_wc, what, answer) => answer(what === "persistent-storage"));
  // Half the size at double sharpness, zoomed back out: the page still sees 512 x 1024, and the hidden
  // window fits any monitor (a desktop cuts down a window taller than its screen).
  const pageIs = { backgroundThrottling: false, preload: path.join(__dirname, "preload.js"), contextIsolation: true, sandbox: true, nodeIntegration: false, spellcheck: false };
  if (over) {
    // Not focusable: the window manager leaves it alone, on top, and GTA keeps the keyboard.
    const { bounds } = screen.getAllDisplays()[monitor - 1] || screen.getAllDisplays().reduce((a, d) => (d.displayFrequency > a.displayFrequency ? d : a), screen.getPrimaryDisplay());
    win = new BrowserWindow({ ...bounds, show: false, frame: false, focusable: false, skipTaskbar: true, resizable: false, hasShadow: false, alwaysOnTop: true,
      transparent: true, backgroundColor: "#00000000", webPreferences: { ...pageIs, preload: path.join(__dirname, "around.js"), webviewTag: true } });
    win.setIgnoreMouseEvents(true);
    if (WINDOWS) cover();
    if (shown) win.showInactive();
  } else win = new BrowserWindow({ width: W / 2, height: H / 2, show: false, frame: false, useContentSize: true, backgroundColor: "#05070d",
    webPreferences: { offscreen: { deviceScaleFactor: 2 }, zoomFactor: 0.5, ...pageIs } });
  if (over) {
    // The game goes into glass.html as a page with a process of its own.
    win.webContents.on("will-attach-webview", (_e, prefs, params) => { Object.assign(prefs, pageIs); delete prefs.preloadURL; params.src = "about:blank"; });
    win.webContents.on("render-process-gone", (_e, d) => { console.error(`page around the game gone: ${d.reason}`); app.exit(1); });
    win.webContents.on("console-message", (e) => { if (e.level === "error") console.error(`glass: ${e.message}`); });
    const inside = new Promise((done) => win.webContents.once("did-attach-webview", (_e, guest) => done(guest)));
    try { await win.loadURL(`${AROUND}glass.html#${glass}`); } catch (e) { console.error(`could not load the page around the game: ${e.message}`); return app.exit(1); }
    page = await inside;
    // GTA has the real keyboard focus. Both pages are told they have it, or keys and menus don't work.
    win.webContents.debugger.attach("1.3");
    await win.webContents.debugger.sendCommand("Emulation.setFocusEmulationEnabled", { enabled: true });
  } else page = win.webContents;
  const wc = page;
  wc.setWindowOpenHandler(() => ({ action: "deny" }));
  wc.on("will-navigate", (e) => leaving(e, e.url));
  wc.on("will-prevent-unload", (e) => e.preventDefault());
  if (!over) wc.on("paint", (_e, _dirty, image) => {
    if (!shown) return;
    const size = image.getSize();
    if (size.width === W && size.height === H) sendPicture(image);
    else if (size.width) { console.error(`picture is ${size.width} x ${size.height}, not ${W} x ${H}`); app.exit(1); }
  });
  wc.on("render-process-gone", (_e, d) => { console.error(`page gone: ${d.reason}`); app.exit(1); });
  wc.on("console-message", (e) => { if (e.level === "error") console.error(`page: ${e.message}`); });
  // In a song the page looks for GTA's next draw more often. It still draws only once for each.
  ipcMain.on("song", (_e, on) => { song = !!on; if (!over) wc.setFrameRate(song ? 120 : menuRate()); });
  ipcMain.on("menus", (_e, on) => say(`menus ${on ? 1 : 0}`));
  ipcMain.on("config", (_e, key, value) => { if (/^[a-z_]{1,40}$/.test(key) && Number.isFinite(value)) say(`config ${key} ${Math.round(value)}`); });
  ipcMain.on("pace", (_e, text) => { if (typeof text === "string") say(text.slice(0, 200)); });
  wc.debugger.attach("1.3");
  if (!over) wc.setFrameRate(menuRate());
  try { await wc.loadURL(HOME); } catch (e) { console.error(`could not load ${HOME}: ${e.message}`); return app.exit(1); }
  await wc.debugger.sendCommand("Emulation.setFocusEmulationEnabled", { enabled: true });   // menus show the selected item
  loaded = true;
  place();
  state();
  if (lastPad) commands.pad(...lastPad);
  say("ready");
}

let gta = null;                                     // x, y, width, height of GTA's window on its monitor
function place() { if (over && gta && win && page) win.webContents.send("glass", { gta }); }
let where = null;                         // on Windows: GTA's picture on the desktop. The window covers just that
function cover() {
  if (!where || !win) return;
  const [x, y, width, height] = where;
  win.setBounds(screen.screenToDipRect(null, { x, y, width, height }));
}
function raise() {                        // GTA may be a window that stays on top itself, and comes back over ours
  if (!win || !shown) return;
  win.setAlwaysOnTop(true, "screen-saver");
  win.moveTop();
}
if (WINDOWS && over) setInterval(raise, 700);
function tell(m) { page.send("rh", m); }

function state() {
  if (over && win) { if (shown) { win.showInactive(); if (WINDOWS) raise(); } else win.hide(); }
  if (!loaded) return;
  const wc = page;
  if (!over) wc.setFrameRate(song ? 120 : menuRate());
  wc.setAudioMuted(!shown);
  tell({ kind: "state", shown, lead: offset / 1000, fps, big: over });
  if (over) return;
  if (shown) { wc.startPainting(); wc.invalidate(); } else wc.stopPainting();
}

// ---------------------------------------------------------------- messages from the mod
const commands = {
  show() { shown = true; state(); },
  hide() { shown = false; next = null; state(); },
  set(ms, rate, lead, by) {
    steps = by === "1";
    ahead = Math.max(-60, Math.min(60, Number(lead) || 0));
    offset = Math.max(0, Math.min(250, Number(ms) || 0)); fps = Math.max(10, Math.min(over ? 240 : 60, Number(rate) || 60)); state(); },
  pad(ns, ...v) {
    lastPad = [ns, ...v];                           // the page may still be loading: it gets the newest then
    if (!loaded) return;
    const age = Number(process.hrtime.bigint() - BigInt(ns)) / 1e6;     // both sides read the same clock
    tell({ kind: "pad", age: Math.max(0, Math.min(200, age)), v: v.map(Number) });
  },
  beat(n, ns, period) { if (loaded && shown) tell({ kind: "beat", n: Number(n), at: Number(ns) / 1e6, period: Number(period) / 1e6 }); },
  mouse(...v) {
    if (!loaded || !shown) return;
    const [x, y, buttons, wheel] = v.map(Number), at = { x, y, pointerType: "mouse" };
    const send = (m) => page.debugger.sendCommand("Input.dispatchMouseEvent", { ...at, ...m }).catch(() => {});
    const change = buttons ^ mouse.buttons;
    mouse.buttons = buttons;
    if (x !== mouse.x || y !== mouse.y) send({ type: "mouseMoved", buttons, button: buttons & 1 ? "left" : "none" });
    for (const [bit, button] of [[1, "left"], [2, "right"]]) if (change & bit) {
      if (buttons & bit) {
        const now = performance.now();
        mouse.count = button === mouse.last && now - mouse.when < 400 && Math.hypot(x - mouse.px, y - mouse.py) < 12 ? mouse.count + 1 : 1;
        Object.assign(mouse, { last: button, when: now, px: x, py: y });
      }
      send({ type: buttons & bit ? "mousePressed" : "mouseReleased", button, buttons, clickCount: mouse.count });
    }
    if (wheel) send({ type: "mouseWheel", deltaX: 0, deltaY: -wheel * 90 });
    mouse.x = x; mouse.y = y;
  },
  glass(...v) {
    if (!loaded || !shown || !over) return;
    if (v[0] === "gone") return win.webContents.send("glass", { gone: true });
    win.webContents.send("glass", { q: v.slice(0, 8).map(Number), w: Number(v[8]), h: Number(v[9]), lead: ahead, ms: Number(v[10]) / 1e6, n: Number(v[11]) || 0, steps });
  },
  window(...v) { where = v.map(Number); cover(); },
  setup(hex) {                                      // the mod's settings, for the page's own settings screen
    try { setup = JSON.parse(Buffer.from(hex, "hex").toString("utf8")); } catch { return; }
    if (loaded) tell({ kind: "setup", list: setup });
  },
  key(vk, down, repeat, mods, hex) {
    if (!loaded) return;
    const k = keyOf(Number(vk), Number(mods), hex ? Buffer.from(hex, "hex").toString("utf8") : "");
    if (k) page.debugger.sendCommand("Input.dispatchKeyEvent", { ...k, type: down === "1" ? (k.text ? "keyDown" : "rawKeyDown") : "keyUp", text: down === "1" ? k.text : undefined, autoRepeat: repeat === "1" }).catch(() => {});
  },
};
let setup = null, rest = "";
input.setEncoding("utf8");
input.on("data", (chunk) => {
  rest += chunk;
  const lines = rest.split("\n");
  rest = lines.pop();
  for (const l of lines) { const [name, ...args] = l.trim().split(" "); if (Object.hasOwn(commands, name)) commands[name](...args); }
});
for (const end of ["end", "close", "error"]) input.on(end, () => app.exit(0));
output.on("error", () => app.exit(0));

// From over.cpp: where GTA's window is, and that it went to another monitor.
if (over && !WINDOWS) {
  let part = "";
  // A socket, not a file stream: that one waits in a thread, and the program could not quit.
  const news = new (require("net").Socket)({ fd: 4, readable: true, writable: false });
  news.setEncoding("utf8");
  news.on("error", () => {});                      // none, on a desktop that can't say
  news.on("data", (chunk) => {
    part += chunk;
    const lines = part.split("\n");
    part = lines.pop();
    for (const l of lines) {
      const [name, ...v] = l.split(" ");
      if (name === "window") { gta = v.map(Number); place(); }
      else if (name === "screen" && win && shown) { win.hide(); setTimeout(() => { if (shown) win.showInactive(); }, 30); }   // made anew, over there
    }
  });
}

app.on("window-all-closed", () => app.exit(0));
app.whenReady().then(start);
