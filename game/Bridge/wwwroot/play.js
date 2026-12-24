// A song being played: audio, the song clock, player input, the game loop, the HUD, and pause.
// YARG.Core (G) does hit detection and scoring; stage3d.js draws the highway.
import { settings, ACTIONS, keyMap, readPads } from "./settings.js";
import { bytesOf, blobOf, stemsOf, backgroundOf, videoType, AUDIO_EXT } from "./library.js";
import { customBackground } from "./bg.js";
import { routeMogg, moggNative, decodeMoggSoftware, decodeMoggSlice, moggToWav } from "./rockband.js";

const $ = (id) => document.getElementById(id);
const LEAD_IN = 2.0;   // seconds before the song starts
const STEM_FOR = { 0: "guitar", 1: "bass", 2: "rhythm", 3: "guitar", 4: "keys" };
// Update() event kinds (see Game.cs)
const EV = { HIT: 1, MISS: 2, OVERSTRUM: 3, PHRASE: 4, SP: 5, SP_READY: 6, SUS_START: 7, SUS_END: 8, COMBO_RESET: 9, PHRASE_MISS: 10,
  SOLO_START: 11, SOLO_PROGRESS: 12, SOLO_END: 13, CODA_START: 14, CODA_LANE: 15, CODA_END: 16 };
const ENGINE_ACTION = Object.fromEntries(ACTIONS.map((a) => [a.id, a.engine]));

// Rock meter: YARG.Core's happiness math (EngineManager.FailMeter) with its "Casual" rock meter preset.
// A full miss costs 1/42, a hit gains a quarter of that; Casual halves miss damage, doubles hit recovery,
// and makes overstrums cost 0.111 of a miss. Hits during star power gain 5x. The song can't be failed.
const ROCK = { start: 0.833, miss: (1 / 42) * 0.5, hit: (1 / 42 / 4) * 2.0, overstrum: (1 / 42) * 0.111, starPower: 5.0 };

// ---------------------------------------------------------------- audio mixer
export const audio = {
  ac: null, master: null, song: null, sfx: null, buffers: {},
  ensure() {
    if (this.ac) return this.ac;
    this.ac = new AudioContext({ latencyHint: "interactive" });
    // A safety limiter on everything: sound effects ride on top of the song, and the sum mustn't clip.
    this.limiter = this.ac.createDynamicsCompressor();
    this.limiter.threshold.value = -2; this.limiter.knee.value = 0; this.limiter.ratio.value = 20; this.limiter.attack.value = 0.002; this.limiter.release.value = 0.12;
    this.master = this.ac.createGain(); this.master.connect(this.limiter).connect(this.ac.destination);
    this.song = this.ac.createGain(); this.song.connect(this.master);
    this.sfx = this.ac.createGain(); this.sfx.connect(this.master);
    this.apply();
    return this.ac;
  },
  apply() {
    if (!this.ac) return;
    this.master.gain.value = STEP ? 0 : settings.volMaster;   // ?step (tests, recordings) is silent
    this.song.gain.value = settings.volSong;
    this.sfx.gain.value = settings.volSfx;
  },
  async loadSfx() {
    const ac = this.ensure();
    const names = ["note_miss", "overstrum_1", "overstrum_2", "overstrum_3", "overstrum_4", "starpower_award",
      "starpower_deploy", "starpower_ready", "starpower_release", "star", "star_gold"];
    await Promise.all(names.filter((n) => !this.buffers[n]).map(async (n) => {
      try { this.buffers[n] = await ac.decodeAudioData(await (await fetch(new URL(`assets/sfx/${n}.mp3`, import.meta.url))).arrayBuffer()); } catch { /* optional */ }
    }));
  },
  play(name, volume = 0.6) {
    const buf = this.buffers[name];
    if (!buf || !this.ac) return;
    const src = this.ac.createBufferSource();
    const gain = this.ac.createGain();
    gain.gain.value = volume;
    src.buffer = buf;
    src.connect(gain).connect(this.sfx);
    src.start();
  },
};

// ---------------------------------------------------------------- state
let G, stage, hooks;
let current = null;          // { entry, opened, instrument, difficulty }
let decoded = { id: null, list: [] };
let stems = [];              // { name, gain, source }
let stemGain = null;
let playing = false, paused = false, resuming = false;
let startAt = 0, delay = 0, offset = 0, fakeStart = 0, pausedAt = 0, outTs = null;
// A mogg this browser can't decode in one go plays streamed through an <audio> element instead
// (some Chromium builds can't decode 10-channel Vorbis but can play it).
let stream = null;   // { el, url, src, started, timer }
let length = 0, lastUpdate = -Infinity, lastFrame = 0;
let maxCombo = 0, lastStats = null, phrases = 0, rock = ROCK.start, isBass = false;
let spWasReady = false, lastStarsWhole = 0, lastMult = 1, maxComboShown = 0;
let autoNext = 0, autoHeld = 0, autoNote = 0, autoSus = [];   // autoplay: next note, frets down, last note, running sustains
let loopId = 0;
let lyrics = [], lyricIdx = 0, lyricShown = -1, lyricSung = -1;   // phrases, current phrase, what's on screen             // one game loop at a time (restart starts a new one)
const AUTOPLAY = new URLSearchParams(location.search).has("autoplay") && ["localhost", "127.0.0.1"].includes(location.hostname);
// ?autoplay=0.8 plays only that share of the notes (the same ones every time), to see what misses do.
const AUTO_RATE = Math.min(1, Number(new URLSearchParams(location.search).get("autoplay")) || 1);
// Local testing / video capture only: ?step runs silently and only moves when stepTo() is called, so a
// recorder can step the song a frame at a time and screenshot each one.
const STEP = new URLSearchParams(location.search).has("step") && ["localhost", "127.0.0.1"].includes(location.hostname);

export const isPlaying = () => playing;

// The engine's hit window for the started part, [early, late] seconds (shown when the setting is on).
let hitWindow = [];
export const currentHitWindow = () => hitWindow;
export function applyHitWindow() { stage?.setHitWindow(settings.showHitWindow && hitWindow.length === 2 ? hitWindow : null); }
export const isPaused = () => paused;

// hooks: { onFinish(result), onPause(), countdown(n | 0) }
export function initPlay(g, s, h) {
  G = g; stage = s; hooks = h;
  addEventListener("keydown", onKey);
  addEventListener("keyup", onKey);
  addEventListener("blur", () => keysDown.clear());   // key-ups away from the window never arrive
  // The phone app was closed or the phone put away: the song pauses.
  document.addEventListener("visibilitychange", () => { if (document.hidden && playing && !paused) pause(); });
}

// ---------------------------------------------------------------- clock
function refreshTimestamp() {
  const ts = audio.ac?.getOutputTimestamp?.();
  outTs = ts && ts.performanceTime > 0 ? ts : null;
}
// What the player is hearing right now, in chart seconds. getOutputTimestamp() says which audio
// time is leaving the speakers at a given performance.now().
function heardAt(perfMs) {
  const ac = audio.ac;
  return outTs
    ? outTs.contextTime + (perfMs - outTs.performanceTime) / 1000
    : ac.currentTime - (ac.outputLatency || 0) - (ac.baseLatency || 0) + (perfMs - performance.now()) / 1000;
}
function songTimeAt(perfMs) {
  if (practice.on) {
    // Practice plays through <audio> (it can slow down without changing pitch): its clock is the song's.
    if (practice.els.length) return practice.els[0].currentTime - delay - offset;
    return practice.start - PRACTICE_LEAD + (perfMs - fakeStart) / 1000 * practice.speed - offset;
  }
  if (stream) return stream.started ? stream.el.currentTime - delay - offset : (perfMs - fakeStart) / 1000 - LEAD_IN - offset;
  if (!stems.length) return (perfMs - fakeStart) / 1000 - LEAD_IN - offset;
  return heardAt(perfMs) - startAt - delay - offset;
}
export { heardAt, refreshTimestamp };

// The clock the game runs on: the audio clock, smoothed and never going backwards. Firefox's audio
// timestamps arrive in coarse steps, so the raw time can tick back a few milliseconds; the engine must
// never see that (star power's drain is unsigned, so time going back drains the whole bar at once).
let clockT = null, clockAt = 0;
function gameTime(now) {
  const raw = songTimeAt(now);
  if (clockT === null) { clockT = raw; clockAt = now; return Math.max(raw, lastUpdate); }
  const pred = clockT + (now - clockAt) / 1000 * (practice.on ? practice.speed : 1);
  // Small differences are jitter: follow the prediction and drift toward the audio. Big ones are real
  // (a seek, a stall): jump.
  const t = Math.abs(raw - pred) > 0.05 ? raw : pred + (raw - pred) * 0.1;
  clockT = Math.max(t, lastUpdate); clockAt = now;
  return clockT;
}

// ---------------------------------------------------------------- input
function sendInput(action, pressed, perfMs) {
  const t = Math.max(songTimeAt(perfMs), lastUpdate); // never feed the engine a time it already passed
  G.Input(t, action, pressed);
  if (action <= 4) stage.pressed[action] = pressed;
  if (pressed && (action === 6 || action === 7)) stage.strum();   // frets only jump on a hit (stage.hit)
  if (action === 8) stage.whammy();                               // held tails ripple
}

const keysDown = new Set();   // keys held right now (kept through a pause, so held frets carry on after it)
function onKey(e) {
  if (e.type === "keyup") keysDown.delete(e.code); else keysDown.add(e.code);
  if (e.type === "keyup" && stage?.whammyKey && keyMap().get(e.code) === "whammy") stage.whammyKey = false;   // even when paused
  if (!playing || paused) return;
  const id = keyMap().get(e.code);
  if (!id) return;
  e.preventDefault();
  if (id === "pause") { if (e.type === "keydown" && !e.repeat) pause(); return; }
  if (id === "whammy") {   // held: keeps whammying
    stage.whammyKey = e.type === "keydown";
    if (e.type === "keydown") sendInput(8, true, e.timeStamp);
    return;
  }
  if (e.type === "keydown" && e.repeat) return;
  sendInput(ENGINE_ACTION[id], e.type === "keydown", e.timeStamp);
}

// ---------------------------------------------------------------- touch (phones and tablets)
// The lower part of the screen is five columns, one per fret: touching anywhere in a column holds that
// fret (several fingers for chords; sliding a finger moves to the next fret). There's nothing to strum
// on a touch screen, so touch play uses YARG's All taps modifier (notes are hit by pressing the frets),
// with open notes turned into greens. ★ deploys star power; ❚❚ pauses.
const NOTE_TYPE_MODS = 1 | 2 | 4 | 8 | 16, ALL_TAPS = 4, OPENS_TO_GREENS = 2048;
export function touchActive() {
  const m = settings.touchControls || "auto";
  return m === "on" || (m === "auto" && matchMedia("(pointer: coarse)").matches);
}
// The modifiers a run actually uses: with touch controls, All taps (and opens to greens) on top.
export const touchMods = (mods) => (touchActive() ? ((mods | 0) & ~NOTE_TYPE_MODS) | ALL_TAPS | OPENS_TO_GREENS : mods | 0);
const touchPad = $("touchPad"), touchBtns = $("touchBtns");
const touch = { on: false, lanes: new Map(), count: [0, 0, 0, 0, 0] };   // pointer → lane; fingers per lane
let touchPlaced = false;
function laneAt(clientX) {
  const r = stage.renderer.domElement.getBoundingClientRect();
  const xs = stage.fretsOnScreen().map((p) => p.x * (r.width / (stage.cssW || r.width)) + r.left);
  let best = 0;
  for (let i = 1; i < xs.length; i++) if (Math.abs(xs[i] - clientX) < Math.abs(xs[best] - clientX)) best = i;
  return best;
}
function touchLane(lane, down, t) {
  touch.count[lane] = Math.max(0, touch.count[lane] + (down ? 1 : -1));
  if (down && touch.count[lane] === 1) sendInput(lane, true, t);
  if (!down && touch.count[lane] === 0) sendInput(lane, false, t);
  touchPad.children[lane]?.classList.toggle("on", touch.count[lane] > 0);
}
function touchClear() {
  touch.lanes.clear(); touch.count.fill(0);
  for (const el of touchPad.children) el.classList.remove("on");
}
// Shows the touch controls while a song is playing (not paused), and lines the columns up with the frets.
function syncTouch() {
  touch.on = playing && !paused && touchActive();
  touchPad.hidden = !touch.on; touchBtns.hidden = !touch.on;
  if (!touch.on) { touchClear(); return; }
  const r = stage.renderer.domElement.getBoundingClientRect(), s = r.width / (stage.cssW || r.width);
  const pts = stage.fretsOnScreen(), xs = pts.map((p) => p.x * s);
  const sorted = [...xs].sort((a, b) => a - b), gap = sorted[1] - sorted[0];
  xs.forEach((x, lane) => {
    const el = touchPad.children[lane];
    el.style.left = `${x - gap / 2}px`; el.style.width = `${gap}px`;
    el.style.setProperty("--c", `#${(stage.laneColors[lane] ?? 0xffffff).toString(16).padStart(6, "0")}`);
  });
  touchPad.style.top = `${Math.max(0, pts[0].y * s - r.height * 0.3)}px`;   // from a little above the frets down
}
touchPad.replaceChildren(...Array.from({ length: 5 }, () => document.createElement("i")));
touchPad.addEventListener("pointerdown", (e) => {
  if (!touch.on) return;
  e.preventDefault();
  try { touchPad.setPointerCapture(e.pointerId); } catch { /* fine without */ }
  const lane = laneAt(e.clientX);
  touch.lanes.set(e.pointerId, lane);
  touchLane(lane, true, e.timeStamp);
});
touchPad.addEventListener("pointermove", (e) => {
  const was = touch.lanes.get(e.pointerId);
  if (was === undefined || !touch.on) return;
  const lane = laneAt(e.clientX);
  if (lane === was) return;
  touch.lanes.set(e.pointerId, lane);
  touchLane(was, false, e.timeStamp); touchLane(lane, true, e.timeStamp);
});
const touchUp = (e) => {
  const lane = touch.lanes.get(e.pointerId);
  if (lane === undefined) return;
  touch.lanes.delete(e.pointerId);
  if (touch.on) touchLane(lane, false, e.timeStamp);
};
touchPad.addEventListener("pointerup", touchUp);
touchPad.addEventListener("pointercancel", touchUp);
touchPad.addEventListener("contextmenu", (e) => e.preventDefault());
$("touchSp").addEventListener("pointerdown", (e) => { e.preventDefault(); if (touch.on) { sendInput(9, true, e.timeStamp); sendInput(9, false, e.timeStamp + 1); } });
$("touchPause").addEventListener("click", () => pause());
addEventListener("resize", () => { if (touch.on) requestAnimationFrame(syncTouch); });

const padState = new Map();
const axisState = new Map();   // pad index → { whammy, tiltRest, tilted, lastWhammy }
function pollAxes(pad, at) {
  const A = settings.padAxes || {};
  const tilt = A.tilt === -2 ? (pad.guitar ? 3 : -1) : A.tilt;
  let st = axisState.get(pad.index);
  if (!st || st.guitar !== pad.guitar) { st = { whammy: null, guitar: pad.guitar, tiltRest: pad.axes[tilt] ?? 0, tilted: false, lastWhammy: 0 }; axisState.set(pad.index, st); }
  // Whammy: any real movement of the bar counts (the engine keeps star power whammy going for a moment).
  const w = pad.axes[A.whammy];
  if (A.whammy >= 0 && w !== undefined) {
    if (st.whammy !== null && Math.abs(w - st.whammy) > 0.04 && at - st.lastWhammy > 30) { sendInput(8, true, at); st.lastWhammy = at; }
    st.whammy = w;
  }
  // Tilt: raising the neck well away from where it rests deploys star power, like the star power button.
  const tv = pad.axes[tilt];
  if (tilt >= 0 && tv !== undefined) {
    const up = Math.abs(tv - st.tiltRest) > 0.6;
    if (up && !st.tilted) { sendInput(9, true, at); sendInput(9, false, at + 1); }
    st.tilted = up;
  }
}
function pollPads() {
  for (const pad of readPads()) {
    pollAxes(pad, pad.timestamp || performance.now());
    const prev = padState.get(pad.index) || [];
    const now = pad.buttons.map((b) => b.pressed);
    for (const a of ACTIONS) {
      const btn = settings.pad[a.id];
      if (btn == null || btn < 0 || now[btn] === undefined || now[btn] === !!prev[btn]) continue;
      if (a.id === "pause") { if (now[btn]) { padState.set(pad.index, now); pause(); return; } continue; }
      sendInput(a.engine, now[btn], pad.timestamp || performance.now());
    }
    padState.set(pad.index, now);
  }
}
// Takes the controllers' buttons as they are now, so a button already down (the one that picked Ready or
// Resume) doesn't act. With `frets`, frets still held count as just pressed: after a pause, the engine
// was told they were let go, so holding through the countdown keeps holding.
function syncPads(frets = false) {
  axisState.clear();   // tilt's resting position is read again
  const fretButtons = frets ? new Set(ACTIONS.filter((a) => a.engine <= 4).map((a) => settings.pad[a.id])) : null;
  for (const pad of readPads()) padState.set(pad.index, pad.buttons.map((b, k) => b.pressed && !fretButtons?.has(k)));
}

// ---------------------------------------------------------------- HUD
const hud = {
  stars: $("stars"), score: $("score"), streak: $("streak"),
  rock: $("rockMeter"), callout: $("callout"), progress: $("progress"),
};
hud.stars.replaceChildren(...Array.from({ length: 5 }, () => { const s = document.createElement("span"); s.append(document.createElement("i")); return s; }));
let calloutTimer = 0;
function callout(text, sp = false, ms = 1400) {
  hud.callout.textContent = text;
  hud.callout.classList.toggle("sp", sp);
  hud.callout.classList.add("show");
  clearTimeout(calloutTimer);
  calloutTimer = setTimeout(() => hud.callout.classList.remove("show"), ms);
}
// Rock meter: a half-dial from red through yellow to green, with a chrome needle.
function drawRock(value) {
  const c = hud.rock.getContext("2d"), W = hud.rock.width, H = hud.rock.height;
  const cx = W / 2, cy = H - 14, r = Math.min(W / 2, H) - 22;
  c.clearRect(0, 0, W, H);
  const zones = [[0, 0.33, "#e8323a"], [0.33, 0.66, "#f2d22e"], [0.66, 1, "#3ddc56"]];
  c.lineWidth = 16;
  for (const [a, b, col] of zones) {
    c.strokeStyle = col; c.globalAlpha = value >= a ? 1 : 0.35;
    c.beginPath(); c.arc(cx, cy, r, Math.PI + a * Math.PI, Math.PI + b * Math.PI); c.stroke();
  }
  c.globalAlpha = 1;
  c.lineWidth = 3; c.strokeStyle = "#9aa9b9";
  c.beginPath(); c.arc(cx, cy, r + 11, Math.PI, 0); c.stroke();
  c.beginPath(); c.arc(cx, cy, r - 11, Math.PI, 0); c.stroke();
  const ang = Math.PI + value * Math.PI;
  const grad = c.createLinearGradient(cx, cy - 4, cx, cy + 4);
  grad.addColorStop(0, "#ffffff"); grad.addColorStop(0.5, "#8592a3"); grad.addColorStop(1, "#e9eef3");
  c.strokeStyle = grad; c.lineWidth = 5; c.lineCap = "round";
  c.beginPath(); c.moveTo(cx, cy); c.lineTo(cx + Math.cos(ang) * (r + 4), cy + Math.sin(ang) * (r + 4)); c.stroke();
  c.fillStyle = "#dfe6ee"; c.beginPath(); c.arc(cx, cy, 8, 0, Math.PI * 2); c.fill();
}
const starCache = new WeakMap();
export function setStars(el, value) {
  const q = Math.round(value * 100);
  if (starCache.get(el) === q) return;
  starCache.set(el, q);
  const spans = el.children;
  for (let i = 0; i < 5; i++) {
    const f = Math.max(0, Math.min(1, value - i));
    spans[i].classList.toggle("full", f >= 1);
    spans[i].style.setProperty("--f", `${Math.round(f * 100)}%`);
  }
  el.classList.toggle("gold", value >= 6);
}

// ---------------------------------------------------------------- start / stop
// A Rock Band package's mogg is decoded once into one multichannel buffer; each stem is a route out of it
// ({ name, buffer, mogg }), so nothing is copied.
async function decodeStems(entry, opened) {
  if (decoded.id === entry.id && decoded.list.length) return decoded.list;
  decoded = { id: null, list: [] };   // free the previous song's audio first
  const ac = audio.ensure();
  const files = opened.files;
  if (opened.mogg) {
    let list = [];
    // The browser's own decoder, else the WebAssembly one, else streamed through <audio> (see `stream`).
    let buf = null;
    if (await moggNative(ac, opened.mogg.ogg)) { try { buf = await ac.decodeAudioData(await opened.mogg.ogg.arrayBuffer()); } catch { /* below */ } }
    if (!buf) { try { buf = await decodeMoggSoftware(ac, opened.mogg.ogg); } catch { /* streamed */ } }
    list = opened.mogg.stems.map((st) => ({ name: st.name, buffer: buf, mogg: opened.mogg, streamed: !buf }));
    decoded = { id: entry.id, list };
    return list;
  }
  const { stems: names, preview } = stemsOf(files);
  const use = names.length ? names : preview ? [preview] : [];
  const list = [];
  await Promise.all(use.map(async (name) => {
    try {
      const buf = await ac.decodeAudioData((await bytesOf(files.get(name))).slice().buffer);
      list.push({ name: name.replace(AUDIO_EXT, ""), buffer: buf });
    } catch { /* this browser can't decode that file; skip it */ }
  }));
  decoded = { id: entry.id, list };
  return list;
}

// ---------------------------------------------------------------- song background (video or image)
// Clone Hero's song.ini timing: video_start_time (ms) is where in the video the song starts; a negative
// value holds the video back that long. video_end_time stops it early; video_loop repeats it.
const bgVideo = $("bgVideo"), bgImage = $("bgImage");
const bg = { on: false, url: null, imgUrl: null, start: 0, end: 0, loop: false };
// The song's own video or picture (Video backgrounds on), else the player's own (Settings → Customize).
async function setupBackground(files, ini) {
  clearBackground();
  $("screen").style.setProperty("--bg-bright", String(settings.backgroundBrightness ?? 0.5));
  const { video, image } = settings.videoBackgrounds ? backgroundOf(files) : {};
  if (!video && !image) {
    const own = await customBackground();
    if (!own) return;
    bg.custom = true;
    if (own.video) { bgVideo.src = own.url; bgVideo.muted = true; bgVideo.loop = true; bgVideo.hidden = false; bgVideo.play().catch(() => {}); }
    else { bgImage.style.backgroundImage = `url("${own.url}")`; bgImage.hidden = false; }
    return;
  }
  if (video) {
    bg.url = URL.createObjectURL(blobOf(files.get(video), videoType(video)));
    bgVideo.src = bg.url;
    bgVideo.muted = true;
    bgVideo.load();
    bg.start = (Number(ini.video_start_time) || 0) / 1000;
    bg.end = (Number(ini.video_end_time) || 0) / 1000;
    bg.loop = /^(1|true|yes)$/i.test(String(ini.video_loop ?? "").trim());
    bg.on = true;
    bgVideo.hidden = false;
  } else if (image) {
    bg.imgUrl = URL.createObjectURL(blobOf(files.get(image)));
    bgImage.style.backgroundImage = `url("${bg.imgUrl}")`;
    bgImage.hidden = false;
  }
}
function clearBackground() {
  bg.on = false; bg.custom = false; bgVideo.loop = false;
  bgVideo.pause(); bgVideo.removeAttribute("src"); bgVideo.load(); bgVideo.hidden = true;
  bgImage.style.backgroundImage = ""; bgImage.hidden = true;
  for (const k of ["url", "imgUrl"]) if (bg[k]) { URL.revokeObjectURL(bg[k]); bg[k] = null; }
}
// Keeps the video on the song's clock: plays along, and only seeks when it drifts.
function syncBackground(t, stepped) {
  if (!bg.on || bgVideo.readyState < 1) return;
  const dur = bgVideo.duration || Infinity;
  const stop = bg.end > 0 ? Math.min(bg.end, dur) : dur;
  const from = Math.max(0, bg.start);
  let vt = t + bg.start, hold = null;
  if (vt < 0) hold = 0;                                      // the video hasn't started yet: its first frame
  else if (vt >= stop) {
    if (bg.loop && stop - from > 0.5) vt = from + ((vt - from) % (stop - from));
    else hold = Math.max(0, stop - 0.05);                    // it's over: its last frame
  }
  if (hold !== null) {
    if (!bgVideo.paused) bgVideo.pause();
    if (Math.abs(bgVideo.currentTime - hold) > 0.25 && !bgVideo.seeking) bgVideo.currentTime = hold;
    return;
  }
  if (stepped) { if (!bgVideo.seeking) bgVideo.currentTime = vt; return; }
  if (bgVideo.paused) bgVideo.play().catch(() => {});
  if (Math.abs(bgVideo.currentTime - vt) > 0.15 && !bgVideo.seeking) bgVideo.currentTime = vt;
}

// ctx: { entry, opened: { files, ini }, info, instrument, difficulty }
export async function startSong(ctx) {
  current = ctx;
  stopPractice();
  ctx.onStep?.("Loading audio…");   // (the loading screen, ui.js)
  const [buffers] = await Promise.all([ctx.practice ? [] : decodeStems(ctx.entry, ctx.opened), audio.loadSfx()]);
  ctx.onStep?.("Starting…");
  const count = startEngine(ctx);
  if (count < 0) throw new Error("That part couldn't be started.");
  stage.setLefty(settings.lefty);
  lyrics = [];
  if (settings.lyrics) { try { lyrics = JSON.parse(G.Lyrics()); } catch { lyrics = []; } }
  lyricIdx = 0; lyricShown = -1; lyricSung = -1;
  fpsEl.hidden = !settings.showFps; setText(fpsEl, "");
  lyricBox.hidden = !lyrics.length; lyricBox.classList.add("off");
  stage.lookAhead = stage.baseLookAhead / (settings.noteSpeed || 1.2);
  length = ctx.info.length;
  await setupBackground(ctx.opened.files, ctx.opened.ini);
  delay = (Number(ctx.opened.ini.delay) || 0) / 1000;
  offset = (settings.offsetMs || 0) / 1000;
  sections = ctx.sections || [];
  resetRun(ctx);

  stopAudio();
  const ac = audio.ensure();
  audio.apply();
  if (ctx.practice) {
    await startPracticeAudio(ctx);
    practiceLabel();
  } else if (buffers.length && buffers[0].streamed && !STEP) {
    await ac.resume();
    const m = buffers[0].mogg, url = URL.createObjectURL(m.ogg), el = new Audio(url);
    el.preload = "auto";
    const src = ac.createMediaElementSource(el);
    const routes = routeMogg(ac, src, m, moggChannels(m));
    for (const [name, gain] of routes) {
      gain.gain.value = name === "crowd" ? 0.4 : 1;
      gain.connect(audio.song);
      stems.push({ name, gain, source: { stop() {} } });
      if (name === STEM_FOR[ctx.instrument]) stemGain = gain;
    }
    await new Promise((r) => { if (el.readyState >= 1) r(); else { el.onloadedmetadata = r; el.onerror = r; } });
    stream = { el, url, src, started: false, timer: 0 };
    // The lead-in runs on the page clock; the song's clock is the element's once it plays.
    fakeStart = performance.now();
    const go = () => { if (!stream || stream.el !== el) return; el.play().catch(() => {}); };
    el.addEventListener("playing", () => { if (stream?.el === el) stream.started = true; }, { once: true });
    stream.timer = setTimeout(go, LEAD_IN * 1000);
    length = Math.max(length, (el.duration || 0) - delay);
  } else if (buffers.length && !STEP) {
    await ac.resume();
    startAt = ac.currentTime + LEAD_IN;
    const moggSrc = new Map();   // one source per mogg buffer, routed into its stems
    for (const b of buffers) {
      let src, gain;
      if (b.mogg) {
        if (!moggSrc.has(b.buffer)) {
          const s = ac.createBufferSource();
          s.buffer = b.buffer;
          s.start(startAt);
          moggSrc.set(b.buffer, { s, routes: routeMogg(ac, s, b.mogg, b.buffer.numberOfChannels) });
        }
        const m = moggSrc.get(b.buffer);
        src = m.s; gain = m.routes.get(b.name);
      } else {
        src = ac.createBufferSource();
        src.buffer = b.buffer;
        gain = ac.createGain();
        src.connect(gain);
        src.start(startAt);
      }
      gain.gain.value = b.name === "crowd" ? 0.4 : 1;
      gain.connect(audio.song);
      stems.push({ name: b.name, gain, source: src });
      if (b.name === STEM_FOR[ctx.instrument]) stemGain = gain;
    }
    length = Math.max(length, ...buffers.map((b) => b.buffer.duration - delay));
  } else {
    fakeStart = performance.now();
  }
  outTs = null; clockT = null;
  playing = true; paused = false; resuming = false;
  touchPlaced = false;   // the touch columns line up with the frets after the first frame is drawn
  syncPads();
  lastFrame = performance.now();
  const id = ++loopId;
  if (!STEP) requestAnimationFrame((now) => frame(now, id));
  return { count, silent: ctx.practice ? !practice.els.length : !buffers.length };
}

// A fresh engine for the part (only the practice stretch in practice), and the highway's notes.
function startEngine(ctx) {
  const p = ctx.practice;
  const count = G.Start(ctx.instrument, ctx.difficulty, ctx.modifiers | 0, p ? p.start : 0, p ? p.end : 0);
  if (count < 0) return count;
  stage.setChart(Float64Array.from(G.Notes()), Float64Array.from(G.Beats()), Float64Array.from(G.Codas()));
  const br = settings.breakCountdown === false ? [] : Array.from(G.Breaks());
  breaks = [];
  for (let i = 0; i + 1 < br.length; i += 2) breaks.push([br[i], br[i + 1]]);
  breakIdx = 0; breakShown = false; breakVal = -1;
  breakEl.classList.add("off");
  breakEl.hidden = !breaks.length;
  hitWindow = Array.from(G.HitWindow());
  applyHitWindow();
  return count;
}

// Score, combo, meters and HUD back to the start of a run.
function resetRun(ctx) {
  maxCombo = 0; lastStats = null; lastUpdate = -Infinity; phrases = 0;
  autoNext = 0; autoHeld = 0; autoNote = 0; autoSus = [];
  rock = ROCK.start; isBass = ctx.instrument === 1; spWasReady = false; lastStarsWhole = 0; lastMult = 1; maxComboShown = 0;
  setStars(hud.stars, 0); drawRock(ROCK.start); drawnRock = ROCK.start; shownProgress = -1; shownSp = false; stageEl.classList.remove("sp");
  stage.setCombo(0, 1, isBass ? 6 : 4, false); stage.setMeter(0, false); stage.setStarPower(false);
  setText(hud.score, "0"); setText(hud.streak, ""); shownScore = 0; hud.callout.classList.remove("show");
  fcIntact = true; scoreboxEl.classList.remove("fc");
  timeline = []; pbLine = (ctx.bestKey && settings.showPb && !ctx.practice) ? readTimeline(ctx.bestKey) : null; pbBest = ctx.bestScore || 0;
  pbEl.className = "pb"; setText(pbEl, pbLine || !settings.showPb || ctx.practice || !pbBest ? "" : `Best ${pbBest.toLocaleString()}`);
  soloReset();
  practiceLabel();
}

function stopAudio() {
  for (const s of stems) { try { s.source.stop(); } catch { /* already stopped */ } }
  stems = []; stemGain = null;
  if (stream) {
    clearTimeout(stream.timer);
    stream.el.pause(); stream.el.removeAttribute("src"); stream.el.load();
    URL.revokeObjectURL(stream.url);
    stream.src.disconnect();
    stream = null;
  }
}

function releaseAll() {
  for (let lane = 0; lane < 5; lane++) {
    if (stage.pressed[lane]) { try { G.Input(Math.max(lastUpdate, 0), lane, false); } catch { /* ignore */ } }
  }
  stage.pressed.fill(false);
}

export function pause() {
  if (!playing || paused) return;
  paused = true;
  releaseAll();
  syncTouch();
  autoHeld = 0;
  if (stream) { stream.el.pause(); pausedAt = performance.now(); if (!stream.started) clearTimeout(stream.timer); }
  else if (stems.length) audio.ac.suspend(); else pausedAt = performance.now();
  for (const el of practice.els) el.pause();
  if (bg.on) bgVideo.pause();
  hooks.onPause();
}

// Counts 3, 2, 1, then carries on from where the song stopped.
export function resume() {
  if (!playing || !paused || resuming) return;
  resuming = true;
  let n = 3;
  hooks.countdown(n);
  const tick = setInterval(async () => {
    n--;
    if (n > 0) { hooks.countdown(n); return; }
    clearInterval(tick);
    hooks.countdown(0);
    if (!playing) return;
    if (stream) {
      fakeStart += performance.now() - pausedAt;
      if (stream.started) stream.el.play().catch(() => {});
      else { const el = stream.el, left = Math.max(0, fakeStart + LEAD_IN * 1000 - performance.now()); stream.timer = setTimeout(() => { if (stream?.el === el) el.play().catch(() => {}); }, left); }
    } else if (stems.length) { await audio.ac.resume(); outTs = null; } else fakeStart += performance.now() - pausedAt;
    for (const el of practice.els) el.play().catch(() => {});
    clockT = null;
    syncPads(true);
    paused = false; resuming = false;
    syncTouch();
    // Fret keys held through the countdown: pressed again (the pause let them go).
    const keys = keyMap();
    for (const code of keysDown) { const a = ENGINE_ACTION[keys.get(code)]; if (a !== undefined && a <= 4) sendInput(a, true, performance.now()); }
    lastFrame = performance.now();
  }, 550);
}

// Local testing only: end the song now and show the results.
export function devEnd() { if (playing) end(); }
// Local only (?step): draw the song at time t, as if dt seconds passed since the last frame.
export function stepTo(t, dt = 1 / 30) { if (STEP && playing) tick(t, dt); }

export function restart() { if (current) { quit(); return startSong(current); } }

export function quit() {
  playing = false; paused = false; resuming = false;
  stopAudio();
  stopPractice();
  clearBackground();
  stage.pressed.fill(false);
  syncTouch();
  if (audio.ac?.state === "suspended") audio.ac.resume();
}

// ---------------------------------------------------------------- loop
// Local testing only: ?autoplay plays perfectly through the normal input path. Like a player, it keeps
// a sustain's fret down until the sustain ends, even while it strums the notes that come during it.
function autoFrets(want, at) {
  for (let lane = 0; lane < 5; lane++) {
    const bit = 1 << lane;
    if ((want & bit) !== (autoHeld & bit)) { G.Input(Math.max(at, lastUpdate), lane, (want & bit) !== 0); stage.pressed[lane] = (want & bit) !== 0; }
  }
  autoHeld = want;
}
function autoplay(t) {
  const notes = stage.notes;
  while (autoNext * 6 < notes.length && notes[autoNext * 6] <= t) {
    const o = autoNext * 6, time = notes[o], end = notes[o + 1], mask = notes[o + 2] & 0b11111;
    if (AUTO_RATE < 1 && ((Math.imul(autoNext + 1, 2654435761) >>> 0) / 4294967296) > AUTO_RATE) { autoNext++; continue; }
    autoSus = autoSus.filter((s) => s.end > time + 0.001);   // sustains still running under this note
    autoFrets(mask | autoSus.reduce((m, s) => m | s.mask, 0), time - 0.01);
    G.Input(Math.max(time, lastUpdate), 7, true);
    stage.strum();
    G.Input(Math.max(time + 0.005, lastUpdate), 7, false);
    if (lastStats && lastStats[5] >= 0.5 && lastStats[6] === 0) { G.Input(Math.max(time, lastUpdate), 9, true); G.Input(Math.max(time + 0.01, lastUpdate), 9, false); }
    if (notes[o + 5] === 1) autoSus.push({ mask, end });
    autoNote = mask;
    autoNext++;
  }
  // A sustain that has ended lets its fret go (unless the last note still needs it).
  if (autoSus.some((s) => s.end <= t)) {
    autoSus = autoSus.filter((s) => s.end > t);
    autoFrets(autoNote | autoSus.reduce((m, s) => m | s.mask, 0), t);
  }
}

function handleEvents(r, t) {
  const sfx = settings.missSounds;
  for (let i = 9; i < r.length; i += 2) {
    const kind = r[i], v = r[i + 1];
    switch (kind) {
      case EV.HIT:
        stage.markHit(v, t);
        rock = Math.min(1, rock + ROCK.hit * (stage.spActive ? ROCK.starPower : 1));
        if (stemGain) stemGain.gain.setTargetAtTime(1, audio.ac.currentTime, 0.02);
        break;
      case EV.MISS:
        fcIntact = false;
        stage.markMissed(v);
        rock = Math.max(0, rock - ROCK.miss);
        if (stemGain) stemGain.gain.setTargetAtTime(0.2, audio.ac.currentTime, 0.02);
        break;
      case EV.OVERSTRUM:
        fcIntact = false;
        rock = Math.max(0, rock - ROCK.overstrum);
        if (sfx) audio.play(`overstrum_${1 + Math.floor(Math.random() * 4)}`, 0.5);
        if (stemGain) stemGain.gain.setTargetAtTime(0.2, audio.ac.currentTime, 0.02);
        break;
      case EV.COMBO_RESET:
        if (sfx && lastStats && lastStats[1] >= 10) audio.play("note_miss", 0.6);
        break;
      case EV.PHRASE: phrases++; audio.play("starpower_award", 0.7); callout("STAR POWER!", true, 900); break;
      case EV.SP:
        stage.setStarPower(v === 1);
        if (v === 1) { audio.play("starpower_deploy", 0.8); callout("STAR POWER ACTIVE", true); }
        else audio.play("starpower_release", 0.6);
        break;
      case EV.PHRASE_MISS: stage.syncStars(G.StarFlags()); break;   // the phrase's notes turn normal
      case EV.SOLO_START: soloStart(v); break;
      case EV.SOLO_PROGRESS: soloProgress(v); break;
      case EV.SOLO_END: soloEnd(v); break;
      case EV.CODA_START: codaStart(); break;
      case EV.CODA_LANE: stage.codaHit(v); codaProgress(); break;
      case EV.CODA_END: codaEnd(v); break;
      case EV.SUS_START: stage.sustainStart(v); break;
      case EV.SUS_END: stage.sustainEnd(Math.floor(v / 2), v % 2 === 1); break;
      default: break; // EV.SP_READY is shown from the bar amount below
    }
  }
}

// ---------------------------------------------------------------- break countdown (like YARG's)
// In a stretch of at least 9 s without notes (Game.Breaks), the seconds left until the next note and a
// draining bar. It fades out 1.5 s before the notes come back, and doesn't show before a practice
// section starts.
const breakEl = $("breakBox"), breakNum = $("breakNum"), breakBar = $("breakBar");
let breaks = [], breakIdx = 0, breakShown = false, breakVal = -1;
function drawBreak(t) {
  if (breakIdx > 0 && t < breaks[breakIdx - 1][1]) breakIdx = 0;   // time went back (a practice loop)
  while (breakIdx < breaks.length && t >= breaks[breakIdx][1]) breakIdx++;
  const b = breaks[breakIdx];
  const left = b && t >= b[0] ? b[1] - t : -1;
  const show = left > 1.5 && !(practice.on && t < practice.start);
  if (show !== breakShown) { breakShown = show; breakEl.classList.toggle("off", !show); }
  if (!show) return;
  const v = Math.ceil(left);
  if (v !== breakVal) { setText(breakNum, String(v)); breakVal = v; }
  breakBar.style.transform = `scaleX(${Math.max(0, Math.min(1, left / (b[1] - b[0]))).toFixed(4)})`;
}

// ---------------------------------------------------------------- solo box (like YARG's)
// While a solo plays: the share of its notes hit and the count. At its end: the final percentage, then
// a rating, then the bonus points, a second each, then it fades.
const soloEl = $("solo"), soloTop = $("soloTop"), soloBottom = $("soloBottom");
const solo = { count: 0, hits: 0, timers: [] };
const soloPct = () => (solo.count ? Math.floor(solo.hits / solo.count * 100) : 0);
function soloClear() { for (const t of solo.timers) clearTimeout(t); solo.timers = []; }
function soloStart(count) {
  soloClear();
  solo.count = count; solo.hits = 0;
  soloEl.className = "solo fade";
  soloEl.hidden = false;
  soloEl.querySelector("small").textContent = "Solo";
  soloProgress(0);
  requestAnimationFrame(() => soloEl.classList.remove("fade"));
}
function soloProgress(hits) {
  solo.hits = hits;
  if (soloEl.classList.contains("result")) return;
  setText(soloTop, `${soloPct()}%`);
  setText(soloBottom, `${solo.hits}/${solo.count}`);
}
function soloEnd(bonus) {
  soloClear();
  const pct = soloPct();
  soloEl.classList.add("result", pct >= 100 ? "perfect" : pct >= 60 ? "good" : "messy");
  setText(soloTop, `${pct}%`); setText(soloBottom, "");
  const rating = pct >= 100 ? "Perfect solo!" : pct >= 95 ? "Awesome solo!" : pct >= 90 ? "Great solo!" : pct >= 80 ? "Good solo!"
    : pct >= 70 ? "Solid solo" : pct >= 60 ? "Okay solo" : "Messy solo";
  const later = (ms, fn) => solo.timers.push(setTimeout(fn, ms));
  later(1000, () => { soloEl.querySelector("small").textContent = `${pct}%`; setText(soloTop, rating); });
  later(2000, () => { setText(soloTop, bonus > 0 ? `+${bonus.toLocaleString()}` : "No bonus"); setText(soloBottom, bonus > 0 ? "solo bonus" : "hit 60% for a bonus"); });
  later(3000, () => soloEl.classList.add("fade"));
  later(3300, () => { soloEl.hidden = true; });
}
// Big Rock Ending: the same box, with the bonus banked so far; it's kept only if the notes after it are hit.
function codaStart() {
  soloClear();
  solo.count = 0;
  soloEl.className = "solo bre fade";
  soloEl.hidden = false;
  soloEl.querySelector("small").textContent = "Big Rock Ending";
  setText(soloTop, "0"); setText(soloBottom, "go wild on the frets");
  stage.codaState(true);
  requestAnimationFrame(() => soloEl.classList.remove("fade"));
}
function codaProgress() {
  if (!soloEl.classList.contains("bre") || soloEl.classList.contains("result")) return;
  setText(soloTop, G.CodaBonus().toLocaleString());
  setText(soloBottom, "hit the last notes to keep it");
}
function codaEnd(bonus) {
  soloClear();
  stage.codaState(false);
  soloEl.hidden = false;
  soloEl.className = `solo bre result ${bonus >= 0 ? "perfect" : "messy"}`;
  soloEl.querySelector("small").textContent = "Big Rock Ending";
  if (bonus >= 0) { setText(soloTop, `+${bonus.toLocaleString()}`); setText(soloBottom, "ending bonus"); audio.play("starpower_award", 0.7); }
  else { setText(soloTop, "Bonus lost"); setText(soloBottom, "missed the last notes"); }
  const later = (ms, fn) => solo.timers.push(setTimeout(fn, ms));
  later(2600, () => soloEl.classList.add("fade"));
  later(2900, () => { soloEl.hidden = true; });
}
function soloReset() { soloClear(); soloEl.hidden = true; solo.count = 0; }

const stageEl = $("screen"), glowEl = $("glow");
let shownScore = -1;
let drawnRock = -1, shownProgress = -1, shownGlow = "", shownSp = false;
const textCache = new WeakMap();
function setText(el, v) { if (textCache.get(el) !== v) { el.textContent = v; textCache.set(el, v); } }
// On the phone in GTA, one picture is made for each time GTA draws the phone (globalThis.phoneBeat), with
// the notes where they belong at that moment, so they move in even steps at any frame rate of GTA's. It is
// for the second draw from now, or it often comes too late. The mod reads which from the corner (made_at).
const tagBox = document.createElement("div");
tagBox.style.cssText = "position:fixed;right:0;bottom:0;width:6px;height:2px;display:flex;z-index:2147483647;pointer-events:none";
tagBox.append(...[0, 1, 2].map(() => Object.assign(document.createElement("i"), { style: "width:2px;height:2px;flex:none" })));
tagBox.style.display = "none";
document.body.append(tagBox);
// Every ten seconds of a song in a window, for the mod's log: how fast and how evenly it was drawn.
// On the phone's own screen also how long after GTA's draw a picture is begun, and how long the page works on it.
let paceGaps = [], paceLast = 0, paceBegun = 0, paceWork = 0;
function paced(now, begun = 0) {
  const gap = now - paceLast;
  paceLast = now;
  if (gap > 500) { paceGaps = []; paceBegun = 0; paceWork = perfStats.update + perfStats.hud + perfStats.draw; return; }
  paceGaps.push(gap); paceBegun += begun;
  const all = paceGaps.reduce((a, b) => a + b, 0);
  if (all < 10000) return;
  const n = paceGaps.length, mean = all / n;
  globalThis.phonePace?.(`${begun ? "phone" : "window"}: ${Math.round(1000 / mean)} frames a second, slowest ${Math.max(...paceGaps).toFixed(0)} ms, late ${paceGaps.filter((g) => g > mean * 1.6).length} of ${n}${begun ? `, begun ${(paceBegun / n).toFixed(1)} ms after GTA's draw` : ""}, ${((perfStats.update + perfStats.hud + perfStats.draw - paceWork) / n).toFixed(1)} ms of work each`);
  paceGaps = []; paceBegun = 0; paceWork = perfStats.update + perfStats.hud + perfStats.draw;
}
function tagPicture(n) {
  tagBox.style.display = n ? "flex" : "none";
  if (n) [0x5a3c96, n, ~n & 0xffffff].forEach((c, i) => { tagBox.children[i].style.background = `#${c.toString(16).padStart(6, "0")}`; });
}
let beatDone = 0, inSong = false, drawnFor = 0;
function phoneSong(on) { if (on !== inSong) { inSong = on; if (!on) tagPicture(0); globalThis.phoneSong?.(on); } }
function frame(now, id) {
  if (!playing || id !== loopId) { if (!playing) phoneSong(false); return; }
  requestAnimationFrame((n) => frame(n, id));
  const beat = globalThis.phoneBeat, live = beat && performance.now() - beat.at < 250;
  phoneSong(!!live && !paused);
  if (paused) return;
  refreshTimestamp();
  pollPads();
  if (paused || !playing) return;
  let at = now;
  if (live) {
    if (beat.n === beatDone) return;             // that draw has its picture
    const next = beat.at + beat.period * 1.5;
    if (next - drawnFor < 800 / (globalThis.pictureRate || 60) && next > drawnFor) return;   // the "Phone frame rate" setting
    beatDone = beat.n; at = drawnFor = next; tagPicture(beat.n);
    paced(performance.now(), Math.max(0.1, performance.now() - beat.at));
  }
  // In a window of its own: every refresh of the monitor, or every second or third to stay under the setting.
  if (globalThis.windowRate) {
    if (now - lastFrame < 1000 / globalThis.windowRate - 2) return;
    paced(now);
  }
  const dt = Math.max(0, Math.min(0.1, (at - lastFrame) / 1000));
  lastFrame = at;
  tick(gameTime(now), dt, (at - now) / 1000 * (practice.on ? practice.speed : 1), live ? 1000 / beat.period : 0);
}

// Where a frame's time goes (read by the local dev hook __rhythm.perf()).
export const perfStats = { frames: 0, update: 0, draw: 0, hud: 0, calls: 0 };
function tick(t, dt, ahead = 0, rate = 0) {
  if (AUTOPLAY) autoplay(t);
  const u0 = performance.now();
  const r = G.Update(t);
  const u1 = performance.now();
  perfStats.update += u1 - u0;
  lastUpdate = t;
  if (r.length) {
    handleEvents(r, t);
    const [score, combo, mult, , , spBar, spOn, stars] = r;
    lastStats = r;
    maxCombo = Math.max(maxCombo, combo);
    if (score !== shownScore) { setText(hud.score, Math.round(score).toLocaleString()); shownScore = score; }   // formatting is slow-ish
    trackBest(t, score, r[3]);
    setText(hud.streak, combo >= 10 ? `${combo} streak` : "");
    stage.setCombo(combo, mult, isBass ? 6 : 4, spOn === 1);
    if (mult > lastMult && mult > 1) callout(`${mult}x MULTIPLIER`, spOn === 1, 900);
    lastMult = mult;
    if (combo > 0 && (combo === 50 || combo % 100 === 0) && combo !== maxComboShown) { callout(`${combo} NOTE STREAK!`); maxComboShown = combo; }
    setStars(hud.stars, stars);
    if (Math.floor(stars) > lastStarsWhole && Math.floor(stars) <= 6) audio.play(Math.floor(stars) >= 6 ? "star_gold" : "star", 0.35);
    lastStarsWhole = Math.floor(stars);
    stage.setMeter(spBar, spOn === 1);
    const ready = spBar >= 0.5 && spOn === 0;
    if (ready && !spWasReady) { audio.play("starpower_ready", 0.6); callout("STAR POWER READY", true, 900); }
    spWasReady = ready;
  }
  if (Math.abs(rock - drawnRock) > 0.0005) { drawRock(rock); drawnRock = rock; }
  const prog = Math.max(0, Math.min(1, t / length));
  if (Math.abs(prog - shownProgress) > 0.001) { hud.progress.style.transform = `scaleX(${prog.toFixed(4)})`; shownProgress = prog; }
  if (lyrics.length) drawLyrics(t);
  if (breaks.length) drawBreak(t);
  if (bg.on) syncBackground(t, STEP);
  if (settings.showFps) showFps(dt);
  const d0 = performance.now();
  perfStats.hud += d0 - u1;
  // The phone shows each picture a little late: the highway is drawn that much ahead. Judging isn't moved.
  stage.drawRate = rate;
  stage.draw(t + ahead + (globalThis.pictureLead || 0), dt);
  if (!touchPlaced) { touchPlaced = true; syncTouch(); }
  perfStats.draw += performance.now() - d0;
  perfStats.calls += stage.renderer.info.render.calls;
  perfStats.frames++;
  // The backdrop pulses on the beat through one overlay's opacity (composited, no repaint).
  const glow = stage.beatPulse.toFixed(2);
  if (glow !== shownGlow) { glowEl.style.opacity = glow; shownGlow = glow; }
  if (stage.spActive !== shownSp) { stageEl.classList.toggle("sp", stage.spActive); shownSp = stage.spActive; }
  // (the audio takes a moment to report its new position after a loop: don't loop on the old one)
  if (practice.on) { if (t > practice.end + 1 && performance.now() - practice.loopedAt > 1500) loopPractice(); }
  else if (t > length + 1.5) end();
}

// Lyrics: the phrase being sung (or the next one, dimmed, just before it starts). The line is built once
// per phrase; each frame only moves the "sung" mark forward.
const lyricBox = $("lyrics"), lyricLine = $("lyricLine");
function drawLyrics(t) {
  while (lyricIdx < lyrics.length && lyrics[lyricIdx].e < t) lyricIdx++;
  const p = lyrics[lyricIdx];
  const active = p && t >= p.t - 0.05;
  const upcoming = p && !active && p.t - t < 2.0;
  if (!p || (!active && !upcoming)) { lyricBox.classList.add("off"); return; }
  lyricBox.classList.remove("off");
  lyricBox.classList.toggle("next", !active);
  if (lyricShown !== lyricIdx) {
    lyricShown = lyricIdx; lyricSung = -1;
    lyricLine.replaceChildren(...p.w.map(([, text, join], k) => {
      const s = document.createElement("span");
      s.textContent = text + (join === 2 ? "-" : "") + (join === 0 && k < p.w.length - 1 ? " " : "");
      return s;
    }));
  }
  let sung = -1;
  for (let k = 0; k < p.w.length; k++) if (p.w[k][0] <= t) sung = k; else break;
  if (sung !== lyricSung) {
    const spans = lyricLine.children;
    for (let k = 0; k < spans.length; k++) spans[k].className = k < sung ? "sung" : k === sung ? "now" : "";
    lyricSung = sung;
  }
}

// Frame rate counter (Settings → Gameplay → Show FPS): frames per second, average frame time, render scale.
const fpsEl = $("fps");
let fpsFrames = 0, fpsTime = 0, fpsWork = 0;
function showFps(dt) {
  fpsFrames++; fpsTime += dt;
  if (fpsTime < 0.5) return;
  const fps = Math.round(fpsFrames / fpsTime);
  setText(fpsEl, `${fps} fps · ${(1000 * fpsTime / fpsFrames).toFixed(1)} ms · ${Math.round(stage.ratio * 100)}% res`);
  fpsFrames = 0; fpsTime = 0;
}

// ---------------------------------------------------------------- practice (a stretch of the song, looped)
// The section's notes only (Game.Start's practice range), the audio at 50-100% speed with its pitch kept,
// starting a moment before the section and starting over after it, until the player quits.
const PRACTICE_LEAD = 2;   // seconds of song before the section
const practice = { on: false, start: 0, end: 0, speed: 1, els: [], urls: [], nodes: [], loops: 0, loopedAt: 0 };
let sections = [];
const practiceEl = $("practiceTag");
async function startPracticeAudio(ctx) {
  const p = ctx.practice;
  Object.assign(practice, { on: true, start: p.start, end: p.end, speed: p.speed, els: [], urls: [], nodes: [], loops: 0 });
  if (STEP) { fakeStart = performance.now(); return; }
  const ac = audio.ensure();
  await ac.resume();
  const files = ctx.opened.files;
  if (ctx.opened.mogg && !(await moggNative(ac, ctx.opened.mogg.ogg))) {
    // This browser can't play the mogg: the WebAssembly decoder makes a stereo mix of it to play instead.
    const m = ctx.opened.mogg, buf = await decodeMoggSoftware(ac, m.ogg);
    const url = URL.createObjectURL(moggToWav(Array.from({ length: buf.numberOfChannels }, (_, c) => buf.getChannelData(c)), buf.sampleRate, m));
    practice.urls.push(url);
    const el = new Audio(url);
    el.preservesPitch = true; el.playbackRate = p.speed;
    const src = ac.createMediaElementSource(el);
    src.connect(audio.song);
    practice.els.push(el);
    practice.nodes.push(src);
  } else if (ctx.opened.mogg) {   // one element plays the whole mogg; its stems are routed like in a normal run
    const m = ctx.opened.mogg, url = URL.createObjectURL(m.ogg);
    practice.urls.push(url);
    const el = new Audio(url);
    el.preservesPitch = true; el.playbackRate = p.speed;
    const src = ac.createMediaElementSource(el);
    const routes = routeMogg(ac, src, m, moggChannels(m));
    for (const [name, gain] of routes) { gain.gain.value = name === "crowd" ? 0.4 : 1; gain.connect(audio.song); practice.nodes.push(gain); }
    practice.els.push(el);
    practice.nodes.push(src);
  }
  const { stems: names, preview } = ctx.opened.mogg ? { stems: [] } : stemsOf(files);
  for (const n of (names.length ? names : preview ? [preview] : [])) {
    const url = URL.createObjectURL(blobOf(files.get(n)));
    practice.urls.push(url);
    const el = new Audio(url);
    el.preservesPitch = true; el.playbackRate = p.speed;
    const gain = ac.createGain();
    gain.gain.value = /^crowd/.test(n) ? 0.4 : 1;
    const src = ac.createMediaElementSource(el);
    src.connect(gain).connect(audio.song);
    practice.els.push(el);
    practice.nodes.push(src, gain);
  }
  await Promise.all(practice.els.map((el) => new Promise((r) => { if (el.readyState >= 1) r(); else { el.onloadedmetadata = r; el.onerror = r; } })));
  await seekPractice();
  if (!practice.els.length) fakeStart = performance.now();
}
const moggChannels = (m) => Math.max(m.pans.length, m.vols.length, ...m.stems.flatMap((st) => st.channels.map((c) => c + 1)));

// The song list's preview of a Rock Band package: its mogg through an <audio> element, mixed to stereo.
// Returns { el, setVolume(v), stop() } (v 0-1; the song and master volumes come on top).
// In a browser that can't play the mogg, a slice around `at` (seconds) is decoded and mixed to a WAV first.
export async function moggPreview(mogg, at) {
  const ac0 = audio.ensure();
  if (!(await moggNative(ac0, mogg.ogg))) {
    const s = await decodeMoggSlice(mogg.ogg, Math.max(0, at), 30);
    const url = URL.createObjectURL(moggToWav(s.channelData, s.sampleRate, mogg));
    const el = new Audio(url);
    el.preload = "auto";
    return { el, offset: s.start, setVolume(v) { el.volume = Math.min(1, v * settings.volMaster * settings.volSong); },
      stop() { el.pause(); el.removeAttribute("src"); el.load(); URL.revokeObjectURL(url); } };
  }
  const ac = audio.ensure();
  audio.apply();
  const url = URL.createObjectURL(mogg.ogg);
  const el = new Audio(url);
  el.preload = "auto";
  const src = ac.createMediaElementSource(el), out = ac.createGain();
  out.gain.value = 0;
  for (const [name, gain] of routeMogg(ac, src, mogg, moggChannels(mogg))) { gain.gain.value = name === "crowd" ? 0.4 : 1; gain.connect(out); }
  out.connect(audio.song);
  ac.resume().catch(() => {});
  return {
    el, offset: 0,
    setVolume(v) { out.gain.value = v; },
    stop() { el.pause(); el.removeAttribute("src"); el.load(); URL.revokeObjectURL(url); src.disconnect(); out.disconnect(); },
  };
}

async function seekPractice() {
  const at = Math.max(0, practice.start - PRACTICE_LEAD + delay + offset);
  for (const el of practice.els) { el.pause(); try { el.currentTime = at; } catch { /* not seekable yet */ } el.playbackRate = practice.speed; }
  await Promise.all(practice.els.map((el) => el.play().catch(() => {})));
  fakeStart = performance.now();
}
function stopPractice() {
  for (const el of practice.els) { el.pause(); el.removeAttribute("src"); el.load(); }
  for (const u of practice.urls) URL.revokeObjectURL(u);
  for (const n of practice.nodes) n.disconnect();   // the audio graph would otherwise keep every run's nodes
  Object.assign(practice, { on: false, els: [], urls: [], nodes: [] });
  if (practiceEl) practiceEl.hidden = true;
}
// Past the end of the section: a new run from the top.
async function loopPractice() {
  practice.loops++;
  practice.loopedAt = performance.now();
  releaseAll();
  startEngine(current);
  resetRun(current);
  soloReset();
  clockT = null;
  await seekPractice();
  practiceLabel();
}
function practiceLabel() {
  if (!practiceEl) return;
  practiceEl.hidden = !practice.on;
  if (practice.on) setText(practiceEl, `Practice · ${current.practice.label} · ${Math.round(practice.speed * 100)}%${practice.loops ? ` · run ${practice.loops + 1}` : ""}`);
}
// The section the song is in now (for the pause screen), or "".
export function currentSection() {
  let name = "";
  for (const sec of sections) { if (sec.t > lastUpdate) break; name = sec.n; }
  return name;
}

// ---------------------------------------------------------------- full combo and personal best
// The score at each second of the best run is kept on this computer, so a new run can show how far ahead
// of or behind it it is at the same point of the song.
const scoreboxEl = $("scorebox"), pbEl = $("pbDelta");
let fcIntact = true, timeline = [], pbLine = null, pbBest = 0;
const TIMELINES = "rhythm.timelines";
function readTimeline(key) { try { return (JSON.parse(localStorage.getItem(TIMELINES) || "{}") || {})[key] || null; } catch { return null; } }
// Kept to the most recent 150 so they never crowd out settings and bests in the browser's storage.
const MAX_TIMELINES = 150;
export function saveTimeline(key, line) {
  try {
    const all = JSON.parse(localStorage.getItem(TIMELINES) || "{}") || {};
    delete all[key];
    all[key] = line;                                   // newest last
    const keys = Object.keys(all);
    for (const k of keys.slice(0, Math.max(0, keys.length - MAX_TIMELINES))) delete all[k];
    localStorage.setItem(TIMELINES, JSON.stringify(all));
  } catch { /* storage full or blocked */ }
}
function trackBest(t, score, hits) {
  if (t >= 0) timeline[Math.floor(t)] = Math.round(score);
  const fc = settings.showFc && fcIntact && hits > 0;
  if (fc !== scoreboxEl.classList.contains("fc")) scoreboxEl.classList.toggle("fc", fc);
  if (!pbLine || t < 0) return;
  const s = Math.min(Math.floor(t), pbLine.length - 1);
  let at = pbLine[s];
  for (let k = s; at == null && k > 0; k--) at = pbLine[k - 1];
  if (at == null) return;
  const d = Math.round(score - at);
  setText(pbEl, `${d >= 0 ? "+" : "−"}${Math.abs(d).toLocaleString()} vs best`);
  const cls = d >= 0 ? "pb ahead" : "pb behind";
  if (pbEl.className !== cls) pbEl.className = cls;
}

function end() {
  const r = lastStats;
  quit();
  stageEl.classList.remove("sp");
  const result = r ? {
    score: Math.round(r[0]), stars: r[7], hit: r[3], total: r[4], maxCombo, overstrums: r[8], phrases,
    accuracy: r[4] ? r[3] / r[4] : 0, fc: r[4] > 0 && r[3] === r[4] && r[8] === 0,
  } : null;
  if (result) { for (let i = 1; i < timeline.length; i++) if (timeline[i] == null) timeline[i] = timeline[i - 1] ?? 0; result.timeline = timeline; }
  hooks.onFinish(result, current);
}
