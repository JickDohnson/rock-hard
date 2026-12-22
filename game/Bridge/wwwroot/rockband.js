// Rock Band song packages: Xbox 360 "CON"/"LIVE" files (STFS), as the Fortnite Festival pad conversions
// (github.com/FEStoRB/FNFestivalPadtoRB) come. A package holds songs/songs.dta (the song's details),
// the chart (.mid, read by YARG.Core like any Rock Band chart), the audio (.mogg: every stem in one
// multichannel Ogg Vorbis file) and the album art (.png_xbox, a DXT texture).
// The package reader follows YARG.Core's IO/ConHandler (CONFile, CONFileStream).

const FIRST_BLOCK = 0xC000, BLOCK = 0x1000, PER_SECTION = 170, SQUARED = PER_SECTION * PER_SECTION;

function blockAt(n, shift) {
  let adj = 0;
  if (n >= PER_SECTION) {
    adj += (Math.floor(n / PER_SECTION) + 1) << shift;
    if (n >= SQUARED) adj += (Math.floor(n / SQUARED) + 1) << shift;
  }
  return FIRST_BLOCK + (adj + n) * BLOCK;
}

export const isConFile = (f) => /\.con$/i.test(f?.name || "");

// `read(start, end)` → Promise<Uint8Array> of those bytes: the whole package in memory, a Blob, or HTTP
// ranges (the Festival index builder reads only the bytes it needs). Returns { files, load(name) }.
export async function openCon(read) {
  const head = await read(0, 0x384);
  const tag = String.fromCharCode(head[0], head[1], head[2], head[3]);
  if (!["CON ", "LIVE", "PIRS"].includes(tag)) throw new Error("not a Rock Band song package");
  const entryId = (head[0x340] << 24 | head[0x341] << 16 | head[0x342] << 8 | head[0x343]) >>> 0;
  // "If bit 12, 13 and 15 of the Entry ID are on, there are 2 hash tables every 0xAA (170) blocks"
  const shift = ((entryId + 0xFFF & 0xF000) >> 12) !== 0xB ? 1 : 0;
  const tableLen = BLOCK * (head[0x37C] | head[0x37D] << 8);
  const tablePos = blockAt(head[0x37E] << 16 | head[0x37F] << 8 | head[0x380], shift);
  const t = await read(tablePos, tablePos + tableLen);
  const all = [];
  for (let p = 0; p + 0x40 <= t.length && t[p] !== 0; p += 0x40) {
    const pathIndex = (t[p + 0x32] << 8 | t[p + 0x33]) << 16 >> 16;
    if (pathIndex >= all.length) throw new Error("damaged song package");
    const name = (pathIndex >= 0 ? all[pathIndex].name + "/" : "") + new TextDecoder().decode(t.subarray(p, p + (t[p + 0x28] & 0x3F)));
    all.push({
      name, dir: (t[p + 0x28] & 0x80) !== 0, contiguous: (t[p + 0x28] & 0x40) !== 0,
      blocks: t[p + 0x2B] << 16 | t[p + 0x2A] << 8 | t[p + 0x29],
      first: t[p + 0x31] << 16 | t[p + 0x30] << 8 | t[p + 0x2F],
      length: (t[p + 0x34] << 24 | t[p + 0x35] << 16 | t[p + 0x36] << 8 | t[p + 0x37]) >>> 0,
    });
  }
  const files = all.filter((f) => !f.dir);
  async function load(name) {
    const f = files.find((x) => x.name.toLowerCase() === name.toLowerCase());
    if (!f) return null;
    const out = new Uint8Array(f.length);
    let cur = f.first;
    if (f.contiguous) {   // whole sections at a time, skipping the hash blocks between them
      let n = PER_SECTION - (cur % PER_SECTION), left = f.length;
      while (left > 0) {
        const at = blockAt(cur, shift), take = Math.min(BLOCK * n, left);
        out.set(await read(at, at + take), f.length - left);
        left -= take; cur += n; n = PER_SECTION;
      }
    } else {              // each block's hash entry names the next block
      for (let i = 0, pos = 0; i < f.blocks; i++) {
        const at = blockAt(cur, shift), take = i + 1 < f.blocks ? BLOCK : f.length - i * BLOCK;
        out.set(await read(at, at + take), pos); pos += take;
        if (i + 1 < f.blocks) {
          const off = cur % PER_SECTION, h = at - (off + 1) * BLOCK + off * 0x18 + 0x15;
          const next = await read(h, h + 3);
          cur = next[0] << 16 | next[1] << 8 | next[2];
        }
      }
    }
    return out;
  }
  return { files: files.map((f) => f.name), load };
}

export const readerOfBytes = (bytes) => async (a, b) => bytes.subarray(a, b);
export const readerOfBlob = (blob) => async (a, b) => new Uint8Array(await blob.slice(a, b).arrayBuffer());

// ---------------------------------------------------------------- songs.dta
// Rock Band's DTA: nested ( ) lists of symbols, 'quoted symbols', "strings" and numbers; ; starts a comment.
export function parseDta(text) {
  const root = [], stack = [root];
  let i = 0;
  const n = text.length;
  while (i < n) {
    const c = text[i];
    if (c === ";") { while (i < n && text[i] !== "\n") i++; continue; }
    if (c === "(" || c === "{" || c === "[") { const l = []; stack.at(-1).push(l); stack.push(l); i++; continue; }
    if (c === ")" || c === "}" || c === "]") { if (stack.length > 1) stack.pop(); i++; continue; }
    if (c <= " " || c === "﻿") { i++; continue; }
    if (c === '"') {
      let j = i + 1; while (j < n && text[j] !== '"') j++;
      stack.at(-1).push({ s: text.slice(i + 1, j) }); i = j + 1; continue;
    }
    if (c === "'") {
      let j = i + 1; while (j < n && text[j] !== "'") j++;
      stack.at(-1).push(text.slice(i + 1, j)); i = j + 1; continue;
    }
    let j = i; while (j < n && !/[\s();{}\[\]"]/.test(text[j])) j++;
    const tok = text.slice(i, j);
    stack.at(-1).push(/^-?\d+(\.\d+)?$/.test(tok) ? Number(tok) : tok);
    i = j;
  }
  return root;
}
// The list under `key` in a DTA list: (key value...) → [value...]
const field = (node, key) => (Array.isArray(node) ? node.find((x) => Array.isArray(x) && x[0] === key)?.slice(1) : undefined);
const one = (node, key) => { const v = field(node, key)?.[0]; return v && typeof v === "object" && "s" in v ? v.s : v; };
const ints = (v) => (Array.isArray(v) ? v.flat(2).filter((x) => typeof x === "number") : typeof v === "number" ? [v] : []);

// YARG.Core's Rock Band rank → 0-6 tier tables (SongEntry.RBCON).
const TIERS = {
  guitar: [139, 176, 221, 267, 333, 409], bass: [135, 181, 228, 293, 364, 436],
  keys: [153, 211, 269, 327, 385, 443], drum: [124, 151, 178, 242, 345, 448], vocals: [132, 175, 218, 279, 353, 427],
};
const tier = (rank, map) => (typeof rank === "number" && rank > 0 ? map.filter((v) => v <= rank).length : -1);

const DTA_STEM = { drum: "drums", bass: "bass", guitar: "guitar", keys: "keys", vocals: "vocals" };

// The first song of a songs.dta: its details (in song.ini terms, so the rest of the game reads them like
// any song), where its files are, and how the mogg's channels make the stems.
export function songOfDta(bytes) {
  let text = new TextDecoder("utf-8").decode(bytes);
  if (text.includes("�")) text = new TextDecoder("latin1").decode(bytes);
  const song = parseDta(text).find((x) => Array.isArray(x));
  if (!song) throw new Error("this package has no song details");
  const audio = field(song, "song") || [];
  const base = String(one(audio, "name") || "");
  const rank = field(song, "rank") || [];
  const r = (k) => one(rank, k);
  const preview = ints(field(song, "preview"));
  const tracks = field(audio, "tracks")?.[0] || [];
  const stems = [], used = new Set();
  for (const t of Array.isArray(tracks) ? tracks : []) {
    if (!Array.isArray(t) || !DTA_STEM[t[0]]) continue;
    const ch = ints(t.slice(1));
    if (!ch.length) continue;
    ch.forEach((c) => used.add(c));
    stems.push({ name: DTA_STEM[t[0]], channels: ch });
  }
  const crowd = ints(field(audio, "crowd_channels"));
  crowd.forEach((c) => used.add(c));
  const pans = ints(field(audio, "pans")), vols = ints(field(audio, "vols"));
  const total = Math.max(pans.length, vols.length, ...[...used].map((c) => c + 1));
  const rest = Array.from({ length: total }, (_, c) => c).filter((c) => !used.has(c));
  if (rest.length) stems.push({ name: "song", channels: rest });
  if (crowd.length) stems.push({ name: "crowd", channels: crowd });
  const hopo = one(audio, "hopo_threshold") ?? one(song, "hopo_threshold");
  const ini = {
    name: String(one(song, "name") || ""), artist: String(one(song, "artist") || ""),
    album: String(one(song, "album_name") || ""), year: String(one(song, "year_released") ?? ""),
    genre: String(one(song, "genre") || ""), charter: String(one(song, "author") || ""),
    song_length: String(one(song, "song_length") ?? ""), preview_start_time: String(preview[0] ?? ""),
    diff_guitar: String(tier(r("guitar"), TIERS.guitar)), diff_bass: String(tier(r("bass"), TIERS.bass)),
    diff_keys: String(tier(r("keys"), TIERS.keys)), diff_drums: String(tier(r("drum"), TIERS.drum)),
    // Rock Band's HOPO threshold is in ticks of 480 per beat; YARG.Core takes the same number as hopo_frequency.
    ...(typeof hopo === "number" ? { hopo_frequency: String(hopo) } : {}),
  };
  const dir = base.slice(0, base.lastIndexOf("/") + 1), short = base.slice(base.lastIndexOf("/") + 1);
  return {
    ini, stems, pans, vols,
    midi: String(one(audio, "midi_file") || `${base}.mid`), mogg: `${base}.mogg`, art: `${dir}gen/${short}_keep.png_xbox`,
  };
}

// ---------------------------------------------------------------- reading a whole song
// The song's details only (for a downloaded package in the song list).
export async function readConMeta(blob) {
  const con = await openCon(readerOfBlob(blob));
  const dta = con.files.find((n) => /(^|\/)songs\.dta$/i.test(n));
  if (!dta) throw new Error("this package has no songs.dta");
  return songOfDta(await con.load(dta)).ini;
}

// Fortnite Festival's pad drums are a five-lane tap chart (lanes on the same pitches as guitar frets,
// no tom markers or fills). The game plays them as a guitar-style part: the MIDI track "PART DRUMS" is
// renamed "PART RHYTHM", which YARG.Core reads like any guitar track (its star power and solos too).
// Returns the chart unchanged if it already has a rhythm part or no drums.
export function drumsAsRhythm(mid) {
  const find = (s) => { const pat = [0xff, 0x03, s.length, ...[...s].map((ch) => ch.charCodeAt(0))];
    outer: for (let i = 0; i + pat.length <= mid.length; i++) { for (let k = 0; k < pat.length; k++) if (mid[i + k] !== pat[k]) continue outer; return i; }
    return -1; };
  if (find("PART RHYTHM") >= 0) return mid;
  const at = find("PART DRUMS");
  if (at < 0) return mid;
  // The track chunk ("MTrk" + length) that holds the name: its length grows by one byte.
  let chunk = 14;
  while (chunk + 8 <= mid.length) {
    const len = (mid[chunk + 4] << 24 | mid[chunk + 5] << 16 | mid[chunk + 6] << 8 | mid[chunk + 7]) >>> 0;
    if (at >= chunk + 8 && at < chunk + 8 + len) break;
    chunk += 8 + len;
  }
  if (chunk + 8 > mid.length) return mid;
  const name = [..."PART RHYTHM"].map((ch) => ch.charCodeAt(0));
  const out = new Uint8Array(mid.length + 1);
  out.set(mid.subarray(0, at + 2));
  out[at + 2] = name.length;
  out.set(name, at + 3);
  out.set(mid.subarray(at + 3 + 10), at + 3 + name.length);
  const v = new DataView(out.buffer);
  v.setUint32(chunk + 4, v.getUint32(chunk + 4) + 1);
  return out;
}

// Everything the game needs: { files: Map(name → Uint8Array | Blob), ini, mogg: { ogg: Blob, stems, pans, vols } }.
// festival: a Fortnite Festival pad package (its drums are played as the rhythm part, see drumsAsRhythm).
export async function readConSong(blob, { festival = false } = {}) {
  const con = await openCon(readerOfBlob(blob));
  const dta = con.files.find((n) => /(^|\/)songs\.dta$/i.test(n));
  if (!dta) throw new Error("this package has no songs.dta");
  const info = songOfDta(await con.load(dta));
  const files = new Map();
  const mid = await con.load(info.midi);
  if (!mid) throw new Error("this package has no chart");
  files.set("notes.mid", festival ? drumsAsRhythm(mid) : mid);
  if (festival) {
    for (const st of info.stems) if (st.name === "drums") st.name = "rhythm";   // the drums part's own stem
    info.ini.diff_rhythm = info.ini.diff_drums;
  }
  const moggBytes = await con.load(info.mogg);
  let mogg = null;
  if (moggBytes) {
    const v = new DataView(moggBytes.buffer, moggBytes.byteOffset, moggBytes.byteLength);
    const version = v.getInt32(0, true), at = v.getInt32(4, true);
    // 0x0A is plain Ogg Vorbis; later versions are encrypted, which the game doesn't read.
    if (version === 0x0A && at > 0 && at < moggBytes.length) mogg = { ogg: new Blob([moggBytes.subarray(at)], { type: "audio/ogg" }), stems: info.stems, pans: info.pans, vols: info.vols };
  }
  try {
    const art = await con.load(info.art);
    if (art) { const png = await xboxArtToPng(art); if (png) files.set("album.png", png); }
  } catch { /* no picture */ }
  return { files, ini: info.ini, mogg };
}

// ---------------------------------------------------------------- album art (.png_xbox)
// A 32-byte header (bits per pixel at 1, format at 2, width at 7, height at 9, little-endian) then DXT1
// (4 bpp, format 8) or DXT5 blocks, as YARG.Core's YARGImage.TransferDXT reads them.
function rgb565(c) { return [((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31]; }
export function decodeXboxArt(raw) {
  if (raw.length < 32 + 8) return null;
  const v = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
  // The Xbox 360 keeps the blocks as big-endian 16-bit words: swap each pair of bytes back.
  const b = raw.slice();
  for (let i = 32; i + 1 < b.length; i += 2) { b[i] = raw[i + 1]; b[i + 1] = raw[i]; }
  const dxt1 = b[1] === 4 && v.getInt32(2, true) === 8;
  const w = v.getInt16(7, true), h = v.getInt16(9, true);
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return null;
  const px = new Uint8ClampedArray(w * h * 4), size = dxt1 ? 8 : 16;
  let p = 32;
  for (let by = 0; by < h; by += 4) for (let bx = 0; bx < w; bx += 4, p += size) {
    if (p + size > b.length) return { w, h, px };
    const alpha = new Array(16).fill(255);
    let o = p;
    if (!dxt1) {   // DXT5: two alpha endpoints and 3-bit indices
      const a0 = b[o], a1 = b[o + 1];
      const pal = [a0, a1];
      if (a0 > a1) for (let k = 1; k < 7; k++) pal.push(((7 - k) * a0 + k * a1) / 7);
      else { for (let k = 1; k < 5; k++) pal.push(((5 - k) * a0 + k * a1) / 5); pal.push(0, 255); }
      let bits = 0n;
      for (let k = 0; k < 6; k++) bits |= BigInt(b[o + 2 + k]) << BigInt(8 * k);
      for (let k = 0; k < 16; k++) alpha[k] = pal[Number((bits >> BigInt(3 * k)) & 7n)];
      o += 8;
    }
    const c0 = b[o] | b[o + 1] << 8, c1 = b[o + 2] | b[o + 3] << 8;
    const e0 = rgb565(c0), e1 = rgb565(c1);
    const cols = [e0, e1];
    if (c0 > c1 || !dxt1) cols.push(e0.map((x, k) => (2 * x + e1[k]) / 3), e0.map((x, k) => (x + 2 * e1[k]) / 3));
    else cols.push(e0.map((x, k) => (x + e1[k]) / 2), [0, 0, 0]);
    const idx = (b[o + 4] | b[o + 5] << 8 | b[o + 6] << 16 | b[o + 7] << 24) >>> 0;
    for (let k = 0; k < 16; k++) {
      const x = bx + (k & 3), y = by + (k >> 2);
      if (x >= w || y >= h) continue;
      const c = cols[(idx >>> (2 * k)) & 3], q = (y * w + x) * 4;
      px[q] = c[0]; px[q + 1] = c[1]; px[q + 2] = c[2]; px[q + 3] = alpha[k];
    }
  }
  return { w, h, px };
}
async function xboxArtToPng(bytes) {
  const img = decodeXboxArt(bytes);
  if (!img || typeof OffscreenCanvas === "undefined") return null;
  const canvas = new OffscreenCanvas(img.w, img.h);
  canvas.getContext("2d").putImageData(new ImageData(img.px, img.w, img.h), 0, 0);
  return canvas.convertToBlob({ type: "image/png" });
}

// ---------------------------------------------------------------- mogg audio routing
// One multichannel source (a decoded buffer or an <audio> element) → a stereo node per stem, with the
// song's pans (-1 left … 1 right, equal power) and volumes (dB). Returns Map(stem name → GainNode).
export function routeMogg(ac, source, mogg, channelCount) {
  const split = ac.createChannelSplitter(Math.max(1, channelCount));
  source.connect(split);
  const out = new Map();
  for (const stem of mogg.stems) {
    const merge = ac.createChannelMerger(2), gain = ac.createGain();
    for (const ch of stem.channels) {
      if (ch >= channelCount) continue;
      const pan = Math.max(-1, Math.min(1, mogg.pans[ch] ?? 0)), vol = 10 ** ((mogg.vols[ch] ?? 0) / 20);
      const a = (pan + 1) * Math.PI / 4;
      const l = ac.createGain(), r = ac.createGain();
      l.gain.value = Math.cos(a) * vol; r.gain.value = Math.sin(a) * vol;
      split.connect(l, ch); split.connect(r, ch);
      l.connect(merge, 0, 0); r.connect(merge, 0, 1);
    }
    merge.connect(gain);
    out.set(stem.name, gain);
  }
  return out;
}

// ---------------------------------------------------------------- software decoding
// Some browsers (some Chromium builds, Safari) can't decode a 10-channel Ogg Vorbis file
// themselves. Then a WebAssembly Vorbis decoder (vendor/ogg-vorbis.js) does it.

// The Ogg pages: [{ at, len, granule }] (granule: samples decoded by the end of the page).
function oggPages(b) {
  const pages = [], v = new DataView(b.buffer, b.byteOffset, b.byteLength);
  for (let p = 0; p + 27 <= b.length;) {
    if (b[p] !== 0x4f || b[p + 1] !== 0x67 || b[p + 2] !== 0x67 || b[p + 3] !== 0x53) { p++; continue; }
    const segs = b[p + 26];
    let len = 27 + segs;
    for (let k = 0; k < segs; k++) len += b[p + 27 + k];
    pages.push({ at: p, len, granule: Number(v.getBigInt64(p + 6, true)) });
    p += len;
  }
  return pages;
}

let decoderModule = null;
async function newDecoder() {
  decoderModule ??= import("./vendor/ogg-vorbis.js");
  const { OggVorbisDecoder } = await decoderModule;
  const d = new OggVorbisDecoder();
  await d.ready;
  return d;
}

// The whole mogg, decoded into an AudioBuffer of `ac` (written in place, so there's one copy in memory).
export async function decodeMoggSoftware(ac, ogg) {
  const bytes = new Uint8Array(await ogg.arrayBuffer());
  const pages = oggPages(bytes);
  const total = pages.reduce((m, p) => Math.max(m, p.granule), 0);
  const d = await newDecoder();
  let buf = null, at = 0;
  const put = (r) => {
    if (!r.samplesDecoded) return;
    buf ??= ac.createBuffer(r.channelData.length, Math.max(total, r.samplesDecoded), r.sampleRate);
    const n = Math.min(r.samplesDecoded, buf.length - at);
    for (let c = 0; c < buf.numberOfChannels; c++) buf.getChannelData(c).set(r.channelData[c].subarray(0, n), at);
    at += n;
  };
  try {
    for (let i = 0; i < bytes.length; i += 1 << 20) {
      put(await d.decode(bytes.subarray(i, i + (1 << 20))));
      await new Promise((r) => setTimeout(r, 0));   // let the page breathe between chunks
    }
    put(await d.flush());
  } finally { d.free(); }
  if (!buf) throw new Error("no audio in this song");
  return buf;
}

// About `seconds` of the mogg from `from` (seconds), decoded: { channelData, sampleRate, start } where
// start is where the decoded audio really starts (it begins on an Ogg page).
export async function decodeMoggSlice(ogg, from, seconds) {
  const bytes = new Uint8Array(await ogg.arrayBuffer());
  const pages = oggPages(bytes);
  const head = pages.filter((p) => p.granule === 0);
  const audio = pages.filter((p) => p.granule > 0);
  if (!head.length || !audio.length) throw new Error("not an Ogg Vorbis file");
  // The sample rate is in the identification header (first page, byte 12 of the packet).
  const rate = new DataView(bytes.buffer, bytes.byteOffset + head[0].at + 27 + bytes[head[0].at + 26] + 12, 4).getUint32(0, true) || 44100;
  let i = Math.max(0, audio.findIndex((p) => p.granule >= from * rate) - 1);
  const start = i > 0 ? audio[i - 1].granule / rate : 0;
  let j = audio.findIndex((p) => p.granule >= (start + seconds) * rate);
  if (j < 0) j = audio.length - 1;
  const parts = [...head, ...audio.slice(i, j + 1)];
  const slice = new Uint8Array(parts.reduce((n, p) => n + p.len, 0));
  let o = 0;
  for (const p of parts) { slice.set(bytes.subarray(p.at, p.at + p.len), o); o += p.len; }
  const d = await newDecoder();
  try {
    const r = await d.decodeFile(slice);
    return { channelData: r.channelData, sampleRate: r.sampleRate, start };
  } finally { d.free(); }
}

// Decoded mogg channels mixed to a stereo 16-bit WAV (the song's pans and volumes, crowd quieter), for
// an <audio> element: previews and practice in browsers that can't play the mogg itself.
export function moggToWav(channelData, sampleRate, mogg, from = 0, count = Infinity) {
  const n = Math.max(0, Math.min(count, (channelData[0]?.length || 0) - from));
  const out = new DataView(new ArrayBuffer(44 + n * 4));
  const str = (p, s) => { for (let k = 0; k < s.length; k++) out.setUint8(p + k, s.charCodeAt(k)); };
  str(0, "RIFF"); out.setUint32(4, 36 + n * 4, true); str(8, "WAVEfmt "); out.setUint32(16, 16, true);
  out.setUint16(20, 1, true); out.setUint16(22, 2, true); out.setUint32(24, sampleRate, true); out.setUint32(28, sampleRate * 4, true);
  out.setUint16(32, 4, true); out.setUint16(34, 16, true); str(36, "data"); out.setUint32(40, n * 4, true);
  const mix = [];   // [channel data, left gain, right gain]
  for (const stem of mogg.stems) for (const ch of stem.channels) {
    if (!channelData[ch]) continue;
    const pan = Math.max(-1, Math.min(1, mogg.pans[ch] ?? 0)), vol = 10 ** ((mogg.vols[ch] ?? 0) / 20) * (stem.name === "crowd" ? 0.4 : 1) * 0.6;
    const a = (pan + 1) * Math.PI / 4;
    mix.push([channelData[ch], Math.cos(a) * vol, Math.sin(a) * vol]);
  }
  for (let s = 0; s < n; s++) {
    let l = 0, r = 0;
    for (const [d, gl, gr] of mix) { const v = d[from + s]; l += v * gl; r += v * gr; }
    out.setInt16(44 + s * 4, Math.max(-1, Math.min(1, l)) * 32767, true);
    out.setInt16(46 + s * 4, Math.max(-1, Math.min(1, r)) * 32767, true);
  }
  return new Blob([out.buffer], { type: "audio/wav" });
}

// Whether this browser can decode the mogg itself (decodeAudioData on its first pages), once per session.
let nativeOk = null;
export function moggNative(ac, ogg) {
  nativeOk ??= (async () => {
    try {
      const bytes = new Uint8Array(await ogg.slice(0, 256 * 1024).arrayBuffer());
      const pages = oggPages(bytes);
      const end = pages.length > 4 ? pages[Math.min(pages.length - 1, 12)] : null;
      if (!end) return false;
      const b = await ac.decodeAudioData(bytes.slice(0, end.at + end.len).buffer);
      return b.numberOfChannels > 0;
    } catch { return false; }
  })();
  return nativeOk;
}
