// Menus: main menu, song select, settings, pause, results, credits. Keyboard, mouse and controller.
import { settings, save, ACTIONS, keyName, keyMap, padName, resetControls, getBest, setBest, allBests, readPads, COLOR_PROFILES, laneColors } from "./settings.js";
import { HIGHWAY_LENGTHS } from "./stage3d.js";
import { THEMES, THEME_CHOICES, setTheme, themeForNewSong } from "./themes.js";
import { customBackground, setCustomBackground, clearCustomBackground } from "./bg.js";
import * as lib from "./library.js";
import { searchChorus, advancedChorus, downloadChorus, festival, mainSetlist, artUrl as chorusArt, store, saved, prefs } from "./cloud.js";
import { audio, startSong, resume as resumeSong, restart as restartSong, quit as quitSong, touchMods, touchActive,
  isPlaying, isPaused, setStars, heardAt, refreshTimestamp, applyHitWindow, currentHitWindow, saveTimeline, currentSection, moggPreview } from "./play.js";

const $ = (id) => document.getElementById(id);
const INSTRUMENTS = { 0: "Guitar", 1: "Bass", 2: "Rhythm", 3: "Co-op guitar", 4: "Keys" };
// A part's name for one song: in the Festival tab's songs the keys part is Festival's vocals pad chart.
const isFest = (e) => e?.cloud?.source === "fest";
// (and the rhythm part is its pad drums, see rockband.js drumsAsRhythm).
const FEST_NAMES = { 2: "Drums", 4: "Vocals" };
const instName = (inst, e) => ((e ? isFest(e) : mode === "fest") && FEST_NAMES[inst]) || INSTRUMENTS[inst] || `Part ${inst}`;
const DIFFICULTIES = { 0: "Beginner", 1: "Easy", 2: "Medium", 3: "Hard", 4: "Expert", 5: "Expert+" };
const screen = $("screen");
const menus = {
  loading: $("mLoading"), main: $("mMain"), songs: $("mSongs"), settings: $("mSettings"),
  pause: $("mPause"), results: $("mResults"), credits: $("mCredits"), setup: $("mSetup"),
};
let G, stage;
let current = "loading";
let returnTo = "main";       // where Settings goes back to

// ---------------------------------------------------------------- screens
const lastFocus = {};         // menu → the item that had the focus when it was left
function show(name) {
  if (current && menus[current]?.contains(document.activeElement)) lastFocus[current] = document.activeElement;
  for (const [k, el] of Object.entries(menus)) el.hidden = k !== name;
  current = name;
  globalThis.phoneMenus?.(true);   // on the phone in GTA: the mouse is for the menus
  const inSong = isPlaying();
  screen.classList.toggle("menus", !inSong);
  $("hud").hidden = !inSong;
  if (name !== "songs") stopPreview();
  if (name === "main") renderTiles();
  renderLegend(name);
  requestAnimationFrame(() => focusFirst());
}
function hideMenus() {
  for (const el of Object.values(menus)) el.hidden = true;
  current = null;
  globalThis.phoneMenus?.(false);
  screen.classList.remove("menus");
  $("hud").hidden = false;
}

let toastTimer = 0;
export function toast(text, isError = false, ms = 3200) {
  const t = $("toast");
  t.textContent = text;
  t.classList.toggle("err", isError);
  t.classList.add("show");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove("show"), ms);
}

function back() {
  switch (current) {
    case "songs": show("main"); break;
    case "setup": setupBack(); break;
    case "settings": show(returnTo); break;
    case "credits": show("main"); break;
    case "pause": doResume(); break;
    case "results": resultsToSongs(); break;
    default: break;
  }
}

// ---------------------------------------------------------------- focus navigation
const visible = (el) => !el.disabled && el.offsetParent !== null && !el.closest("[hidden]");
function navEls() {
  const root = adv.open ? $("adv") : current ? menus[current] : null;
  return root ? [...root.querySelectorAll("[data-nav]")].filter(visible) : [];
}
function focusFirst() {
  if (!current) return;
  const pref = { songs: library.length || mode !== "mine" ? $("songList") : null, pause: $("resume"), results: $("rContinue"),
    main: lastFocus.main,
    settings: lastFocus.settings && visible(lastFocus.settings) ? lastFocus.settings : document.querySelector(".tab[aria-selected=true]"), setup: $("sList").querySelector(".sitem.cur") || $("sList").firstElementChild }[current];
  const el = pref && visible(pref) ? pref : navEls()[0];
  el?.focus({ preventScroll: true });
}
// Things side by side (tabs, a choice's buttons, a line of key bindings) are one stop for up and down;
// left and right move inside them. Tabs down the side of a wide screen are the other way round.
const ROW = ".tabs, .srctabs, .adds, .seg, .stepper, .swatches, .arow, .nrow, .row, .actions, .links, .parts, tr";
const rowOf = (el) => el?.closest(ROW) || el;
const stacked = (row) => row?.classList.contains("tabs") && row.children.length > 1 && row.children[1].offsetTop > row.children[0].offsetTop;
function focusOn(to) {
  if (!to) return;
  to.focus();
  to.scrollIntoView({ block: "nearest", inline: "nearest" });
  if (to.classList.contains("tab")) selectTab(to.dataset.tab);
  else if (to.classList.contains("srctab") && to.dataset.src !== mode) setMode(to.dataset.src);
}
const inRow = (row, els) => els.filter((e) => rowOf(e) === row);
function moveFocus(dir) {
  const els = navEls();
  if (!els.length) return;
  const el = document.activeElement, i = els.indexOf(el);
  if (i < 0) { focusOn(els.find((e) => e.getAttribute("aria-selected") === "true") || els[0]); return; }
  const row = rowOf(el);
  if (stacked(row)) { const mine = inRow(row, els); focusOn(mine[(mine.indexOf(el) + dir + mine.length) % mine.length]); return; }
  if (row.classList?.contains("tabs")) {            // tabs in rows of three: first to the one under or over it
    const mine = inRow(row, els), across = mine.filter((e) => e.offsetTop === mine[0].offsetTop).length, at = mine.indexOf(el) + dir * across;
    const line = Math.floor(mine.indexOf(el) / across) + dir;
    if (line >= 0 && line < Math.ceil(mine.length / across)) { focusOn(mine[Math.min(at, mine.length - 1)]); return; }
  }
  let k = i;
  do k = (k + dir + els.length) % els.length; while (k !== i && rowOf(els[k]) === row);
  const to = els[k], next = inRow(rowOf(to), els);
  // Into a row: the tab or choice that is on, the same column of a table, or its first.
  const col = row.tagName === "TR" && rowOf(to).tagName === "TR" ? next[Math.min(inRow(row, els).indexOf(el), next.length - 1)] : null;
  focusOn(col || next.find((e) => e.getAttribute("aria-selected") === "true" || e.getAttribute("aria-pressed") === "true") || next[0]);
}
function moveSide(d) {
  const els = navEls(), el = document.activeElement, row = rowOf(el), mine = inRow(row, els);
  if (stacked(row)) { if (d > 0) focusOn(els[els.indexOf(mine[mine.length - 1]) + 1]); return; }
  const tabs = $("mSettings").querySelector(".tab[aria-selected=true]");
  if (mine.length < 2 || (d < 0 && mine[0] === el)) { if (d < 0 && current === "settings" && el.closest(".pane") && stacked(rowOf(tabs))) focusOn(tabs); return; }
  focusOn(mine[mine.indexOf(el) + d]);
}
// No colour window can open here, so a colour of your own steps through these.
const SWATCHES = ["#2ee84a", "#39ff14", "#009e73", "#19d3c5", "#5ac8ff", "#2c7bff", "#1f3fd0", "#8a4dff", "#d64dff", "#ff6ec7", "#ff3434", "#d55e00", "#ff8a14", "#ffd21f", "#f0e442", "#ffffff"];

// Up, down, left, right, select and back, wherever the focus is.
function nav(action) {
  const el = document.activeElement;
  if (current === "songs" && (el === $("songList") || el === $("search"))) {
    if (action === "up") { moveSel(-1); return; }
    if (action === "down") { moveSel(1); return; }
    if (action === "select") { choose(); return; }
    if (el === $("songList") && (action === "left" || action === "right")) { nextSource(action === "left" ? -1 : 1); return; }
  }
  if (action === "back") { back(); return; }
  if (action === "up") { moveFocus(-1); return; }
  if (action === "down") { moveFocus(1); return; }
  if (action === "left" || action === "right") {
    const d = action === "left" ? -1 : 1;
    if (el?.type === "range") { d < 0 ? el.stepDown() : el.stepUp(); el.dispatchEvent(new Event("input", { bubbles: true })); return; }
    if (el?.type === "number") {
      try { if (el.value === "") el.value = d > 0 ? (el.min || 0) : ""; else d < 0 ? el.stepDown() : el.stepUp(); } catch { /* not a number yet */ }
      if (el.value !== "" && Number(el.value) < Number(el.min || 0)) el.value = "";
      return;
    }
    if (el?.tagName === "SELECT") {
      el.selectedIndex = Math.max(0, Math.min(el.options.length - 1, el.selectedIndex + d));
      el.dispatchEvent(new Event("change", { bubbles: true }));
      return;
    }
    if (el?.type === "checkbox") { if (el.checked !== d > 0) el.click(); return; }
    if (el?.type === "color") {
      el.value = SWATCHES[(SWATCHES.indexOf(el.value) + d + SWATCHES.length) % SWATCHES.length];
      el.dispatchEvent(new Event("input", { bubbles: true }));
      return;
    }
    if (el?.dataset.step) { const b = rowOf(el).querySelector(d < 0 ? "[data-step^='-']" : "[data-step]:not([data-step^='-'])"); b.focus(); b.click(); return; }   // the offset's − and + buttons
    if (el?.dataset.cycle !== undefined) { el.dispatchEvent(new CustomEvent("cycle", { detail: d })); return; }   // a setup row: previous / next
    moveSide(d);
    return;
  }
  if (action === "select") {
    // A list opens no window here: select goes to its next choice, round to the first. Colours: the next one,
    // moving along the row is left to up and down.
    if (el?.tagName === "SELECT") { el.selectedIndex = (el.selectedIndex + 1) % el.options.length; el.dispatchEvent(new Event("change", { bubbles: true })); return; }
    if (el?.type === "color") { const mine = inRow(rowOf(el), navEls()); focusOn(mine[(mine.indexOf(el) + 1) % mine.length]); return; }
    if (el && el !== document.body) el.click();
  }
}
// Held down, these go on: moving, and turning a slider or the offset.
const repeats = (b) => b === "up" || b === "down" || ((b === "left" || b === "right") && (picker.open || document.activeElement?.type === "range" || !!document.activeElement?.dataset.step));

// ---------------------------------------------------------------- menu buttons
// The menus are driven by "buttons": the frets, strum up/down, star power and start, plus left/right,
// select and back. They come from the keys set in Settings → Controls and from controller buttons, so a
// guitar in keyboard mode works the menus exactly like a controller does. MENU_KEYS always work, and go
// before the keys set for playing: W A S D move, though A and S are also frets. Yellow and orange do something else when held on the song list (the sort and section lists).
const HOLD_MS = 450;
const holdsHere = (b) => current === "songs" && !picker.open && !adv.open
  && (mode === "find" ? b === "blue" : b === "yellow" || b === "orange" || b === "blue");
const BTN_OF_ACTION = { green: "green", red: "red", yellow: "yellow", blue: "blue", orange: "orange",
  strumUp: "up", strumDown: "down", starPower: "sp", pause: "start" };

function press(b) {
  document.documentElement.classList.add("resting");   // the mouse: what it is over isn't lit until it moves again
  if (picker.open) { pickerInput(b); return; }
  if (adv.open) { advInput(b); return; }
  const songs = current === "songs";
  switch (b) {
    case "up": case "down": case "left": case "right": nav(b); return;
    case "green": case "select": nav("select"); return;
    case "red": case "back": case "start": nav("back"); return;
    case "yellow":
      if (songs) { if (mode !== "find") nextSort(); }
      else nav("left");
      return;
    case "blue":
      if (songs) { const s = $("search"); s.focus(); s.select(); }
      else nav("right");
      return;
    case "orange": if (songs) nextSection(1); return;
    case "sp":
      if (songs) nextSource();
      else if (current === "settings") nextTab();
      return;
  }
}
function hold(b) {
  if (b === "blue") { if (mode === "find") openAdv(); else toggleFavorite(); }
  else if (b === "yellow") openSortPicker();
  else if (b === "orange") openSectionPicker();
}

const MENU_KEYS = { KeyW: "up", KeyS: "down", KeyA: "left", KeyD: "right", KeyE: "select", Space: "select", KeyQ: "back", Backspace: "back", Tab: "sp" };
// Keyboard → buttons. While typing in the search box, letters and digits type instead.
function keyButton(code, typing, numeric) {
  if (numeric && /^(Digit|Numpad\d|NumpadDecimal|Period|Minus|Backspace|Delete)/.test(code)) return null;
  switch (code) {
    case "Escape": return "back";
    case "Enter": case "NumpadEnter": return "select";
    case "ArrowUp": return "up";
    case "ArrowDown": return "down";
    case "ArrowLeft": case "ArrowRight": return typing ? null : code === "ArrowLeft" ? "left" : "right";
  }
  if (typing && /^(Key|Digit|Numpad\d|Space|Minus|Equal|Quote|Comma|Period|Semicolon|Slash|Backslash|Bracket|Backquote|Backspace|Delete)/.test(code)) return null;
  if (MENU_KEYS[code]) return MENU_KEYS[code];
  const action = keyMap().get(code);
  return action ? BTN_OF_ACTION[action] : null;
}
const keysDown = new Map();   // held key → { b, timer, fired }
addEventListener("keydown", (e) => {
  if (capture) return;                          // rebinding takes the key
  if (loadingSongs) { if (!isPlaying()) e.preventDefault(); return; }   // a song is loading: no menu input
  if (isPlaying() && !isPaused()) return;       // the game has the keyboard
  if (!current || current === "loading") return;
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  const el = document.activeElement;
  const typing = el?.tagName === "INPUT" && (el.type === "search" || el.type === "text");
  const numeric = el?.tagName === "INPUT" && el.type === "number";
  // Ten songs at once. Page Up usually opens and closes Rock Hard in GTA, so Home and End do it as well.
  const leap = { PageUp: -10, PageDown: 10, ...(typing || numeric ? {} : { Home: -10, End: 10 }) }[e.code];
  if (leap && current === "songs" && !picker.open && !adv.open) { e.preventDefault(); moveSel(leap); return; }
  const b = keyButton(e.code, typing, numeric);
  if (!b) {
    // Typing on the song list (with a key that isn't one of the game's) goes to the search box.
    if (current === "songs" && !picker.open && !adv.open && !typing && !numeric && e.key.length === 1) $("search").focus();
    return;
  }
  e.preventDefault();
  if (el?.id === "search" && b === "back" && el.value) { el.value = ""; el.dispatchEvent(new Event("input")); return; }   // Esc clears the search first
  if (e.repeat) { if (repeats(b)) press(b); return; }
  if (holdsHere(b)) {
    const h = { b, fired: false };
    h.timer = setTimeout(() => { h.fired = true; hold(b); }, HOLD_MS);
    keysDown.set(e.code, h);
    return;
  }
  press(b);
});
addEventListener("keyup", (e) => {
  const h = keysDown.get(e.code);
  if (!h) return;
  keysDown.delete(e.code);
  clearTimeout(h.timer);
  if (!h.fired) press(h.b);
});

// The mouse: what it is over gets the focus, so there is one thing lit, not two. Tabs open when they get it, so those
// wait for a click. The right button goes back. No window can open for a list or a colour, so a click steps through.
addEventListener("pointermove", (e) => {
  if (e.pointerType === "mouse" && (e.movementX || e.movementY)) document.documentElement.classList.remove("resting");
  if (e.pointerType !== "mouse" || (!e.movementX && !e.movementY) || e.buttons || picker.open || capture || calibrating) return;
  const el = e.target.closest?.("[data-nav]") || e.target.closest?.(".set")?.querySelector("[data-nav]");
  if (el && el !== document.activeElement && !el.matches(".tab, .srctab, .list, input[type=search], input[type=text]") && document.activeElement?.type !== "text" && navEls().includes(el)) el.focus({ preventScroll: true });
});
addEventListener("pointerdown", (e) => {
  if (e.pointerType !== "mouse") return;
  if (loadingSongs) { e.preventDefault(); e.stopImmediatePropagation(); return; }
  if (capture) { finishCapture(undefined); e.preventDefault(); return; }
  if (e.button === 2) { e.preventDefault(); if (current && current !== "loading") { press("back"); document.documentElement.classList.remove("resting"); } }
}, true);
addEventListener("mousedown", (e) => {
  const el = e.target;
  if (e.button || !(el.tagName === "SELECT" || el.type === "color")) return;
  e.preventDefault();
  el.focus({ preventScroll: true });
  nav(el.type === "color" ? "right" : "select");
}, true);
for (const what of ["click", "dblclick"]) addEventListener(what, (e) => { if (loadingSongs || (what === "click" && e.target.type === "color" && e.isTrusted)) { e.preventDefault(); e.stopImmediatePropagation(); } }, true);
addEventListener("contextmenu", (e) => e.preventDefault());

// Controllers → the same buttons. Strum (or the D-pad) up/down repeats while held.
const padPrev = new Map();
const padHeld = new Map();    // button → { since, fired, next }
function menuPads(now) {
  const pads = readPads();
  if (!pads.length) return;
  const active = !(isPlaying() && !isPaused()) && current && current !== "loading" && !loadingSongs;
  const P = settings.pad;
  const map = [
    ["up", [P.strumUp, 12, "stickUp"]], ["down", [P.strumDown, 13, "stickDown"]], ["left", [14, "stickLeft"]], ["right", [15, "stickRight"]],
    ["green", [P.green]], ["red", [P.red]], ["yellow", [P.yellow]], ["blue", [P.blue]], ["orange", [P.orange]],
    ["sp", [P.starPower]], ["start", [P.pause]],
  ];
  for (const pad of pads) {
    const prev = padPrev.get(pad.index);
    const btn = pad.buttons.map((b) => b.pressed);
    const [x = 0, y = 0] = pad.axes, side = Math.abs(x) > Math.abs(y);   // the left stick moves too, one way at a time
    Object.assign(btn, { stickUp: !side && y < -0.6, stickDown: !side && y > 0.6, stickLeft: side && x < -0.6, stickRight: side && x > 0.6 });
    padPrev.set(pad.index, btn);
    if (!prev) continue;                         // first sight of this pad: just remember its state
    if (capture?.type === "axis") {
      const base = capture.base.get(pad.index) || pad.axes;
      const i = pad.axes.findIndex((v, k) => Math.abs(v - (base[k] ?? 0)) > 0.5);
      if (i >= 0) finishCapture(i);
      else if (btn.some((p, k) => p && !prev[k])) finishCapture(undefined);   // a button instead: leave it as it was
      continue;
    }
    if (capture?.type === "key") {                 // waiting for the keyboard: any button gives up
      if (btn.some((p, k) => p && !prev[k])) finishCapture(undefined);
      continue;
    }
    if (capture?.type === "pad") {
      const i = btn.findIndex((p, k) => p && !prev[k]);
      if (i >= 0) finishCapture(i);
      continue;
    }
    if (!active) { padHeld.clear(); continue; }
    if (calibrating) { if (btn.some((p, k) => p && !prev[k])) calTap(performance.now()); continue; }
    for (const [b, idxs] of map) {
      const down = idxs.some((k) => k != null && k !== -1 && btn[k]);
      const was = idxs.some((k) => k != null && k !== -1 && prev[k]);
      const h = padHeld.get(b);
      if (down && !was) {
        if (holdsHere(b)) padHeld.set(b, { since: now, fired: false, wait: true });
        else { press(b); padHeld.set(b, { since: now, next: now + 380 }); }
      } else if (down && h) {
        if (h.wait && !h.fired && now - h.since >= HOLD_MS) { h.fired = true; hold(b); }
        else if (!h.wait && repeats(b) && now >= h.next) { press(b); h.next = now + 90; }
      } else if (!down && h) {
        if (h.wait && !h.fired) press(b);
        padHeld.delete(b);
      }
    }
  }
}
function menuLoop(now) {
  menuPads(now);
  if (calibrating) calFrame();
  requestAnimationFrame(menuLoop);
}

// ---------------------------------------------------------------- advanced search (Find songs)
// Bridge's advanced search, cut down to five-fret guitar: text fields with exact/exclude, part,
// difficulty, length, intensity and notes-per-second ranges, a few "chart has" switches, and the order.
const adv = { open: false, q: null, back: null };
const advForm = $("advForm");
const segValue = (id) => $(id).querySelector("[aria-pressed=true]")?.dataset.v || "";
function setSeg(id, v) { for (const b of $(id).children) b.setAttribute("aria-pressed", String((b.dataset.v || "") === (v || ""))); }
for (const id of ["advPart", "advDiff", "advSort"]) for (const b of $(id).children) b.addEventListener("click", () => setSeg(id, b.dataset.v));
for (const t of advForm.querySelectorAll(".tog")) t.addEventListener("click", () => t.setAttribute("aria-pressed", String(t.getAttribute("aria-pressed") !== "true")));
for (const t of advForm.querySelectorAll(".tri")) t.addEventListener("click", () => { t.dataset.v = { "": "yes", yes: "no", no: "" }[t.dataset.v || ""]; });
function readAdv() {
  const q = {};
  for (const i of advForm.querySelectorAll("input[type=text]")) {
    const value = i.value.trim();
    if (!value) continue;
    const tog = (f) => advForm.querySelector(`.tog[data-q="${i.dataset.q}"][data-f="${f}"]`).getAttribute("aria-pressed") === "true";
    q[i.dataset.q] = { value, exact: tog("exact"), exclude: tog("exclude") };
  }
  for (const i of advForm.querySelectorAll("input[type=number]")) if (i.value !== "" && Number.isFinite(Number(i.value))) q[i.dataset.q] = Number(i.value);
  for (const t of advForm.querySelectorAll(".tri")) if (t.dataset.v) q[t.dataset.q] = t.dataset.v === "yes";
  if (segValue("advPart")) q.instrument = segValue("advPart");
  if (segValue("advDiff")) q.difficulty = segValue("advDiff");
  if (segValue("advSort")) q.sort = segValue("advSort");
  return q;
}
function writeAdv(q = {}) {
  for (const i of advForm.querySelectorAll("input[type=text]")) i.value = q[i.dataset.q]?.value || "";
  for (const t of advForm.querySelectorAll(".tog")) t.setAttribute("aria-pressed", String(!!q[t.dataset.q]?.[t.dataset.f]));
  for (const i of advForm.querySelectorAll("input[type=number]")) i.value = Number.isFinite(q[i.dataset.q]) ? q[i.dataset.q] : "";
  for (const t of advForm.querySelectorAll(".tri")) t.dataset.v = typeof q[t.dataset.q] === "boolean" ? (q[t.dataset.q] ? "yes" : "no") : "";
  setSeg("advPart", q.instrument); setSeg("advDiff", q.difficulty); setSeg("advSort", q.sort);
}
const filterCount = (q) => Object.keys(q || {}).filter((k) => k !== "sort").length;
function advButton() {
  const b = $("advBtn");
  b.hidden = mode !== "find" || current !== "songs";
  b.classList.toggle("on", !!adv.q);
  b.textContent = adv.q ? `Advanced search · ${filterCount(adv.q) || "sorted"}${filterCount(adv.q) ? ` filter${filterCount(adv.q) === 1 ? "" : "s"}` : ""}` : "Advanced search";
}
function openAdv() {
  if (current !== "songs") return;
  if (mode !== "find") setMode("find");
  adv.open = true; adv.back = document.activeElement;
  writeAdv(adv.q || {});
  $("adv").hidden = false;
  renderLegend("adv");
  requestAnimationFrame(() => advForm.querySelector("input[type=text]").focus());
}
function closeAdv() {
  adv.open = false;
  $("adv").hidden = true;
  (adv.back && visible(adv.back) ? adv.back : $("songList")).focus({ preventScroll: true });
}
function runAdv() {
  const q = readAdv();
  adv.q = Object.keys(q).length ? q : null;
  closeAdv();
  $("search").value = "";
  advButton();
  runFind(true);
  $("songList").focus({ preventScroll: true });
}
function advInput(b) {
  const el = document.activeElement;
  const field = el?.tagName === "INPUT";
  if (b === "up" || b === "down") moveFocus(b === "up" ? -1 : 1);
  else if (b === "left" || b === "right" || b === "yellow" || b === "blue") nav(b === "left" || b === "yellow" ? "left" : "right");
  else if (b === "orange" || b === "start" || (b === "select" && field)) runAdv();
  else if (b === "green" || b === "select") { if (!field) el?.click(); }
  else if (b === "red" || b === "back") closeAdv();
}
advForm.addEventListener("submit", (e) => { e.preventDefault(); runAdv(); });
$("advGo").addEventListener("click", (e) => { e.preventDefault(); runAdv(); });
$("advClose").addEventListener("click", closeAdv);
$("advReset").addEventListener("click", () => writeAdv({}));
$("advBtn").addEventListener("click", openAdv);
$("adv").addEventListener("click", (e) => { if (e.target === $("adv")) closeAdv(); });

// ---------------------------------------------------------------- picker (sort list, section list)
const picker = { open: false, items: [], sel: 0, onPick: null, back: null };
function openPicker(title, items, at, onPick) {
  picker.open = true; picker.items = items; picker.onPick = onPick; picker.back = document.activeElement;
  $("pickerTitle").textContent = title;
  $("pickerNote").textContent = "Up and down to move · green or Enter to pick · red or Esc to close";
  $("pickerList").replaceChildren(...items.map((it, i) => {
    const b = document.createElement("button");
    b.type = "button"; b.className = "pi" + (it.current ? " cur" : "") + (it.cls ? ` ${it.cls}` : "");
    const s = document.createElement("span"); s.textContent = it.label;
    b.append(s);
    if (it.note) { const n = document.createElement("small"); n.textContent = it.note; b.append(n); }
    b.addEventListener("click", () => pickAt(i));
    return b;
  }));
  $("picker").hidden = false;
  movePicker(at - picker.sel, at);
}
function movePicker(d, to) {
  const rows = $("pickerList").children;
  rows[picker.sel]?.classList.remove("sel");
  picker.sel = to ?? Math.max(0, Math.min(picker.items.length - 1, picker.sel + d));
  rows[picker.sel]?.classList.add("sel");
  rows[picker.sel]?.scrollIntoView({ block: "nearest" });
}
function closePicker() {
  picker.open = false;
  $("picker").hidden = true;
  (picker.back && visible(picker.back) ? picker.back : $("songList")).focus({ preventScroll: true });
}
function pickAt(i) { const fn = picker.onPick; closePicker(); fn?.(picker.items[i], i); }
function pickerInput(b) {
  if (b === "up" || b === "down") movePicker(b === "up" ? -1 : 1);
  else if (b === "left" || b === "right") movePicker(b === "left" ? -8 : 8);
  else if (b === "green" || b === "select") pickAt(picker.sel);
  else if (b === "red" || b === "back" || b === "start" || b === "yellow" || b === "orange") closePicker();
}
$("picker").addEventListener("click", (e) => { if (e.target === $("picker")) closePicker(); });

function openSortPicker() {
  const ids = Object.keys(SORTS);
  openPicker("Sort songs by", ids.map((id) => ({ id, label: SORTS[id].label, current: id === settings.sort })),
    Math.max(0, ids.indexOf(settings.sort)), (it) => setSort(it.id));
}
function openSectionPicker() {
  if (!sections.length) return;
  const cur = sections.indexOf(sectionAt(sel));
  openPicker(`Jump to · ${sortDef().label}`, sections.map((s, i) => ({ label: s.label, note: `${s.count}`, current: i === cur })),
    Math.max(0, cur), (it, i) => { jumpToSection(sections[i]); $("songList").focus({ preventScroll: true }); });
}

// ---------------------------------------------------------------- the legend along the bottom
// A fret's own key, unless the menus use that key for moving.
const LEGEND_KEYS = { green: "Enter", red: "Escape", starPower: "Tab" };
const keyOf = (id) => LEGEND_KEYS[id] || settings.keys[id]?.find((c) => c && !MENU_KEYS[c]);
const LEGENDS = {
  main: [["green", "Select"], ["strum", "Move"]],
  simple: [["green", "Select"], ["red", "Back"], ["strum", "Move"]],
  pause: [["green", "Select"], ["red", "Resume"], ["strum", "Move"]],
  settings: [["green", "Select"], ["red", "Back"], ["starPower", "Next tab"], ["strum", "Move"]],
  songs: [["green", "Play"], ["red", "Back"], ["yellow", "Sort", "Hold: sort list"], ["blue", "Search", "Hold: favorite"], ["orange", "Next section", "Hold: section list"], ["starPower", "Switch tab"], ["strum", "Move"]],
  find: [["green", "Play"], ["red", "Back"], ["blue", "Search", "Hold: advanced search"], ["starPower", "Switch tab"], ["strum", "Move"]],
  adv: [["green", "Pick / toggle"], ["red", "Close"], ["orange", "Search"], ["strum", "Move"]],
};
function renderLegend(menu) {
  const el = (menu === "adv" ? $("adv") : menus[menu])?.querySelector("footer.legend");
  if (!el) return;
  const kind = el.dataset.legend === "songs" && mode === "find" ? mode : el.dataset.legend;
  const items = LEGENDS[kind] || LEGENDS.simple;
  el.replaceChildren(...items.map(([id, label, note]) => {
    const s = document.createElement("span");
    s.className = "lg" + (id === "starPower" ? " sp" : "");
    let icon, key;
    if (id === "strum") { icon = document.createElement("i"); icon.className = "strumk"; icon.textContent = "⇅"; key = "WASD"; }
    else if (id === "starPower") { icon = document.createElement("i"); icon.className = "strumk"; icon.textContent = "★"; key = keyOf("starPower") && keyName(keyOf("starPower")); }
    else { icon = document.createElement("i"); icon.className = `fb ${id}`; key = keyOf(id) && keyName(keyOf(id)); }
    const b = document.createElement("b"); b.textContent = label;
    if (key) { const k = document.createElement("kbd"); k.textContent = key; b.append(k); }
    s.append(icon, b);
    if (note) { const n = document.createElement("small"); n.textContent = note; s.append(n); }
    return s;
  }));
}

// ---------------------------------------------------------------- main menu + credits
for (const b of document.querySelectorAll("[data-go]")) {
  b.addEventListener("click", () => {
    const to = b.dataset.go;
    if (to === "settings") { returnTo = current === "pause" ? "pause" : "main"; openSettings(); return; }
    if (b.dataset.src) mode = b.dataset.src;   // Play / Main setlist / Find songs open their own tab
    show(to);
    if (to === "songs") enterSongs();
  });
}
for (const b of document.querySelectorAll("[data-back]")) b.addEventListener("click", back);
// ---------------------------------------------------------------- song library + select
let library = [];       // My songs: the player's own files, downloads, and saved songs not downloaded yet
let view = [];          // what the list shows now (filtered + sorted)
let sel = 0;
let mode = "mine";      // "mine" | "setlist" | "fest" | "find"
let festSongs = null;   // the Festival tab (Fortnite Festival pad charts, cloud.festival)
let setlistSongs = null, findSongs = [], findFound = 0, findPage = 1, findQuery = null;
const stored = new Map();      // md5 → downloaded .sng File
const downloads = new Map();   // md5 → { p: 0..1, promise }
let savedHandle = null;
let opened = { id: null, data: null };   // the selected song's files, once read

function sourceList() { return mode === "mine" ? library : mode === "setlist" ? (setlistSongs || []) : mode === "fest" ? (festSongs || []) : findSongs; }
function setCount() {
  const all = sourceList();
  const n = all.length ? `${view.length === all.length ? "" : `${view.length} of `}${all.length}` : "";
  $("songCount").textContent = mode === "find" ? (findFound ? `${findFound.toLocaleString()} on Chorus` : "")
    : mode === "setlist" && setlistSongs ? `Main setlist · ${n || "empty"}`
    : mode === "fest" && festSongs ? `Fortnite Festival pad charts · ${n || "empty"}`
    : n;
}

export function addSongs(entries) {
  const seen = new Set(library.map((e) => `${e.id}|${e.path}`));
  let added = 0;
  for (const e of entries) { const k = `${e.id}|${e.path}`; if (!seen.has(k)) { seen.add(k); library.push(e); added++; } }
  applyFilter();
  if (current === "main") renderTiles();
  return added;
}

// Sorts, Clone Hero style: each one groups the list into its own sections (artists for Artist, letters for
// Title, years for Year...). `col` is the column whose header lights up; `rail` shows the A–Z rail.
const INST_KEY = ["guitar", "bass", "rhythm", "coop", "keys"];
const partDiff = (e) => e.diffs?.[INST_KEY[settings.lastInstrument] || "guitar"] ?? -1;
let bests = {};
const bestFor = (e) => bests[bestKey(e.id, settings.lastInstrument, settings.lastDifficulty, settings.modifiers)] || null;
const txt = (a, b) => (a || "").localeCompare(b || "", undefined, { sensitivity: "base", numeric: true });
const byArtist = (a, b) => txt(a.artist, b.artist) || txt(a.title, b.title);
const byTitle = (a, b) => txt(a.title, b.title) || txt(a.artist, b.artist);
const letter = (t) => { const c = (t || "").trim().charAt(0).toUpperCase(); return /[A-Z]/.test(c) ? c : "#"; };
const named = (v, none) => (v || "").trim() || none;
const yearOf = (e) => (String(e.year || "").match(/\d{4}/) || [""])[0];
const minutes = [[120, "Under 2 minutes"], [180, "2 to 3 minutes"], [240, "3 to 4 minutes"], [300, "4 to 5 minutes"], [420, "5 to 7 minutes"], [600, "7 to 10 minutes"], [Infinity, "Over 10 minutes"]];
const accOf = (e) => { const b = bestFor(e); return b ? b.accuracy ?? 0 : -1; };
const bestGroup = (a) => a < 0 ? "Not played yet" : a >= 1 ? "100%" : a >= 0.95 ? "95 to 99%" : a >= 0.9 ? "90 to 94%" : a >= 0.8 ? "80 to 89%" : "Under 80%";
const folderOf = (e) => e.cloud ? "Downloaded songs" : (e.path || "").split("/").slice(0, -1).join("/") || "Top folder";
const favOf = (e) => (prefs.isFavorite(e.id) ? 1 : 0);
const playsN = (e) => prefs.playsOf(e.id)?.n || 0;
const playsLast = (e) => prefs.playsOf(e.id)?.last || 0;
const playGroup = (n) => n >= 20 ? "Played 20+ times" : n >= 10 ? "Played 10 to 19 times" : n >= 5 ? "Played 5 to 9 times" : n >= 2 ? "Played 2 to 4 times" : n === 1 ? "Played once" : "Not played yet";
function recentGroup(last) {
  if (!last) return "Not played yet";
  const days = (Date.now() - last) / 864e5;
  return days < 1 ? "Today" : days < 7 ? "This week" : days < 31 ? "This month" : "Earlier";
}
const SORTS = {
  artist: { label: "Artist", col: 1, rail: true, cmp: byArtist, group: (e) => named(e.artist, "Unknown artist") },
  title: { label: "Title", col: 0, rail: true, cmp: byTitle, group: (e) => letter(e.title) },
  album: { label: "Album", col: -1, rail: true, cmp: (a, b) => txt(a.album, b.album) || byArtist(a, b), group: (e) => named(e.album, "No album") },
  genre: { label: "Genre", col: -1, rail: true, cmp: (a, b) => txt(a.genre, b.genre) || byArtist(a, b), group: (e) => named(e.genre, "No genre") },
  year: { label: "Year", col: -1, cmp: (a, b) => (yearOf(a) || "9999").localeCompare(yearOf(b) || "9999") || byArtist(a, b), group: (e) => yearOf(e) || "No year" },
  difficulty: { label: "Difficulty", col: 2, cmp: (a, b) => partDiff(a) - partDiff(b) || byTitle(a, b),
    group: (e) => partDiff(e) < 0 ? `No ${instName(settings.lastInstrument).toLowerCase()} part` : `Difficulty ${partDiff(e)}` },
  length: { label: "Length", col: 3, cmp: (a, b) => (a.lengthMs || 9e9) - (b.lengthMs || 9e9),
    group: (e) => e.lengthMs > 0 ? minutes.find(([s]) => e.lengthMs < s * 1000)[1] : "Unknown length" },
  charter: { label: "Charter", col: -1, rail: true, cmp: (a, b) => txt(a.charter || "~", b.charter || "~") || byTitle(a, b), group: (e) => named(e.charter, "Unknown charter") },
  best: { label: "Best %", col: 4, cmp: (a, b) => accOf(b) - accOf(a) || byTitle(a, b), group: (e) => bestGroup(accOf(e)) },
  folder: { label: "Folder", col: -1, rail: true, cmp: (a, b) => txt(folderOf(a), folderOf(b)) || txt(a.path, b.path), group: folderOf },
  favorites: { label: "Favorites", col: -1, cmp: (a, b) => favOf(b) - favOf(a) || byArtist(a, b), group: (e) => favOf(e) ? "Favorites" : "Everything else" },
  plays: { label: "Most played", col: -1, cmp: (a, b) => playsN(b) - playsN(a) || byTitle(a, b), group: (e) => playGroup(playsN(e)) },
  recent: { label: "Recently played", col: -1, cmp: (a, b) => playsLast(b) - playsLast(a) || byTitle(a, b), group: (e) => recentGroup(playsLast(e)) },
};
const sortDef = () => SORTS[settings.sort] || SORTS.artist;
let sections = [];      // [{ label, start, count }] over view
let rowEls = [];        // view index → row element

// Sort pills (and the yellow button) pick the sort.
const sortRow = $("sortRow");
for (const [id, d] of Object.entries(SORTS)) {
  const b = document.createElement("button");
  b.type = "button"; b.className = "sortpill"; b.dataset.sort = id; b.textContent = d.label;
  b.setAttribute("role", "radio");
  b.addEventListener("click", () => setSort(id));
  sortRow.append(b);
}
function setSort(id) {
  if (!SORTS[id]) return;
  settings.sort = id; save();
  applyFilter();
}
function nextSort(d = 1) {
  const ids = Object.keys(SORTS);
  setSort(ids[(ids.indexOf(settings.sort) + d + ids.length) % ids.length]);
}

let filterTimer = 0;
function applyFilter() {
  const keep = view[sel];
  const q = $("search").value.trim().toLowerCase();
  const words = q && mode !== "find" ? q.split(/\s+/) : [];
  try { bests = allBests(); } catch { bests = {}; }
  view = sourceList().filter((e) => {
    if (!words.length) return true;
    const hay = `${e.title} ${e.artist} ${e.album} ${e.charter} ${e.genre}`.toLowerCase();
    return words.every((w) => hay.includes(w));
  });
  if (mode !== "find") view.sort(sortDef().cmp);
  const kept = keep ? view.findIndex((e) => sameSong(e, keep)) : -1;
  sel = Math.max(0, kept);
  renderList();
  setCount();
  $("songsEmpty").hidden = !(mode === "mine" && library.length === 0);
  $("dlAll").hidden = !(mode === "setlist" && setlistSongs?.some((e) => !isReady(e)));
  sortRow.hidden = mode === "find" || (mode === "mine" && library.length === 0);
  for (const b of sortRow.querySelectorAll(".sortpill")) b.setAttribute("aria-checked", String(b.dataset.sort === settings.sort));
  $("addFolder").hidden = mode !== "mine";
  menus.songs.querySelector(".adds label[for=addSng]").hidden = mode !== "mine";
  $("search").placeholder = mode === "find" ? (adv.q ? "Advanced filters on · type to search normally" : "Search Chorus") : "Search songs, artists, charters";
  advButton();
  menus.songs.querySelector(".cols").hidden = mode === "mine" && library.length === 0;
  renderLegend("songs");
  if (view.length) select(sel, true); else { clearDetail(); renderRail(); }
}
$("search").addEventListener("input", () => {
  clearTimeout(filterTimer);
  if (mode === "find" && adv.q) { adv.q = null; advButton(); }
  filterTimer = mode === "find" ? setTimeout(() => runFind(true), 450) : setTimeout(applyFilter, 120);
});

// One small bar per difficulty level (0–6), red at 6, like Clone Hero's intensity.
function mini(level) {
  const span = document.createElement("span");
  span.className = "mini" + (level >= 6 ? " hot" : "") + (level < 0 ? " none" : "");
  for (let k = 0; k < 6; k++) { const i = document.createElement("i"); if (k < level) i.className = "on"; span.append(i); }
  return span;
}
function renderHead() {
  const cols = ["Title", "Artist", instName(settings.lastInstrument).replace(" guitar", ""), "Length", "Best"];
  const on = mode === "find" ? -1 : sortDef().col;
  $("listHead").replaceChildren(...cols.map((c, i) => { const s = document.createElement("span"); s.textContent = c + (i === on ? " ▲" : ""); if (i === on) s.className = "sorted"; return s; }));
}
function renderList() {
  renderHead();
  const frag = document.createDocumentFragment();
  sections = []; rowEls = [];
  const def = sortDef();
  let last = null, alt = false;
  view.forEach((e, i) => {
    if (mode !== "find") {
      const g = def.group(e);
      if (g !== last) {
        last = g; alt = false;
        sections.push({ label: g, start: i, count: 0 });
        const h = document.createElement("div");
        h.className = "sec";
        const b = document.createElement("b"); b.textContent = g;
        h.append(b, document.createElement("small"));
        frag.append(h);
        sections.at(-1).el = h;
      }
      sections.at(-1).count++;
    }
    const row = document.createElement("div");
    row.className = "song-row" + (alt ? " alt" : "");
    alt = !alt;
    row.setAttribute("role", "option");
    row.dataset.i = i;
    const t = document.createElement("span"); t.className = "t" + (prefs.isFavorite(e.id) ? " fav" : ""); t.textContent = e.title;
    const a = document.createElement("span"); a.className = "a"; a.textContent = e.artist;
    const l = document.createElement("span");
    rowState(l, e);
    const p = document.createElement("span");
    const best = bestFor(e);
    p.className = "pc" + (best ? (best.fc ? " fc" : "") : " none");
    p.textContent = best ? `${Math.floor((best.accuracy ?? 0) * 100)}%` : "—";
    row.append(t, a, mini(partDiff(e)), l, p);
    rowEls.push(row);
    frag.append(row);
  });
  for (const s of sections) s.el.lastChild.textContent = `${s.count} song${s.count === 1 ? "" : "s"}`;
  if (mode === "find" && findSongs.length < findFound) {
    const more = document.createElement("div");
    more.className = "song-row more"; more.dataset.more = "1"; more.textContent = "More results";
    frag.append(more);
  }
  if (!view.length && mode === "find") {
    const m = document.createElement("p"); m.className = "msg";
    m.textContent = findQuery === null ? "Searching Chorus…" : adv.q ? "No charts match those filters." : "No charts with guitar or bass found.";
    frag.append(m);
  }
  $("songList").replaceChildren(frag);
}
// The length column: length, or download state for songs not downloaded yet.
function rowState(el, e) {
  const d = e.cloud && downloads.get(e.cloud.md5);
  el.className = "len" + (d ? " busy" : !isReady(e) ? " cloud" : "");
  el.textContent = d ? `${Math.round(d.p * 100)}%` : !isReady(e) ? `↓ ${lib.formatLength(e.lengthMs)}`.trim() : lib.formatLength(e.lengthMs);
}
function refreshRow(md5) {
  view.forEach((e, i) => { if (e.cloud?.md5 === md5 && rowEls[i]) rowState(rowEls[i].querySelector(".len"), e); });
}
$("songList").addEventListener("click", (e) => {
  const row = e.target.closest(".song-row");
  if (row?.dataset.more) { runFind(false); return; }
  if (row) { select(Number(row.dataset.i)); $("songList").focus({ preventScroll: true }); }
});
$("songList").addEventListener("dblclick", (e) => { if (e.target.closest(".song-row")) choose(); });

// Sections: which one holds a song, jumping between them (orange), and the A–Z rail.
const sectionAt = (i) => { let s = null; for (const x of sections) { if (x.start > i) break; s = x; } return s; };
function nextSection(d = 1) {
  if (!sections.length) return;
  const cur = sections.indexOf(sectionAt(sel));
  const to = sections[(cur + d + sections.length) % sections.length];
  select(to.start);
}
function jumpToSection(s) {
  if (!s) return;
  select(s.start);
  s.el?.scrollIntoView({ block: "start" });
}
function renderRail() {
  const rail = $("rail");
  const def = sortDef();
  if (mode === "find" || !def.rail || !sections.length) { rail.replaceChildren(); return; }
  const firstBy = new Map();
  for (const s of sections) { const L = letter(s.label); if (!firstBy.has(L)) firstBy.set(L, s); }
  const cur = letter(sectionAt(sel)?.label);
  rail.replaceChildren(..."#ABCDEFGHIJKLMNOPQRSTUVWXYZ".split("").map((L) => {
    const span = document.createElement("span");
    span.textContent = L;
    const s = firstBy.get(L);
    if (s) { span.className = L === cur ? "has on" : "has"; span.addEventListener("click", () => jumpToSection(s)); }
    return span;
  }));
}

function moveSel(d) {
  if (!view.length) return;
  // Reaching the end of Chorus results loads the next page.
  if (mode === "find" && sel + d >= view.length && findSongs.length < findFound) { runFind(false); return; }
  select(Math.max(0, Math.min(view.length - 1, sel + d)));
}

let detailTimer = 0;
// The same song, even after the list was rebuilt (a download finished).
const sameSong = (a, b) => !!a && !!b && (a === b || (a.cloud && b.cloud ? a.cloud.md5 === b.cloud.md5 : a.id === b.id && a.path === b.path));
let shownSong = null;   // the song whose details, art and preview are showing

function select(i, quiet = false) {
  rowEls[sel]?.classList.remove("sel");
  rowEls[sel]?.removeAttribute("aria-selected");
  sel = i;
  const row = rowEls[sel];
  if (row) {
    row.classList.add("sel"); row.setAttribute("aria-selected", "true");
    // The first song of a section brings its heading into view with it.
    const s = sectionAt(sel);
    if (s?.start === sel && s.el) s.el.scrollIntoView({ block: "nearest" });
    row.scrollIntoView({ block: "nearest" });
  }
  renderRail();
  const e = view[sel];
  if (!e) return;
  if (!sameSong(e, shownSong)) stopPreview();   // a different song: the last one's preview stops
  shownSong = e;
  showDetail(e);
  clearTimeout(detailTimer);
  if (!quiet || current === "songs") detailTimer = setTimeout(() => loadExtras(e), 380);
}

// Nothing selected (an empty list or a search with no matches): the panel says so, with no buttons.
function clearDetail() {
  $("detail").classList.add("blank");
  for (const id of ["dTitle", "dArtist"]) $(id).textContent = "";
  $("dNote").textContent = view.length ? "" : $("search").value.trim() ? "No songs match your search." : "";
  $("dMeta").replaceChildren();
  $("dParts").replaceChildren();
  $("dBest").replaceChildren();
  $("dYear").hidden = true;
  setArt(null, "");
}

let artUrl = null;
function setArt(url, title) {
  if (artUrl?.startsWith("blob:")) URL.revokeObjectURL(artUrl);
  artUrl = url;
  $("art").style.backgroundImage = url ? `url("${url}")` : "";
  $("art").classList.toggle("has", !!url);
  $("artText").textContent = (title || "?").trim().split(/\s+/).filter((w) => /[a-z0-9]/i.test(w[0])).slice(0, 2).map((w) => w[0]).join("").toUpperCase() || "?";
  // The art, blurred, tints the whole song screen.
  const tint = $("songTint");
  tint.classList.toggle("art", !!url);
  tint.style.setProperty("--art", url ? `url("${url}")` : "none");
  // The song setup, open for this song: its big art too (the art can arrive after the setup opened).
  if (current === "setup" && setupCtx?.entry === shownSong) {
    $("sBigArt").style.backgroundImage = url ? `url("${url}")` : "";
    $("sBigArt").classList.toggle("has", !!url);
    $("setupTint").classList.toggle("art", !!url); $("setupTint").style.setProperty("--art", url ? `url("${url}")` : "none");
  }
}

// Scores are kept apart per modifier set ("|taps" is All taps alone, as before modifiers).
const bestKey = (id, inst, diff, mods) => `${id}|${inst}|${diff}${!mods ? "" : mods === MOD.allTaps ? "|taps" : `|m${mods}`}`;
const starText = (n) => "★".repeat(Math.min(5, Math.floor(n || 0)));
function bestLine(best, label) {
  const el = $("dBest");
  el.classList.toggle("none", !best);
  if (!best) { el.replaceChildren(`No score yet · ${label}`); return; }
  const b = document.createElement("b"); b.textContent = best.score.toLocaleString();
  const s = document.createElement("span"); s.className = "gold"; s.textContent = starText(best.stars);
  const parts = [b, s];
  if (best.fc) { const f = document.createElement("span"); f.className = "fcb"; f.textContent = "Full combo"; parts.push(f); }
  const l = document.createElement("span"); l.textContent = `${label} · ${Math.floor((best.accuracy ?? 0) * 100)}%`;
  el.replaceChildren(...parts, l);
}
const playLabel = (inst, diff, mods, e) => [`${instName(inst, e)}, ${DIFFICULTIES[diff]}`, ...modNames(mods)].join(", ");

function showDetail(e) {
  $("detail").classList.remove("blank");
  $("dTitle").textContent = e.title;
  $("dArtist").textContent = e.artist;
  const year = yearOf(e);
  $("dYear").hidden = !year; $("dYear").textContent = year;
  const pl = prefs.playsOf(e.id);
  $("dMeta").replaceChildren(...[e.album, e.genre, e.charter && `Charted by ${e.charter}`, lib.formatLength(e.lengthMs), pl?.n && `Played ${pl.n === 1 ? "once" : `${pl.n} times`}`].filter(Boolean)
    .map((t) => { const s = document.createElement("span"); s.textContent = t; return s; }));
  const parts = [[0, "Guitar", e.diffs.guitar], [1, "Bass", e.diffs.bass], [2, instName(2, e), e.diffs.rhythm], [3, "Co-op", e.diffs.coop]];
  if ((e.diffs.keys ?? -1) >= 0 || settings.lastInstrument === 4) parts.push([4, instName(4, e), e.diffs.keys]);
  // Each part is a button: picking one makes it the instrument the list shows, sorts by and scores for.
  $("dParts").replaceChildren(...parts.map(([inst, name, d]) => {
    const li = document.createElement("li");
    const b = Object.assign(document.createElement("button"), { type: "button", className: "pt" });
    b.dataset.nav = "";
    if (inst === settings.lastInstrument) { b.classList.add("on"); b.setAttribute("aria-pressed", "true"); }
    if ((d ?? -1) < 0) b.classList.add("none");
    b.title = `Show ${name.toLowerCase()} difficulty and scores`;
    const s = document.createElement("span"); s.textContent = name;
    b.append(s, mini(d ?? -1));
    b.addEventListener("click", () => listInstrument(inst));
    li.append(b);
    return li;
  }));
  bestLine(bestFor(e), playLabel(settings.lastInstrument, settings.lastDifficulty, settings.modifiers, e));
  $("dNote").textContent = "";
  setArt(null, e.title);
  detailButtons(e);
}
// The instrument the song list is about (its difficulty column and sort, its Best scores), picked on the
// song panel's part tiles: the list re-sorts and re-scores straight away, the same song still selected.
function listInstrument(inst) {
  if (inst === settings.lastInstrument) return;
  settings.lastInstrument = inst;
  save();
  const onPart = document.activeElement?.classList.contains("pt");
  applyFilter();
  if (onPart) $("dParts").querySelector(".pt.on")?.focus({ preventScroll: true });
}
function favButton(e) {
  const on = prefs.isFavorite(e.id);
  $("dFav").textContent = on ? "★ Favorite" : "☆ Favorite";
  $("dFav").setAttribute("aria-pressed", String(on));
}
function toggleFavorite() {
  const e = view[sel];
  if (!e || mode === "find") return;
  const on = prefs.toggleFavorite(e.id);
  favButton(e);
  rowEls[sel]?.querySelector(".t")?.classList.toggle("fav", on);
  toast(on ? `${e.title} is a favorite.` : `${e.title} is no longer a favorite.`, false, 1600);
  if (settings.sort === "favorites") applyFilter();
}
$("dFav").addEventListener("click", toggleFavorite);
function detailButtons(e) {
  favButton(e);
  $("dFav").hidden = mode === "find";
  const d = e.cloud && downloads.get(e.cloud.md5);
  const ready = isReady(e);
  $("choose").textContent = d ? `Downloading ${Math.round(d.p * 100)}%` : ready ? "Play" : "Download";
  $("choose").disabled = !!d;
  // Downloading: the button fills as it goes; a note says what's missing and how big it is.
  $("choose").classList.toggle("dl", !!d);
  $("choose").style.setProperty("--p", `${Math.round((d?.p || 0) * 100)}%`);
  $("dCancel").hidden = !d;
  const from = isFest(e) ? "Festival" : "Chorus", mb = (n) => `${(n / 1048576).toFixed(n < 10485760 ? 1 : 0)} MB`;
  if (d) $("dNote").textContent = d.total ? `Downloading ${mb(d.got)} of ${mb(d.total)} from ${from}` : `Downloading from ${from}…`;
  else if (!ready && e.cloud) $("dNote").textContent = `Not on this device yet: it downloads from ${from}.`;
  const canRemove = e.cloud && (ready || saved.has(e.cloud.md5)) && mode !== "find" && !d;
  $("dRemove").hidden = !canRemove;
  $("dRemove").textContent = ready ? "Remove download" : "Remove from my songs";
}

// Album art and the audio preview, once the selection settles.
async function loadExtras(e) {
  if (view[sel] !== e || current !== "songs") return;
  if (!isReady(e)) { const u = chorusArt(e.cloud?.albumArtMd5); if (u) setArt(u, e.title); return; }
  try {
    let data = null;
    if (fileFor(e)) data = await openFor(e);
    if (view[sel] !== e) return;
    const url = await lib.albumArt(e, data);
    if (view[sel] !== e) { if (url) URL.revokeObjectURL(url); return; }
    if (url) setArt(url, e.title);
    else { const u = chorusArt(e.cloud?.albumArtMd5); if (u) setArt(u, e.title); }
    if (!(sameSong(preview.song, e) && preview.els.length)) startPreview(e, data);
  } catch { /* preview is best effort */ }
}

// The song's files (the last one opened is kept). `video`: a .sng's video too (only to play with it).
async function openFor(e, video = false) {
  if (opened.id === e && opened.data && (opened.data.video || !video)) return opened.data;
  if (!e.folder && !e.sng) e.sng = fileFor(e);
  opened = { id: null, data: null };   // let the last song's files go before reading this one
  const data = await lib.openSong(e, { video });
  opened = { id: e, data };
  return data;
}

// Preview: the song's stems through <audio> elements (they stream, so nothing big is decoded).
let preview = { els: [], urls: [], timer: 0, fade: 0 };
function stopPreview() {
  clearInterval(preview.fade); clearTimeout(preview.timer);
  preview.mogg?.stop();
  for (const a of preview.els) { if (preview.mogg?.el === a) continue; a.pause(); a.removeAttribute("src"); a.load(); }
  for (const u of preview.urls) URL.revokeObjectURL(u);
  preview = { els: [], urls: [], timer: 0, fade: 0 };
}
async function startPreview(e, data) {
  stopPreview();
  preview.song = e;
  const files = data ? data.files : e.folder;
  if (!files) return;
  const { stems, preview: clip } = data?.mogg ? { stems: [] } : lib.stemsOf(files);
  const names = clip ? [clip] : stems.filter((n) => !n.startsWith("crowd")).slice(0, 6);
  if (!names.length && !data?.mogg) return;
  const mine = preview;
  const els = [];
  // A Rock Band package: one element plays the whole mogg, mixed through Web Audio (the song and master
  // volumes are already on that path, so its own volume is just the fade).
  const target = () => settings.volMaster * settings.volSong * 0.8;
  let setVol = (v) => { for (const a of els) a.volume = v * target(); };
  if (data?.mogg) {
    let m;
    try { m = await moggPreview(data.mogg, e.previewMs >= 0 ? e.previewMs / 1000 : (e.lengthMs || 0) / 1000 * 0.35); } catch { return; }
    if (preview !== mine) { m.stop(); return; }
    mine.mogg = m;
    els.push(m.el);
    setVol = (v) => mine.mogg.setVolume(v * 0.8);
  }
  for (const n of names) {
    const v = files.get(n);
    const blob = v instanceof Uint8Array ? new Blob([v]) : v instanceof File ? v : await v.getFile();
    if (preview !== mine) return;
    const url = URL.createObjectURL(blob);
    mine.urls.push(url);
    const a = new Audio(url);
    a.preload = "auto"; a.volume = 0;
    els.push(a);
  }
  mine.els = els;
  await Promise.all(els.map((a) => new Promise((r) => { if (a.readyState >= 1) r(); else { a.onloadedmetadata = r; a.onerror = r; } })));
  if (preview !== mine) return;
  const dur = Math.max(...els.map((a) => a.duration || 0));
  const at = clip ? 0 : e.previewMs >= 0 ? e.previewMs / 1000 : dur * 0.35;
  for (const a of els) {
    const t = a === mine.mogg?.el ? Math.max(0, at - mine.mogg.offset) : at;   // a decoded preview slice starts mid-song
    try { a.currentTime = Math.min(t, Math.max(0, (a.duration || 0) - 1)); } catch { /* ignore */ }
  }
  try { await Promise.all(els.map((a) => a.play())); } catch { return; /* autoplay blocked until the first click */ }
  let v = 0;
  mine.fade = setInterval(() => { v = Math.min(1, v + 0.06); setVol(v); if (v >= 1) clearInterval(mine.fade); }, 40);
  mine.timer = setTimeout(() => {
    let w = 1;
    clearInterval(mine.fade);
    mine.fade = setInterval(() => { w -= 0.05; setVol(Math.max(0, w)); if (w <= 0) stopPreview(); }, 50);
  }, 28000);
}

// ---------------------------------------------------------------- song setup (Clone Hero style)
// Picking a song opens its setup: Ready, Instrument, Difficulty, Modifiers. Each of the last three opens
// its own list; Ready starts the song. Modifiers are YARG's guitar ones (Game.Start's bits).
const MOD = { allStrums: 1, allHopos: 2, allTaps: 4, hoposToTaps: 8, tapsToHopos: 16, opensToGreens: 2048 };
const MODS = [
  [MOD.allStrums, "All strums", "Every note must be strummed"],
  [MOD.allHopos, "All HOPOs", "Every note is a hammer-on"],
  [MOD.allTaps, "All taps", "No strumming at all. Easiest on a keyboard"],
  [MOD.hoposToTaps, "HOPOs to taps", "Hammer-ons become taps"],
  [MOD.tapsToHopos, "Taps to HOPOs", "Taps become hammer-ons"],
  [MOD.opensToGreens, "Opens to greens", "Open notes become green notes"],
];
const NOTE_TYPE_MODS = MOD.allStrums | MOD.allHopos | MOD.allTaps | MOD.hoposToTaps | MOD.tapsToHopos;   // one at a time
const modNames = (mods) => MODS.filter(([bit]) => mods & bit).map(([, name]) => name);

let setupCtx = null;
let setupView = "main";   // "main" | "modifiers" | "practice" | "from" | "to" | "speed"
// The chart's sections with readable names ("prc_verse_1" → "Verse 1"). Charts without any get one
// every 30 seconds, so practice still has stretches to pick.
function sectionName(n) {
  const s = String(n || "").replace(/^\s*(section|prc)[ _]/i, "").replace(/_/g, " ").replace(/\s+/g, " ").trim();
  return s ? s[0].toUpperCase() + s.slice(1) : "Section";
}
function sectionsOf(info) {
  let list = [];
  try { list = JSON.parse(G.Sections()).map((x) => ({ t: x.t, n: sectionName(x.n) })); } catch { list = []; }
  if (!list.length) for (let t = 0; t < (info.length || 0); t += 30) list.push({ t, n: lib.formatLength(t * 1000) || "0:00" });
  return list;
}
const PRACTICE_SPEEDS = [1, 0.9, 0.8, 0.75, 0.7, 0.6, 0.5];
// A song's files and its chart, read by the engine: { data, info }. Throws with a reason to show.
async function loadChart(e) {
  const data = await openFor(e, settings.videoBackgrounds);
  const isMidi = data.files.has("notes.mid");
  if (!isMidi && !data.files.has("notes.chart")) throw new Error("this song has no chart file");
  const chart = await lib.bytesOf(data.files.get(isMidi ? "notes.mid" : "notes.chart"));
  const info = JSON.parse(G.Load(chart, isMidi, Number(data.ini.hopo_frequency) || 0, Number(data.ini.sustain_cutoff_threshold) || 0));
  if (!info.ok) throw new Error(`the chart couldn't be read (${info.error})`);
  if (!info.tracks.length) throw new Error("the chart has no guitar or bass parts");
  return { data, info };
}
// ---------------------------------------------------------------- loading a song
// From the moment a song is chosen until it plays (or fails), a loading screen covers everything and nothing
// takes input: keys, controllers, mouse and touch. (A press while it loaded could back out or pick another
// song, and the first one then started on top of it.)
let loadingSongs = 0;
async function whileLoading({ entry, sub = "", step = "Loading the song…" }, fn) {
  loadingSongs++;
  const el = $("songLoad");
  $("slTitle").textContent = entry?.title || "";
  $("slArtist").textContent = entry?.artist || "";
  $("slSub").textContent = sub;
  $("slStep").textContent = step;
  const art = (shownSong === entry && artUrl) || chorusArt(entry?.cloud?.albumArtMd5);
  $("slArt").style.backgroundImage = art ? `url("${art}")` : "";
  $("slArt").classList.toggle("has", !!art);
  $("slArtText").textContent = (entry?.title || "?").trim().split(/\s+/).filter((w) => /[a-z0-9]/i.test(w[0])).slice(0, 2).map((w) => w[0]).join("").toUpperCase() || "?";
  el.hidden = false;
  for (const h of keysDown.values()) clearTimeout(h.timer);
  keysDown.clear();
  const was = document.activeElement;
  was?.blur?.();
  try { return await fn((text) => { $("slStep").textContent = text; }); } finally {
    if (--loadingSongs === 0) el.hidden = true;
    // Nothing opened (the song couldn't load): focus goes back where it was, so the keys and pad carry on.
    if ((!document.activeElement || document.activeElement === document.body) && was?.isConnected && was.offsetParent) was.focus({ preventScroll: true });
  }
}
// The setup's choices in a line, for the loading screen.
const loadSub = (c) => [instName(c.instrument, c.entry), DIFFICULTIES[c.difficulty], ...(c.practice ? ["Practice"] : [])].filter(Boolean).join(" · ");

async function choose() {
  const e = view[sel];
  if (!e) return;
  if (!isReady(e)) { downloadSong(e, true); return; }
  await whileLoading({ entry: e, step: "Opening the chart…" }, () => openChosen(e));
}
async function openChosen(e) {
  $("dNote").textContent = "Loading chart…";
  try {
    const { data, info } = await loadChart(e);
    if (view[sel] !== e) return;
    $("dNote").textContent = "";
    setupCtx = { entry: e, opened: data, info, instrument: null, difficulty: null, modifiers: settings.modifiers | 0, sections: sectionsOf(info) };
    const inst = info.tracks.find((t) => t.instrument === settings.lastInstrument) || info.tracks[0];
    pickInstrument(inst.instrument);
    openSetupScreen();
  } catch (err) {
    $("dNote").textContent = `Couldn't open this song: ${err.message}`;
  }
}
$("choose").addEventListener("click", choose);

function openSetupScreen() {
  const e = setupCtx.entry;
  $("sTitle").textContent = e.title;
  $("sArtist").textContent = [e.artist, e.album, yearOf(e)].filter(Boolean).join(" · ");
  // The song's art: on the card and, blurred, behind everything.
  const art = $("art").style.backgroundImage;
  $("sArt").style.backgroundImage = art || "";
  $("sBigArt").style.backgroundImage = art || "";
  $("sBigArt").classList.toggle("has", !!art);
  $("sBigArtText").textContent = $("artText").textContent;
  const tint = $("setupTint");
  tint.classList.toggle("art", !!art);
  tint.style.setProperty("--art", art || "none");
  $("sNote").textContent = "";
  setupView = "main";
  show("setup");
  renderSetup();
  // No art yet (the setup can open before the song list loaded it, e.g. straight after a download): from
  // the song's own files, else Chorus. setArt puts it on the setup too.
  if (!art) (async () => {
    const url = await lib.albumArt(e, setupCtx?.opened).catch(() => null) || chorusArt(e.cloud?.albumArtMd5);
    if (url && setupCtx?.entry === e && current === "setup") { shownSong = e; setArt(url, e.title); }
  })();
}
function difficultiesOf(instrument) {
  const t = setupCtx.info.tracks.find((x) => x.instrument === instrument);
  return [...t.difficulties].sort((a, b) => b - a);   // hardest first, like Clone Hero
}
function pickInstrument(instrument) {
  setupCtx.instrument = instrument;
  const diffs = difficultiesOf(instrument);
  const keep = setupCtx.difficulty ?? settings.lastDifficulty;
  setupCtx.difficulty = diffs.includes(keep) ? keep : diffs.find((x) => x <= 4) ?? diffs[0];
}
// A setting changed in place: ◀ value ▶. step(d) moves it one choice (−1 back, +1 on); left/right and a
// click on an arrow go either way, green or a click on the row goes on. extra: shown beside the value.
function setupCycle(label, value, step, extra = null) {
  const b = document.createElement("button");
  b.type = "button"; b.className = "sitem cyc"; b.dataset.nav = ""; b.dataset.cycle = "";
  const l = document.createElement("span"); l.textContent = label;
  const prev = Object.assign(document.createElement("span"), { className: "cy", textContent: "◀" });
  const v = Object.assign(document.createElement("span"), { className: "val" });
  v.append(value); if (extra) v.append(extra);
  const next = Object.assign(document.createElement("span"), { className: "cy", textContent: "▶" });
  b.append(l, prev, v, next);
  b.addEventListener("click", (ev) => step(ev.target === prev ? -1 : 1));
  b.addEventListener("cycle", (ev) => step(ev.detail));
  return b;
}
const cycleIn = (list, now, d) => list[(Math.max(0, list.indexOf(now)) + d + list.length) % list.length];
function ladder(at, of) {
  const s = Object.assign(document.createElement("span"), { className: "ladder" });
  for (let k = 0; k < of; k++) s.append(Object.assign(document.createElement("i"), { className: k <= at ? "on" : "" }));
  return s;
}
function setupItem(label, value, onPick, cls = "") {
  const b = document.createElement("button");
  b.type = "button"; b.className = "sitem " + cls; b.dataset.nav = "";
  const l = document.createElement("span"); l.textContent = label;
  b.append(l);
  if (value) { const v = document.createElement("small"); v.textContent = value; b.append(v); }
  b.addEventListener("click", onPick);
  return b;
}
function renderSetup(focusIndex) {
  const c = setupCtx;
  if (!c) return;
  const diff = c.info.tracks.find((t) => t.instrument === c.instrument);
  $("sPart").replaceChildren(`${instName(c.instrument, c.entry)} · ${DIFFICULTIES[c.difficulty]}`, mini(c.entry.diffs?.[INST_KEY[c.instrument]] ?? -1));
  $("sMods").textContent = touchActive() ? "Touch controls: All taps, Opens to greens" : modNames(c.modifiers).join(", ") || "No modifiers";
  const best = getBest(bestKey(c.entry.id, c.instrument, c.difficulty, touchMods(c.modifiers)));
  $("sBest").replaceChildren(...(best
    ? [Object.assign(document.createElement("b"), { textContent: best.score.toLocaleString() }), " ",
       Object.assign(document.createElement("span"), { className: "gold", textContent: starText(best.stars) }),
       ` · ${Math.floor((best.accuracy ?? 0) * 100)}%${best.fc ? " · Full combo" : ""} · your best`]
    : ["No score yet for this part and difficulty"]));
  const list = $("sList");
  let items = [];
  if (setupView === "main") {
    $("sListTitle").textContent = "";
    // Instrument and difficulty change in place; modifiers (several at once) and practice open
    // their own lists. The row keeps the focus as its value changes.
    const again = (row) => renderSetup(row);
    const insts = c.info.tracks.map((t) => t.instrument), diffs = difficultiesOf(c.instrument).slice().reverse();
    items = [
      setupItem(`Play ${c.entry.title}`, "", () => startChosen(), "ready"),
      setupCycle("Instrument", instName(c.instrument, c.entry), (d) => { pickInstrument(cycleIn(insts, c.instrument, d)); settings.lastInstrument = c.instrument; again(1); }),
      setupCycle("Difficulty", DIFFICULTIES[c.difficulty], (d) => { c.difficulty = cycleIn(diffs, c.difficulty, d); again(2); }, ladder(diffs.indexOf(c.difficulty), diffs.length)),
      setupItem("Modifiers", modNames(c.modifiers).join(", ") || "None", () => { setupView = "modifiers"; renderSetup(); }),
      setupItem("Practice", "Loop a section, slow it down", () => { setupView = "practice"; renderSetup(); }),
    ];
  } else if (setupView === "practice") {
    const p = practiceRange(c);
    $("sListTitle").textContent = "Practice";
    items = [
      setupItem("Start practice", "", () => startPractice(), "ready"),
      setupItem("From", c.sections[p.from].n, () => { setupView = "from"; renderSetup(); }),
      setupItem("To", c.sections[p.to].n, () => { setupView = "to"; renderSetup(); }),
      setupItem("Speed", `${Math.round(p.speed * 100)}%`, () => { setupView = "speed"; renderSetup(); }),
    ];
  } else if (setupView === "from" || setupView === "to") {
    const p = practiceRange(c);
    $("sListTitle").textContent = setupView === "from" ? "Practice from" : "Practice to the end of";
    items = c.sections.map((sec, i) => setupItem(sec.n, lib.formatLength(sec.t * 1000) || "0:00", () => {
      if (setupView === "from") { p.from = i; if (p.to < i) p.to = i; } else { p.to = i; if (p.from > i) p.from = i; }
      const back = setupView === "from" ? 1 : 2;
      setupView = "practice"; renderSetup(back);
    }, i === (setupView === "from" ? p.from : p.to) ? "cur" : ""));
  } else if (setupView === "speed") {
    const p = practiceRange(c);
    $("sListTitle").textContent = "Practice speed";
    items = PRACTICE_SPEEDS.map((v) => setupItem(`${Math.round(v * 100)}%`, v === 1 ? "Full speed" : "Slower, same pitch",
      () => { p.speed = v; setupView = "practice"; renderSetup(3); }, v === p.speed ? "cur" : ""));
  } else {
    $("sListTitle").textContent = "Choose modifiers";
    const toggle = (bit) => {
      c.modifiers = c.modifiers & bit ? c.modifiers & ~bit : (bit & NOTE_TYPE_MODS ? c.modifiers & ~NOTE_TYPE_MODS : c.modifiers) | bit;
      settings.modifiers = c.modifiers; save();
    };
    items = [
      setupItem("Done", "", () => { setupView = "main"; renderSetup(3); }, "ready"),
      setupItem("No modifiers", "", () => { c.modifiers = 0; settings.modifiers = 0; save(); renderSetup(1); }, "left"),
      ...MODS.map(([bit, name, help], i) => setupItem(name, help, () => { toggle(bit); renderSetup(i + 2); }, "left")),
    ];
    // A tick box in front of each one.
    items.slice(1).forEach((b, i) => {
      const on = i === 0 ? c.modifiers === 0 : !!(c.modifiers & MODS[i - 1][0]);
      const k = document.createElement("i"); k.className = "chk" + (on ? " on" : "");
      b.prepend(k);
    });
  }
  list.replaceChildren(...items);
  const cur = focusIndex ?? (setupView === "main" ? 0 : Math.max(0, items.findIndex((b) => b.classList.contains("cur"))));
  requestAnimationFrame(() => (items[cur] || items[0])?.focus({ preventScroll: true }));
}
// Red / Back: a list goes back to the setup, the setup goes back to the songs.
function setupBack() {
  if (["from", "to", "speed"].includes(setupView)) { const at = { from: 1, to: 2, speed: 3 }[setupView]; setupView = "practice"; renderSetup(at); return; }
  if (setupView !== "main") { const from = { modifiers: 3, practice: 4 }[setupView]; setupView = "main"; renderSetup(from); return; }
  setupCtx = null;
  show("songs");
  $("songList").focus({ preventScroll: true });
}

// ---------------------------------------------------------------- downloads, tabs
function fileFor(e) { return e.folder || e.sng ? e.sng : (e.cloud && stored.get(e.cloud.md5)) || null; }
function isReady(e) { return Boolean(e.folder || e.sng || (e.cloud && stored.has(e.cloud.md5))); }
const metaOf = (e, size) => ({ ...e.cloud, size: size || e.cloud.size || 0, title: e.title, artist: e.artist, charter: e.charter,
  album: e.album, year: e.year, genre: e.genre, lengthMs: e.lengthMs, previewMs: e.previewMs, diffs: e.diffs });

// My songs = own files + every saved or downloaded Chorus/setlist song (downloaded or not).
async function refreshCloud() {
  const own = library.filter((e) => !e.cloud);
  const cloud = [];
  const seen = new Set();
  for (const m of saved.songs) { seen.add(m.md5); cloud.push(lib.cloudEntry(m, stored.get(m.md5) || null)); }
  for (const [md5, file] of stored) {
    if (seen.has(md5)) continue;
    try { cloud.push(await lib.storedEntry(file, md5)); } catch { /* not a readable .sng */ }
  }
  library = own.concat(cloud);
  if (current === "songs") applyFilter();
  if (current === "main") renderTiles();
}

function downloadSong(e, playAfter = false, quiet = false) {
  const md5 = e.cloud.md5;
  if (downloads.has(md5)) return downloads.get(md5).promise;
  const job = { p: 0, got: 0, total: 0, promise: null, ctl: new AbortController() };
  downloads.set(md5, job);
  const tick = () => { refreshRow(md5); if (view[sel]?.cloud?.md5 === md5) detailButtons(view[sel]); };
  tick();
  job.promise = (async () => {
    try {
      const blob = await downloadChorus(e.cloud, (p, got, total) => { job.p = p; job.got = got; job.total = total; tick(); }, job.ctl.signal, settings.videoBackgrounds);
      const file = await store.save(md5, blob, isFest(e) ? "con" : "sng");
      stored.set(md5, file);
      saved.add(metaOf(e, blob.size));
      downloads.delete(md5);
      await refreshCloud();
      if (current === "songs") applyFilter();
      if (!quiet) toast(`Downloaded ${e.title}.`);
      if (playAfter && view[sel]?.cloud?.md5 === md5 && current === "songs") choose();
    } catch (err) {
      downloads.delete(md5);
      tick();
      if (job.ctl.signal.aborted) { if (view[sel]?.cloud?.md5 === md5) $("dNote").textContent = ""; toast(`Stopped downloading ${e.title}.`); }
      else toast(`Couldn't download ${e.title}: ${err.message}`, true);
    }
  })();
  return job.promise;
}
$("dCancel").addEventListener("click", () => { const e = view[sel], d = e?.cloud && downloads.get(e.cloud.md5); if (d) { d.ctl.abort(); $("dCancel").hidden = true; } });

$("dRemove").addEventListener("click", async () => {
  const e = view[sel];
  if (!e?.cloud) return;
  const md5 = e.cloud.md5;
  if (isReady(e)) {
    await store.remove(md5);
    stored.delete(md5);
    if (e.sng && !e.folder) e.sng = null;
    for (const list of [setlistSongs || [], festSongs || [], findSongs]) for (const x of list) if (x.cloud?.md5 === md5) x.sng = null;
    toast(`Removed the download of ${e.title}. It stays in My songs to download again.`);
  } else {
    saved.remove(md5);
    toast(`Removed ${e.title} from My songs.`);
  }
  opened = { id: null, data: null };
  await refreshCloud();
  applyFilter();
});

// Main setlist: "Download all" fetches the missing songs two at a time.
$("dlAll").addEventListener("click", async () => {
  const todo = (setlistSongs || []).filter((e) => !isReady(e) && !downloads.has(e.cloud.md5));
  if (!todo.length) return;
  toast(`Downloading ${todo.length} songs from Chorus…`);
  let next = 0;
  await Promise.all([0, 1].map(async () => { while (next < todo.length) await downloadSong(todo[next++]); }));
  applyFilter();
});

function setMode(m) {
  if (mode === m && current === "songs") return;
  mode = m;
  for (const t of document.querySelectorAll(".srctab")) t.setAttribute("aria-selected", String(t.dataset.src === m));
  stopPreview();
  $("search").value = m === "find" ? (findQuery || "") : "";
  sel = 0; view = [];
  if (m === "setlist" && !setlistSongs) loadSetlist();
  if (m === "fest" && !festSongs) loadFestival();
  if (m === "find" && findQuery === null) runFind(true);
  applyFilter();
}
for (const t of document.querySelectorAll(".srctab")) {
  t.addEventListener("click", () => setMode(t.dataset.src));
  t.addEventListener("focus", () => setMode(t.dataset.src));
}

// The Main setlist tab: a list packed with the game; each song downloads from Chorus.
async function loadSetlist() {
  try { setlistSongs = (await mainSetlist()).map((m) => lib.cloudEntry({ ...m, source: "setlist" }, stored.get(m.md5) || null)); }
  catch (err) { toast(`Couldn't load the main setlist: ${err.message}`, true); return; }
  if (mode === "setlist") {
    applyFilter();
    // The list was hidden while it loaded, so it couldn't take the focus: give it back.
    if (current === "songs" && !picker.open && document.activeElement === document.body) $("songList").focus({ preventScroll: true });
  }
}

// The Festival tab: Fortnite Festival's pad charts, downloaded one by one from GitHub when picked.
async function loadFestival() {
  try {
    festSongs = (await festival.songs()).map((m) => lib.cloudEntry(m, stored.get(m.md5) || null));
  } catch (err) {
    toast(`Couldn't load the Festival songs: ${err.message}`, true);
    return;
  }
  if (mode === "fest") {
    applyFilter();
    if (current === "songs" && !picker.open && document.activeElement === document.body) $("songList").focus({ preventScroll: true });
  }
}

// Find songs: Chorus search. An empty search shows the newest charts.
let findCtl = null;
async function runFind(fresh) {
  const q = $("search").value.trim();
  if (!fresh && findSongs.length >= findFound) return;
  findCtl?.abort();
  findCtl = new AbortController();
  const page = fresh ? 1 : findPage + 1;
  if (fresh) { findQuery = null; findSongs = []; findFound = 0; if (mode === "find") applyFilter(); }
  try {
    const r = adv.q ? await advancedChorus(adv.q, page, findCtl.signal) : await searchChorus(q, page, findCtl.signal);
    findQuery = q; findPage = page; findFound = r.found;
    const have = new Set(findSongs.map((e) => e.cloud.md5));
    findSongs = findSongs.concat(r.songs.filter((s) => !have.has(s.md5)).map((s) => lib.cloudEntry(s, stored.get(s.md5) || null)));
    if (mode === "find") {
      const at = sel;
      applyFilter();
      if (!fresh) select(Math.min(at + 1, view.length - 1));
    }
  } catch (err) {
    if (err.name === "AbortError") return;
    findQuery = q;
    if (mode === "find") applyFilter();
    toast(`Chorus search failed: ${err.message}`, true);
  }
}

async function initCloud() {
  try { for (const { md5, file } of await store.list()) stored.set(md5, file); } catch { /* no storage */ }
  await refreshCloud();
}

let lastCtx = null;
// The practice choice for this song: from / to (section indexes) and speed.
function practiceRange(c) {
  c.practiceSel ??= { from: 0, to: Math.min(c.sections.length - 1, 0), speed: 1 };
  return c.practiceSel;
}
// Practice: the chosen sections looped at the chosen speed. Nothing is scored or saved.
async function startPractice() {
  const c = setupCtx;
  if (!c || c.starting) return;
  const p = practiceRange(c);
  const end = p.to + 1 < c.sections.length ? c.sections[p.to + 1].t : (c.info.length || c.entry.lengthMs / 1000 || c.sections[p.to].t + 30);
  const label = p.from === p.to ? c.sections[p.from].n : `${c.sections[p.from].n} to ${c.sections[p.to].n}`;
  const ctx = { ...c, modifiers: touchMods(c.modifiers), practice: { start: c.sections[p.from].t, end, speed: p.speed, label } };
  c.starting = true;
  await whileLoading({ entry: c.entry, sub: `Practice · ${label} · ${Math.round(p.speed * 100)}%`, step: "Loading audio…" }, (step) => runPractice(c, { ...ctx, onStep: step }, label, p));
}
async function runPractice(c, ctx, label, p) {
  $("sNote").textContent = "Loading audio…";
  try {
    lastCtx = ctx;
    $("pauseSong").textContent = `Practice · ${c.entry.artist} – ${c.entry.title} · ${label} · ${Math.round(p.speed * 100)}%`;
    themeForNewSong();
    await startSong(ctx);
    hideMenus();
  } catch (err) {
    show("setup"); renderSetup();
    toast(`Couldn't start practice: ${err.message}`, true);
  } finally {
    c.starting = false;
    $("sNote").textContent = "";
  }
}

async function startChosen() {
  const ctx = setupCtx;
  if (!ctx) return;
  settings.lastInstrument = ctx.instrument;
  settings.lastDifficulty = ctx.difficulty;
  settings.modifiers = ctx.modifiers;
  settings.lastPlayed = { key: songKey(ctx.entry), instrument: ctx.instrument, difficulty: ctx.difficulty, modifiers: ctx.modifiers };
  save();
  stopPreview();
  if (ctx.starting) return;
  ctx.starting = true;
  await whileLoading({ entry: ctx.entry, sub: loadSub(ctx), step: "Loading audio…" }, (step) => runChosen(ctx, step));
}
async function runChosen(ctx, step) {
  $("sNote").textContent = "Loading audio…";
  try {
    // The run itself (touch controls play it with All taps; the setup keeps the player's own choice).
    const run = { ...ctx, modifiers: touchMods(ctx.modifiers), onStep: step };
    lastCtx = run;
    run.bestKey = bestKey(run.entry.id, run.instrument, run.difficulty, run.modifiers);
    prefs.played(run.entry.id);
    run.bestScore = getBest(run.bestKey)?.score || 0;
    $("pauseSong").textContent = `${run.entry.artist} – ${run.entry.title} · ${playLabel(run.instrument, run.difficulty, run.modifiers)}`;
    themeForNewSong();
    const r = await startSong(run);
    hideMenus();
    if (r.silent) toast("No audio found for this song, so it plays silently.");
  } catch (err) {
    show("setup");
    renderSetup();
    toast(`Couldn't start: ${err.message}`, true);
  } finally {
    ctx.starting = false;
    $("sNote").textContent = "";
  }
}

// Adding songs
function scanning(on, text = "Looking for songs…") { $("scanning").hidden = !on; $("scanning").textContent = text; }
async function runScan(promise) {
  scanning(true);
  try {
    const found = await promise;
    const added = addSongs(found);
    toast(found.length ? `Found ${found.length} song${found.length === 1 ? "" : "s"}${added < found.length ? ` (${added} new)` : ""}.` : "No songs found there. A song needs notes.chart or notes.mid, or a .sng file.", !found.length);
    if (current === "songs" && library.length) { $("songList").focus(); }
  } catch (err) {
    toast(`Couldn't read those files: ${err.message}`, true);
  } finally { scanning(false); }
}
const progress = (n) => scanning(true, n >= 0 ? `Looking for songs… ${n} found` : "Looking for songs…");
async function addFolder() {
  if (lib.canRemember) {
    const h = await lib.pickFolder();
    if (!h) return;
    savedHandle = h;
    $("reconnect").hidden = true;
    runScan(lib.scanHandle(h, progress));
  } else $("addFolderInput").click();
}
$("addFolder").addEventListener("click", addFolder);
$("emptyFolder").addEventListener("click", addFolder);
$("addFolderInput").addEventListener("change", (e) => { runScan(lib.scanFileList(e.target.files, progress)); e.target.value = ""; });
$("addSng").addEventListener("change", (e) => { runScan(lib.scanFileList(e.target.files, progress)); e.target.value = ""; });
$("reconnect").addEventListener("click", async () => {
  if (!savedHandle) return;
  if (await lib.folderAccess(savedHandle, true) === "granted") { $("reconnect").hidden = true; runScan(lib.scanHandle(savedHandle, progress)); }
  else toast("The browser didn't allow reading that folder. Choose it again.", true);
});
screen.addEventListener("dragover", (e) => { if (!isPlaying()) e.preventDefault(); });
screen.addEventListener("drop", (e) => {
  if (isPlaying()) return;
  e.preventDefault();
  if (current !== "songs") show("songs");
  runScan(lib.scanDrop(e.dataTransfer, progress));
});

async function initLibrary() {
  $("rememberNote").textContent = lib.canRemember
    ? "The folder you choose is remembered, so next time it's one click."
    : "The folder can't be remembered, so you'll choose it again next time.";
  savedHandle = await lib.savedFolder();
  if (!savedHandle) return;
  const access = await lib.folderAccess(savedHandle);
  if (access === "granted") runScan(lib.scanHandle(savedHandle, progress));
  else if (access === "prompt") { $("reconnect").hidden = false; $("reconnect").textContent = `Reopen “${savedHandle.name}”`; }
}

function enterSongs() {
  for (const t of document.querySelectorAll(".srctab")) t.setAttribute("aria-selected", String(t.dataset.src === mode));
  $("search").value = mode === "find" ? (findQuery || "") : "";
  if (mode === "setlist" && !setlistSongs) loadSetlist();
  if (mode === "fest" && !festSongs) loadFestival();
  if (mode === "find" && findQuery === null) runFind(true);
  applyFilter();
}
// Star power on the song list: My songs → Main setlist → Festival → Find songs.
function nextSource(d = 1) {
  const order = ["mine", "setlist", "fest", "find"];
  setMode(order[(order.indexOf(mode) + d + order.length) % order.length]);
  $("songList").focus({ preventScroll: true });
}

// Main menu tiles: continue the last song, the library.
function renderTiles() {
  const n = library.length, missing = library.filter((e) => !isReady(e)).length;
  $("libCount").textContent = n ? `${n} song${n === 1 ? "" : "s"}` : "No songs yet";
  $("libSub").textContent = n ? (missing ? `${missing} not downloaded yet` : "All ready to play") : "Add a folder, or get the main setlist";
  const last = settings.lastPlayed;
  const e = last && library.find((x) => songKey(x) === last.key);
  $("continueTile").hidden = !e;
  if (e) {
    $("continueTitle").textContent = e.title;
    const mods = last.modifiers ?? (last.allTaps ? MOD.allTaps : 0);
    const best = getBest(bestKey(e.id, last.instrument, last.difficulty, mods));
    $("continueSub").textContent = `${e.artist} · ${playLabel(last.instrument, last.difficulty, mods)}${best ? ` · best ${Math.floor((best.accuracy ?? 0) * 100)}%` : ""}`;
    const art = chorusArt(e.cloud?.albumArtMd5);
    $("continueArt").style.backgroundImage = art ? `url("${art}")` : "";
  }
}
const songKey = (e) => e.cloud ? `md5:${e.cloud.md5}` : `${e.id}|${e.path}`;
$("continueTile").addEventListener("click", () => {
  const key = settings.lastPlayed?.key;
  mode = "mine";
  show("songs");
  enterSongs();
  const i = view.findIndex((x) => songKey(x) === key);
  if (i >= 0) { select(i); requestAnimationFrame(() => $("songList").focus({ preventScroll: true })); }
});

// ---------------------------------------------------------------- settings
function openSettings() {
  const w = currentHitWindow();
  if (w.length === 2) $("hitWindowNote").textContent = `Shades where notes can still be hit: ${Math.round(w[0] * 1000)} ms early to ${Math.round(w[1] * 1000)} ms late`;
  show("settings"); selectTab(document.querySelector(".tab[aria-selected=true]")?.dataset.tab || "gameplay"); }
function nextTab() {
  const tabs = [...document.querySelectorAll(".tab:not([hidden])")];
  const i = tabs.findIndex((t) => t.getAttribute("aria-selected") === "true");
  const next = tabs[(i + 1) % tabs.length];
  selectTab(next.dataset.tab);
  next.focus();
}
function selectTab(name) {
  for (const t of document.querySelectorAll(".tab")) t.setAttribute("aria-selected", String(t.dataset.tab === name));
  for (const p of document.querySelectorAll(".pane")) p.hidden = p.dataset.pane !== name;
  if (name === "controls") renderBinds();
}
for (const t of document.querySelectorAll(".tab")) {
  t.addEventListener("click", () => selectTab(t.dataset.tab));
  t.addEventListener("focus", () => selectTab(t.dataset.tab));   // moving onto a tab opens it
}

// ---- In the title: the mod's own settings. The mod sends the list (app/preload.js) and hears
// what is changed. The two that matter most come first.
function renderGta() {
  const list = globalThis.phoneSettings;
  $("gtaTab").hidden = !list?.length;
  if (!list) return;
  const first = ["window", "console_window", "glass_ahead_ms", "glass_steps"], rank = (s) => (first.indexOf(s.key) + 1) || 9;
  const box = $("gtaRows"), keys = list.map((s) => s.key).join();
  if (box.dataset.keys !== keys) {                  // made once, then only the values change: the focus stays where it is
    box.dataset.keys = keys;
    box.replaceChildren(...[...list].sort((a, b) => rank(a) - rank(b)).map((s) => {
      const row = Object.assign(document.createElement("label"), { className: s.kind === "bool" ? "set check" : "set" });
      const text = document.createElement("span"), about = document.createElement("small");
      about.textContent = s.about;
      const el = document.createElement(s.kind === "choice" ? "select" : "input");
      el.dataset.nav = ""; el.dataset.key = s.key;
      text.append(`${s.label} `);
      if (s.kind === "bool") el.type = "checkbox";
      else if (s.kind === "int") {
        Object.assign(el, { type: "range", min: s.min, max: s.max, step: s.step });
        const out = document.createElement("output");
        text.append(out, " ");
        el.addEventListener("input", () => { out.textContent = el.value; globalThis.phoneConfig?.(s.key, Number(el.value)); });
      } else el.append(...s.options.map((o, i) => Object.assign(document.createElement("option"), { value: i, textContent: o })));
      if (s.kind !== "int") el.addEventListener("change", () => globalThis.phoneConfig?.(s.key, s.kind === "bool" ? Number(el.checked) : Number(el.value)));
      text.append(about);
      row.append(text, el);
      return row;
    }));
  }
  for (const s of list) {
    const el = box.querySelector(`[data-key="${s.key}"]`);
    if (s.kind === "bool") el.checked = !!s.value;
    else { el.value = s.value; if (s.kind === "int") el.closest("label").querySelector("output").textContent = s.value; }
  }
}
// Exit closes the app but not the page: the next time, the menu begins at its first item again.
$("exit").addEventListener("click", () => setTimeout(() => { if (current === "main") navEls()[0]?.focus({ preventScroll: true }); }, 0));
addEventListener("phonesettings", renderGta);
renderGta();

const pct = (v) => `${Math.round(v * 100)}%`;
const RANGES = { noteSpeed: (v) => `${v.toFixed(1)}×`, volMaster: pct, volSong: pct, volSfx: pct, backgroundBrightness: pct };
for (const [id, fmt] of Object.entries(RANGES)) {
  const el = $(id), out = $(id + "Out");
  el.value = settings[id];
  out.textContent = fmt(Number(el.value));
  el.addEventListener("input", () => {
    settings[id] = Number(el.value);
    out.textContent = fmt(settings[id]);
    if (id === "noteSpeed" && isPlaying()) stage.lookAhead = stage.baseLookAhead / settings.noteSpeed;
    audio.apply();
    save();
  });
}
for (const [id, key] of [["lefty", "lefty"], ["missSounds", "missSounds"], ["lyricsOn", "lyrics"], ["showFps", "showFps"], ["showHitWindow", "showHitWindow"], ["videoBg", "videoBackgrounds"], ["showFc", "showFc"], ["showPb", "showPb"], ["breakCountdown", "breakCountdown"]]) {
  const el = $(id);
  el.checked = !!settings[key];
  el.addEventListener("change", () => {
    settings[key] = el.checked; save();
    if (id === "showHitWindow") applyHitWindow();   // shows or hides right away, even mid-song
    const names = { lefty: "Lefty flip", lyricsOn: "Lyrics", showFps: "Show FPS", showHitWindow: null, videoBg: "Video backgrounds" };
    if (names[id] && isPlaying()) toast(`${names[id]} takes effect when you restart the song.`);
  });
}
const fmtOffset = () => { $("offsetOut").textContent = `${settings.offsetMs > 0 ? "+" : ""}${settings.offsetMs} ms`; };
fmtOffset();
for (const b of document.querySelectorAll("[data-step]")) {
  b.addEventListener("click", () => {
    settings.offsetMs = Math.max(-500, Math.min(500, settings.offsetMs + Number(b.dataset.step)));
    fmtOffset(); save();
    if (isPlaying()) toast("The new offset takes effect when you restart the song.");
  });
}

// ---- Customize: note colours, highway length, own background (applied at once)
const hex = (n) => "#" + n.toString(16).padStart(6, "0");
$("colorProfile").replaceChildren(...[...Object.entries(COLOR_PROFILES).map(([id, p]) => [id, p.label]), ["custom", "Your own"]]
  .map(([v, label]) => Object.assign(document.createElement("option"), { value: v, textContent: label })));
$("colorProfile").value = settings.colorProfile;
function renderSwatches() {
  const custom = settings.colorProfile === "custom";
  $("customColorsRow").hidden = !custom;
  const colors = laneColors();
  $("swatches").replaceChildren(...colors.map((c, i) => {
    const input = Object.assign(document.createElement("input"), { type: "color", value: hex(c) });
    input.dataset.nav = ""; input.setAttribute("aria-label", ["Green", "Red", "Yellow", "Blue", "Orange"][i]);
    input.addEventListener("input", () => { settings.customColors[i] = input.value; save(); stage.setLook({ colors: laneColors() }); });
    return input;
  }));
}
$("colorProfile").addEventListener("change", () => {
  // Starting your own colours from the preset that was showing.
  if ($("colorProfile").value === "custom" && settings.colorProfile !== "custom") settings.customColors = laneColors().map(hex);
  settings.colorProfile = $("colorProfile").value; save();
  stage.setLook({ colors: laneColors() });
  renderSwatches();
});
renderSwatches();
// Themes: the menus' own shows as soon as it's picked, the gameplay one in the little picture under it.
function renderThemePreview() {
  const ids = settings.gameTheme === "random" ? Object.keys(THEMES) : [settings.gameTheme];
  $("themePreview").replaceChildren(...ids.map((id) => {
    const d = document.createElement("div"), b = document.createElement("b");
    d.dataset.look = id; b.textContent = THEMES[id]?.label ?? ""; d.append(b, document.createElement("i"));
    return d;
  }));
}
for (const [id, where] of [["menuTheme", "menu"], ["gameTheme", "game"]]) {
  $(id).replaceChildren(...THEME_CHOICES.map(([v, label]) => Object.assign(document.createElement("option"), { value: v, textContent: label })));
  $(id).value = settings[id];
  $(id).addEventListener("change", () => { settings[id] = $(id).value; save(); setTheme(where); renderThemePreview(); });
}
renderThemePreview();
$("highwayLength").value = settings.highwayLength;
$("highwayLength").addEventListener("change", () => {
  settings.highwayLength = $("highwayLength").value; save();
  stage.setLook({ trackLength: HIGHWAY_LENGTHS[settings.highwayLength] || HIGHWAY_LENGTHS.normal });
  stage.lookAhead = stage.baseLookAhead / (settings.noteSpeed || 1.2);
});
async function renderBgNote() {
  const own = await customBackground();
  $("bgClear").hidden = !own;
  $("bgNote").textContent = own ? `Your ${own.video ? "video" : "picture"} shows behind the highway when a song has no background of its own.`
    : "A picture or video behind the highway, for songs without one of their own. Kept on this computer.";
}
$("bgFile").addEventListener("change", async (e) => {
  const f = e.target.files[0];
  e.target.value = "";
  if (!f) return;
  if (f.size > 300 * 1024 * 1024) { toast("That file is over 300 MB. Pick a smaller one.", true); return; }
  try { await setCustomBackground(f); settings.customBackground = true; save(); toast("Background saved."); }
  catch (err) { toast(`Couldn't keep that file: ${err.message}`, true); }
  renderBgNote();
});
$("bgClear").addEventListener("click", async () => { await clearCustomBackground(); settings.customBackground = false; save(); renderBgNote(); toast("Background removed."); });
renderBgNote();

// Calibration: 16 clicks at 120 BPM. The player taps along; the median lateness becomes the offset.
const CAL_CLICKS = 16, CAL_GAP = 0.5;
let calibrating = false, cal = null;
$("calibrate").addEventListener("click", async () => {
  if (calibrating) return;
  const ac = audio.ensure();
  await ac.resume();
  audio.apply();
  const t0 = ac.currentTime + 1.0;
  const clicks = [];
  for (let i = 0; i < CAL_CLICKS; i++) {
    const at = t0 + i * CAL_GAP;
    clicks.push(at);
    const osc = ac.createOscillator(), g = ac.createGain();
    osc.frequency.value = i % 4 === 0 ? 1760 : 1320;
    g.gain.setValueAtTime(0, at);
    g.gain.linearRampToValueAtTime(0.5, at + 0.002);
    g.gain.exponentialRampToValueAtTime(0.001, at + 0.06);
    osc.connect(g).connect(audio.master);
    osc.start(at); osc.stop(at + 0.08);
  }
  $("calBeats").replaceChildren(...clicks.map(() => document.createElement("i")));
  cal = { clicks, taps: [], end: clicks[clicks.length - 1] + 0.6 };
  calibrating = true;
  $("calibrate").disabled = true;
  $("calNote").textContent = "Tap along with each click…";
});
function calTap(perfMs) {
  refreshTimestamp();
  cal.taps.push(heardAt(perfMs));
  const t = heardAt(perfMs);
  let k = 0, best = Infinity;
  cal.clicks.forEach((c, i) => { if (Math.abs(t - c) < best) { best = Math.abs(t - c); k = i; } });
  $("calBeats").children[k]?.classList.add("tap");
}
function calFrame() {
  refreshTimestamp();
  const now = heardAt(performance.now());
  const dots = $("calBeats").children;
  cal.clicks.forEach((c, i) => dots[i]?.classList.toggle("now", now >= c && now < c + 0.15));
  if (now < cal.end) return;
  calibrating = false;
  $("calibrate").disabled = false;
  const diffs = [];
  for (const t of cal.taps) {
    let best = null;
    for (const c of cal.clicks) if (best === null || Math.abs(t - c) < Math.abs(best)) best = t - c;
    if (best !== null && Math.abs(best) < 0.25) diffs.push(best);
  }
  if (diffs.length < 8) { $("calNote").textContent = `Only ${diffs.length} taps were close to a click. Try again and tap on every click.`; return; }
  diffs.sort((a, b) => a - b);
  const median = diffs[Math.floor(diffs.length / 2)];
  settings.offsetMs = Math.round(median * 1000);
  fmtOffset(); save();
  $("calNote").textContent = `You tapped ${Math.abs(settings.offsetMs)} ms ${settings.offsetMs >= 0 ? "late" : "early"} on average, so the offset is now ${settings.offsetMs} ms.`;
}
addEventListener("keydown", (e) => {
  if (!calibrating || e.code === "Escape" || e.code === "Tab") return;
  e.preventDefault(); e.stopImmediatePropagation();
  if (e.repeat) return;
  calTap(e.timeStamp);
}, true);

// Controls
let capture = null;   // { type: "key" | "pad", action, slot, el }
const AXES = [["whammy", "Whammy bar"], ["tilt", "Tilt (star power)"]];
const axisName = (i) => (i === -2 ? "Guitars only" : i == null || i < 0 ? "—" : `Axis ${i}`);
function renderAxes() {
  $("axisRows").replaceChildren(...AXES.map(([id, label]) => {
    const tr = document.createElement("tr");
    const name = document.createElement("td"); name.textContent = label;
    const td = document.createElement("td");
    const b = document.createElement("button");
    b.type = "button"; b.className = "bind"; b.dataset.nav = ""; b.dataset.axis = id;
    b.textContent = axisName(settings.padAxes?.[id]);
    b.addEventListener("click", () => beginCapture({ type: "axis", action: id, el: b }));
    td.append(b); tr.append(name, td);
    return tr;
  }));
}
function renderBinds() {
  renderAxes();
  $("bindRows").replaceChildren(...ACTIONS.map((a) => {
    const tr = document.createElement("tr");
    const name = document.createElement("td"); name.textContent = a.label;
    tr.append(name);
    for (const slot of [0, 1]) {
      const td = document.createElement("td");
      const b = document.createElement("button");
      b.type = "button"; b.className = "bind"; b.dataset.nav = "";
      b.textContent = keyName(settings.keys[a.id]?.[slot]);
      b.addEventListener("click", () => beginCapture({ type: "key", action: a.id, slot, el: b }));
      td.append(b); tr.append(td);
    }
    const td = document.createElement("td");
    const b = document.createElement("button");
    b.type = "button"; b.className = "bind"; b.dataset.nav = "";
    b.textContent = padName(settings.pad[a.id]);
    b.addEventListener("click", () => beginCapture({ type: "pad", action: a.id, el: b }));
    td.append(b); tr.append(td);
    return tr;
  }));
}
function beginCapture(c) {
  if (capture) capture.el.classList.remove("wait");
  capture = c;
  c.el.classList.add("wait");
  c.el.textContent = c.type === "key" ? "Press a key" : c.type === "axis" ? "Move it now" : "Press a button";
  if (c.type === "axis") c.base = new Map(readPads().map((p) => [p.index, [...p.axes]]));
}
function finishCapture(value) {
  const c = capture;
  capture = null;
  if (value !== undefined) {
    if (c.type === "key") {
      for (const a of ACTIONS) settings.keys[a.id] = settings.keys[a.id].map((k) => (k === value && value ? "" : k));
      settings.keys[c.action][c.slot] = value;
    } else if (c.type === "axis") {
      settings.padAxes[c.action] = value;
    } else {
      if (value !== -1) for (const a of ACTIONS) if (settings.pad[a.id] === value) settings.pad[a.id] = -1;
      settings.pad[c.action] = value;
    }
    save();
  }
  renderBinds();
  if (c.type === "axis") { requestAnimationFrame(() => $("axisRows").querySelector(`[data-axis="${c.action}"]`)?.focus()); return; }
  requestAnimationFrame(() => { const rows = $("bindRows").querySelectorAll(".bind"); const i = ACTIONS.findIndex((a) => a.id === c.action) * 3 + (c.type === "key" ? c.slot : 2); rows[i]?.focus(); });
}
addEventListener("keydown", (e) => {
  if (!capture) return;
  e.preventDefault(); e.stopImmediatePropagation();
  if (e.code === "Escape") finishCapture(undefined);
  else if (e.code === "Backspace" || e.code === "Delete") finishCapture(capture.type === "key" ? "" : -1);
  else if (capture.type === "axis") return;   // axes come from the controller
  else if (capture.type === "key") finishCapture(e.code);
}, true);
$("resetControls").addEventListener("click", () => { resetControls(); renderBinds(); toast("Controls reset to the defaults."); });

// ---------------------------------------------------------------- pause + results
function doResume() { if (current === "pause" || current === null) { hideMenus(); resumeSong(); } }
$("resume").addEventListener("click", doResume);
$("restart").addEventListener("click", async () => {
  if (loadingSongs) return;
  await whileLoading({ entry: lastCtx?.entry, sub: lastCtx ? loadSub(lastCtx) : "", step: "Restarting…" }, async () => { try { await restartSong(); hideMenus(); } catch (err) { show("songs"); toast(err.message, true); } });
});
$("quit").addEventListener("click", () => { quitSong(); show("songs"); });

function onPause() {
  const sec = currentSection();
  $("pauseSection").hidden = !sec;
  $("pauseSection").textContent = sec ? `Section: ${sec}` : "";
  show("pause");
}
function countdown(n) { const el = $("countdown"); el.hidden = !n; el.textContent = n || ""; }

// A run's best (and full combo) and its score timeline, kept on this computer for the
// personal best tracker. Returns { prev, isBest }.
function recordResult(result, ctx) {
  const key = bestKey(ctx.entry.id, ctx.instrument, ctx.difficulty, ctx.modifiers);
  const prev = getBest(key);
  const isBest = !prev || result.score > prev.score;
  if (isBest) setBest(key, { score: result.score, stars: result.stars, accuracy: result.accuracy, fc: result.fc || !!prev?.fc });
  if (isBest && result.timeline?.length) saveTimeline(key, result.timeline);
  if (!isBest && result.fc && !prev.fc) setBest(key, { ...prev, fc: true });   // a full combo on a lower score still counts
  return { prev, isBest };
}

function onFinish(result, ctx) {
  show("results");
  const e = ctx.entry;
  $("rTitle").textContent = e.title;
  $("rArtist").textContent = e.artist;
  $("rPart").textContent = [instName(ctx.instrument, ctx.entry), DIFFICULTIES[ctx.difficulty], ...modNames(ctx.modifiers)].join(" · ");
  const stars = $("rStars");
  if (!stars.children.length) stars.replaceChildren(...Array.from({ length: 5 }, () => { const s = document.createElement("span"); s.append(document.createElement("i")); return s; }));
  setStars(stars, result ? result.stars : 0);
  if (!result) { $("rScore").textContent = "0"; $("rStats").replaceChildren(); $("rBadges").replaceChildren(); return; }
  $("rScore").textContent = result.score.toLocaleString();
  const { prev, isBest } = recordResult(result, ctx);
  const badges = [];
  if (isBest && prev) badges.push(["best", "New best"]);
  if (result.fc) badges.push(["fc", "Full combo"]);
  $("rBadges").replaceChildren(...badges.map(([c, t]) => { const s = document.createElement("span"); s.className = `badge ${c}`; s.textContent = t; return s; }));
  const stats = [
    ["Accuracy", `${Math.floor(result.accuracy * 100)}%`],
    ["Notes hit", `${result.hit} / ${result.total}`],
    ["Best streak", result.maxCombo],
    ["Overstrums", result.overstrums],
    ["Star power phrases", result.phrases],
    ["Previous best", prev ? prev.score.toLocaleString() : "—"],
  ];
  $("rStats").replaceChildren(...stats.map(([k, v]) => { const d = document.createElement("div"); const dt = document.createElement("dt"); dt.textContent = k; const dd = document.createElement("dd"); dd.textContent = v; d.append(dt, dd); return d; }));
}
// Back to the song list from the results: the list is drawn again, so the new best and percentage show
// (and a sort by score puts the song in its new place, still selected).
function resultsToSongs() {
  show("songs");
  if (view.length) applyFilter();
  $("songList").focus({ preventScroll: true });
}
$("rContinue").addEventListener("click", resultsToSongs);
$("rRetry").addEventListener("click", async () => {
  if (!lastCtx || loadingSongs) return;
  await whileLoading({ entry: lastCtx.entry, sub: loadSub(lastCtx), step: "Loading audio…" }, async (step) => { lastCtx.onStep = step; try { await startSong(lastCtx); hideMenus(); } catch (err) { show("songs"); toast(err.message, true); } });
});

// ---------------------------------------------------------------- boot
export function initUI(g, s) {
  G = g; stage = s;
  // Graphics: Auto/High/Low (anti-aliasing changes take effect the next time the game opens).
  $("graphics").value = settings.graphics;
  $("touchControls").value = settings.touchControls || "auto";
  $("touchControls").addEventListener("change", () => { settings.touchControls = $("touchControls").value; save(); });
  $("gpuNote").textContent = `${stage.software ? "No hardware acceleration: " : ""}${stage.gpuName.replace(/^ANGLE \((.*)\)$/, "$1").slice(0, 70)}`;
  $("graphics").addEventListener("change", () => {
    settings.graphics = $("graphics").value; save();
    toast("Graphics changes take full effect the next time the game opens.");
  });
  show("main");
  initLibrary();
  initCloud();
  requestAnimationFrame(menuLoop);
  return { onPause, onFinish, countdown };
}
export function loadingText(text, isError = false) {
  $("loadText").textContent = text;
  $("loadText").classList.toggle("err", isError);
}
