#!/usr/bin/env python3
"""Turn Valdrada's 512 m city tiles into UE-ready geometry and data for the Manhattan map.

Usage: python build_geo.py <cache_dir> <out_dir> <war_data_dir>
  out_dir/geo/*.glb           ground meshes and extruded buildings per tile (glTF Y-up, metres, x east / z south,
                              which UE's glTF importer turns into X east, Y south, Z up in cm)
  out_dir/layout.json         trees, street furniture, parked cars, spawn
  war_data_dir/Roads_Manhattan.txt    road graph for War Mode (same format as the other maps)
  war_data_dir/Traffic_Manhattan.txt  lanes + sidewalk paths for the ambient traffic system
Needs: numpy, mapbox_earcut.
"""
import json, math, os, random, struct, sys
import numpy as np
import mapbox_earcut as earcut
import facades
import props
import signs

# world origin of the UE map: Park Avenue at E 53rd Street (metres in Valdrada's x east / z south frame)
LAT0, LON0 = 40.7831, -73.9712
M_LAT, M_LON = 111132.0, 111320.0 * math.cos(math.radians(LAT0))
CX, CZ = (-73.9722 - LON0) * M_LON, -(40.7590 - LAT0) * M_LAT
GROUND = 3.38          # asphalt height in the tiles; becomes UE z = 0
GRID_ANGLE = math.radians(29.0)   # Manhattan grid bearing
TYPES = {"Float32Array": "<f4", "Uint8Array": "u1", "Uint32Array": "<u4", "Int16Array": "<i2", "Uint16Array": "<u2"}
GROUND_KINDS = ["terrain", "asphalt", "sidewalk", "curb", "paintW", "paintY", "paintG", "grass", "grassU", "path",
                "brick", "gutter", "busred", "warn", "warnIron", "rwall"]
# Valdrada style id -> facade material family
FAMILY = {0: "brick", 1: "tan", 2: "tan", 3: "glass", 4: "lime", 5: "brownstone", 6: "painted", 7: "brick",
          8: "lime", 9: "granite", 10: "concrete", 11: "glassblue", 12: "brick", 13: "painted", 14: "painted",
          15: "painted"}


def load_tile(path):
    b = open(path, "rb").read()
    n = struct.unpack_from("<I", b, 4)[0]
    h = json.loads(b[8:8 + n])
    base = 8 + n + ((4 - (8 + n) % 4) % 4)
    S = {s["name"]: np.frombuffer(b, TYPES[s["type"]], s["length"], base + s["offset"]) for s in h["sections"]}
    return h, S


def srgb_lin(c):
    return (np.asarray(c, float) / 255.0) ** 2.2


class Prim:
    """Growing triangle list with normals, four UV sets and vertex colour."""

    def __init__(self):
        self.p, self.n, self.uv, self.c, self.i, self.nv = [], [], [], [], [], 0

    def add(self, pos, nrm, idx, uvs=None, col=(1, 1, 1, 1)):
        pos = np.asarray(pos, np.float32).reshape(-1, 3)
        k = len(pos)
        self.p.append(pos)
        self.n.append(np.broadcast_to(np.asarray(nrm, np.float32), (k, 3)))
        self.uv.append(np.zeros((k, 8), np.float32) if uvs is None else np.asarray(uvs, np.float32).reshape(k, 8))
        self.c.append(np.broadcast_to(np.asarray(col, np.float32), (k, 4)))
        self.i.append(np.asarray(idx, np.uint32).reshape(-1) + self.nv)
        self.nv += k

    def arrays(self):
        return (np.concatenate(self.p), np.concatenate(self.n), np.concatenate(self.uv), np.concatenate(self.c),
                np.concatenate(self.i))


def write_glb(path, prims):
    """prims: {material name: Prim}"""
    blobs, views, accs, mats, out = [], [], [], [], []
    off = 0

    def add(arr, comp, typ, target, minmax=False):
        nonlocal off
        raw = np.ascontiguousarray(arr).tobytes()
        pad = (-len(raw)) % 4
        blobs.append(raw + b"\0" * pad)
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(raw), "target": target})
        a = {"bufferView": len(views) - 1, "componentType": comp, "count": len(arr), "type": typ}
        if minmax:
            a["min"], a["max"] = arr.min(0).tolist(), arr.max(0).tolist()
        accs.append(a)
        off += len(raw) + pad
        return len(accs) - 1

    for name, pr in prims.items():
        if not pr.nv:
            continue
        p, n, uv, c, i = pr.arrays()
        attrs = {"POSITION": add(p, 5126, "VEC3", 34962, True), "NORMAL": add(n.astype(np.float32), 5126, "VEC3", 34962),
                 "COLOR_0": add(c.astype(np.float32), 5126, "VEC4", 34962)}
        for s in range(4 if uv[:, 2:].any() else 1):
            attrs[f"TEXCOORD_{s}"] = add(uv[:, 2 * s:2 * s + 2].astype(np.float32), 5126, "VEC2", 34962)
        mats.append({"name": name, "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 1], "metallicFactor": 0}})
        out.append({"attributes": attrs, "indices": add(i.astype(np.uint32), 5125, "SCALAR", 34963),
                    "material": len(mats) - 1})
    if not out:
        return False
    g = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
         "meshes": [{"primitives": out}], "materials": mats, "accessors": accs, "bufferViews": views,
         "buffers": [{"byteLength": off}]}
    js = json.dumps(g, separators=(",", ":")).encode()
    js += b" " * ((-len(js)) % 4)
    body = b"".join(blobs)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(body)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js)
        f.write(struct.pack("<I4s", len(body), b"BIN\0") + body)
    return True


def W(x, z, y):
    """Valdrada world -> map glTF coords."""
    return (x - CX, y - GROUND, z - CZ)


def ground(S, org):
    prims = {}
    off = np.array([org[0] - CX, -GROUND, org[1] - CZ], np.float32)
    for k in GROUND_KINDS:
        if k == "terrain" or k not in S or not len(S[k]):
            continue
        v = S[k].reshape(-1, 3).astype(np.float32) + off
        tri = v.reshape(-1, 3, 3)
        nr = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
        ln = np.linalg.norm(nr, axis=1)
        tri, nr = tri[ln > 1e-7], nr[ln > 1e-7] / ln[ln > 1e-7][:, None]
        # horizontal surfaces must face up (the source relies on double-sided drawing)
        flip = nr[:, 1] < -0.5
        tri[flip] = tri[flip][:, [0, 2, 1]]
        nr[flip] *= -1
        v = tri.reshape(-1, 3)
        pr = prims.setdefault("g_" + ("grass" if k == "grassU" else "warn" if k == "warnIron" else k), Prim())
        uv = np.zeros((len(v), 8), np.float32)
        uv[:, 0], uv[:, 1] = v[:, 0], v[:, 2]
        pr.add(v, np.repeat(nr, 3, axis=0), np.arange(len(v)), uv)
    # terrain heightfield under everything
    if "terrain" in S and len(S["terrain"]):
        t = S["terrain"]
        n = int(round(math.sqrt(len(t))))
        step = 512.0 / (n - 1)
        pos = [(org[0] - CX + i * step, t[j * n + i] - GROUND - 0.03, org[1] - CZ + j * step)
               for j in range(n) for i in range(n)]
        idx = []
        for j in range(n - 1):
            for i in range(n - 1):
                a = j * n + i
                idx += [a, a + n, a + 1, a + 1, a + n, a + n + 1]
        uv = np.zeros((len(pos), 8), np.float32)
        uv[:, 0] = [p[0] for p in pos]
        uv[:, 1] = [p[2] for p in pos]
        prims.setdefault("g_terrain", Prim()).add(pos, (0, 1, 0), idx, uv)
    return prims


def signed_area(r):
    x, z = r[:, 0], r[:, 1]
    return 0.5 * float(np.sum(x * np.roll(z, -1) - np.roll(x, -1) * z))


def quad(pr, a, b, c, d, nrm, col, uvs=None):
    """a,b bottom edge, c,d top edge (c above b); front faces along nrm."""
    pr.add([a, b, c, d], nrm, [0, 2, 1, 0, 3, 2], uvs, col)


def box(pr, cx, y0, cz, sx, sy, sz, col, yaw=0.0):
    ca, sa = math.cos(yaw), math.sin(yaw)
    pts = [(cx + ca * u - sa * v, cz + sa * u + ca * v) for u, v in ((-sx / 2, -sz / 2), (sx / 2, -sz / 2), (sx / 2, sz / 2), (-sx / 2, sz / 2))]
    ring_walls(pr, np.array(pts), y0, y0 + sy, col)
    pr.add([(x, y0 + sy, z) for x, z in pts], (0, 1, 0), [0, 2, 1, 0, 3, 2], None, col)


def ring_walls(pr, ring, y0, y1, col, facade=None):
    """ring: (n,2) x/z, positive signed area = outward walls. facade: (winW, floorH, storeH, seed, height, base)."""
    for i in range(len(ring)):
        (px, pz), (qx, qz) = ring[i], ring[(i + 1) % len(ring)]
        dx, dz = qx - px, qz - pz
        L = math.hypot(dx, dz)
        if L < 0.05:
            continue
        uvs = None
        if facade:
            winW, floorH, storeH, seed, H, base = facade
            bays = max(1, round(L / max(winW, 0.8)))
            mod = L / bays
            uvs = [(u, y - base, mod, floorH, storeH, seed, L, H) for u, y in ((0, y0), (L, y0), (L, y1), (0, y1))]
        quad(pr, (px, y0, pz), (qx, y0, qz), (qx, y1, qz), (px, y1, pz), (dz / L, 0, -dx / L), col, uvs)


def offset_ring(ring, d):
    n = len(ring)
    out = []
    for i in range(n):
        p, c, q = ring[i - 1], ring[i], ring[(i + 1) % n]
        e1, e2 = c - p, q - c
        e1, e2 = e1 / (np.linalg.norm(e1) + 1e-9), e2 / (np.linalg.norm(e2) + 1e-9)
        n1, n2 = np.array([e1[1], -e1[0]]), np.array([e2[1], -e2[0]])
        m = n1 + n2
        k = 1 + float(n1 @ n2)
        out.append(c + m * (d / max(k, 0.3)))
    return np.array(out)


def roof_fill(pr, rings, y, col):
    verts = np.concatenate(rings).astype(np.float64)
    ends = np.cumsum([len(r) for r in rings]).astype(np.uint32)
    tri = earcut.triangulate_float64(verts, ends).reshape(-1, 3)
    if not len(tri):
        return
    a, b, c = verts[tri[:, 0]], verts[tri[:, 1]], verts[tri[:, 2]]
    ny = (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0]) - (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1])
    tri[ny < 0] = tri[ny < 0][:, [0, 2, 1]]
    pos = np.stack([verts[:, 0], np.full(len(verts), y), verts[:, 1]], 1)
    uv = np.zeros((len(pos), 8), np.float32)
    uv[:, 0], uv[:, 1] = verts[:, 0], verts[:, 1]
    pr.add(pos, (0, 1, 0), tri, uv, col)


def buildings(h, S):
    """Skyline ring beyond the core: flat extrusions, the facade is all shader."""
    org = h["origin"]
    XZ = S["bldgXZ"].reshape(-1, 2).astype(np.float64) + np.array([org[0] - CX, org[1] - CZ])
    bm, holes = S["bldg"].tobytes(), {}
    hm = S["bholes"].tobytes() if "bholes" in S else b""
    for i in range(len(hm) // 12):
        b, start, ln = struct.unpack_from("<IIH", hm, i * 12)
        holes.setdefault(b, []).append((start, ln))
    prims = {}
    P = lambda k: prims.setdefault(k, Prim())  # noqa: E731
    for i in range(len(bm) // 44):
        (start, ln, _lm, baseY, height, floors, style, r, g, b, roofKind, flags, _lit, floorH, winW, storeH, blind,
         _area, colorVar, _front) = struct.unpack_from("<IHhffBBBBBBBBfffIHBB", bm, i * 44)
        if ln < 3 or height < 0.5:
            continue
        ring = XZ[start:start + ln]
        if np.allclose(ring[0], ring[-1]):
            ring = ring[:-1]
        if len(ring) < 3:
            continue
        if signed_area(ring) < 0:
            ring = ring[::-1]
        inner = []
        for hs, hl in holes.get(i, []):
            hr = XZ[hs:hs + hl]
            if len(hr) >= 3:
                inner.append(hr[::-1] if signed_area(hr) > 0 else hr)
        y0, y1 = baseY - GROUND, baseY - GROUND + height
        fam = FAMILY.get(style, "painted")
        col = (*srgb_lin((r, g, b)), 1.0)
        seed = ((blind * 2654435761) % 997) / 997.0
        storeH = min(storeH, max(0.0, height - 1.2)) if storeH > 0 else 0.0
        fac = (winW if winW > 0.5 else 2.4, floorH if floorH > 2 else 3.2, storeH, seed, height, y0)
        wall = P("f_" + fam)
        for rg in [ring] + inner:
            ring_walls(wall, rg, y0, y1, col, fac)
        roof_fill(P("roof"), [ring] + inner, y1, col)
    return prims


def roads(h, S):
    org = h["origin"]
    if "roads" not in S:
        return []
    r = S["roads"].tobytes()
    rv = S["roadVerts"].reshape(-1, 3)
    out = []
    for i in range(len(r) // 24):
        start, ln, rc, ow = struct.unpack_from("<IHBb", r, i * 24)
        width = struct.unpack_from("<f", r, i * 24 + 8)[0]
        lanes, park, level, speed, name, ma, mb, _seg = struct.unpack_from("<BBBBHBBI", r, i * 24 + 12)
        pts = rv[start:start + ln].astype(float) + np.array([org[0] - CX, -GROUND, org[1] - CZ])
        if ln < 2:
            continue
        nm = h["names"][name] if name < len(h["names"]) else ""
        out.append(dict(pts=pts[:, [0, 2, 1]], w=float(width), lanes=int(lanes), park=int(park), oneway=int(ow),
                        notraffic=bool(rc & 128), level=level, speed=speed, mouth=(ma / 4, mb / 4), name=nm))
    return out   # pts columns: x, z, height


def join_junctions(rs):
    """The tiles' centrelines stop short of junctions; extend each end to the vertex it points at so the graph connects."""
    cell = 30.0
    grid = {}
    for ri, r in enumerate(rs):
        r["raw"] = r["pts"]
        for p in r["pts"]:
            grid.setdefault((int(p[0] // cell), int(p[1] // cell)), []).append((ri, p))
    for ri, r in enumerate(rs):
        for at_end in (False, True):
            raw = r["raw"]
            e, prev = (raw[-1], raw[-2]) if at_end else (raw[0], raw[1])
            d = e[:2] - prev[:2]
            d = d / (np.linalg.norm(d) + 1e-9)
            k = (int(e[0] // cell), int(e[1] // cell))
            best = None
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for rj, q in grid.get((k[0] + dx, k[1] + dz), ()):
                        if rj == ri:
                            continue
                        v = q[:2] - e[:2]
                        along, lat = float(v @ d), float(abs(v[0] * d[1] - v[1] * d[0]))
                        if -0.5 <= along <= 27.0 and lat <= 3.5:
                            score = along + 3 * lat
                            if best is None or score < best[0]:
                                best = (score, q, along)
            if best and np.linalg.norm(best[1][:2] - e[:2]) > 0.5:
                q = best[1].copy()[None]
                r["pts"] = np.concatenate([r["pts"], q]) if at_end else np.concatenate([q, r["pts"]])


def offset_line(p, d):
    """Offset polyline (x,z,y) by d metres to the right of travel (x east, z south)."""
    t = np.diff(p[:, :2], axis=0)
    t /= np.linalg.norm(t, axis=1)[:, None] + 1e-9
    tv = np.concatenate([t[:1], (t[:-1] + t[1:]) / 2, t[-1:]])
    tv /= np.linalg.norm(tv, axis=1)[:, None] + 1e-9
    n = np.stack([-tv[:, 1], tv[:, 0]], 1)
    out = p.copy()
    out[:, :2] += n * d
    return out


def cm(p):
    return f"{p[0] * 100:.0f} {p[1] * 100:.0f} {p[2] * 100:.0f}"


class Nodes:
    def __init__(self):
        self.grid, self.pts, self.deg = {}, [], []

    def get(self, p):
        k = (int(math.floor(p[0] / 2)), int(math.floor(p[1] / 2)))
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for i in self.grid.get((k[0] + dx, k[1] + dz), ()):
                    if math.hypot(self.pts[i][0] - p[0], self.pts[i][1] - p[1]) < 1.2:
                        return i
        self.pts.append(p)
        self.deg.append(0)
        self.grid.setdefault(k, []).append(len(self.pts) - 1)
        return len(self.pts) - 1


def trim(p, a, b):
    """Cut a metres off the start and b off the end of an (x, z, y) polyline."""
    seg = np.linalg.norm(np.diff(p[:, :2], axis=0), axis=1)
    cum = np.concatenate([[0], np.cumsum(seg)])
    s0, s1 = a, cum[-1] - b
    if s1 - s0 < 2.0:
        return None
    def at(s):
        k = min(max(np.searchsorted(cum, s, side="right") - 1, 0), len(seg) - 1)
        t = (s - cum[k]) / max(seg[k], 1e-6)
        return p[k] * (1 - t) + p[k + 1] * t
    return np.array([at(s0)] + [p[i] for i in range(len(p)) if s0 + 0.5 < cum[i] < s1 - 0.5] + [at(s1)])


def link(paths, radius):
    """successors: paths whose start lies within radius of this path's end and do not double back."""
    grid = {}
    for i, p in enumerate(paths):
        s = p["pts"][0]
        grid.setdefault((int(s[0] // radius), int(s[1] // radius)), []).append(i)
    for i, p in enumerate(paths):
        e = p["pts"][-1]
        de = p["pts"][-1][:2] - p["pts"][-2][:2]
        de = de / (np.linalg.norm(de) + 1e-9)
        k = (int(e[0] // radius), int(e[1] // radius))
        nxt = []
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for j in grid.get((k[0] + dx, k[1] + dz), ()):
                    q = paths[j]["pts"]
                    if j == i or math.hypot(q[0][0] - e[0], q[0][1] - e[1]) > radius:
                        continue
                    ds = q[1][:2] - q[0][:2]
                    ds = ds / (np.linalg.norm(ds) + 1e-9)
                    dot = float(de @ ds)
                    if dot > -0.3:
                        nxt.append((dot, j))
        nxt.sort(reverse=True)
        # mostly straight on, some turns
        p["next"] = [j for _, j in nxt[:5]]


def traffic(all_roads, war_dir, rng):
    join_junctions(all_roads)
    drive = [r for r in all_roads if not r["notraffic"] and r["level"] == 0 and r["w"] >= 5]
    nodes, edges = Nodes(), []
    for r in drive:
        ids = [nodes.get(p) for p in r["pts"]]
        if r["oneway"] < 0:
            ids = ids[::-1]
        for a, b in zip(ids, ids[1:]):
            if a != b:
                edges.append((a, b, r["w"] / 2, 1 if r["oneway"] else 0))
                nodes.deg[a] += 1
                nodes.deg[b] += 1
    with open(os.path.join(war_dir, "Roads_Manhattan.txt"), "w") as f:
        f.write(f"FPVROADS 1 drive right\nN {len(nodes.pts)}\n")
        for p in nodes.pts:
            f.write(cm(p) + "\n")
        f.write(f"E {len(edges)}\n")
        for a, b, hw, o in edges:
            f.write(f"{a} {b} {hw * 100:.0f} {o}\n")

    def signal(pts, at_end):
        """pts: road centreline in travel order; -1 when its end is not a junction."""
        node = nodes.get(pts[-1])
        if nodes.deg[node] < 3:
            return -1
        d = pts[-1][:2] - pts[-2][:2]
        a = math.atan2(d[1], d[0])
        # compass vector (east, south) of the uptown avenue direction is (sin29, -cos29)
        along = abs(d @ np.array([math.sin(GRID_ANGLE), -math.cos(GRID_ANGLE)])) / (np.linalg.norm(d) + 1e-9)
        return 0 if along > 0.7 else 1

    lanes, parked = [], []

    def add_lane(lp, centre, speed):
        ja, jb = signal(centre[::-1], True), signal(centre, True)
        cut = trim(lp, 9.0 if ja >= 0 else 0.0, 9.0 if jb >= 0 else 0.0)
        if cut is not None:
            lanes.append(dict(pts=cut, speed=speed, axis=jb))
    for r in drive:
        pts = r["pts"][::-1] if r["oneway"] < 0 else r["pts"]
        travel = max(r["w"] - (4.6 if r["park"] else 0.6), 2.8)
        speed = min(max(r["speed"], 20), 30) * 0.447
        if r["oneway"]:
            n = max(1, min(r["lanes"], int(travel // 2.7)))
            for i in range(n):
                off = -travel / 2 + (i + 0.5) * travel / n
                add_lane(offset_line(pts, off), pts, speed)
        else:
            n = max(1, min(r["lanes"] // 2, int(travel / 2 // 2.7)))
            for line in (pts, pts[::-1]):
                for i in range(n):
                    lp = offset_line(line, (i + 0.5) * travel / 2 / n)
                    add_lane(lp, line, speed)
        if r["park"] and r["w"] >= 8:
            for side in (1, -1):
                line = offset_line(pts, side * (r["w"] / 2 - 1.15))
                seg = np.linalg.norm(np.diff(line[:, :2], axis=0), axis=1)
                cum = np.concatenate([[0], np.cumsum(seg)])
                s = r["mouth"][0] + 7.0
                while s < cum[-1] - r["mouth"][1] - 7.0:
                    k = min(np.searchsorted(cum, s, side="right") - 1, len(seg) - 1)
                    t = (s - cum[k]) / max(seg[k], 1e-6)
                    p = line[k] * (1 - t) + line[k + 1] * t
                    d = line[k + 1][:2] - line[k][:2]
                    yaw = math.atan2(d[1], d[0]) + (math.pi if (side < 0 and not r["oneway"]) else 0)
                    if rng.random() < 0.62:
                        parked.append((float(p[0]), float(p[1]), float(p[2]), yaw))
                    s += rng.uniform(5.8, 7.5)
    link(lanes, 27.0)
    # turn connectors through the junctions (unsignalled), so cars arc from a stop line to the next block
    nroad = len(lanes)
    for i in range(nroad):
        p = lanes[i]
        direct = []
        e = p["pts"][-1]
        d0 = e[:2] - p["pts"][-2][:2]
        d0 = d0 / (np.linalg.norm(d0) + 1e-9)
        for j in p["next"]:
            q = lanes[j]["pts"]
            gap = float(np.linalg.norm(q[0][:2] - e[:2]))
            if gap < 2.0:
                direct.append(j)
                continue
            d1 = q[1][:2] - q[0][:2]
            d1 = d1 / (np.linalg.norm(d1) + 1e-9)
            c = e.copy()
            den = d0[0] * d1[1] - d0[1] * d1[0]
            if abs(den) > 0.3:
                w = q[0][:2] - e[:2]
                c[:2] = e[:2] + d0 * max(0.0, min(gap, float(w[0] * d1[1] - w[1] * d1[0]) / den))
            else:
                c = (e + q[0]) / 2
            curve = np.array([(1 - t) ** 2 * e + 2 * (1 - t) * t * c + t ** 2 * q[0] for t in np.linspace(0, 1, 6)])
            direct.append(len(lanes))
            lanes.append(dict(pts=curve, speed=p["speed"] * 0.8, axis=-1, next=[j]))
        p["next"] = direct
    walks = []
    for r in all_roads:
        if r["level"] != 0 or r["w"] < 5:
            continue
        for side in (1, -1):
            off = r["w"] / 2 + 2.2 if not r["notraffic"] else r["w"] / 4
            line = offset_line(r["raw"], side * off)
            line[:, 2] += 0.14 if not r["notraffic"] else 0.0
            walks.append(dict(pts=line))
    # sidewalks are walked both ways; neighbours are any path with an end within 15 m
    ends = {}
    for i, p in enumerate(walks):
        for e in (p["pts"][0], p["pts"][-1]):
            ends.setdefault((int(e[0] // 16), int(e[1] // 16)), []).append((i, e))
    for i, p in enumerate(walks):
        nxt = []
        for e in (p["pts"][0], p["pts"][-1]):
            k = (int(e[0] // 16), int(e[1] // 16))
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for j, q in ends.get((k[0] + dx, k[1] + dz), ()):
                        if j != i and j not in nxt and math.hypot(q[0] - e[0], q[1] - e[1]) <= 15.0:
                            nxt.append(j)
        p["next"] = nxt[:8]
    pt = lambda q: f"{q[0] * 100:.0f},{q[1] * 100:.0f},{q[2] * 100:.0f}"  # noqa: E731
    with open(os.path.join(war_dir, "ValdradaTraffic_Manhattan.txt"), "w") as f:
        f.write("# ValdradaTraffic v1\n")
        for i, p in enumerate(lanes):
            f.write(f"LANE {i} {p['speed'] * 100:.0f} {p['axis']} {len(p['next'])} {' '.join(map(str, p['next']))} | {' '.join(map(pt, p['pts']))}\n")
        for i, p in enumerate(walks):
            f.write(f"WALK {i} {len(p['next'])} {' '.join(map(str, p['next']))} | {' '.join(map(pt, p['pts']))}\n")
    print(f"road graph {len(nodes.pts)} nodes / {len(edges)} edges, {len(lanes)} lanes, {len(walks)} walk paths, {len(parked)} parked cars")
    return parked


# neighbourhood rectangles in the Manhattan grid (metres): u uptown, v east, both from Park Ave & E 53rd.
# First match wins. Avenue v: 1st 721, 2nd 493, 3rd 276, Lex 122, Park -33, Madison -189, 5th -344,
# 6th -653, 7th -927, 8th -1202, 9th -1476, 10th -1750, 11th -2025.
def neighbourhoods():
    st = lambda n: -11 + (n - 53) * 80    # u of a numbered cross street
    lo, hi = -9000, 9000
    # zone edges sit 25 m off a bounding street, so a point on that street reads as the zone uptown of 42nd
    # and as Central Park South (not the park) on 59th
    s42, s59 = st(42) - 25, st(59) + 40
    m, q, b = "Manhattan", "Queens", "Brooklyn"
    return [
        (lo, st(33), 1500, hi, b, "Greenpoint"),
        (lo, hi, 1500, hi, q, "Long Island City"),
        (st(46), st(86), 1050, 1500, m, "Roosevelt Island"),
        (lo, hi, 1050, 1500, m, "East River"),
        (s59, st(110), -1205, -344, m, "Central Park"),
        (st(96), hi, -344, 1050, m, "East Harlem"),
        (st(59), st(96), -344, 1050, m, "Upper East Side"),
        (st(58), st(61), -1330, -1080, m, "Columbus Circle"),
        (st(59), st(110), lo, -1205, m, "Upper West Side"),
        (st(57), s59, -1202, -344, m, "Central Park South"),
        (st(53), st(59), 721, 1050, m, "Sutton Place"),
        (st(56), st(59), -344, -189, m, "Plaza District"),
        (s42, st(53), 135, 1050, m, "Turtle Bay"),
        (s42, st(46), -189, 135, m, "Grand Central"),
        (s42, st(59), -344, 1050, m, "Midtown East"),
        (st(42), st(48), -1060, -720, m, "Times Square"),
        (st(42), st(54), -1202, -653, m, "Theater District"),
        (st(48), st(51), -653, -344, m, "Rockefeller Center"),
        (st(40), st(42), -653, -344, m, "Bryant Park"),
        (st(34), st(59), lo, -1202, m, "Hell's Kitchen"),
        (st(42), st(59), -1202, -344, m, "Midtown West"),
        (st(30), st(34), lo, -1476, m, "Hudson Yards"),
        (st(31), st(36), -653, -189, m, "Koreatown"),
        (st(34), st(42), -1476, -344, m, "Garment District"),
        (st(34), s42, -344, 1050, m, "Murray Hill"),
        (st(23), st(34), 122, 1050, m, "Kips Bay"),
        (st(23), st(34), -653, 122, m, "NoMad"),
        (st(14), st(34), lo, -653, m, "Chelsea"),
        (st(14), st(23), -653, -33, m, "Flatiron District"),
        (st(14), st(23), -33, 1050, m, "Gramercy"),
        (lo, st(14), lo, -344, m, "West Village"),
        (lo, st(14), -344, 1050, m, "East Village"),
    ]


def ordinal(n):
    return f"{n}{'th' if 10 <= n % 100 <= 20 else {1: 'ST', 2: 'ND', 3: 'RD'}.get(n % 10, 'TH')}".upper()


def display_name(name):
    name = {"AVE OF THE AMERICAS": "6 AVE", "FRANKLIN D ROOSEVELT DR": "FDR DRIVE", "PARK AVE VIADUCT": "PARK AVE"}.get(name, name)
    words = name.split()
    for i, word in enumerate(words):
        # "E 53 ST" -> "E 53RD ST", "5 AVE" -> "5TH AVE"; "6 1/2 AVE" and bridge / exit numbers stay
        if word.isdigit() and i + 1 < len(words) and words[i + 1] in ("ST", "AVE", "RD", "DR"):
            words[i] = ordinal(int(word))
    return " ".join(words)


NOT_STREETS = ("PATH", "ENTRANCE", "EXIT", "UNDERPASS", "APPROACH", "TUNL", "TUNNEL", "TNNL", "OPAS", "RAMP", "GREENWAY",
               "ESPL", "STEPS", "UNNAMED", "CONNECTOR", "TERMINAL", " BRG", "BIKE", "PED ", "WALK", " LINK", " PTH")


def simplify(p, tol):
    """Ramer-Douglas-Peucker on an (n, 2) polyline."""
    if len(p) < 3:
        return p
    d = p[-1] - p[0]
    rel = p - p[0]
    t = np.clip(rel @ d / max(float(d @ d), 1e-9), 0, 1)
    dist = np.linalg.norm(rel - np.outer(t, d), axis=1)
    i = int(np.argmax(dist))
    if dist[i] <= tol:
        return np.array([p[0], p[-1]])
    return np.concatenate([simplify(p[:i + 1], tol)[:-1], simplify(p[i:], tol)])


def streets(all_roads, war_dir):
    """war_dir/ValdradaStreets_Manhattan.txt: named street segments (UE cm) and neighbourhoods for the HUD."""
    names, segs = [], set()
    for r in all_roads:
        raw = r["name"]
        if not raw or r["level"] not in (0, 1) or any(w in raw for w in NOT_STREETS):
            continue
        name = display_name(raw)
        if name not in names:
            names.append(name)
        pts = simplify(r["pts"][:, :2] * 100.0, 100.0)
        for a, b in zip(pts, pts[1:]):
            a, b = tuple(int(round(v)) for v in a), tuple(int(round(v)) for v in b)
            if a != b:
                segs.add((names.index(name), *min(a, b), *max(a, b)))
    path = os.path.join(war_dir, "ValdradaStreets_Manhattan.txt")
    with open(path, "w", newline="\n") as f:
        f.write("# ValdradaStreets v1: street names from the Valdrada city tiles\n")
        f.write(f"ANGLE {math.degrees(GRID_ANGLE):.1f}\n")
        f.writelines(f"NAME {n}\n" for n in names)
        f.writelines("SEG %d %d %d %d %d\n" % s for s in sorted(segs))
        f.writelines(f"ZONE {u0} {u1} {v0} {v1} {borough}|{hood}\n" for u0, u1, v0, v1, borough, hood in neighbourhoods())
    print(f"streets: {len(names)} names, {len(segs)} segments -> {path}")


def streets_only(cache, war_dir):
    """Rewrite just the HUD street file from the cached tiles."""
    all_roads = []
    for file in sorted(os.listdir(os.path.join(cache, "tiles"))):
        if file.startswith("t_") and file.endswith(".bin"):
            all_roads += roads(*load_tile(os.path.join(cache, "tiles", file)))
    streets(all_roads, war_dir)


class Raw:
    """A ready-made primitive from the Valdrada tower-kit export (vd_export.mjs)."""

    def __init__(self, p, n, uv, c, i):
        self.data, self.nv, self.tris = (p, n, uv, c, i), len(p), len(i) // 3

    def arrays(self):
        return self.data


def kit_records(cache, key):
    """A tile's buildings as Valdrada reads them: its overrides and measured roof levels applied."""
    out = []
    for b in json.load(open(f"{cache}/kit/{key}.json"))["buildings"]:
        ring = facades.simplify(np.array(b["ring"], float) - [CX, CZ])
        if len(ring) < 3:
            continue
        if facades.signed_area(ring) < 0:
            ring = ring[::-1]
        inner = []
        for hr in b["inner"]:
            hr = np.array(hr, float) - [CX, CZ]
            inner.append(hr[::-1] if facades.signed_area(hr) > 0 else hr)
        y0 = b["baseY"] - GROUND
        out.append(dict(ring=ring, inner=inner, y0=y0, y1=y0 + b["height"], H=b["height"], style=b["style"],
                        col=facades.lin(b["r"], b["g"], b["b"]), flags=b["flags"],
                        floorH=b["floorH"] if b["floorH"] > 2 else 3.2, winW=b["winW"] if b["winW"] > 0.5 else 2.4,
                        storeH=b["storeH"], seed=((b["blind"] * 2654435761) % 997) / 997.0, mode=b["mode"],
                        arch=b.get("arch", ""), key=int(abs(ring[0][0] * 131 + ring[0][1] * 977 + b["height"] * 53))))
    return out


def kit_meshes(cache, key):
    """The exported kit geometry of a tile: (towers, landmarks), in map glTF coordinates."""
    meta = json.load(open(f"{cache}/kit/{key}.json"))
    raw, off, out = open(f"{cache}/kit/{key}.bin", "rb").read(), 0, ({}, {})
    for pr in meta["prims"]:
        arrs = []
        for count, width, kind in ((pr["nv"], 3, "<f4"), (pr["nv"], 3, "<f4"), (pr["nv"], 8, "<f4"),
                                   (pr["nv"], 4, "<f4"), (pr["ni"], 1, "<u4")):
            arrs.append(np.frombuffer(raw, kind, count * width, off).reshape(count, width))
            off += count * width * 4
        p = (arrs[0] - np.array([CX, GROUND, CZ])).astype(np.float32)
        name = pr["kind"]
        lm = name.startswith("lm")
        out[lm][name[2:] if lm else name] = Raw(p, arrs[1], arrs[2], arrs[3], arrs[4].reshape(-1))
    return out


def main(cache, out, war):
    sel = json.load(open(f"{cache}/selection.json"))
    os.makedirs(f"{out}/geo", exist_ok=True)
    os.makedirs(war, exist_ok=True)
    rng = random.Random(53)
    layout = {"trees": [], "furn": [], "parked": [], "meshes": [], "flowers": []}
    props.build(write_glb, Prim, ring_walls, f"{out}/geo")
    grass_tris = []
    all_roads = []
    far = {}
    signs.build(f"{out}/assets/signs.png")
    # first pass over the core: every footprint, road and scaffold, so each wall knows its neighbours and street
    tiles = []
    for x, z in sel["core"]:
        path = f"{cache}/tiles/t_{x}_{z}.bin"
        if not os.path.exists(path):
            continue
        h, S = load_tile(path)
        org = h["origin"]
        recs = kit_records(cache, f"{x}_{z}")
        scaff = []
        f = S["furn"].tobytes()
        for i in range(len(f) // 20):
            k, p0, p1, p2, fx, fy, fz, rot = struct.unpack_from("<BBBBffff", f, i * 20)
            p = [round(fx + org[0] - CX, 2), round(fz + org[1] - CZ, 2), round(fy - GROUND, 2)]
            if k == 1:
                layout["trees"].append(p + [round(rot, 2), p0, p1, p2])
            else:
                layout["furn"].append(p + [round(rot, 3), k, p0, p1])
                if k == 14:
                    scaff.append((p[0], p[1]))
        tile_roads = roads(h, S)
        all_roads += tile_roads
        if "grass" in S and len(S["grass"]):
            grass_tris.append(S["grass"].reshape(-1, 3, 3).astype(float) + [org[0] - CX, -GROUND, org[1] - CZ])
        tiles.append((x, z, h, S, recs, scaff))
    axis = (math.sin(GRID_ANGLE), -math.cos(GRID_ANGLE))
    spawn = (axis[0] * 6.0 - axis[1] * -15.5, axis[1] * 6.0 + axis[0] * -15.5)
    city = facades.City([b for t in tiles for b in t[4]], all_roads, [p for t in tiles for p in t[5]], spawn)
    views = []
    builder = facades.Builder(city, roof_fill, views)
    tris = {"bld": 0, "det": 0, "shed": 0}
    for x, z, h, S, recs, _ in tiles:
        shell, det, shed = builder.tile(recs)
        kit, lmk = kit_meshes(cache, f"{x}_{z}")
        for kind, prims in (("ground", ground(S, h["origin"])), ("bld", shell), ("det", det), ("shed", shed),
                            ("kit", kit), ("lmk", lmk)):
            name = f"{kind}_{x}_{z}".replace("-", "m")
            if write_glb(f"{out}/geo/{name}.glb", prims):
                layout["meshes"].append({"name": name, "kind": kind})
                if kind in tris:
                    tris[kind] += prims.tris
    print(f"core triangles: shell {tris['bld']}, relief {tris['det']}, sheds {tris['shed']}")
    json.dump(views, open(f"{out}/views.json", "w"))
    # skyline ring: walls and roofs only
    for x, z in sel["ring"]:
        path = f"{cache}/tiles/t_{x}_{z}.bin"
        if not os.path.exists(path):
            continue
        h, S = load_tile(path)
        for k, pr in buildings(h, S).items():
            tgt = far.setdefault((x // 4, z // 4), {}).setdefault(k, Prim())
            if pr.nv:
                p, n, uv, c, i = pr.arrays()
                tgt.add(p, n, i, uv, c)
        gp = ground(S, h["origin"])
        for k in ("g_terrain", "g_asphalt", "g_sidewalk", "g_grass"):
            if k in gp:
                p, n, uv, c, i = gp[k].arrays()
                far.setdefault((x // 4, z // 4), {}).setdefault(k, Prim()).add(p, n, i, uv, c)
    for (x, z), prims in far.items():
        name = f"far_{x}_{z}".replace("-", "m")
        if write_glb(f"{out}/geo/{name}.glb", prims):
            layout["meshes"].append({"name": name, "kind": "far"})
    layout["parked"] = [[round(a, 2) for a in p] for p in traffic(all_roads, war, rng)]
    # Park Avenue's planted malls: flower clumps on the grass beds beside its two carriageways
    park = np.array([p for r in all_roads if r["name"] == "PARK AVE" for p in r["pts"][:, :2]])
    for tri in (np.concatenate(grass_tris) if grass_tris else []):
        c = tri.mean(0)
        if not len(park) or np.min(np.hypot(park[:, 0] - c[0], park[:, 1] - c[2])) > 16.0:
            continue
        area = 0.5 * np.linalg.norm(np.cross(tri[1] - tri[0], tri[2] - tri[0]))
        for _ in range(int(area / 0.7 + rng.random())):
            a, b = rng.random(), rng.random()
            if a + b > 1:
                a, b = 1 - a, 1 - b
            p = tri[0] + a * (tri[1] - tri[0]) + b * (tri[2] - tri[0])
            # colour runs in bands of a few metres, as planted beds do
            col = ["red", "yellow", "white", "pink"][int((p[0] * 0.55 + p[2]) // 5) % 4]
            layout["flowers"].append([round(float(p[0]), 2), round(float(p[2]), 2), round(float(p[1]), 2), col])
    json.dump(layout, open(f"{out}/layout.json", "w"))
    streets_only(cache, war)
    print(f"{len(layout['meshes'])} meshes, {len(layout['trees'])} trees, {len(layout['furn'])} furniture, {len(layout['flowers'])} flower clumps")


if __name__ == "__main__":
    main(*sys.argv[1:4])
