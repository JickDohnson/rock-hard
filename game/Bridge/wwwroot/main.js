// Rock Hard: starts YARG.Core (C#, WebAssembly) and the three.js highway, then hands over to the menus.
//  - ui.js: menus, song select, settings, pause, results
//  - play.js: a song being played (audio, clock, input, game loop, HUD)
//  - library.js / sng.js: finding and reading songs; settings.js: saved settings
import { dotnet } from "./_framework/dotnet.js";
import { Stage3D, HIGHWAY_LENGTHS } from "./stage3d.js";
import { settings, laneColors } from "./settings.js";
import { initPlay, devEnd, stepTo, perfStats } from "./play.js";
import { initThemes } from "./themes.js";
import { initUI, loadingText, addSongs } from "./ui.js";
import { scanFileList } from "./library.js";

const stage = new Stage3D(document.getElementById("highway"), { quality: settings.graphics, colors: laneColors(), trackLength: HIGHWAY_LENGTHS[settings.highwayLength] || HIGHWAY_LENGTHS.normal });
let G;
try {
  const [runtime] = await Promise.all([dotnet.create(), stage.load()]);
  G = (await runtime.getAssemblyExports("RhythmBridge")).RhythmBridge.Game;
} catch (e) {
  loadingText(`The game failed to start: ${e.message}`, true);
  throw e;
}

initThemes(stage);
const hooks = initUI(G, stage);
initPlay(G, stage, hooks);

// Local testing only: load songs from the dev server's /__songs/ folder.
if (location.hostname === "localhost" || location.hostname === "127.0.0.1") {
  globalThis.__rhythm = {
    G, stage, devEnd, stepTo,
    perf() { const p = { ...perfStats }; for (const k of Object.keys(perfStats)) perfStats[k] = 0; return p; },
    async addDev(names) {
      const files = [];
      for (const name of names) {
        const base = `/__songs/${encodeURIComponent(name)}/`;
        const list = await (await fetch(base)).json();
        for (const n of list) {
          if (/\.(txt|rtf)$/i.test(n)) continue;   // videos stay: Settings → Video backgrounds
          const blob = await (await fetch(base + encodeURIComponent(n))).blob();
          const f = new File([blob], n);
          f.relPath = `${name}/${n}`;
          files.push(f);
        }
      }
      return addSongs(await scanFileList(files));
    },
  };
}
