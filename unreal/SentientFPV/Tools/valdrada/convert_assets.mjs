#!/usr/bin/env node
// Valdrada cache -> UE 5.8 Interchange-ready assets under out/assets/.  usage: node convert_assets.mjs [pbr|vehicles|trees|peds ...]
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { createRequire } from 'node:module';
import { execFileSync } from 'node:child_process';
import { NodeIO } from '@gltf-transform/core';
import { ALL_EXTENSIONS } from '@gltf-transform/extensions';
import { MeshoptDecoder } from 'meshoptimizer';

const ROOT = process.env.FPV_VD_ROOT ? process.env.FPV_VD_ROOT.replaceAll('\\', '/') : path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const CACHE = ROOT + '/cache', OUT = ROOT + '/out/assets';
const SEL = JSON.parse(fs.readFileSync(CACHE + '/selection.json'));
const rd = (p) => fs.readFileSync(CACHE + '/' + p);
const rj = (p) => JSON.parse(rd(p));
const out = (rel, buf) => { const p = OUT + '/' + rel; fs.mkdirSync(path.dirname(p), { recursive: true }); fs.writeFileSync(p, buf); return rel; };

// ---------------------------------------------------------------- PNG + KTX2
const CRC = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = (b) => { let c = -1; for (let i = 0; i < b.length; i++) c = CRC[(c ^ b[i]) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; };
function chunk(type, data) {
  const b = Buffer.alloc(12 + data.length); b.writeUInt32BE(data.length, 0); b.write(type, 4); data.copy(b, 8);
  b.writeUInt32BE(crc(b.subarray(4, 8 + data.length)), 8 + data.length); return b;
}
// img = {w,h,data: RGBA}; writes RGB when fully opaque
function png(img) {
  const { w, h, data } = img;
  let alpha = false; for (let i = 3; i < data.length; i += 4) if (data[i] !== 255) { alpha = true; break; }
  const n = alpha ? 4 : 3, raw = Buffer.alloc((w * n + 1) * h);
  for (let y = 0; y < h; y++) {
    let o = y * (w * n + 1); raw[o++] = 2;   // "Up" filter
    for (let x = 0; x < w; x++) for (let c = 0; c < n; c++) {
      const i = (y * w + x) * 4 + c; raw[o++] = (data[i] - (y ? data[i - w * 4] : 0)) & 255;
    }
  }
  const hdr = Buffer.alloc(13); hdr.writeUInt32BE(w, 0); hdr.writeUInt32BE(h, 4); hdr[8] = 8; hdr[9] = alpha ? 6 : 2;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', hdr), chunk('IDAT', zlib.deflateSync(raw, { level: 6 })), chunk('IEND', Buffer.alloc(0))]);
}
const basisDir = path.join(path.dirname(createRequire(import.meta.url).resolve('three')), '..', 'examples', 'jsm', 'libs', 'basis') + path.sep;
const BASIS = new Function('require', '__dirname', fs.readFileSync(basisDir + 'basis_transcoder.js', 'utf8') + ';return BASIS;')(createRequire(import.meta.url), basisDir);
const basis = await new Promise((res) => BASIS({ wasmBinary: fs.readFileSync(basisDir + 'basis_transcoder.wasm') }).then((m) => { m.initializeBasis(); delete m.then; res(m); }));
function ktx2Open(buf) {
  const f = new basis.KTX2File(new Uint8Array(buf));
  if (!f.isValid() || !f.startTranscoding()) throw new Error('bad KTX2');
  return {
    w: f.getWidth(), h: f.getHeight(), layers: f.getLayers(),
    get(layer = 0) {
      const data = new Uint8Array(f.getImageTranscodedSizeInBytes(0, layer, 0, 13));   // 13 = RGBA32
      if (!f.transcodeImage(data, 0, layer, 0, 13, 0, -1, -1)) throw new Error('transcode failed');
      return { w: this.w, h: this.h, data };
    },
    close() { f.close(); f.delete(); },
  };
}
const ktx2 = (buf) => { const k = ktx2Open(buf), img = k.get(0); k.close(); return img; };
const flipGreen = (img) => { for (let i = 1; i < img.data.length; i += 4) img.data[i] = 255 - img.data[i]; return img; };

// Normal-map convention from integrability: corr(d(nx/nz)/drow, d(ny/nz)/dcol) < 0 -> OpenGL (+Y), > 0 -> DirectX (-Y)
function normalConvention({ w, h, data }) {
  let sab = 0, saa = 0, sbb = 0;
  const v = (x, y, c) => { const i = (y * w + x) * 4; return (data[i + c] - 127.5) / Math.max(20, data[i + 2] - 127.5); };
  for (let y = 1; y < h - 1; y += 2) for (let x = 1; x < w - 1; x += 2) {
    const a = v(x, y + 1, 0) - v(x, y - 1, 0), b = v(x + 1, y, 1) - v(x - 1, y, 1);
    sab += a * b; saa += a * a; sbb += b * b;
  }
  const r = sab / Math.sqrt(saa * sbb || 1);
  return { convention: r < 0 ? 'OpenGL' : 'DirectX', corr: +r.toFixed(3) };
}

// ---------------------------------------------------------------- GLB writer (one node, one mesh, standard float accessors)
function writeGLB(rel, name, prims, materials, images = []) {
  const bin = [], views = [], accessors = []; let len = 0;
  const view = (buf, target) => {
    const b = Buffer.from(buf.buffer, buf.byteOffset, buf.byteLength);
    views.push({ buffer: 0, byteOffset: len, byteLength: b.length, ...(target ? { target } : {}) });
    bin.push(b); len += b.length; const pad = (4 - (len % 4)) % 4; if (pad) { bin.push(Buffer.alloc(pad)); len += pad; }
    return views.length - 1;
  };
  const acc = (arr, type, size, ct, target, minmax) => {
    const a = { bufferView: view(arr, target), componentType: ct, count: arr.length / size, type };
    if (minmax) { const lo = Array(size).fill(Infinity), hi = Array(size).fill(-Infinity); for (let i = 0; i < arr.length; i++) { const c = i % size; lo[c] = Math.min(lo[c], arr[i]); hi[c] = Math.max(hi[c], arr[i]); } a.min = lo; a.max = hi; }
    accessors.push(a); return accessors.length - 1;
  };
  const primitives = prims.map((p) => {
    const attributes = { POSITION: acc(p.pos, 'VEC3', 3, 5126, 34962, true), NORMAL: acc(p.nrm, 'VEC3', 3, 5126, 34962) };
    attributes.TEXCOORD_0 = acc(p.uv || new Float32Array(p.pos.length / 3 * 2), 'VEC2', 2, 5126, 34962);
    if (p.col) attributes.COLOR_0 = acc(p.col, 'VEC3', 3, 5126, 34962);
    return { attributes, indices: acc(p.idx, 'SCALAR', 1, 5125, 34963), material: p.mat };
  });
  const j = { asset: { version: '2.0', generator: 'sentientfpv convert_assets' }, scene: 0, scenes: [{ nodes: [0] }], nodes: [{ name, mesh: 0 }], meshes: [{ name, primitives }], materials, accessors, bufferViews: views };
  if (images.length) {
    j.images = images.map((i) => ({ name: i.name, mimeType: 'image/png', bufferView: view(i.png) }));
    j.samplers = [{ wrapS: 10497, wrapT: 10497, magFilter: 9729, minFilter: 9987 }];
    j.textures = images.map((i, k) => ({ name: i.name, sampler: 0, source: k }));
  }
  const used = new Set(); for (const m of materials) for (const e of Object.keys(m.extensions || {})) used.add(e);
  if (used.size) j.extensionsUsed = [...used];
  j.buffers = [{ byteLength: len }];
  let js = Buffer.from(JSON.stringify(j)); js = Buffer.concat([js, Buffer.alloc((4 - (js.length % 4)) % 4, 32)]);
  const head = Buffer.alloc(12); head.writeUInt32LE(0x46546c67, 0); head.writeUInt32LE(2, 4); head.writeUInt32LE(28 + js.length + len, 8);
  const ch = (l, t) => { const b = Buffer.alloc(8); b.writeUInt32LE(l, 0); b.writeUInt32LE(t, 4); return b; };
  return out(rel, Buffer.concat([head, ch(js.length, 0x4e4f534a), js, ch(len, 0x004e4942), ...bin]));
}
function bounds(prims) {
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (const p of prims) for (let i = 0; i < p.pos.length; i++) { const c = i % 3; lo[c] = Math.min(lo[c], p.pos[i]); hi[c] = Math.max(hi[c], p.pos[i]); }
  return { min: lo.map((v) => +v.toFixed(3)), max: hi.map((v) => +v.toFixed(3)) };
}
const tris = (prims) => prims.reduce((s, p) => s + p.idx.length / 3, 0);

// drop unreferenced vertices
function compact(p) {
  const map = new Map(), order = [];
  const idx = Uint32Array.from(p.idx, (i) => { let n = map.get(i); if (n === undefined) { n = order.length; map.set(i, n); order.push(i); } return n; });
  const pick = (a, s) => { if (!a) return a; const r = new Float32Array(order.length * s); order.forEach((o, n) => { for (let c = 0; c < s; c++) r[n * s + c] = a[o * s + c]; }); return r; };
  return { ...p, idx, pos: pick(p.pos, 3), nrm: pick(p.nrm, 3), uv: pick(p.uv, 2), col: pick(p.col, 3) };
}

// ---------------------------------------------------------------- source glTF reading (meshopt + quantization decoded)
await MeshoptDecoder.ready;
const io = new NodeIO().registerExtensions(ALL_EXTENSIONS).registerDependencies({ 'meshopt.decoder': MeshoptDecoder });
function attr(prim, name) {
  const a = prim.getAttribute(name); if (!a) return null;
  const n = a.getElementSize(), r = new Float32Array(a.getCount() * n), el = [];
  for (let i = 0; i < a.getCount(); i++) { a.getElement(i, el); for (let c = 0; c < n; c++) r[i * n + c] = el[c]; }
  return r;
}
const indices = (prim) => prim.getIndices() ? Uint32Array.from(prim.getIndices().getArray()) : Uint32Array.from({ length: prim.getAttribute('POSITION').getCount() }, (_, i) => i);
const norm3 = (a, i) => { const l = Math.hypot(a[i], a[i + 1], a[i + 2]) || 1; a[i] /= l; a[i + 1] /= l; a[i + 2] /= l; };
// bake a column-major 4x4 into positions + normals (normals by the cofactor matrix)
function bakeMatrix(m, pos, nrm) {
  const [a, b, c, , d, e, f, , g, h, i, , tx, ty, tz] = m;
  const C = [e * i - f * h, f * g - d * i, d * h - e * g, c * h - b * i, a * i - c * g, b * g - a * h, b * f - c * e, c * d - a * f, a * e - b * d];
  const det = a * C[0] + b * C[1] + c * C[2], s = det < 0 ? -1 : 1;
  for (let k = 0; k < pos.length; k += 3) {
    const x = pos[k], y = pos[k + 1], z = pos[k + 2];
    pos[k] = a * x + d * y + g * z + tx; pos[k + 1] = b * x + e * y + h * z + ty; pos[k + 2] = c * x + f * y + i * z + tz;
    const u = nrm[k], v = nrm[k + 1], w = nrm[k + 2];
    nrm[k] = s * (C[0] * u + C[1] * v + C[2] * w); nrm[k + 1] = s * (C[3] * u + C[4] * v + C[5] * w); nrm[k + 2] = s * (C[6] * u + C[7] * v + C[8] * w);
    norm3(nrm, k);
  }
  return det < 0;
}

// ---------------------------------------------------------------- 1. PBR
function pbr() {
  const res = {};
  for (const name of SEL.pbr) {
    const e = res[name] = {};
    for (const map of ['albedo', 'normal', 'orm']) {
      const img = ktx2(rd('textures/pbr/' + name + '/' + map + '.ktx2'));
      if (map === 'normal') {
        const src = normalConvention(img);
        if (src.convention === 'OpenGL') flipGreen(img);
        e.normal_source = src; e.normal_output = normalConvention(img);
      }
      e[map] = out('pbr/' + name + '/' + map + '.png', png(img));
      e.size = [img.w, img.h];
    }
  }
  return res;
}

// ---------------------------------------------------------------- 2. vehicles
async function vehicles() {
  const res = {};
  for (const name of SEL.vehicles) {
    const doc = await io.readBinary(new Uint8Array(rd('models/fleet24/' + name + '.glb')));
    const root = doc.getRoot();
    const lod = root.listNodes().filter((n) => n.getName() === 'LOD0');
    if (!lod.length) throw new Error(name + ': no LOD0 node');
    const nodes = []; const walk = (n) => { nodes.push(n); n.listChildren().forEach(walk); }; lod.forEach(walk);
    const materials = [], images = [], matMap = new Map(), texMap = new Map(), groups = new Map();
    const tex = (t, mr) => {
      if (!t) return null;
      const key = t.getName() + '|' + (mr || 1) + '|' + root.listTextures().indexOf(t);
      if (!texMap.has(key)) {
        const mime = t.getMimeType(), src = t.getImage();
        let buf;
        if (mime === 'image/ktx2') { const img = ktx2(src); if (mr) for (let i = 1; i < img.data.length; i += 4) img.data[i] = Math.min(255, Math.round(img.data[i] * mr)); buf = png(img); }
        else if (mime === 'image/png' && !mr) buf = Buffer.from(src);
        else throw new Error(name + ': unsupported texture ' + mime);
        texMap.set(key, images.push({ name: name + '_' + (t.getName() || 'tex' + images.length), png: buf }) - 1);
      }
      return { index: texMap.get(key) };
    };
    const material = (m) => {
      if (matMap.has(m)) return matMap.get(m);
      const cls = m.getExtras().cls || 'other', glass = cls === 'glass';
      const pbrm = { baseColorFactor: m.getBaseColorFactor(), metallicFactor: m.getMetallicFactor(), roughnessFactor: Math.min(1, m.getRoughnessFactor()) };
      const d = { name: m.getName().replace(/[^A-Za-z0-9_]+/g, '_'), pbrMetallicRoughness: pbrm };
      if (glass) { pbrm.baseColorFactor = [0.012, 0.016, 0.02, 1]; pbrm.roughnessFactor = 0.05; pbrm.metallicFactor = 0; }
      else {
        pbrm.baseColorFactor[3] = 1;
        const bc = tex(m.getBaseColorTexture()); if (bc) pbrm.baseColorTexture = bc;
        const mrT = m.getMetallicRoughnessTexture();
        if (mrT) { const mul = m.getRoughnessFactor() > 1 ? m.getRoughnessFactor() : 0; pbrm.metallicRoughnessTexture = tex(mrT, mul); if (mul) pbrm.roughnessFactor = 1; }
        const nt = tex(m.getNormalTexture()); if (nt) d.normalTexture = nt;
        const oc = m.getOcclusionTexture(); if (oc && oc === mrT) d.occlusionTexture = pbrm.metallicRoughnessTexture;
        const em = tex(m.getEmissiveTexture()); if (em) { d.emissiveTexture = em; d.emissiveFactor = m.getEmissiveFactor(); }
        if (m.getAlphaMode() === 'MASK') { d.alphaMode = 'MASK'; d.alphaCutoff = m.getAlphaCutoff(); d.doubleSided = true; }
      }
      if (m.getDoubleSided()) d.doubleSided = true;
      const i = materials.push(d) - 1; matMap.set(m, i); return i;
    };
    let dropped = 0;
    for (const node of nodes) {
      const mesh = node.getMesh(); if (!mesh) continue;
      const M = node.getWorldMatrix();
      for (const prim of mesh.listPrimitives()) {
        const m = prim.getMaterial();
        if (m.getExtras().cls === 'lens') { dropped++; continue; }   // 12% alpha cover over the lamps: opaque would hide them
        const pos = attr(prim, 'POSITION'), nrm = attr(prim, 'NORMAL'), uv = attr(prim, 'TEXCOORD_0');
        let idx = indices(prim);
        if (bakeMatrix(M, pos, nrm)) for (let k = 0; k < idx.length; k += 3) [idx[k + 1], idx[k + 2]] = [idx[k + 2], idx[k + 1]];
        const info = m.getBaseColorTextureInfo(), tt = info?.getExtension('KHR_texture_transform');
        if (tt && uv) { const [ox, oy] = tt.getOffset(), [sx, sy] = tt.getScale(); for (let k = 0; k < uv.length; k += 2) { uv[k] = uv[k] * sx + ox; uv[k + 1] = uv[k + 1] * sy + oy; } }
        const mi = material(m);
        if (!groups.has(mi)) groups.set(mi, []);
        groups.get(mi).push({ pos, nrm, uv, idx });
      }
    }
    const prims = [...groups].map(([mat, list]) => {
      const cat = (k, s) => { const r = new Float32Array(list.reduce((a, p) => a + p.pos.length / 3 * s, 0)); let o = 0; for (const p of list) { if (p[k]) r.set(p[k], o); o += p.pos.length / 3 * s; } return r; };
      const idx = []; let base = 0; for (const p of list) { for (const i of p.idx) idx.push(i + base); base += p.pos.length / 3; }
      return { mat, pos: cat('pos', 3), nrm: cat('nrm', 3), uv: cat('uv', 2), idx: Uint32Array.from(idx) };
    });
    const b = bounds(prims), extras = root.listNodes().find((n) => n.getName() === name)?.getExtras() || {};
    res[name] = {
      glb: writeGLB('vehicles/' + name + '.glb', name, prims, materials, images),
      length: +(b.max[2] - b.min[2]).toFixed(3), width: +(b.max[0] - b.min[0]).toFixed(3), height: +(b.max[1] - b.min[1]).toFixed(3),
      forward_axis: '+Z', bounds_gltf_m: b, tris: tris(prims), materials: materials.map((m) => m.name), textures_embedded: images.length, lens_prims_dropped: dropped,
      hubs: extras.hubs || null,
    };
  }
  return res;
}

// ---------------------------------------------------------------- 3. trees
const SPECIES = { P: 'london_plane', H: 'honeylocust', R: 'callery_pear', G: 'ginkgo', Q: 'pin_oak', L: 'littleleaf_linden', M: 'norway_maple', Y: 'cherry', Z: 'zelkova_elm', S: 'sophora_ash', X: 'purple_leaf_plum', W: 'small_ornamental' };
const CENSUS = { 0: [['Z', .32], ['S', .25], ['M', .15], ['W', .2], ['X', .08]], 1: [['P', 1]], 2: [['H', 1]], 3: [['R', 1]], 4: [['G', 1]], 5: [['Q', 1]], 6: [['L', 1]], 7: [['M', .93], ['X', .07]], 8: [['Y', .8], ['X', .2]], 9: [['S', 1]], 10: [['Z', 1]], 11: [['S', 1]], 12: [['Z', 1]] };
const BARK_TINT = { H: [0.62, 0.6, 0.58] };
function trees() {
  const J = rj('models/trees25/trees25.json'), bin = rd('models/trees25/trees25.bin');
  // atlas level 0: raw RGBA; row 0 is v=0, which is also the glTF/UE convention when written top-down -> UVs unchanged
  const [go, gn] = J.atlas.gz, raw = zlib.gunzipSync(bin.subarray(go, go + gn));
  const [off, w, h] = J.atlas.raw[0];
  const atlas = { w, h, data: new Uint8Array(raw.subarray(off, off + w * h * 4)) };
  const atlasPng = png(atlas);
  const res = { leaf_atlas: out('trees/textures/leaf_atlas.png', atlasPng), alpha_cutoff: J.alpha, bark: {}, models: {}, census_species_mix: {} };
  // bark JPGs: the source renderer samples them bottom-up, so flip rows (then the normal map is already DirectX in image space)
  const bark = {};
  fs.mkdirSync(OUT + '/trees/textures', { recursive: true });
  for (const [k, [c, n, strength]] of Object.entries(J.bark)) {
    const e = res.bark[k] = { normal_strength: strength };
    bark[k] = {};
    for (const [kind, [o, len]] of [['albedo', c], ['normal', n]]) {
      const rel = 'trees/textures/bark_' + k + '_' + kind + '.png';
      execFileSync('python3', ['-c', 'import sys,io;from PIL import Image;Image.open(io.BytesIO(sys.stdin.buffer.read())).convert("RGB").transpose(Image.FLIP_TOP_BOTTOM).save(sys.argv[1])', OUT + '/' + rel], { input: bin.subarray(o, o + len) });
      e[kind] = rel; bark[k][kind] = fs.readFileSync(OUT + '/' + rel);
    }
    // glTF wants +Y normals: invert green for the embedded copy
    bark[k].normalGL = execFileSync('python3', ['-c', 'import sys,io;from PIL import Image,ImageOps;r,g,b=Image.open(io.BytesIO(sys.stdin.buffer.read())).convert("RGB").split();Image.merge("RGB",(r,ImageOps.invert(g),b)).save(sys.stdout.buffer,"PNG")'], { input: bark[k].normal, maxBuffer: 1 << 28 });
    e.normal_check = JSON.parse(execFileSync('python3', ['-c', 'import sys,json,numpy as n;from PIL import Image;a=n.array(Image.open(sys.argv[1]),dtype=float)-127.5;z=n.maximum(a[...,2],20);p=a[...,0]/z;q=a[...,1]/z;x=(p[2:,1:-1]-p[:-2,1:-1]).ravel();y=(q[1:-1,2:]-q[1:-1,:-2]).ravel();r=float((x*y).sum()/n.sqrt((x*x).sum()*(y*y).sum()));print(json.dumps({"convention":"OpenGL" if r<0 else "DirectX","corr":round(r,3)}))', OUT + '/' + e.normal]).toString());
  }
  const TA = { f32: Float32Array, i8: Int8Array, u8: Uint8Array, u16: Uint16Array, u32: Uint32Array };
  const arr = ([o, count, size, type, normalized]) => {
    const T = TA[type], a = new T(new Uint8Array(bin.subarray(o, o + count * size * T.BYTES_PER_ELEMENT)).buffer);
    return Float32Array.from(a, normalized ? (v) => type === 'i8' ? Math.max(-1, v / 127) : type === 'u8' ? v / 255 : v : (v) => v);
  };
  const geo = (G, mat) => {
    const [io_, n, t] = G.index, T = TA[t];
    const idx = Uint32Array.from(new T(new Uint8Array(bin.subarray(io_, io_ + n * T.BYTES_PER_ELEMENT)).buffer));
    const nrm = arr(G.attrs.normal); for (let k = 0; k < nrm.length; k += 3) norm3(nrm, k);
    return { mat, idx, pos: arr(G.attrs.position), nrm, uv: arr(G.attrs.uv), col: G.attrs.color && arr(G.attrs.color) };
  };
  for (const [id, species] of Object.entries(SPECIES)) {
    const pool = J.pools['tree' + id]; if (!pool) continue;
    const b = pool.bark, name = 'tree_' + species;
    const prims = [geo(pool.trunk0, 0), geo(pool.leaves0, 1)];
    const materials = [
      { name: 'bark_' + b, pbrMetallicRoughness: { baseColorTexture: { index: 0 }, baseColorFactor: [...(BARK_TINT[id] || [1, 1, 1]), 1], metallicFactor: 0, roughnessFactor: 0.92 }, normalTexture: { index: 1, scale: J.bark[b][2] } },
      { name: 'leaves', pbrMetallicRoughness: { baseColorTexture: { index: 2 }, metallicFactor: 0, roughnessFactor: 0.75 }, alphaMode: 'MASK', alphaCutoff: J.alpha, doubleSided: true },
    ];
    const images = [{ name: 'bark_' + b + '_albedo', png: bark[b].albedo }, { name: 'bark_' + b + '_normal', png: bark[b].normalGL }, { name: 'leaf_atlas', png: atlasPng }];
    const bb = bounds(prims);
    res.models[species] = { glb: writeGLB('trees/' + name + '.glb', name, prims, materials, images), form: id, bark: b, height: bb.max[1] - bb.min[1], crown_width: +Math.max(bb.max[0] - bb.min[0], bb.max[2] - bb.min[2]).toFixed(3), tris: tris(prims), bounds_gltf_m: bb };
  }
  for (const [p0, mix] of Object.entries(CENSUS)) res.census_species_mix[p0] = mix.map(([f, weight]) => ({ model: SPECIES[f], weight }));
  return res;
}

// ---------------------------------------------------------------- 4. pedestrians
const qmul = (a, b) => [a[3] * b[0] + b[3] * a[0] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] + b[3] * a[1] + a[2] * b[0] - a[0] * b[2], a[3] * b[2] + b[3] * a[2] + a[0] * b[1] - a[1] * b[0], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
const qrot = (q, v) => { const [x, y, z, w] = q, cx = y * v[2] - z * v[1] + w * v[0], cy = z * v[0] - x * v[2] + w * v[1], cz = x * v[1] - y * v[0] + w * v[2]; return [v[0] + 2 * (y * cz - z * cy), v[1] + 2 * (z * cx - x * cz), v[2] + 2 * (x * cy - y * cx)]; };
const qnorm = (q) => { const l = Math.hypot(...q) || 1; return q.map((v) => v / l); };
const FRAMES = 8, LOD = 'LOD1', CLIP = 's_neutral_walk';
async function peds() {
  const M = rj('models/peds24/manifest.json'), R = rj('models/peds24/rb27/manifest.json'), S = M.skeletons.gen2, nb = S.bones.length;
  const clip = rj('models/peds24/clips.json').clips.find((c) => c.skeleton === 'gen2' && c.name === CLIP);
  const cb = rd('models/peds24/clips_gen2.bin'), D = new Float32Array(cb.buffer.slice(cb.byteOffset, cb.byteOffset + cb.byteLength));
  const at = (r, b) => (clip.row + r) * nb * 8 + b * 8;
  const hips = S.bones.findIndex((b) => /hips/i.test(b));
  let mx = 0, my = 0; for (let r = 0; r < clip.frames; r++) { mx += D[at(r, hips) + 4] / clip.frames; my += D[at(r, hips) + 5] / clip.frames; }
  const alb = ktx2Open(rd('models/peds24/rb27/tex/albedo.ktx2')), hair = ktx2Open(rd('models/peds24/rb27/tex/hair.ktx2'));
  const res = { clip: CLIP, frames: FRAMES, lod: LOD, cycle_seconds: +(clip.frames / clip.fps).toFixed(4), forward_axis: '+Z', origin: 'feet, ground at y=0 (glTF)', hair_alpha_cutoff: 0.35, bodies: {} };
  for (const name of SEL.peds) {
    const B = R.bodies[name], variant = R.variants.find((v) => v.body === name);
    if (!B || !variant) throw new Error('missing body ' + name);
    const doc = await io.readBinary(new Uint8Array(rd('models/peds24/' + B.file)));
    const node = doc.getRoot().listNodes().find((n) => n.getName() === LOD);
    const nodes = []; const walk = (n) => { nodes.push(n); n.listChildren().forEach(walk); }; walk(node);
    const src = {};
    for (const n of nodes) for (const prim of n.getMesh()?.listPrimitives() || []) {
      const kind = prim.getMaterial().getName() === 'hair' ? 'hair' : 'opaque';
      const pos = attr(prim, 'POSITION'), nrm = attr(prim, 'NORMAL'), uv = attr(prim, 'TEXCOORD_0');
      const flip = bakeMatrix(n.getWorldMatrix(), pos, nrm);
      const slot = attr(prim, '_SLOT'), part = attr(prim, '_PART'), all = indices(prim), keep = [], keys = [];
      for (let t = 0; t < all.length; t += 3) {
        const [i, j, k] = [all[t], all[t + 1], all[t + 2]];
        if (part && part[i] >= 10) continue;   // optional props (bags, phones)
        const s = Math.round(slot[i]), layer = variant.layers[s];
        if (layer === undefined || layer < 0) continue;
        const tu = Math.floor((uv[i * 2] + uv[j * 2] + uv[k * 2]) / 3), tv = Math.floor((uv[i * 2 + 1] + uv[j * 2 + 1] + uv[k * 2 + 1]) / 3);
        keep.push(flip ? [i, k, j] : [i, j, k]); keys.push([layer + tu, tu, tv]);
      }
      src[kind] = { pos, nrm, uv, joints: attr(prim, 'JOINTS_0'), weights: attr(prim, 'WEIGHTS_0'), keep, keys };
    }
    // per-kind texture atlas of the layers in use, then per-corner UV remap (vertices split where the cell differs)
    const info = {};
    for (const [kind, P] of Object.entries(src)) {
      const tex = kind === 'hair' ? hair : alb;
      const layers = [...new Set(P.keys.map((k) => k[0]))].sort((a, b) => a - b);
      const cols = Math.ceil(Math.sqrt(layers.length)), rows = Math.ceil(layers.length / cols);
      const atlas = { w: cols * tex.w, h: rows * tex.h, data: new Uint8Array(cols * tex.w * rows * tex.h * 4) };
      layers.forEach((l, n) => {
        if (l >= tex.layers) throw new Error(name + ': layer out of range ' + l);
        const img = tex.get(l), x0 = (n % cols) * tex.w, y0 = Math.floor(n / cols) * tex.h;
        for (let y = 0; y < tex.h; y++) atlas.data.set(img.data.subarray(y * tex.w * 4, (y + 1) * tex.w * 4), ((y0 + y) * atlas.w + x0) * 4);
      });
      if (kind === 'opaque') for (let i = 3; i < atlas.data.length; i += 4) atlas.data[i] = 255;
      const file = 'peds/' + name + '/' + name + (kind === 'hair' ? '_hair.png' : '_albedo.png');
      out(file, png(atlas));
      const seen = new Map(), vert = [], uvs = [], idx = []; let clamped = 0;
      P.keep.forEach((tri, t) => {
        const [layer, tu, tv] = P.keys[t], n = layers.indexOf(layer);
        for (const v of tri) {
          const key = v + ':' + n + ':' + tu + ':' + tv;
          let o = seen.get(key);
          if (o === undefined) {
            o = vert.push(v) - 1; seen.set(key, o);
            const u = P.uv[v * 2] - tu, w = P.uv[v * 2 + 1] - tv;
            if (u < -0.002 || u > 1.002 || w < -0.002 || w > 1.002) clamped++;
            uvs.push((n % cols + Math.min(1, Math.max(0, u))) / cols, (Math.floor(n / cols) + Math.min(1, Math.max(0, w))) / rows);
          }
          idx.push(o);
        }
      });
      info[kind] = { file, size: [atlas.w, atlas.h], layers, vert, uv: Float32Array.from(uvs), idx: Uint32Array.from(idx), clamped_uv_verts: clamped };
    }
    const hipsH = Math.hypot(B.refT[hips * 3], B.refT[hips * 3 + 1], B.refT[hips * 3 + 2]), hs = hipsH / clip.hipsH;
    const kinds = Object.keys(info);
    const materials = kinds.map((k) => ({ name: k, pbrMetallicRoughness: { metallicFactor: 0, roughnessFactor: k === 'hair' ? 0.6 : 0.8 }, ...(k === 'hair' ? { alphaMode: 'MASK', alphaCutoff: 0.35, doubleSided: true } : {}) }));
    const frames = [];
    for (let f = 0; f < FRAMES; f++) {
      const time = f * clip.frames / FRAMES, r0 = Math.floor(time) % clip.frames, r1 = (r0 + 1) % clip.frames, a = time - Math.floor(time);
      const G = [], mats = [];
      for (let b = 0; b < nb; b++) {   // parents precede children
        const o0 = at(r0, b), o1 = at(r1, b), valid = D[o0 + 7] > 0.5;
        let q = B.refR.slice(b * 4, b * 4 + 4), t = B.refT.slice(b * 3, b * 3 + 3);
        if (valid) {
          const q0 = Array.from(D.subarray(o0, o0 + 4)); let q1 = Array.from(D.subarray(o1, o1 + 4));
          if (q0.reduce((s, v, i) => s + v * q1[i], 0) < 0) q1 = q1.map((v) => -v);
          q = qnorm(q0.map((v, i) => v + (q1[i] - v) * a));
          if (b === hips) t = [0, 1, 2].map((i) => (D[o0 + 4 + i] * (1 - a) + D[o1 + 4 + i] * a - (i === 0 ? mx : i === 1 ? my : 0)) * hs);
        }
        const p = S.parents[b];
        if (p >= b) throw new Error('bone order');
        const gt = p < 0 ? t : qrot(G[p].q, t).map((v, i) => v + G[p].t[i]), gq = p < 0 ? qnorm(q) : qnorm(qmul(G[p].q, q));
        G[b] = { q: gq, t: gt };
        const cx = qrot(gq, [1, 0, 0]), cy = qrot(gq, [0, 1, 0]), cz = qrot(gq, [0, 0, 1]);
        const g = [...cx, 0, ...cy, 0, ...cz, 0, ...gt, 1], I = B.ibm.slice(b * 16, b * 16 + 16), m = new Array(16).fill(0);
        for (let c = 0; c < 4; c++) for (let row = 0; row < 4; row++) for (let k = 0; k < 4; k++) m[c * 4 + row] += g[k * 4 + row] * I[c * 4 + k];
        mats[b] = m;
      }
      const prims = kinds.map((kind, mat) => {
        const P = src[kind], I = info[kind], pos = new Float32Array(I.vert.length * 3), nrm = new Float32Array(I.vert.length * 3);
        I.vert.forEach((v, o) => {
          const x = P.pos[v * 3], y = P.pos[v * 3 + 1], z = P.pos[v * 3 + 2], u = P.nrm[v * 3], w = P.nrm[v * 3 + 1], s = P.nrm[v * 3 + 2];
          let wsum = 0;
          for (let j = 0; j < 4; j++) {
            const wt = P.weights[v * 4 + j]; if (!wt) continue;
            const m = mats[P.joints[v * 4 + j]]; wsum += wt;
            for (let c = 0; c < 3; c++) { pos[o * 3 + c] += wt * (m[c] * x + m[4 + c] * y + m[8 + c] * z + m[12 + c]); nrm[o * 3 + c] += wt * (m[c] * u + m[4 + c] * w + m[8 + c] * s); }
          }
          for (let c = 0; c < 3; c++) pos[o * 3 + c] /= wsum || 1;
          norm3(nrm, o * 3);
        });
        return { mat, pos, nrm, uv: I.uv, idx: I.idx };
      });
      frames.push({ prims, b: bounds(prims) });
    }
    // one ground offset for the whole cycle so the planted foot stays on y=0
    const ground = Math.min(...frames.map((f) => f.b.min[1]));
    const files = frames.map(({ prims }, f) => {
      for (const p of prims) for (let k = 1; k < p.pos.length; k += 3) p.pos[k] -= ground;
      return writeGLB('peds/' + name + '/' + name + '_f' + f + '.glb', name + '_f' + f, prims, materials);
    });
    const bf = bounds(frames[0].prims);
    res.bodies[name] = {
      frames: files, albedo: info.opaque.file, hair: info.hair?.file || null, materials: kinds, gender: variant.gender,
      height: +(bf.max[1] - bf.min[1]).toFixed(3), walk_speed_mps: +(clip.speed * hs).toFixed(3), tris: tris(frames[0].prims),
      bounds_f0_gltf_m: bf, ground_offset_applied: +ground.toFixed(4), clamped_uv_verts: kinds.reduce((s, k) => s + info[k].clamped_uv_verts, 0),
    };
  }
  alb.close(); hair.close();
  return res;
}

// ---------------------------------------------------------------- manifest
const mf = OUT + '/assets_manifest.json';
const manifest = fs.existsSync(mf) ? JSON.parse(fs.readFileSync(mf)) : {};
Object.assign(manifest, {
  version: 1, source_tag: SEL.tag, paths_relative_to: 'out/assets',
  conventions: {
    gltf: 'metres, +Y up, model forward +Z; Interchange maps (x,y,z) to UE (x,z,y)*100, i.e. forward = UE +Y (verify on first import)',
    standalone_normal_pngs: 'DirectX (-Y), ready for UE TextureCompression Normalmap, no FlipGreenChannel', embedded_glb_normals: 'glTF OpenGL (+Y), Interchange handles it',
    orm: 'R=AO G=roughness B=metallic, import with sRGB off', uv: 'top-left origin',
  },
});
const jobs = { pbr, vehicles, trees, peds };
for (const k of process.argv.slice(2).length ? process.argv.slice(2) : Object.keys(jobs)) {
  const t = Date.now(); manifest[k] = await jobs[k](); console.log(k, ((Date.now() - t) / 1000).toFixed(1) + 's');
}
out('assets_manifest.json', JSON.stringify(manifest, null, 1));
