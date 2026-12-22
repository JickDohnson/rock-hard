// Reads a .sng song package (the single-file song format YARG and Clone Hero use) in the browser.
// Mirrors YARG.Core's IO/SngHandler: "SNGPKG", version, 16-byte XOR key, metadata, file index, data.
// File bytes are masked with key[i % 16] ^ (i & 255), i being the offset inside that file.
//
// Charts come from anyone (Chorus), so every length and count in the file is checked before it's used.
// Only the index is read up front; each file is read (and unmasked) on its own, so a chart's video, often
// hundreds of MB, is never loaded unless it's wanted.

const HEAD = 26;               // "SNGPKG" + u32 version + 16-byte key
const MAX_META = 4 * 1024 * 1024;
const MAX_INDEX = 4 * 1024 * 1024;
const bad = (what) => new Error(`Not a readable .sng file (${what})`);

// Metadata pairs (int32 key length, key, int32 value length, value) from bytes[pos, end).
function readPairs(view, bytes, pos, end, count) {
  const utf8 = new TextDecoder(), out = {};
  for (let i = 0; i < count; i++) {
    if (pos + 4 > end) throw bad("metadata");
    const kl = view.getInt32(pos, true); pos += 4;
    if (kl < 0 || pos + kl + 4 > end) throw bad("metadata");
    const k = utf8.decode(bytes.subarray(pos, pos + kl)); pos += kl;
    const vl = view.getInt32(pos, true); pos += 4;
    if (vl < 0 || pos + vl > end) throw bad("metadata");
    out[k.toLowerCase()] = utf8.decode(bytes.subarray(pos, pos + vl)); pos += vl;
  }
  return out;
}
const u64 = (view, pos) => Number(view.getBigUint64(pos, true));

// The header of a .sng file: { version, key mask, metadata, entries: [{ name, offset, length }] }.
// `read(start, end)` returns those bytes (an ArrayBuffer, or a promise of one).
async function readIndex(read, size) {
  let buf = await read(0, Math.min(size, 64 * 1024));
  let bytes = new Uint8Array(buf), view = new DataView(buf);
  const more = async (need) => { if (need > bytes.length) { buf = await read(0, Math.min(size, need)); bytes = new Uint8Array(buf); view = new DataView(buf); } if (need > bytes.length) throw bad("cut short"); };
  await more(HEAD + 8);
  if (String.fromCharCode(...bytes.subarray(0, 6)) !== "SNGPKG") throw bad("not SNGPKG");
  const version = view.getUint32(6, true);
  const mask = new Uint8Array(256);
  for (let i = 0; i < 256; i++) mask[i] = bytes[10 + (i % 16)] ^ i;
  const metaLen = u64(view, HEAD);
  if (metaLen < 8 || metaLen > MAX_META) throw bad("metadata size");
  const metaStart = HEAD + 8, metaEnd = metaStart + metaLen;
  await more(metaEnd + 16);
  const metadata = readPairs(view, bytes, metaStart + 8, metaEnd, Math.min(u64(view, metaStart), 10000));
  const indexLen = u64(view, metaEnd);
  if (indexLen < 8 || indexLen > MAX_INDEX) throw bad("index size");
  const indexEnd = metaEnd + 8 + indexLen;
  await more(indexEnd);
  const count = Math.min(u64(view, metaEnd + 8), 10000);
  const utf8 = new TextDecoder(), entries = [];
  let pos = metaEnd + 16;
  for (let i = 0; i < count; i++) {
    if (pos + 1 > indexEnd) throw bad("index");
    const nl = bytes[pos++];
    if (pos + nl + 16 > indexEnd) throw bad("index");
    const name = utf8.decode(bytes.subarray(pos, pos + nl)).toLowerCase(); pos += nl;
    const length = u64(view, pos), offset = u64(view, pos + 8); pos += 16;
    if (offset < indexEnd || offset + length > size) throw bad(`${name} is cut short`);
    entries.push({ name, offset, length });
  }
  return { version, mask, metadata, entries };
}

// Unmasks one file's bytes in place: four bytes at a time (the mask repeats every 256 bytes).
function unmask(data, mask) {
  const words = data.byteOffset % 4 === 0 ? data.length >> 2 : 0;
  if (words) {
    const d32 = new Uint32Array(data.buffer, data.byteOffset, words), m32 = new Uint32Array(mask.buffer);
    for (let j = 0; j < words; j++) d32[j] ^= m32[j & 63];
  }
  for (let j = words * 4; j < data.length; j++) data[j] ^= mask[j & 255];
  return data;
}

// A whole package from an ArrayBuffer: { version, metadata, files: Map(name → Uint8Array) }.
// `want(name)` picks which files to unpack (default: all).
export async function readSng(buffer, want = () => true) {
  const read = (a, b) => buffer.slice(a, b);
  const { version, mask, metadata, entries } = await readIndex(read, buffer.byteLength);
  const files = new Map();
  for (const e of entries) if (want(e.name)) files.set(e.name, unmask(new Uint8Array(buffer.slice(e.offset, e.offset + e.length)), mask));
  return { version, metadata, files };
}

// The same from a Blob/File, reading only the parts it needs.
export async function readSngBlob(blob, want = () => true) {
  const read = (a, b) => blob.slice(a, b).arrayBuffer();
  const { version, mask, metadata, entries } = await readIndex(read, blob.size);
  const files = new Map();
  await Promise.all(entries.filter((e) => want(e.name)).map(async (e) => {
    files.set(e.name, unmask(new Uint8Array(await read(e.offset, e.offset + e.length)), mask));
  }));
  return { version, metadata, files };
}

// song.ini → { key: value } with lower-case keys (only the [song] section matters).
export function parseIni(text) {
  const out = {};
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith(";") || line.startsWith("[")) continue;
    const eq = line.indexOf("=");
    if (eq < 0) continue;
    out[line.slice(0, eq).trim().toLowerCase()] = line.slice(eq + 1).trim();
  }
  return out;
}

// Reads only the metadata of a .sng file (a Blob/File), without loading the whole package.
export async function readSngMeta(blob) {
  return (await readIndex((a, b) => blob.slice(a, b).arrayBuffer(), blob.size)).metadata;
}
