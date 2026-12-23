// The game on the phone's glass. This page covers GTA and is see-through, and the game in it is bent to where the
// mod finds the glass in GTA's picture. It is found once a GTA frame, a little late, so in between and ahead of
// time it goes on the way it was moving. The mod lays a colour with a black rim on the glass itself, the game
// ends within that rim, and a small misfit is black on black. The in-game console's screen is done the same way.
// The page's size, and in its pixels where on the glass the colour begins and the game ends: from the mod, by main.js.
const [W, H, RIM, EDGE] = location.hash.slice(1).split(",").map(Number);
const KEEP = 1500;                                          // ms: how long to go on without news
const game = document.getElementById("game");
game.style.width = `${W}px`; game.style.height = `${H}px`;
const u = (t, size) => (t - EDGE) * size / (size - 2 * EDGE);  // from the glass to the game's own pixels
const X0 = u(RIM, W), X1 = u(W - RIM, W), Y0 = u(RIM, H), Y1 = u(H - RIM, H);

let ahead = 10;                                            // ms until a picture is on the screen, the "Phone tracking" setting
let at = -Infinity, frameW = 1, frameH = 1, where = null, speed = null, drawn = null, last = 0, shown = false;
let clock = Infinity;                                      // the mod's clock to this page's: the quickest message is the truest
// GTA draws at an even pace, but its frames are read back a little sooner or later each time. Taken as they come, a
// phone in motion would seem to speed up and slow down. So: the pace, and where in it this frame belongs.
let pace = 0, beat = 0, heard = 0;
function steady(ms) {
  const gap = ms - heard;
  heard = ms;
  if (!pace || gap > 200) { pace = gap > 5 && gap < 120 ? gap : 0; return beat = ms; }
  const frames = Math.max(1, Math.round((ms - beat) / pace)), off = ms - (beat + frames * pace);
  if (Math.abs(off) > pace * 0.6) return beat = ms;
  pace += 0.04 * off / frames;
  return beat += frames * pace + 0.12 * off;
}

let gta = null, size = "";                                 // where GTA's window is on this monitor; its frame's size
globalThis.onGlass = ({ gta: news, gone, q, w, h, ms, lead }) => {
  if (gone) { at = -Infinity; return; }                    // the phone was put away
  if (news) { gta = news; drawn = null; return; }
  clock = Math.min(clock, performance.now() - ms);
  if (lead !== undefined) ahead = lead;
  if (size !== `${w} ${h}`) { size = `${w} ${h}`; frameW = w; frameH = h; where = null; }
  const now = steady(ms) + clock, to = q, dt = now - at;
  if (dt <= 0) return;                                      // older than what is known
  if (!where || dt > KEEP) { where = to; speed = to.map(() => 0); if (dt > KEEP) drawn = null; }
  else {
    // The finder is off by a quarter pixel now and then. A phone that hardly moves is held still through that, one
    // that moves is believed at once.
    const off = to.map((v, i) => v - where[i] - speed[i] * dt), sure = Math.min(1, Math.max(...off.map(Math.abs)) / 1.8) ** 2;
    for (let i = 0; i < 8; i++) {
      where[i] += speed[i] * dt + (0.2 + 0.75 * sure) * off[i];
      speed[i] += (0.12 + 0.43 * sure) * off[i] / dt;
    }
  }
  at = now;
};

// The projective map that takes the game's four inner corners to four places on the screen.
function bend([ax, ay, bx, by, cx, cy, dx, dy]) {           // top left, top right, bottom right, bottom left
  const px = bx - cx, qx = dx - cx, sx = ax - bx + cx - dx, py = by - cy, qy = dy - cy, sy = ay - by + cy - dy;
  const det = px * qy - qx * py, g = (sx * qy - qx * sy) / det, h = (px * sy - sx * py) / det;
  // From the unit square, then from the game's pixels to that square.
  const a = bx - ax + g * bx, b = dx - ax + h * dx, d = by - ay + g * by, e = dy - ay + h * dy;
  const kx = 1 / (X1 - X0), ky = 1 / (Y1 - Y0);
  const row = (m, n, o) => [m * kx, n * ky, o - m * kx * X0 - n * ky * Y0];
  const [m0, m1, m2] = row(a, b, ax), [m3, m4, m5] = row(d, e, ay), [m6, m7, m8] = row(g, h, 1);
  return [m0, m3, 0, m6, m1, m4, 0, m7, 0, 0, 1, 0, m2, m5, 0, m8].map((v) => +(v / m8).toFixed(9));
}

function frame(now) {
  requestAnimationFrame(frame);
  const live = where && performance.now() - at < KEEP;
  // Unseen, not hidden: a hidden page stands still, and its song runs away from it.
  if (live !== shown) { shown = live; game.style.transition = live ? "opacity .15s" : "none"; game.style.opacity = live ? 1 : 0; }
  if (!live) return;
  const on = Math.min(70, Math.max(0, performance.now() - at + ahead)), dt = Math.min(50, now - last);
  last = now;
  // From GTA's frame to its window, wherever that is: the frame fits in it, in the middle, with bars if the shape differs.
  const [gx, gy, gw, gh] = gta || [0, 0, innerWidth, innerHeight], s = Math.min(gw / frameW, gh / frameH), ox = gx + (gw - frameW * s) / 2, oy = gy + (gh - frameH * s) / 2;
  const to = where.map((v, i) => (v + speed[i] * on) * s + (i % 2 ? oy : ox));
  if (!drawn) drawn = to;
  else {
    // Glides between one GTA frame's news and the next. Quicker the further it is off, as in a car.
    const off = Math.max(...to.map((v, i) => Math.abs(v - drawn[i])));
    if (off < 0.03) return;
    const k = 1 - Math.exp(-dt / Math.max(3, 5 - off));
    drawn = drawn.map((v, i) => v + (to[i] - v) * k);
  }
  game.style.transform = `matrix3d(${bend(drawn).join(",")})`;
}
requestAnimationFrame(frame);
// The keys the mod sends go to whatever has the focus: always the game.
game.addEventListener("dom-ready", () => game.focus());
addEventListener("focus", () => game.focus());
game.focus();
