// Added to the page by run.sh only: says what happened, on the page's error log.
// With RH_GUITAR: as somebody has it who bound a modkit guitar the old way.
if (globalThis.REBOUND) localStorage.setItem("rhythm.settings", JSON.stringify({ pad: { green: 0, red: 1, yellow: 4, blue: 3, orange: 8, strumUp: 12, strumDown: 13, starPower: -1, pause: -1, whammy: -1 }, padAxes: { whammy: 0, tilt: 2 } }));
const say = (t) => console.error(`TEST ${t}`);
let was = "";
globalThis.onDemo = (t) => {
  if (t === "ready") setTimeout(() => { say(`wide ${innerWidth}`); say("menu"); }, 300); else say(t);
  if (t === "song started") setTimeout(async () => { say(`lead ${globalThis.pictureLead}`); say(`audio ${(await import("./play.js")).audio.ac?.state}`); }, 1500);
};
setInterval(async () => {
  const on = ["mMain", "mSongs", "mSetup", "mPause", "mResults", "mSettings"].find((id) => !document.getElementById(id).hidden) || "playing";
  if (on !== was) { was = on; say({ mMain: "main", mSongs: "songs", mSetup: "setup", mPause: "paused true", mResults: "results", mSettings: "in settings" }[on] || on); }
  const spots = { settings: "[data-go=settings]", play: "[data-go=songs]", lyrics: "#lyricsOn", graphics: "#graphics" };
  for (const [name, q] of Object.entries(spots)) { const r = [...document.querySelectorAll(q)].find((e) => e.offsetParent)?.getBoundingClientRect(); const at = r && `${Math.round(r.x + r.width / 2)} ${Math.round(r.y + r.height / 2)}`; if (at && at !== spotted[name]) say(`spot ${name} ${spotted[name] = at}`); }
}, 100);
const spotted = {};
addEventListener("focusin", (e) => { if (e.target.dataset?.go) say(`lit ${e.target.dataset.go}`); });
addEventListener("change", (e) => { if (e.target.id === "lyricsOn") say(`lyrics ${e.target.checked}`); if (e.target.id === "graphics") say(`graphics ${e.target.value}`); });
fetch("https://example.com").catch(() => {});
// test/win/track.py: one flat colour in place of the game, so that its edges can be told from the phone's.
if (globalThis.FLAT) document.body.append(Object.assign(document.createElement("div"), { style: "position:fixed;inset:0;background:#ff00ff;z-index:2147483646" }));
// test/win/settings.txt: the settings' tab "In the title": opens it and switches something there.
if (globalThis.SETUP) setTimeout(async () => {
  const wait = (ms) => new Promise((r) => setTimeout(r, ms)), at = (k) => document.querySelector(`#gtaRows [data-key=${k}]`);
  document.querySelector("[data-go=settings]").click(); await wait(400);
  say(`tab hidden ${document.getElementById("gtaTab").hidden}`);
  document.getElementById("gtaTab").click(); await wait(400); say("gta tab"); await wait(1500);
  // Down and up between the rows of tabs, then out of them.
  const key = async (k) => { document.activeElement.dispatchEvent(new KeyboardEvent("keydown", { key: k, code: k, bubbles: true })); await wait(80); return document.activeElement.dataset.tab || "pane"; };
  document.querySelector("[data-tab=customize]").focus(); await wait(80);
  say(`tabs ${await key("ArrowDown")} ${await key("ArrowUp")} ${await key("ArrowRight")} ${await key("ArrowDown")} ${await key("ArrowDown")}`);
  document.getElementById("gtaTab").click(); await wait(200);
  at("console_window").click(); await wait(200); at("window").click();
  if (!at("no_sandbox")) {                       // on Linux: a list too, and what the page must not reach
    const place = at("console_menu"); place.value = 2; place.dispatchEvent(new Event("change", { bubbles: true }));
    globalThis.phoneConfig("no_sandbox", 1); globalThis.phoneConfig("no_such", 1);
  }
  const t = at("glass_ahead_ms"); t.value = 20; t.dispatchEvent(new Event("input", { bubbles: true })); await wait(1000);
  say(`gta ${at("window").checked} ${at("console_window").checked} ${t.value} ${document.querySelectorAll("#gtaRows label").length}`);
  t.focus(); let seen = t.value; setInterval(() => { if (t.value !== seen) say(`gta tracking ${seen = t.value}`); }, 50);
}, 3500);
