// Themes (Settings → Customize): one for the menus and one for gameplay, picked separately.
//  - themes.css holds each theme's colours, scenes/ its backdrops (drawn by tools/make-scenes.py)
//  - `track` here is the highway: base colour, small and side patterns, lane lines, and the rails near and far
// "classic" is the game's original look: no attribute is set, so themes.css stays out of the way.
import { settings, save } from "./settings.js";

export const THEMES = {
  classic: { label: "Classic", track: null },
  sunset: { label: "Sunset", track: { base: [.075, .025, .11], edge: [.62, .2, .42], rail: [1, .36, .5], rail2: [1, .72, .36] } },
  night: { label: "Neon Night", track: { base: [.016, .01, .055], edge: [.42, .12, .7], rail: [1, .2, .6], rail2: [.18, .94, .9] } },
  beach: { label: "Beach Day", track: { base: [.012, .11, .15], edge: [.2, .62, .64], rail: [1, .48, .42], rail2: [1, .85, .68] } },
};
export const THEME_CHOICES = [["random", "Random"], ...Object.entries(THEMES).map(([id, t]) => [id, t.label])];

const SETTING = { menu: "menuTheme", game: "gameTheme" };
const showing = { menu: "classic", game: "classic" };   // what "random" came to, or the theme picked
let stage = null, screen = null;

function apply(where) {
  const id = showing[where];
  if (id === "classic") delete screen.dataset[where]; else screen.dataset[where] = id;
  if (where === "game") stage.setLook({ track: THEMES[id].track });
}
// Puts the chosen theme on. Random draws a new one, never the one it gave last time (that is kept, so closing the game counts too).
export function setTheme(where) {
  const want = settings[SETTING[where]];
  if (want === "random") {
    const last = settings.lastRandom?.[where];
    const from = Object.keys(THEMES).filter((id) => id !== last);
    showing[where] = from[Math.floor(Math.random() * from.length)];
    settings.lastRandom = { ...settings.lastRandom, [where]: showing[where] };
    save();
  } else showing[where] = THEMES[want] ? want : "classic";
  apply(where);
}
// A new song: another gameplay theme if it's on Random. (Restarting a song keeps the one it has.)
export function themeForNewSong() { if (settings.gameTheme === "random") setTheme("game"); }

export function initThemes(s) {
  stage = s; screen = document.getElementById("screen");
  setTheme("menu"); setTheme("game");
  // On the phone, closing the app only hides it for a while: the next opening gets a new random menu theme too.
  document.addEventListener("visibilitychange", () => { if (document.hidden && settings.menuTheme === "random") setTheme("menu"); });
}
