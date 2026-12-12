"""Street-layer extras (all OSM cities), built into the same <city>_street.json / binaries as the sidewalks.

- Elevated decks: the layout draws bridges / ramps / viaducts as one box per 36 m segment (wedge gaps at every bend,
  steps where segments meet, floating deck-lamp cubes). Here every elevated OSM way becomes one continuous extruded
  ribbon (Chaikin-smoothed plan, 3 m stations, mitred edges): asphalt top, concrete sides / soffit / parapets. Heights
  come from the layout's own deck boxes (so NYC / Seattle lidar deck tops are kept), then are pinned at shared nodes
  (ramp ends meet their mainline / approach exactly) and smoothed. The old deck, parapet, pillar and ramp-end boxes
  are dropped; new pillars stand on the terrain every ~24 m, cobra lamps sit on the parapets.
- Road fill: draped asphalt for at-grade drivable ways the layout has no slab for (Seattle's residential grid) or
  whose slab sinks under the terrain.
- Bushes: OSM barrier=hedge (spaced along the way), natural=scrub / shrubbery / heath, landuse=flowerbed and
  natural=shrub nodes, as instanced bush blobs on the terrain.
"""
import math

import numpy as np
import shapely
from shapely import STRtree
from shapely.geometry import LineString, Point, Polygon

import osmcity as oc

TOP_CLEAR = 0.12          # at-grade road top above terrain (same as the layout slabs)
DECK_TH = 1.2
PARAPET_H, PARAPET_W = 0.95, 0.32
LINK_DROP = 0.03          # ramps sit this much under their mainline where the two ribbons overlap


def mat_of(names, b):
    return names[b[7]] if isinstance(b[7], int) else b[7]


class MeshTiles:
    """Collects triangle meshes per 1 km tile; same binary layout as the sidewalk tiles."""

    def __init__(self, half, tile=1000.0):
        self.half, self.tile, self.b = half, tile, {}

    def add(self, V, N, T, xy):
        if len(T) == 0:
            return
        k = (int((xy[0] + self.half) // self.tile), int((xy[1] + self.half) // self.tile))
        e = self.b.setdefault(k, [[], [], [], 0])
        V = np.asarray(V, float)
        N = np.asarray(N, float)
        T = np.asarray(T, np.int64)
        # wind every triangle along its vertex normal (cross(b - a, c - a) . n > 0)
        A, B, C = V[T[:, 0]], V[T[:, 1]], V[T[:, 2]]
        cr = np.cross(B - A, C - A)
        flip = (cr * N[T[:, 0]]).sum(axis=1) < 0
        T[flip] = T[flip][:, [0, 2, 1]]
        e[0].append(V); e[1].append(N); e[2].append(T + e[3]); e[3] += len(V)

    def write(self, path):
        import zlib
        index, off = [], 0
        with open(path, "wb") as fh:
            for k, (V, N, T, _) in sorted(self.b.items()):
                Vc = np.round(np.vstack(V) * 100.0).astype("<i4")
                Nn = np.vstack(N)
                Nn = Nn / np.maximum(np.linalg.norm(Nn, axis=1), 1e-9)[:, None]
                Na = np.clip(np.round(Nn * 127), -127, 127).astype(np.int8)
                Ta = np.vstack(T).astype("<u4")
                blob = zlib.compress(Vc.tobytes() + Na.tobytes() + Ta.tobytes(), 6)
                fh.write(blob)
                index.append({"k": list(k), "nv": int(len(Vc)), "nt": int(len(Ta)), "off": off, "len": len(blob)})
                off += len(blob)
        return index


def chaikin(c, it=2):
    c = np.asarray(c, float)
    for _ in range(it):
        if len(c) < 3:
            return c
        q = 0.75 * c[:-1] + 0.25 * c[1:]
        r = 0.25 * c[:-1] + 0.75 * c[1:]
        mid = np.empty((2 * (len(c) - 1), 2))
        mid[0::2], mid[1::2] = q, r
        c = np.vstack([c[:1], mid[1:-1], c[-1:]])
    return c


def smooth_pinned(z, sigma_pts):
    """Gaussian smoothing with both ends held at their values."""
    if len(z) < 4 or sigma_pts < 0.5:
        return z
    from scipy.ndimage import gaussian_filter1d
    z0, z1 = z[0], z[-1]
    s = gaussian_filter1d(z, sigma_pts, mode="nearest")
    t = np.linspace(0, 1, len(z))
    return s + (z0 - s[0]) * (1 - t) + (z1 - s[-1]) * t


def strip(L, R, nL, nR=None):
    """Quad strip between two rails (n,3): vertices, normals, triangles."""
    n = len(L)
    V = np.vstack([L, R])
    N = np.vstack([np.broadcast_to(nL, L.shape), np.broadcast_to(nL if nR is None else nR, R.shape)])
    i = np.arange(n - 1)
    T = np.vstack([np.column_stack([i, i + 1, n + i + 1]), np.column_stack([i, n + i + 1, n + i])])
    return V, N, T


def ribbon(P, z, w, G, top_tiles, side_tiles, rail=False):
    """Continuous deck: P (n,2) stations, z (n,) deck-top heights."""
    n = len(P)
    d = np.gradient(P, axis=0)
    d /= np.maximum(np.linalg.norm(d, axis=1), 1e-9)[:, None]
    nrm = np.column_stack([-d[:, 1], d[:, 0]])
    # mitre: scale the half width by 1 / cos(half turn), capped
    seg = np.diff(P, axis=0)
    seg /= np.maximum(np.linalg.norm(seg, axis=1), 1e-9)[:, None]
    m = np.ones(n)
    if n > 2:
        cosh = np.clip((np.vstack([seg[:1], seg]) * np.vstack([seg, seg[-1:]])).sum(axis=1), -1, 1)
        m = 1.0 / np.maximum(np.sqrt((1 + cosh) / 2), 0.6)
    hw = (w / 2) * m
    g = G(P[:, 0], P[:, 1])
    ph = PARAPET_H * np.clip((z - g - 0.6) / 1.8, 0, 1)       # parapets fade out where the ramp reaches grade
    th = np.minimum(DECK_TH, np.maximum(z - g + 0.4, 0.3))
    up = np.array([0, 0, 1.0])
    Lx, Rx = P + nrm * hw[:, None], P - nrm * hw[:, None]
    Li, Ri = P + nrm * (hw - PARAPET_W)[:, None], P - nrm * (hw - PARAPET_W)[:, None]
    zc = z[:, None]
    def p3(xy, zz):
        return np.column_stack([xy, zz])
    mid = P[n // 2]
    # top (asphalt; rail viaducts are concrete)
    V, N, T = strip(p3(Rx, z), p3(Lx, z), up)
    (side_tiles if rail else top_tiles).add(V, N, T, mid)
    parts = []
    nl3 = np.column_stack([nrm, np.zeros(n)])
    # soffit
    parts.append(strip(p3(Lx, z - th), p3(Rx, z - th), -up))
    # outer faces, bottom of the deck to the parapet top
    parts.append(strip(p3(Lx, z - th), p3(Lx, z + ph), nl3))
    parts.append(strip(p3(Rx, z + ph), p3(Rx, z - th), -nl3))
    # parapet tops and inner faces
    parts.append(strip(p3(Li, z + ph), p3(Lx, z + ph), up))
    parts.append(strip(p3(Rx, z + ph), p3(Ri, z + ph), up))
    parts.append(strip(p3(Li, z), p3(Li, z + ph), -nl3))
    parts.append(strip(p3(Ri, z + ph), p3(Ri, z), nl3))
    # end caps
    for i, s in ((0, -1.0), (n - 1, 1.0)):
        dn = np.append(d[i] * s, 0.0)
        q = [p3(Lx[i:i + 1], z[i:i + 1] + ph[i:i + 1]), p3(Rx[i:i + 1], z[i:i + 1] + ph[i:i + 1]),
             p3(Rx[i:i + 1], z[i:i + 1] - th[i:i + 1]), p3(Lx[i:i + 1], z[i:i + 1] - th[i:i + 1])]
        Vq = np.vstack(q)
        parts.append((Vq, np.tile(dn, (4, 1)), np.array([[0, 1, 2], [0, 2, 3]])))
    nv = 0
    VV, NN, TT = [], [], []
    for V, N, T in parts:
        VV.append(V); NN.append(np.asarray(N, float).reshape(-1, 3) if np.ndim(N) == 2 else np.tile(N, (len(V), 1)))
        TT.append(T + nv); nv += len(V)
    side_tiles.add(np.vstack(VV), np.vstack(NN), np.vstack(TT), mid)
    del zc


def decks(layout, G, proj, road_elems, rail_elems, half, rank, out, stats):
    """Replace the layout's elevated-way boxes with continuous ribbons. Returns (top_tiles, side_tiles, drop_boxes,
    drop_cyl)."""
    names = layout["box_materials"]
    boxes = layout["boxes"]
    slabs, slab_poly, parap, pil, roadb, dlamp = [], [], [], [], [], []
    for bi, b in enumerate(boxes):
        m = mat_of(names, b)
        x, y, z, sx, sy, sz, yaw = b[:7]
        if m.endswith("@deck"):
            if 1.1 <= sz <= 1.8 and sy >= 3.0:
                slabs.append(bi)
            elif abs(sy - 0.4) < 0.05 and abs(sz - 1.0) < 0.05:
                parap.append(bi)
        elif m.endswith("@pillar"):
            pil.append(bi)
        elif m.endswith("@road") and sz <= 0.65:
            roadb.append(bi)
        elif m == "lamp" and abs(sx - 0.5) < 0.01 and abs(sz - 0.3) < 0.01:
            dlamp.append(bi)
    def rect(b):
        x, y, z, sx, sy, sz, yaw = b[:7]
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        return Polygon([(x + c * u - s * v, y + s * u + c * v)
                        for u, v in ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2))])
    slab_poly = [rect(boxes[i]) for i in slabs]
    stree = STRtree(slab_poly) if slab_poly else None
    S = np.array([[boxes[i][0], boxes[i][1], boxes[i][2], boxes[i][5], boxes[i][6],
                   boxes[i][8] if len(boxes[i]) > 8 else 0.0, boxes[i][4]] for i in slabs]) if slabs else np.zeros((0, 7))

    def slab_top(j, x, y):
        bx, by, bz, sz, yaw, pitch, _ = S[j]
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        u = (x - bx) * c + (y - by) * s
        return bz + sz / 2 + u * math.tan(math.radians(pitch)), yaw

    key = lambda p: (round(float(p[0]), 1), round(float(p[1]), 1))
    ground_nodes = set()
    gidx = {}                 # vertex -> [(ground polyline, vertex index)] for ramp run-outs
    cands = []
    for e, is_rail in [(e, False) for e in road_elems] + [(e, True) for e in rail_elems]:
        t = e.get("tags", {})
        c = oc.way_line(e, proj)
        if c is None or len(c) < 2:
            continue
        c = np.asarray(c, float)
        if t.get("bridge") in (None, "no") or t.get("tunnel") not in (None, "no"):
            if not is_rail:
                for vi, p in enumerate(c):
                    ground_nodes.add(key(p))
                    gidx.setdefault(key(p), []).append((c, vi))
            continue
        cands.append((c, t, is_rail))

    ways = []
    for c, t, is_rail in cands:
        P0 = chaikin(c, 2)
        L = float(np.sum(np.linalg.norm(np.diff(P0, axis=0), axis=1)))
        if L < 8.0 or stree is None:
            continue
        P, ss = oc.resample_line(P0, 3.0)
        dirs = np.gradient(P, axis=0)
        ang = np.degrees(np.arctan2(dirs[:, 1], dirs[:, 0]))
        hit = stree.query(shapely.points(P), predicate="within")
        cand = {}
        for pi, si in zip(*hit):
            cand.setdefault(pi, []).append(si)
        z = np.full(len(P), np.nan)
        widths, used = [], set()
        prev = None
        for i in range(len(P)):
            best = None
            for si in cand.get(i, []):
                zt, yaw = slab_top(si, P[i, 0], P[i, 1])
                if abs(math.cos(math.radians(yaw - ang[i]))) < 0.85:
                    continue
                sc = abs(zt - prev) if prev is not None else 0.0
                if best is None or sc < best[0]:
                    best = (sc, zt, si)
            if best is not None:
                z[i] = best[1]
                prev = best[1]
                used.add(best[2])
                widths.append(S[best[2], 6])
        frac = np.isfinite(z).mean()
        if frac < 0.3 or not widths:
            continue
        w = float(np.median(widths))
        g = np.maximum(G(P[:, 0], P[:, 1]), 0.0)
        for i in (0, len(P) - 1):
            if not np.isfinite(z[i]) or key(c[0 if i == 0 else -1]) in ground_nodes:
                z[i] = min(z[i], g[i] + TOP_CLEAR) if np.isfinite(z[i]) else g[i] + TOP_CLEAR
        ok = np.isfinite(z)
        # outliers (a crossing deck picked by mistake): median over neighbouring matched stations
        zi = np.where(ok)[0]
        if len(zi) >= 5:
            from scipy.ndimage import median_filter
            z[zi] = median_filter(z[zi], size=5, mode="nearest")
        z = np.interp(ss, ss[ok], z[ok])
        rk = rank.get(t.get("highway", ""), 3 if is_rail else 6)
        link = str(t.get("highway", "")).endswith("_link")
        ways.append({"c": c, "P": P, "ss": ss, "z": z, "w": w, "t": t, "rail": is_rail, "rank": rk + (10 if link else 0),
                     "slabs": used, "gend": [key(c[0]) in ground_nodes, key(c[-1]) in ground_nodes]})

    # junctions: a way end on another elevated way (end-to-end or ramp off a mainline) takes the master's height
    vidx = {}
    for wi, wy in enumerate(ways):
        for p in wy["c"]:
            vidx.setdefault(key(p), []).append(wi)
    order = sorted(range(len(ways)), key=lambda i: ways[i]["rank"])
    for wi in order:
        wy = ways[wi]
        wy["z"] = smooth_pinned(wy["z"], 6.0)
    for _ in range(5):
        for wi in order:
            wy = ways[wi]
            for end in (0, -1):
                p = wy["c"][end]
                others = [o for o in vidx.get(key(p), []) if o != wi]
                if not others:
                    continue
                tgt = []
                for o in others:
                    ow = ways[o]
                    j = int(np.argmin(np.linalg.norm(ow["P"] - p, axis=1)))
                    tgt.append((ow["rank"], ow["z"][j]))
                tgt.sort()
                mr, mz = tgt[0]
                if mr < wy["rank"]:
                    target = mz - LINK_DROP          # ramp / minor way meets its master
                elif mr == wy["rank"]:
                    target = (wy["z"][end] + mz) / 2
                else:
                    continue
                dz = target - wy["z"][end]
                t_ = wy["ss"] / max(wy["ss"][-1], 1e-6)
                wy["z"] = wy["z"] + dz * ((1 - t_) if end == 0 else t_) ** 2   # blend over the whole way, eased
    # ramps too short to reach the ground at a sane grade: cap the grade (7 %) and run the ramp out along the at-grade
    # way it joins, so it lands on the street instead of ending in a wall / cliff
    GMAX = 0.07
    n_ext = 0
    for wi, wy in enumerate(ways):
        if wy["rail"]:
            wy["z"] = smooth_pinned(wy["z"], 10.0)
            continue
        for end in (0, -1):
            if not wy["gend"][end] or any(o != wi for o in vidx.get(key(wy["c"][end]), [])):
                continue
            z, ss, P = wy["z"], wy["ss"], wy["P"]
            if end == -1:
                z, ss_, P = z[::-1].copy(), ss[-1] - ss[::-1], P[::-1]
            else:
                z, ss_ = z.copy(), ss
            # from the far (deck) side toward this end: never drop faster than GMAX
            zl = z.copy()
            for i in range(len(zl) - 2, -1, -1):
                zl[i] = max(zl[i], zl[i + 1] - GMAX * (ss_[i + 1] - ss_[i]))
            g0 = float(G(P[0, 0], P[0, 1])) + TOP_CLEAR
            if zl[0] - g0 < 0.3:
                continue
            # run-out along the ground way, away from the ramp
            node = wy["c"][0 if end == 0 else -1]
            out_dir = P[0] - P[min(3, len(P) - 1)]
            out_dir = out_dir / max(np.linalg.norm(out_dir), 1e-9)
            best = None
            for gc, vi in gidx.get(key(node), []):
                for sgn in (1, -1):
                    if 0 <= vi + sgn < len(gc):
                        seg = gc[vi + sgn] - gc[vi]
                        dd = float(np.dot(seg / max(np.linalg.norm(seg), 1e-9), out_dir))
                        if best is None or dd > best[0]:
                            best = (dd, gc[vi::sgn] if sgn == 1 else gc[vi::-1])
            if best is None or best[0] < 0.5:
                continue
            ext, es = oc.resample_line(np.asarray(best[1], float), 3.0)
            ez = zl[0] - GMAX * es
            ge = np.maximum(G(ext[:, 0], ext[:, 1]), 0.0) + TOP_CLEAR
            stop = np.where(ez <= ge + 0.02)[0]
            k = int(stop[0]) + 1 if len(stop) else len(ext)
            if k < 2:
                continue
            ext, ez = ext[1:k], np.maximum(ez[1:k], ge[1:k])
            newP = np.vstack([ext[::-1], P])
            newz = np.concatenate([ez[::-1], zl])
            if end == -1:
                newP, newz = newP[::-1], newz[::-1]
            wy["P"], wy["z"] = newP, newz
            wy["ss"] = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(newP, axis=0), axis=1))])
            n_ext += 1
    stats["ramp_runouts"] = n_ext

    water_z = float(layout.get("water_z_m", 0.0))
    top_t, side_t = MeshTiles(half), MeshTiles(half)
    pier_seen = set()
    piers, caps, lamps_ = [], [], []
    road_rects = []
    for wy in ways:
        P, z, w = wy["P"], wy["z"], wy["w"]
        g = np.maximum(G(P[:, 0], P[:, 1]), 0.0)
        z = np.maximum(z, g + TOP_CLEAR)
        wy["z"] = z
        ribbon(P, z, w, G, top_t, side_t, rail=wy["rail"])
        # pillars on the terrain every ~24 m (one per side for wide decks)
        d = np.gradient(P, axis=0)
        d /= np.maximum(np.linalg.norm(d, axis=1), 1e-9)[:, None]
        nrm = np.column_stack([-d[:, 1], d[:, 0]])
        step = 8
        for i in range(step // 2, len(P) - 1, step):
            th = min(DECK_TH, z[i] - g[i] + 0.4)
            zb = z[i] - th
            if zb - g[i] < 3.0:
                continue
            yaw = math.degrees(math.atan2(d[i, 1], d[i, 0]))
            r = 0.9 if wy["rail"] else min(1.4, 0.6 + w * 0.05)
            offs = (0.0,) if w < 15 else (-w / 4, w / 4)
            for o in offs:
                q = P[i] + nrm[i] * o
                gq = float(G(q[0], q[1]))
                pk = (int(q[0] // 4), int(q[1] // 4))
                if gq < water_z + 0.3 or pk in pier_seen:      # no columns in the river (suspension spans), no doubles
                    continue
                pier_seen.add(pk)
                piers.append([round(float(q[0]), 2), round(float(q[1]), 2), round(gq - 1.0, 2), round(float(zb - 0.9), 2), round(r, 2)])
            caps.append([round(float(P[i, 0]), 2), round(float(P[i, 1]), 2), round(float(zb - 0.6), 2), round(yaw, 1),
                         round(w * 0.85, 2)])
        # cobra lamps on the parapets every ~45 m, alternating sides (road decks only)
        if not wy["rail"]:
            for k, i in enumerate(range(7, len(P) - 7, 15)):
                if z[i] - g[i] < 2.0:
                    continue
                sgn = 1 if k % 2 else -1
                q = P[i] + nrm[i] * sgn * (w / 2 - PARAPET_W / 2)
                arm = -nrm[i] * sgn
                lamps_.append([round(float(q[0]), 2), round(float(q[1]), 2), round(float(z[i] + PARAPET_H), 2),
                               round(math.degrees(math.atan2(arm[1], arm[0])), 1)])
        road_rects.append(LineString(P).buffer(w / 2 + 0.6, cap_style=2))

    # continuity report: height mismatch where a way end meets another elevated way, steepest station step
    mis, steep = [], 0.0
    for wi, wy in enumerate(ways):
        steep = max(steep, float(np.max(np.abs(np.diff(wy["z"])) / np.maximum(np.diff(wy["ss"]), 1e-6))) if len(wy["z"]) > 1 else 0.0)
        for end in (0, -1):
            for o in vidx.get(key(wy["c"][end]), []):
                if o == wi:
                    continue
                ow = ways[o]
                j = int(np.argmin(np.linalg.norm(ow["P"] - wy["c"][end], axis=1)))
                mis.append(abs(wy["z"][end] - ow["z"][j]))
    stats["deck_junction_dz_p95_m"] = round(float(np.percentile(mis, 95)), 3) if mis else 0.0
    stats["deck_junction_dz_max_m"] = round(float(np.max(mis)), 3) if mis else 0.0
    stats["deck_max_grade"] = round(steep, 3)
    gr = np.concatenate([np.abs(np.diff(w["z"])) / np.maximum(np.diff(w["ss"]), 1e-6) for w in ways if len(w["z"]) > 1]) if ways else np.zeros(1)
    stats["deck_grade_p99"] = round(float(np.percentile(gr, 99)), 3)
    bad = sorted(((float(np.max(np.abs(np.diff(w["z"])) / np.maximum(np.diff(w["ss"]), 1e-6))), w["t"].get("name", ""), w["t"].get("highway", w["t"].get("railway")), round(float(w["ss"][-1])))
                  for w in ways if len(w["z"]) > 1), reverse=True)[:5]
    print("  steepest decks:", bad, flush=True)

    # drop the boxes these ribbons replace
    drop = set()
    for wy in ways:
        drop |= {slabs[s] for s in wy["slabs"]}
    cover = shapely.union_all(road_rects) if road_rects else Polygon()
    shapely.prepare(cover)
    def centres(idx):
        return np.array([[boxes[i][0], boxes[i][1]] for i in idx]) if idx else np.zeros((0, 2))
    for idx in (parap, pil, dlamp):
        C = centres(idx)
        if len(C):
            inside = shapely.contains_xy(cover, C[:, 0], C[:, 1])
            drop |= {idx[k] for k in np.where(inside)[0]}
    # ramp-end road slabs that ride along an elevated way (aligned, inside its strip, near its profile)
    if roadb and ways:
        C = centres(roadb)
        inside = np.where(shapely.contains_xy(cover, C[:, 0], C[:, 1]))[0]
        wtree = STRtree([LineString(wy["P"]) for wy in ways])
        for k in inside:
            b = boxes[roadb[k]]
            near = wtree.query(Point(b[0], b[1]).buffer(1.0))
            for wi in near:
                wy = ways[wi]
                j = int(np.argmin(np.linalg.norm(wy["P"] - np.array([b[0], b[1]]), axis=1)))
                if j in (0, len(wy["P"]) - 1):
                    continue
                dv = wy["P"][min(j + 1, len(wy["P"]) - 1)] - wy["P"][max(j - 1, 0)]
                if abs(math.cos(math.atan2(dv[1], dv[0]) - math.radians(b[6]))) > 0.9 and abs(b[2] + b[5] / 2 - wy["z"][j]) < 1.2:
                    drop.add(roadb[k])
                    break
    drop |= set(dlamp)          # every remaining deck-lamp cube floats without a post
    drop_cyl = set()
    cyl = layout.get("cylinders", [])
    ci = [i for i, c in enumerate(cyl) if str(c[7]).endswith("@pillar") or c[7] == "pillar"]
    if ci:
        C = np.array([[cyl[i][0], cyl[i][1]] for i in ci])
        inside = shapely.contains_xy(cover, C[:, 0], C[:, 1])
        drop_cyl = {ci[k] for k in np.where(inside)[0]}
    out["piers"] = piers
    out["pier_caps"] = caps
    out["lamps"].extend(lamps_)
    stats.update(elevated_ways=len(ways), elevated_km=round(sum(w["ss"][-1] for w in ways) / 1000, 1),
                 deck_boxes_replaced=len(drop), deck_pillar_cyl_replaced=len(drop_cyl), piers=len(piers),
                 deck_lamps=len(lamps_))
    return top_t, side_t, drop, drop_cyl, cover


def road_fill(drive, widths, G, road_rects, road_tops, half, stats, exclude=None):
    """Draped asphalt for at-grade ways (or parts) with no layout slab, or whose slab is under the terrain."""
    tree = STRtree(road_rects) if road_rects else None
    tops = np.asarray(road_tops)
    need_lines = []
    for r, w in zip(drive, widths):
        cc, ss = oc.resample_line(r["c"], 6.0)
        if len(cc) < 2:
            continue
        mids = (cc[:-1] + cc[1:]) / 2
        ok = np.zeros(len(mids), bool)
        if tree is not None:
            pi, ri = tree.query(shapely.points(mids), predicate="within")
            gm = G(mids[pi, 0], mids[pi, 1])
            good = tops[ri][:, 0] + (mids[pi, 0] - tops[ri][:, 1]) * tops[ri][:, 3] + (mids[pi, 1] - tops[ri][:, 2]) * tops[ri][:, 4] > gm + 0.03
            ok[pi[good]] = True
        run = []
        for i in range(len(mids)):
            if not ok[i]:
                run.append(i)
            if (ok[i] or i == len(mids) - 1) and run:
                a, b = run[0], run[-1] + 1
                seg = cc[a:b + 1]
                need_lines.append(LineString(seg).buffer(w / 2, cap_style=2, join_style=1).buffer(0.8, join_style=2))
                run = []
    if not need_lines:
        stats["road_fill_m2"] = 0
        return MeshTiles(half), Polygon()
    F = shapely.union_all(need_lines)
    if exclude is not None and not exclude.is_empty:
        F = F.difference(exclude)
    F = F.intersection(Polygon([(-half + 20, -half + 20), (half - 20, -half + 20), (half - 20, half - 20), (-half + 20, half - 20)]))
    tiles = MeshTiles(half)
    polys = [p for p in getattr(F, "geoms", [F]) if p.geom_type == "Polygon" and p.area > 3.0]
    for p in polys:
        p = shapely.segmentize(shapely.orient_polygons(p.simplify(0.15)), 4.0)
        if p.is_empty or p.geom_type != "Polygon":
            continue
        try:
            tri = shapely.constrained_delaunay_triangles(p)
        except Exception:
            continue
        A = np.array([np.asarray(t.exterior.coords)[:3] for t in tri.geoms])
        if not len(A):
            continue
        flat = A.reshape(-1, 2)
        uq, inv = np.unique(np.round(flat, 3), axis=0, return_inverse=True)
        z = G(uq[:, 0], uq[:, 1]) + TOP_CLEAR
        V = np.column_stack([uq, z])
        tiles.add(V, np.tile([0, 0, 1.0], (len(V), 1)), inv.reshape(-1, 3), np.array(p.representative_point().coords[0]))
    stats["road_fill_m2"] = round(float(F.area))
    return tiles, F


BUSH_SPACING = {"scrub": 3.2, "shrubbery": 1.8, "heath": 4.5, "flowerbed": 1.3, "verge": 2.2}
BUSH_SIZE = {"scrub": (1.2, 2.4, 0.9, 2.0), "shrubbery": (1.0, 1.8, 0.8, 1.4), "heath": (0.7, 1.4, 0.4, 0.8),
             "flowerbed": (0.5, 0.9, 0.35, 0.6), "verge": (0.9, 1.6, 0.8, 1.3)}


def bushes(elems, proj, G, half, blocked, on_sidewalk, seed=11, cap=220000):
    """[x, y, z, yaw, sx, sy, sz] per bush (unit blob 1 m wide, 1 m tall)."""
    rng = np.random.default_rng(seed)
    out, n_hedge_m, n_area = [], 0.0, 0.0
    inner = Polygon([(-half + 20, -half + 20), (half - 20, -half + 20), (half - 20, half - 20), (-half + 20, half - 20)])
    def zf(x, y):
        return G(x, y) + np.where(on_sidewalk(x, y), 0.32, 0.0) - 0.05
    for e in elems:
        t = e.get("tags", {})
        if e["type"] == "node":
            if t.get("natural") == "shrub":
                x, y = proj.xy(e["lat"], e["lon"])
                x, y = float(x), float(y)
                if abs(x) < half - 20 and abs(y) < half - 20:
                    s = float(rng.uniform(1.2, 2.0))
                    out.append([x, y, float(zf(np.array([x]), np.array([y]))[0]), float(rng.uniform(0, 360)), s, s, s * 0.8])
            continue
        if t.get("barrier") == "hedge" and e["type"] == "way":
            c = oc.way_line(e, proj)
            if c is None or len(c) < 2:
                continue
            c = np.asarray(c, float)
            h = oc.parse_len(t.get("height")) or 1.3
            h = min(max(h, 0.6), 3.5)
            wd = oc.parse_len(t.get("width")) or 0.9
            cc, _ = oc.resample_line(c, 0.8)
            ok = (np.abs(cc[:, 0]) < half - 20) & (np.abs(cc[:, 1]) < half - 20)
            cc = cc[ok]
            if len(cc) < 2:
                continue
            d = np.gradient(cc, axis=0)
            yaw = np.degrees(np.arctan2(d[:, 1], d[:, 0]))
            z = zf(cc[:, 0], cc[:, 1])
            j = rng.uniform(0.9, 1.1, len(cc))
            for i in range(len(cc)):
                out.append([cc[i, 0], cc[i, 1], z[i], yaw[i], 1.15 * j[i], wd * j[i], h * rng.uniform(0.92, 1.05)])
            n_hedge_m += float(np.sum(np.linalg.norm(np.diff(cc, axis=0), axis=1)))
            continue
        kind = t.get("natural") if t.get("natural") in BUSH_SPACING else (
            "flowerbed" if t.get("landuse") == "flowerbed" else ("verge" if t.get("area:highway") == "verge" else None))
        if kind is None:
            continue
        p = oc.element_polygon(e, proj)
        if p is None or p.is_empty:
            continue
        p = p.intersection(inner)
        if p.is_empty or p.area < 1.0:
            continue
        sp = BUSH_SPACING[kind]
        if p.area / (sp * sp) > 40000:
            sp = math.sqrt(p.area / 40000)
        x0, y0, x1, y1 = p.bounds
        gx, gy = np.meshgrid(np.arange(x0, x1, sp), np.arange(y0, y1, sp))
        X = gx.ravel() + rng.uniform(-0.45, 0.45, gx.size) * sp
        Y = gy.ravel() + rng.uniform(-0.45, 0.45, gy.size) * sp
        if not len(X):
            continue
        keep = shapely.contains_xy(p, X, Y) & ~blocked(X, Y)
        if kind == "heath":
            keep &= rng.random(len(X)) < 0.55
        X, Y = X[keep], Y[keep]
        a, b, c_, d_ = BUSH_SIZE[kind]
        s = rng.uniform(a, b, len(X))
        hh = rng.uniform(c_, d_, len(X))
        z = zf(X, Y)
        for i in range(len(X)):
            out.append([X[i], Y[i], z[i], float(rng.uniform(0, 360)), s[i], s[i] * rng.uniform(0.8, 1.0), hh[i]])
        n_area += float(p.area)
    if len(out) > cap:
        idx = rng.choice(len(out), cap, replace=False)
        out = [out[i] for i in sorted(idx)]
    out = [[round(float(v), 2) for v in r] for r in out]
    return out, {"bushes": len(out), "hedge_m": round(n_hedge_m), "bush_area_m2": round(n_area)}
