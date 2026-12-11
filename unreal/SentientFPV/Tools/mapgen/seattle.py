"""Seattle, detailed: Kerry Park / Queen Anne and Fremont to the port, Harbor Island and the West Seattle bridge,
Capitol Hill and Beacon Hill, 11 x 11 km at 1:1.

Open data only:
  - terrain: USGS 3DEP seamless DEM from the 3DEP ImageServer at 2.8 m (the 1 m King County 2016 / 2021 lidar
    DEMs underneath), public domain (osmcity_fetch.sample_3dep_is)
  - building heights, roof steps and bridge decks: USGS 3DEP lidar point cloud WA_KingCo_1_2021 (public domain),
    read from the public EPT copy on AWS by lidar_heights.py; each OpenStreetMap footprint gets its measured roof
    height, big towers get their setbacks from the lidar surface, named high bridges get their measured deck heights
  - footprints, roads, rail, water, parks, piers, cranes: OpenStreetMap (ODbL)
  - Olympic Mountains and Mt Rainier backdrops: USGS 3DEP (public domain)
Landmarks are procedural, built from published dimensions (no models, logos or trademarks). Optional CC-BY models
the player downloads himself can replace a landmark (Tools/landmark_models/README.md, layout["models"]).

    python3 osmcities_main.py --only Seattle --preview /workspace/fpv-maps-preview
"""
import math
import os
import time

import numpy as np
import shapely
from scipy import ndimage
from shapely.geometry import Point, Polygon
from shapely.ops import unary_union

import osmcity as oc
from osmcity import City, mrr, polys_of, resample_line

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "data"))
RAW = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")

CENTER = (47.6120, -122.3420)
HALF = 5500.0
GRID = 2049                      # 5.37 m terrain cells, 8 x 8 Nanite tiles of 256 x 256 quads

# ----------------------------------------------------------------------------- real places (lat, lon)
NEEDLE = (47.62051, -122.34931)
KERRY = (47.62949, -122.35992)          # Kerry Park viewpoint (W Highland Dr)
COLUMBIA = (47.60449, -122.33064)       # Columbia Center, 284 m
SMITH = (47.60193, -122.33192)          # Smith Tower, 141 m to the tip
THIRD1201 = (47.60733, -122.33719)      # 1201 Third Avenue, 235 m with its crown
RAINIER_SQ = (47.60916, -122.33447)     # Rainier Square Tower, 259 m
WHEEL = (47.60605, -122.34254)          # the Great Wheel at the end of Pier 57
COLMAN = (47.60230, -122.33840)         # Colman Dock ferry terminal (Pier 52)
MARKET_SIGN = (47.60923, -122.34096)    # the market's clock + neon sign at Pike St / Pike Pl
ARENA = (47.62213, -122.35404)          # the 1962 arena roof at Seattle Center
LUMEN = (47.59521, -122.33163)          # football stadium with its two roof arches
TMOBILE = (47.59145, -122.33246)        # ballpark with the retractable roof
GASWORKS = (47.64638, -122.33435)       # gasification towers at Gas Works Park
DOWNTOWN = (47.6062, -122.3321)
LAKE_UNION = (47.6370, -122.3360)
AURORA = (47.64640, -122.34730)
SHIPCANAL = (47.65250, -122.32250)
WSB = (47.57120, -122.35600)            # West Seattle high bridge over the Duwamish West Waterway

LIDAR_BRIDGES = ("Aurora Bridge", "Aurora Avenue North", "Ship Canal Bridge", "West Seattle Bridge",
                 "Magnolia Bridge", "Jose Rizal Bridge", "Fremont Bridge", "Southwest Spokane Street", "State Route 99")

FONT = {
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    "C": ["01111", "10000", "10000", "10000", "10000", "10000", "01111"],
    "E": ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    "I": ["11111", "00100", "00100", "00100", "00100", "00100", "11111"],
    "K": ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "M": ["10001", "11011", "10101", "10101", "10001", "10001", "10001"],
    "N": ["10001", "11001", "10101", "10101", "10011", "10001", "10001"],
    "P": ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "U": ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
    " ": ["00000"] * 7,
}


def lerp(a, b, t):
    return a + (b - a) * t


def frame(cx, cy, yaw):
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)

    def W(u, v):
        return cx + u * ca - v * sa, cy + u * sa + v * ca
    return W


def ring(k, cx, cy, z, r, nseg, w, h, mat, yaw0=0.0):
    for i in range(nseg):
        a0 = 2 * math.pi * i / nseg + math.radians(yaw0)
        a1 = 2 * math.pi * (i + 1) / nseg + math.radians(yaw0)
        k.beam((cx + r * math.cos(a0), cy + r * math.sin(a0), z), (cx + r * math.cos(a1), cy + r * math.sin(a1), z), w, h, mat)


def yaw_from_bearing(b):
    return b - 90.0


# ============================================================================= lidar


class Lidar:
    """Binned 3DEP lidar (lidar_heights.py): above-ground max per 1.5 m cell, ground mean per 4 m, bridge decks per 2 m.
    Elevations are converted to the DEM's datum with one offset measured over open ground."""

    def __init__(self, raw_dir, dem_src, dem_half):
        import json
        meta = json.load(open(os.path.join(raw_dir, "lidar_meta.json")))
        self.half = meta["half"]
        self.res, self.gres = meta["res_m"], meta["gres_m"]
        self.top = np.load(os.path.join(raw_dir, "lidar_bmax.npy"))
        self.gnd = np.load(os.path.join(raw_dir, "lidar_gnd.npy"))
        p = os.path.join(raw_dir, "lidar_bridge.npy")
        self.bridge = np.load(p) if os.path.exists(p) else None
        # datum: lidar ground vs DEM on a coarse sample of valid ground cells
        ng = self.gnd.shape[0]
        ii, jj = np.mgrid[0:ng:7, 0:ng:7]
        g = self.gnd[ii, jj]
        x = -self.half + (jj + 0.5) * self.gres
        y = -self.half + (ii + 0.5) * self.gres
        d = oc.bilinear(dem_src, dem_half, x, y)
        ok = np.isfinite(g) & (d > 3.0)
        self.offset = float(np.median(g[ok] - d[ok])) if ok.any() else 0.0
        print(f"  lidar: datum offset lidar - DEM = {self.offset:+.2f} m over {int(ok.sum())} samples", flush=True)

    def cells(self, poly, shrink=0.8):
        """Above-ground lidar maxima (DEM datum) of the 1.5 m cells inside poly, with their cell centres."""
        q = poly.buffer(-shrink) if poly.area > 40 else poly
        if q.is_empty:
            q = poly
        x0, y0, x1, y1 = q.bounds
        r = self.res
        j0, j1 = int((x0 + self.half) / r), int((x1 + self.half) / r) + 1
        i0, i1 = int((y0 + self.half) / r), int((y1 + self.half) / r) + 1
        n = self.top.shape[0]
        j0, i0, j1, i1 = max(j0, 0), max(i0, 0), min(j1, n), min(i1, n)
        if j1 <= j0 or i1 <= i0:
            return None
        jj, ii = np.meshgrid(np.arange(j0, j1), np.arange(i0, i1))
        X = -self.half + (jj + 0.5) * r
        Y = -self.half + (ii + 0.5) * r
        m = shapely.contains_xy(q, X, Y)
        if not m.any():
            return None
        v = self.top[ii[m], jj[m]] - self.offset
        return X[m], Y[m], v

    def deck(self, x, y):
        """Bridge-deck elevation (DEM datum) at points, max over a 6 m window; nan where the lidar has no deck."""
        if self.bridge is None:
            return np.full(len(x), np.nan)
        n = self.bridge.shape[0]
        jj = np.clip(((np.asarray(x) + self.half) / 2.0).astype(int), 1, n - 2)
        ii = np.clip(((np.asarray(y) + self.half) / 2.0).astype(int), 1, n - 2)
        out = np.full(len(jj), -1e9)
        for di in (-1, 0, 1):
            for dj in (-1, 0, 1):
                v = self.bridge[ii + di, jj + dj]
                out = np.where(np.isfinite(v), np.maximum(out, v), out)
        return np.where(out > -1e8, out - self.offset, np.nan)


HOUSES = ("house", "detached", "garage", "garages", "shed", "residential", "semidetached_house", "terrace")


def lidar_buildings(c, lid, ref=None, tol=(6.0, 0.15)):
    """Measured heights for every footprint; stepped parts for big towers (setbacks straight from the lidar surface).
    ref(r) -> a trusted current roof height (m) or None: when the lidar disagrees by more than tol (abs m, fraction)
    the building changed after the flight, so the reference height wins and no setbacks are taken."""
    from rasterio import features
    from rasterio.transform import from_origin
    out = []
    n_meas = n_steps = n_keep = n_ref = 0
    Zs = ndimage.gaussian_filter(c.Z, 2.0)
    for r in c.recs:
        p = r["poly"]
        if r["min_h"] > 0.5 or r["area"] < 12:
            out.append(r)
            continue
        cl = lid.cells(p)
        cx, cy = p.centroid.x, p.centroid.y
        zg = float(oc.bilinear(Zs, c.half, cx, cy))
        if cl is None or len(cl[2]) < 4:
            out.append(r)
            continue
        X, Y, v = cl
        h = v - zg
        cover = float(np.mean(np.isfinite(h) & (h > 2.2)))
        if cover < 0.35:
            n_keep += 1
            out.append(r)            # built after 2021 / not seen: keep the OSM height or the estimate
            continue
        hv = h[np.isfinite(h) & (h > 2.2)]
        q = 75 if r["area"] < 300 else 90
        hm = float(np.percentile(hv, q))
        if r.get("kind") in HOUSES:
            hm = min(hm, max(12.0, float(np.percentile(hv, 50)) + 2.0))     # tree crowns over small roofs
        rh = ref(r) if ref is not None else None
        if rh is not None and abs(float(np.percentile(hv, 98)) - rh) > max(tol[0], tol[1] * rh) \
                and abs(hm - rh) > max(tol[0], tol[1] * rh):
            r["h"] = float(rh)
            n_ref += 1
            out.append(r)
            continue
        r["h"] = float(min(hm, 300.0))
        r["lidar"] = True
        n_meas += 1
        # setbacks: towers whose lidar surface has distinct plateaus
        if r["area"] > 700 and hm > 30 and not r["part"]:
            lv = plateaus(hv)
            if len(lv) >= 2:
                res = lid.res
                nx = int(round((X.max() - X.min()) / res)) + 1
                ny = int(round((Y.max() - Y.min()) / res)) + 1
                grid = np.full((ny, nx), -1.0, np.float32)
                gi = np.clip(np.round((Y - Y.min()) / res).astype(int), 0, ny - 1)
                gj = np.clip(np.round((X - X.min()) / res).astype(int), 0, nx - 1)
                grid[gi, gj] = np.nan_to_num(h, nan=-1.0)
                grid = ndimage.median_filter(grid, 3)
                tr = from_origin(X.min() - res / 2, Y.min() - res / 2, res, -res)   # rows run +y (south) locally
                parts = []
                for k, L in enumerate(lv):
                    if k == 0:
                        parts.append((p, L))
                        continue
                    m = ndimage.binary_opening(grid >= L - 2.5, iterations=1).astype(np.uint8)
                    if not m.any():
                        continue
                    polys = [shapely.geometry.shape(gm) for gm, val in features.shapes(m, mask=m.astype(bool), transform=tr)
                             if val == 1]
                    reg = unary_union(polys).buffer(0.4).buffer(-0.4) if polys else None
                    if reg is None or reg.is_empty:
                        continue
                    reg = reg.intersection(p).simplify(0.9)
                    for gg in polys_of(reg):
                        if gg.area > 60:
                            parts.append((gg, L))
                if len(parts) >= 2:
                    n_steps += 1
                    for gg, L in parts:
                        d = dict(r)
                        d.update({"poly": gg, "h": float(L), "area": gg.area, "part": True, "lidar_step": True})
                        out.append(d)
                    continue
        out.append(r)
    c.recs = out
    c.stats["lidar_buildings"] = n_meas
    c.stats["lidar_stepped"] = n_steps
    c.stats["lidar_missing"] = n_keep
    if ref is not None:
        c.stats["lidar_superseded"] = n_ref
    print(f"  {c.name}: lidar heights for {n_meas} footprints, {n_steps} stepped towers, {n_keep} not in the lidar, "
          f"{n_ref} rebuilt since (reference height)", flush=True)


def plateaus(hv, bin_m=3.0, min_share=0.07):
    """Distinct roof levels (m above ground) of a tower: histogram bins that each cover >= min_share of the roof."""
    hv = hv[hv > 2.5]
    if len(hv) < 30:
        return [float(np.percentile(hv, 90))] if len(hv) else []
    top = float(np.percentile(hv, 98))
    bins = np.arange(0, top + bin_m, bin_m)
    if len(bins) < 2:
        return [top]
    cnt, edges = np.histogram(hv, bins)
    share = cnt / max(1, len(hv))
    lv = []
    for i in range(len(cnt)):
        if share[i] >= min_share:
            sel = hv[(hv >= edges[i]) & (hv < edges[i + 1])]
            L = float(np.percentile(sel, 85))
            if not lv or L - lv[-1] > 9.0:
                lv.append(L)
            else:
                lv[-1] = max(lv[-1], L)
    return lv[:5]


# ============================================================================= landmarks


def space_needle(c):
    """184 m tower (1962): three pairs of legs pinched at the waist, the SkyLine ring at 30 m, the saucer with the
    restaurant at 152 m and the observation deck at 158 m, the halo of cusps, the roof and the spire."""
    k = c.kit
    cx, cy = c.ll(*NEEDLE)
    g = float(c.ground(cx, cy))
    waist, sb = 113.0, 146.0
    foot_r, waist_r, top_r = 19.0, 5.6, 13.0
    k.cyl_z(cx, cy, g - 1.0, g + 1.2, 23.0, "stone_white")                    # plinth
    for j in range(3):
        a = 2 * math.pi * j / 3 + 0.3
        for off in (-0.09, 0.09):
            pts = []
            for t in np.linspace(0.0, 1.0, 9):                                 # curved leg: foot -> waist -> saucer
                z = t * sb
                if z <= waist:
                    f = z / waist
                    r = foot_r + (waist_r - foot_r) * (1 - (1 - f) ** 1.6)
                else:
                    f = (z - waist) / (sb - waist)
                    r = waist_r + (top_r - waist_r) * f ** 1.4
                o = off * (1.0 - 0.6 * min(1.0, z / waist))
                pts.append((cx + r * math.cos(a + o), cy + r * math.sin(a + o), g + z))
            for p0, p1 in zip(pts[:-1], pts[1:]):
                k.strut(p0, p1, 0.85, "white_steel")
        for z in (12.0, 46.0, 76.0, 100.0):                                    # cross ties in each leg pair
            f = z / waist
            r = foot_r + (waist_r - foot_r) * (1 - (1 - f) ** 1.6)
            pa = (cx + r * math.cos(a - 0.09), cy + r * math.sin(a - 0.09), g + z)
            pb = (cx + r * math.cos(a + 0.09), cy + r * math.sin(a + 0.09), g + z + 7.0)
            k.strut(pa, pb, 0.35, "white_steel")
    ring(k, cx, cy, g + 30.5, 15.2, 18, 1.8, 3.2, "white_steel")              # SkyLine level ring (100 ft)
    k.cyl_z(cx, cy, g + 27.0, g + 30.0, 7.0, "fac_glass")
    ring(k, cx, cy, g + waist, 6.4, 12, 1.0, 1.6, "white_steel")
    k.cyl_z(cx, cy, g, g + sb + 2.0, 3.0, "white_steel")                       # core: elevators + stairs
    for j in range(3):                                                         # the gold elevator cabs on the core
        a = 2 * math.pi * j / 3 + 0.3 + math.pi / 3
        k.box(cx + 3.6 * math.cos(a), cy + 3.6 * math.sin(a), g + 40.0 + 35.0 * j, 2.4, 2.4, 3.2, "gold", math.degrees(a))
    for z0, z1, r in ((sb, sb + 2.0, 9.0), (sb + 2.0, sb + 4.0, 14.0), (sb + 4.0, sb + 6.0, 18.0)):
        k.cyl_z(cx, cy, g + z0, g + z1, r, "white_steel")                      # saucer underside
    k.cyl_z(cx, cy, g + 152.0, g + 155.6, 19.6, "fac_glass")                   # the rotating glass floor level
    k.cyl_z(cx, cy, g + 155.6, g + 157.2, 21.2, "white_steel")                 # deck slab
    k.cyl_z(cx, cy, g + 157.2, g + 160.8, 17.5, "fac_glass")                   # observation deck house
    ring(k, cx, cy, g + 158.8, 21.0, 32, 0.25, 3.0, "fac_glass")              # open-air glass barrier
    for i in range(24):                                                        # the halo: cusps around the top
        a = 2 * math.pi * i / 24
        p0 = (cx + 19.5 * math.cos(a), cy + 19.5 * math.sin(a), g + 160.8)
        p1 = (cx + 22.8 * math.cos(a), cy + 22.8 * math.sin(a), g + 163.6)
        k.beam(p0, p1, 1.4, 0.7, "white_steel")
    ring(k, cx, cy, g + 163.6, 22.8, 24, 0.8, 0.6, "white_steel")
    k.cyl_z(cx, cy, g + 160.8, g + 162.6, 16.0, "white_steel")                 # stepped roof
    k.cyl_z(cx, cy, g + 162.6, g + 164.6, 11.5, "white_steel")
    k.cyl_z(cx, cy, g + 164.6, g + 167.0, 6.5, "white_steel")
    k.cyl_z(cx, cy, g + 167.0, g + 169.0, 3.2, "gold")
    k.cyl_z(cx, cy, g + 169.0, g + 184.0, 0.6, "white_steel")                  # spire
    k.box(cx, cy, g + 184.5, 1.0, 1.0, 1.0, "aviation")
    c.exclude.append(Point(cx, cy).buffer(32))
    c.focus["needle"] = (cx, cy, g, waist, sb)


def arena_roof(c):
    """The 1962 arena roof: a saddle (hyperbolic paraboloid) over a square hall with glazed side walls."""
    k = c.kit
    ax, ay = c.ll(*ARENA)
    g = float(c.ground(ax, ay))
    yaw = -2.0
    W = frame(ax, ay, yaw)
    S, n = 120.0, 12
    for i in range(n):
        for j in range(n):
            u = (i + 0.5) / n * 2 - 1
            v = (j + 0.5) / n * 2 - 1
            z = g + 27.0 + 7.5 * (u * u - v * v)
            x, y = W(u * S / 2, v * S / 2)
            k.box(x, y, z, S / n + 0.15, S / n + 0.15, 1.2, "roof_tin", yaw)
    for u in (-1, 1):
        for v in (-1, 1):
            x, y = W(u * S / 2 * 0.98, v * S / 2 * 0.98)
            k.box(x, y, g + 10.0, 4.0, 4.0, 20.0, "white_paint", yaw)
    for s in (-1, 1):
        x, y = W(s * S / 2, 0)
        k.box(x, y, g + 13.0, 1.0, S * 0.95, 26.0, "fac_glass", yaw)
        x, y = W(0, s * S / 2)
        k.box(x, y, g + 9.0, S * 0.95, 1.0, 18.0, "fac_glass", yaw)
    k.box(ax, ay, g + 0.5, S - 2, S - 2, 1.0, "fac_concrete", yaw)
    c.exclude.append(Polygon([W(-S / 2 - 4, -S / 2 - 4), W(S / 2 + 4, -S / 2 - 4), W(S / 2 + 4, S / 2 + 4),
                              W(-S / 2 - 4, S / 2 + 4)]))
    c.focus["arena"] = (ax, ay, g)


def monorail(c):
    """Twin elevated concrete guideways on T-piers along 5th Ave (Westlake to Seattle Center), from OSM, with a train."""
    k = c.kit
    lines = [np.asarray(cc) for cc, t in c.f["rails"] if t.get("railway") == "monorail" and t.get("man_made") != "crane"
             and not t.get("monorail") and t.get("service") != "yard"]
    lines = [ln for ln in lines if len(ln) > 1 and float(np.sum(np.hypot(*np.diff(ln, axis=0).T))) > 40]
    nbeam = 0
    best = None
    for cc in lines:
        rs, ss = resample_line(cc, 12.0)
        gz = np.maximum(c.ground(rs[:, 0], rs[:, 1]), 0.0)
        if len(gz) > 7:
            gz = np.convolve(np.pad(gz, 3, mode="edge"), np.ones(7) / 7, mode="valid")
        top = gz + 9.2
        for i in range(len(rs) - 1):
            k.beam((rs[i][0], rs[i][1], top[i] - 0.8), (rs[i + 1][0], rs[i + 1][1], top[i + 1] - 0.8), 0.95, 1.6, "deck")
            nbeam += 1
            if i % 3 == 0:
                d = rs[i + 1] - rs[i]
                yaw = math.degrees(math.atan2(d[1], d[0]))
                k.cyl_z(rs[i][0], rs[i][1], gz[i] - 1.0, top[i] - 2.0, 0.75, "pillar")
                k.box(rs[i][0], rs[i][1], top[i] - 2.0, 1.4, 2.0, 1.0, "pillar", yaw)
        L = ss[-1]
        if best is None or L > best[1]:
            best = (rs, L, top)
    if best is not None:                                                       # a 4-car train near Westlake
        rs, L, top = best
        i0 = int(len(rs) * 0.25)
        for j in range(4):
            if i0 + j + 1 >= len(rs):
                break
            p0, p1 = rs[i0 + j], rs[i0 + j + 1]
            d = p1 - p0
            yaw = math.degrees(math.atan2(d[1], d[0]))
            m = (p0 + p1) / 2
            k.box(m[0], m[1], top[i0 + j] + 1.7, 11.5, 3.0, 3.2, "red_paint", yaw)
            k.box(m[0], m[1], top[i0 + j] + 2.2, 11.6, 3.05, 1.0, "fac_glass", yaw)
    c.skip_names.append(r"Monorail")
    c.stats["monorail_beams"] = nbeam
    c.focus["monorail"] = best[0] if best else None


def great_wheel(c):
    """53 m wheel on Pier 57 over the bay: twin rims, 42 gondolas, A-frame legs; face-on from the shore and the water."""
    k = c.kit
    wx, wy = c.ll(*WHEEL)
    axis = yaw_from_bearing(235.0)          # along the pier (piers run WSW from Alaskan Way)
    deck = 3.4
    R, hub = 24.0, deck + 3.5 + 24.0
    ux, uy = math.cos(math.radians(axis)), math.sin(math.radians(axis))
    vx, vy = -uy, ux                         # in the wheel plane, horizontal
    N = 42
    for side in (-1.6, 1.6):
        pts = []
        for i in range(N + 1):
            t = 2 * math.pi * i / N
            pts.append((wx + ux * side + vx * R * math.cos(t), wy + uy * side + vy * R * math.cos(t), hub + R * math.sin(t)))
        for p0, p1 in zip(pts[:-1], pts[1:]):
            k.beam(p0, p1, 0.6, 0.9, "wheel")
        for i in range(0, N, 3):
            k.strut((wx + ux * side, wy + uy * side, hub), pts[i], 0.12, "wheel")
    for i in range(N):
        t = 2 * math.pi * (i + 0.5) / N
        x, y, z = wx + vx * (R + 1.2) * math.cos(t), wy + vy * (R + 1.2) * math.cos(t), hub + (R + 1.2) * math.sin(t)
        k.box(x, y, z - 1.6, 2.6, 2.9, 2.6, "fac_glass2" if i % 2 else "fac_glass", axis)
    k.cylinder(wx, wy, hub, 1.6, 6.0, "steel_dark", 90.0, axis)
    for s in (-1, 1):                                                          # A-frame legs
        for sgn in (-1, 1):
            foot = (wx + ux * s * 9.0 + vx * sgn * 10.0, wy + uy * s * 9.0 + vy * sgn * 10.0, deck)
            k.strut(foot, (wx + ux * s * 2.4, wy + uy * s * 2.4, hub), 0.7, "wheel")
    k.box(wx, wy, deck - 1.0, 18.0, 26.0, 2.4, "pier", axis)
    c.exclude.append(Point(wx, wy).buffer(26))
    c.focus["wheel"] = (wx, wy, hub, R, axis)


def ferry(c, x, y, yaw, moving=False):
    """Jumbo Mark II-class double-ended car ferry: 141 x 27 m, white with the green hull band, a wheelhouse at each
    end, two stacks."""
    k = c.kit
    W = frame(x, y, yaw)
    k.box(x, y, 0.6, 141.0, 27.0, 5.0, "hull", yaw)
    k.box(x, y, -0.4, 141.5, 27.4, 1.8, "hull_green", yaw)
    for v in (-12.5, 12.5):                                                    # open car-deck sides
        xx, yy = W(0, v)
        k.box(xx, yy, 5.2, 128.0, 2.0, 4.2, "steel_dark", yaw)
    k.box(x, y, 7.6, 128.0, 27.0, 0.8, "hull", yaw)
    k.box(x, y, 9.6, 110.0, 25.0, 3.4, "hull", yaw)                            # passenger deck
    k.box(x, y, 9.8, 108.0, 25.2, 1.4, "fac_glass", yaw)
    k.box(x, y, 12.6, 90.0, 20.0, 2.6, "hull", yaw)                            # sun deck
    k.box(x, y, 11.2, 111.0, 25.6, 0.4, "ferry_light", yaw)
    for u in (-50.0, 50.0):
        xx, yy = W(u, 0)
        k.box(xx, yy, 15.4, 9.0, 16.0, 3.0, "hull", yaw)                       # wheelhouses
        k.box(xx, yy, 15.6, 9.2, 16.2, 1.4, "fac_glass2", yaw)
    for u in (-14.0, 14.0):
        xx, yy = W(u, 0)
        k.box(xx, yy, 17.5, 5.0, 3.6, 7.0, "hull", yaw)                        # stacks
        k.box(xx, yy, 21.4, 5.1, 3.7, 1.0, "hull_green", yaw)
    if moving:
        xx, yy = W(-86.0, 0)
        k.box(xx, yy, 0.05, 30.0, 22.0, 0.1, "white_paint", yaw)               # wake


def ferries(c):
    """One ferry in each Colman Dock slip, one crossing toward Bainbridge, one bound for Bremerton (OSM routes)."""
    cx, cy = c.ll(*COLMAN)
    a = yaw_from_bearing(240.0)
    W = frame(cx, cy, a)
    out = []
    for v in (-35.0, 35.0):
        x, y = W(95.0, v)
        if not c.Wm_at(np.array([[x, y]]))[0]:
            x, y = W(140.0, v)
        ferry(c, x, y, a)
        out.append((x, y, a))
    for cc in c.f["ferry"]:
        cc = np.asarray(cc)
        L = float(np.sum(np.hypot(*np.diff(cc, axis=0).T)))
        if L < 2500 or len(out) >= 4:
            continue
        rs, ss = resample_line(cc, 50.0)
        ins = np.where(c.inside(rs[:, 0], rs[:, 1], 600) & c.Wm_at(rs))[0]
        if len(ins) < 10:
            continue
        i = ins[int(len(ins) * (0.55 if len(out) == 2 else 0.8))]
        if any(math.hypot(rs[i][0] - o[0], rs[i][1] - o[1]) < 600 for o in out):
            continue
        d = rs[min(i + 1, len(rs) - 1)] - rs[max(i - 1, 0)]
        yaw = math.degrees(math.atan2(d[1], d[0]))
        ferry(c, rs[i][0], rs[i][1], yaw, moving=True)
        out.append((rs[i][0], rs[i][1], yaw))
    c.focus["ferries"] = out
    c.stats["ferries"] = len(out)


def market_sign(c):
    """The market's rooftop sign at Pike St: red neon letters PUBLIC MARKET on a steel frame with the clock."""
    k = c.kit
    sx, sy = c.ll(*MARKET_SIGN)
    g = float(c.ground(sx, sy))
    face = yaw_from_bearing(62.0)           # looks up Pike St (ENE)
    right = math.radians(face + 90.0)       # reading direction for a viewer facing the sign
    rx, ry = math.cos(right), math.sin(right)
    fx, fy = math.cos(math.radians(face)), math.sin(math.radians(face))
    base = g + 9.5
    word = "PUBLIC MARKET"
    cell = 0.32
    adv = 6 * cell
    total = adv * len(word)
    x0, y0 = sx - rx * total / 2, sy - ry * total / 2
    k.box(sx - fx * 0.6, sy - fy * 0.6, base + 1.6, 0.2, total + 2.4, 3.4, "steel_dark", face)   # backing frame
    for s in (-1, 1):
        k.box(sx + rx * s * (total / 2 + 0.8), sy + ry * s * (total / 2 + 0.8), base - 2.0, 0.3, 0.3, 4.4, "steel_dark")
    for li, ch in enumerate(word):
        rows = FONT.get(ch, FONT[" "])
        for ri, row in enumerate(rows):
            for ci, bit in enumerate(row):
                if bit == "1":
                    u = li * adv + ci * cell + cell / 2
                    z = base + 0.4 + (6 - ri) * cell + cell / 2
                    k.box(x0 + rx * u, y0 + ry * u, z, 0.18, cell * 0.9, cell * 0.9, "neon_red", face)
    cx_, cy_ = sx - rx * (total / 2 + 3.2), sy - ry * (total / 2 + 3.2)       # the clock to the left of the letters
    k.cylinder(cx_, cy_, base + 1.8, 1.7, 0.4, "white_paint", 90.0, face)
    k.cylinder(cx_ + fx * 0.25, cy_ + fy * 0.25, base + 1.8, 1.45, 0.1, "clock", 90.0, face)
    k.box(cx_ + fx * 0.35, cy_ + fy * 0.35, base + 2.3, 0.05, 0.12, 1.0, "steel_dark", face)
    k.box(cx_ + fx * 0.35, cy_ + fy * 0.35, base + 1.8, 0.05, 0.8, 0.1, "steel_dark", face + 30)
    k.box(cx_ - fx * 0.3, cy_ - fy * 0.3, base - 2.0, 0.3, 0.3, 4.4, "steel_dark")
    c.focus["market"] = (sx, sy, base, face)


def stadium_arches(c):
    """Two steel arches carrying the football stadium's roof over the long stands (the bowl itself is lidar-stepped)."""
    k = c.kit
    lx, ly = c.ll(*LUMEN)
    yaw = yaw_from_bearing(-2.0)           # field runs N-S
    W = frame(lx, ly, yaw)
    gz = float(c.ground(lx, ly))
    for v in (-58.0, 58.0):
        pts = []
        for t in np.linspace(-1, 1, 17):
            x, y = W(t * 135.0, v)
            pts.append((x, y, gz + 25.0 + 50.0 * (1 - t * t)))
        for p0, p1 in zip(pts[:-1], pts[1:]):
            k.beam(p0, p1, 3.2, 4.0, "steel_dark")
    c.focus["lumen"] = (lx, ly, yaw, gz)


def sts_crane(c, x, y, yaw_boom, boom_up=False, color="red_paint"):
    """Super post-Panamax ship-to-shore crane: 30 m gauge portal, boom at 50 m reaching 65 m over the water
    (or raised), A-frame to 85 m, machinery house, backreach."""
    k = c.kit
    g = float(max(c.ground(x, y), 3.0))
    W = frame(x, y, yaw_boom)               # u toward the water, v along the rails
    gauge, span = 30.5, 17.0
    legs = [W(-gauge / 2, -span / 2), W(-gauge / 2, span / 2), W(gauge / 2, -span / 2), W(gauge / 2, span / 2)]
    for (lx, ly) in legs:
        k.box(lx, ly, g + 24.0, 2.4, 2.4, 48.0, color, yaw_boom)
        k.box(lx, ly, g + 0.8, 4.0, 3.0, 1.6, "steel_dark", yaw_boom)
    for u in (-gauge / 2, gauge / 2):
        a, b = W(u, -span / 2), W(u, span / 2)
        k.beam((a[0], a[1], g + 20.0), (b[0], b[1], g + 20.0), 1.6, 2.2, color)
        k.beam((a[0], a[1], g + 46.0), (b[0], b[1], g + 46.0), 2.0, 3.0, color)
    for v in (-span / 2, span / 2):
        a, b = W(-gauge / 2, v), W(gauge / 2, v)
        k.beam((a[0], a[1], g + 46.0), (b[0], b[1], g + 46.0), 2.0, 3.0, color)
        k.strut((a[0], a[1], g + 24.0), (b[0], b[1], g + 44.0), 0.4, color)
    z_b = g + 50.0
    for v in (-4.0, 4.0):                                                      # backreach girders
        a, b = W(-gauge / 2 - 26.0, v), W(gauge / 2 + 2.0, v)
        k.beam((a[0], a[1], z_b), (b[0], b[1], z_b), 1.6, 3.6, color)
    tip_u = gauge / 2 + (18.0 if boom_up else 66.0)
    tip_z = z_b + (58.0 if boom_up else 0.0)
    for v in (-4.0, 4.0):
        a, b = W(gauge / 2 + 2.0, v), W(tip_u, v)
        k.beam((a[0], a[1], z_b), (b[0], b[1], tip_z), 1.4, 3.2, color)
    hx, hy = W(-gauge / 2 - 14.0, 0)
    k.box(hx, hy, z_b + 5.0, 18.0, 11.0, 7.0, "white_paint", yaw_boom)          # machinery house
    cx_, cy_ = W(-2.0, 0)
    k.box(cx_, cy_, z_b - 3.0, 4.0, 4.0, 3.0, "fac_glass", yaw_boom)             # cab
    top = W(-1.0, 0)
    for v in (-4.0, 4.0):                                                      # A-frame + stays
        a, b, tv = W(-8.0, v), W(5.0, v), W(-1.0, v)
        k.strut((a[0], a[1], z_b), (tv[0], tv[1], g + 85.0), 0.8, color)
        k.strut((b[0], b[1], z_b), (tv[0], tv[1], g + 85.0), 0.8, color)
        tip = W(tip_u, v)
        k.strut((tv[0], tv[1], g + 85.0), (tip[0], tip[1], tip_z + 1.5), 0.18, "steel_dark")
    k.box(top[0], top[1], g + 85.8, 1.0, 1.0, 1.0, "aviation")


def port_cranes(c):
    """Every container crane OSM maps at Harbor Island (T-18), T-5 and T-30/46, boom toward the nearest water."""
    n = 0
    rng = np.random.default_rng(1802)
    placed = []
    for (x, y, yaw_hint), t in getattr(c, "cranes", []):
        if not c.inside(x, y, 80) or any(math.hypot(x - a, y - b) < 22.0 for a, b in placed):
            continue
        best, bw = None, -1
        for ang in range(0, 360, 10):
            a = math.radians(ang)
            s = np.array([[x + math.cos(a) * d, y + math.sin(a) * d] for d in (35, 50, 65, 80)])
            w = int(c.Wm_at(s).sum())
            if w > bw:
                best, bw = ang, w
        if bw <= 0:
            continue
        yaw = float(best)
        if yaw_hint is not None:                 # snap to the crane footprint's axis nearest to the water direction
            cands = [yaw_hint + 90.0 * q for q in range(4)]
            yaw = min(cands, key=lambda aa: abs((aa - best + 180) % 360 - 180))
        sts_crane(c, x, y, yaw, boom_up=bool(rng.random() < 0.3))
        placed.append((x, y))
        n += 1
    c.stats["port_cranes"] = n
    c.focus["cranes"] = placed
    print(f"  Seattle: {n} container cranes", flush=True)


def gas_works(c):
    """The gasification plant ruins: two rows of rusted generator towers, the cracking towers, pipes and a barn shed."""
    k = c.kit
    gx, gy = c.ll(*GASWORKS)
    g = float(c.ground(gx, gy))
    yaw = yaw_from_bearing(100.0)
    W = frame(gx, gy, yaw)
    tows = []
    for row, v in enumerate((-7.0, 7.0)):
        for i in range(3):
            x, y = W(-16.0 + i * 16.0, v)
            H = 23.0 + 3.0 * ((i + row) % 2)
            k.cyl_z(x, y, g - 0.5, g + H, 3.4, "rust")
            k.cyl_z(x, y, g + H, g + H + 1.2, 2.2, "rust")
            for zz in (6.0, 12.0, 18.0):
                ring(k, x, y, g + zz, 3.9, 10, 0.3, 0.5, "steel_dark")
            tows.append((x, y, H))
    for (a, b) in ((0, 1), (1, 2), (3, 4), (4, 5), (0, 3), (2, 5)):
        xa, ya, _ = tows[a]
        xb, yb, _ = tows[b]
        k.strut((xa, ya, g + 15.0), (xb, yb, g + 15.0), 0.6, "rust")
        k.beam((xa, ya, g + 19.5), (xb, yb, g + 19.5), 1.2, 0.4, "steel_dark")
    for i in range(2):                                                         # cracking towers
        x, y = W(30.0 + 9.0 * i, 14.0)
        k.cyl_z(x, y, g - 0.5, g + 15.0, 3.0, "rust")
    x, y = W(-34.0, 0)
    k.box(x, y, g + 4.0, 22.0, 14.0, 8.0, "red_paint", yaw)                      # painted barn shed
    c.exclude.append(Point(gx, gy).buffer(45))
    c.focus["gasworks"] = (gx, gy, g, W)


def nearest_tall(c, ll, rad, min_h=60.0):
    x, y = c.ll(*ll)
    best = None
    for r in c.buildings:
        d = math.hypot(r["cx"] - x, r["cy"] - y)
        if d < rad and r["top"] - r["zg"] > min_h and (best is None or r["top"] > best["top"]):
            best = r
    return best


def smith_crown(c):
    """Smith Tower (1914): the stepped pyramid cap and glass globe on the shaft, 141 m to the tip."""
    k = c.kit
    r = nearest_tall(c, SMITH, 40.0)
    if r is None:
        return
    x, y, top = r["cx"], r["cy"], r["top"]
    tip = r["zg"] + 141.0
    if tip - top < 8:
        top = tip - 18.0
    layers = 7
    for i in range(layers):
        f = i / layers
        s = 15.0 * (1 - f) + 2.0 * f
        z0 = top + (tip - 3 - top) * f
        z1 = top + (tip - 3 - top) * (i + 1) / layers
        k.box(x, y, (z0 + z1) / 2, s, s, z1 - z0, "stone_white", r["ang"])
    k.cyl_z(x, y, tip - 3.0, tip - 1.2, 1.1, "fac_glass")
    k.cyl_z(x, y, tip - 1.2, tip, 0.2, "white_steel")
    c.focus["smith"] = (x, y, top, tip)


def third_crown(c):
    """1201 Third Avenue: the pitched, stepped crown on top of the shaft (235 m)."""
    k = c.kit
    r = nearest_tall(c, THIRD1201, 50.0)
    if r is None:
        return
    x, y, top = r["cx"], r["cy"], r["top"]
    for i, s in enumerate((0.9, 0.72, 0.52)):
        k.box(x, y, top + 4.0 * i + 2.0, r["L"] * s, r["W"] * s, 4.0, "fac_glass2", r["ang"])
    s = r["W"] * 0.42 / math.sqrt(2.0)
    k.box(x, y, top + 12.0, s, r["L"] * 0.5, s, "fac_glass2", r["ang"] - 90.0, 45.0)
    k.box(x, y, top + 12.0 + r["W"] * 0.2, 0.6, 0.6, 6.0, "white_steel")
    c.focus["third"] = (x, y, top)


def tower_details(c):
    """Aviation lights on the tall roofs, mechanical penthouses on the mid-rises."""
    k = c.kit
    for r in c.buildings:
        h = r["top"] - r["zg"]
        if h > 120:
            k.box(r["cx"], r["cy"], r["top"] + 0.6, 1.0, 1.0, 1.2, "aviation")
        if 35 < h < 120 and r.get("area", 0) > 700 and not r.get("lidar_step"):
            k.box(r["cx"], r["cy"], r["top"] + 2.0, min(r["L"] * 0.35, 14.0), min(r["W"] * 0.35, 9.0), 4.0, "fac_concrete",
                  r["ang"])


def deck_truss(c, stations, depth_fn, mat, width, lower_deck=None):
    """Steel deck truss under a lidar-measured bridge deck: chords on both edges, verticals and diagonals every 12 m.
    stations: [(x, y, z_deck_top)] along the centreline."""
    k = c.kit
    if len(stations) < 3:
        return 0
    P = np.array(stations)
    cc, ss = resample_line(P[:, :2], 12.0)
    s_orig = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(P[:, :2], axis=0).T))])
    zt = np.interp(ss, s_orig, P[:, 2]) - 1.4
    n = 0
    prev = None
    for i in range(len(cc)):
        d = cc[min(i + 1, len(cc) - 1)] - cc[max(i - 1, 0)]
        L = float(np.hypot(*d)) or 1.0
        nx, ny = -d[1] / L, d[0] / L
        gz = float(max(c.ground(cc[i][0], cc[i][1]), 0.0))
        dep = min(depth_fn(ss[i], ss[-1]), max(zt[i] - gz - 3.0, 0.5))
        cur = []
        for sgn in (-1, 1):
            x, y = cc[i][0] + nx * sgn * width / 2, cc[i][1] + ny * sgn * width / 2
            cur.append((x, y, zt[i], zt[i] - dep))
        for (x, y, a, b) in cur:
            k.box(x, y, (a + b) / 2, 0.7, 0.7, max(a - b, 0.5), mat)
            n += 1
        if prev is not None:
            for (p, q) in zip(prev, cur):
                k.beam((p[0], p[1], p[2]), (q[0], q[1], q[2]), 0.9, 1.0, mat)
                k.beam((p[0], p[1], p[3]), (q[0], q[1], q[3]), 1.1, 1.2, mat)
                if i % 2:
                    k.beam((p[0], p[1], p[3]), (q[0], q[1], q[2]), 0.5, 0.5, mat)
                else:
                    k.beam((p[0], p[1], p[2]), (q[0], q[1], q[3]), 0.5, 0.5, mat)
                n += 3
            if lower_deck:
                m0 = ((prev[0][0] + prev[1][0]) / 2, (prev[0][1] + prev[1][1]) / 2)
                m1 = ((cur[0][0] + cur[1][0]) / 2, (cur[0][1] + cur[1][1]) / 2)
                zl0, zl1 = prev[0][2] - lower_deck, cur[0][2] - lower_deck
                if min(zl0, zl1) > gz + 2.0:
                    yaw = math.degrees(math.atan2(m1[1] - m0[1], m1[0] - m0[0]))
                    Lh = math.hypot(m1[0] - m0[0], m1[1] - m0[1])
                    k.box((m0[0] + m1[0]) / 2, (m0[1] + m1[1]) / 2, (zl0 + zl1) / 2 - 0.6, Lh + 0.3, width * 0.9, 1.2,
                          "deck", yaw, math.degrees(math.atan2(zl1 - zl0, Lh)))
                    n += 1
        prev = cur
    return n


def bridge_superstructures(c):
    """Trusses under the Aurora and Ship Canal decks, haunched girders on the West Seattle high bridge."""
    st = c.bridge_stations
    out = {}
    specs = (
        ("Aurora Bridge", "steel_green", 22.0, lambda s, L: 7.0 + 15.0 * math.exp(-((s - 0.36 * L) / 70) ** 2)
         + 15.0 * math.exp(-((s - 0.64 * L) / 70) ** 2), None),
        ("Ship Canal Bridge", "steel_green", 26.0, lambda s, L: 10.5 + 9.0 * math.exp(-((s - 0.42 * L) / 80) ** 2)
         + 9.0 * math.exp(-((s - 0.62 * L) / 80) ** 2), 9.0),
        ("West Seattle Bridge", "deck", 30.0, lambda s, L: 4.0 + 8.0 * math.exp(-((s - 0.4 * L) / 50) ** 2)
         + 8.0 * math.exp(-((s - 0.6 * L) / 50) ** 2), None))
    for nm, mat, width, dfn, lower in specs:
        pts = st.get(nm)
        if not pts:
            continue
        if nm == "West Seattle Bridge":       # only the high span over the West Waterway gets the haunches
            wx, wy = c.ll(*WSB)
            pts = [p for p in pts if math.hypot(p[0] - wx, p[1] - wy) < 420]
        out[nm] = deck_truss(c, pts, dfn, mat, width, lower)
    c.stats["bridge_trusses"] = out
    print(f"  Seattle: bridge superstructures {out}", flush=True)


# ============================================================================= transport hook


def parse_layer(t):
    try:
        return float(t.get("layer", 0))
    except ValueError:
        return 0.0


def make_deck_fn(c, lid):
    """build_transport hook: measured deck tops for the named bridges (upper deck of the Ship Canal Bridge only)."""
    ax, ay = c.ll(*AURORA)
    c.bridge_stations = {}

    def fn(wy, cc):
        t = wy["t"]
        nm = " ".join(str(t.get(k, "")) for k in ("name", "bridge:name"))
        if t.get("bridge") in (None, "no") or not any(b in nm for b in LIDAR_BRIDGES):
            return None
        if ("State Route 99" in nm or "Aurora Avenue" in nm) and min(np.hypot(cc[:, 0] - ax, cc[:, 1] - ay)) > 900:
            return None
        z = lid.deck(cc[:, 0], cc[:, 1])
        if "Ship Canal Bridge" in nm and parse_layer(t) < 3:
            z = z - 9.0                          # the reversible express lanes run on the lower deck inside the truss
        ok = np.isfinite(z)
        if ok.sum() < 2:
            return None
        s = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(cc, axis=0).T))])
        zi = np.interp(s, s[ok], z[ok])
        zi[(s < s[ok][0]) | (s > s[ok][-1])] = np.nan
        key = None
        if "Aurora Bridge" in nm:
            key = "Aurora Bridge"
        elif "Ship Canal" in nm and parse_layer(t) >= 3:
            key = "Ship Canal Bridge"
        elif "West Seattle" in nm:
            key = "West Seattle Bridge"
        if key and s[-1] > 120:
            pts = [(float(a), float(b), float(zz)) for (a, b), zz in zip(cc, zi) if np.isfinite(zz)]
            prev = c.bridge_stations.get(key)
            if prev is None or len(pts) > len(prev):
                c.bridge_stations[key] = pts
        return zi
    return fn


# ============================================================================= buildings: estimate + style


SEA_CBD = (47.6080, -122.3350)
PIONEER = (47.6005, -122.3330)
IDIST = (47.5980, -122.3240)
CAPHILL = (47.6230, -122.3180)
QANNE = (47.6370, -122.3570)


def estimate(c):
    rng = c.rng
    cbd = c.ll(*SEA_CBD)

    def est(r):
        x, y, a = r["cx"], r["cy"], r["area"]
        kk = math.exp(-(math.hypot(x - cbd[0], y - cbd[1]) / 800.0) ** 2)
        z = r.get("zone")
        if a > 900 and kk > 0.25:
            return 40 + 120 * kk * rng.random() ** 0.7
        if z == "industrial":
            return 8 + 7 * rng.random()
        if a < 260:
            return 7.0 + 3.0 * rng.random()
        return 11 + 14 * rng.random()
    return est


def style(c):
    rng = c.rng
    P = {k: c.ll(*v) for k, v in (("pioneer", PIONEER), ("idist", IDIST), ("cap", CAPHILL), ("qa", QANNE))}
    col = c.ll(*COLUMBIA)
    rsq = c.ll(*RAINIER_SQ)

    def near(r, k, d):
        return math.hypot(r["cx"] - P[k][0], r["cy"] - P[k][1]) < d

    def st(r):
        h = r["h"]
        if math.hypot(r["cx"] - col[0], r["cy"] - col[1]) < 45 and h > 100:
            return {"mat": "fac_black"}
        if math.hypot(r["cx"] - rsq[0], r["cy"] - rsq[1]) < 35 and h > 100:
            return {"mat": "fac_glass2"}
        if h > 70:
            return {"mat": ["fac_glass", "fac_glass2", "fac_black", "fac_concrete"][int(rng.choice(4, p=[0.42, 0.3, 0.1, 0.18]))]}
        if near(r, "pioneer", 420) and h < 45:
            return {"mat": ["fac_brick", "fac_brick2", "fac_stone"][int(rng.choice(3, p=[0.5, 0.3, 0.2]))]}
        if near(r, "idist", 380) and h < 30:
            return {"mat": ["fac_brick", "fac_panel", "fac_beige"][int(rng.choice(3, p=[0.4, 0.3, 0.3]))]}
        if h > 14:
            return {"mat": ["fac_brick", "fac_concrete", "fac_panel", "fac_glass", "fac_beige"][int(rng.choice(5, p=[0.25, 0.25, 0.2, 0.15, 0.15]))]}
        roof = "roof_dark" if rng.random() < 0.65 else "roof_grey"
        wall = ["fac_white", "fac_beige", "fac_panel", "fac_brick", "fac_wood"][int(rng.choice(5, p=[0.25, 0.2, 0.15, 0.1, 0.3]))]
        return {"mat": wall, "roof": roof if h < 12 and rng.random() < 0.85 else None}
    return st


# ============================================================================= gates


def seattle_gates(c, sp, yaw_s):
    g = c.gate
    a = math.radians(yaw_s)
    g(sp[0] + math.cos(a) * 45, sp[1] + math.sin(a) * 45, 0, yaw_s, 7.0, 6.0, agl=7.0)          # off the Kerry Park wall
    nx_, ny_, ng, waist, sb = c.focus["needle"]
    for j in range(3):                                                          # between the leg pairs
        aa = 2 * math.pi * j / 3 + 0.3 + math.pi / 3
        g(nx_ + 11.5 * math.cos(aa), ny_ + 11.5 * math.sin(aa), ng + 16.0, math.degrees(aa) + 90.0, 6.0, 6.0)
    g(nx_ + 17.5, ny_, ng + sb - 12.0, 90.0, 6.0, 7.0)                           # tight under the saucer
    g(nx_ - 34.0, ny_, ng + 158.0, -90.0, 8.0, 8.0)                              # past the halo
    g(nx_, ny_, ng + 200.0, 0.0, 9.0, 9.0, pitch=90.0)                           # dive over the spire
    mono = c.focus.get("monorail")
    if mono is not None and len(mono) > 20:
        for f in (0.2, 0.45, 0.7):                                              # chase the monorail down 5th Ave
            i = int(len(mono) * f)
            d = mono[i + 1] - mono[i]
            yaw = math.degrees(math.atan2(d[1], d[0]))
            L = float(np.hypot(*d)) or 1.0
            nx, ny = -d[1] / L, d[0] / L
            x, y = mono[i][0] + nx * 7.0, mono[i][1] + ny * 7.0
            g(x, y, float(max(c.ground(x, y), 0)) + 11.5, yaw, 6.0, 5.0)
    ar = c.focus.get("arena")
    if ar:
        g(ar[0], ar[1] - 75.0, ar[2] + 34.0, -90.0, 8.0, 6.0)                    # over the arena saddle
    col = nearest_tall(c, COLUMBIA, 45.0, 150.0)
    if col:                                                                     # dive down the 284 m face, pull out on 4th
        aa = math.radians(col["ang"] + 90)
        off = col["W"] / 2 + 16
        x, y = col["cx"] + off * math.cos(aa), col["cy"] + off * math.sin(aa)
        g(x, y, col["top"] + 12.0, col["ang"], 10.0, 10.0, pitch=90.0)
        g(x, y, col["zg"] + 150.0, col["ang"], 10.0, 10.0, pitch=90.0)
        g(x + 40 * math.cos(aa), y + 40 * math.sin(aa), col["zg"] + 22.0, col["ang"] + 90.0, 9.0, 8.0)
    sm = c.focus.get("smith")
    if sm:
        g(sm[0] + 18.0, sm[1], sm[2] + 6.0, 90.0, 7.0, 7.0)                       # around the Smith Tower cap
    th = c.focus.get("third")
    rs = nearest_tall(c, RAINIER_SQ, 40.0, 150.0)
    if th and rs:                                                               # between 1201 Third and Rainier Square
        x, y = (th[0] + rs["cx"]) / 2, (th[1] + rs["cy"]) / 2
        yaw = math.degrees(math.atan2(rs["cy"] - th[1], rs["cx"] - th[0])) + 90.0
        g(x, y, th[2] - 40.0, yaw, 9.0, 9.0)
    mk = c.focus.get("market")
    if mk:
        sx, sy, base, face = mk
        g(sx + math.cos(math.radians(face)) * 22, sy + math.sin(math.radians(face)) * 22, base + 2.0, face + 180.0, 7.0, 5.0)
    wh = c.focus.get("wheel")
    if wh:
        wx, wy, hub, R, axis = wh
        vx, vy = -math.sin(math.radians(axis)), math.cos(math.radians(axis))
        for s in (-1, 1):                                                       # orbit the wheel, both sides
            g(wx + vx * s * (R + 9.0), wy + vy * s * (R + 9.0), hub, axis + 90 * s, 7.0, 8.0)
        g(wx - math.cos(math.radians(axis)) * 40, wy - math.sin(math.radians(axis)) * 40, 6.0, axis, 7.0, 5.0)
    for (fx, fy, fyaw) in c.focus.get("ferries", [])[:1]:                       # over the docked ferry's top deck
        g(fx, fy, 26.0, fyaw, 8.0, 6.0)
    for la, lo, br in ((47.6045, -122.3420, 145.0), (47.6085, -122.3455, 145.0)):   # along the waterfront pier ends
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw_from_bearing(br), 7.0, 5.0, agl=5.0)
    cr = c.focus.get("cranes") or []
    if cr:
        hx, hy = c.ll(47.5830, -122.3460)
        for (x, y) in sorted(cr, key=lambda p: math.hypot(p[0] - hx, p[1] - hy))[:2]:   # through the crane portals
            g(x, y, float(max(c.ground(x, y), 3.0)) + 9.0, -90.0, 10.0, 12.0)
    wsb = c.bridge_stations.get("West Seattle Bridge")
    if wsb:
        wx, wy = c.ll(*WSB)
        p = min(wsb, key=lambda q: math.hypot(q[0] - wx, q[1] - wy))
        g(p[0], p[1], 14.0, 90.0, 12.0, 12.0)                                     # under the high span, along the waterway
    ab = c.bridge_stations.get("Aurora Bridge")
    if ab:
        ax_, ay_ = c.ll(*AURORA)
        wet = [q for q in ab if c.Wm_at(np.array([[q[0], q[1]]]))[0]]
        p = min(wet or ab, key=lambda q: math.hypot(q[0] - ax_, q[1] - ay_))
        g(p[0], p[1], 14.0, 0.0, 14.0, 12.0)                                      # under the main span, along the canal
    sc = c.bridge_stations.get("Ship Canal Bridge")
    if sc:
        wet = [q for q in sc if c.Wm_at(np.array([[q[0], q[1]]]))[0]]
        if wet:
            p = wet[len(wet) // 2]
            g(p[0], p[1], 12.0, 0.0, 14.0, 12.0)
    gw = c.focus.get("gasworks")
    if gw:
        gx, gy, gz, W = gw
        x, y = W(-8.0, 0.0)
        g(x, y, gz + 10.0, yaw_from_bearing(190.0), 5.0, 6.0)                    # between the generator towers
    lu = c.ll(*LAKE_UNION)
    g(lu[0], lu[1], 0, -90.0, 9.0, 6.0, agl=4.0)                                # Lake Union skim
    lm = c.focus.get("lumen")
    if lm:
        lx, ly, yaw, gz = lm
        g(lx, ly, gz + 40.0, yaw, 14.0, 10.0)                                     # over the field between the arches
    c.check_gates()


# ============================================================================= the build

CREDITS = [
    "Map data (c) OpenStreetMap contributors, ODbL 1.0 (openstreetmap.org/copyright)",
    "Elevation and building / bridge heights: USGS 3D Elevation Program (3DEP) 1 m DEM and lidar point cloud "
    "WA_KingCo_1_2021, public domain",
]

# Optional real models: CC-BY landmark models the player downloads himself (Sketchfab needs a free account to
# download, so they are not in the repo). When Tools/landmark_models/<file> exists the build imports it as a Nanite
# mesh, scales it to the real height and drops the procedural primitives inside the replace circle (x, y, radius m).
MODELS = [
    {"id": "space_needle", "file": "space_needle.glb", "height_m": 184.0, "at": NEEDLE, "replace_r": 30.0,
     "yaw": 0.0, "license": "CC-BY 4.0",
     "source": "https://sketchfab.com/3d-models/space-needle-c27d90cadcf64c03bea1c433ae32c1c6",
     "attribution": "\"Space Needle\" by Alex (alkatraz_1988) on Sketchfab, CC-BY 4.0"},
]


def models_layout(c):
    out = []
    for m in MODELS:
        x, y = c.ll(*m["at"])
        out.append({"id": m["id"], "file": m["file"], "loc": [round(x, 2), round(y, 2), round(float(c.ground(x, y)), 2)],
                    "yaw": m["yaw"], "height_m": m["height_m"], "replace": [round(x, 2), round(y, 2), m["replace_r"]],
                    "license": m["license"], "source": m["source"], "attribution": m["attribution"]})
    return out


def backdrop_from(c, path, peak_ll, place_km, name, half_m):
    if not os.path.exists(path):
        print(f"  (no {path}: skipping backdrop {name})")
        return None
    import osmcities
    return osmcities.backdrop(c, os.path.basename(path), peak_ll, place_km, name, half_m)


def load_cranes(c, raw):
    out = []
    for e in oc.load_elements(raw, "feat_*.json.gz"):
        t = e.get("tags", {})
        if t.get("man_made") != "crane" or t.get("railway") == "monorail" or t.get("monorail"):
            continue
        if "Post-Panamax" not in t.get("description", "") and t.get("crane:type") not in ("gantry", "gantry_crane"):
            continue
        if e["type"] == "node":
            x, y = c.ll(e["lat"], e["lon"])
            out.append(((x, y, None), t))
        else:
            p = oc.element_polygon(e, c.proj)
            if p is not None and not p.is_empty:
                cx_, cy_, L, W_, ang = mrr(p)
                out.append(((cx_, cy_, ang), t))
    c.cranes = out


def build():
    t0 = time.time()
    raw = os.path.join(RAW, "seattle")
    c = City("Seattle", CENTER[0], CENTER[1], HALF, raw, n=GRID, seed=1962)
    c.focus = {}
    c.terrain_rough = True
    c.load_features()
    load_cranes(c, raw)
    src = np.load(os.path.join(raw, "dem.npy")).astype(np.float64)
    c.build_terrain(os.path.join(raw, "dem.npy"), dsm=False, land_min=0.8)
    c.ground_mask(residential_grass=0.6)
    lid = Lidar(raw, np.nan_to_num(src, nan=0.0), HALF + 250.0)
    kx0, ky0 = c.ll(*KERRY)
    c.exclude.append(Point(kx0, ky0).buffer(34))     # Kerry Park lawn: keep the spawn and the view clear
    c.exclude.append(Point(kx0 + 10, ky0 + 40).buffer(40))   # the slope just below the park (view corridor)
    space_needle(c)
    arena_roof(c)
    gas_works(c)
    great_wheel(c)
    c.load_buildings(level_h=3.3)
    lidar_buildings(c, lid)
    c.build_buildings(estimate(c), style(c), budget=125000, details=None, merge_area=110.0, merge_h=9.0)
    smith_crown(c)
    third_crown(c)
    tower_details(c)
    monorail(c)
    c.build_transport(elev_h=7.5, deck_z=make_deck_fn(c, lid), lamp="lamp", lamp_classes=("primary",), lamp_step=60.0)
    bridge_superstructures(c)
    c.build_piers()
    ferries(c)
    market_sign(c)
    stadium_arches(c)
    port_cranes(c)
    c.make_blocked()
    c.place_trees({"fir": ("fir_sapling", 5.5, 9.0, 1, 0.42, [700, 1500]),
                   "pine": ("pine_sapling_small", 5.0, 8.0, 1, 0.22, [700, 1500]),
                   "maple": ("island_tree_02", 1.7, 2.6, 1, 0.36, [700, 1500])}, budget=26000,
                  street={"primary": 16.0, "secondary": 18.0, "tertiary": 22.0})
    kx, ky = c.ll(*KERRY)
    nx_, ny_ = c.focus["needle"][:2]
    dx, dy = c.ll(*DOWNTOWN)
    yaw_s = math.degrees(math.atan2((ny_ + dy) / 2 - ky, (nx_ + dx) / 2 - kx))
    seattle_gates(c, (kx, ky), yaw_s)
    rainier = backdrop_from(c, os.path.join(RAW, "rainier_dem.npy"), (46.85290, -121.76040), 34.0, "bd_rainier", 14000.0)
    olympics = backdrop_from(c, os.path.join(RAW, "olympics_dem.npy"), (47.72, -123.25), 30.0, "bd_olympics", 28000.0)
    from osmcities import default_box_opts
    c.box_opts = default_box_opts()
    ab = c.bridge_stations.get("Aurora Bridge") or [c.ll(*AURORA) + (40.0,)]
    am = ab[len(ab) // 2]
    cr = (c.focus.get("cranes") or [c.ll(47.583, -122.346)])[0]
    wx, wy = c.focus["wheel"][:2]
    kz = float(c.ground(kx, ky))
    c.views = [((kx, ky + 4, kz + 12), ((nx_ + dx) / 2, (ny_ + dy) / 2, 90.0), "Kerry Park: the needle and the skyline"),
               ((dx - 900, dy + 900, 260), (dx + 100, dy - 100, 140), "downtown towers"),
               ((wx - 380, wy + 160, 45), (wx, wy, 20), "the waterfront, the wheel and the ferries"),
               ((am[0] + 500, am[1] + 60, 30), (am[0], am[1], 35), "the high bridge over the ship canal"),
               ((cr[0] + 260, cr[1] - 220, 70), (cr[0], cr[1], 40), "port cranes at Harbor Island"),
               ((nx_ - 2600, ny_ + 5200, 420), (nx_ + 600, ny_ + 1500, 60), "Elliott Bay and the city")]
    t, layout = c.save(DATA, (kx, ky, kz + 2.0, yaw_s),
                       extra={"backdrops": [b for b in (rainier, olympics) if b], "water_size_m": 2 * c.half + 6000,
                              "models": models_layout(c), "credits": CREDITS})
    print(f"  Seattle done in {time.time() - t0:.0f}s", flush=True)
    return c, t, layout
