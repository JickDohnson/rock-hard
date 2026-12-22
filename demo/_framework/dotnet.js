// A stand-in for the real engine, so the app can be tried before the game is built: one made-up song, plain
// note art, simple judging (right frets held, then strum). It can't play real charts.
const BPM = 100, BEAT = 60 / BPM, LENGTH = 62;
const PATTERN = [1, 2, 4, 2, 8, 4, 16, 8, 3, 6, 12, 24, 1, 4, 2, 8];
const HZ = { 1: 220, 2: 261.6, 4: 293.7, 8: 329.6, 16: 392 };
const song = [];                                      // [time, end, mask] of every note on Expert
for (let i = 0, t = 3; t < LENGTH - 3; i++) {
  const hold = i % 16 === 15;
  song.push([t, hold ? t + BEAT * 1.5 : t, PATTERN[(i + (i >> 4) * 3) % 16]]);
  t += hold ? BEAT * 2 : i % 4 === 3 ? BEAT : BEAT / 2;
}
const every = { 4: 1, 3: 2, 2: 3, 1: 4 };             // easier difficulties leave notes out

// The song's sound, with every note on its exact time, so timing can be judged by ear.
function wav() {
  const rate = 22050, n = rate * LENGTH, out = new Int16Array(n), mix = new Float32Array(n);
  const add = (at, secs, f) => { const a = Math.floor(at * rate); for (let k = 0; k < secs * rate && a + k < n; k++) mix[a + k] += f(k / rate); };
  for (let t = BEAT; t < LENGTH - 2; t += BEAT) add(t, 0.12, (s) => Math.sin(2 * Math.PI * (55 + 90 * Math.exp(-s * 40)) * s) * Math.exp(-s * 28) * 0.6);
  for (const [t, end, mask] of song) for (const bit of [1, 2, 4, 8, 16]) if (mask & bit)
    add(t, Math.max(0.35, end - t), (s) => (Math.sin(2 * Math.PI * HZ[bit] * s) + 0.4 * Math.sin(4 * Math.PI * HZ[bit] * s)) * Math.exp(-s * (end > t ? 1.2 : 7)) * 0.22);
  for (let k = 0; k < n; k++) out[k] = Math.max(-1, Math.min(1, mix[k])) * 32000;
  const head = new DataView(new ArrayBuffer(44)), text = (at, s) => [...s].forEach((c, k) => head.setUint8(at + k, c.charCodeAt(0)));
  text(0, "RIFF"); head.setUint32(4, 36 + n * 2, true); text(8, "WAVEfmt "); head.setUint32(16, 16, true); head.setUint16(20, 1, true); head.setUint16(22, 1, true);
  head.setUint32(24, rate, true); head.setUint32(28, rate * 2, true); head.setUint16(32, 2, true); head.setUint16(34, 16, true); text(36, "data"); head.setUint32(40, n * 2, true);
  return new File([head, out], "song.wav", { type: "audio/wav" });
}

let notes = [], state = [], next = 0, held = 0, combo = 0, score = 0, hits = 0, over = 0, sustain = null, events = [];
const MISS = 0.1;
const mult = () => Math.min(4, 1 + Math.floor(combo / 10));
function letGo(t) { if (!sustain) return; events.push(8, sustain.i * 2 + (t >= sustain.end - 0.02 ? 1 : 0)); sustain = null; }
const Game = {
  Load(bytes) {
    if (new TextDecoder().decode(bytes.slice(0, 9)) !== "TEST SONG") return JSON.stringify({ ok: false, error: "this is the test version: it only plays the test song" });
    return JSON.stringify({ ok: true, tracks: [{ instrument: 0, difficulties: [4, 3, 2, 1] }], length: LENGTH });
  },
  Start(_part, difficulty) {
    notes = song.filter((_, i) => i % (every[difficulty] || 1) === 0);
    state = notes.map(() => 0); next = held = combo = score = hits = over = 0; sustain = null; events = [];
    globalThis.onDemo?.("song started");
    return notes.length;
  },
  Notes: () => notes.flatMap(([t, end, mask]) => [t, end, mask, 0, 0, end > t ? 1 : 0]),
  Beats: () => Array.from({ length: Math.floor(LENGTH / BEAT) }, (_, i) => [i * BEAT, i % 4 ? 1 : 0]).flat(),
  Codas: () => [0, ...notes.map(() => 0)], Breaks: () => [], CodaBonus: () => 0, StarFlags: () => notes.map(() => 0),
  Sections: () => JSON.stringify([{ t: 3, n: "First half" }, { t: LENGTH / 2, n: "Second half" }]), Lyrics: () => "[]", HitWindow: () => [-MISS, MISS],
  Input(t, action, down) {
    globalThis.onDemo?.(`input ${action} ${down}`);
    if (action <= 4) { held = down ? held | (1 << action) : held & ~(1 << action); if (sustain && (held & sustain.mask) !== sustain.mask) letGo(t); return; }
    if ((action !== 6 && action !== 7) || !down) return;
    const i = notes.findIndex((n, k) => k >= next && !state[k] && Math.abs(n[0] - t) <= MISS && n[2] === held);
    if (i < 0) { over++; combo = 0; events.push(3, 0); return; }
    letGo(t);
    state[i] = 1; hits++; combo++; score += 50 * mult(); events.push(1, i);
    if (notes[i][1] > notes[i][0]) { sustain = { i, end: notes[i][1], mask: notes[i][2] }; events.push(7, i); }
  },
  Update(t) {
    while (next < notes.length && notes[next][0] < t - MISS) { if (!state[next]) { state[next] = 2; if (combo) events.push(9, 0); combo = 0; events.push(2, next); } next++; }
    if (sustain && t >= sustain.end) letGo(t);
    const out = [score, combo, mult(), hits, notes.length, 0, 0, Math.min(5, score / (notes.length * 200) * 5.5), over, ...events];
    events = [];
    return out;
  },
};
export const dotnet = {
  async create() {
    setTimeout(async () => {
      const ui = await import("../ui.js");
      const { scanFileList } = await import("../library.js");
      const ini = "[song]\nname = Test song\nartist = Phone test\ncharter = Built in\ndiff_guitar = 2\nsong_length = 62000\npreview_start_time = 3000\n";
      const files = [new File(["TEST SONG"], "notes.chart"), new File([ini], "song.ini"), wav()];
      for (const f of files) f.relPath = `Test song/${f.name}`;
      ui.addSongs(await scanFileList(files));
      globalThis.onDemo?.("ready");
    }, 200);
    return { getAssemblyExports: async () => ({ RhythmBridge: { Game } }) };
  },
};
