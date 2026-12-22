// Songs from outside the player's own files, and what is remembered about songs:
//  - chorus: search and download charts from Chorus (Chorus Encore, the chart search engine Bridge uses).
//  - festival: the Fortnite Festival pad charts (Rock Band .con packages on GitHub, FEStoRB/FNFestivalPadtoRB),
//    listed in festival.json.
//  - setlist: the main setlist, a list of Chorus charts packed with the game (setlist.json).
//  - store: downloaded .sng and .con files, kept on this computer (Origin Private File System).
//  - prefs, saved: favourites, play counts and the player's song list, kept on this computer.
const CHORUS_API = "https://api.enchor.us";
const CHORUS_FILES = "https://files.enchor.us";
const FEST_FILES = "https://raw.githubusercontent.com/FEStoRB/FNFestivalPadtoRB/main";

// ---------------------------------------------------------------- Chorus
const num = (v, d = -1) => (Number.isFinite(Number(v)) && v !== null && v !== "" ? Number(v) : d);

// A Chorus search result → the details the game keeps for a downloadable song.
export function fromChorus(c) {
  return {
    md5: c.md5, novideo: Boolean(c.hasVideoBackground), size: 0, source: "chorus",
    title: c.name || "Unknown song", artist: c.artist || "Unknown artist", charter: c.charter || "",
    album: c.album || "", year: String(c.year || ""), genre: c.genre || "",
    lengthMs: num(c.song_length, 0), previewMs: num(c.preview_start_time), albumArtMd5: c.albumArtMd5 || "",
    diffs: { guitar: num(c.diff_guitar), bass: num(c.diff_bass), rhythm: num(c.diff_rhythm), coop: num(c.diff_guitar_coop) },
  };
}

// Searches Chorus for charts with a guitar or bass part. Returns { songs, found }.
export async function searchChorus(text, page = 1, signal) {
  const res = await fetch(`${CHORUS_API}/search`, {
    method: "POST", signal,
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ search: text || "*", per_page: 50, page, instrument: null, difficulty: null, drumType: null, drumsReviewed: false, sort: null, source: "bridge" }),
  });
  if (!res.ok) throw new Error(`Chorus search failed (${res.status})`);
  const data = await res.json();
  const songs = (data.data || []).filter((c) => /^[a-f0-9]{32}$/.test(c.md5)).map(fromChorus)
    .filter((s) => s.diffs.guitar >= 0 || s.diffs.bass >= 0 || s.diffs.rhythm >= 0 || s.diffs.coop >= 0);
  return { songs, found: data.found || 0 };
}

// Advanced search (Bridge's form, cut down to what a five-fret guitar game uses). `q` holds only the
// fields the player set; everything else goes as "any". Parts default to the ones Rock Hard plays.
export const GUITAR_PARTS = "guitar,guitarcoop,rhythm,bass";
export async function advancedChorus(q, page = 1, signal) {
  const text = (k) => ({ value: q[k]?.value || "", exact: !!q[k]?.exact, exclude: !!q[k]?.exclude });
  const num = (k) => (Number.isFinite(q[k]) ? q[k] : null);
  const bool = (k) => (typeof q[k] === "boolean" ? q[k] : null);
  const body = {
    per_page: 50, page, source: "bridge",
    instrument: q.instrument || GUITAR_PARTS, difficulty: q.difficulty || null, drumType: null, drumsReviewed: false,
    sort: q.sort ? { type: q.sort, direction: q.sort === "modifiedTime" || q.sort === "length" ? "desc" : "asc" } : null,
    name: text("name"), artist: text("artist"), album: text("album"), genre: text("genre"), year: text("year"), charter: text("charter"),
    minLength: num("minLength"), maxLength: num("maxLength"), minIntensity: num("minIntensity"), maxIntensity: num("maxIntensity"),
    minAverageNPS: num("minAverageNPS"), maxAverageNPS: num("maxAverageNPS"), minMaxNPS: num("minMaxNPS"), maxMaxNPS: num("maxMaxNPS"),
    modifiedAfter: "", hash: "",
    hasSoloSections: bool("hasSoloSections"), hasForcedNotes: bool("hasForcedNotes"), hasOpenNotes: bool("hasOpenNotes"),
    hasTapNotes: bool("hasTapNotes"), hasLyrics: bool("hasLyrics"), hasVocals: null, hasRollLanes: null, has2xKick: null,
    hasIssues: bool("hasIssues"), hasVideoBackground: bool("hasVideoBackground"), modchart: bool("modchart"),
  };
  const res = await fetch(`${CHORUS_API}/search/advanced`, {
    method: "POST", signal, headers: { "Content-Type": "application/json" }, body: JSON.stringify(body),
  });
  if (!res.ok) throw new Error(res.status === 400 ? "Chorus didn't accept those filters" : `Chorus search failed (${res.status})`);
  const data = await res.json();
  const songs = (data.data || []).filter((c) => /^[a-f0-9]{32}$/.test(c.md5)).map(fromChorus)
    .filter((s) => s.diffs.guitar >= 0 || s.diffs.bass >= 0 || s.diffs.rhythm >= 0 || s.diffs.coop >= 0);
  return { songs, found: data.found || 0 };
}

export const artUrl = (albumArtMd5) => (/^[a-f0-9]{32}$/.test(albumArtMd5 || "") ? `${CHORUS_FILES}/${albumArtMd5}.jpg` : null);

// ---------------------------------------------------------------- Festival (pad charts on GitHub)
let festIndex = null;
export const festival = {
  // [song details] from festival.json, loaded once.
  async songs() {
    festIndex ??= (async () => {
      const r = await fetch(new URL("festival.json", import.meta.url));
      if (!r.ok) throw new Error(`the Festival list didn't load (${r.status})`);
      const j = await r.json();
      return { dir: j.dir, list: j.songs.map((m) => ({ ...m, source: "fest", novideo: true, albumArtMd5: "" })) };
    })().catch((e) => { festIndex = null; throw e; });
    return (await festIndex).list;
  },
  async find(md5) { return (await festival.songs()).find((m) => m.md5 === md5) || null; },
  async url(md5) {
    const m = await festival.find(md5);
    if (!m) throw new Error("this Festival song isn't in the list any more");
    return `${FEST_FILES}/${encodeURIComponent((await festIndex).dir)}/${encodeURIComponent(m.path)}`;
  },
};

// ---------------------------------------------------------------- main setlist
export async function mainSetlist() {
  const r = await fetch(new URL("setlist.json", import.meta.url));
  if (!r.ok) throw new Error(`the list didn't load (${r.status})`);
  return (await r.json()).songs;
}

// Downloads one song: a chart's .sng from Chorus (charts with a video come without it when possible;
// with `video`, the full chart), or a Festival song's .con from GitHub.
export async function downloadChorus(song, onProgress, signal, video = false) {
  let res;
  if (song.source === "fest") {
    res = await fetch(await festival.url(song.md5), { signal });
    if (!res.ok) throw new Error(`GitHub didn't send this song (${res.status})`);
  } else {
    const names = song.novideo && !video ? [`${song.md5}_novideo.sng`, `${song.md5}.sng`] : [`${song.md5}.sng`];
    for (const name of names) {
      res = await fetch(`${CHORUS_FILES}/${name}`, { signal });
      if (res.ok) break;
    }
    if (!res.ok) throw new Error(`Chorus doesn't have this chart any more (${res.status})`);
  }
  const total = Number(res.headers.get("content-length")) || song.size || 0;
  const reader = res.body.getReader();
  const parts = [];
  let got = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    parts.push(value);
    got += value.length;
    onProgress?.(total ? got / total : 0, got, total);
  }
  return new Blob(parts, { type: "application/octet-stream" });
}

// ---------------------------------------------------------------- browser storage (OPFS)
const memory = new Map();       // fallback when the browser has no file storage
let dirPromise = null;
function songsDir() {
  dirPromise ??= (async () => {
    try {
      const root = await navigator.storage.getDirectory();
      return await root.getDirectoryHandle("songs", { create: true });
    } catch { return null; }
  })();
  return dirPromise;
}
export const store = {
  async available() { return Boolean(await songsDir()); },
  // [{ md5, file }]
  async list() {
    const dir = await songsDir();
    if (!dir) return [...memory].map(([md5, file]) => ({ md5, file }));
    const out = [];
    for await (const [name, h] of dir.entries()) {
      const m = /^([a-f0-9]{32})\.(sng|con)$/.exec(name);
      if (m && h.kind === "file") { try { out.push({ md5: m[1], file: await h.getFile() }); } catch { /* unreadable */ } }
    }
    return out;
  },
  // ext: "sng", or "con" for a Festival package (the name tells the library how to read it).
  async save(md5, blob, ext = "sng") {
    const dir = await songsDir();
    if (dir) {
      try {
        const h = await dir.getFileHandle(`${md5}.${ext}`, { create: true });
        const w = await h.createWritable();
        await w.write(blob);
        await w.close();
        navigator.storage.persist?.().catch(() => {});
        return await h.getFile();
      } catch { /* no writable files here (older Safari): keep it for this visit only */ }
    }
    const file = new File([blob], `${md5}.${ext}`);
    memory.set(md5, file);
    return file;
  },
  async remove(md5) {
    memory.delete(md5);
    const dir = await songsDir();
    if (dir) for (const ext of ["sng", "con"]) { try { await dir.removeEntry(`${md5}.${ext}`); } catch { /* not this one */ } }
  },
  async usage() {
    try { const e = await navigator.storage.estimate(); return e; } catch { return null; }
  },
};

// ---------------------------------------------------------------- favourites and play counts
const PREFS = "rhythm.prefs";
function readPrefs() {
  try { const d = JSON.parse(localStorage.getItem(PREFS) || "{}") || {}; return { favorites: d.favorites || {}, plays: d.plays || {} }; }
  catch { return { favorites: {}, plays: {} }; }
}
export const prefs = {
  ...readPrefs(),
  isFavorite(id) { return !!this.favorites[id]?.on; },
  playsOf(id) { return this.plays[id] || null; },
  toggleFavorite(id) {
    this.favorites[id] = { on: !this.isFavorite(id), at: Date.now() };
    this.changed();
    return this.favorites[id].on;
  },
  played(id) {
    const p = this.plays[id] || { n: 0, last: 0 };
    this.plays[id] = { n: p.n + 1, last: Date.now() };
    this.changed();
  },
  write() { try { localStorage.setItem(PREFS, JSON.stringify({ favorites: this.favorites, plays: this.plays })); } catch { /* storage blocked */ } },
  changed() { this.write(); },
};

// ---------------------------------------------------------------- the saved song list
const KEY = "rhythm.saved";
function readLocal() { try { return JSON.parse(localStorage.getItem(KEY) || "[]") || []; } catch { return []; } }
export const saved = {
  songs: readLocal(),
  has(md5) { return this.songs.some((s) => s.md5 === md5); },
  get(md5) { return this.songs.find((s) => s.md5 === md5) || null; },
  add(song) {
    if (this.has(song.md5)) return;
    this.songs.push({ ...song, addedAt: Date.now() });
    this.changed();
  },
  remove(md5) {
    const n = this.songs.length;
    this.songs = this.songs.filter((s) => s.md5 !== md5);
    if (this.songs.length !== n) this.changed();
  },
  writeLocal() { try { localStorage.setItem(KEY, JSON.stringify(this.songs)); } catch { /* storage blocked */ } },
  changed() { this.writeLocal(); },
};
