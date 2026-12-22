// Added to the page by run.sh only: says what happened, on the page's error log.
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
