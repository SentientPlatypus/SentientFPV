// Manhattan massing and tower facades straight from Valdrada (github.com/mkturkcan/valdrada, MIT): the tile records after
// its read-time overrides, the measured roof levels of the city's 3D Building Model (data/m64), and its tower kit's real
// wall, pier, mullion and glass geometry. Plus curated facts for the landmarks around Park Ave & E 53rd St.
// Usage: node vd_export.mjs <cache_dir>     writes <cache_dir>/kit/<tile>.json + .bin
import fs from 'fs';
import path from 'path';
import { registerHooks } from 'node:module';
import { fileURLToPath, pathToFileURL } from 'url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const VD = path.join(HERE, 'vendor', 'valdrada');
const STUB = pathToFileURL(path.join(HERE, 'vendor', 'tkMats_stub.mjs')).href;
registerHooks({ resolve: (spec, ctx, next) => (spec.endsWith('/tkMats.js') ? { url: STUB, shortCircuit: true } : next(spec, ctx)) });
globalThis.location = { search: '?m64=1' };
const load = (p) => import(pathToFileURL(path.join(VD, 'src', p)).href);
const { parseTile, buildingsOf } = await load('world/tiledata.js');
const { m64Apply } = await load('world/massing64.js');
const { tileContentKey } = await load('shared/overlay.js');
const { project } = await load('shared/geo.js');
const { towerParams, LM_GLASS } = await load('city/tk/tkParams.js');
const { buildTowerKit } = await load('city/tk/tkBuild.js');
const { TW_SPECS, TW_BUILDERS } = await load('city/tk/tkLandmarks.js');
const { TW_TOWERS } = await load('city/tk/tkOverrides.js');
const THREE = await import('three');

const CACHE = process.argv[2];
const sel = JSON.parse(fs.readFileSync(path.join(CACHE, 'selection.json')));
const records = JSON.parse(fs.readFileSync(path.join(CACHE, 'vddata', 'towers', 'records.json')));
const SPAWN = project(-73.9722, 40.7590);
const KIT_H = 30;                    // lower buildings keep this project's walk-up facades (with Valdrada's colours and levels)
const FULL_R = 180;                  // window frames and sills within this distance of Park Ave & E 53rd St

// ---------------------------------------------------------------- curated facts (a point inside the footprint)
const inRing = (r, x, z) => {
  let c = false;
  for (let i = 0, j = r.length - 1; i < r.length; j = i++) {
    const [xi, zi] = r[i], [xj, zj] = r[j];
    if ((zi > z) !== (zj > z) && x < ((xj - xi) * (z - zi)) / (zj - zi) + xi) c = !c;
  }
  return c;
};
const FACTS = [
  // 399 Park Avenue (1961): the compiled record says postwar brick; it is an aluminium and glass curtain wall
  { key: 'p399', tile: '-1_5', i: 13, color: [176, 180, 184], style: 3,
    P: { arch: 'cwPier', glass: true, famObj: { key: 'p399', alb: [0.055, 0.085, 0.11], f0: 0.16, rough: 0.035, tint: [0.9, 0.98, 1.06] },
      floorH: 3.92, winW: 1.55, bayFit: true, finish: 'alu_clear', pierSet: 'panel_alu', pierW: 0.26, pierD: 0.22, mullW: 0.07, mullD: 0.09,
      spandrelHex: '#4a5056', spandrelH: 1.25 } },
  // Lever House (1952): Valdrada's landmark point lands on the block north of it
  { key: 'lever', tile: '-1_5', i: 62, lm: 'leverHouse' },
  { key: 'notLever', tile: '-1_5', i: 58, lm: null },
];
const TEAL = { key: 'leverTeal', alb: [0.030, 0.105, 0.095], f0: 0.15, rough: 0.035, tint: [0.82, 1.05, 0.98] };
const paving = (L, ring, hex) => ({ tiers: [{ ring, y1: 0.35 }], roof: { deck: 'granite_grey', parapet: 0 },
  P: { arch: 'pm', glass: false, wallSet: 'granite_grey', hex, cell: { x0: 0.4, x1: 0.6, y0: 0.4, y1: 0.6 }, lobbyH: 0 } });
const post = (L, gx, gn, y1) => ({ tiers: [{ ring: L.rect(gx - 0.35, gx + 0.35, gn - 0.35, gn + 0.35), y1 }], roof: { none: true },
  P: { arch: 'pm', glass: false, wallSet: 'panel_alu', hex: '#c3c7c9', cell: { x0: 0.45, x1: 0.55, y0: 0.45, y1: 0.55 }, lobbyH: 0 } });
// Lever House, after the building: a one-storey blue-green glass slab on slender stainless columns around an open court,
// and the thin tower standing end-on to Park Avenue (the east face of the lot) along its north side
const LEVER = {
  style: 3, color: [96, 140, 130], seed: 0.31,
  P: { arch: 'cwRibbon', glass: true, famObj: TEAL, floorH: 3.72, winW: 1.35, bayFit: true, finish: 'stainless', mullW: 0.07, mullD: 0.1,
    spandrelH: 1.25, spandrelHex: '#2f5a55', ribbonSet: 'panel_alu' },
  masses: (L) => {
    const band = { parapet: 0.7, set: 'stainless' };
    const cols = [];
    for (let gx = -21; gx <= 33; gx += 9) for (const gn of [-28, -10, 8, 27]) cols.push(post(L, gx, gn, 5.2));
    return [
      paving(L, L.rect(-24, 35, -31, 31), '#a9a6a0'),
      ...cols,
      { y0: 5.2, tiers: [{ ring: L.rect(-24, 35, -31, -15), y1: 11.2 }], roof: band },
      { y0: 5.2, tiers: [{ ring: L.rect(-24, -8, -15, 10), y1: 11.2 }], roof: band },
      { y0: 5.2, tiers: [{ ring: L.rect(22, 35, -15, 10), y1: 11.2 }], roof: band },
      { y0: 5.2, tiers: [{ ring: L.rect(-24, 35, 10, 31), y1: 11.2 }], roof: band },
      { tiers: [{ ring: L.rect(-16, 6, 14, 27), y1: 11.2 }], roof: { none: true }, P: { floorH: 5.2, spandrelH: 0.5 } },
      { y0: 11.2, tiers: [{ ring: L.rect(-22, 30, 13, 28), y1: 92 }], roof: { parapet: 2.4, set: 'stainless' } },
    ];
  },
};
TW_SPECS.leverHouse = LEVER;
const LM_KEY = { 32: 'citigroup', 54: 'seagram' };

// ---------------------------------------------------------------- geometry collection
const lin = (hex) => { const n = parseInt(hex.slice(1), 16); return [n >> 16, (n >> 8) & 255, n & 255].map((v) => (v / 255) ** 2.2); };
const SET_HEX = {
  brick_red: '#96543f', brick_tan: '#bd9a73', brick_buff: '#c9b391', brick_brown: '#6f4e3d', brick_white_glazed: '#dcd8cd',
  stone_lime: '#cbc0a9', stone_lime_ashlar: '#cfc4ad', stone_lime_rusticated: '#beb29b', granite_grey: '#8d8c88', granite_pink: '#a3887c',
  concrete_precast: '#bfbcb3', cast_stone: '#c4bcaa', panel_alu: '#bfc4c7', panel_grey: '#7d8387', alu_black: '#1c1e21',
  alu_bronze: '#44352a', alu_clear: '#aeb4b8', alu_white: '#d5d8da', stainless: '#c6cacd', roof_membrane: '#55544f', roof_gravel: '#77736a',
};
class Bucket {
  constructor() { this.p = []; this.n = []; this.uv = []; this.c = []; this.i = []; this.nv = 0; }
  v(p, n, uv, c) { this.p.push(p[0], p[1], p[2]); this.n.push(n[0], n[1], n[2]); this.uv.push(...uv); this.c.push(...c); return this.nv++; }
}
const kindOf = (set) => /^(alu|stainless|panel)/.test(set) ? 'kmetal' : /^brick/.test(set) ? 'kbrick' : /^roof/.test(set) ? 'kroof' : 'kstone';
const colorOf = (mat) => [...lin(mat.tint || SET_HEX[mat.set] || '#9a968e'), 1];

let out = null;                                   // { kind: Bucket } of the tile being built
const bucket = (k) => out[k] || (out[k] = new Bucket());
let prefix = '';                                   // 'lm' while drawing a landmark (its own collision)
const ZERO8 = [0, 0, 0, 0, 0, 0, 0, 0];

// a sink's geometry (positions relative to org in x/z) into a bucket; glass carries its bay and floor for the lit rooms
function addSink(mat, S, gl, org) {
  if (mat.kind === 'lit' || mat.kind === 'fac') return;
  const g = S.build();
  if (!g) return;
  const P = g.attributes.position.array, N = g.attributes.normal.array, I = g.index.array, nv = P.length / 3;
  const glass = mat.kind === 'glass' || mat.kind === 'win';
  const B = bucket(prefix + (mat.kind === 'glass' ? 'kglass' : mat.kind === 'win' ? 'kwin' : kindOf(mat.set))), base = B.nv;
  const fam = mat.fam;
  const col = !glass ? colorOf(mat) : [...(fam ? fam.alb.map((v) => Math.min(1, v * 5)) : [0.16, 0.19, 0.22]), 1];
  for (let i = 0; i < nv; i++) {
    const p = [P[i * 3] + org[0], P[i * 3 + 1], P[i * 3 + 2] + org[1]], n = [N[i * 3], N[i * 3 + 1], N[i * 3 + 2]];
    let uv = ZERO8, c = col;
    if (glass && gl) {
      // a pane is four vertices in order (u0,y0) (u1,y0) (u1,y1) (u0,y1)
      const k = i & 3, cu = gl.GW[i * 4], cv = gl.GW[i * 4 + 1], ws = gl.GW[i * 4 + 2], cvar = gl.GW[i * 4 + 3];
      const w = gl.GS[i * 4], h = gl.GS[i * 4 + 1], sill = gl.GS[i * 4 + 2], fH = gl.GS[i * 4 + 3];
      const lu = k === 1 || k === 2 ? w - 0.002 : 0.002, lv = k >= 2 ? Math.min(h, fH - sill) - 0.002 : 0.002;
      uv = [cu * w + lu, cv * fH + sill + lv, w, fH, 0, ((ws * 0.6180339 + cvar * 7.13) % 1 + 1) % 1, w, h];
      c = [col[0], col[1], col[2], cvar >= 4 ? 1 : 0.5];
    }
    B.v(p, n, uv, c);
  }
  for (let i = 0; i < I.length; i++) B.i.push(base + I[i]);
  g.dispose();
}

// instanced parts (frames, sills, mullions, piers, columns), baked
function addInst(e) {
  const g = e.geo, P = g.attributes.position.array, N = g.attributes.normal.array, I = g.index.array, nv = P.length / 3;
  const B = bucket(prefix + kindOf(e.mat.set || 'alu_clear')), col = colorOf(e.mat);
  const M = e.M;
  for (let o = 0; o < M.length; o += 16) {
    const base = B.nv;
    const l2 = [0, 4, 8].map((c) => M[o + c] ** 2 + M[o + c + 1] ** 2 + M[o + c + 2] ** 2 || 1);
    for (let i = 0; i < nv; i++) {
      const x = P[i * 3], y = P[i * 3 + 1], z = P[i * 3 + 2];
      const p = [0, 1, 2].map((r) => M[o + r] * x + M[o + 4 + r] * y + M[o + 8 + r] * z + M[o + 12 + r]);
      const n = [0, 1, 2].map((r) => M[o + r] * N[i * 3] / l2[0] + M[o + 4 + r] * N[i * 3 + 1] / l2[1] + M[o + 8 + r] * N[i * 3 + 2] / l2[2]);
      const l = Math.hypot(...n) || 1;
      B.v(p, n.map((v) => v / l), ZERO8, col);
    }
    for (let i = 0; i < I.length; i++) B.i.push(base + I[i]);
  }
}

// the tower kit's parts as drawn by its landmark specs: a THREE.Group of meshes and instanced meshes
function addGroup(group) {
  group.traverse((m) => {
    if (!m.isMesh || !m.geometry || m.material.kind === 'lit') return;
    if (m.isInstancedMesh) {
      addInst({ geo: m.geometry, mat: m.material, M: m.instanceMatrix.array.slice(0, m.count * 16) });
      return;
    }
    const g = m.geometry, A = g.attributes;
    const gl = A.aTkW ? { GW: A.aTkW.array, GS: A.aTkS.array } : null;
    addSink(m.material, { build: () => g }, gl, [m.position.x, m.position.z]);
  });
}

// ---------------------------------------------------------------- the tiles
fs.mkdirSync(path.join(CACHE, 'kit'), { recursive: true });
const stats = { records: 0, kit: 0, landmarks: [], levels: 0, tris: 0 };
const lmIndex = path.join(CACHE, '..', '..', '..', 'Content', 'WarData', 'ValdradaLandmarks', 'index.json');
const REPLACED = fs.existsSync(lmIndex) ? JSON.parse(fs.readFileSync(lmIndex)).skip : {};
for (const [tx, tz] of sel.core) {
  const key = tx + '_' + tz, file = path.join(CACHE, 'tiles', 't_' + key + '.bin');
  if (!fs.existsSync(file)) continue;
  const buf = fs.readFileSync(file), ab = buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.length);
  const tile = parseTile(ab), [ox, oz] = tile.header.origin;
  const mf = path.join(CACHE, 'vddata', 'm64', 't_' + key + '.json');
  if (fs.existsSync(mf)) stats.levels += m64Apply(key, tile, JSON.parse(fs.readFileSync(mf)), tileContentKey(tile), ab.byteLength) || 0;
  const rows = new Map((records.tiles[key] || []).map((r) => [r[0], r]));
  const recLayer = (bid, cx, cz) => {
    const r = rows.get(bid);
    return r && Math.hypot(r[1] - cx, r[2] - cz) < 1.5
      ? { year: r[4], cls: records.classes[r[5]] || '', landuse: r[6], floors: r[7], flags: r[8] } : null;
  };
  const XZ = tile.S.bldgXZ;
  const holes = new Map();
  if (tile.S.bholes) {
    const h = tile.S.bholes, dv = new DataView(h.buffer, h.byteOffset, h.byteLength);
    for (let k = 0; k < h.byteLength / 12; k++) {
      const b = dv.getUint32(k * 12, true);
      (holes.get(b) || holes.set(b, []).get(b)).push([dv.getUint32(k * 12 + 4, true), dv.getUint16(k * 12 + 8, true)]);
    }
  }
  const pts = (start, len) => Array.from({ length: len }, (_, j) => [XZ[(start + j) * 2] + ox, XZ[(start + j) * 2 + 1] + oz]);
  const area = (r) => r.reduce((a, p, i) => { const q = r[(i + 1) % r.length]; return a + p[0] * q[1] - q[0] * p[1]; }, 0) / 2;
  out = {};
  const list = [];
  for (const b of buildingsOf(tile)) {
    if (b.len < 3 || b.height < 0.5) continue;
    let ring = pts(b.start, b.len);
    if (area(ring) < 0) ring = ring.reverse();
    const cx = ring.reduce((s, p) => s + p[0], 0) / ring.length, cz = ring.reduce((s, p) => s + p[1], 0) / ring.length;
    // m64 splits a measured building into one record per roof level (tile.m64: record -> compiled record);
    // a curated fact applies to every level of its building
    const origI = tile.m64 && tile.m64.has(b.i) ? tile.m64.get(b.i) : b.i;
    const fact = FACTS.find((f) => f.tile === key && f.i === origI);
    if (fact && fact.style !== undefined) { b.style = fact.style; [b.r, b.g, b.b] = fact.color; }
    let lm = LM_KEY[b.landmarkId] || null;
    if (fact && fact.lm !== undefined) lm = fact.lm;
    const tw = TW_TOWERS.find((t) => { const [x, z] = project(t.lon, t.lat); return inRing(ring, x, z); });
    if (tw && tw.color) [b.r, b.g, b.b] = tw.color;
    const rec = {
      i: b.i, ring, inner: (holes.get(b.i) || []).map(([s, l]) => pts(s, l)), baseY: b.baseY, height: b.height, style: b.style,
      r: b.r, g: b.g, b: b.b, flags: b.flags, floorH: b.floorH, winW: b.winW, storeH: b.storeH, blind: b.blind >>> 0, mode: 'walkup',
    };
    stats.records++;
    if (REPLACED[key]?.includes(origI)) {
      rec.mode = 'landmark';   // the streamer stands Valdrada's landmark here (vd_landmarks.mjs): bake nothing
    } else if (lm && TW_SPECS[lm]) {
      prefix = 'lm';
      {
        const ctx = { cx, cz, groundY: b.baseY, height: b.height, footprint: ring.map(([x, z]) => [x - cx, z - cz]) };
        if (lm === 'leverHouse') {                     // drawn through the kit's spec builder, under a borrowed key
          const keep = TW_SPECS.seagram;
          TW_SPECS.seagram = LEVER;
          addGroup(TW_BUILDERS.seagram(ctx));
          TW_SPECS.seagram = keep;
        } else addGroup(TW_BUILDERS[lm](ctx));
      }
      prefix = '';
      rec.mode = 'landmark';
      stats.landmarks.push(lm);
    } else if (fact || (b.height >= KIT_H && (Math.hypot(cx - SPAWN[0], cz - SPAWN[1]) < 290 || (b.style === 3 || b.style === 11) && b.height >= 70 || b.height >= 120))) {
      const t = {
        key: key + ':' + b.i, bid: b.i, tile: key, ring, cx, cz, baseY: b.baseY, height: b.height, style: b.style,
        tiers: [{ ring, y0: b.baseY, y1: b.baseY + b.height, blind: b.blind >>> 0, store: b.storeH > 0 }],
        color: [b.r, b.g, b.b], floorH: b.floorH, winW: b.winW, storeH: b.storeH, colorVar: b.colorVar, flags: b.flags, lit: b.lit,
        floors: b.floors, area: b.area, doorI: -1, doorPack: 0,
      };
      const P = towerParams(t, recLayer(b.i, cx, cz));
      if (tw && tw.P) Object.assign(P, tw.P);
      if (fact && fact.P) Object.assign(P, fact.P);
      P.lite = !fact && Math.hypot(cx - SPAWN[0], cz - SPAWN[1]) > FULL_R;
      P.fac = false;
      P.nightQuads = false;
      const k = buildTowerKit(t, P);
      for (const [, e] of k.sinks) addSink(e.mat, e.S, k.glass && k.glass.get(e.mat), k.org);
      for (const e of k.inst.values()) addInst(e);
      rec.mode = 'kit';
      rec.arch = P.arch;
      stats.kit++;
    }
    list.push(rec);
  }
  // binary: per kind float32 position, normal, uv (4 sets), colour and uint32 indices
  const meta = { buildings: list, prims: [] }, chunks = [];
  // safety net: drop any triangle that touches a non-finite vertex (Unreal would move it to the origin)
  for (const [kind, B] of Object.entries(out)) {
    const keep = [];
    for (let k = 0; k < B.i.length; k += 3) {
      const ok = [0, 1, 2].every((j) => { const v = B.i[k + j]; return Number.isFinite(B.p[v * 3]) && Number.isFinite(B.p[v * 3 + 1]) && Number.isFinite(B.p[v * 3 + 2]); });
      if (ok) keep.push(B.i[k], B.i[k + 1], B.i[k + 2]);
    }
    if (keep.length !== B.i.length) {
      console.warn('vd_export: ' + key + ' ' + kind + ': dropped ' + (B.i.length - keep.length) / 3 + ' triangles with non-finite vertices');
      const used = new Set(keep), remap = new Map(), C = new Bucket();
      for (let v = 0; v < B.nv; v++) if (used.has(v)) { remap.set(v, C.nv); C.v(B.p.slice(v * 3, v * 3 + 3), B.n.slice(v * 3, v * 3 + 3), B.uv.slice(v * 8, v * 8 + 8), B.c.slice(v * 4, v * 4 + 4)); }
      C.i = keep.map((v) => remap.get(v));
      out[kind] = C;
    }
  }
  for (const [kind, B] of Object.entries(out)) {
    meta.prims.push({ kind, nv: B.nv, ni: B.i.length });
    for (const a of [B.p, B.n, B.uv, B.c]) chunks.push(Buffer.from(new Float32Array(a).buffer));
    chunks.push(Buffer.from(new Uint32Array(B.i).buffer));
    stats.tris += B.i.length / 3;
  }
  fs.writeFileSync(path.join(CACHE, 'kit', key + '.bin'), Buffer.concat(chunks));
  fs.writeFileSync(path.join(CACHE, 'kit', key + '.json'), JSON.stringify(meta));
}
console.log('valdrada kit:', JSON.stringify(stats));
