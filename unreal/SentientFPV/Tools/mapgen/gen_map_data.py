"""Generate heightmaps (.r16) and layouts (.json) for the authored FreeFly maps.

Runs outside Unreal (needs numpy, Pillow for previews):

    python3 gen_map_data.py [--preview DIR]

Outputs, committed to the repo:
    Tools/data/<map>.r16      little-endian uint16 heightmap, row-major [iy][ix]
    Tools/data/<map>.json     terrain metadata, scatter instances, structures, gates
    Tools/data/T_WaterNormal.png  tileable water normal map

World convention (matches Unreal, meters here, the Unreal script converts to cm):
    x = -size/2 + ix * spacing,  y = -size/2 + iy * spacing,  z up.
Terrain triangles split each quad (ix,iy)-(ix+1,iy)-(ix+1,iy+1) / (ix,iy)-(ix+1,iy+1)-(ix,iy+1);
scatter heights are sampled with the same triangulation so props sit exactly on the mesh.
"""
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "data"))


# ----------------------------------------------------------------------------- noise

def _smooth(t):
    return t * t * t * (t * (t * 6 - 15) + 10)


def value_noise(n, freq, rng):
    """n x n value noise with `freq` lattice cells across, quintic interpolation, tileable=False."""
    lat = rng.random((freq + 2, freq + 2))
    c = np.linspace(0, freq, n, endpoint=False) + 0.5 * freq / n
    i = np.floor(c).astype(int)
    f = _smooth(c - i)
    a = lat[np.ix_(i, i)]
    b = lat[np.ix_(i, i + 1)]
    cc = lat[np.ix_(i + 1, i)]
    d = lat[np.ix_(i + 1, i + 1)]
    fy = f[:, None]
    fx = f[None, :]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (cc * (1 - fx) + d * fx) * fy


def fbm(n, base_freq, octaves, rng, gain=0.5, lac=2.0):
    out = np.zeros((n, n))
    amp, fr, tot = 1.0, float(base_freq), 0.0
    for _ in range(octaves):
        out += amp * value_noise(n, max(1, int(round(fr))), rng)
        tot += amp
        amp *= gain
        fr *= lac
    return out / tot


def ridged(n, base_freq, octaves, rng, gain=0.5):
    out = np.zeros((n, n))
    amp, fr, tot = 1.0, float(base_freq), 0.0
    prev = np.ones((n, n))
    for _ in range(octaves):
        v = 1.0 - np.abs(2.0 * value_noise(n, max(1, int(round(fr))), rng) - 1.0)
        v = v * v
        out += amp * v * prev
        prev = np.clip(v * 1.6, 0, 1)
        tot += amp
        amp *= gain
        fr *= 2.0
    return out / tot


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def blur(h, passes=1):
    for _ in range(passes):
        p = np.pad(h, 1, mode="edge")
        h = (p[1:-1, 1:-1] * 4 + p[:-2, 1:-1] + p[2:, 1:-1] + p[1:-1, :-2] + p[1:-1, 2:]) / 8.0
    return h


# ----------------------------------------------------------------------------- terrain helpers

class Terrain:
    def __init__(self, name, n, spacing, h):
        self.name = name
        self.n = n
        self.spacing = spacing
        self.size = (n - 1) * spacing
        self.zmin = float(np.floor(h.min() - 1.0))
        self.zmax = float(np.ceil(h.max() + 1.0))
        q = np.round((h - self.zmin) / (self.zmax - self.zmin) * 65535.0).astype(np.uint16)
        self.q = q
        self.h = self.zmin + q.astype(np.float64) / 65535.0 * (self.zmax - self.zmin)
        gy, gx = np.gradient(self.h, spacing)
        self.slope_deg = np.degrees(np.arctan(np.hypot(gx, gy)))

    def to_grid(self, x, y):
        return (np.asarray(x) + self.size / 2) / self.spacing, (np.asarray(y) + self.size / 2) / self.spacing

    def height(self, x, y):
        gx, gy = self.to_grid(x, y)
        gx = np.clip(gx, 0, self.n - 1.000001)
        gy = np.clip(gy, 0, self.n - 1.000001)
        ix = np.floor(gx).astype(int)
        iy = np.floor(gy).astype(int)
        fx = gx - ix
        fy = gy - iy
        h = self.h
        h00 = h[iy, ix]
        h10 = h[iy, ix + 1]
        h11 = h[iy + 1, ix + 1]
        h01 = h[iy + 1, ix]
        # triangle A: (0,0)-(1,0)-(1,1) where fx >= fy ; triangle B: (0,0)-(1,1)-(0,1)
        za = h00 + fx * (h10 - h00) + fy * (h11 - h10)
        zb = h00 + fy * (h01 - h00) + fx * (h11 - h01)
        return np.where(fx >= fy, za, zb)

    def slope(self, x, y):
        gx, gy = self.to_grid(x, y)
        ix = np.clip(np.round(gx).astype(int), 0, self.n - 1)
        iy = np.clip(np.round(gy).astype(int), 0, self.n - 1)
        return self.slope_deg[iy, ix]

    def grid_xy(self):
        c = np.arange(self.n) * self.spacing - self.size / 2
        return np.meshgrid(c, c)  # X[iy,ix], Y[iy,ix]

    def save(self, layout):
        self.q.astype("<u2").tofile(os.path.join(DATA, f"{self.name.lower()}.r16"))
        layout.update({"name": self.name, "heightmap": f"{self.name.lower()}.r16", "grid": self.n,
                       "spacing_m": self.spacing, "size_m": self.size, "z_min_m": self.zmin, "z_max_m": self.zmax})
        with open(os.path.join(DATA, f"{self.name.lower()}.json"), "w") as f:
            json.dump(layout, f, separators=(",", ":"))


def jitter_points(rng, x0, y0, x1, y1, cell):
    xs = np.arange(x0, x1, cell)
    ys = np.arange(y0, y1, cell)
    X, Y = np.meshgrid(xs, ys)
    X = X + rng.random(X.shape) * cell
    Y = Y + rng.random(Y.shape) * cell
    return X.ravel(), Y.ravel()


def items(rng, terr, x, y, scale_lo, scale_hi, nvar, sink=0.0, tilt=0.0):
    """Rows: [x, y, z, yaw, pitch, roll, scale, variant]."""
    z = terr.height(x, y) - sink
    n = len(x)
    yaw = rng.random(n) * 360.0
    pitch = (rng.random(n) - 0.5) * 2 * tilt
    roll = (rng.random(n) - 0.5) * 2 * tilt
    s = scale_lo + rng.random(n) * (scale_hi - scale_lo)
    var = rng.integers(0, max(1, nvar), n)
    rows = np.stack([x, y, z, yaw, pitch, roll, s, var], axis=1)
    return [[round(float(v), 2) for v in r[:7]] + [int(r[7])] for r in rows]


def far_from(x, y, pts, r):
    ok = np.ones(len(x), dtype=bool)
    for px, py in pts:
        ok &= (x - px) ** 2 + (y - py) ** 2 > r * r
    return ok


def gate_row(x, y, z, yaw, w=3.0, h=3.0, color=0, pitch=0.0):
    return [round(float(x), 2), round(float(y), 2), round(float(z), 2), round(float(yaw), 1), round(float(pitch), 1),
            w, h, color]


# ----------------------------------------------------------------------------- alpine

def build_alpine():
    rng = np.random.default_rng(1101)
    n, sp = 769, 5.0
    size = (n - 1) * sp
    c = np.arange(n) * sp - size / 2
    X, Y = np.meshgrid(c, c)
    u, v = X / (size / 2), Y / (size / 2)

    xc = 0.16 * np.sin(1.25 * math.pi * v + 0.6) + 0.05 * np.sin(3.1 * math.pi * v)
    d = np.abs(u - xc)
    ridge = ridged(n, 5, 7, rng)
    hills = fbm(n, 6, 6, rng)
    mount_mask = smoothstep(0.10, 0.75, d + 0.08 * (hills - 0.5))
    mountains = (ridge * 0.85 + hills * 0.35) * 820.0 * mount_mask ** 1.25
    edge = smoothstep(0.80 + 0.1 * (hills - 0.5), 1.0, np.maximum(np.abs(u), np.abs(v))) * 260.0
    floor = 8.0 + 34.0 * (fbm(n, 10, 5, rng) - 0.45)  # rolling valley floor
    floor += 60.0 * smoothstep(0.35, 1.0, v) + 40.0 * smoothstep(-0.55, -1.0, v)   # valley climbs at both ends

    # lake: ellipse in the valley, south of the center
    lcx, lcy = 0.16 * math.sin(1.25 * math.pi * -0.12 + 0.6) + 0.05 * math.sin(3.1 * math.pi * -0.12), -0.12
    le = ((u - lcx) / 0.15) ** 2 + ((v - lcy) / 0.30) ** 2
    le = le + 0.35 * (fbm(n, 8, 3, rng) - 0.5)
    lake = 1.0 - smoothstep(0.55, 1.0, le)
    h = floor * (1 - lake) + (-16.0 * lake ** 0.7 + 3.0) * lake
    h = h + mountains + edge
    # a couple of knolls in the meadow for line choice
    for kx, ky, kr, kh in ((-0.05, 0.32, 0.05, 28.0), (0.30, 0.10, 0.06, 45.0), (-0.12, 0.12, 0.035, 18.0)):
        r2 = ((u - kx) ** 2 + (v - ky) ** 2) / kr ** 2
        h += kh * np.exp(-r2)
    h = blur(h, 1)
    terr = Terrain("Alpine", n, sp, h)

    water_z = 0.0
    spawn_v = 0.27
    sxu = 0.16 * math.sin(1.25 * math.pi * spawn_v + 0.6) + 0.05 * math.sin(3.1 * math.pi * spawn_v)
    sx, sy = sxu * size / 2 + 40.0, spawn_v * size / 2
    lake_x, lake_y = lcx * size / 2, lcy * size / 2
    spawn_yaw = math.degrees(math.atan2(lake_y - sy, lake_x - sx))  # face the lake
    spawn = [round(sx, 1), round(sy, 1), round(float(terr.height(sx, sy)), 2), round(spawn_yaw, 1)]

    scatter = {}
    # --- forest on the valley sides
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 13.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dens = fbm(n, 12, 4, rng)
    gx, gy = terr.to_grid(x, y)
    dval = dens[np.clip(gy.astype(int), 0, n - 1), np.clip(gx.astype(int), 0, n - 1)]
    p = smoothstep(0.38, 0.62, dval) * (1 - smoothstep(30, 42, sl)) * smoothstep(water_z + 3, water_z + 12, z) \
        * (1 - smoothstep(380, 470, z))
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 90.0)
    fx, fy = x[keep], y[keep]
    # groves in the meadow near spawn to weave through
    grove_pts = []
    for gcx, gcy, gr, cnt in ((sx - 220, sy - 120, 55, 26), (sx + 160, sy - 260, 45, 18), (sx - 60, sy + 230, 60, 30),
                              (sx + 280, sy + 40, 40, 14), (lake_x - 330, lake_y + 120, 50, 22)):
        a = rng.random(cnt) * 2 * math.pi
        r = np.sqrt(rng.random(cnt)) * gr
        grove_pts.append((gcx + np.cos(a) * r, gcy + np.sin(a) * r))
    gxs = np.concatenate([g[0] for g in grove_pts])
    gys = np.concatenate([g[1] for g in grove_pts])
    gz = terr.height(gxs, gys)
    gk = (gz > water_z + 1.5) & far_from(gxs, gys, [(sx, sy)], 35.0)
    fx = np.concatenate([fx, gxs[gk]])
    fy = np.concatenate([fy, gys[gk]])
    sel = rng.permutation(len(fx))[:4200]
    fx, fy = fx[sel], fy[sel]
    half = len(fx) // 2
    scatter["pine"] = {"asset": "pine_sapling_small", "kind": "tree", "cull_m": [500, 1600],
                       "items": items(rng, terr, fx[:half], fy[:half], 6.0, 10.5, 3, sink=0.3)}
    scatter["fir"] = {"asset": "fir_sapling", "kind": "tree", "cull_m": [500, 1600],
                      "items": items(rng, terr, fx[half:], fy[half:], 6.5, 11.0, 3, sink=0.3)}

    # --- rocks: boulders on slopes and in the meadow, mossy sets in the forest
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 30.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    p = 0.35 * smoothstep(18, 35, sl) * (1 - smoothstep(55, 65, sl)) + 0.04
    keep = (rng.random(len(x)) < p) & (z > water_z - 2) & far_from(x, y, [(sx, sy)], 40.0)
    rx, ry = x[keep], y[keep]
    k2 = rng.random(len(rx)) < 0.5
    scatter["boulder"] = {"asset": "boulder_01", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, rx[k2], ry[k2], 1.5, 6.0, 1, sink=0.6, tilt=12)}
    scatter["mossrock"] = {"asset": "rock_moss_set_01", "kind": "rock", "cull_m": [0, 0],
                           "items": items(rng, terr, rx[~k2], ry[~k2], 1.2, 3.5, 6, sink=0.3, tilt=10)}
    # small mossy rocks near spawn and along the shore
    a = rng.random(500) * 2 * math.pi
    r = 20 + np.sqrt(rng.random(500)) * 650
    x, y = sx + np.cos(a) * r, sy + np.sin(a) * r
    keep = terr.height(x, y) > water_z - 0.5
    scatter["smallrock"] = {"asset": "rock_moss_set_02", "kind": "rock", "cull_m": [0, 0],
                            "items": items(rng, terr, x[keep], y[keep], 0.8, 2.2, 6, sink=0.15, tilt=8)}
    # cliff faces on steep ground
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 60.0)
    sl = terr.slope(x, y)
    keep = (sl > 38) & (rng.random(len(x)) < 0.35)
    cx, cy = x[keep][:160], y[keep][:160]
    k3 = rng.random(len(cx)) < 0.5
    scatter["cliff_a"] = {"asset": "mountainside", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx[k3], cy[k3], 1.5, 3.0, 1, sink=2.0, tilt=15)}
    scatter["cliff_b"] = {"asset": "rock_face_01", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx[~k3], cy[~k3], 2.0, 4.0, 1, sink=1.0, tilt=15)}

    # --- meadow grass + ferns near spawn and the lake shore
    x, y = jitter_points(rng, sx - 520, sy - 620, sx + 520, sy + 420, 2.6)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    gn = fbm(n, 40, 3, rng)
    gx, gy = terr.to_grid(x, y)
    gval = gn[np.clip(gy.astype(int), 0, n - 1), np.clip(gx.astype(int), 0, n - 1)]
    p = smoothstep(0.35, 0.55, gval) * (1 - smoothstep(20, 30, sl)) * smoothstep(water_z + 0.4, water_z + 1.5, z)
    keep = rng.random(len(x)) < p
    gxk, gyk = x[keep], y[keep]
    sel = rng.permutation(len(gxk))[:45000]
    scatter["grass"] = {"asset": "grass_medium_01", "kind": "grass", "cull_m": [60, 90],
                        "items": items(rng, terr, gxk[sel], gyk[sel], 2.0, 3.4, 8, sink=0.05)}
    x, y = jitter_points(rng, sx - 700, sy - 700, sx + 700, sy + 700, 7.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    p = 0.45 * (1 - smoothstep(25, 35, sl)) * smoothstep(water_z + 2, water_z + 5, z)
    keep = rng.random(len(x)) < p
    scatter["fern"] = {"asset": "fern_02", "kind": "grass", "cull_m": [70, 100],
                       "items": items(rng, terr, x[keep][:9000], y[keep][:9000], 1.5, 2.6, 4, sink=0.05)}

    # --- fallen logs (fly under the raised ones) and stumps
    logs = []
    for i in range(16):
        a = rng.random() * 2 * math.pi
        r = 80 + rng.random() * 600
        lx, ly = sx + math.cos(a) * r, sy + math.sin(a) * r
        if terr.height(lx, ly) < water_z + 1:
            continue
        logs.append((lx, ly))
    lx = np.array([p[0] for p in logs])
    ly = np.array([p[1] for p in logs])
    scatter["log"] = {"asset": "dead_tree_trunk_02", "kind": "rock", "cull_m": [0, 0],
                      "items": items(rng, terr, lx, ly, 1.6, 2.6, 1, sink=0.2, tilt=5)}
    a = rng.random(40) * 2 * math.pi
    r = 60 + rng.random(40) * 700
    x, y = sx + np.cos(a) * r, sy + np.sin(a) * r
    keep = terr.height(x, y) > water_z + 1
    scatter["stump"] = {"asset": "tree_stump_01", "kind": "rock", "cull_m": [0, 0],
                        "items": items(rng, terr, x[keep], y[keep], 1.0, 1.8, 1, sink=0.1)}

    # --- gates: a loop around the lake
    gates = []
    ng = 12
    for i in range(ng):
        t = 2 * math.pi * i / ng
        ex = lake_x + math.cos(t) * 0.15 * size / 2 * 1.05
        ey = lake_y + math.sin(t) * 0.30 * size / 2 * 1.05
        gz = max(float(terr.height(ex, ey)), water_z) + 2.0 + 3.0 * (i % 3)
        tx, ty = -math.sin(t) * 0.15, math.cos(t) * 0.30
        yaw = math.degrees(math.atan2(ty, tx))
        gates.append(gate_row(ex, ey, gz, yaw, 3.5, 3.5, i % 3))
    # dive gates (flat, horizontal) on the knoll tops
    for kx, ky in ((-0.05, 0.32), (0.30, 0.10)):
        gx_, gy_ = kx * size / 2, ky * size / 2
        gates.append(gate_row(gx_, gy_, float(terr.height(gx_, gy_)) + 9.0, 0.0, 4.0, 4.0, 3, pitch=90.0))

    # --- rock arches on the meadow
    arches = []
    for ax, ay, span, hgt, yaw in ((sx - 120, sy - 330, 26.0, 18.0, 20.0), (lake_x + 260, lake_y - 380, 40.0, 26.0, -35.0)):
        arches.append([round(ax, 1), round(ay, 1), round(float(terr.height(ax, ay)) - 1.5, 2), span, hgt, 4.5, yaw, "quarry_wall"])

    layout = {
        "spawn": spawn, "water_z_m": water_z, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": gates, "arches": arches, "boxes": [], "cylinders": [], "tubes": [],
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- canyon

def polyline_distance(X, Y, pts):
    d = np.full(X.shape, 1e9)
    for (x0, y0), (x1, y1) in zip(pts[:-1], pts[1:]):
        vx, vy = x1 - x0, y1 - y0
        L2 = vx * vx + vy * vy
        t = np.clip(((X - x0) * vx + (Y - y0) * vy) / L2, 0, 1)
        d = np.minimum(d, np.hypot(X - (x0 + t * vx), Y - (y0 + t * vy)))
    return d


def meander(rng, start, end, segs, amp):
    pts = []
    sx, sy = start
    ex, ey = end
    nx, ny = -(ey - sy), ex - sx
    L = math.hypot(nx, ny)
    nx, ny = nx / L, ny / L
    ph = rng.random() * 6.28
    for i in range(segs + 1):
        t = i / segs
        off = amp * (math.sin(t * 9.0 + ph) * 0.6 + math.sin(t * 23.0 + 2 * ph) * 0.25) * math.sin(math.pi * t) ** 0.3
        pts.append((sx + (ex - sx) * t + nx * off, sy + (ey - sy) * t + ny * off))
    return pts


def build_canyon():
    rng = np.random.default_rng(2202)
    n, sp = 1025, 3.5
    size = (n - 1) * sp
    c = np.arange(n) * sp - size / 2
    X, Y = np.meshgrid(c, c)
    u, v = X / (size / 2), Y / (size / 2)
    warp = fbm(n, 6, 4, rng) - 0.5
    plateau_h = 150.0

    # plateau covers the north/east, open plain with buttes in the south-west
    pmask = smoothstep(-0.25, 0.05, (u + v) * 0.7 + 0.5 * warp + 0.15)
    # main canyon + two side branches, carved through the plateau
    main = meander(rng, (-0.55 * size / 2, -0.35 * size / 2), (0.95 * size / 2, 0.85 * size / 2), 120, 260.0)
    b1 = meander(rng, (0.15 * size / 2, 0.20 * size / 2), (-0.20 * size / 2, 0.95 * size / 2), 80, 140.0)
    b2 = meander(rng, (0.45 * size / 2, 0.45 * size / 2), (0.95 * size / 2, -0.15 * size / 2), 80, 140.0)
    dn = 25.0 * (fbm(n, 14, 4, rng) - 0.5)
    dm = polyline_distance(X, Y, main) + dn
    db = np.minimum(polyline_distance(X, Y, b1), polyline_distance(X, Y, b2)) + dn
    carve = np.maximum(1 - smoothstep(55.0, 85.0, dm), 1 - smoothstep(30.0, 52.0, db))
    top = pmask * (1 - carve)

    # buttes / mesas on the plain
    mesas = []
    for _ in range(14):
        for _try in range(30):
            mx, my = (rng.random() * 1.5 - 0.95) * size / 2, (rng.random() * 1.5 - 0.95) * size / 2
            if pmask[int((my + size / 2) / sp), int((mx + size / 2) / sp)] < 0.05 and math.hypot(mx - main[10][0], my - main[10][1]) > 180:
                break
        r = 40 + rng.random() * 110
        mesas.append((mx, my, r, 0.45 + rng.random() * 0.6))
    edge_n = fbm(n, 28, 4, rng) - 0.5
    for mx, my, r, hf in mesas:
        ang = np.arctan2(Y - my, X - mx)
        lobes = 0.18 * np.sin(3 * ang + mx) + 0.1 * np.sin(5 * ang + my)
        rr = np.hypot(X - mx, Y - my) / r * (1 + lobes) + 0.9 * edge_n + 0.3 * warp
        top = np.maximum(top, (1 - smoothstep(0.85, 1.0, rr)) * hf)

    # terraces: sandstone strata with steep risers
    t = top * plateau_h
    steps = 5.0
    k = t / plateau_h * steps
    frac = k - np.floor(k)
    riser = smoothstep(0.55, 0.95, frac)
    terr_h = (np.floor(k) + riser) / steps * plateau_h
    h = np.where(top > 0.02, 0.55 * terr_h + 0.45 * t, t)
    # floor: dunes and drainage
    dunes = 7.0 * (ridged(n, 16, 3, rng) - 0.4) * smoothstep(0.3, 0.7, fbm(n, 5, 3, rng)) + 6.0 * (fbm(n, 9, 5, rng) - 0.5)
    h = h + dunes * (1 - top) + 4.0 * (fbm(n, 30, 4, rng) - 0.5) * top
    edge = smoothstep(0.80 + 0.12 * warp, 1.0, np.maximum(np.abs(u), np.abs(v))) * (90.0 + 120.0 * fbm(n, 8, 4, rng))
    h = blur(np.maximum(h, edge), 1)
    terr = Terrain("Canyon", n, sp, h)

    # spawn on the canyon floor in the main canyon, looking downstream (toward the low sun in the north-east)
    si = 34
    sx, sy = main[si]
    nxp, nyp = main[si + 3]
    spawn_yaw = math.degrees(math.atan2(nyp - sy, nxp - sx))
    spawn = [round(sx, 1), round(sy, 1), round(float(terr.height(sx, sy)), 2), round(spawn_yaw, 1)]

    scatter = {}
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 9.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    flat = 1 - smoothstep(10, 20, sl)
    near = np.hypot(x - sx, y - sy)
    p = flat * (0.18 + 0.5 * (1 - smoothstep(300, 1200, near))) * (z < 40)
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 25.0)
    k1 = rng.random(keep.sum()) < 0.55
    scx, scy = x[keep], y[keep]
    scatter["shrub"] = {"asset": "shrub_04", "kind": "grass", "cull_m": [90, 140],
                        "items": items(rng, terr, scx[k1][:12000], scy[k1][:12000], 2.5, 5.0, 1, sink=0.05)}
    scatter["rooibos"] = {"asset": "wild_rooibos_bush", "kind": "grass", "cull_m": [110, 160],
                          "items": items(rng, terr, scx[~k1][:9000], scy[~k1][:9000], 1.6, 3.2, 5, sink=0.05)}

    # boulders at the foot of the walls (low ground, steep neighbourhood)
    slb = blur(terr.slope_deg, 6)
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 14.0)
    gx, gy = terr.to_grid(x, y)
    nb = slb[np.clip(gy.astype(int), 0, n - 1), np.clip(gx.astype(int), 0, n - 1)]
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    p = 0.45 * smoothstep(12, 30, nb) * (1 - smoothstep(25, 40, sl))
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 30.0)
    bx, by = x[keep], y[keep]
    kk = rng.random(len(bx))
    scatter["boulder_a"] = {"asset": "namaqualand_boulder_02", "kind": "rock", "cull_m": [0, 0],
                            "items": items(rng, terr, bx[kk < 0.4], by[kk < 0.4], 2.0, 7.0, 1, sink=0.5, tilt=12)}
    scatter["boulder_b"] = {"asset": "namaqualand_boulder_05", "kind": "rock", "cull_m": [0, 0],
                            "items": items(rng, terr, bx[(kk >= 0.4) & (kk < 0.8)], by[(kk >= 0.4) & (kk < 0.8)], 2.0, 6.0, 1, sink=0.3, tilt=12)}
    scatter["cliffrock"] = {"asset": "namaqualand_cliff_01", "kind": "rock", "cull_m": [0, 0],
                            "items": items(rng, terr, bx[kk >= 0.92], by[kk >= 0.92], 1.2, 2.6, 1, sink=1.0, tilt=10)}
    # big rock towers / hoodoos on the plain to weave around
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 70.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    keep = (sl < 12) & (z < 25) & (rng.random(len(x)) < 0.22) & far_from(x, y, [(sx, sy)], 60.0)
    scatter["hoodoo"] = {"asset": "namaqualand_cliff_02", "kind": "rock", "cull_m": [0, 0],
                         "items": items(rng, terr, x[keep], y[keep], 1.0, 2.4, 1, sink=1.0, tilt=6)}
    # quiver trees and dead trunks on the plain
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 40.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    keep = (sl < 14) & (z < 30) & (rng.random(len(x)) < 0.18) & far_from(x, y, [(sx, sy)], 30.0)
    qx, qy = x[keep], y[keep]
    q = rng.random(len(qx))
    scatter["quiver_a"] = {"asset": "quiver_tree_01", "kind": "tree", "cull_m": [0, 0],
                           "items": items(rng, terr, qx[q < 0.4], qy[q < 0.4], 2.2, 3.4, 1, sink=0.2)}
    scatter["quiver_b"] = {"asset": "quiver_tree_02", "kind": "tree", "cull_m": [0, 0],
                           "items": items(rng, terr, qx[(q >= 0.4) & (q < 0.75)], qy[(q >= 0.4) & (q < 0.75)], 3.0, 4.5, 1, sink=0.2)}
    scatter["deadtrunk"] = {"asset": "dead_quiver_trunk", "kind": "tree", "cull_m": [0, 0],
                            "items": items(rng, terr, qx[q >= 0.75], qy[q >= 0.75], 2.0, 3.2, 1, sink=0.1, tilt=8)}

    # gates through the main canyon
    gates = []
    for gi, idx in enumerate(range(si + 6, len(main) - 8, 7)):
        gx_, gy_ = main[idx]
        nx_, ny_ = main[idx + 1]
        yaw = math.degrees(math.atan2(ny_ - gy_, nx_ - gx_))
        gates.append(gate_row(gx_, gy_, float(terr.height(gx_, gy_)) + 4.0 + 6.0 * (gi % 3), yaw, 4.0, 4.0, gi % 3))
        if len(gates) >= 12:
            break

    # arches: one across the canyon near spawn, others on the plain
    arches = []
    ax, ay = main[si + 12]
    bx_, by_ = main[si + 13]
    cyaw = math.degrees(math.atan2(by_ - ay, bx_ - ax))
    arches.append([round(ax, 1), round(ay, 1), round(float(terr.height(ax, ay)) - 2.0, 2), 120.0, 70.0, 12.0, cyaw + 90.0, "sandstone_cracks"])
    for _ in range(4):
        for _try in range(50):
            px, py = (rng.random() * 1.4 - 0.9) * size / 2, (rng.random() * 1.4 - 0.9) * size / 2
            if terr.slope(px, py) < 8 and terr.height(px, py) < 15 and math.hypot(px - sx, py - sy) > 150:
                break
        span = 35 + rng.random() * 50
        arches.append([round(px, 1), round(py, 1), round(float(terr.height(px, py)) - 2.0, 2), round(span, 1),
                       round(span * (0.55 + rng.random() * 0.3), 1), round(5 + span * 0.08, 1), round(rng.random() * 180, 1), "sandstone_cracks"])

    layout = {
        "spawn": spawn, "water_z_m": None, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": gates, "arches": arches, "boxes": [], "cylinders": [], "tubes": [],
        "paths": {"main": [[round(a, 1), round(b, 1)] for a, b in main]},
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- bando

class Kit:
    """Boxes are [cx, cy, cz, sx, sy, sz, yaw_deg, material] in meters (center + full size)."""

    def __init__(self):
        self.boxes = []
        self.cyl = []
        self.tubes = []

    def box(self, cx, cy, cz, sx, sy, sz, mat, yaw=0.0, pitch=0.0):
        row = [round(cx, 3), round(cy, 3), round(cz, 3), round(sx, 3), round(sy, 3), round(sz, 3), yaw, mat]
        if pitch:
            row.append(pitch)  # optional 9th field: pitch in degrees (ramps)
        self.boxes.append(row)

    def wall_x(self, x0, x1, y, z0, height, thick, mat, openings=()):
        """Wall along +x from x0..x1 at y. openings: (xa, xb, za, zb) holes."""
        # split into vertical strips at opening edges, fill everything not inside an opening
        xs = sorted({x0, x1, *[o[0] for o in openings], *[o[1] for o in openings]})
        for xa, xb in zip(xs[:-1], xs[1:]):
            if xb - xa < 1e-3:
                continue
            mid = 0.5 * (xa + xb)
            holes = sorted([(o[2], o[3]) for o in openings if o[0] <= mid <= o[1]])
            z = z0
            for za, zb in holes:
                if za > z:
                    self.box(mid, y, (z + za) / 2, xb - xa, thick, za - z, mat)
                z = max(z, zb)
            if z0 + height > z:
                self.box(mid, y, (z + z0 + height) / 2, xb - xa, thick, z0 + height - z, mat)

    def wall_y(self, y0, y1, x, z0, height, thick, mat, openings=()):
        start = len(self.boxes)
        self.wall_x(y0, y1, x, z0, height, thick, mat, openings)
        for b in self.boxes[start:]:
            b[0], b[1] = b[1], b[0]
            b[3], b[4] = b[4], b[3]


def build_bando():
    rng = np.random.default_rng(3303)
    n, sp = 257, 5.0
    size = (n - 1) * sp
    c = np.arange(n) * sp - size / 2
    X, Y = np.meshgrid(c, c)
    r = np.maximum(np.abs(X), np.abs(Y))
    hills = 18.0 * (fbm(n, 5, 5, rng) - 0.35)
    pad = 1 - smoothstep(170, 260, r)
    h = hills * (1 - pad) + 0.25 * (fbm(n, 30, 3, rng) - 0.5) * pad
    h += smoothstep(450, 640, r) * 60.0
    h = blur(h, 2)
    # flatten the yard exactly to z=0 so the buildings sit flush
    h = np.where(r < 175, 0.0, h)
    terr = Terrain("Bando", n, sp, h)

    k = Kit()
    W = "concrete_wall_008"
    P = "painted_concrete"
    F = "damaged_concrete_floor"
    M = "rusty_metal_02"
    C = "rusty_corrugated_iron"
    G = "metal_grate_rusty"

    # ---- main hall: 84 x 36 x 16 m, centred at (0, 0)
    hx0, hx1, hy0, hy1, hh = -42.0, 42.0, -18.0, 18.0, 16.0
    t = 0.6
    win = [(xa, xa + 5.0, 4.0, 9.5) for xa in np.arange(-38.0, 36.0, 8.0)]
    win_hi = [(xa + 1.0, xa + 4.0, 11.5, 14.0) for xa in np.arange(-38.0, 36.0, 8.0)]
    # long walls: windows, a big loading door on the south side, a blown-out section on the north
    k.wall_x(hx0, hx1, hy0, 0, hh, t, P, win + win_hi + [(-6.0, 6.0, 0.0, 8.0)])
    k.wall_x(hx0, hx1, hy1, 0, hh, t, W, win + win_hi + [(18.0, 30.0, 0.0, 12.5)])
    # end walls with roller doors
    k.wall_y(hy0, hy1, hx0, 0, hh, t, W, [(-5.0, 5.0, 0.0, 9.0), (-14.0, -9.0, 5.0, 9.0), (9.0, 14.0, 5.0, 9.0)])
    k.wall_y(hy0, hy1, hx1, 0, hh, t, P, [(-5.0, 5.0, 0.0, 9.0)])
    k.box(0, 0, -0.15, 86, 38, 0.3, F)  # slab
    # columns + roof trusses every 12 m
    for xc in np.arange(-36.0, 37.0, 12.0):
        for yc in (-9.0, 9.0):
            k.box(xc, yc, hh / 2, 0.6, 0.6, hh, M)
        k.box(xc, 0, hh - 0.4, 0.5, 36.0, 0.8, M)  # truss beam
    # roof panels with missing ones (holes to dive through)
    holes = {(1, 0), (3, 1), (4, 2), (6, 0), (2, 2)}
    for i, xa in enumerate(np.arange(hx0, hx1, 12.0)):
        for j, ya in enumerate((hy0, hy0 + 12.0, hy0 + 24.0)):
            if (i, j) in holes:
                continue
            k.box(xa + 6.0, ya + 6.0, hh + 0.15, 12.0, 12.0, 0.3, C)
    # catwalk along the hall at 8 m, plus a crane beam at 12.5 m
    k.box(0, 9.0 - 1.6, 8.0, 76.0, 2.0, 0.15, G)
    for xa in np.arange(-37.0, 38.0, 4.0):
        k.box(xa, 9.0 - 2.55, 8.55, 0.08, 0.08, 1.1, M)
    k.box(0, 9.0 - 2.55, 9.1, 76.0, 0.08, 0.08, M)
    k.box(0, -4.0, 12.5, 80.0, 0.8, 1.2, M)
    k.box(-10.0, 0, 12.5, 1.2, 36.0, 1.0, M)  # crane bridge
    # machinery blocks inside
    for mx, my, sx_, sy_, sz_ in ((-25, -4, 8, 4, 3), (-8, 5, 5, 5, 4.5), (12, -6, 10, 3, 2.5), (28, 3, 4, 8, 5)):
        k.box(mx, my, sz_ / 2, sx_, sy_, sz_, M)

    # ---- office block: 3 storeys, open sides like a parking deck, at (70, -55)
    ox, oy = 72.0, -58.0
    for lvl in range(4):
        z = lvl * 4.5
        if lvl == 0:
            k.box(ox, oy, -0.15, 26, 18, 0.3, F)
            continue
        # slab with a stairwell hole
        k.box(ox - 4.0, oy, z, 18, 18, 0.35, F)
        k.box(ox + 9.0, oy - 4.5, z, 8, 9, 0.35, F)
        if lvl == 3:
            k.box(ox + 9.0, oy + 4.5, z, 8, 9, 0.35, F)
    for cxo in (-12.0, -4.0, 4.0, 12.0):
        for cyo in (-8.0, 0.0, 8.0):
            k.box(ox + cxo, oy + cyo, 6.75, 0.7, 0.7, 13.5, W)
    k.wall_x(ox - 13, ox + 13, oy + 9, 0, 13.5, 0.4, P, [(xa, xa + 3.0, z0 + 1.0, z0 + 3.5) for xa in (-11.0, -5.0, 1.0, 7.0) for z0 in (0.0, 4.5, 9.0)])

    # ---- chimney: hollow tube with a bottom opening, at (-70, 40)
    k.tubes.append([-70.0, 40.0, 0.0, 2.6, 48.0, 0.0, "concrete_wall_008"])
    k.box(-70.0, 40.0, 1.0, 9.0, 9.0, 2.0, W)  # plinth (opening is cut in the tube above it)
    # ---- silos + gantry
    for sxs in (-40.0, -28.0):
        k.cyl.append([sxs, 62.0, 11.0, 4.5, 22.0, 0.0, 0.0, M])
    k.box(-34.0, 62.0, 17.0, 3.0, 2.0, 0.2, G)
    k.box(-34.0, 62.0, 17.6, 3.0, 0.08, 1.2, M)
    k.box(-34.0, 60.0, 9.0, 1.5, 1.5, 18.0, M)
    k.box(-34.0, 64.0, 9.0, 1.5, 1.5, 18.0, M)

    # ---- pipe rack: 130 m long, portals every 10 m, three pipe levels
    pr_y = -40.0
    for xa in np.arange(-70.0, 61.0, 10.0):
        k.box(xa, pr_y - 3.0, 5.5, 0.5, 0.5, 11.0, M)
        k.box(xa, pr_y + 3.0, 5.5, 0.5, 0.5, 11.0, M)
        for zl in (4.0, 7.5, 11.0):
            k.box(xa, pr_y, zl, 0.4, 6.6, 0.4, M)
    for zl, rad, yo in ((4.0, 0.45, -1.8), (4.0, 0.3, 0.2), (7.5, 0.6, 1.5), (11.0, 0.35, -1.0), (11.0, 0.35, 1.0)):
        k.cyl.append([-5.0, pr_y + yo, zl + rad + 0.2, rad, 130.0, 90.0, 0.0, M])

    # ---- shipping containers in the yard (some stacked)
    conts = []
    for _ in range(26):
        for _try in range(60):
            cx_, cy_ = (rng.random() * 2 - 1) * 150.0, (rng.random() * 2 - 1) * 150.0
            yaw = float(rng.choice([0.0, 90.0, 15.0, -20.0]))
            if abs(cx_) < 52 and abs(cy_) < 28:
                continue
            if abs(cx_ - ox) < 20 and abs(cy_ - oy) < 16:
                continue
            if abs(cy_ - pr_y) < 7 and -75 < cx_ < 65:
                continue
            if math.hypot(cx_ + 70, cy_ - 40) < 10 or (abs(cx_ + 34) < 14 and abs(cy_ - 62) < 9):
                continue
            if any(math.hypot(cx_ - a, cy_ - b) < 15 for a, b in conts):
                continue
            break
        conts.append((cx_, cy_))
        stack = 1 + int(rng.random() < 0.35) + int(rng.random() < 0.15)
        for s in range(stack):
            k.box(cx_, cy_, 1.3 + s * 2.6, 12.0, 2.44, 2.6, C, yaw + (rng.random() - 0.5) * 6 * s)

    spawn_x, spawn_y = -110.0, -95.0
    spawn_yaw = math.degrees(math.atan2(0 - spawn_y, 0 - spawn_x))
    spawn = [spawn_x, spawn_y, 0.0, round(spawn_yaw, 1)]

    scatter = {}
    # overgrowth: grass, shrubs, ferns in the yard and through the hall (holes in the roof)
    x, y = jitter_points(rng, -170, -170, 170, 170, 2.4)
    occupied = np.zeros(len(x), dtype=bool)
    for b in k.boxes:
        if b[5] > 1.0 and b[2] - b[5] / 2 < 0.5:  # anything standing on the ground
            occupied |= (np.abs(x - b[0]) < b[3] / 2 + 0.5) & (np.abs(y - b[1]) < b[4] / 2 + 0.5) & (b[3] < 30)
    gn = fbm(n, 24, 3, rng)
    gx, gy = terr.to_grid(x, y)
    gval = gn[np.clip(gy.astype(int), 0, n - 1), np.clip(gx.astype(int), 0, n - 1)]
    p = smoothstep(0.42, 0.62, gval)
    keep = (rng.random(len(x)) < p) & ~occupied & far_from(x, y, [(spawn_x, spawn_y)], 6.0)
    gxk, gyk = x[keep], y[keep]
    sel = rng.permutation(len(gxk))[:22000]
    scatter["grass"] = {"asset": "grass_medium_01", "kind": "grass", "cull_m": [55, 80],
                        "items": items(rng, terr, gxk[sel], gyk[sel], 2.2, 3.6, 8, sink=0.03)}
    kk = rng.random(len(gxk))
    scatter["shrub"] = {"asset": "shrub_04", "kind": "grass", "cull_m": [70, 100],
                        "items": items(rng, terr, gxk[kk < 0.06], gyk[kk < 0.06], 3.0, 6.0, 1, sink=0.03)}
    scatter["fern"] = {"asset": "fern_02", "kind": "grass", "cull_m": [60, 90],
                       "items": items(rng, terr, gxk[(kk > 0.06) & (kk < 0.10)], gyk[(kk > 0.06) & (kk < 0.10)], 1.6, 2.6, 4, sink=0.03)}
    # tree belt around the yard
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 11.0)
    rr = np.maximum(np.abs(x), np.abs(y))
    keep = (rr > 185) & (rr < 520) & (rng.random(len(x)) < 0.55)
    tx, ty = x[keep], y[keep]
    half = len(tx) // 2
    scatter["pine"] = {"asset": "pine_sapling_small", "kind": "tree", "cull_m": [400, 1100],
                       "items": items(rng, terr, tx[:half], ty[:half], 6.0, 10.0, 3, sink=0.3)}
    scatter["fir"] = {"asset": "fir_sapling", "kind": "tree", "cull_m": [400, 1100],
                      "items": items(rng, terr, tx[half:], ty[half:], 6.5, 10.5, 3, sink=0.3)}
    # a few trees growing inside the hall and the yard
    inner = [(-30.0, -2.0), (5.0, 2.0), (22.0, -3.0), (-95, 20), (-120, -30), (40, 80), (110, 30), (95, -120)]
    ix_ = np.array([p_[0] for p_ in inner])
    iy_ = np.array([p_[1] for p_ in inner])
    scatter["innerpine"] = {"asset": "pine_sapling_small", "kind": "tree", "cull_m": [0, 0],
                            "items": items(rng, terr, ix_, iy_, 5.0, 8.0, 3, sink=0.2)}
    # props
    props = {"barrier": ("concrete_road_barrier", 40), "barrel_a": ("Barrel_01", 50), "barrel_b": ("barrel_03", 40),
             "ubox": ("utility_box_01", 16), "lamp": ("street_lamp_01", 14)}
    for key, (asset, cnt) in props.items():
        pts = []
        while len(pts) < cnt:
            px, py = (rng.random() * 2 - 1) * 160.0, (rng.random() * 2 - 1) * 160.0
            if any(abs(px - b[0]) < b[3] / 2 + 1 and abs(py - b[1]) < b[4] / 2 + 1 and b[2] - b[5] / 2 < 0.5 and b[5] > 1.0
                   for b in k.boxes):
                continue
            pts.append((px, py))
        x = np.array([p_[0] for p_ in pts])
        y = np.array([p_[1] for p_ in pts])
        scatter[key] = {"asset": asset, "kind": "prop", "cull_m": [0, 0],
                        "items": items(rng, terr, x, y, 1.0, 1.0 if key == "lamp" else 1.15, 1, sink=0.0)}
    gates = [
        gate_row(-42.0, 0.0, 4.0, 0.0, 3.5, 3.5, 0),          # in through the west roller door
        gate_row(-20.0, -9.0 + 0.0, 4.5, 0.0, 3.0, 3.0, 1),   # between the columns
        gate_row(0.0, -18.0, 4.0, 90.0, 4.0, 4.0, 2),          # out the south loading door
        gate_row(-5.0, pr_y, 2.0, 0.0, 3.0, 2.5, 0),           # under the pipe rack
        gate_row(ox, oy, 6.5, 0.0, 3.0, 2.5, 1),               # through the office deck
        gate_row(-34.0, 62.0, 12.0, 0.0, 3.0, 3.0, 2),         # under the silo gantry
        gate_row(-70.0, 40.0, 50.0, 0.0, 4.0, 4.0, 3, pitch=90.0),  # chimney dive
        gate_row(24.0, 18.0, 6.0, 90.0, 5.0, 5.0, 0),          # through the blown-out wall
    ]
    layout = {
        "spawn": spawn, "water_z_m": None, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": gates, "arches": [], "boxes": k.boxes, "cylinders": k.cyl, "tubes": k.tubes,
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- shared helpers (new maps)

def polyline_nearest(X, Y, pts):
    """Distance to a polyline and the arclength of the closest point on it."""
    d = np.full(X.shape, 1e9)
    s = np.zeros(X.shape)
    acc = 0.0
    for (x0, y0), (x1, y1) in zip(pts[:-1], pts[1:]):
        vx, vy = x1 - x0, y1 - y0
        L2 = vx * vx + vy * vy
        L = math.sqrt(L2)
        t = np.clip(((X - x0) * vx + (Y - y0) * vy) / L2, 0, 1)
        dd = np.hypot(X - (x0 + t * vx), Y - (y0 + t * vy))
        m = dd < d
        d = np.where(m, dd, d)
        s = np.where(m, acc + t * L, s)
        acc += L
    return d, s


def polyline_length(pts):
    return sum(math.hypot(x1 - x0, y1 - y0) for (x0, y0), (x1, y1) in zip(pts[:-1], pts[1:]))


def polyline_at(pts, s):
    """(x, y, heading_deg) at arclength s."""
    acc = 0.0
    for (x0, y0), (x1, y1) in zip(pts[:-1], pts[1:]):
        L = math.hypot(x1 - x0, y1 - y0)
        if acc + L >= s or (x1, y1) == pts[-1]:
            t = min(max((s - acc) / L, 0.0), 1.0)
            return x0 + t * (x1 - x0), y0 + t * (y1 - y0), math.degrees(math.atan2(y1 - y0, x1 - x0))
        acc += L
    x0, y0 = pts[-2]
    x1, y1 = pts[-1]
    return x1, y1, math.degrees(math.atan2(y1 - y0, x1 - x0))


def rows_at(rng, xs, ys, zs, scale_lo, scale_hi, nvar, yaws=None, tilt=0.0):
    """Scatter rows at explicit heights (rooftops, decks, ...). Same format as items()."""
    out = []
    for i, (x, y, z) in enumerate(zip(xs, ys, zs)):
        yaw = float(yaws[i]) if yaws is not None else float(rng.random() * 360.0)
        p = float((rng.random() - 0.5) * 2 * tilt)
        r = float((rng.random() - 0.5) * 2 * tilt)
        s = float(scale_lo + rng.random() * (scale_hi - scale_lo))
        out.append([round(float(x), 2), round(float(y), 2), round(float(z), 2), round(yaw, 2), round(p, 2), round(r, 2),
                    round(s, 2), int(rng.integers(0, max(1, nvar)))])
    return out


def sample_field(field, terr, x, y):
    gx, gy = terr.to_grid(x, y)
    n = field.shape[0]
    return field[np.clip(np.asarray(gy).astype(int), 0, n - 1), np.clip(np.asarray(gx).astype(int), 0, n - 1)]


def lift_gate(terr, g, clearance=1.5):
    """Raise a vertical gate so its bottom bar clears the terrain under its full width."""
    x, y, z, yaw, pitch, w, h = g[:7]
    if pitch:
        ground = float(terr.height(x, y))
        if z < ground + clearance + 2.0:
            g[2] = round(ground + clearance + 2.0, 2)
        return g
    a = math.radians(yaw + 90.0)
    off = np.linspace(-w / 2 - 0.3, w / 2 + 0.3, 7)
    ground = float(np.max(terr.height(x + np.cos(a) * off, y + np.sin(a) * off)))
    if z - h / 2 - 0.2 < ground + clearance:
        g[2] = round(ground + clearance + h / 2 + 0.2, 2)
    return g


# ----------------------------------------------------------------------------- coast

def build_coast():
    rng = np.random.default_rng(4404)
    n, sp = 769, 4.0
    size = (n - 1) * sp
    c = np.arange(n) * sp - size / 2
    X, Y = np.meshgrid(c, c)
    warp = fbm(n, 7, 4, rng) - 0.5

    # main island: a lobed blob, cliffs on the west / south-west, beaches on the east
    icx, icy, R0 = -260.0, 80.0, 700.0

    def radius(a):
        return R0 * (1 + 0.16 * np.sin(3 * a + 0.7) + 0.09 * np.sin(5 * a + 2.1) + 0.05 * np.sin(9 * a + 0.3))

    ang = np.arctan2(Y - icy, X - icx)
    rr = np.hypot(X - icx, Y - icy) / radius(ang) + 0.22 * warp
    cliffw = smoothstep(-0.2, 0.55, -np.cos(ang - 0.35))      # 1 on the cliff coast (around 200 deg)
    core = smoothstep(0.95, 0.45, rr)
    ridge = ridged(n, 5, 6, rng)
    # volcanic spine: a peak north-west of centre with ridges and steep valleys running to the sea
    pk = np.exp(-(((X - icx + 120.0) / 330.0) ** 2 + ((Y - icy - 60.0) / 260.0) ** 2))
    hills = (20.0 + 150.0 * (0.65 * ridge + 0.35 * fbm(n, 6, 5, rng))) * core ** 1.1 + 170.0 * pk * (0.6 + 0.6 * ridge)
    beach = -1.2 + 6.5 * smoothstep(1.0, 0.88, rr)
    land_beach = beach + hills * smoothstep(0.97, 0.84, rr)
    plateau = 55.0 + 55.0 * fbm(n, 9, 4, rng)
    lip = smoothstep(1.0, 0.958, rr + 0.025 * (fbm(n, 40, 3, rng) - 0.5))
    land_cliff = np.maximum(-6.0 + (plateau + 6.0) * lip, land_beach)
    land = land_beach * (1 - cliffw) + land_cliff * cliffw
    sea = -2.0 - 26.0 * smoothstep(1.0, 1.45, rr) - 4.0 * (fbm(n, 12, 4, rng) - 0.5)
    h = np.where(rr < 1.0, land, sea)

    # two small beach islets east of the island (fly between them)
    islets = [(icx + 1010.0, icy - 160.0, 75.0, 9.0), (icx + 930.0, icy + 260.0, 55.0, 6.0)]
    for x0, y0, r0, hh in islets:
        d = np.hypot(X - x0, Y - y0) / r0 + 0.25 * warp
        h = np.maximum(h, -2.0 + (hh + 2.0) * np.clip(1 - smoothstep(0.35, 1.0, d), 0, 1) ** 0.8)

    # sea stacks off the cliff coast
    edge_n = fbm(n, 30, 3, rng) - 0.5
    stacks = []
    for a_deg, f, r0, H in ((148, 1.07, 15, 52), (166, 1.15, 22, 84), (194, 1.06, 12, 44), (204, 1.18, 18, 66),
                            (231, 1.08, 26, 92), (247, 1.16, 13, 50), (266, 1.07, 16, 60)):
        a = math.radians(a_deg)
        R = float(radius(np.array(a)))
        for _ in range(8):
            x0, y0 = icx + math.cos(a) * R * f, icy + math.sin(a) * R * f
            if float(sample_field(h, Terrain_probe(n, sp), x0, y0)) < -1.5:
                break
            f += 0.04
        stacks.append((x0, y0, float(r0), float(H)))
        d = np.hypot(X - x0, Y - y0)
        rel = d / (r0 * (1 + 0.35 * edge_n))
        s = 1 - smoothstep(0.72, 1.0, rel)
        top = H * (0.9 + 0.1 * (1 - np.clip(d / r0, 0, 1)))
        h = np.maximum(h, -3.0 + (top + 3.0) * s)
    h = blur(h, 1)
    terr = Terrain("Coast", n, sp, h)
    water_z = 0.0

    # rock arches standing in the sea along the cliff coast (legs radial, so the coastal line flies through)
    arches = []
    for a_deg, span, hgt in ((180, 46.0, 34.0), (217, 56.0, 42.0), (285, 40.0, 30.0)):
        a = math.radians(a_deg)
        R = float(radius(np.array(a)))
        f = 0.95
        for _ in range(40):   # walk out from the cliff until the arch centre stands in the sea
            ax, ay = icx + math.cos(a) * R * f, icy + math.sin(a) * R * f
            if float(terr.height(ax, ay)) < -2.0 and float(terr.height(ax + math.cos(a) * span * 0.3, ay + math.sin(a) * span * 0.3)) < -1.0:
                break
            f += 0.01
        assert all(math.hypot(ax - sx_, ay - sy_) > sr + span / 2 + 4 for sx_, sy_, sr, _ in stacks), a_deg
        arches.append([round(ax, 1), round(ay, 1), -3.0, span, hgt, 9.0, float(a_deg), "seaside_rock"])

    # spawn on the east beach, facing north along the shore
    sx = sy = None
    for a_deg in (8, 0, 16, -8, 24):
        a = math.radians(a_deg)
        R = float(radius(np.array(a)))
        for f in np.linspace(1.0, 0.8, 41):
            px, py = icx + math.cos(a) * R * f, icy + math.sin(a) * R * f
            hz = float(terr.height(px, py))
            if 1.8 < hz < 4.0 and float(terr.slope(px, py)) < 9:
                sx, sy = px, py
                break
        if sx is not None:
            break
    spawn_yaw = 8.0 + 90.0
    spawn = [round(float(sx), 1), round(float(sy), 1), round(float(terr.height(sx, sy)), 2), round(spawn_yaw, 1)]

    scatter = {}
    # --- island trees on the hills (broadleaf; Poly Haven has no palms)
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 11.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dens = sample_field(fbm(n, 10, 4, rng), terr, x, y)
    p = smoothstep(0.40, 0.62, dens) * (1 - smoothstep(24, 32, sl)) * smoothstep(5.0, 9.0, z)
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 35.0)
    tx, ty = x[keep], y[keep]
    sel = rng.permutation(len(tx))[:900]
    scatter["islandtree"] = {"asset": "island_tree_02", "kind": "tree", "cull_m": [450, 1300],
                             "items": items(rng, terr, tx[sel], ty[sel], 2.0, 3.2, 1, sink=0.3)}
    # --- shrubs and grass
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 9.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    keep = (z > 3.2) & (sl < 30) & (rng.random(len(x)) < 0.22)
    sel = rng.permutation(int(keep.sum()))[:2600]
    scatter["shrub"] = {"asset": "shrub_01", "kind": "grass", "cull_m": [70, 100],
                        "items": items(rng, terr, x[keep][sel], y[keep][sel], 1.0, 1.8, 1, sink=0.05)}
    x, y = jitter_points(rng, sx - 650, sy - 650, sx + 650, sy + 650, 2.8)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    gval = sample_field(fbm(n, 36, 3, rng), terr, x, y)
    p = smoothstep(0.36, 0.56, gval) * (1 - smoothstep(20, 30, sl)) * smoothstep(3.6, 5.5, z)
    keep = rng.random(len(x)) < p
    sel = rng.permutation(int(keep.sum()))[:30000]
    scatter["grass"] = {"asset": "grass_medium_02", "kind": "grass", "cull_m": [60, 90],
                        "items": items(rng, terr, x[keep][sel], y[keep][sel], 2.0, 3.2, 5, sink=0.04)}
    # --- shoreline boulders, rock shelves, cliff dressing
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 12.0)
    z = terr.height(x, y)
    p = 0.30 * (np.abs(z - 0.5) < 2.5)
    for sx_, sy_, sr, _ in stacks:
        p = np.maximum(p, 0.6 * ((np.hypot(x - sx_, y - sy_) < sr + 10) & (z < 2)))
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 30.0)
    sel = rng.permutation(int(keep.sum()))[:520]
    scatter["boulder"] = {"asset": "coast_rocks_05", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, x[keep][sel], y[keep][sel], 0.6, 1.6, 1, sink=0.8, tilt=15)}
    cw = sample_field(cliffw, terr, x, y)
    keep = (np.abs(z) < 3.0) & (cw > 0.5) & (rng.random(len(x)) < 0.04)
    sel = rng.permutation(int(keep.sum()))[:70]
    scatter["shelf"] = {"asset": "coast_rocks_01", "kind": "rock", "cull_m": [0, 0],
                        "items": items(rng, terr, x[keep][sel], y[keep][sel], 0.35, 0.7, 1, sink=1.0, tilt=6)}
    x, y = jitter_points(rng, -size / 2, -size / 2, size / 2, size / 2, 45.0)
    sl = terr.slope(x, y)
    z = terr.height(x, y)
    keep = (sl > 40) & (z > 4) & (rng.random(len(x)) < 0.45)
    sel = rng.permutation(int(keep.sum()))[:110]
    scatter["cliff"] = {"asset": "coastal_cliff_02", "kind": "rock", "cull_m": [0, 0],
                        "items": items(rng, terr, x[keep][sel], y[keep][sel], 0.8, 1.5, 1, sink=2.0, tilt=12)}

    # --- gates: a loop just offshore around the island, through the three arches, plus a stack-top dive
    gates = []
    arch_angles = [a[6] for a in arches]
    for i, a_deg in enumerate(range(20, 380, 26)):
        if any(abs(((a_deg - aa + 180) % 360) - 180) < 13 for aa in arch_angles):
            continue
        a = math.radians(a_deg)
        R = float(radius(np.array(a)))
        f = 0.97
        for _ in range(40):   # just off the shore, clear of the stacks
            gx_, gy_ = icx + math.cos(a) * R * f, icy + math.sin(a) * R * f
            clear = all(math.hypot(gx_ - sx_, gy_ - sy_) > sr + 12 for sx_, sy_, sr, _ in stacks)
            if float(terr.height(gx_, gy_)) < -1.5 and clear:
                break
            f += 0.01
        gx_, gy_ = icx + math.cos(a) * R * (f + 0.03), icy + math.sin(a) * R * (f + 0.03)
        gates.append(gate_row(gx_, gy_, 4.0 + 3.0 * (i % 3), a_deg + 90.0, 4.0, 4.0, i % 3))
    for a in arches:
        gates.append(gate_row(a[0], a[1], 9.0, a[6] + 90.0, 5.0, 5.0, 3))
    gates.sort(key=lambda g: (math.degrees(math.atan2(g[1] - icy, g[0] - icx)) - 8.0) % 360.0)
    tall = max(stacks, key=lambda s_: s_[3])
    gates.append(gate_row(tall[0], tall[1], float(terr.height(tall[0], tall[1])) + 10.0, 0.0, 5.0, 5.0, 3, pitch=90.0))
    gates = [lift_gate(terr, g) for g in gates]

    layout = {
        "spawn": spawn, "water_z_m": water_z, "water_size_m": round(size * 3, 1),
        "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": gates, "arches": arches, "boxes": [], "cylinders": [], "tubes": [],
        "stacks": [[round(a, 1), round(b, 1), r_, h_] for a, b, r_, h_ in stacks],
    }
    terr.save(layout)
    return terr, layout


class Terrain_probe:
    """Grid mapping only (no heights), for sampling raw arrays before a Terrain exists."""

    def __init__(self, n, spacing):
        self.n = n
        self.spacing = spacing
        self.size = (n - 1) * spacing

    def to_grid(self, x, y):
        return (np.asarray(x) + self.size / 2) / self.spacing, (np.asarray(y) + self.size / 2) / self.spacing


# ----------------------------------------------------------------------------- autumn

def _bridge_ends(terr, cx, cy, yaw, deck_z, strip=1.0, reach=160.0):
    ax, ay = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    ends = []
    for sgn in (-1, 1):
        u = 0.0
        while u < reach and float(terr.height(cx + sgn * u * ax, cy + sgn * u * ay)) < deck_z - 0.5:
            u += strip
        ends.append(sgn * (u + 3.0))
    return ends


def _bridge(k, terr, cx, cy, yaw, deck_z, width, openings, wall_mat, trim_mat, hole=None, strip=1.0, reach=160.0):
    """Stone viaduct across a gorge along local x (heading `yaw`), built from vertical strips.

    openings: (u_center, span, springline_z) semicircular arches. hole: (u0, u1) collapsed deck section.
    The bridge runs out until the ground reaches the deck on both sides.
    """
    ax, ay = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    ends = _bridge_ends(terr, cx, cy, yaw, deck_z, strip, reach)
    u = ends[0]
    while u < ends[1]:
        uc = u + strip / 2
        px, py = cx + uc * ax, cy + uc * ay
        if hole and hole[0] <= uc <= hole[1]:
            u += strip
            continue
        bottom = min(float(terr.height(cx + (uc + du) * ax, cy + (uc + du) * ay)) for du in (-0.5, 0.0, 0.5)) - 2.5
        for ou, span, zs in openings:
            r = span / 2
            if abs(uc - ou) < r:
                bottom = max(bottom, zs + math.sqrt(max(0.0, r * r - (uc - ou) ** 2)))
        if deck_z - bottom > 0.25:
            k.box(px, py, (deck_z + bottom) / 2, strip, width, deck_z - bottom, wall_mat, round(yaw, 2))
        u += strip
    # parapets with gaps (crenellated), and a rough deck
    for side in (-1, 1):
        ox, oy = -ay * side * (width / 2 - 0.3), ax * side * (width / 2 - 0.3)
        u = ends[0] + 1.0
        while u < ends[1] - 3.0:
            uc = u + 1.5
            if not (hole and hole[0] - 1.5 <= uc <= hole[1] + 1.5):
                k.box(cx + uc * ax + ox, cy + uc * ay + oy, deck_z + 0.55, 3.0, 0.6, 1.1, trim_mat, round(yaw, 2))
            u += 4.0
    return ends


def build_autumn():
    rng = np.random.default_rng(5505)
    n, sp = 641, 4.0
    size = (n - 1) * sp
    half = size / 2
    c = np.arange(n) * sp - half
    X, Y = np.meshgrid(c, c)
    u, v = X / half, Y / half
    warp = fbm(n, 6, 4, rng) - 0.5

    # river flows north -> south; upstream third sits 34 m higher behind a waterfall
    river = meander(rng, (-0.12 * half, 1.08 * half), (0.06 * half, -1.08 * half), 200, 230.0)
    L = polyline_length(river)
    s_fall = 0.30 * L
    up_z = 34.0
    d, s = polyline_nearest(X, Y, river)
    fw = 5.0 + 0.8 * d                                   # sharp in the gorge, gradual across the plateau
    bed = up_z * smoothstep(s_fall + fw, s_fall - fw, s)
    px_, py_, _ = polyline_at(river, s_fall + 20.0)      # plunge pool below the fall
    dp = np.hypot(X - px_, Y - py_)
    d_eff = np.minimum(d, np.maximum(dp - 13.0, 0.0))
    nd = d_eff + 7.0 * (fbm(n, 22, 4, rng) - 0.5)
    plateau = 55.0 + 40.0 * (fbm(n, 4, 5, rng) - 0.5) * 2 + 34.0 * ridged(n, 6, 5, rng)
    plateau = np.maximum(plateau, bed + 30.0)
    g = 0.58 * smoothstep(12.0, 26.0, nd) + 0.42 * smoothstep(30.0, 72.0, nd)   # two-step gorge walls
    floor = bed - 2.6 + 3.8 * smoothstep(6.0, 9.0, nd)
    h = floor + (plateau - floor) * g
    h += 3.0 * (fbm(n, 30, 4, rng) - 0.5) * g
    edge = smoothstep(0.74 + 0.22 * warp, 1.0, np.maximum(np.abs(u), np.abs(v))) * (150.0 + 110.0 * fbm(n, 7, 4, rng))
    gorge_keep = 1 - smoothstep(30.0, 90.0, d)          # keep the river open through the map edge
    h = h + edge * (1 - 0.85 * gorge_keep)
    h = blur(h, 1)
    terr = Terrain("Autumn", n, sp, h)
    water_z = 0.0

    k = Kit()
    W, T = "old_stone_wall", "mossy_stone_wall"
    # main viaduct below the fall: three arches, the west one with a collapsed deck to dive through
    s_bridge = s_fall + 0.22 * L
    bx, by, bh = polyline_at(river, s_bridge)
    byaw = bh + 90.0
    deck_z = 44.0
    ax_, ay_ = math.cos(math.radians(byaw)), math.sin(math.radians(byaw))
    openings = [(0.0, 26.0, 12.0)]
    hole = (-11.0, -5.0)                                 # collapsed deck over the main arch's haunch: dive line
    for e in _bridge_ends(terr, bx, by, byaw, deck_z):
        sp_ = min(18.0, abs(e) - 25.0)                   # side arches step up the gorge walls
        if sp_ < 8.0:
            continue
        oc = math.copysign(13.0 + 3.5 + sp_ / 2, e)
        zs = min(float(terr.height(bx + oc * ax_, by + oc * ay_)) + 1.0, deck_z - sp_ / 2 - 3.0)
        openings.append((oc, sp_, zs))
    ends = _bridge(k, terr, bx, by, byaw, deck_z, 7.0, openings, W, T, hole=hole)
    # ruined footbridge on the upper river: two stubs, open in the middle
    s_fb = s_fall - 150.0
    fx, fy, fh = polyline_at(river, s_fb)
    _bridge(k, terr, fx, fy, fh + 90.0, up_z + 9.0, 4.0, [(0.0, 14.0, up_z + 1.0)], T, T, hole=(-5.0, 5.0))
    # river water above the fall (slabs follow the channel) and the waterfall curtain
    slabs = []
    ss = 2.0
    while ss < s_fall - 2.0:
        x_, y_, hd = polyline_at(river, ss)
        ln = min(22.0, 2 * (s_fall - 1.0 - ss))
        slabs.append([round(x_, 2), round(y_, 2), up_z, round(ln, 2), 15.0, round(hd, 2)])
        ss += 10.0
    wx, wy, wh = polyline_at(river, s_fall + 5.5)
    curtains = [[round(wx, 2), round(wy, 2), up_z / 2, 0.8, 13.0, up_z + 1.0, round(wh, 2)]]

    # spawn on the gravel bank below the bridge, facing upstream at it
    ssp = s_bridge + 95.0
    sx0, sy0, sh = polyline_at(river, ssp)
    nx_, ny_ = -math.sin(math.radians(sh)), math.cos(math.radians(sh))
    sx, sy = sx0 + nx_ * 11.0, sy0 + ny_ * 11.0
    spawn = [round(sx, 1), round(sy, 1), round(float(terr.height(sx, sy)), 2), round((sh + 180.0) % 360.0, 1)]

    scatter = {}
    # --- deciduous trees on the plateau and the rims (tinted to autumn reds / golds in the level)
    x, y = jitter_points(rng, -half, -half, half, half, 8.5)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dd = sample_field(d, terr, x, y)
    dens = sample_field(fbm(n, 9, 4, rng), terr, x, y)
    p = (0.55 + 0.45 * smoothstep(0.35, 0.6, dens)) * (1 - smoothstep(28, 36, sl)) * smoothstep(14, 24, dd)
    on_bridge = np.zeros(len(x), dtype=bool)
    for b in k.boxes:
        on_bridge |= np.hypot(x - b[0], y - b[1]) < 8.0
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 20.0) & ~on_bridge & (z > 2.0)
    tx, ty = x[keep], y[keep]
    order = rng.permutation(len(tx))
    tx, ty = tx[order], ty[order]
    n_maple, n_gold, n_pine = 800, 2400, 700
    scatter["maple"] = {"asset": "island_tree_02", "kind": "tree", "cull_m": [450, 1200],
                        "tint": [[2.6, 0.6, 0.7], [2.2, 0.3, 0.6]],
                        "items": items(rng, terr, tx[:n_maple], ty[:n_maple], 2.6, 3.6, 1, sink=0.3)}
    scatter["birch"] = {"asset": "searsia_lucida", "kind": "tree", "cull_m": [400, 1100],
                        "tint": [[1.75, 1.3, 0.35], [1.65, 0.8, 0.35]],
                        "items": items(rng, terr, tx[n_maple:n_maple + n_gold], ty[n_maple:n_maple + n_gold], 3.2, 4.8, 6, sink=0.2)}
    a0 = n_maple + n_gold
    scatter["pine"] = {"asset": "pine_sapling_small", "kind": "tree", "cull_m": [450, 1300],
                       "items": items(rng, terr, tx[a0:a0 + n_pine], ty[a0:a0 + n_pine], 6.0, 9.5, 3, sink=0.3)}
    # --- undergrowth near spawn and along the gorge
    x, y = jitter_points(rng, sx - 600, sy - 600, sx + 600, sy + 600, 3.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dd = sample_field(d, terr, x, y)
    gval = sample_field(fbm(n, 34, 3, rng), terr, x, y)
    p = smoothstep(0.38, 0.58, gval) * (1 - smoothstep(22, 32, sl)) * smoothstep(9.0, 12.0, dd)
    keep = rng.random(len(x)) < p
    gx_, gy_ = x[keep], y[keep]
    sel = rng.permutation(len(gx_))
    scatter["grass"] = {"asset": "grass_medium_01", "kind": "grass", "cull_m": [55, 85],
                        "items": items(rng, terr, gx_[sel[:18000]], gy_[sel[:18000]], 1.8, 3.0, 8, sink=0.05)}
    scatter["fern"] = {"asset": "fern_02", "kind": "grass", "cull_m": [70, 100],
                       "items": items(rng, terr, gx_[sel[18000:25000]], gy_[sel[18000:25000]], 1.5, 2.6, 4, sink=0.05)}
    # --- mossy boulders on the banks and the gorge floor, rock faces on the walls
    x, y = jitter_points(rng, -half, -half, half, half, 10.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dd = sample_field(d, terr, x, y)
    p = 0.5 * ((dd > 7.5) & (dd < 30)) + 0.05
    keep = (rng.random(len(x)) < p) & far_from(x, y, [(sx, sy)], 12.0)
    for b in k.boxes:
        keep &= np.hypot(x - b[0], y - b[1]) > 6.0
    bxs, bys = x[keep], y[keep]
    kk = rng.random(len(bxs))
    scatter["mossrock"] = {"asset": "rock_moss_set_01", "kind": "rock", "cull_m": [0, 0],
                           "items": items(rng, terr, bxs[kk < 0.5][:700], bys[kk < 0.5][:700], 1.2, 3.2, 6, sink=0.3, tilt=10)}
    scatter["smallrock"] = {"asset": "rock_moss_set_02", "kind": "rock", "cull_m": [0, 0],
                            "items": items(rng, terr, bxs[kk >= 0.5][:600], bys[kk >= 0.5][:600], 0.9, 2.2, 6, sink=0.15, tilt=8)}
    x, y = jitter_points(rng, -half, -half, half, half, 30.0)
    sl = terr.slope(x, y)
    keep = (sl > 40) & (rng.random(len(x)) < 0.5)
    cx_, cy_ = x[keep][:260], y[keep][:260]
    k3 = rng.random(len(cx_)) < 0.5
    scatter["cliff_a"] = {"asset": "rock_face_01", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx_[k3], cy_[k3], 2.0, 4.0, 1, sink=1.0, tilt=15)}
    scatter["cliff_b"] = {"asset": "rock_face_02", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx_[~k3], cy_[~k3], 2.5, 4.5, 1, sink=1.0, tilt=15)}
    # --- fallen logs and stumps on the plateau
    a = rng.random(90) * 2 * math.pi
    r = 60 + rng.random(90) * 700
    x, y = sx + np.cos(a) * r, sy + np.sin(a) * r
    dd = sample_field(d, terr, x, y)
    keep = (dd > 20) & (terr.slope(x, y) < 20)
    lx, ly = x[keep], y[keep]
    scatter["log"] = {"asset": "dead_tree_trunk_02", "kind": "rock", "cull_m": [0, 0],
                      "items": items(rng, terr, lx[:30], ly[:30], 1.6, 2.6, 1, sink=0.2, tilt=5)}
    scatter["stump"] = {"asset": "tree_stump_01", "kind": "rock", "cull_m": [0, 0],
                        "items": items(rng, terr, lx[30:80], ly[30:80], 1.0, 1.8, 1, sink=0.1)}

    # --- gates down the river: upper river, over the lip, a dive into the plunge pool, through the arches
    gates = []
    for i, ds in enumerate((-300.0, -215.0, -150.0, -70.0, -6.0)):
        x_, y_, hd = polyline_at(river, s_fall + ds)
        z_ = up_z + (6.0 if ds == -150.0 else 3.5)
        gates.append(gate_row(x_, y_, z_, hd, 4.0, 3.5 if ds == -150.0 else 4.0, i % 3))
    gates.append(gate_row(px_, py_, 16.0, 0.0, 6.0, 6.0, 3, pitch=90.0))          # waterfall dive
    for i, ds in enumerate((70.0, 140.0, 0.22 * L - 70.0)):
        x_, y_, hd = polyline_at(river, s_fall + ds)
        gates.append(gate_row(x_, y_, 4.0 + 2.0 * (i % 2), hd, 4.0, 4.0, (i + 1) % 3))
    gates.append(gate_row(bx, by, 9.0, bh, 6.0, 6.0, 0))                          # main arch of the viaduct
    if hole:                                                                        # dive through the collapsed deck
        hc = (hole[0] + hole[1]) / 2
        gates.append(gate_row(bx + hc * ax_, by + hc * ay_, deck_z - 3.0, byaw, 4.5, 4.5, 3, pitch=90.0))
    for i, ds in enumerate((80.0, 180.0, 290.0, 400.0, 520.0)):
        x_, y_, hd = polyline_at(river, s_bridge + ds)
        gates.append(gate_row(x_, y_, 3.5 + 2.5 * (i % 3), hd, 4.0, 4.0, (i + 2) % 3))
    gates = [lift_gate(terr, g_) for g_ in gates]

    layout = {
        "spawn": spawn, "water_z_m": water_z, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "water_slabs": slabs, "water_curtains": curtains,
        "scatter": scatter, "gates": gates, "arches": [], "boxes": k.boxes, "cylinders": k.cyl, "tubes": [],
        "paths": {"river": [[round(a_, 1), round(b_, 1)] for a_, b_ in river]},
        "bridge": {"center": [round(bx, 1), round(by, 1)], "yaw": round(byaw, 1), "deck_z": deck_z, "ends": ends,
                   "openings": [[round(a_, 1) for a_ in o] for o in openings], "hole": hole and [round(a_, 1) for a_ in hole]},
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- snow

def cable_cyl(x0, y0, z0, x1, y1, z1, r, mat):
    """Cylinder row [cx, cy, cz, r, length, pitch, yaw, mat] spanning two points (Unreal rotator convention)."""
    dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
    L = math.sqrt(dx * dx + dy * dy + dz * dz)
    elev = math.degrees(math.asin(dz / L))
    head = math.degrees(math.atan2(dy, dx))
    return [round((x0 + x1) / 2, 3), round((y0 + y1) / 2, 3), round((z0 + z1) / 2, 3), r, round(L, 3),
            round(90.0 - elev, 3), round(head + 180.0, 3), mat]


def build_snow():
    rng = np.random.default_rng(6606)
    n, sp = 641, 5.0
    size = (n - 1) * sp
    half = size / 2
    c = np.arange(n) * sp - half
    X, Y = np.meshgrid(c, c)
    u, v = X / half, Y / half
    warp = fbm(n, 6, 4, rng) - 0.5

    def ridge_y(x):
        return 60.0 + 90.0 * np.sin(np.asarray(x) / half * 1.7 + 0.4) + 35.0 * np.sin(np.asarray(x) / half * 4.3)

    dN = Y - ridge_y(X)                                     # > 0: steep north face with the couloirs
    crest1 = fbm(n, 7, 5, rng)[n // 2, :]
    crest = (560.0 + 170.0 * (crest1 - 0.5))[None, :] * np.ones((n, 1))
    for px, ph, pw in ((-560.0, 110.0, 160.0), (330.0, 90.0, 140.0), (760.0, 70.0, 120.0)):
        crest = crest + ph * np.exp(-((X - px) / pw) ** 2)
    floor_n, floor_s = 150.0, 165.0
    north = crest - (crest - floor_n) * smoothstep(0.0, 640.0, dN) ** 0.8
    south = crest - (crest - floor_s) * smoothstep(0.0, 1250.0, -dN) ** 1.25
    h = np.where(dN >= 0, north, south)
    face = smoothstep(0.0, 80.0, dN) * (1 - smoothstep(420.0, 640.0, dN))
    sface = smoothstep(-40.0, -200.0, dN) * (1 - smoothstep(-900.0, -1200.0, dN))
    h += 30.0 * (ridged(n, 18, 4, rng) - 0.45) * face + 10.0 * (fbm(n, 30, 4, rng) - 0.5)
    h += 55.0 * (ridged(n, 9, 4, rng) - 0.4) * sface + 18.0 * (fbm(n, 14, 4, rng) - 0.5) * sface
    # couloirs: narrow V gullies from the crest down the north face
    cxs = [-650.0, -380.0, -120.0, 140.0, 420.0, 690.0]
    cphase = rng.random(len(cxs)) * 6.28

    def couloir_x(k, dn):
        return cxs[k] + 22.0 * np.sin(np.asarray(dn) / 85.0 + cphase[k])

    for k in range(len(cxs)):
        xc = couloir_x(k, dN)
        w = 13.0 + 0.045 * np.clip(dN, 0, None)
        depth = 48.0 * smoothstep(8.0, 70.0, dN) * (1 - smoothstep(420.0, 600.0, dN))
        h -= depth * np.clip(1 - np.abs(X - xc) / w, 0, 1) ** 1.3
    # frozen lake in the north basin
    lcx, lcy = -60.0, 860.0
    le = ((X - lcx) / 230.0) ** 2 + ((Y - lcy) / 130.0) ** 2 + 0.3 * warp
    lake = 1 - smoothstep(0.7, 1.0, le)
    water_z = 140.0
    h = np.where(dN > 560, np.maximum(h, water_z + 4.0), h)
    h = h * (1 - lake) + (water_z - 6.0) * lake
    edge = smoothstep(0.80 + 0.1 * warp, 1.0, np.maximum(np.abs(u), np.abs(v))) * (260.0 + 160.0 * fbm(n, 8, 4, rng))
    h = h + edge
    # spawn pad + top lift station just south of the crest above couloir 4 (x = 140)
    pad_x = 175.0
    pad_y = float(ridge_y(pad_x)) - 42.0
    pad = (np.abs(X - pad_x) < 34.0) & (np.abs(Y - pad_y) < 22.0)
    pad_z = float(np.median(h[pad])) - 4.0
    padsoft = (1 - smoothstep(30.0, 46.0, np.abs(X - pad_x))) * (1 - smoothstep(18.0, 34.0, np.abs(Y - pad_y)))
    h = h * (1 - padsoft) + pad_z * padsoft
    h = blur(h, 1)
    terr = Terrain("Snow", n, sp, h)

    k = Kit()
    M, R, P, C = "rusty_metal_02", "rusty_painted_metal", "painted_concrete", "rusty_corrugated_iron"
    # --- abandoned chairlift: top station on the pad, bottom station in the south valley
    top = (pad_x + 18.0, pad_y - 4.0)
    bot = (pad_x - 140.0, pad_y - 1080.0)
    lx, ly = bot[0] - top[0], bot[1] - top[1]
    Ll = math.hypot(lx, ly)
    ax, ay = lx / Ll, ly / Ll                     # down the lift line
    px_, py_ = -ay, ax                            # across
    lyaw = math.degrees(math.atan2(ay, ax))
    for (sx_, sy_) in (top, bot):
        gz = float(terr.height(sx_, sy_))
        k.box(sx_, sy_, gz + 1.0, 16.0, 12.0, 3.0, P, round(lyaw, 2))
        for cu, cv in ((-6.5, -5.0), (-6.5, 5.0), (6.5, -5.0), (6.5, 5.0)):
            k.box(sx_ + cu * ax + cv * px_, sy_ + cu * ay + cv * py_, gz + 5.0, 0.5, 0.5, 6.0, M, round(lyaw, 2))
        k.box(sx_, sy_, gz + 8.2, 17.0, 13.0, 0.4, C, round(lyaw, 2))
        k.cyl.append([round(sx_, 2), round(sy_, 2), round(gz + 6.6, 2), 3.3, 0.5, 0.0, 0.0, M])   # bullwheel
    towers = []
    n_t = int(Ll // 95.0)
    for i in range(1, n_t + 1):
        t = i / (n_t + 1)
        tx_, ty_ = top[0] + lx * t, top[1] + ly * t
        gz = float(terr.height(tx_, ty_))
        towers.append((tx_, ty_, gz + 12.6))
        if i == n_t // 2 + 1:      # one collapsed tower lying in the snow
            k.cyl.append(cable_cyl(tx_, ty_, gz + 0.6, tx_ + px_ * 12.0, ty_ + py_ * 12.0, float(terr.height(tx_ + px_ * 12, ty_ + py_ * 12)) + 0.6, 0.4, M))
            towers[-1] = (tx_, ty_, None)
            continue
        k.cyl.append([round(tx_, 2), round(ty_, 2), round(gz + 6.0, 2), 0.4, 13.0, 0.0, 0.0, M])
        k.box(tx_, ty_, gz + 12.8, 0.6, 7.6, 0.6, M, round(lyaw, 2))
        for side in (-1, 1):
            k.box(tx_ + px_ * 3.2 * side, ty_ + py_ * 3.2 * side, gz + 12.4, 2.2, 0.3, 0.5, M, round(lyaw, 2))
    # cables (one sagging cable each side, broken across the collapsed tower) and chairs
    stations = [(top[0], top[1], float(terr.height(*top)) + 6.8)] + towers + [(bot[0], bot[1], float(terr.height(*bot)) + 6.8)]
    chairs = 0
    for side in (-1, 1):
        ox, oy = px_ * 3.2 * side, py_ * 3.2 * side
        for (x0, y0, z0), (x1, y1, z1) in zip(stations[:-1], stations[1:]):
            if z0 is None or z1 is None:
                continue
            k.cyl.append(cable_cyl(x0 + ox, y0 + oy, z0, x1 + ox, y1 + oy, z1, 0.05, M))
            seg = math.hypot(x1 - x0, y1 - y0)
            for j in range(1, int(seg // 18.0)):
                t = j * 18.0 / seg
                cx_, cy_, cz_ = x0 + (x1 - x0) * t + ox, y0 + (y1 - y0) * t + oy, z0 + (z1 - z0) * t
                if rng.random() < 0.18:     # missing chairs
                    continue
                gz = float(terr.height(cx_, cy_))
                if cz_ - 3.2 < gz + 1.2:
                    continue
                sw = float((rng.random() - 0.5) * 30.0)   # some hang crooked
                k.box(cx_, cy_, cz_ - 1.3, 0.08, 0.08, 2.6, M, round(lyaw, 2))
                k.box(cx_, cy_, cz_ - 2.65, 0.6, 1.9, 0.12, R, round(lyaw + sw, 2))
                k.box(cx_ - ax * 0.3, cy_ - ay * 0.3, cz_ - 2.2, 0.1, 1.9, 0.8, R, round(lyaw + sw, 2))
                chairs += 1
    # a ruined hut below the bottom station
    hx, hy = bot[0] + 30.0, bot[1] - 25.0
    hz = float(terr.height(hx, hy))
    k.wall_x(hx - 6, hx + 6, hy - 4, hz - 0.5, 4.5, 0.4, P, [(hx - 1.0, hx + 1.0, hz - 0.5, hz + 2.2)])
    k.wall_x(hx - 6, hx + 6, hy + 4, hz - 0.5, 3.0, 0.4, P, [(hx + 1.5, hx + 3.5, hz + 1.0, hz + 2.2)])
    k.wall_y(hy - 4, hy + 4, hx - 6, hz - 0.5, 4.5, 0.4, P)
    k.box(hx - 1.5, hy, hz + 4.4, 9.0, 9.0, 0.3, C, 12.0)

    spawn_yaw = math.degrees(math.atan2(1.0, 0.0))      # face north, over the crest and into couloir 4
    spawn = [round(pad_x - 22.0, 1), round(pad_y + 6.0, 1), round(float(terr.height(pad_x - 22.0, pad_y + 6.0)), 2), round(spawn_yaw, 1)]

    scatter = {}
    # --- sparse pines in both valleys
    x, y = jitter_points(rng, -half, -half, half, half, 14.0)
    z = terr.height(x, y)
    sl = terr.slope(x, y)
    dens = sample_field(fbm(n, 10, 4, rng), terr, x, y)
    p = smoothstep(0.42, 0.66, dens) * (1 - smoothstep(26, 34, sl)) * (1 - smoothstep(300.0, 380.0, z)) * 0.7
    lake_pt = ((x - lcx) / 250.0) ** 2 + ((y - lcy) / 150.0) ** 2 < 1.0
    lift_d = np.abs((x - top[0]) * px_ + (y - top[1]) * py_)
    keep = (rng.random(len(x)) < p) & ~lake_pt & (lift_d > 14.0) & far_from(x, y, [(spawn[0], spawn[1])], 40.0)
    tx, ty = x[keep], y[keep]
    sel = rng.permutation(len(tx))[:1500]
    tx, ty = tx[sel], ty[sel]
    hh = len(tx) // 2
    scatter["pine"] = {"asset": "pine_sapling_small", "kind": "tree", "cull_m": [500, 1400],
                       "items": items(rng, terr, tx[:hh], ty[:hh], 5.5, 9.0, 3, sink=0.4)}
    scatter["fir"] = {"asset": "fir_sapling", "kind": "tree", "cull_m": [500, 1400],
                      "items": items(rng, terr, tx[hh:], ty[hh:], 6.0, 10.0, 3, sink=0.4)}
    # --- rock outcrops on the steep faces and boulders on the couloir aprons
    x, y = jitter_points(rng, -half, -half, half, half, 32.0)
    sl = terr.slope(x, y)
    keep = (sl > 38) & (rng.random(len(x)) < 0.45) & far_from(x, y, [(spawn[0], spawn[1])], 30.0)
    cx_, cy_ = x[keep], y[keep]
    sel = rng.permutation(len(cx_))[:420]
    cx_, cy_ = cx_[sel], cy_[sel]
    kk = rng.random(len(cx_))
    scatter["cliff_a"] = {"asset": "rock_face_01", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx_[kk < 0.4], cy_[kk < 0.4], 2.5, 5.0, 1, sink=1.2, tilt=15)}
    scatter["cliff_b"] = {"asset": "rock_face_02", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx_[(kk >= 0.4) & (kk < 0.75)], cy_[(kk >= 0.4) & (kk < 0.75)], 3.0, 5.5, 1, sink=1.2, tilt=15)}
    scatter["outcrop"] = {"asset": "mountainside", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, cx_[kk >= 0.75], cy_[kk >= 0.75], 1.5, 3.0, 1, sink=2.0, tilt=15)}
    x, y = jitter_points(rng, -half, -half, half, half, 20.0)
    dn = y - ridge_y(x)
    sl = terr.slope(x, y)
    keep = (dn > 420) & (dn < 760) & (sl < 30) & (rng.random(len(x)) < 0.22) & ~(((x - lcx) / 250.0) ** 2 + ((y - lcy) / 150.0) ** 2 < 1.0)
    scatter["boulder"] = {"asset": "boulder_01", "kind": "rock", "cull_m": [0, 0],
                          "items": items(rng, terr, x[keep][:420], y[keep][:420], 1.5, 5.0, 1, sink=0.8, tilt=12)}

    # --- gates: dive gate over couloir 4, down the couloir, round the frozen lake, back up the lift line
    gates = []
    kc = 3
    d0 = 30.0
    gx0 = float(couloir_x(kc, d0))
    gates.append(gate_row(gx0, float(ridge_y(gx0)) + d0, float(terr.height(gx0, float(ridge_y(gx0)) + d0)) + 14.0, 0.0, 6.0, 6.0, 3, pitch=90.0))
    for i, dd in enumerate((90.0, 170.0, 250.0, 330.0, 420.0)):
        x_ = float(couloir_x(kc, dd))
        y_guess = float(ridge_y(x_)) + dd
        x2 = float(couloir_x(kc, dd + 5.0))
        yaw = math.degrees(math.atan2(5.0, x2 - x_))
        z_ = float(terr.height(x_, y_guess)) + 4.5
        gates.append(gate_row(x_, y_guess, z_, yaw, 4.0, 4.0, i % 3))
    for i, a_deg in enumerate((200, 260, 320, 20, 80)):
        a = math.radians(a_deg)
        gx_, gy_ = lcx + math.cos(a) * 270.0, lcy + math.sin(a) * 165.0
        gates.append(gate_row(gx_, gy_, water_z + 5.0, a_deg + 90.0, 4.5, 4.5, (i + 1) % 3))
    # couloir 3 back up toward the crest
    for i, dd in enumerate((380.0, 260.0)):
        x_ = float(couloir_x(2, dd))
        y_ = float(ridge_y(x_)) + dd
        gates.append(gate_row(x_, y_, float(terr.height(x_, y_)) + 5.0, -90.0, 4.0, 4.0, (i + 2) % 3))
    # under the lift cables between towers (bottom half), heading up toward the top station
    good = [t_ for t_ in towers if t_[2] is not None]
    for i in range(len(good) - 1, max(0, len(good) - 5), -1):
        (x0, y0, z0), (x1, y1, z1) = good[i - 1], good[i]
        mx, my = (x0 + x1) / 2, (y0 + y1) / 2
        mz = float(terr.height(mx, my)) + 4.0
        gates.append(gate_row(mx, my, mz, lyaw + 180.0, 3.5, 3.5, i % 3))
    gates = [lift_gate(terr, g_) for g_ in gates]

    layout = {
        "spawn": spawn, "water_z_m": water_z, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": gates, "arches": [], "boxes": k.boxes, "cylinders": k.cyl, "tubes": [],
        "lift": {"top": [round(top[0], 1), round(top[1], 1)], "bottom": [round(bot[0], 1), round(bot[1], 1)],
                 "towers": len(towers), "chairs": chairs},
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- city

def _box_contains(b, x, y, z, margin=0.0):
    cx, cy, cz, sx, sy, sz, yaw = b[:7]
    a = math.radians(-yaw)
    dx, dy = x - cx, y - cy
    lx, ly = dx * math.cos(a) - dy * math.sin(a), dx * math.sin(a) + dy * math.cos(a)
    return abs(lx) < sx / 2 + margin and abs(ly) < sy / 2 + margin and abs(z - cz) < sz / 2 + margin


def gate_hits(g, boxes, margin=0.25):
    """Boxes intersecting a gate's frame (sampled along the four bars)."""
    x, y, z, yaw, pitch, w, h = g[:7]
    m = geom_rot(pitch, yaw)
    pts = []
    for t in np.linspace(-0.5, 0.5, 9):
        for a, b_ in ((t * w, h / 2), (t * w, -h / 2), (w / 2, t * h), (-w / 2, t * h)):
            lx, ly, lz = 0.0, a, b_
            pts.append((x + m[0][0] * lx + m[0][1] * ly + m[0][2] * lz, y + m[1][0] * lx + m[1][1] * ly + m[1][2] * lz,
                        z + m[2][0] * lx + m[2][1] * ly + m[2][2] * lz))
    hits = []
    for bi, b in enumerate(boxes):
        if abs(b[0] - x) > b[3] + b[4] + w + 2 or abs(b[1] - y) > b[3] + b[4] + w + 2:
            continue
        if any(_box_contains(b, px, py, pz, margin) for px, py, pz in pts):
            hits.append(bi)
    return hits


def geom_rot(pitch, yaw):
    """Rotation matrix for an Unreal rotator (pitch about Y, then yaw about Z), roll = 0."""
    p, yw = math.radians(pitch), math.radians(yaw)
    cp, s_p, cy, sy = math.cos(p), math.sin(p), math.cos(yw), math.sin(yw)
    return [[cp * cy, -sy, -s_p * cy], [cp * sy, cy, -s_p * sy], [s_p, 0.0, cp]]


def build_city():
    rng = np.random.default_rng(7707)
    n, sp = 257, 5.0
    size = (n - 1) * sp
    c = np.arange(n) * sp - size / 2
    X, Y = np.meshgrid(c, c)
    r = np.maximum(np.abs(X), np.abs(Y))
    hills = 20.0 * (fbm(n, 5, 5, rng) - 0.3)
    h = smoothstep(395.0, 620.0, r) * (45.0 + 2.0 * hills)
    h = blur(h, 2)
    h = np.where(r < 392.0, 0.0, h)
    terr = Terrain("City", n, sp, h)

    k = Kit()
    FAC = ["concrete_tile_facade", "dark_brick_wall", "rectangular_facade_tiles", "painted_concrete", "concrete_wall_008"]
    FAC_P = [0.28, 0.22, 0.22, 0.14, 0.14]
    M, G, Y_ = "rusty_metal_02", "metal_grate_rusty", "rusty_painted_metal"
    WIN = ["win_warm", "win_cool", "win_blue", "win_pink"]
    WIN_P = [0.66, 0.22, 0.07, 0.05]
    FL = 3.5                                      # floor height
    BC = [-320.0 + 64.0 * i for i in range(11)]   # block centres; 48 m blocks, 16 m streets
    PARK, PARKING, BUILD, TWIN1, TWIN2, RUBBLE = (5, 5), (6, 4), (4, 6), (6, 6), (7, 6), (3, 3)
    roof_pts = []    # (x, y, z) for rooftop props
    alley_pts = []
    tall_lots = []   # (x, y, half, H) for later gate picks

    def facade_lights(cx, cy, hx, hy, z0, z1, ground_shop=True, skip=None):
        """Lit window runs, shopfronts and neon on the four faces of a box building."""
        for face in range(4):
            if face < 2:
                L, nx, ny = 2 * hx, 0.0, (-1.0 if face == 0 else 1.0)
                off = hy
            else:
                L, nx, ny = 2 * hy, (-1.0 if face == 2 else 1.0), 0.0
                off = hx
            tx, ty = (1.0, 0.0) if face < 2 else (0.0, 1.0)
            ox, oy = cx + nx * (off + 0.07), cy + ny * (off + 0.07)
            yaw = 0.0 if face < 2 else 90.0
            if ground_shop and z0 < 0.5 and rng.random() < 0.38:
                ln = L * (0.55 + 0.35 * rng.random())
                k.box(ox, oy, 1.7, ln, 0.12, 2.6, "shop", yaw)
                k.box(ox + nx * 0.8, oy + ny * 0.8, 3.25, ln, 1.6, 0.15, M, yaw)    # awning
            f0 = max(1, int(math.ceil((z0 + 0.1) / FL)))
            for f in range(f0, int((z1 - 1.0) // FL)):
                if rng.random() > 0.36:
                    continue
                if skip and skip[0] < f * FL + 1.7 < skip[1]:
                    continue
                ln = float(min(L - 2.0, 2.0 + rng.random() * 8.0))
                if ln < 1.5:
                    continue
                t0 = (rng.random() - 0.5) * (L - ln - 1.0)
                mat = WIN[int(rng.choice(4, p=WIN_P))]
                k.box(ox + tx * t0, oy + ty * t0, f * FL + 1.7, ln, 0.12, 1.6, mat, yaw)
            if z1 > 45 and rng.random() < 0.10:
                t0 = (rng.random() - 0.5) * (L - 3.0)
                hgt = 8.0 + rng.random() * 8.0
                k.box(ox + tx * t0 + nx * 0.5, oy + ty * t0 + ny * 0.5, 8.0 + hgt / 2, 1.2, 0.3, hgt,
                      "neon_pink" if rng.random() < 0.5 else "neon_cyan", yaw)

    def building(cx, cy, hx, hy, H, mat, pilotis=False):
        z0 = 7.0 if pilotis else 0.0
        if pilotis:
            for sx_ in (-1, 1):
                for sy_ in (-1, 1):
                    k.box(cx + sx_ * (hx - 1.0), cy + sy_ * (hy - 1.0), 3.5, 1.2, 1.2, 7.0, "concrete_wall_008")
        crown = H > 55 and rng.random() < 0.6
        Hc = H * (0.78 if crown else 1.0)
        Hc = max(z0 + FL * 2, round(Hc / FL) * FL)
        k.box(cx, cy, (z0 + Hc) / 2, 2 * hx, 2 * hy, Hc - z0, mat)
        facade_lights(cx, cy, hx, hy, z0, Hc)
        for zl in np.arange(z0 + 3 * FL, Hc - 1.0, 3 * FL):     # ledges every three floors
            k.box(cx, cy, zl, 2 * hx + 0.6, 2 * hy + 0.6, 0.3, "concrete_wall_008")
        top = Hc
        thx, thy = hx, hy
        if crown:
            thx, thy = hx - 3.0, hy - 3.0
            top = round(H / FL) * FL
            k.box(cx, cy, (Hc + top) / 2, 2 * thx, 2 * thy, top - Hc, mat)
            facade_lights(cx, cy, thx, thy, Hc, top, ground_shop=False)
        if rng.random() < 0.6:                                      # parapet
            for (ax_, ay_, sx_, sy_) in ((0, -thy + 0.15, 2 * thx, 0.3), (0, thy - 0.15, 2 * thx, 0.3),
                                         (-thx + 0.15, 0, 0.3, 2 * thy), (thx - 0.15, 0, 0.3, 2 * thy)):
                k.box(cx + ax_, cy + ay_, top + 0.5, sx_, sy_, 1.0, "concrete_wall_008")
        if rng.random() < 0.22:                                     # water tank on legs
            wx, wy = cx + (rng.random() - 0.5) * thx, cy + (rng.random() - 0.5) * thy
            for lx_, ly_ in ((-1.2, -1.2), (-1.2, 1.2), (1.2, -1.2), (1.2, 1.2)):
                k.box(wx + lx_, wy + ly_, top + 1.2, 0.25, 0.25, 2.4, M)
            k.cyl.append([round(wx, 2), round(wy, 2), round(top + 4.0, 2), 2.0, 3.2, 0.0, 0.0, M])
        if top > 60:                                                # antenna + aviation light
            ah = 6.0 + rng.random() * 10.0
            k.cyl.append([round(cx, 2), round(cy, 2), round(top + ah / 2, 2), 0.12, ah, 0.0, 0.0, M])
            k.box(cx, cy, top + ah + 0.25, 0.5, 0.5, 0.5, "aviation")
        for _ in range(int(rng.integers(0, 4))):
            roof_pts.append((cx + (rng.random() - 0.5) * (2 * thx - 4), cy + (rng.random() - 0.5) * (2 * thy - 4), top))
        if H > 40:
            tall_lots.append((cx, cy, hx, hy, top))
        return top

    for i, bx in enumerate(BC):
        for j, by in enumerate(BC):
            rad = math.hypot(bx, by) / 360.0
            if (i, j) in (PARK, PARKING, BUILD, TWIN1, TWIN2, RUBBLE):
                continue
            if rng.random() < 0.22:          # one big building filling the block
                H = (14.0 + 80.0 * max(0.0, 1 - rad) ** 1.5) * (0.6 + 0.9 * rng.random())
                building(bx, by, 22.0, 22.0, float(np.clip(H, 10.0, 125.0)),
                         FAC[int(rng.choice(5, p=FAC_P))], pilotis=rng.random() < 0.12)
                continue
            for lx_ in (-13.0, 13.0):        # 2 x 2 lots, 4 m alleys between them
                for ly_ in (-13.0, 13.0):
                    H = (12.0 + 85.0 * max(0.0, 1 - rad) ** 1.6) * (0.45 + 1.0 * rng.random())
                    building(bx + lx_, by + ly_, 10.6, 10.6, float(np.clip(H, 9.0, 130.0)),
                             FAC[int(rng.choice(5, p=FAC_P))], pilotis=rng.random() < 0.08)
            for t_ in range(int(rng.integers(1, 4))):
                if rng.random() < 0.5:
                    alley_pts.append((bx + (rng.random() - 0.5) * 40.0, by + (rng.random() - 0.5) * 2.0))
                else:
                    alley_pts.append((bx + (rng.random() - 0.5) * 2.0, by + (rng.random() - 0.5) * 40.0))

    # ---- skybridges across the alleys of a few tall downtown blocks
    sky = 0
    for (x0, y0, hx0, hy0, t0) in list(tall_lots):
        for (x1, y1, hx1, hy1, t1) in tall_lots:
            if sky >= 6:
                break
            if abs(y0 - y1) < 0.1 and 25.0 < x1 - x0 < 27.0 and min(t0, t1) > 50 and rng.random() < 0.5:
                zb = round(min(t0, t1) * (0.45 + 0.25 * rng.random()) / FL) * FL
                gap = (x1 - hx1) - (x0 + hx0)
                k.box((x0 + hx0 + x1 - hx1) / 2, y0, zb + 1.75, gap + 0.4, 5.0, 3.5, "rectangular_facade_tiles")
                k.box((x0 + hx0 + x1 - hx1) / 2, y0 - 2.57, zb + 1.9, gap, 0.12, 1.4, "win_cool")
                k.box((x0 + hx0 + x1 - hx1) / 2, y0 + 2.57, zb + 1.9, gap, 0.12, 1.4, "win_cool")
                sky += 1

    # ---- twin towers with skybridges over the street and a tunnel through the west tower
    (t1x, t1y), (t2x, t2y) = (BC[TWIN1[0]], BC[TWIN1[1]]), (BC[TWIN2[0]], BC[TWIN2[1]])
    H1, H2 = 150.5, 122.5
    tz0, tz1 = 28.0, 38.5
    k.box(t1x, t1y, tz0 / 2, 40, 40, tz0, "concrete_tile_facade")
    k.box(t1x, t1y - 12.5, (tz0 + tz1) / 2, 40, 15, tz1 - tz0, "concrete_tile_facade")
    k.box(t1x, t1y + 12.5, (tz0 + tz1) / 2, 40, 15, tz1 - tz0, "concrete_tile_facade")
    k.box(t1x, t1y, (tz1 + H1) / 2, 40, 40, H1 - tz1, "concrete_tile_facade")
    facade_lights(t1x, t1y, 20.0, 20.0, 0.0, H1, skip=(tz0 - 2.5, tz1 + 2.5))
    k.box(t1x, t1y - 5.1, (tz0 + tz1) / 2, 40, 0.12, 0.6, "neon_cyan")     # tunnel edge strips
    k.box(t1x, t1y + 5.1, (tz0 + tz1) / 2, 40, 0.12, 0.6, "neon_cyan")
    k.box(t2x, t2y, H2 / 2, 40, 40, H2, "rectangular_facade_tiles")
    facade_lights(t2x, t2y, 20.0, 20.0, 0.0, H2)
    for zb, closed in ((42.0, True), (63.0, False), (87.5, True)):
        bx_ = (t1x + t2x) / 2
        if closed:
            k.box(bx_, t1y, zb + 2.0, 24.2, 7.0, 4.0, "rectangular_facade_tiles")
            k.box(bx_, t1y - 3.57, zb + 2.2, 23.0, 0.12, 1.6, "win_cool")
            k.box(bx_, t1y + 3.57, zb + 2.2, 23.0, 0.12, 1.6, "win_cool")
        else:   # open truss walkway
            k.box(bx_, t1y, zb, 24.2, 3.0, 0.3, G)
            for sgn in (-1, 1):
                k.box(bx_, t1y + sgn * 1.4, zb + 1.1, 24.2, 0.1, 0.1, M)
                for xx in np.arange(-11.0, 11.5, 2.0):
                    k.box(bx_ + xx, t1y + sgn * 1.4, zb + 0.55, 0.08, 0.08, 1.1, M)
    for tx_, ty_, top in ((t1x, t1y, H1), (t2x, t2y, H2)):
        k.cyl.append([tx_, ty_, top + 9.0, 0.2, 18.0, 0.0, 0.0, M])
        k.box(tx_, ty_, top + 18.3, 0.6, 0.6, 0.6, "aviation")
        for _ in range(4):
            roof_pts.append((tx_ + (rng.random() - 0.5) * 30, ty_ + (rng.random() - 0.5) * 30, top))

    # ---- open parking structure: 4 decks + roof, straight ramps on the east side
    pcx, pcy = BC[PARKING[0]], BC[PARKING[1]]
    DZ = 3.8
    for lvl in range(1, 5):
        z = lvl * DZ
        k.box(pcx - 6.0, pcy, z, 34.0, 46.0, 0.4, "painted_concrete")                  # west part
        k.box(pcx + 16.0, pcy + 15.5, z, 10.0, 15.0, 0.4, "painted_concrete")          # around the ramp hole
        k.box(pcx + 16.0, pcy - 21.5, z, 10.0, 3.0, 0.4, "painted_concrete")
        k.box(pcx + 22.0, pcy, z, 2.0, 46.0, 0.4, "painted_concrete")
        for side, (ex, ey, sx_, sy_) in enumerate(((0, -22.8, 46.0, 0.35), (0, 22.8, 46.0, 0.35),
                                                    (-22.8, 0, 0.35, 46.0), (22.8, 0, 0.35, 46.0))):
            # parapets with a 13 m opening in the middle of the south / north sides on decks 1-3
            if lvl < 4 and side < 2:
                for seg in (-1, 1):
                    k.box(pcx + seg * 14.75, pcy + ey, z + 0.7, 16.5, sy_, 1.0, "concrete_wall_008")
            else:
                k.box(pcx + ex, pcy + ey, z + 0.7, sx_, sy_, 1.0, "concrete_wall_008")
    for lvl in range(4):    # straight ramps deck lvl -> lvl + 1, rising to the north through the hole
        k.box(pcx + 16.0, pcy - 6.0, lvl * DZ + DZ / 2 + 0.1, math.hypot(28.0, DZ), 9.6, 0.35, "painted_concrete",
              90.0, pitch=round(math.degrees(math.atan2(DZ, 28.0)), 3))
    for cxo in (-17.25, -5.75, 5.75, 17.25):
        for cyo in (-17.25, -5.75, 5.75, 17.25):
            if cxo > 10 and -21 < cyo < 9:
                continue
            k.box(pcx + cxo, pcy + cyo, 2 * DZ, 0.6, 0.6, 4 * DZ, "concrete_wall_008")
    k.box(pcx - 19.0, pcy + 19.0, 4 * DZ + 2.2, 6.0, 6.0, 4.4, "concrete_wall_008")    # stair tower on the roof
    k.box(pcx - 15.9, pcy + 19.0, 4 * DZ + 3.2, 0.12, 2.0, 0.4, "shop")
    cols = [(pcx + a_, pcy + b_) for a_ in (-17.25, -5.75, 5.75, 17.25) for b_ in (-17.25, -5.75, 5.75, 17.25)]
    deck_cars = []
    for lvl in range(1, 5):
        while sum(1 for dc_ in deck_cars if dc_[2] == lvl * DZ + 0.2) < 5:
            x_, y_ = pcx + (rng.random() - 0.5) * 30 - 6, pcy + (rng.random() - 0.5) * 40
            if any(math.hypot(x_ - a_, y_ - b_) < 3.2 for a_, b_ in cols):
                continue
            if lvl == 4 and math.hypot(x_ - (pcx - 19.0), y_ - (pcy + 19.0)) < 7.0:
                continue
            if any(math.hypot(x_ - dc_[0], y_ - dc_[1]) < 5.0 and dc_[2] == lvl * DZ + 0.2 for dc_ in deck_cars):
                continue
            deck_cars.append((x_, y_, lvl * DZ + 0.2))

    # ---- construction site: open concrete skeleton with an atrium, and a tower crane
    ccx, ccy = BC[BUILD[0]], BC[BUILD[1]]
    sx0, sy0 = ccx - 8.0, ccy - 6.0
    floors = 9
    for f in range(1, floors + 1):
        z = f * 4.0
        if f <= 7:
            k.box(sx0, sy0 - 10.0, z, 30.0, 10.0, 0.35, "painted_concrete")
            k.box(sx0, sy0 + 10.0, z, 30.0, 10.0, 0.35, "painted_concrete")
            k.box(sx0 - 10.0, sy0, z, 10.0, 10.0, 0.35, "painted_concrete")
            k.box(sx0 + 10.0, sy0, z, 10.0, 10.0, 0.35, "painted_concrete")
    for cxo in (-15.0, -7.5, 0.0, 7.5, 15.0):
        for cyo in (-15.0, -7.5, 0.0, 7.5, 15.0):
            if abs(cxo) < 5 and abs(cyo) < 5:
                continue
            hgt = floors * 4.0 if (abs(cxo) + abs(cyo)) % 15 < 8 else 7 * 4.0
            k.box(sx0 + cxo, sy0 + cyo, hgt / 2, 0.6, 0.6, hgt, "concrete_wall_008")
    for _ in range(3):     # stacks of rebar / pallets on the slabs
        k.box(sx0 + (rng.random() - 0.5) * 24, sy0 + 13.0, 7 * 4.0 + 0.6, 5.0, 1.5, 0.8, M)
    # crane mast
    mx, my = ccx + 14.0, ccy + 14.0
    MH = 78.0
    for ox, oy in ((-1.1, -1.1), (-1.1, 1.1), (1.1, -1.1), (1.1, 1.1)):
        k.box(mx + ox, my + oy, MH / 2, 0.25, 0.25, MH, Y_)
    for zr in np.arange(3.0, MH, 3.0):
        k.box(mx, my - 1.1, zr, 2.2, 0.12, 0.12, Y_)
        k.box(mx, my + 1.1, zr, 2.2, 0.12, 0.12, Y_)
        k.box(mx - 1.1, my, zr, 0.12, 2.2, 0.12, Y_)
        k.box(mx + 1.1, my, zr, 0.12, 2.2, 0.12, Y_)
    k.box(mx, my, MH + 1.0, 3.0, 3.0, 2.0, Y_)                        # slewing unit
    k.box(mx + 2.4, my - 1.6, MH + 1.4, 2.4, 2.2, 2.4, Y_)            # cab
    k.box(mx + 3.55, my - 1.6, MH + 1.6, 0.12, 1.8, 1.2, "win_cool")
    jyaw = -135.0                                                      # jib reaches over the skeleton
    jx, jy = math.cos(math.radians(jyaw)), math.sin(math.radians(jyaw))
    qx, qy = -jy, jx
    JL, CL, JZ = 62.0, 22.0, MH + 2.6
    for sgn in (-1, 1):
        k.box(mx + jx * JL / 2 + qx * 0.9 * sgn, my + jy * JL / 2 + qy * 0.9 * sgn, JZ, JL, 0.2, 0.2, Y_, jyaw)
        k.box(mx - jx * CL / 2 + qx * 0.9 * sgn, my - jy * CL / 2 + qy * 0.9 * sgn, JZ, CL, 0.2, 0.2, Y_, jyaw)
    k.box(mx + jx * JL / 2, my + jy * JL / 2, JZ + 1.6, JL, 0.2, 0.2, Y_, jyaw)
    for t in np.arange(2.0, JL, 3.0):
        k.box(mx + jx * t, my + jy * t, JZ, 0.12, 1.8, 0.12, Y_, jyaw)
        k.box(mx + jx * t, my + jy * t, JZ + 0.8, 0.1, 0.1, 1.6, Y_, jyaw)
    k.box(mx - jx * CL / 2, my - jy * CL / 2, JZ - 0.1, CL, 2.0, 0.15, G, jyaw)
    for t in (CL - 5.0, CL - 2.5):
        k.box(mx - jx * t, my - jy * t, JZ - 1.4, 2.0, 2.2, 2.4, "concrete_wall_008", jyaw)  # counterweights
    k.box(mx, my, MH + 6.0, 0.4, 0.4, 8.0, Y_)                       # tower head
    k.cyl.append(cable_cyl(mx, my, MH + 10.0, mx + jx * (JL - 2), my + jy * (JL - 2), JZ + 1.6, 0.04, M))
    k.cyl.append(cable_cyl(mx, my, MH + 10.0, mx - jx * (CL - 1), my - jy * (CL - 1), JZ + 0.3, 0.04, M))
    k.box(mx, my, MH + 10.3, 0.5, 0.5, 0.5, "aviation")
    k.box(mx + jx * (JL - 0.5), my + jy * (JL - 0.5), JZ + 0.5, 0.5, 0.5, 0.5, "aviation")
    tdist = 40.0
    trx, try_ = mx + jx * tdist, my + jy * tdist
    k.box(trx, try_, JZ - 0.6, 2.0, 2.0, 0.8, Y_, jyaw)              # trolley
    k.cyl.append([round(trx, 2), round(try_, 2), round(JZ - 1.0 - 16.0, 2), 0.04, 32.0, 0.0, 0.0, M])
    k.box(trx, try_, JZ - 33.6, 0.8, 0.5, 1.2, Y_)                    # hook block
    site_pts = [(ccx + (rng.random() - 0.5) * 44, ccy + (rng.random() - 0.5) * 44) for _ in range(40)]

    # ---- rubble lot: broken walls
    rcx, rcy = BC[RUBBLE[0]], BC[RUBBLE[1]]
    for _ in range(14):
        wx_, wy_ = rcx + (rng.random() - 0.5) * 40, rcy + (rng.random() - 0.5) * 40
        hh_ = 1.0 + rng.random() * 6.0
        k.box(wx_, wy_, hh_ / 2, 2.0 + rng.random() * 8.0, 0.4, hh_, "dark_brick_wall", float(rng.random() * 180))

    # ---- park in the centre: fountain and a stone gateway
    pkx, pky = BC[PARK[0]], BC[PARK[1]]
    k.cyl.append([pkx, pky, 0.4, 7.0, 0.8, 0.0, 0.0, "concrete_wall_008"])
    k.cyl.append([pkx, pky, 0.45, 6.4, 0.8, 0.0, 0.0, "win_cool"])
    k.cyl.append([pkx, pky, 2.0, 0.8, 4.0, 0.0, 0.0, "concrete_wall_008"])
    for sgn in (-1, 1):
        k.box(pkx + sgn * 5.0, pky - 20.0, 5.0, 2.0, 2.0, 10.0, "dark_brick_wall")
    k.box(pkx, pky - 20.0, 10.75, 12.0, 2.0, 1.5, "dark_brick_wall")

    spawn = [BC[PARKING[0]], BC[PARKING[1]] - 32.0, 0.0, 90.0]

    # ---- scatter: rooftop units, street props, park greenery
    scatter = {}
    rp = np.array(roof_pts)
    scatter["aircon"] = {"asset": "exterior_aircon_unit", "kind": "prop", "cull_m": [0, 0],
                         "items": rows_at(rng, rp[:, 0], rp[:, 1], rp[:, 2], 1.4, 2.2, 2)}
    cars, lamps = [], []
    for sc in [b + 32.0 for b in BC[:-1]] + [BC[0] - 32.0, BC[-1] + 32.0]:
        for t in np.arange(-350.0, 350.0, 11.0):
            if any(abs(t - (b + 32.0)) < 11.0 for b in BC) or abs(t - (BC[0] - 32.0)) < 11:
                continue
            for side in (-1, 1):
                if rng.random() < 0.28:
                    cars.append((sc + side * 6.0, t + rng.random() * 3.0, 90.0 + rng.choice([0.0, 180.0]) + (rng.random() - 0.5) * 8))
                if rng.random() < 0.28:
                    cars.append((t + rng.random() * 3.0, sc + side * 6.0, rng.choice([0.0, 180.0]) + (rng.random() - 0.5) * 8))
        for t in np.arange(-344.0, 344.0, 40.0):
            if not any(abs(t - (b + 32.0)) < 9.0 for b in BC):
                lamps.append((sc - 7.6, t, 0.0))
            if not any(abs(t + 20.0 - (b + 32.0)) < 9.0 for b in BC):
                lamps.append((t + 20.0, sc + 7.6, 90.0))
    sp_ = (spawn[0], spawn[1])
    cars = [cv for cv in cars if math.hypot(cv[0] - sp_[0], cv[1] - sp_[1]) > 14.0]
    ca = np.array(cars)
    scatter["car"] = {"asset": "covered_car", "kind": "prop", "cull_m": [0, 0],
                      "items": rows_at(rng, ca[:, 0], ca[:, 1], np.zeros(len(ca)), 1.0, 1.0, 1, yaws=ca[:, 2])}
    dc = np.array(deck_cars)
    scatter["deckcar"] = {"asset": "covered_car", "kind": "prop", "cull_m": [0, 0],
                          "items": rows_at(rng, dc[:, 0], dc[:, 1], dc[:, 2], 1.0, 1.0, 1,
                                           yaws=np.array([90.0 * int(rng.integers(0, 4)) for _ in dc]))}
    la = np.array(lamps)
    la = la[np.hypot(la[:, 0] - sp_[0], la[:, 1] - sp_[1]) > 10.0]
    scatter["lamp"] = {"asset": "street_lamp_01", "kind": "prop", "cull_m": [0, 0],
                       "items": rows_at(rng, la[:, 0], la[:, 1], np.zeros(len(la)), 1.0, 1.0, 1, yaws=la[:, 2])}
    al = np.array(alley_pts)
    scatter["trash"] = {"asset": "metal_trash_can", "kind": "prop", "cull_m": [0, 0],
                        "items": rows_at(rng, al[:, 0], al[:, 1], np.zeros(len(al)), 1.0, 1.15, 2)}
    st = np.array(site_pts)
    scatter["barrier"] = {"asset": "concrete_road_barrier", "kind": "prop", "cull_m": [0, 0],
                          "items": rows_at(rng, st[:20, 0], st[:20, 1], np.zeros(20), 1.0, 1.0, 1)}
    scatter["barrel"] = {"asset": "Barrel_01", "kind": "prop", "cull_m": [0, 0],
                         "items": rows_at(rng, st[20:, 0], st[20:, 1], np.zeros(len(st) - 20), 1.0, 1.15, 1)}
    x, y = jitter_points(rng, pkx - 24, pky - 24, pkx + 24, pky + 24, 1.6)
    keep = (np.hypot(x - pkx, y - pky) > 8.5) & (np.abs(x - pkx) > 2.5)
    x2, y2 = jitter_points(rng, rcx - 24, rcy - 24, rcx + 24, rcy + 24, 2.2)
    gx_ = np.concatenate([x[keep], x2])
    gy_ = np.concatenate([y[keep], y2])
    scatter["grass"] = {"asset": "grass_medium_01", "kind": "grass", "cull_m": [55, 80],
                        "items": items(rng, terr, gx_, gy_, 2.0, 3.2, 8, sink=0.03)}
    tpts = [(pkx + 15 * math.cos(a), pky + 15 * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 13)[:-1]]
    tpts += [(pkx + (rng.random() - 0.5) * 6 + sx_ * 19, pky + (rng.random() - 0.5) * 6 + sy_ * 19)
             for sx_ in (-1, 1) for sy_ in (-1, 0.0, 1)]
    tp = np.array(tpts)
    scatter["parktree"] = {"asset": "island_tree_02", "kind": "tree", "cull_m": [0, 0],
                           "items": items(rng, terr, tp[:, 0], tp[:, 1], 1.8, 2.6, 1, sink=0.2)}

    # ---- gates
    gates = [
        gate_row(pcx, pcy - 24.0, DZ + 1.9, 90.0, 4.0, 2.6, 0),                # into parking deck 1
        gate_row(pcx, pcy + 24.0, 2 * DZ + 1.9, 90.0, 4.0, 2.6, 1),            # out of deck 2 (north side)
        gate_row(t1x - 22.0, t1y, (tz0 + tz1) / 2, 0.0, 4.5, 4.5, 2),          # tunnel through the west tower
        gate_row((t1x + t2x) / 2, t1y - 12.0, 30.0, 90.0, 5.0, 5.0, 3),         # under the low skybridge
        gate_row(sx0, sy0, floors * 4.0 + 6.0, 0.0, 5.0, 5.0, 3, pitch=90.0),   # dive into the atrium
        gate_row(sx0 - 16.5, sy0 + 3.75, 2 * 4.0 + 2.0, 0.0, 3.0, 3.0, 0),      # out of the skeleton, floor 2
        gate_row(trx - qx * 3.0, try_ - qy * 3.0, JZ - 8.0, jyaw + 90.0, 5.0, 5.0, 1),  # under the jib
        gate_row(pkx, pky - 20.0, 4.6, 90.0, 6.0, 6.0, 2),                       # the park gateway
        gate_row(pkx, pky - 32.0, 8.0, 90.0, 4.0, 4.0, 0),                       # down the avenue
    ]
    # a rooftop gap: between two tall lots across an alley
    for (x0, y0, hx0, hy0, t0) in tall_lots:
        partner = [tl for tl in tall_lots if abs(tl[1] - y0) < 0.1 and 25 < tl[0] - x0 < 27 and tl[4] > 50]
        if t0 > 50 and partner:
            zr = min(t0, partner[0][4]) - 8.0
            gates.append(gate_row(x0 + 13.0, y0, zr, 90.0, 3.0, 3.5, 1))
            if len(gates) >= 12:
                break
    clear = []
    for g_ in gates:
        if gate_hits(g_, k.boxes):
            continue
        clear.append(g_)
    layout = {
        "spawn": spawn, "water_z_m": None, "hard_floor_z_m": round(terr.zmin - 0.5, 2),
        "scatter": scatter, "gates": clear, "arches": [], "boxes": k.boxes, "cylinders": k.cyl, "tubes": [],
        "dropped_gates": len(gates) - len(clear),
    }
    terr.save(layout)
    return terr, layout


# ----------------------------------------------------------------------------- water normal

def water_normal(path, n=512):
    rng = np.random.default_rng(77)
    f = np.fft.fftfreq(n)[:, None] ** 2 + np.fft.fftfreq(n)[None, :] ** 2
    spec = (rng.normal(size=(n, n)) + 1j * rng.normal(size=(n, n))) / np.maximum(f, 1e-5) ** 0.85
    spec[0, 0] = 0
    spec *= np.exp(-f * 900)
    h = np.real(np.fft.ifft2(spec))
    h = (h - h.min()) / (h.max() - h.min())
    gy, gx = np.gradient(np.pad(h, 1, mode="wrap"))
    gx, gy = gx[1:-1, 1:-1] * 9.0, gy[1:-1, 1:-1] * 9.0
    nz = 1.0 / np.sqrt(gx * gx + gy * gy + 1)
    rgb = np.stack([(-gx * nz) * 0.5 + 0.5, (gy * nz) * 0.5 + 0.5, nz * 0.5 + 0.5], axis=-1)  # DirectX (green down)
    from PIL import Image
    Image.fromarray((rgb * 255).astype(np.uint8)).save(path)


# ----------------------------------------------------------------------------- previews

def preview(terr, layout, out_dir):
    from PIL import Image, ImageDraw
    h = terr.h
    gy, gx = np.gradient(h, terr.spacing)
    nrm = np.stack([-gx, -gy, np.ones_like(h)], -1)
    nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True)
    light = np.array([-0.5, -0.4, 0.75])
    light /= np.linalg.norm(light)
    shade = np.clip(nrm @ light, 0, 1)
    t = (h - h.min()) / (h.max() - h.min() + 1e-9)
    if terr.name == "Alpine":
        lo, hi = np.array([70, 110, 50]), np.array([235, 235, 240])
        base = lo[None, None] * (1 - t[..., None]) + hi[None, None] * t[..., None]
        rock = terr.slope_deg > 35
        base[rock] = base[rock] * 0.5 + np.array([110, 105, 100]) * 0.5
        wz = layout["water_z_m"]
        base[h < wz] = [40, 80, 110]
    elif terr.name == "Canyon":
        lo, hi = np.array([200, 120, 70]), np.array([160, 70, 40])
        base = lo[None, None] * (1 - t[..., None]) + hi[None, None] * t[..., None]
    elif terr.name in ("Coast", "Autumn", "Snow"):
        pal = {"Coast": ((215, 200, 150), (80, 130, 60), (120, 110, 100)),
               "Autumn": ((150, 90, 40), (185, 110, 40), (95, 100, 85)),
               "Snow": ((235, 240, 248), (225, 232, 245), (95, 95, 105))}[terr.name]
        lo, hi, rk = (np.array(p_) for p_ in pal)
        tt = np.clip(h / 12.0, 0, 1) if terr.name == "Coast" else t
        base = lo[None, None] * (1 - tt[..., None]) + hi[None, None] * tt[..., None]
        rock = terr.slope_deg > (45 if terr.name == "Snow" else 38)
        base[rock] = rk
    else:
        base = np.ones(h.shape + (3,)) * np.array([110, 120, 95])
    if terr.name != "Alpine" and layout.get("water_z_m") is not None:
        base[h < layout["water_z_m"]] = [40, 80, 110] if terr.name != "Snow" else [170, 200, 215]
        for x_, y_, z_, ln, w_, yaw in layout.get("water_slabs", []):
            gx_, gy_ = terr.to_grid(x_, y_)
            r_ = int(w_ / 2 / terr.spacing)
            sl_ = (slice(max(0, int(gy_) - r_), int(gy_) + r_ + 1), slice(max(0, int(gx_) - r_), int(gx_) + r_ + 1))
            m_ = h[sl_] < z_
            base[sl_][m_] = [40, 80, 110]
    img = np.clip(base * (0.35 + 0.75 * shade[..., None]), 0, 255).astype(np.uint8)
    im = Image.fromarray(img).resize((1024, 1024), Image.BILINEAR)
    d = ImageDraw.Draw(im)
    s = 1024 / terr.size

    def px(x, y):
        return (x + terr.size / 2) * s, (y + terr.size / 2) * s

    colors = {"tree": (0, 255, 90), "rock": (40, 40, 40), "grass": (190, 230, 90), "prop": (255, 230, 0)}
    for g in sorted(layout["scatter"].values(), key=lambda g: g["kind"] != "grass"):
        col = colors.get(g["kind"], (255, 255, 255))
        step = max(1, len(g["items"]) // 4000)
        for it in g["items"][::step]:
            x, y = px(it[0], it[1])
            d.point((x, y), fill=col)
    for b in layout["boxes"]:
        x0, y0 = px(b[0] - b[3] / 2, b[1] - b[4] / 2)
        x1, y1 = px(b[0] + b[3] / 2, b[1] + b[4] / 2)
        d.rectangle([x0, y0, max(x1, x0 + 1), max(y1, y0 + 1)], outline=(200, 200, 200))
    for cyl in layout["cylinders"] + [[t_[0], t_[1], 0, t_[3]] for t_ in layout["tubes"]]:
        x, y = px(cyl[0], cyl[1])
        rpx = max(2, cyl[3] * s)
        d.ellipse([x - rpx, y - rpx, x + rpx, y + rpx], outline=(255, 140, 0))
    for a in layout["arches"]:
        x, y = px(a[0], a[1])
        d.ellipse([x - 5, y - 5, x + 5, y + 5], outline=(255, 60, 60), width=2)
    for g in layout["gates"]:
        x, y = px(g[0], g[1])
        d.rectangle([x - 3, y - 3, x + 3, y + 3], fill=(0, 220, 255))
    sx, sy = px(layout["spawn"][0], layout["spawn"][1])
    yaw = math.radians(layout["spawn"][3])
    d.ellipse([sx - 7, sy - 7, sx + 7, sy + 7], outline=(255, 0, 255), width=3)
    d.line([sx, sy, sx + 30 * math.cos(yaw), sy + 30 * math.sin(yaw)], fill=(255, 0, 255), width=3)
    d.text((8, 8), f"{terr.name}  {terr.size:.0f} m  z {terr.zmin:.0f}..{terr.zmax:.0f} m  (x right, y down; magenta = spawn)",
           fill=(255, 255, 255))
    im.save(os.path.join(out_dir, f"{terr.name.lower()}_topdown.png"))
    hm = ((h - h.min()) / (h.max() - h.min()) * 255).astype(np.uint8)
    Image.fromarray(hm).resize((512, 512)).save(os.path.join(out_dir, f"{terr.name.lower()}_heightmap.png"))


def preview_perspective(terr, layout, out_dir):
    """Shaded 3D view of the terrain plus the larger generated structures (matplotlib)."""
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        from mpl_toolkits.mplot3d.art3d import Poly3DCollection
    except ImportError:
        print("  (matplotlib missing, no perspective preview)")
        return
    from PIL import Image
    top = Image.open(os.path.join(out_dir, f"{terr.name.lower()}_topdown.png")).convert("RGB")
    step = max(1, terr.n // 160)
    hh = terr.h[::step, ::step]
    m = hh.shape[0]
    col = np.asarray(top.resize((m, m), Image.BILINEAR), dtype=np.float64) / 255.0
    Xg, Yg = terr.grid_xy()
    Xg, Yg = Xg[::step, ::step], Yg[::step, ::step]
    wz = layout.get("water_z_m")
    fig = plt.figure(figsize=(12, 8), dpi=110)
    ax = fig.add_subplot(111, projection="3d")
    ax.plot_surface(Xg, -Yg, hh, facecolors=col, rstride=1, cstride=1, linewidth=0, antialiased=False, shade=False)
    if wz is not None and terr.name != "Alpine":
        ax.plot_surface(Xg, -Yg, np.where(hh < wz, wz, np.nan), color=(0.2, 0.4, 0.55), alpha=0.6, linewidth=0)
    polys, cols = [], []
    for b in layout.get("boxes", []):
        if b[3] * b[4] * b[5] < 30.0:
            continue
        cx, cy, cz, sx, sy, sz, yaw = b[:7]
        a = math.radians(yaw)
        ca, sa = math.cos(a), math.sin(a)
        corners = []
        for dz in (-sz / 2, sz / 2):
            for dx, dy in ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2)):
                corners.append((cx + dx * ca - dy * sa, -(cy + dx * sa + dy * ca), cz + dz))
        for f in ((0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
            polys.append([corners[i] for i in f])
            cols.append((0.55, 0.55, 0.6) if not str(b[7]).startswith(("win", "shop", "neon", "avia")) else (1.0, 0.8, 0.3))
    if polys:
        ax.add_collection3d(Poly3DCollection(polys, facecolors=cols, edgecolors=(0.2, 0.2, 0.2, 0.3), linewidths=0.2))
    for g in layout.get("gates", []):
        ax.scatter([g[0]], [-g[1]], [g[2]], c="magenta" if g[4] else "cyan", s=14, depthshade=False)
    sx, sy, sz, _ = layout["spawn"]
    ax.scatter([sx], [-sy], [sz + 2], c="red", s=40, marker="^", depthshade=False)
    span = terr.size / 2
    zr = terr.zmax - min(terr.zmin, wz if wz is not None else terr.zmin)
    if terr.name == "City":
        span = 380.0
        zr = max(b[2] + b[5] / 2 for b in layout["boxes"])
    elif terr.name == "Coast":
        land = np.argwhere(terr.h > 0.5)
        cx_, cy_ = Xg.mean(), Yg.mean()
        ys_, xs_ = land[:, 0] * terr.spacing - terr.size / 2, land[:, 1] * terr.spacing - terr.size / 2
        cx_, cy_ = (xs_.min() + xs_.max()) / 2, (ys_.min() + ys_.max()) / 2
        span = max(xs_.max() - xs_.min(), ys_.max() - ys_.min()) / 2 + 150.0
        ax.set_xlim(cx_ - span, cx_ + span)
        ax.set_ylim(-cy_ - span, -cy_ + span)
    if terr.name == "City":
        ax.set_xlim(-span, span)
        ax.set_ylim(-span, span)
    ax.set_box_aspect((1, 1, max(0.12, min(0.5, zr / (2 * span) * 1.6))))
    ax.view_init(elev=32, azim=-60)
    ax.set_axis_off()
    ax.set_title(f"{terr.name} ({terr.size:.0f} m)  cyan = gates, magenta = dive gates, red = spawn")
    fig.savefig(os.path.join(out_dir, f"{terr.name.lower()}_perspective.png"), bbox_inches="tight")
    plt.close(fig)


def main():
    out_dir = None
    if "--preview" in sys.argv:
        out_dir = sys.argv[sys.argv.index("--preview") + 1]
        os.makedirs(out_dir, exist_ok=True)
    only = None
    if "--only" in sys.argv:   # e.g. --only Coast,City (layouts are seeded per map, so a subset is identical)
        only = {s_.strip().lower() for s_ in sys.argv[sys.argv.index("--only") + 1].split(",")}
    os.makedirs(DATA, exist_ok=True)
    builders = {"Alpine": build_alpine, "Canyon": build_canyon, "Bando": build_bando, "Coast": build_coast,
                "Autumn": build_autumn, "Snow": build_snow, "City": build_city}
    for name, fn in builders.items():
        if only and name.lower() not in only:
            continue
        terr, layout = fn()
        counts = {k: len(v["items"]) for k, v in layout["scatter"].items()}
        print(f"{terr.name}: {terr.n}x{terr.n} @ {terr.spacing} m, z {terr.zmin}..{terr.zmax}, spawn {layout['spawn']}, "
              f"gates {len(layout['gates'])}, boxes {len(layout['boxes'])}, cylinders {len(layout['cylinders'])}, "
              f"instances {sum(counts.values())}, scatter {counts}")
        if out_dir:
            preview(terr, layout, out_dir)
            preview_perspective(terr, layout, out_dir)
    # real-city maps (Tools/mapgen/realcity.py): need the downloaded DEM + OSM cache, so only when asked for
    try:
        from cities import CITIES
    except ImportError:
        CITIES = {}
    for city in CITIES:
        if only and city.lower() in only:
            import realcity
            realcity.build(city, out_dir)
    water_normal(os.path.join(DATA, "T_WaterNormal.png"))
    print("wrote", DATA)


if __name__ == "__main__":
    main()
