// Valdrada's hand-built NYC landmarks (github.com/mkturkcan/valdrada, MIT), run headless and written as data the runtime
// streamer loads: Content/WarData/ValdradaLandmarks/{index.json,landmarks.bin,t*.png}.
//   VALDRADA=<clone> node vd_landmarks.mjs <out dir>
// needs: npm i three@0.185 @napi-rs/canvas @gltf-transform/core @gltf-transform/extensions meshoptimizer
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { pathToFileURL } from 'node:url';
import { createCanvas, ImageData, Path2D } from '@napi-rs/canvas';
import { NodeIO } from '@gltf-transform/core';
import { ALL_EXTENSIONS } from '@gltf-transform/extensions';
import { MeshoptDecoder, MeshoptSimplifier } from 'meshoptimizer';
import zlib from 'node:zlib';
await MeshoptSimplifier.ready;

const canvas = () => { const c = createCanvas(1, 1); c.style = {}; c.addEventListener = () => {}; return c; };
globalThis.document = { createElement: canvas, createElementNS: canvas, fonts: { load: async () => [], ready: Promise.resolve(), add() {} } };
globalThis.ImageData = ImageData; globalThis.Path2D = Path2D;
globalThis.OffscreenCanvas = class { constructor(w, h) { const c = canvas(); c.width = w; c.height = h; return c; } };
globalThis.self = globalThis;

const SRC = path.join(process.env.VALDRADA || '../valdrada', 'client/src');
const OUT = process.argv[2] || 'ValdradaLandmarks';
const load = (p) => import(pathToFileURL(path.resolve(SRC, p)).href);
const THREE = await import(pathToFileURL(path.resolve('node_modules/three/build/three.module.js')).href).catch(() => import('three'));
const { buildLandmark } = await load('city/landmarks.js');
const { LANDMARKS } = await load('shared/landmarkSpec.js');
const { parseTile, buildingsOf } = await load('world/tiledata.js');
const { project } = await load('shared/geo.js');

const [CX, CZ] = project(-73.9722, 40.7590), GROUND = 3.38;
const HF = 'https://huggingface.co/datasets/mehmetkeremturkcan/valdrada/resolve/v0.7.1/Content/';
const get = async (rel) => {
  const f = path.join('cache', rel);
  if (!fs.existsSync(f)) {
    const r = await fetch(HF + rel);
    if (!r.ok) throw new Error(rel + ' ' + r.status);
    fs.mkdirSync(path.dirname(f), { recursive: true });
    fs.writeFileSync(f, Buffer.from(await r.arrayBuffer()));
  }
  return fs.readFileSync(f);
};
// drawn by the baked core's tower kit already
const BAKED = new Set(['seagram', 'leverHouse', 'citigroup']);

// ---------------------------------------------------------------- the marked footprints
const man = JSON.parse(await get('tiles/manifest.json'));
const want = new Set();
for (const l of LANDMARKS) {
  const [x, z] = project(l.lon, l.lat);
  for (const dx of [-200, 0, 200]) for (const dz of [-200, 0, 200]) {
    const k = Math.floor((x + dx) / 512) + '_' + Math.floor((z + dz) / 512);
    if (man.tiles[k]) want.add(k);
  }
}
const keys = [...want].sort();
for (let i = 0; i < keys.length; i += 12) await Promise.all(keys.slice(i, i + 12).map((k) => get('tiles/' + man.tiles[k].f)));
const byId = new Map(LANDMARKS.map((l) => [l.id, l]));
const hits = [];
for (const k of keys) {
  const buf = await get('tiles/' + man.tiles[k].f);
  const tile = parseTile(buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength));
  const [ox, oz] = tile.header.origin, XZ = tile.S.bldgXZ;
  for (const b of buildingsOf(tile)) {
    const spec = byId.get(Math.abs(b.landmarkId));
    if (!spec || b.len < 3) continue;
    const ring = Array.from({ length: b.len }, (_, i) => [XZ[(b.start + i) * 2] + ox, XZ[(b.start + i) * 2 + 1] + oz]);
    hits.push({ k, b, ring, spec });
  }
}

function ringOBB(pts) {
  let best = null;
  for (let i = 0; i < pts.length; i++) {
    const [x1, z1] = pts[i], [x2, z2] = pts[(i + 1) % pts.length];
    const ang = Math.atan2(z2 - z1, x2 - x1), c = Math.cos(-ang), s = Math.sin(-ang);
    let minX = 1e9, maxX = -1e9, minZ = 1e9, maxZ = -1e9;
    for (const [px, pz] of pts) {
      const rx = px * c - pz * s, rz = px * s + pz * c;
      minX = Math.min(minX, rx); maxX = Math.max(maxX, rx); minZ = Math.min(minZ, rz); maxZ = Math.max(maxZ, rz);
    }
    const area = (maxX - minX) * (maxZ - minZ);
    if (!best || area < best.area) best = { area, ang, minX, maxX, minZ, maxZ };
  }
  const c = Math.cos(best.ang), s = Math.sin(best.ang), mx = (best.minX + best.maxX) / 2, mz = (best.minZ + best.maxZ) / 2;
  let w = best.maxX - best.minX, h = best.maxZ - best.minZ, ang = best.ang;
  const center = [mx * c - mz * s, mx * s + mz * c];
  if (h > w) { [w, h] = [h, w]; ang += Math.PI / 2; }
  return { w, h, ang, center, centerW: center };
}

// ---------------------------------------------------------------- materials
fs.rmSync(OUT, { recursive: true, force: true });
fs.mkdirSync(OUT, { recursive: true });
const texFiles = new Map(), texByObj = new WeakMap(), materials = [], matKeys = new Map();
const lost = new Set();
function texture(t) {
  if (!t || !t.image) return '';
  if (texByObj.has(t)) return texByObj.get(t);
  let img = t.image, png = null;
  try {
    if (img.toBuffer) png = img.toBuffer('image/png');
    else if (img.data && img.width) {
      const c = createCanvas(img.width, img.height), d = new Uint8ClampedArray(img.width * img.height * 4);
      const n = img.data.length / (img.width * img.height), k = img.data instanceof Float32Array ? 255 : 1;
      for (let i = 0; i < img.width * img.height; i++) for (let j = 0; j < 4; j++) d[i * 4 + j] = j < n ? img.data[i * n + j] * k : 255;
      c.getContext('2d').putImageData(new ImageData(d, img.width, img.height), 0, 0);
      png = c.toBuffer('image/png');
    }
  } catch (e) { lost.add(e.message); }
  let name = '';
  if (png) {
    const h = crypto.createHash('sha1').update(png).digest('hex');
    name = texFiles.get(h);
    if (!name) { name = 't' + texFiles.size + '.png'; texFiles.set(h, name); fs.writeFileSync(path.join(OUT, name), png); }
  }
  texByObj.set(t, name);
  return name;
}
function material(m) {
  const d = { tex: texture(m.map), orm: texture(m.roughnessMap || m.metalnessMap),
    rough: +(m.roughness ?? 0.8).toFixed(2), metal: +(m.metalness ?? 0).toFixed(2) };
  const k = JSON.stringify(d);
  if (!matKeys.has(k)) { matKeys.set(k, materials.length); materials.push(d); }
  return matKeys.get(k);
}

// ---------------------------------------------------------------- THREE group -> map-frame buckets (metres)
function collect(root, out) {
  root.updateMatrixWorld(true);
  const visit = (o) => {
    if (!o.visible) return;
    if (o.isLOD) { if (o.levels[0]) visit(o.levels[0].object); return; }
    if (o.isMesh) addMesh(o, out);
    o.children.forEach(visit);
  };
  visit(root);
}
function addMesh(o, out) {
  const g = o.geometry, P = g.attributes.position;
  if (!P) return;
  if (!g.attributes.normal) g.computeVertexNormals();
  const N = g.attributes.normal, UV = g.attributes.uv, C = g.attributes.color;
  const mats = Array.isArray(o.material) ? o.material : [o.material];
  const count = g.index ? g.index.count : P.count;
  const groups = Array.isArray(o.material) && g.groups.length ? g.groups : [{ start: 0, count, materialIndex: 0 }];
  const inst = o.isInstancedMesh ? o.count : 1;
  const M = new THREE.Matrix4(), NM = new THREE.Matrix3(), v = new THREE.Vector3(), n = new THREE.Vector3(), t = new THREE.Vector2();
  const tint = new THREE.Color(), ic = new THREE.Color();
  for (let k = 0; k < inst; k++) {
    M.copy(o.matrixWorld);
    if (o.isInstancedMesh) { const L = new THREE.Matrix4(); o.getMatrixAt(k, L); M.multiply(L); }
    NM.getNormalMatrix(M);
    ic.setRGB(1, 1, 1);
    if (o.isInstancedMesh && o.instanceColor) o.getColorAt(k, ic);
    for (const gr of groups) {
      const m = mats[gr.materialIndex];
      if (!m || !m.visible || (m.transparent && m.opacity < 0.35) || m.blending === THREE.AdditiveBlending) continue;
      if (m.isShaderMaterial || m.isLineBasicMaterial || m.isPointsMaterial) continue;
      const id = material(m);
      const S = out.get(id) || out.set(id, { p: [], n: [], uv: [], c: [], i: [], map: new Map() }).get(id);
      if (m.map) m.map.updateMatrix();
      const remap = new Map(), end = Math.min(count, gr.start + gr.count);
      for (let e = gr.start; e + 2 < end; e += 3) {
        const tri = [0, 1, 2].map((j) => (g.index ? g.index.getX(e + j) : e + j));
        if (!tri.every((a) => Number.isFinite(P.getX(a) + P.getY(a) + P.getZ(a)))) continue;
        for (const a of tri) {
          let idx = remap.get(a);
          if (idx === undefined) {
            idx = S.p.length / 3; remap.set(a, idx);
            v.fromBufferAttribute(P, a).applyMatrix4(M);
            n.fromBufferAttribute(N, a).applyMatrix3(NM).normalize();
            if (!Number.isFinite(n.x + n.y + n.z) || n.lengthSq() < 0.5) n.set(0, 1, 0);
            S.p.push(v.x - CX, v.z - CZ, v.y - GROUND);
            S.n.push(n.x, n.z, n.y);
            t.set(0, 0);
            if (UV) t.fromBufferAttribute(UV, a);
            if (m.map) { t.applyMatrix3(m.map.matrix); if (m.map.flipY) t.y = 1 - t.y; }
            S.uv.push(Number.isFinite(t.x) ? t.x : 0, Number.isFinite(t.y) ? t.y : 0);
            tint.copy(m.color || ic.clone().setRGB(1, 1, 1)).multiply(ic);
            if (C && m.vertexColors) tint.multiply(new THREE.Color().fromBufferAttribute(C, a));
            S.c.push(tint.r, tint.g, tint.b);
          }
          S.i.push(idx);
        }
      }
    }
  }
}

// ---------------------------------------------------------------- run the builders
const index = { materials, landmarks: [], skip: {}, nom64: {}, rings: [] };
const chunks = [];
let off = 0, tris = 0;
const push = (a) => { const b = Buffer.from(a.buffer, a.byteOffset, a.byteLength); chunks.push(b); off += b.length; if (off % 4) { const pad = 4 - (off % 4); chunks.push(Buffer.alloc(pad)); off += pad; } };
// identical corners become one vertex, so the simplifier sees connected surfaces
function weld(S) {
  const ids = new Map(), remap = [], keep = [];
  for (let v = 0; v < S.p.length / 3; v++) {
    const k = [0, 1, 2].map((j) => Math.round(S.p[v * 3 + j] * 200)) + ',' + [0, 1, 2].map((j) => Math.round(S.n[v * 3 + j] * 20)) + ',' +
      Math.round(S.uv[v * 2] * 500) + ',' + Math.round(S.uv[v * 2 + 1] * 500) + ',' + [0, 1, 2].map((j) => Math.round(S.c[v * 3 + j] * 200));
    let id = ids.get(k);
    if (id === undefined) { id = keep.length; ids.set(k, id); keep.push(v); }
    remap.push(id);
  }
  const take = (a, n) => { const o = new Float32Array(keep.length * n); keep.forEach((v, i) => { for (let j = 0; j < n; j++) o[i * n + j] = a[v * n + j]; }); return o; };
  const I = [];
  for (let i = 0; i < S.i.length; i += 3) { const [a, b, c] = [remap[S.i[i]], remap[S.i[i + 1]], remap[S.i[i + 2]]]; if (a !== b && b !== c && a !== c) I.push(a, b, c); }
  return { p: take(S.p, 3), n: take(S.n, 3), uv: take(S.uv, 2), c: take(S.c, 3), i: Uint32Array.from(I) };
}
// mouldings and dentils under 'min' metres across are not worth their triangles
function dropSmall(W, I, min) {
  const par = Int32Array.from({ length: W.p.length / 3 }, (_, i) => i);
  const find = (a) => { while (par[a] !== a) a = par[a] = par[par[a]]; return a; };
  const at = new Map();
  for (const v of I) { const k = Math.round(W.p[v * 3] * 100) + ',' + Math.round(W.p[v * 3 + 1] * 100) + ',' + Math.round(W.p[v * 3 + 2] * 100); const o = at.get(k); if (o === undefined) at.set(k, v); else par[find(v)] = find(o); }
  for (let i = 0; i < I.length; i += 3) { par[find(I[i + 1])] = find(I[i]); par[find(I[i + 2])] = find(I[i]); }
  const box = new Map();
  for (const v of I) { const r = find(v); let b = box.get(r); if (!b) box.set(r, (b = [1e9, 1e9, 1e9, -1e9, -1e9, -1e9])); for (let j = 0; j < 3; j++) { b[j] = Math.min(b[j], W.p[v * 3 + j]); b[j + 3] = Math.max(b[j + 3], W.p[v * 3 + j]); } }
  return I.filter((v, i) => { const b = box.get(find(I[i - (i % 3)])); return Math.max(b[3] - b[0], b[4] - b[1], b[5] - b[2]) >= min; });
}
function simplify(W, error) {
  const nv = W.p.length / 3, A = new Float32Array(nv * 8);
  for (let v = 0; v < nv; v++) { A.set(W.n.subarray(v * 3, v * 3 + 3), v * 8); A.set(W.uv.subarray(v * 2, v * 2 + 2), v * 8 + 3); A.set(W.c.subarray(v * 3, v * 3 + 3), v * 8 + 5); }
  if (W.i.length < 300) return W.i;
  return MeshoptSimplifier.simplifyWithAttributes(W.i, W.p, 3, A, 8, [0.4, 0.4, 0.4, 0.05, 0.05, 0.5, 0.5, 0.5], null, 0, error, ['ErrorAbsolute', 'Prune'])[0];
}
// a level: the vertices its triangles use, as position f32x3, normal i8x4, uv f32x2, colour u8x4 (sqrt of linear), index u32
function level(W, I, mat) {
  const map = new Map(), order = [];
  const J = Uint32Array.from(I, (v) => { let k = map.get(v); if (k === undefined) { k = order.length; map.set(v, k); order.push(v); } return k; });
  const n = order.length, P = new Float32Array(n * 3), N = new Int8Array(n * 4), U = new Float32Array(n * 2), C = new Uint8Array(n * 4);
  order.forEach((v, i) => {
    for (let j = 0; j < 3; j++) { P[i * 3 + j] = Math.round(W.p[v * 3 + j] * 128) / 128; N[i * 4 + j] = Math.round(W.n[v * 3 + j] * 127); C[i * 4 + j] = Math.round(Math.sqrt(Math.min(1, Math.max(0, W.c[v * 3 + j]))) * 255); }
    U[i * 2] = Math.round(W.uv[v * 2] * 1024) / 1024; U[i * 2 + 1] = Math.round(W.uv[v * 2 + 1] * 1024) / 1024;
  });
  const rec = { mat, nv: n, ni: J.length, off };
  push(P); push(N); push(U); push(C); push(J);
  return rec;
}
function emit(key, name, out) {
  const rec = { key, name, lods: [[], []] };
  const lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9];
  for (const [mat, S] of out) {
    if (!S.i.length) continue;
    for (let i = 0; i < S.p.length; i++) { lo[i % 3] = Math.min(lo[i % 3], S.p[i]); hi[i % 3] = Math.max(hi[i % 3], S.p[i]); }
    const W = weld(S);
    [0.16, 1.4].forEach((err, l) => { const I = dropSmall(W, simplify(W, err), [0.45, 3][l]); if (I.length) { rec.lods[l].push(level(W, I, mat)); lodTris[l] += I.length / 3; } });
  }
  if (!rec.lods[0].length) return false;
  if (!rec.lods[1].length) rec.lods.pop();
  rec.lo = lo.map((x) => +x.toFixed(1)); rec.hi = hi.map((x) => +x.toFixed(1));
  rec.tris = rec.lods[0].reduce((s, p) => s + p.ni / 3, 0);
  tris += rec.tris;
  index.landmarks.push(rec);
  return true;
}
const lodTris = [0, 0];

const done = new Map(), failed = [];
for (const { k, b, ring, spec } of hits) {
  if (BAKED.has(spec.key)) continue;
  const cx = ring.reduce((s, p) => s + p[0], 0) / ring.length, cz = ring.reduce((s, p) => s + p[1], 0) / ring.length;
  const local = ring.map(([x, z]) => [x - cx, z - cz]), y0 = b.baseY + 0.4, replace = b.landmarkId > 0;
  let g = null;
  try {
    g = buildLandmark(spec.key, { footprint: local, height: b.height, floors: b.floors, floorH: b.floorH, groundY: y0,
      obb: ringOBB(local), THREE, cx, cz, haLift: 0, padY: y0 });
  } catch (e) { failed.push(spec.key + ': ' + e.message); }
  if (!g && !/^(statueOfLiberty|libertyIslandBuilding)$/.test(spec.key)) continue;   // the extrusion stays
  if (g) {
    g.position.set(cx, y0, cz);
    const out = done.get(spec.key) || done.set(spec.key, { name: spec.name, out: new Map() }).get(spec.key);
    collect(g, out.out);
  }
  if (replace) {
    (index.skip[k] ||= []).push(b.i);
    index.rings.push(ring.flatMap(([x, z]) => [+(x - CX).toFixed(1), +(z - CZ).toFixed(1)]));
  } else (index.nom64[k] ||= []).push(b.i);
}

// the Statue of Liberty: pedestal, fort and island from city/liberty.js; the statue from the release's GLB (CC BY 4.0)
{
  const lib = await load('city/liberty.js');
  const realError = console.warn; console.warn = () => {};   // its own statue fetch has no server here
  const root = lib.buildLiberty(null, {});
  await lib.LIBERTY_READY;
  console.warn = realError;
  await MeshoptDecoder.ready;
  const io = new NodeIO().registerExtensions(ALL_EXTENSIONS).registerDependencies({ 'meshopt.decoder': MeshoptDecoder });
  const doc = await io.readBinary(new Uint8Array(await get('models/landmarks/liberty_statue_l1.glb')));
  const statue = new THREE.Group();
  for (const node of doc.getRoot().listNodes()) {
    for (const prim of node.getMesh()?.listPrimitives() || []) {
      const read = (acc) => { const n = acc.getElementSize(), a = new Float32Array(acc.getCount() * n), e = [];
        for (let i = 0; i < acc.getCount(); i++) { acc.getElement(i, e); a.set(e.slice(0, n), i * n); } return new THREE.BufferAttribute(a, n); };
      const geo = new THREE.BufferGeometry();
      geo.setAttribute('position', read(prim.getAttribute('POSITION')));
      if (prim.getAttribute('NORMAL')) geo.setAttribute('normal', read(prim.getAttribute('NORMAL')));
      if (prim.getAttribute('COLOR_0')) geo.setAttribute('color', read(prim.getAttribute('COLOR_0')));
      geo.setIndex(Array.from(prim.getIndices().getArray()));
      const gold = /gold/.test(prim.getMaterial()?.getName() || '');
      const mesh = new THREE.Mesh(geo, new THREE.MeshStandardMaterial({ color: gold ? 0xd8a93a : 0xffffff, vertexColors: !gold, metalness: gold ? 0.9 : 0.1, roughness: gold ? 0.3 : 0.7 }));
      new THREE.Matrix4().fromArray(node.getWorldMatrix()).decompose(mesh.position, mesh.quaternion, mesh.scale);
      statue.add(mesh);
    }
  }
  const slot = root.getObjectByName('liberty:statue');
  statue.position.y = lib.LIBERTY.base;
  slot.levels.length = 0; slot.clear(); slot.addLevel(statue, 0);
  const out = new Map();
  collect(root, out);
  emit('statueOfLiberty', 'Statue of Liberty', out);
}
for (const [key, { name, out }] of done) emit(key, name, out);

const raw = Buffer.concat(chunks);
index.size = raw.length;
fs.writeFileSync(path.join(OUT, 'landmarks.bin.gz'), zlib.gzipSync(raw, { level: 9 }));
fs.writeFileSync(path.join(OUT, 'index.json'), JSON.stringify(index));
fs.writeFileSync(path.join(OUT, 'NOTICE.md'), `# NYC landmark meshes

Generated by Tools/valdrada/vd_landmarks.mjs from Valdrada (https://github.com/mkturkcan/valdrada, MIT).
The Statue of Liberty's statue is Valdrada's colored version of "Statue Of Liberty Bronze Model" by jerryfisher,
licensed CC BY 4.0, scaled and recolored by Valdrada, simplified again here.
`);
console.log('landmarks', index.landmarks.length, 'triangles', tris, 'materials', materials.length, 'textures', texFiles.size, 'MB', (off / 1e6).toFixed(1), 'lod0/lod1', lodTris);
console.log(index.landmarks.map((l) => l.key + ':' + Math.round(l.tris / 1000) + 'k:' + Math.round(l.hi[2])).join(' '));
if (failed.length) console.log('failed', failed);
if (lost.size) console.log('textures lost', [...lost]);
const missing = [...new Set(LANDMARKS.map((l) => l.key))].filter((k) => !BAKED.has(k) && !index.landmarks.some((l) => l.key === k));
console.log('not drawn', missing.join(' '));
