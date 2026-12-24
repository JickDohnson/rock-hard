// Player settings, kept on this computer (localStorage). Everything reads `settings` and calls save().

// Game actions. `engine` is YARG's GuitarAction number fed to G.Input (null: handled by the page).
export const ACTIONS = [
  { id: "green", label: "Green fret", engine: 0 },
  { id: "red", label: "Red fret", engine: 1 },
  { id: "yellow", label: "Yellow fret", engine: 2 },
  { id: "blue", label: "Blue fret", engine: 3 },
  { id: "orange", label: "Orange fret", engine: 4 },
  { id: "strumUp", label: "Strum up", engine: 6 },
  { id: "strumDown", label: "Strum down", engine: 7 },
  { id: "starPower", label: "Star power", engine: 9 },
  { id: "whammy", label: "Whammy", engine: 8 },
  { id: "pause", label: "Pause", engine: null },
];

export const DEFAULTS = {
  noteSpeed: 1.2,         // highway speed multiplier
  lefty: false,           // mirror the highway (orange on the left)
  graphics: "auto",       // "auto" (resolution follows the frame rate), "high" or "low"
  touchControls: "auto",  // tap the frets on screen: "auto" (touch screens), "on", "off"
  showFps: false,         // frame rate counter while playing
  videoBackgrounds: false, // play a song's background video (or image) behind the highway; Chorus downloads keep the video
  // Settings → Customize
  menuTheme: "random",     // "random" or a theme in themes.js; the menus and gameplay each have their own
  gameTheme: "random",
  colorProfile: "default", // lane colours: a preset name or "custom"
  customColors: ["#2ee84a", "#ff3434", "#ffd21f", "#2c7bff", "#ff8a14"],
  highwayLength: "normal", // short / normal / long / xlong (stage3d HIGHWAY_LENGTHS)
  customBackground: false, // a picture or video of the player's own behind the highway (kept on this computer)
  backgroundBrightness: 0.5, // how bright song and custom backgrounds are shown (0.2 to 1)
  showFc: true,            // full-combo mark on the score while no note has been missed
  showPb: true,            // how far ahead of or behind your best the score is, while playing
  showHitWindow: false,   // shade the highway where notes can be hit (like Clone Hero's option)
  lyrics: false,          // show the song's lyrics at the top while playing
  breakCountdown: true,   // a countdown to the next note during long stretches without notes (like YARG's)
  modifiers: 0,           // YARG guitar modifiers picked in the song setup (bits, see ui.js MOD), kept for the next song
  volMaster: 0.9,
  volSong: 1.0,
  volSfx: 0.7,
  missSounds: true,       // miss and overstrum sounds
  offsetMs: 0,            // audio calibration: positive if you hit late
  // Two keyboard keys per action (KeyboardEvent.code); empty string = unbound.
  keys: {
    green: ["KeyA", "Digit1"], red: ["KeyS", "Digit2"], yellow: ["KeyD", "Digit3"], blue: ["KeyF", "Digit4"],
    orange: ["KeyG", "Digit5"], strumUp: ["ArrowUp", ""], strumDown: ["ArrowDown", "Enter"],
    starPower: ["Space", ""], pause: ["Escape", ""], whammy: ["", ""],
  },
  // Gamepad button index per action (standard mapping; Xbox-style guitars: A B Y X LB, D-pad strums).
  pad: { green: 0, red: 1, yellow: 3, blue: 2, orange: 4, strumUp: 12, strumDown: 13, starPower: 8, pause: 9, whammy: -1 },
  // Controller axes (Gamepad.axes index, -1 = none): the whammy bar, and tilt (star power when the guitar
  // is raised). Xbox 360-style guitars report the whammy on axis 2 and tilt on axis 3. Tilt -2: axis 3 on what is known
  // to be a guitar, off on all else, where that is a thumb stick.
  padAxes: { whammy: 2, tilt: -2 },
  tiltKnown: false,       // whether padAxes is from since then
  lastInstrument: 0,
  lastDifficulty: 4,
  sort: "artist",
  lastPlayed: null,       // { title, artist, key } of the last song started, for the main menu's Continue
};

const KEY = "rhythm.settings";
const clone = (v) => JSON.parse(JSON.stringify(v));

function load() {
  let saved = {};
  try { saved = JSON.parse(localStorage.getItem(KEY) || "{}") || {}; } catch { /* storage blocked or corrupt */ }
  const s = { ...clone(DEFAULTS), ...saved };
  s.keys = { ...clone(DEFAULTS.keys), ...(saved.keys || {}) };
  s.pad = { ...clone(DEFAULTS.pad), ...(saved.pad || {}) };
  s.padAxes = { ...clone(DEFAULTS.padAxes), ...(saved.padAxes || {}) };
  // Guitars with a modkit used to come in wrong on Linux (mod/src/guitar.h), and had to be bound like this. They come in
  // right now, so these would be wrong. No other controller has its frets there.
  if (s.pad.green === 0 && s.pad.red === 1 && s.pad.yellow === 4 && s.pad.blue === 3 && s.pad.orange === 8) s.pad = clone(DEFAULTS.pad);
  // The same for its whammy bar and tilt. And -1 was only what tilt began with.
  if (!saved.tiltKnown) {
    if (s.padAxes.whammy === 0 && s.padAxes.tilt === 2) s.padAxes = clone(DEFAULTS.padAxes);
    if (s.padAxes.tilt === -1) s.padAxes.tilt = -2;
    s.tiltKnown = true;
  }
  if (saved.modifiers === undefined && saved.allTaps) s.modifiers = 4;   // the old All taps switch
  delete s.allTaps;
  // Settings from the proof of concept.
  try {
    const off = localStorage.getItem("rhythm.offset"), spd = localStorage.getItem("rhythm.speed");
    if (off !== null && saved.offsetMs === undefined) s.offsetMs = Number(JSON.parse(off)) || 0;
    if (spd !== null && saved.noteSpeed === undefined) s.noteSpeed = Number(JSON.parse(spd)) || DEFAULTS.noteSpeed;
  } catch { /* ignore */ }
  return s;
}

export const settings = load();

const listeners = new Set();
export function onChange(fn) { listeners.add(fn); }
export function save() {
  try { localStorage.setItem(KEY, JSON.stringify(settings)); } catch { /* storage blocked */ }
  for (const fn of listeners) fn(settings);
}
export function resetControls() {
  settings.keys = clone(DEFAULTS.keys);
  settings.pad = clone(DEFAULTS.pad);
  settings.padAxes = clone(DEFAULTS.padAxes);
  save();
}

// Connected gamepads, or [] when there are none to read.
export function readPads() {
  try { return [...(navigator.getGamepads?.() ?? [])].filter(Boolean); } catch { return []; }
}

// keyboard code → action id (rebuilt on every lookup table request; cheap)
export function keyMap() {
  const m = new Map();
  for (const a of ACTIONS) for (const code of settings.keys[a.id] || []) if (code) m.set(code, a.id);
  return m;
}

export const keyName = (code) => {
  if (!code) return "—";
  if (code.startsWith("Key")) return code.slice(3);
  if (code.startsWith("Digit")) return code.slice(5);
  if (code.startsWith("Numpad")) return "Num " + code.slice(6);
  return { ArrowUp: "↑", ArrowDown: "↓", ArrowLeft: "←", ArrowRight: "→", Space: "Space", Escape: "Esc",
    ShiftLeft: "L Shift", ShiftRight: "R Shift", ControlLeft: "L Ctrl", ControlRight: "R Ctrl", AltLeft: "L Alt",
    AltRight: "R Alt", Enter: "Enter", Backspace: "Backspace", Tab: "Tab" }[code] || code;
};

const PAD_NAMES = ["A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start", "L3", "R3", "D-pad ↑", "D-pad ↓", "D-pad ←", "D-pad →", "Guide"];
export const padName = (i) => (i === null || i === undefined || i < 0 ? "—" : PAD_NAMES[i] || `Button ${i}`);

// Lane colour presets (Settings → Customize → Note colours).
export const COLOR_PROFILES = {
  default: { label: "Default", colors: [0x2ee84a, 0xff3434, 0xffd21f, 0x2c7bff, 0xff8a14] },
  classic: { label: "Classic", colors: [0x10b030, 0xe01818, 0xf0e010, 0x1050e0, 0xf07010] },
  colorblind: { label: "Colour-blind friendly", colors: [0x009e73, 0xd55e00, 0xf0e442, 0x0072b2, 0xe69f00] },
  pastel: { label: "Pastel", colors: [0x8de8a0, 0xff9a9a, 0xffe58a, 0x8cb8ff, 0xffc08a] },
  neon: { label: "Neon", colors: [0x39ff14, 0xff073a, 0xfff01f, 0x1f51ff, 0xff6ec7] },
};
export function laneColors() {
  if (settings.colorProfile === "custom") return settings.customColors.map((c) => parseInt(String(c).replace("#", ""), 16) || 0);
  return (COLOR_PROFILES[settings.colorProfile] || COLOR_PROFILES.default).colors;
}

// Personal bests: song id | instrument | difficulty → { score, stars, accuracy, fc }
const BEST = "rhythm.bests";
export function allBests() {
  try { return JSON.parse(localStorage.getItem(BEST) || "{}") || {}; } catch { return {}; }
}
export function getBest(key) {
  try { return (JSON.parse(localStorage.getItem(BEST) || "{}") || {})[key] || null; } catch { return null; }
}
export function setBest(key, value) {
  try {
    const all = JSON.parse(localStorage.getItem(BEST) || "{}") || {};
    all[key] = value;
    localStorage.setItem(BEST, JSON.stringify(all));
  } catch { /* storage blocked */ }
}
