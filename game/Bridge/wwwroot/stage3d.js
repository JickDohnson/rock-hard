// The 3D highway: track, beat lines, YARG's Circular-theme gems and frets, sustains and hit effects.
// World units: one lane = 1. The strike line is z = 0 and notes come from -z. y is up.
import * as THREE from "./vendor/three/three.module.min.js";
import { RoomEnvironment } from "./vendor/three/RoomEnvironment.js";

const NOTE_STRIDE = 6;            // time, end, mask, type, starPower, sustain
const OPEN_BIT = 64;              // fret mask: bit 0 green .. bit 4 orange, bit 6 open
const LANES = 5;
// Highway length in world units (lanes), Settings → Customize. The camera is fitted to "normal".
export const HIGHWAY_LENGTHS = { short: 26, normal: 32, long: 40, xlong: 48 };
const LANE_W = 1.15;              // distance between lanes (notes are 1.0 wide, so there's a gap between them)
const TRACK_W = LANES * LANE_W + 0.2;   // playing area width: five lanes plus a little edge
const TRIM_W = 0.22;              // track trim strip on each outside edge
export const LANE_COLORS = [0x2ee84a, 0xff3434, 0xffd21f, 0x2c7bff, 0xff8a14];
const OPEN_COLOR = 0xc24dff;
const SP_COLOR = 0x5fe8ff;        // notes while star power is active
const SP_PHRASE_TINT = 0xffffff;  // star notes' highlight
const CAM_FOV = 44;               // Clone Hero-like: a wide lens close to the frets, so the highway narrows fast
const SUSTAIN_W = 0.42;           // sustain tail width in lanes
const GEM_W = 1.0;                // gem width in lanes (every kind the same size)
const GEM_THICK = 1.0;            // model's own thickness
const GEM_TILT = 18.5 * Math.PI / 180; // tilted back toward the camera, so more of the top shows (the camera looks down only 13.5°)
const GEM_SPIN = 2.4;             // gem spin speed (radians per second)
const FRET_TILT = 28.5 * Math.PI / 180; // frets tilt back further than gems, so their tops face the camera
const FRET_FLAT = 0.2;            // fret cap height scale: a low, flat cap
const FRET_POP_HEIGHT = 0.11;     // how far a fret rises on a hit (world units)
const FRET_POP_TIME = 0.16;       // seconds for a rise to fall back

let flip = 1;                     // -1 in lefty mode: orange on the left
const laneX = (lane) => (lane - (LANES - 1) / 2) * LANE_W * flip;

export class Stage3D {
  // quality: "auto" (render resolution follows the frame rate), "high", or "low" (no anti-aliasing,
  // lower resolution, lighter effects).
  constructor(canvas, { quality = "auto", colors = LANE_COLORS, trackLength = HIGHWAY_LENGTHS.normal } = {}) {
    this.canvas = canvas;
    this.quality = quality;
    this.laneColors = colors.slice(0, LANES);
    this.trackLen = trackLength;
    // Transparent canvas: the backdrop (stage lights, glow) is drawn by CSS behind it.
    this.renderer = new THREE.WebGLRenderer({ canvas, antialias: quality !== "low", alpha: true, powerPreference: "high-performance" });
    this.renderer.setClearColor(0x000000, 0);
    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    // Which GPU draws the game; "SwiftShader" and friends mean no hardware acceleration, where 3D is slow: start low there.
    const gl = this.renderer.getContext();
    const dbg = gl.getExtension("WEBGL_debug_renderer_info");
    this.gpuName = String(dbg ? gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER));
    this.software = /swiftshader|llvmpipe|software|basic render/i.test(this.gpuName);
    this.lowEffects = quality === "low" || (quality === "auto" && this.software);
    this.maxRatio = quality === "low" ? 0.75 : Math.min(devicePixelRatio || 1, 1.5);
    this.ratio = this.lowEffects ? Math.min(this.maxRatio, 0.6) : this.maxRatio;
    this.renderer.setPixelRatio(this.ratio);
    this.frameAvg = 1 / 60; this.adaptClock = 0; this.goodFor = 0;
    // The canvas size is watched, not read every frame (reading it forces a page layout).
    this.cssW = canvas.clientWidth || 960; this.cssH = canvas.clientHeight || 540; this.sizeDirty = true;
    new ResizeObserver(([e]) => {
      this.cssW = Math.round(e.contentRect.width) || this.cssW;
      this.cssH = Math.round(e.contentRect.height) || this.cssH;
      this.sizeDirty = true;
    }).observe(canvas);
    this.scene = new THREE.Scene();
    // Clone Hero-style framing: a long camera with a narrow lens, so the highway is wide at the frets
    // (about 41% of a 16:9 screen), reaches near the top, and narrows gently. The frets sit at 86% down.
    this.camera = new THREE.PerspectiveCamera(CAM_FOV, 16 / 9, 0.1, 100);
    // Fitted to Clone Hero's framing: frets 89% down the screen spanning 38% of its width, the far end
    // of the highway 38% down and 10% wide, leaving the top of the screen to the background.
    this.camera.position.set(0, 6, 9.5);
    this.camera.rotation.set(-13.5 * Math.PI / 180, 0, 0);

    // Soft studio reflections so the chrome parts of gems and frets read as metal, not black.
    const pmrem = new THREE.PMREMGenerator(this.renderer);
    this.scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
    this.scene.environmentIntensity = 0.55;
    pmrem.dispose();

    this.scene.add(new THREE.HemisphereLight(0xdde8ff, 0x10131c, 1.0));
    const key = new THREE.DirectionalLight(0xffffff, 2.2);
    key.position.set(1.5, 6, 3);
    this.scene.add(key);

    this.lookAhead = this.baseLookAhead;   // seconds of notes on screen
    this.notes = new Float64Array(0);
    this.beats = new Float64Array(0);
    this.state = new Uint8Array(0);   // 0 pending, 1 hit, 2 missed
    this.held = new Uint8Array(0);    // sustain: 0 none/pending, 1 held, 2 dropped, 3 finished
    this.live = new Map();            // note index → { gems: [], tails: [] }
    this.first = 0;
    this.spActive = false;
    this.spAmount = 0;
    this.pressed = new Array(LANES).fill(false);
    this.effects = [];
    this.clock = 0;
    this.beatPulse = 0;   // 0..1, kicks on each beat for the backdrop
    this.beatIndex = 0;
    this.lineFirst = 0;   // the first beat line not yet behind the strike line
  }

  async load(base = new URL("assets/", import.meta.url).href) {
    const loader = new THREE.TextureLoader();
    const tex = (name, srgb = true) => loader.loadAsync(`${base}tex/${name}.webp`).then((t) => {
      if (srgb) t.colorSpace = THREE.SRGBColorSpace;
      t.anisotropy = 4;
      return t;
    });
    const [models, note, noteInv, star, open, fret, flash, ring, big, sparks, flame, side, small, sustain, sustainGlow,
      fade, spTrack, trim, comboBg, comboFill] =
      await Promise.all([
        fetch(`${base}models.json`).then((r) => r.json()),
        tex("note"), tex("note-inverted"), tex("star-note"), tex("open-note"), tex("fret"),
        tex("hit-flash"), tex("hit-ring"), tex("hit-big"), tex("sparks"), tex("flame"),
        tex("side-pattern"), tex("small-pattern"), tex("sustain"), tex("sustain-glow"),
        tex("fade", false), tex("starpower-track", false), tex("track-trim"), tex("combo-bg"), tex("combo-fill"),
      ]);
    this.tex = { note, noteInv, star, open, fret, flash, ring, big, sparks, flame, side, small, sustain, sustainGlow,
      fade, spTrack, trim, comboBg, comboFill };
    for (const t of [side, small]) { t.wrapS = t.wrapT = THREE.RepeatWrapping; }
    // YARG's sustain textures run along u; our tail planes run along v, so turn them a quarter.
    for (const t of [sustain, sustainGlow]) { t.center.set(0.5, 0.5); t.rotation = Math.PI / 2; }
    this.geo = {};
    for (const [name, m] of Object.entries(models)) this.geo[name] = decodeModel(m);
    this.buildTrack();
    this.buildFrets();
    this.buildMaterials();
    this.beatPool = [];
    // Sprite sheets split into quarters once (each copy is a GPU upload, so never per effect).
    this.quarters = { sparks: [0, 1, 2, 3].map((q) => this.quarterOf(this.tex.sparks, q)), flame: [0, 1, 2, 3].map((q) => this.quarterOf(this.tex.flame, q)) };
    this.unitPlane = new THREE.PlaneGeometry(1, 1);   // shared by every hit ring
    this.tailPlane = new THREE.PlaneGeometry(1, 1, 1, 96);   // sustain tails: rows along the length, so whammy can bend them
    this.buckets = new Map();                         // instanced gems, one mesh per look
    this.gemObj = new THREE.Object3D();
    this.spritePool = [];
    this.ringPool = [];
    this.resize();
    this.warmUp();
  }

  // Compile every material's shader now, so the first HOPO, tap, star note or hit effect of a song
  // doesn't stall a frame while the GPU program is built.
  warmUp() {
    const group = new THREE.Group();
    const mats = new Set([this.missedMat]);
    for (const set of Object.values(this.mats)) for (const m of set) mats.add(m);
    for (const look of ["normal", "sp", "held", "missed", "whammy", "whammysp"]) for (let lane = -1; lane < LANES; lane++) mats.add(this.tailMaterial(lane, look));
    mats.add(this.tailBackWhammyMat);
    for (const m of mats) group.add(new THREE.Mesh(this.unitPlane, m));
    // Gems are drawn instanced: compile those variants as well.
    for (const set of [...Object.values(this.mats), [this.missedMat]]) {
      const inst = new THREE.InstancedMesh(this.unitPlane, set[0], 1);
      inst.frustumCulled = false;
      group.add(inst);
    }
    const sprites = [this.tex.big, this.tex.ring, this.quarters.sparks[0], this.quarters.flame[0]].map((t) => this.sprite(t, 0xffffff));
    group.add(...sprites);
    group.add(new THREE.Mesh(this.unitPlane, this.ringMat(0xffffff)));
    group.position.set(0, 0, -5);
    this.scene.add(group);
    try { this.renderer.compile(this.scene, this.camera); this.renderer.render(this.scene, this.camera); } catch { /* best effort */ }
    this.scene.remove(group);
    for (const sp of sprites) { group.remove(sp); this.spritePool.push(sp); }
  }

  // ---------------------------------------------------------------- track
  // YARG's default track (Track.mat): a near-black base (Layer 1, 0.059 grey), a faint scrolling small
  // pattern (Layer 2, 0.29 grey at 15%), grey side patterns along both edges (Layer 4, 0.33 grey), the
  // fade texture at the far end, and the star power texture tinting it while star power is on.
  // Track trim strips run along the outside edges.
  buildTrack() {
    // (Everything this adds to the scene is kept in trackParts, so a new highway length replaces it all.)
    const had = new Set(this.scene.children), win = this.windowBand?.visible;
    this.buildTrackParts();
    this.trackParts = this.scene.children.filter((o) => !had.has(o));
    if (win) this.windowBand.visible = true;
  }
  // The gameplay theme's highway colours (themes.js), or null for YARG's own greys and trim strip.
  colorTrack() {
    const u = this.trackUniforms, t = this.trackLook, grey = (v) => [v, v, v];
    u.uBase.value.fromArray(t?.base ?? grey(0.059));
    u.uSmallC.value.fromArray(t?.edge ?? grey(0.294));
    u.uSideC.value.fromArray(t?.edge ?? grey(0.33));
    u.uLine.value.fromArray(t ? t.edge.map((v) => v * 0.35) : grey(0.06));
    u.uRail.value.fromArray(t?.rail ?? grey(1)); u.uRail2.value.fromArray(t?.rail2 ?? grey(1));
    u.uThemed.value = t ? 1 : 0;
  }
  dropTrack() {
    for (const o of this.trackParts || []) {
      this.scene.remove(o);
      o.traverse((m) => { if (m.geometry && m.geometry !== this.unitPlaneFlat) m.geometry.dispose(); if (m.material) m.material.map?.dispose?.(), m.material.dispose(); });
    }
    this.trackParts = [];
  }
  buildTrackParts() {
    // It starts this far behind the frets, enough to reach the bottom of an upright screen too.
    const near = 6, len = this.trackLen + 0.8 + near;
    const width = TRACK_W + TRIM_W * 2;
    const g = new THREE.PlaneGeometry(width, len, 1, 1);
    g.rotateX(-Math.PI / 2);
    g.translate(0, 0, -len / 2 + near);   // starts behind the frets so the strike area sits on the track
    this.trackUniforms = {
      uScroll: { value: 0 }, uSP: { value: 0 }, uLen: { value: len }, uWidth: { value: width }, uNear: { value: near },
      uBase: { value: new THREE.Vector3() }, uSmallC: { value: new THREE.Vector3() }, uSideC: { value: new THREE.Vector3() }, uLine: { value: new THREE.Vector3() },
      uRail: { value: new THREE.Vector3() }, uRail2: { value: new THREE.Vector3() }, uThemed: { value: 0 },
      uSide: { value: this.tex.side }, uSmall: { value: this.tex.small }, uFade: { value: this.tex.fade },
      uSPTex: { value: this.tex.spTrack }, uTrim: { value: this.tex.trim },
      uTrackW: { value: TRACK_W }, uTrimW: { value: TRIM_W }, uLaneW: { value: LANE_W },
    };
    this.colorTrack();
    const mat = new THREE.ShaderMaterial({
      uniforms: this.trackUniforms,
      transparent: true,
      depthWrite: false,
      vertexShader: `varying vec2 vUv; void main(){ vUv = uv; gl_Position = projectionMatrix * modelViewMatrix * vec4(position,1.0); }`,
      fragmentShader: `
        uniform float uScroll, uSP, uLen, uWidth, uNear, uTrackW, uTrimW, uLaneW;
        uniform vec3 uBase, uSmallC, uSideC, uLine, uRail, uRail2; uniform float uThemed;
        uniform sampler2D uSide, uSmall, uFade, uSPTex, uTrim; varying vec2 vUv;
        void main(){
          float x = (vUv.x - 0.5) * uWidth;                 // world x
          float d = vUv.y * uLen - uNear;                   // distance down the track from the strike line
          float hw = uTrackW * 0.5;
          vec3 col = uBase;                           // Layer 1
          float small = texture2D(uSmall, vec2(vUv.x * 3.0, (d + uScroll * 0.9) / 3.0)).r;
          col = mix(col, uSmallC, small * 0.149);       // Layer 2 (parallax 0.9)
          // Layer 4: side pattern, one band per edge
          float sx = (abs(x) - (hw - 0.55)) / 0.55;
          if (sx > 0.0 && sx < 1.0) {
            float side = texture2D(uSide, vec2(x < 0.0 ? sx * 0.5 : 1.0 - sx * 0.5, (d + uScroll) / 2.2)).r;
            col = mix(col, uSideC, side * 0.55);
          }
          // faint lane dividers
          float lx = abs(fract(x / uLaneW + 0.5) - 0.5) * uLaneW;
          if (abs(x) < hw - 0.02) col += (1.0 - smoothstep(0.0, 0.025, lx)) * uLine;
          // star power: blue tint, strongest near the frets (YARG's Starpower texture)
          float spMask = texture2D(uSPTex, vec2(0.5, clamp(1.0 - d / ((uLen - uNear + 3.2) * 0.75), 0.0, 1.0))).r;
          col = mix(col, col * vec3(0.4, 1.0, 1.4) + vec3(0.0, 0.10, 0.18) * (0.4 + spMask), uSP);
          // trim strips outside the playing area
          if (abs(x) > hw) {
            float tx = clamp((abs(x) - hw) / uTrimW, 0.0, 1.0);
            vec3 rail = mix(uRail, uRail2, clamp(d / (uLen - uNear), 0.0, 1.0)) * (0.75 + 0.5 * sin(tx * 3.1416));
            vec3 trim = texture2D(uTrim, vec2(tx, 0.5)).rgb;
            col = mix(mix(trim * 0.75, rail, uThemed), trim * vec3(0.45, 0.95, 1.1), uSP);
          }
          // far-end fade (YARG's fade texture)
          float a = 1.0 - smoothstep(0.55, 0.98, d / (uLen - uNear));
          gl_FragColor = vec4(col, a);
        }`,
    });
    this.track = new THREE.Mesh(g, mat);
    this.track.renderOrder = -2;
    this.scene.add(this.track);
    this.track.matrixAutoUpdate = false; this.track.updateMatrix();

    // Hit window: YARG draws a faint white band where notes can be hit (HitWindow.mat, ~5% white).
    const hw = new THREE.Mesh(new THREE.PlaneGeometry(TRACK_W, 0.9),
      new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, opacity: 0.05, depthWrite: false }));
    hw.rotation.x = -Math.PI / 2;
    hw.position.set(0, 0.004, 0);
    hw.renderOrder = -1;
    this.scene.add(hw);
    hw.matrixAutoUpdate = false; hw.updateMatrix();
    this.hitWindow = hw;
    this.strumFlash = 0;

    // Hit window display (Settings → Show hit window, like Clone Hero's): the stretch of highway where a
    // note can still be hit, from the engine's own window, so it grows and shrinks with note speed.
    this.windowBand = new THREE.Group();
    const bandMat = new THREE.MeshBasicMaterial({ color: 0x9fd4ff, transparent: true, opacity: 0.16, depthWrite: false });
    const edgeMat = new THREE.MeshBasicMaterial({ color: 0xcfe9ff, transparent: true, opacity: 0.75, depthWrite: false });
    this.bandFill = new THREE.Mesh(this.unitPlaneFlat ??= new THREE.PlaneGeometry(1, 1).rotateX(-Math.PI / 2), bandMat);
    this.bandEarly = new THREE.Mesh(this.unitPlaneFlat, edgeMat);
    this.bandLate = new THREE.Mesh(this.unitPlaneFlat, edgeMat);
    for (const m of [this.bandFill, this.bandEarly, this.bandLate]) { m.renderOrder = -1; this.windowBand.add(m); }
    this.windowBand.position.y = 0.007;
    this.windowBand.visible = false;
    this.windowEarly = 0; this.windowLate = 0;
    this.scene.add(this.windowBand);

    this.buildStrikeArea();
  }

  // Star power bar across the track in front of the frets, and the multiplier badge below it,
  // where YARG puts them (BaseVisual: "Starpower Bar" and the combo meter "Face").
  buildStrikeArea() {
    // Star power bar: dark slot with a chrome frame, filled from the left in cyan.
    const barW = TRACK_W - 0.3, barD = 0.12, z = 0.66;
    const frame = new THREE.Mesh(new THREE.PlaneGeometry(barW + 0.05, barD + 0.05),
      new THREE.MeshBasicMaterial({ color: 0x3a4352, transparent: true, opacity: 0.9, depthWrite: false }));
    frame.rotation.x = -Math.PI / 2;
    frame.position.set(0, 0.006, z);
    const slot = new THREE.Mesh(new THREE.PlaneGeometry(barW, barD),
      new THREE.MeshBasicMaterial({ color: 0x05070b, depthWrite: false, transparent: true }));
    slot.rotation.x = -Math.PI / 2;
    slot.position.set(0, 0.008, z);
    const fillGeo = new THREE.PlaneGeometry(1, barD);
    fillGeo.translate(0.5, 0, 0);                         // grows from its left edge
    this.spFill = new THREE.Mesh(fillGeo, new THREE.MeshBasicMaterial({ color: 0x3fc8ff, transparent: true, depthWrite: false }));
    this.spFill.rotation.x = -Math.PI / 2;
    this.spFill.position.set(-barW / 2, 0.01, z);
    this.spFill.scale.x = 0.0001;
    this.spBarW = barW;
    for (const m of [frame, slot, this.spFill]) { m.renderOrder = -1; this.scene.add(m); }
    for (const m of [frame, slot]) { m.matrixAutoUpdate = false; m.updateMatrix(); }

    // Multiplier badge: YARG's combo meter textures drawn into a canvas, standing beside the highway
    // at the strike line (left side) so it never covers the frets or notes.
    this.comboCanvas = document.createElement("canvas");
    this.comboCanvas.width = this.comboCanvas.height = 256;
    this.comboTex = new THREE.CanvasTexture(this.comboCanvas);
    this.comboTex.colorSpace = THREE.SRGBColorSpace;
    const face = new THREE.Mesh(new THREE.PlaneGeometry(1.3, 1.3),
      new THREE.MeshBasicMaterial({ map: this.comboTex, transparent: true, depthWrite: false }));
    face.position.set(-(TRACK_W / 2 + TRIM_W + 1.05), 0.65, 0.2);
    face.rotation.x = -22 * Math.PI / 180;                // faces the camera
    this.scene.add(face);
    face.matrixAutoUpdate = false; face.updateMatrix();
    this.comboFace = face;
    this.setCombo(0, 1, 4, false);
  }

  // Star power amount (0..1); "on" while it's deployed.
  setMeter(amount, on) {
    this.spAmount = amount;
    this.spFill.scale.x = Math.max(0.0001, amount) * this.spBarW;
    this.spFill.material.color.set(on ? 0x9ff3ff : amount >= 0.5 ? 0x3fc8ff : 0x1f7fbf);
  }

  // Redraws the multiplier badge: YARG's combo meter background, the fill ring (one tenth per note
  // toward the next multiplier) and the multiplier number.
  setCombo(combo, mult, maxMult, sp) {
    const key = `${combo % 10}|${mult}|${sp}|${maxMult}`;
    if (key === this.comboKey) return;
    this.comboKey = key;
    const c = this.comboCanvas.getContext("2d"), W = 256;
    c.clearRect(0, 0, W, W);
    c.drawImage(this.tex.comboBg.image, 0, 0, W, W);
    const fill = mult >= maxMult ? 1 : (combo % 10) / 10;
    const colors = ["#ff9a2b", "#ff9a2b", "#2fdc4a", "#c46bff", "#ffd83b", "#ffd83b"];
    c.strokeStyle = sp ? "#5fe8ff" : colors[Math.min(mult - 1, colors.length - 1)];
    c.lineWidth = 16;
    c.lineCap = "butt";
    for (let s = 0; s < Math.round(fill * 10); s++) {
      const a0 = -Math.PI / 2 + (s / 10) * Math.PI * 2 + 0.05;
      c.beginPath(); c.arc(W / 2, W / 2, W * 0.4, a0, a0 + (Math.PI * 2) / 10 - 0.1); c.stroke();
    }
    c.font = "bold 84px 'Arial Black', Verdana, sans-serif";
    c.textAlign = "center"; c.textBaseline = "middle";
    c.fillStyle = sp ? "#bff6ff" : "#ffffff";
    c.shadowColor = "#000"; c.shadowBlur = 8;
    c.fillText(`${mult}x`, W / 2, W / 2 + 4);
    c.shadowBlur = 0;
    this.comboTex.needsUpdate = true;
  }

  // ---------------------------------------------------------------- frets
  // YARG's round frets: a coloured ring lying on the highway (base) and a cap on top of it whose
  // coloured dome and inner disc face the camera. The cap moves like YARG's Circular fret animations:
  // idle on the ring, pressed slightly down while held, jumps up on a hit and falls back over 0.1 s,
  // and stays up while a sustain is held. The inner disc glows in the lane colour while held.
  buildFrets() {
    this.frets = [];
    const s = GEM_W * 1.02 / 56;
    const darkMat = new THREE.MeshStandardMaterial({ color: 0x14171e, roughness: 0.6, metalness: 0.4 });
    const dark = () => darkMat;
    for (let lane = 0; lane < LANES; lane++) {
      const color = new THREE.Color(this.laneColors[lane]);
      const group = new THREE.Group();
      const ring = new THREE.MeshStandardMaterial({ color, roughness: 0.35, metalness: 0.3, emissive: color, emissiveIntensity: 0.35 });
      const baseMats = this.geo.fretBase.materialNames.map((n) => /color/i.test(n) ? ring : dark());
      const base = new THREE.Mesh(...mergeByMaterial(this.geo.fretBase.geometry, baseMats));

      const dome = new THREE.MeshStandardMaterial({ color, roughness: 0.3, metalness: 0.25, emissive: color, emissiveIntensity: 0.15 });
      const rim = new THREE.MeshStandardMaterial({ color: color.clone().multiplyScalar(0.55), roughness: 0.4, metalness: 0.5 });
      // Silver inner disc (like Clone Hero's frets) that lights up in the lane colour when held.
      const inner = new THREE.MeshStandardMaterial({ color: 0xc9d1dc, roughness: 0.22, metalness: 0.9, emissive: color, emissiveIntensity: 0 });
      // Sides of the cap and the column under it: one lane-coloured piece.
      const side = new THREE.MeshStandardMaterial({ color: color.clone().multiplyScalar(0.75), roughness: 0.3, metalness: 0.55, emissive: color, emissiveIntensity: 0.25 });
      const topMats = this.geo.fretTop.materialNames.map((n) => {
        const k = n.toLowerCase();
        if (k.includes("color")) return dome;   // coloured dome around the disc
        if (k.includes("tap")) return inner;    // inner disc: lights up while held
        if (k.includes("bottom")) return side;  // ring under the dome: same piece as the column
        return side;                            // cylinder sides
      });
      const top = new THREE.Mesh(...mergeByMaterial(this.geo.fretTop.geometry, topMats));
      top.scale.y = FRET_FLAT;
      group.add(base, top);
      group.scale.setScalar(s);
      group.position.set(laneX(lane), 0, 0);
      this.scene.add(group);
      this.frets.push({ group, top, base, dome, inner, ring, side, color, flash: 0, pop: 0, holdFlame: false });
    }
    // Resting heights in the fret's own units.
    this.fretIdleY = 0.6;
    this.fretPressY = -0.9;
    // Gems pass just over a resting cap.
    const box = new THREE.Box3().setFromObject(this.frets[0].group);
    this.gemY = box.max.y + this.fretIdleY * s + 0.02;
    // Tilted back toward the camera, and lifted so the front of the ring doesn't sink into the highway.
    this.fretLift = Math.sin(FRET_TILT) * (box.max.z - box.min.z) / 2;
    for (const f of this.frets) { f.group.rotation.x = FRET_TILT; f.group.position.y = this.fretLift; }
    this.gemY += this.fretLift;
    // The strike line under the frets rises with them, so it stays centred on the fret row.
    this.hitWindow.position.y = 0.004 + this.fretLift; this.hitWindow.updateMatrix();
    // A solid column under each cap, so a rising fret is one cylinder pushing up out of its ring
    // rather than a disc floating over a gap.
    const tg = this.geo.fretTop.geometry, bg = this.geo.fretBase.geometry;
    if (!tg.boundingBox) tg.computeBoundingBox();
    if (!bg.boundingBox) bg.computeBoundingBox();
    const capW = tg.boundingBox.max.x - tg.boundingBox.min.x, capD = tg.boundingBox.max.z - tg.boundingBox.min.z;
    const ringW = bg.boundingBox.max.x - bg.boundingBox.min.x;
    // The column runs up to the cap's widest edge (its lower lip), so no sliver of the cap's underside
    // shows between them.
    const tp = tg.attributes.position;
    let maxR = 0, lipY = Infinity;
    for (let i = 0; i < tp.count; i++) maxR = Math.max(maxR, Math.hypot(tp.getX(i), tp.getZ(i)));
    for (let i = 0; i < tp.count; i++) if (Math.hypot(tp.getX(i), tp.getZ(i)) >= maxR * 0.98) lipY = Math.min(lipY, tp.getY(i));
    this.capOverlap = (lipY - tg.boundingBox.min.y) * FRET_FLAT + 0.01;
    const rTop = capW / 2 * 0.985, rBottom = Math.min(ringW / 2 * 0.9, rTop * 1.12);
    const column = new THREE.CylinderGeometry(rTop, rBottom, 1, 48, 1, true);
    column.translate(0, 0.5, 0);                         // grows up from its base
    column.scale(1, 1, capD / capW);                     // the cap is oval, so is the column
    for (const f of this.frets) {
      f.column = new THREE.Mesh(column, f.side);
      f.columnMat = f.side;
      f.column.scale.y = 0.001;
      f.group.add(f.column);
    }
  }

  // A fret jumps up (a hit) and falls back down.
  pop(lane) { if (this.frets?.[lane]) this.frets[lane].pop = 1; }

  // ---------------------------------------------------------------- materials
  buildMaterials() {
    const T = this.tex;
    // One material set per lane and per look, shared by every gem of that kind.
    // Clone Hero-style gems: crisp and metallic. They differ by the cap and centre, not the shape:
    //   strum: glossy coloured body, black ring, silver cap, thin silver rim at the base
    //   HOPO:  the same with a white cap and white ring
    //   tap:   a dark-tinted body with a glowing coloured centre and a coloured rim
    const make = (laneColor, kind) => {
      const c = new THREE.Color(laneColor);
      const metal = (map, tint = 0xffffff) => new THREE.MeshStandardMaterial({ map, color: tint, roughness: 0.22, metalness: 0.65 });
      const body = (col, intensity) => new THREE.MeshStandardMaterial({ color: col, roughness: 0.24, metalness: 0.35, emissive: col, emissiveIntensity: intensity });
      const black = () => new THREE.MeshStandardMaterial({ color: 0x0b0c10, roughness: 0.3, metalness: 0.5 });
      const rim = () => new THREE.MeshStandardMaterial({ color: 0xdfe6ee, roughness: 0.25, metalness: 0.7 });
      const glow = (col) => new THREE.MeshBasicMaterial({ color: col });
      switch (kind) {
        case "strum": return { Top: metal(T.note), Color: body(c, 0.32), Indicator: black(), Bottom: rim() };
        case "hopo": return {
          Top: new THREE.MeshStandardMaterial({ map: T.note, color: 0xffffff, roughness: 0.2, metalness: 0.15, emissive: 0xffffff, emissiveIntensity: 0.7 }),
          Color: body(c, 0.45), Indicator: glow(0xffffff), Bottom: rim(),
        };
        case "tap": return {
          Top: glow(c.clone().lerp(new THREE.Color(0xffffff), 0.2)),
          Color: body(c.clone().multiplyScalar(0.3), 0.15), Indicator: black(), Bottom: glow(c),
        };
        default: return null;
      }
    };
    this.mats = {};
    for (const look of ["normal", "sp"]) {
      for (let lane = 0; lane < LANES; lane++) {
        const col = look === "sp" ? SP_COLOR : this.laneColors[lane];
        for (const kind of ["strum", "hopo", "tap"]) this.mats[`${look}:${kind}:${lane}`] = this.matArray(this.geo.note, make(col, kind));
        // Star-shaped gems for star power phrases
        const c = new THREE.Color(col);
        // Order matters: "SP_Note_Highlight_Color" must match Highlight before Color.
        const starSet = {
          Highlight: new THREE.MeshStandardMaterial({ color: SP_PHRASE_TINT, emissive: 0x9fefff, emissiveIntensity: 0.6 }),
          Top: new THREE.MeshStandardMaterial({ map: T.star, color: 0xffffff, roughness: 0.25, metalness: 0.5 }),
          Color: new THREE.MeshStandardMaterial({ color: c, roughness: 0.3, emissive: c, emissiveIntensity: 0.45 }),
          Indicator: new THREE.MeshStandardMaterial({ color: 0x14161c, roughness: 0.6 }),
          Bottom: new THREE.MeshStandardMaterial({ color: 0x1b1f28, roughness: 0.6 }),
        };
        // Star gems follow the same rules as round ones: HOPOs get a white cap and outline, taps a
        // dark-tinted body with a glowing coloured centre and a coloured outline.
        for (const kind of ["strum", "hopo", "tap"]) {
          const set = { ...starSet };
          if (kind === "hopo") {
            set.Top = new THREE.MeshStandardMaterial({ map: T.star, color: 0xffffff, roughness: 0.2, metalness: 0.15, emissive: 0xffffff, emissiveIntensity: 0.7 });
            set.Indicator = new THREE.MeshBasicMaterial({ color: 0xffffff }); set.Bottom = set.Indicator;
          }
          if (kind === "tap") {
            const dim = c.clone().multiplyScalar(0.3);
            set.Top = new THREE.MeshBasicMaterial({ color: c.clone().lerp(new THREE.Color(0xffffff), 0.2) });
            set.Color = new THREE.MeshStandardMaterial({ color: dim, roughness: 0.24, metalness: 0.35, emissive: dim, emissiveIntensity: 0.15 });
            set.Indicator = new THREE.MeshStandardMaterial({ color: 0x0b0c10, roughness: 0.3, metalness: 0.5 });
            set.Bottom = new THREE.MeshBasicMaterial({ color: c });
            set.Highlight = set.Bottom;
          }
          this.mats[`${look}:star-${kind}:${lane}`] = this.matArray(this.geo.starNote, set);
        }
      }
      const oc = new THREE.Color(look === "sp" ? SP_COLOR : OPEN_COLOR);
      for (const kind of ["strum", "hopo"]) {
        this.mats[`${look}:open-${kind}`] = this.matArray(this.geo.openNote, {
          Color: new THREE.MeshStandardMaterial({ color: oc, emissive: oc, emissiveIntensity: kind === "hopo" ? 0.8 : 0.4, roughness: 0.3 }),
          Indicator: kind === "hopo" ? new THREE.MeshBasicMaterial({ color: 0xffffff }) : new THREE.MeshStandardMaterial({ color: 0x14161c }),
          Bottom: new THREE.MeshStandardMaterial({ map: T.open, color: 0xffffff, roughness: 0.3, metalness: 0.5 }),
        });
      }
    }
    this.missedMat = new THREE.MeshStandardMaterial({ color: 0x3a4152, roughness: 0.7 });
    // Sustain tails: a solid bar in the lane colour, darker at the edges and brightest down the middle,
    // so a held note reads clearly against a normal one. Brighter while it's being held.
    const gc = document.createElement("canvas");
    gc.width = 64; gc.height = 1;
    const gx = gc.getContext("2d");
    const grad = gx.createLinearGradient(0, 0, 64, 0);
    grad.addColorStop(0, "#4a4a4a"); grad.addColorStop(0.18, "#bdbdbd"); grad.addColorStop(0.42, "#ffffff");
    grad.addColorStop(0.58, "#ffffff"); grad.addColorStop(0.82, "#bdbdbd"); grad.addColorStop(1, "#4a4a4a");
    gx.fillStyle = grad; gx.fillRect(0, 0, 64, 1);
    const tailTex = new THREE.CanvasTexture(gc);
    tailTex.colorSpace = THREE.SRGBColorSpace;
    this.tailMat = (color, glow) => new THREE.MeshBasicMaterial({
      map: tailTex, color: glow ? new THREE.Color(color).lerp(new THREE.Color(0xffffff), 0.35) : color,
      transparent: true, opacity: glow ? 1 : 0.92, depthWrite: false,
    });
    // Dark border under each sustain tail so it reads as a solid bar on the highway (Clone Hero style).
    this.tailBackMat = new THREE.MeshBasicMaterial({ color: 0x000000, transparent: true, opacity: 0.6, depthWrite: false });
    this.tailMats = {};
    // Whammy on a held sustain: the tail ripples like a plucked string, the ripples running up the highway,
    // and widens. The same uniforms drive every whammy material (and its dark border, so the two stay together).
    this.whammyU = { uTime: { value: 0 }, uWhammy: { value: 0 } };
    this.wavy = (mat) => {
      mat.onBeforeCompile = (sh) => {
        Object.assign(sh.uniforms, this.whammyU);
        sh.vertexShader = "uniform float uTime;\nuniform float uWhammy;\n" + sh.vertexShader.replace("#include <begin_vertex>", `#include <begin_vertex>
          float sx = length(modelMatrix[0].xyz), sy = length(modelMatrix[1].xyz);
          float along = (position.y + 0.5) * sy;   // distance up the tail from the strike line
          transformed.x += sin(along * 4.2 - uTime * 22.0) * uWhammy * 0.075 / max(sx, 0.001);`);
      };
      mat.customProgramCacheKey = () => "tail-whammy";
      return mat;
    };
    this.tailBackWhammyMat = this.wavy(this.tailBackMat.clone());
    this.whammyAmt = 0;      // 0..1, eased toward 1 while the bar moves
    this.whammyUntil = 0;
    this.whammyKey = false;  // the keyboard's whammy key is down (its repeats start too late to keep the ripple going)
  }

  // Map a model's material slots (by name) onto a set like { Top, Color, Indicator, Bottom }.
  matArray(model, set) {
    return model.materialNames.map((name) => {
      for (const [key, mat] of Object.entries(set)) if (mat && name.toLowerCase().includes(key.toLowerCase())) return mat;
      return set.Bottom || set.Color;
    });
  }

  tailMaterial(lane, look) {
    const key = `${lane}:${look}`;
    if (!this.tailMats[key]) {
      // "whammy": held and whammied (wavy); "whammysp": a star power sustain being whammied, in the star
      // power colour to show it's filling the meter.
      const color = look === "missed" ? 0x3a4152 : look === "sp" || look === "whammysp" ? SP_COLOR : lane === -1 ? OPEN_COLOR : this.laneColors[lane];
      const m = this.tailMat(color, look === "held" || look === "whammy" || look === "whammysp");
      this.tailMats[key] = look.startsWith("whammy") ? this.wavy(m) : m;
    }
    return this.tailMats[key];
  }

  // ---------------------------------------------------------------- chart
  // codas: Game.Codas() — the Big Rock Endings ([count, start, end, ..., one flag per note]).
  setChart(notes, beats, codas = null) {
    for (const v of this.live.values()) this.disposeNote(v);
    this.live.clear();
    this.notes = notes;
    this.beats = beats;
    const k = codas?.length ? codas[0] | 0 : 0;
    this.codas = [];
    for (let i = 0; i < k; i++) this.codas.push([codas[1 + i * 2], codas[2 + i * 2]]);
    this.breNote = k ? codas.subarray(1 + k * 2) : null;
    this.codaLastHit = new Array(LANES).fill(-Infinity);
    this.codaFlash = new Array(LANES).fill(0);
    this.codaActive = false;
    this.state = new Uint8Array(notes.length / NOTE_STRIDE);
    this.held = new Uint8Array(notes.length / NOTE_STRIDE);
    this.first = 0;
    this.beatIndex = this.lineFirst = 0;
    this.spActive = false;
    this.effects.forEach((e) => this.release(e.obj));
    this.effects = [];
    for (const f of this.frets || []) { f.holdFlame = false; f.pop = 0; f.flash = 0; }
  }

  // A star power phrase was lost (a note of it missed): its notes, drawn or not yet, become normal notes.
  // flags: the engine's star flag per note (Game.StarFlags).
  syncStars(flags) {
    for (let i = 0; i < flags.length; i++) {
      const o = i * NOTE_STRIDE + 4;
      if (this.notes[o] === 1 && !flags[i]) {
        this.notes[o] = 0;
        const entry = this.live.get(i);
        if (entry) entry.isStar = false;
      }
    }
  }

  // Shows the hit window ([early, late] seconds) on the highway, or hides it (null).
  setHitWindow(win) {
    this.windowBand.visible = !!win;
    if (win) [this.windowEarly, this.windowLate] = win;
  }

  // Settings → Customize, applied at once: the lane colours and the highway's length.
  setLook({ colors = this.laneColors, trackLength = this.trackLen, track = this.trackLook } = {}) {
    if (track !== this.trackLook) { this.trackLook = track; this.colorTrack(); }
    const recolor = colors.some((c, i) => c !== this.laneColors[i]);
    if (trackLength !== this.trackLen) {
      this.trackLen = trackLength;
      this.dropTrack();
      this.buildTrack();
      this.sizeDirty = true;   // (places the multiplier badge again)
    }
    if (recolor) {
      this.laneColors = colors.slice(0, LANES);
      for (const b of this.buckets.values()) { this.scene.remove(b.mesh); b.mesh.dispose(); }
      this.buckets.clear();
      for (const f of this.frets) this.scene.remove(f.group);
      this.buildFrets();
      this.buildMaterials();
      for (const v of this.live.values()) this.disposeNote(v);   // tails come back in the new colours
      this.live.clear();
      this.warmUp();
    }
  }

  // Where each lane's fret is on screen (CSS pixels from the canvas's top-left), for touch controls:
  // [{ x, y }] for lanes 0..4 (lefty included), y at the frets.
  fretsOnScreen() {
    const w = this.cssW, h = this.cssH, v = new THREE.Vector3();
    this.camera.updateMatrixWorld();
    return Array.from({ length: LANES }, (_, lane) => {
      v.set(laneX(lane), this.fretIdleY ?? 0.6, 0).project(this.camera);
      return { x: (v.x + 1) / 2 * w, y: (1 - v.y) / 2 * h };
    });
  }

  get flip() { return flip; }

  // Lefty flip: mirrors the lanes (frets and notes), not the rest of the scene.
  setLefty(on) {
    flip = on ? -1 : 1;
    (this.frets || []).forEach((f, lane) => { f.group.position.x = laneX(lane); });
  }

  get speed() { return this.trackLen / this.lookAhead; }
  // Seconds of notes on the highway at 1× note speed: notes move as fast per lane at every length.
  get baseLookAhead() { return 1.4 * this.trackLen / 26; }

  // A note entering the far end. Its gems aren't objects of their own: every frame the visible gems are
  // sorted into one instanced mesh per look (see drawGems), so a dense chart is a handful of draw calls.
  spawnNote(i) {
    const o = i * NOTE_STRIDE;
    const mask = this.notes[o + 2], type = this.notes[o + 3], isStar = this.notes[o + 4] === 1, sustain = this.notes[o + 5] === 1;
    const kind = type === 2 ? "tap" : type === 1 ? "hopo" : "strum";
    const look = this.spActive ? "sp" : "normal";
    const open = (mask & OPEN_BIT) !== 0;
    const entry = { tails: [], lanes: [], open, kind, isStar };
    // Under a Big Rock Ending: nothing to play (YARG doesn't spawn these), the coda lanes are drawn instead.
    if (this.breNote?.[i] === 1) { this.live.set(i, entry); return entry; }
    if (open) entry.lanes.push(-1);
    else for (let lane = 0; lane < LANES; lane++) if (mask & (1 << lane)) entry.lanes.push(lane);
    if (sustain) {
      for (const lane of entry.lanes) {
        const w = lane === -1 ? TRACK_W * 0.9 : SUSTAIN_W;
        const tail = new THREE.Mesh(this.tailPlane, this.tailMaterial(lane, look === "sp" ? "sp" : "normal"));
        tail.rotation.x = -Math.PI / 2;
        tail.scale.x = w;
        tail.position.set(lane === -1 ? 0 : laneX(lane), 0.04, 0);
        tail.userData = { lane, w };
        tail.renderOrder = -1;
        if (lane !== -1) {
          const back = new THREE.Mesh(tail.geometry, this.tailBackMat);
          back.scale.x = 1.3;
          back.position.z = -0.01;                // just under the tail (local z is world up)
          back.renderOrder = -1.5;
          tail.add(back);
        }
        this.scene.add(tail);
        entry.tails.push(tail);
      }
    }
    this.live.set(i, entry);
    return entry;
  }

  disposeNote(entry) {
    for (const t of entry.tails) this.scene.remove(t);
  }

  // ---------------------------------------------------------------- instanced gems
  // One InstancedMesh per look (material set), created when first needed. drawGems refills them each frame.
  bucket(key, geo, mats) {
    let b = this.buckets.get(key);
    if (!b) {
      const mesh = new THREE.InstancedMesh(...mergeByMaterial(geo.geometry, mats), 128);
      mesh.frustumCulled = false;
      mesh.count = 0;
      this.scene.add(mesh);
      b = { mesh, n: 0 };
      this.buckets.set(key, b);
    }
    return b;
  }
  gemLook(entry, lane, missed) {
    const geo = entry.open ? this.geo.openNote : entry.isStar ? this.geo.starNote : this.geo.note;
    if (missed) {
      const key = `missed:${entry.open ? "open" : entry.isStar ? "star" : "note"}`;
      this.missedSets ??= {};
      this.missedSets[key] ??= geo.materialNames.map(() => this.missedMat);
      return { key, geo, mats: this.missedSets[key] };
    }
    const look = this.spActive ? "sp" : "normal";
    const key = entry.open ? `${look}:open-${entry.kind === "strum" ? "strum" : "hopo"}` : `${look}:${entry.isStar ? "star-" : ""}${entry.kind}:${lane}`;
    return { key, geo, mats: this.mats[key] };
  }
  addGem(entry, lane, missed, z, spin) {
    const { key, geo, mats } = this.gemLook(entry, lane, missed);
    const b = this.bucket(key, geo, mats);
    if (b.n >= b.mesh.instanceMatrix.count) return;
    const o = this.gemObj;
    if (entry.open) {
      o.position.set(0, this.gemY, z);
      o.rotation.set(0, 0, 0);
      o.scale.set(TRACK_W * 0.96 / 303, GEM_W * 2.2 / 56, GEM_W * 2.2 / 56); // a chunky bar across the lanes
    } else {
      o.position.set(laneX(lane), this.gemY, z);
      o.rotation.set(GEM_TILT, spin, 0);                                   // spin about its own axis, then tilt
      const w = GEM_W / 56;
      o.scale.set(w, w * GEM_THICK, w);
    }
    o.updateMatrix();
    b.mesh.setMatrixAt(b.n++, o.matrix);
  }

  // ---------------------------------------------------------------- events
  markHit(i, songTime) {
    this.state[i] = 1;
    const entry = this.live.get(i);
    const o = i * NOTE_STRIDE, mask = this.notes[o + 2];
    const lanes = mask & OPEN_BIT ? [0, 1, 2, 3, 4] : [0, 1, 2, 3, 4].filter((l) => mask & (1 << l));
    for (const lane of lanes) this.burst(lane, mask & OPEN_BIT ? OPEN_COLOR : this.spActive ? SP_COLOR : this.laneColors[lane]);
  }

  markMissed(i) {
    this.state[i] = 2;
    const entry = this.live.get(i);
    if (!entry) return;
    for (const t of entry.tails) t.material = this.tailMaterial(t.userData.lane, "missed");
  }

  sustainStart(i) {
    this.held[i] = 1;
    const entry = this.live.get(i);
    if (entry) for (const t of entry.tails) t.material = this.tailMaterial(t.userData.lane, "held");
    const mask = this.notes[i * NOTE_STRIDE + 2];
    for (let lane = 0; lane < LANES; lane++) if (mask & OPEN_BIT || mask & (1 << lane)) this.frets[lane].holdFlame = true;
  }

  // Big Rock Ending: started / ended (the lanes fade out), and a lane hit (lane 0-4, 5 open = all five).
  // Each lane brightens again as its bonus recharges (CodaSection.BONUS_RECHARGE_TIME, 1.5 s).
  codaState(on) { this.codaActive = on; }
  codaHit(lane) {
    const lanes = lane >= LANES ? [0, 1, 2, 3, 4] : [lane];
    for (const l of lanes) {
      const charge = Math.min(1, (this.clock - this.codaLastHit[l]) / 1.5);
      this.codaLastHit[l] = this.clock;
      this.codaFlash[l] = 1;
      this.burst(l, this.laneColors[l], 0.7 + charge * 0.6);
    }
  }
  // Five coloured lanes over the stretch of highway a Big Rock Ending covers (YARG's BRE lanes).
  drawCodas(songTime, speed) {
    if (!this.codaLanes) {
      if (!this.codas?.length) return;
      this.codaLanes = Array.from({ length: LANES }, () => {
        const m = new THREE.Mesh(this.unitPlaneFlat, new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending, fog: false }));
        m.renderOrder = -1; m.position.y = 0.02; m.visible = false;
        this.scene.add(m);
        return m;
      });
    }
    let shown = false;
    for (const [start, end] of this.codas || []) {
      if (start - songTime > this.lookAhead) continue;
      // From the far end of the coda (or of the highway) to its near end (or just past the frets).
      const near = Math.min(0.45, -(start - songTime) * speed), far = Math.max(-(end - songTime) * speed, -this.trackLen * 0.97);
      if (near <= far) continue;
      shown = true;
      for (let lane = 0; lane < LANES; lane++) {
        const m = this.codaLanes[lane];
        const charge = Math.min(1, (this.clock - this.codaLastHit[lane]) / 1.5);
        m.material.color.set(this.laneColors[lane]);
        m.material.opacity = 0.16 + charge * 0.22 + this.codaFlash[lane] * 0.5;
        m.scale.set(LANE_W * 0.94, 1, near - far);
        m.position.set(laneX(lane), 0.02, (near + far) / 2);
        m.visible = true;
      }
      break;
    }
    if (!shown) for (const m of this.codaLanes) m.visible = false;
    for (let lane = 0; lane < LANES; lane++) this.codaFlash[lane] = Math.max(0, this.codaFlash[lane] - this.dtLast * 4);
  }

  // The whammy bar moved (or the whammy key is held): ripples for a moment after each movement.
  whammy() { this.whammyUntil = this.clock + 0.18; }

  sustainEnd(i, finished) {
    this.held[i] = finished ? 3 : 2;
    const entry = this.live.get(i);
    if (entry && !finished) for (const t of entry.tails) {
      t.material = this.tailMaterial(t.userData.lane, "missed");
      t.scale.x = t.userData.w;
      if (t.children[0]) t.children[0].material = this.tailBackMat;
    }
    for (const f of this.frets) f.holdFlame = false;
    for (const [j, e] of this.live) if (this.held[j] === 1) { // keep flames for other held notes
      const mask = this.notes[j * NOTE_STRIDE + 2];
      for (let lane = 0; lane < LANES; lane++) if (mask & OPEN_BIT || mask & (1 << lane)) this.frets[lane].holdFlame = true;
    }
  }

  setStarPower(active) {
    if (active === this.spActive) return;
    this.spActive = active;
    for (const [i, entry] of this.live) {
      if (this.state[i] === 2) continue;
      if (this.held[i] !== 1) for (const t of entry.tails) t.material = this.tailMaterial(t.userData.lane, active ? "sp" : "normal");
    }
  }

  // ---------------------------------------------------------------- effects
  // Sprites and flat rings come from a pool and go back to it, so effects never allocate GPU objects.
  sprite(texture, color, additive = true) {
    let sp = this.spritePool.pop();
    if (!sp) sp = new THREE.Sprite(new THREE.SpriteMaterial({ transparent: true, depthWrite: false }));
    const m = sp.material;
    m.map = texture; m.color.set(color); m.opacity = 1;
    m.blending = additive ? THREE.AdditiveBlending : THREE.NormalBlending;
    sp.scale.set(1, 1, 1); sp.visible = true;
    return sp;
  }
  ringMat(color) {
    return new THREE.MeshBasicMaterial({ map: this.tex.ring, color, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending });
  }
  release(obj) {
    this.scene.remove(obj);
    if (obj.isSprite) this.spritePool.push(obj);
    else if (obj.userData.pool) obj.userData.pool.push(obj);
  }

  addEffect(obj, life, update) {
    this.scene.add(obj);
    this.effects.push({ obj, age: 0, life, update });
  }

  // A strum: the frets you hold shoot up (see pop) and the strike line brightens for a moment.
  strum() { this.strumFlash = 1; }

  // A hit: a bright flash on the fret, a ring that spreads across the track, and a few sparks.
  burst(lane, color, size = 1) {
    const x = laneX(lane), up = this.fretLift + 0.1;   // above the (lifted, tilted) fret cap
    const flash = this.sprite(this.tex.big, color);
    flash.position.set(x, 0.35 + up, 0.02);
    this.addEffect(flash, 0.18, (e, k) => { const s = (0.9 + k * 0.5) * size; flash.scale.set(s, s, 1); flash.material.opacity = 1 - k * k; });
    const core = this.sprite(this.tex.big, 0xffffff);
    core.position.set(x, 0.32 + up, 0.03);
    this.addEffect(core, 0.1, (e, k) => { const s = 0.55 * size * (1 - k * 0.4); core.scale.set(s, s, 1); core.material.opacity = 0.9 * (1 - k); });
    // Flat shockwave ring on the highway around the fret.
    let ring = this.ringPool.pop();
    if (!ring) {
      ring = new THREE.Mesh(this.unitPlane, this.ringMat(0xffffff));
      ring.rotation.x = -Math.PI / 2;
      ring.renderOrder = 1;
      ring.userData.pool = this.ringPool;
    }
    ring.material.color.set(color);
    ring.position.set(x, 0.05, 0);
    this.addEffect(ring, 0.22, (e, k) => { const s = (0.8 + k * 1.1) * size; ring.scale.set(s, s, 1); ring.material.opacity = 0.95 * (1 - k); });
    for (let n = 0; n < (this.lowEffects ? 1 : 3); n++) {
      const spark = this.sprite(this.quarters.sparks[(Math.random() * 4) | 0], color);
      const vx = (Math.random() - 0.5) * 2.2, vy = 1.8 + Math.random() * 1.4;
      spark.position.set(x + (Math.random() - 0.5) * 0.2, 0.3 + up, 0.05);
      this.addEffect(spark, 0.25, (e, k, dt) => {
        spark.position.x += vx * dt; spark.position.y += (vy - 9 * e.age) * dt;
        const s = 0.34 * (1 - k * 0.5) * size; spark.scale.set(s, s, 1); spark.material.opacity = 0.95 * (1 - k);
      });
    }
    this.frets[lane].flash = 1;
    this.frets[lane].pop = 1;
  }

  // One quarter of a 2x2 sprite sheet (made once per quarter at load).
  quarterOf(texture, q) {
    const t = texture.clone();
    t.repeat.set(0.5, 0.5);
    t.offset.set(q & 1 ? 0.5 : 0, q & 2 ? 0.5 : 0);
    t.needsUpdate = true;
    return t;
  }

  flame(lane) {
    const f = this.frets[lane];
    const s = this.sprite(this.quarters.flame[(Math.random() * 4) | 0], this.spActive ? SP_COLOR : f.color.getHex());
    s.position.set(laneX(lane) + (Math.random() - 0.5) * 0.15, 0.25 + this.fretLift + 0.1, 0.05);
    const vy = 0.9 + Math.random() * 0.5;
    this.addEffect(s, 0.22, (e, k, dt) => { s.position.y += vy * dt; const sc = 0.36 * (1 - k * 0.5); s.scale.set(sc, sc * 1.15, 1); s.material.opacity = 0.75 * (1 - k); });
  }

  // ---------------------------------------------------------------- frame
  resize() {
    if (!this.sizeDirty) return;
    this.sizeDirty = false;
    const w = this.cssW, h = this.cssH;
    if (w > 0 && h > 0) {
      this.renderer.setSize(w, h, false);
      this.camera.aspect = w / h;
      // Keep the whole highway in view on tall/narrow screens.
      this.camera.fov = w / h < 1.2 ? CAM_FOV * 1.6 : CAM_FOV;
      this.camera.updateProjectionMatrix();
      // On a phone held upright the highway fills the width, so the badge beside it would be off the
      // screen: it goes in front of the strike line instead, small, under the left frets.
      const f = this.comboFace, tall = w / h < 0.8;
      f.position.set(tall ? -(TRACK_W / 2 - 0.55) : -(TRACK_W / 2 + TRIM_W + 1.05), tall ? 0.05 : 0.65, tall ? 1.45 : 0.2);
      f.rotation.x = tall ? -60 * Math.PI / 180 : -22 * Math.PI / 180;
      f.scale.setScalar(tall ? 0.8 : 1);
      f.updateMatrix();
    }
  }

  // Auto quality: if frames come slower than ~45 of the 60 fps asked for (the phone may ask for fewer) for a while, draw at a lower resolution (down to
  // half); with steady headroom, step back up. Only the 3D canvas changes, the menus stay sharp.
  adaptQuality(dt) {
    if (this.quality !== "auto" || dt <= 0 || dt >= 0.1) return;
    this.frameAvg += (dt - this.frameAvg) * 0.05;
    this.adaptClock += dt;
    const rate = Math.min(60, globalThis.pictureRate || 60, this.drawRate || 60);
    this.goodFor = this.frameAvg < 1 / (rate * 0.9) ? this.goodFor + dt : 0;
    if (this.adaptClock < 1) return;
    this.adaptClock = 0;
    let next = this.ratio;
    if (this.frameAvg > 1 / (rate * 0.7) && this.ratio > 0.5) next = Math.max(0.5, this.ratio * 0.85);
    else if (this.goodFor > 6 && this.ratio < this.maxRatio) { next = Math.min(this.maxRatio, this.ratio * 1.1); this.goodFor = 0; }
    if (next !== this.ratio) {
      this.ratio = next;
      this.renderer.setPixelRatio(next);
      this.sizeDirty = true;
    }
  }

  draw(songTime, dt) {
    this.adaptQuality(dt);
    this.resize();
    this.clock += dt;
    const speed = this.speed;
    // Whammy eases in fast and settles out slower, so a wobbling bar reads as one long ripple.
    const whTarget = this.clock < this.whammyUntil || this.whammyKey ? 1 : 0;
    this.whammyAmt += (whTarget - this.whammyAmt) * Math.min(1, dt * (whTarget ? 14 : 5));
    this.whammyU.uTime.value = this.clock;
    this.whammyU.uWhammy.value = this.whammyAmt;
    this.trackUniforms.uScroll.value = songTime * speed;
    this.trackUniforms.uSP.value += ((this.spActive ? 1 : 0) - this.trackUniforms.uSP.value) * Math.min(1, dt * 6);

    // Beat pulse for the backdrop
    while (this.beatIndex * 2 < this.beats.length && this.beats[this.beatIndex * 2] <= songTime) {
      this.beatPulse = this.beats[this.beatIndex * 2 + 1] === 0 ? 1 : 0.55;
      this.beatIndex++;
    }
    this.beatPulse = Math.max(0, this.beatPulse - dt * 3.5);

    // Beat lines (pooled). Lines behind the strike line are skipped for good (the song only moves forward;
    // a practice loop starts the chart again with setChart).
    let used = 0;
    while (this.lineFirst < this.beats.length && this.beats[this.lineFirst] - songTime < -0.05) this.lineFirst += 2;
    for (let i = this.lineFirst; i < this.beats.length; i += 2) {
      const dtb = this.beats[i] - songTime;
      if (dtb > this.lookAhead) break;
      let line = this.beatPool[used];
      if (!line) {
        line = new THREE.Mesh(new THREE.PlaneGeometry(TRACK_W, 1), new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, depthWrite: false, fog: false }));
        line.rotation.x = -Math.PI / 2;
        line.renderOrder = -1;
        this.scene.add(line);
        this.beatPool.push(line);
      }
      const kind = this.beats[i + 1];
      line.visible = true;
      line.position.set(0, 0.012, -dtb * speed);
      line.scale.y = kind === 0 ? 0.09 : 0.04;
      line.material.opacity = (kind === 0 ? 0.42 : kind === 1 ? 0.18 : 0.08) * (1 - Math.max(0, dtb / this.lookAhead - 0.6) / 0.4);
      used++;
    }
    for (let i = used; i < this.beatPool.length; i++) this.beatPool[i].visible = false;

    // Notes: spawn as they enter the far end, remove once well past the strike line.
    const n = this.state.length;
    while (this.first < n && this.notes[this.first * NOTE_STRIDE + 1] < songTime - 0.6) {
      const e = this.live.get(this.first);
      if (e) { this.disposeNote(e); this.live.delete(this.first); }
      this.first++;
    }
    for (const b of this.buckets.values()) b.n = 0;
    // Gems float above the highway but tails lie on it. Seen from the camera, a gem covers the stretch of
    // track behind it (further away the more it's raised), so a tail starts where the line from the camera
    // through the gem meets the track; otherwise its start pokes out in front of the gem far up the highway.
    const camY = this.camera.position.y, camZ = this.camera.position.z, lift = camY / (camY - this.gemY);
    const underGem = (z) => camZ + (z - camZ) * lift;
    for (let i = this.first; i < n; i++) {
      const o = i * NOTE_STRIDE;
      const time = this.notes[o];
      if (time - songTime > this.lookAhead) break;
      const entry = this.live.get(i) || this.spawnNote(i);
      const zHead = -(time - songTime) * speed;
      // Hit gems vanish; missed ones turn grey and slide on a little past the frets.
      const st = this.state[i];
      if (st !== 1 && !(st === 2 && zHead >= 2.2)) {
        const spin = this.clock * GEM_SPIN + i * 0.7;
        for (const lane of entry.lanes) this.addGem(entry, lane, st === 2, zHead, spin);
      }
      if (entry.tails.length) {
        const end = this.notes[o + 1];
        // A held sustain is eaten at the strike line; otherwise the tail starts at the gem.
        const zStart = underGem(this.held[i] === 1 || (this.state[i] === 1 && this.held[i] !== 2) ? Math.min(zHead, 0) : zHead);
        const zEnd = Math.max(-(end - songTime) * speed, -this.trackLen);
        const len = Math.max(0, zStart - zEnd);
        const held = this.held[i] === 1;
        const wh = held ? this.whammyAmt : 0;
        // Held and whammied: wavy and wider; a star power sustain also turns the star power colour.
        const look = wh > 0.03 ? (entry.isStar ? "whammysp" : "whammy") : held ? "held" : null;
        for (const t of entry.tails) {
          t.visible = len > 0.01 && !(this.held[i] === 3);
          t.scale.y = len;
          t.position.z = zStart - len / 2;
          if (held) {
            t.scale.x = t.userData.w * (1 + Math.sin(this.clock * 40) * 0.12 * (1 - wh) + wh * (0.45 + Math.sin(this.clock * 26) * 0.12));
            if (look && t.material !== this.tailMaterial(t.userData.lane, look)) {
              t.material = this.tailMaterial(t.userData.lane, look);
              const back = t.children[0];
              if (back) back.material = look === "held" ? this.tailBackMat : this.tailBackWhammyMat;
            }
          }
        }
      }
    }

    this.dtLast = dt;
    this.drawCodas(songTime, speed);

    for (const b of this.buckets.values()) {
      b.mesh.count = b.n;
      if (b.n) b.mesh.instanceMatrix.needsUpdate = true;
    }

    // Frets, following YARG's Circular fret animations (idle / pressed / hit / sustained)
    for (let lane = 0; lane < LANES; lane++) {
      const f = this.frets[lane];
      const held = this.pressed[lane];
      const up = FRET_POP_HEIGHT / f.group.scale.y;
      f.pop = Math.max(0, f.pop - dt / FRET_POP_TIME);           // hit: shoot up, hold, settle back
      let y = held ? this.fretPressY : this.fretIdleY;
      if (f.holdFlame) y = this.fretIdleY + up;                  // sustained: stays up
      else if (f.pop > 0) y = Math.max(y, this.fretIdleY + up * Math.min(1, f.pop * 1.8));
      const rate = y > f.top.position.y ? 60 : 22;                // up fast, down a little slower
      f.top.position.y += (y - f.top.position.y) * Math.min(1, dt * rate);
      // The column fills from the ring up to the cap.
      f.column.scale.y = Math.max(0.001, f.top.position.y + this.capOverlap);
      f.columnMat.emissiveIntensity = 0.25 + f.flash * 1.4 + (held ? 0.3 : 0);
      f.flash = Math.max(0, f.flash - dt * 5);
      f.inner.emissiveIntensity = (held ? 1.6 : 0) + f.flash * 1.2;   // inner disc lights while held
      f.dome.emissiveIntensity = (held ? 0.8 : 0.15) + f.flash;
      f.ring.emissiveIntensity = (held ? 0.9 : 0.35) + f.flash * 0.8;
      if (f.holdFlame && Math.random() < dt * (this.lowEffects ? 6 : 14)) this.flame(lane);
    }

    if (this.windowBand.visible) {
      const far = -this.windowEarly * speed, near = this.windowLate * speed;   // early notes are still up the highway
      this.bandFill.scale.set(TRACK_W, 1, near - far);
      this.bandFill.position.z = (far + near) / 2;
      for (const [m, z] of [[this.bandEarly, far], [this.bandLate, near]]) { m.scale.set(TRACK_W, 1, 0.05); m.position.z = z; }
    }
    this.strumFlash = Math.max(0, this.strumFlash - dt * 7);
    this.hitWindow.material.opacity = 0.05 + this.strumFlash * 0.13;

    // Effects (sprites and rings go back to their pools; nothing is created or freed per frame)
    for (let i = this.effects.length - 1; i >= 0; i--) {
      const e = this.effects[i];
      e.age += dt;
      const k = Math.min(1, e.age / e.life);
      e.update(e, k, dt);
      if (k >= 1) { this.release(e.obj); this.effects.splice(i, 1); }
    }

    this.renderer.render(this.scene, this.camera);
  }
}

// A copy of a model whose pieces are regrouped so each distinct material is drawn once (YARG's models
// are split into many pieces that share a few materials; each piece would otherwise be its own draw call).
// Returns [geometry, materials] for new THREE.Mesh / InstancedMesh.
function mergeByMaterial(geometry, materials) {
  const uniq = [], slot = new Map();
  for (const m of materials) if (!slot.has(m)) { slot.set(m, uniq.length); uniq.push(m); }
  const idx = geometry.index.array;
  const parts = uniq.map(() => []);
  for (const g of geometry.groups) parts[slot.get(materials[g.materialIndex] ?? materials[0])].push(idx.subarray(g.start, g.start + g.count));
  const merged = new idx.constructor(parts.reduce((n, list) => n + list.reduce((m, a) => m + a.length, 0), 0));
  const out = geometry.clone();
  out.clearGroups();
  let off = 0;
  parts.forEach((list, k) => {
    const start = off;
    for (const a of list) { merged.set(a, off); off += a.length; }
    if (off > start) out.addGroup(start, off - start, k);
  });
  out.setIndex(new THREE.BufferAttribute(merged, 1));
  return [out, uniq];
}

// models.json → { geometry, materialNames } with groups mapped to material indices.
function decodeModel(m) {
  const f32 = (s) => new Float32Array(Uint8Array.from(atob(s), (c) => c.charCodeAt(0)).buffer);
  const u32 = (s) => new Uint32Array(Uint8Array.from(atob(s), (c) => c.charCodeAt(0)).buffer);
  const mesh = m.meshes[0];
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(f32(mesh.position), 3));
  if (mesh.normal) g.setAttribute("normal", new THREE.BufferAttribute(f32(mesh.normal), 3));
  if (mesh.uv) g.setAttribute("uv", new THREE.BufferAttribute(f32(mesh.uv), 2));
  g.setIndex(new THREE.BufferAttribute(u32(mesh.index), 1));
  for (const [start, count, mi] of mesh.groups) g.addGroup(start, count, mi);
  // Centre the model on its own footprint so the game can position it by lane.
  g.computeBoundingBox();
  const c = g.boundingBox.getCenter(new THREE.Vector3());
  g.translate(-c.x, -g.boundingBox.min.y, -c.z);
  return { geometry: g, materialNames: mesh.materials };
}
