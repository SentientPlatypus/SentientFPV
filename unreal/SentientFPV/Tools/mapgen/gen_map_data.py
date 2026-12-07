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

    def box(self, cx, cy, cz, sx, sy, sz, mat, yaw=0.0):
        self.boxes.append([round(cx, 3), round(cy, 3), round(cz, 3), round(sx, 3), round(sy, 3), round(sz, 3), yaw, mat])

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
    else:
        base = np.ones(h.shape + (3,)) * np.array([110, 120, 95])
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


def main():
    out_dir = None
    if "--preview" in sys.argv:
        out_dir = sys.argv[sys.argv.index("--preview") + 1]
        os.makedirs(out_dir, exist_ok=True)
    os.makedirs(DATA, exist_ok=True)
    for fn in (build_alpine, build_canyon, build_bando):
        terr, layout = fn()
        counts = {k: len(v["items"]) for k, v in layout["scatter"].items()}
        print(f"{terr.name}: {terr.n}x{terr.n} @ {terr.spacing} m, z {terr.zmin}..{terr.zmax}, spawn {layout['spawn']}, "
              f"gates {len(layout['gates'])}, boxes {len(layout['boxes'])}, scatter {counts}")
        if out_dir:
            preview(terr, layout, out_dir)
    water_normal(os.path.join(DATA, "T_WaterNormal.png"))
    print("wrote", DATA)


if __name__ == "__main__":
    main()
