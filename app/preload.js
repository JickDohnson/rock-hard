// Gives the page a controller fed by the mod, and tells it when the app is closed on the phone.
const { ipcRenderer, contextBridge } = require("electron");
let deliver = () => {};
ipcRenderer.on("rh", (_e, m) => deliver(m));
contextBridge.executeInMainWorld({
  args: [(fn) => { deliver = fn; }, (on) => ipcRenderer.send("song", on), (text) => ipcRenderer.send("pace", text), (on) => ipcRenderer.send("menus", on), (key, value) => ipcRenderer.send("config", key, value)],
  func: (listen, inSong, pace, menus, config) => {
    globalThis.phoneConfig = config;
    globalThis.phoneMenus = menus;
    globalThis.phoneSong = inSong; globalThis.phonePace = pace;
    let clock = Infinity;     // the mod's clock to the page's: the quickest message is the truest
    // PengVIn's button bits (GameInput) → the web's standard pad: A B X Y LB RB LT RT View Menu LS RS up down left right.
    const BITS = [2, 3, 4, 5, 10, 11, -1, -1, 1, 0, 12, 13, 6, 7, 8, 9, -1];
    let pad = null, axes = [0, 0, 0, 0], at = 0, hidden = true;
    const down = BITS.map(() => 0), tapped = BITS.map(() => false);
    let readAt = 0, readTaps = [];
    navigator.getGamepads = () => {
      if (!pad || hidden) return [];
      const now = performance.now();
      if (now - readAt > 4) {          // a new frame: a tap shorter than a frame was seen once, so let it go
        for (const i of readTaps) tapped[i] = false;
        readTaps = []; readAt = now;
      }
      tapped.forEach((t, i) => { if (t && !readTaps.includes(i)) readTaps.push(i); });
      return [{ ...pad, timestamp: at, axes: axes.slice(), buttons: down.map((v, i) => ({ pressed: v > 0.5 || tapped[i], touched: v > 0 || tapped[i], value: Math.max(v, tapped[i] ? 1 : 0) })) }];
    };
    Object.defineProperty(document, "hidden", { configurable: true, get: () => hidden });
    Object.defineProperty(document, "visibilityState", { configurable: true, get: () => (hidden ? "hidden" : "visible") });
    listen((m) => {
      if (m.kind === "pad") {
        const [buttons, lx, ly, rx, ry, lt, rt, guitar] = m.v;
        pad ??= { id: "GTA controller (STANDARD GAMEPAD)", index: 0, connected: true, mapping: "standard" };
        pad.guitar = !!guitar;                    // play.js: its tilt is star power
        at = performance.now() - m.age;
        axes = [lx, -ly, rx, -ry];
        BITS.forEach((bit, i) => {
          const v = i === 6 ? lt : i === 7 ? rt : bit >= 0 && buttons & (1 << bit) ? 1 : 0;
          if (v > 0.5 && down[i] <= 0.5) tapped[i] = true;
          down[i] = v;
        });
      } else if (m.kind === "setup") {
        globalThis.phoneSettings = m.list;        // ui.js: the settings' tab "In the title"
        dispatchEvent(new Event("phonesettings"));
      } else if (m.kind === "beat") {
        clock = Math.min(clock, performance.now() - m.at);
        globalThis.phoneBeat = { n: m.n, at: m.at + clock, period: m.period };   // play.js: GTA drew the phone
      } else if (m.kind === "state") {
        globalThis.pictureLead = m.lead;          // play.js draws the highway this much ahead
        globalThis.windowRate = m.big ? m.fps : 0;   // play.js: a window of its own, the most frames a second
        globalThis.pictureRate = m.fps;           // stage3d.js: frames asked for a second
        if (hidden === !m.shown) return;
        hidden = !m.shown;
        down.fill(0); tapped.fill(false);
        document.dispatchEvent(new Event("visibilitychange"));   // hidden: the game pauses its song
      }
    });
  },
});
