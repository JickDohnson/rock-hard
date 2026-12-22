// The player's song library. Songs come from a folder (picked, dropped, or remembered between visits
// where the browser allows it) or from .sng files. Nothing is uploaded: files are read in the browser.
//
// A song entry: { id, title, artist, album, year, genre, charter, lengthMs, previewMs, diffs, ini,
//                 folder: Map(lowercase name → File | FileSystemFileHandle) | null, sng: File | null, path }
// `sng` is the downloaded package: a .sng, or a Rock Band .con (the Festival tab's songs, see rockband.js).
import { readSngBlob, readSngMeta, parseIni } from "./sng.js";
import { isConFile, readConSong, readConMeta } from "./rockband.js";

export const AUDIO_EXT = /\.(ogg|opus|mp3|wav|flac|m4a)$/i;
// Background video and image, Clone Hero style (video.mp4 / video.webm, background.jpg ...).
export const VIDEO_BG = /^(video|bg|background)\.(webm|mp4|m4v|mov|ogv)$/i;
export const IMAGE_BG = /^(background|bg)\.(jpe?g|png|webp)$/i;

// Clone Hero / YARG song.ini text can carry rich-text tags (<color=#f00>, <b>); show plain text.
const plain = (s) => (s == null ? "" : String(s).replace(/<[^>]*>/g, "").trim());
const num = (v, d = -1) => { const n = Number(v); return Number.isFinite(n) ? n : d; };

function entryFromIni(ini, fallbackName, path) {
  const title = plain(ini.name) || fallbackName;
  const artist = plain(ini.artist) || "Unknown artist";
  const charter = plain(ini.charter || ini.frets);
  return {
    id: `${artist}|${title}|${charter}`.toLowerCase(),
    title, artist, charter,
    album: plain(ini.album), year: plain(ini.year).replace(/^,\s*/, ""), genre: plain(ini.genre),
    lengthMs: num(ini.song_length, 0), previewMs: num(ini.preview_start_time, -1),
    diffs: { guitar: num(ini.diff_guitar), bass: num(ini.diff_bass), rhythm: num(ini.diff_rhythm), coop: num(ini.diff_guitar_coop), keys: num(ini.diff_keys) },
    ini, path,
  };
}

// A song from Chorus or the main setlist. `file` is the downloaded .sng, or null while it's only in the
// player's list (it then needs downloading before it can be played).
export function cloudEntry(meta, file = null) {
  const title = plain(meta.title) || "Unknown song", artist = plain(meta.artist) || "Unknown artist", charter = plain(meta.charter);
  return {
    id: `${artist}|${title}|${charter}`.toLowerCase(), title, artist, charter,
    album: plain(meta.album), year: plain(meta.year), genre: plain(meta.genre),
    lengthMs: meta.lengthMs || 0, previewMs: meta.previewMs ?? -1,
    diffs: { guitar: -1, bass: -1, rhythm: -1, coop: -1, keys: -1, ...(meta.diffs || {}) },
    ini: {}, path: `${meta.source || "chorus"}/${meta.md5}`, folder: null, sng: file,
    cloud: { md5: meta.md5, novideo: !!meta.novideo, size: meta.size || 0, source: meta.source || "chorus", albumArtMd5: meta.albumArtMd5 || "" },
  };
}

// A downloaded .sng we have no saved details for: read them from the file.
export async function storedEntry(file, md5) {
  if (isConFile(file)) {   // a Festival package (its details are normally in the saved list instead)
    const ini = await readConMeta(file);
    const e = entryFromIni({ ...ini, name: ini.name.replace(/\s*\(pad version\)\s*$/i, ""), charter: FEST_CHARTER, diff_rhythm: ini.diff_drums }, "Downloaded song", `fest/${md5}`);
    e.folder = null; e.sng = file;
    e.cloud = { md5, novideo: true, size: file.size, source: "fest", albumArtMd5: "" };
    return e;
  }
  const ini = await readSngMeta(file);
  const e = entryFromIni(ini, "Downloaded song", `chorus/${md5}`);
  e.folder = null; e.sng = file;
  e.cloud = { md5, novideo: false, size: file.size, source: "chorus", albumArtMd5: "" };
  return e;
}

async function fileOf(ref) { return ref instanceof File ? ref : ref.getFile(); }

// Groups a flat list of { path, ref } (ref: File or FileSystemFileHandle) into songs.
async function songsFrom(items, onProgress) {
  const dirs = new Map();
  const sngs = [];
  for (const it of items) {
    const parts = it.path.split("/");
    const name = parts.pop().toLowerCase();
    if (name.endsWith(".sng")) { sngs.push(it); continue; }
    const dir = parts.join("/");
    if (!dirs.has(dir)) dirs.set(dir, new Map());
    dirs.get(dir).set(name, it.ref);
  }
  const out = [];
  let done = 0;
  const report = () => { if (++done % 25 === 0) onProgress?.(out.length); };
  const jobs = [];
  for (const [dir, files] of dirs) {
    if (!files.has("notes.chart") && !files.has("notes.mid")) continue;
    jobs.push(async () => {
      let ini = {};
      try { if (files.has("song.ini")) ini = parseIni(await (await fileOf(files.get("song.ini"))).text()); } catch { /* unreadable ini */ }
      const e = entryFromIni(ini, dir.split("/").pop() || "Song", dir);
      e.folder = files; e.sng = null;
      out.push(e); report();
    });
  }
  for (const it of sngs) {
    jobs.push(async () => {
      try {
        const file = await fileOf(it.ref);
        const e = entryFromIni(await readSngMeta(file), file.name.replace(/\.sng$/i, ""), it.path);
        e.folder = null; e.sng = file;
        out.push(e); report();
      } catch { /* not a readable .sng */ }
    });
  }
  // A few at a time, so a big library doesn't open thousands of files at once.
  let next = 0;
  await Promise.all(Array.from({ length: 24 }, async () => { while (next < jobs.length) await jobs[next++](); }));
  return out;
}

// From an <input type=file webkitdirectory> or a multi-file pick.
export function scanFileList(fileList, onProgress) {
  const items = [...fileList].map((f) => ({ path: f.webkitRelativePath || f.relPath || f.name, ref: f }));
  return songsFrom(items, onProgress);
}

// From a drag-and-drop DataTransfer (files and whole folders).
export async function scanDrop(dataTransfer, onProgress) {
  const items = [];
  const walk = (entry, path) => new Promise((resolve) => {
    if (entry.isFile) entry.file((f) => { items.push({ path: path + f.name, ref: f }); resolve(); }, resolve);
    else if (entry.isDirectory) {
      const reader = entry.createReader();
      const all = [];
      const more = () => reader.readEntries(async (batch) => {
        if (!batch.length) { for (const c of all) await walk(c, path + entry.name + "/"); resolve(); return; }
        all.push(...batch); more();
      }, resolve);
      more();
    } else resolve();
  });
  const entries = [...dataTransfer.items].map((i) => i.webkitGetAsEntry?.()).filter(Boolean);
  for (const e of entries) await walk(e, "");
  return songsFrom(items, onProgress);
}

// ---- remembered folder (File System Access API: Chrome, Edge; not Firefox or Safari) ----
export const canRemember = typeof window.showDirectoryPicker === "function";

function db() {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open("rhythm", 1);
    req.onupgradeneeded = () => req.result.createObjectStore("handles");
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}
async function idb(mode, fn) {
  const d = await db();
  return new Promise((resolve, reject) => {
    const tx = d.transaction("handles", mode);
    const req = fn(tx.objectStore("handles"));
    tx.oncomplete = () => resolve(req?.result);
    tx.onerror = () => reject(tx.error);
  });
}
export async function savedFolder() {
  try { return (await idb("readonly", (s) => s.get("library"))) || null; } catch { return null; }
}
export async function forgetFolder() {
  try { await idb("readwrite", (s) => s.delete("library")); } catch { /* ignore */ }
}

// Asks for a folder and remembers it. Returns the handle, or null if cancelled.
export async function pickFolder() {
  try {
    const handle = await window.showDirectoryPicker({ id: "rhythm-songs", mode: "read" });
    try { await idb("readwrite", (s) => s.put(handle, "library")); } catch { /* not remembered; still usable */ }
    return handle;
  } catch { return null; }
}

// "granted", "prompt" or "denied". requestAccess must run from a click.
export async function folderAccess(handle, request = false) {
  const opts = { mode: "read" };
  try { return request ? await handle.requestPermission(opts) : await handle.queryPermission(opts); } catch { return "denied"; }
}

export async function scanHandle(handle, onProgress) {
  const items = [];
  let seen = 0;
  async function walk(dir, path) {
    for await (const [name, h] of dir.entries()) {
      if (h.kind === "directory") await walk(h, path + name + "/");
      else {
        const lower = name.toLowerCase();
        // Only what a song needs, to keep the scan light.
        if (lower === "notes.chart" || lower === "notes.mid" || lower === "song.ini" || lower.endsWith(".sng")
          || AUDIO_EXT.test(lower) || /^album\.(png|jpe?g)$/.test(lower) || VIDEO_BG.test(lower) || IMAGE_BG.test(lower)) items.push({ path: path + name, ref: h });
        if (++seen % 500 === 0) onProgress?.(-1);
      }
    }
  }
  await walk(handle, handle.name + "/");
  return songsFrom(items, onProgress);
}

// ---- opening a song ----
// Returns { files: Map(name → File | Uint8Array), ini } with everything the game needs. A .sng's video
// (often most of the file) is only unpacked with `video`; folders hand out files lazily anyway.
export const FEST_CHARTER = "Fortnite Festival (pad)";
export async function openSong(entry, { video = false } = {}) {
  if (entry.sng && isConFile(entry.sng)) {
    // A Rock Band package: chart, album art and the mogg (all stems in one multichannel file; play.js
    // splits it by `mogg.stems`).
    const pkg = await readConSong(entry.sng, { festival: entry.cloud?.source === "fest" });
    return { files: pkg.files, ini: { ...entry.ini, ...pkg.ini }, mogg: pkg.mogg, video: true };
  }
  if (entry.sng) {
    const pkg = await readSngBlob(entry.sng, (name) => video || !VIDEO_BG.test(name));
    return { files: pkg.files, ini: { ...entry.ini, ...pkg.metadata }, video };
  }
  const files = new Map();
  await Promise.all([...entry.folder].map(async ([name, ref]) => files.set(name, await fileOf(ref))));
  return { files, ini: entry.ini, video: true };
}

export async function bytesOf(v) {
  return v instanceof Uint8Array ? v : new Uint8Array(await v.arrayBuffer());
}

export function blobOf(v, type = "") {
  return v instanceof Uint8Array ? new Blob([v], { type }) : v;
}

// Album art as an object URL (caller revokes), or null.
export async function albumArt(entry, opened) {
  const pick = (map) => ["album.png", "album.jpg", "album.jpeg"].find((n) => map.has(n));
  if (opened) { const n = pick(opened.files); return n ? URL.createObjectURL(blobOf(opened.files.get(n))) : null; }
  if (entry.folder) { const n = pick(entry.folder); return n ? URL.createObjectURL(await fileOf(entry.folder.get(n))) : null; }
  return null;
}

// Audio stems worth previewing/playing (skips crowd and the preview clip unless it's all there is).
export function stemsOf(files) {
  const names = [...files.keys()].filter((n) => AUDIO_EXT.test(n));
  const preview = names.find((n) => n.startsWith("preview"));
  const stems = names.filter((n) => !n.startsWith("preview"));
  return { preview, stems };
}

// The song's background video and image file names, if it has them.
export function backgroundOf(files) {
  const names = [...files.keys()];
  const pref = (re, order) => names.filter((n) => re.test(n)).sort((a, b) => order.findIndex((x) => b.endsWith(x)) - order.findIndex((x) => a.endsWith(x)))[0] || null;
  return { video: pref(VIDEO_BG, ["mp4", "webm", "m4v", "mov", "ogv"].reverse()), image: pref(IMAGE_BG, ["jpg", "jpeg", "png", "webp"].reverse()) };
}
const VIDEO_TYPE = { webm: "video/webm", mp4: "video/mp4", m4v: "video/mp4", mov: "video/quicktime", ogv: "video/ogg" };
export const videoType = (name) => VIDEO_TYPE[name.split(".").pop().toLowerCase()] || "";

export const formatLength = (ms) => {
  if (!ms) return "";
  const s = Math.round(ms / 1000);
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`;
};
