// Builds the game's 3D assets from the YARG checkout (vendor/YARG):
//  - copies three.js into Bridge/wwwroot/vendor/three/
//  - converts YARG's Circular-theme note and fret models (FBX) into Bridge/wwwroot/assets/models.json:
//    per model, a list of meshes with base64 Float32/Uint32 arrays (positions, normals, uvs, index)
//    and material groups, already scaled and rotated into the game's axes (y up, -z down the track).
//  - bundles a WebAssembly Ogg Vorbis decoder (@wasm-audio-decoders/ogg-vorbis, MIT) into
//    Bridge/wwwroot/vendor/ogg-vorbis.js, for Rock Band moggs the browser can't decode itself; its Ogg
//    parser (codec-parser, LGPL-3.0) stays a separate, readable file, vendor/codec-parser.js
// Textures and sounds are handled by tools/build-assets.py.
//   node tools/build-assets.mjs
import { readFileSync, writeFileSync, mkdirSync, copyFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..");
const YARG = join(ROOT, "vendor", "YARG", "Assets", "Art", "Meshes", "Gameplay");
const OUT = join(ROOT, "Bridge", "wwwroot");

// The FBX files name their textures, so FBXLoader starts image loads. We only want geometry
// (the game applies YARG's textures itself), so give it an inert image element.
globalThis.self ??= globalThis;
globalThis.document ??= {
  createElementNS: () => ({ style: {}, addEventListener() {}, removeEventListener() {}, setAttribute() {} }),
};
globalThis.window ??= globalThis;

const THREE = await import("three");
const { FBXLoader } = await import("three/examples/jsm/loaders/FBXLoader.js");

// 1) three.js for the page
mkdirSync(join(OUT, "vendor", "three"), { recursive: true });
for (const f of ["three.module.min.js", "three.core.min.js"]) {
  copyFileSync(join(ROOT, "node_modules", "three", "build", f), join(OUT, "vendor", "three", f));
}
copyFileSync(join(ROOT, "node_modules", "three", "LICENSE"), join(OUT, "vendor", "three", "LICENSE"));
// RoomEnvironment (soft studio lighting for reflections). It imports the bare name 'three', which a
// browser can't resolve without an import map (an inline script), so point it
// at the copied file instead.
const room = readFileSync(join(ROOT, "node_modules", "three", "examples", "jsm", "environments", "RoomEnvironment.js"), "utf8")
  .replace("from 'three';", "from './three.module.min.js';");
if (!room.includes("./three.module.min.js")) throw new Error("RoomEnvironment import not rewritten");
writeFileSync(join(OUT, "vendor", "three", "RoomEnvironment.js"), room);
await buildVorbis();

// 2) models
const MODELS = {
  note: "Notes/Circular/NormalNote.fbx",
  noteBottom: "Notes/Circular/NormalNoteBottom.fbx",
  starNote: "Notes/Circular/StarpowerNote.fbx",
  openNote: "Notes/Circular/OpenNote.fbx",
  fretBase: "Frets/CircularFretBase.fbx",
  fretTop: "Frets/CircularFretTop.fbx",
};

const b64 = (typed) => Buffer.from(typed.buffer, typed.byteOffset, typed.byteLength).toString("base64");
const loader = new FBXLoader();
const out = {};
for (const [name, rel] of Object.entries(MODELS)) {
  const buf = readFileSync(join(YARG, rel));
  const group = loader.parse(buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength), "");
  group.updateMatrixWorld(true);
  const meshes = [];
  group.traverse((o) => {
    if (!o.isMesh) return;
    let g = o.geometry.clone();
    g.applyMatrix4(o.matrixWorld);           // bake the FBX node transforms (units, axis fixes)
    if (!g.index) {                          // FBXLoader makes non-indexed geometry
      const n = g.attributes.position.count;
      const idx = new Uint32Array(n);
      for (let i = 0; i < n; i++) idx[i] = i;
      g.setIndex(new THREE.BufferAttribute(idx, 1));
    }
    const mats = Array.isArray(o.material) ? o.material : [o.material];
    meshes.push({
      name: o.name,
      materials: mats.map((m) => m.name),
      groups: g.groups.length ? g.groups.map((gr) => [gr.start, gr.count, gr.materialIndex]) : [[0, g.index.count, 0]],
      position: b64(new Float32Array(g.attributes.position.array)),
      normal: g.attributes.normal ? b64(new Float32Array(g.attributes.normal.array)) : null,
      uv: g.attributes.uv ? b64(new Float32Array(g.attributes.uv.array)) : null,
      index: b64(new Uint32Array(g.index.array)),
    });
  });
  // Report the size so the game can normalise scale.
  const box = new THREE.Box3().setFromObject(group);
  const size = box.getSize(new THREE.Vector3());
  out[name] = { meshes, size: [size.x, size.y, size.z], center: box.getCenter(new THREE.Vector3()).toArray() };
  console.log(`${name.padEnd(11)} ${meshes.length} mesh(es) [${meshes.map((m) => m.materials.join("+")).join(", ")}] size ${size.toArray().map((v) => v.toFixed(3)).join(" x ")}`);
}
mkdirSync(join(OUT, "assets"), { recursive: true });
writeFileSync(join(OUT, "assets", "models.json"), JSON.stringify(out));
console.log(`wrote assets/models.json (${Math.round(JSON.stringify(out).length / 1024)} KB)`);

// The Ogg Vorbis decoder (see the top). codec-parser is LGPL: it's bundled on its own, not minified, and
// the decoder imports it from ./codec-parser.js, so it can be read and replaced.
async function buildVorbis() {
  const { build } = await import("esbuild");
  const vendor = join(OUT, "vendor");
  await build({
    stdin: { contents: 'export { default } from "codec-parser"; export * from "codec-parser";', resolveDir: ROOT, loader: "js" },
    outfile: join(vendor, "codec-parser.js"), bundle: true, format: "esm", minify: false, target: "es2021", legalComments: "inline", logLevel: "warning",
  });
  copyFileSync(join(ROOT, "node_modules", "codec-parser", "LICENSE"), join(vendor, "codec-parser.LICENSE"));
  await build({
    stdin: { contents: 'export { OggVorbisDecoder } from "@wasm-audio-decoders/ogg-vorbis";', resolveDir: ROOT, loader: "js" },
    outfile: join(vendor, "ogg-vorbis.js"), bundle: true, format: "esm", minify: true, target: "es2021", legalComments: "none", logLevel: "warning",
    plugins: [{ name: "codec-parser-apart", setup(b) { b.onResolve({ filter: /^codec-parser$/ }, () => ({ path: "./codec-parser.js", external: true })); } }],
  });
  writeFileSync(join(vendor, "ogg-vorbis.LICENSE"), [
    "vendor/ogg-vorbis.js bundles @wasm-audio-decoders/ogg-vorbis and @wasm-audio-decoders/common (MIT License,",
    "Copyright (c) Ethan Halsall, https://github.com/eshaz/wasm-audio-decoders), which include libvorbis and",
    "libogg compiled to WebAssembly (BSD-3-Clause, Copyright (c) Xiph.Org Foundation).",
    "vendor/codec-parser.js is codec-parser (LGPL-3.0-or-later, https://github.com/eshaz/codec-parser), see",
    "codec-parser.LICENSE.", "",
  ].join("\n"));
}
