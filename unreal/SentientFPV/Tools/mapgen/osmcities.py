"""Five real-city FreeFly maps built from open data: NewYork, Jakarta, Singapore, Tokyo, Seattle.

    python3 fetch_city_data.py                   # once: OSM (Overpass) + DEM samples -> $FPV_CITY_RAW
    python3 cities.py [--only NewYork,Tokyo] [--preview DIR]

Buildings, roads, water, parks are OpenStreetMap (ODbL); terrain is USGS 3DEP 1/3" (New York, Seattle,
Mt Rainier) or Copernicus GLO-30 (Jakarta, Singapore, Tokyo, Mt Fuji). Landmarks are generic procedural
silhouettes built from boxes and cylinders (no models, logos or signage). Writes Tools/data/<city>.r16,
<city>.json, <city>_lu.bin.z and, for backdrops, <city>_bd_<name>.r16.
"""
import math
import os
import re
import sys
import time

import numpy as np
import shapely
from shapely.geometry import LineString, Point, Polygon

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import osmcity as oc  # noqa: E402
from osmcity import City, polys_of, resample_line  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "data"))
RAW = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")


def lerp(a, b, t):
    return a + (b - a) * t


def smooth01(t):
    t = min(1.0, max(0.0, t))
    return t * t * (3 - 2 * t)


def dist_to_polyline(x, y, pts):
    best = 1e18
    for (ax, ay), (bx, by) in zip(pts[:-1], pts[1:]):
        dx, dy = bx - ax, by - ay
        L2 = dx * dx + dy * dy or 1e-9
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / L2))
        best = min(best, math.hypot(x - ax - t * dx, y - ay - t * dy))
    return best


# ============================================================================ shared landmark pieces

def frame(cx, cy, yaw):
    """Local (u along, v across) -> world helpers for a structure at (cx, cy) heading yaw (deg)."""
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)

    def W(u, v):
        return cx + u * ca - v * sa, cy + u * sa + v * ca
    return W


def ring(k, cx, cy, z, r, nseg, w, h, mat, yaw0=0.0):
    """Horizontal polygonal ring of boxes."""
    for i in range(nseg):
        a0 = 2 * math.pi * i / nseg + math.radians(yaw0)
        a1 = 2 * math.pi * (i + 1) / nseg + math.radians(yaw0)
        p0 = (cx + r * math.cos(a0), cy + r * math.sin(a0), z)
        p1 = (cx + r * math.cos(a1), cy + r * math.sin(a1), z)
        k.beam(p0, p1, w, h, mat)


def suspension_bridge(city, name_re, main_span, tower_h, deck_z, side_span, style, width, anchor_mat, deck_mat,
                      cable_mat, tower_mat, lower_deck=None, n_cables=4, gate_colors=(0, 1)):
    """Build a suspension bridge along the OSM roadway(s) matching name_re. Returns dict of key points."""
    cs = [c for c, t in city.f["roads"] if re.search(name_re, t.get("name", "") + " " + t.get("name:en", ""))]
    cs += [c for c, t in city.f["rails"] if re.search(name_re, t.get("name", "") + " " + t.get("bridge:name", ""))]
    if not cs:
        print(f"  !! {name_re}: no OSM ways found")
        return None
    P = np.concatenate(cs)
    ctr = P.mean(0)
    u, s, vt = np.linalg.svd(P - ctr)
    d = vt[0]
    if d[0] < 0:
        d = -d
    proj = (P - ctr) @ d
    s0, s1 = proj.min(), proj.max()
    # the river crossing along the axis
    ss = np.arange(s0, s1, 4.0)
    pts = ctr[None] + ss[:, None] * d[None]
    wet = city.Wm_at(pts)
    best, cur = (0, 0, 0), None
    for i, w_ in enumerate(wet):
        if w_ and cur is None:
            cur = i
        if (not w_ or i == len(wet) - 1) and cur is not None:
            if i - cur > best[0]:
                best = (i - cur, cur, i)
            cur = None
    mid = (ss[best[1]] + ss[best[2]]) / 2 if best[0] else (s0 + s1) / 2
    yaw = math.degrees(math.atan2(d[1], d[0]))
    k = city.kit
    C = ctr + d * mid
    W = frame(C[0], C[1], yaw)
    t1, t2 = -main_span / 2, main_span / 2
    a1, a2 = t1 - side_span, t2 + side_span
    e1, e2 = s0 - mid, s1 - mid

    def gz(u):
        x, y = W(u, 0)
        return float(max(city.ground(x, y), 0.0))

    def deck(u):
        if t1 <= u <= t2:
            return deck_z + 4.0 * (1 - (2 * u / main_span) ** 2)   # slight camber
        end = e1 if u < 0 else e2
        tt = t1 if u < 0 else t2
        f = (u - end) / (tt - end) if tt != end else 1.0
        return lerp(gz(end) + 0.5, deck_z, smooth01(f) ** 0.9 if f > 0 else 0.0)

    # deck, split around the towers where the towers' openings are
    step = 16.0
    u = e1
    while u < e2 - 1:
        un = min(u + step, e2)
        za, zb = deck(u), deck(un)
        mu = (u + un) / 2
        x, y = W(mu, 0)
        L = un - u
        pitch = math.degrees(math.atan2(zb - za, L))
        near_tower = min(abs(mu - t1), abs(mu - t2)) < style["tower_depth"] / 2 + 2
        if near_tower and style.get("openings"):
            for v in style["openings"]:
                xo, yo = W(mu, v)
                k.box(xo, yo, (za + zb) / 2 - 0.6, L + 0.3, style["opening_w"] - 0.6, 1.2, deck_mat, yaw, pitch)
        else:
            k.box(x, y, (za + zb) / 2 - 0.6, L + 0.3, width, 1.2, deck_mat, yaw, pitch)
            for sv in (-1, 1):
                xe, ye = W(mu, sv * (width / 2 - 0.4))
                k.box(xe, ye, (za + zb) / 2 - 2.4, L + 0.3, 0.8, 3.2, cable_mat, yaw, pitch)    # stiffening truss
                k.box(xe, ye, (za + zb) / 2 + 0.6, L + 0.3, 0.3, 1.2, cable_mat, yaw, pitch)    # railing
            if lower_deck:
                k.box(x, y, (za + zb) / 2 - lower_deck, L + 0.3, width * 0.8, 1.0, deck_mat, yaw, pitch)
        u = un
    # approach piers under the deck where it is high above ground
    for uu in np.arange(e1 + 30, e2 - 30, 45.0):
        if t1 - 30 < uu < t2 + 30:
            continue
        z = deck(uu)
        g = gz(uu)
        if z - g > 6:
            x, y = W(uu, 0)
            k.box(x, y, (g - 2 + z - 1.2) / 2, 6.0, width * 0.9, z - 1.2 - g + 2, style.get("pier_mat", anchor_mat), yaw)
    # towers
    for tu in (t1, t2):
        style["tower"](city, W, tu, yaw, tower_h, deck(tu))
    # anchorages
    for au in (a1, a2):
        if e1 < au < e2:
            x, y = W(au, 0)
            g = gz(au)
            k.box(x, y, (g - 2 + deck(au) + 8) / 2, 40.0, width + 14, deck(au) + 10 - g, anchor_mat, yaw)
    # main cables: parabola between tower tops, straight back-stays to the anchorages
    top = tower_h - 3.0
    offs = style["cables"]
    sag_low = deck_z + 4.0 + 2.5
    for v in offs:
        pts3 = []
        for uu in np.linspace(a1, a2, 72):
            if uu < t1:
                f = (uu - a1) / (t1 - a1)
                z = lerp(deck(a1) + 6, top, f)
            elif uu > t2:
                f = (uu - t2) / (a2 - t2)
                z = lerp(top, deck(a2) + 6, f)
            else:
                q = 2 * uu / main_span
                z = sag_low + (top - sag_low) * q * q
            x, y = W(uu, v)
            pts3.append((x, y, z, uu))
        for p0, p1 in zip(pts3[:-1], pts3[1:]):
            k.strut(p0[:3], p1[:3], 0.45, cable_mat)
        # suspenders
        if abs(v) == max(abs(o) for o in offs) or len(offs) <= 2:
            for p in pts3[1:-1:1]:
                uu = p[3]
                if abs(uu - t1) < 6 or abs(uu - t2) < 6:
                    continue
                zd = deck(uu) + 0.6
                if p[2] - zd > 1.0:
                    k.cyl_z(p[0], p[1], zd, p[2], 0.12, cable_mat)
    # diagonal stays (the Brooklyn web)
    if style.get("stays"):
        vmax = max(abs(o) for o in offs)
        for tu in (t1, t2):
            for sgn in (-1, 1):
                for v in (-vmax, vmax):
                    for j in range(1, 9):
                        uu = tu + sgn * j * 16.0
                        if not (a1 < uu < a2):
                            continue
                        x0, y0 = W(tu, v)
                        x1, y1 = W(uu, v)
                        k.strut((x0, y0, top - 6), (x1, y1, deck(uu) + 0.8), 0.15, cable_mat)
    city.skip_names.append(name_re)
    city.exclude.append(LineString([W(e1, 0), W(e2, 0)]).buffer(width / 2 + 6))
    return {"W": W, "yaw": yaw, "t1": t1, "t2": t2, "deck": deck, "a1": a1, "a2": a2, "e1": e1, "e2": e2}


# ============================================================================ NEW YORK

def nyc_tower_brooklyn(city, W, u, yaw, H, dz):
    k = city.kit
    depth, half_w = 18.0, 20.0
    m = "granite"
    x, y = W(u, 0)
    k.box(x, y, (dz - 9) / 2, depth + 4, 2 * half_w + 4, dz + 9, m, yaw)              # caisson + base below deck
    for v0, v1 in ((-20, -11), (-3, 3), (11, 20)):                                    # three columns
        xc, yc = W(u, (v0 + v1) / 2)
        k.box(xc, yc, (dz + H - 16) / 2, depth, v1 - v0, H - 16 - dz, m, yaw)
    k.box(x, y, H - 9, depth, 2 * half_w, 18.0, m, yaw)                               # arch crown
    k.box(x, y, H + 0.6, depth + 1.6, 2 * half_w + 1.6, 1.2, m, yaw)                  # cornice
    for v in (-7, 7):                                                                  # pointed arch heads
        for sgn in (-1, 1):
            xa, ya = W(u, v + sgn * 2.2)
            k.box(xa, ya, H - 19.5, depth - 0.4, 3.4, 6.0, m, yaw + 0.0)
        xa, ya = W(u, v)
        k.box(xa, ya, H - 17.0, depth - 0.4, 2.0, 2.0, m, yaw)


def nyc_tower_manhattan(city, W, u, yaw, H, dz):
    k = city.kit
    m = "steel_blue"
    x, y = W(u, 0)
    k.box(x, y, (dz - 12 - 8) / 2, 16.0, 52.0, dz - 12 + 8, "granite", yaw)            # masonry pier to the lower deck
    for v in (-21.5, 21.5):
        xl, yl = W(u, v)
        k.box(xl, yl, (dz - 12 + H) / 2, 9.0, 4.5, H - dz + 12, m, yaw)                 # legs
        xl2, yl2 = W(u, v * 1.04)
        k.box(xl2, yl2, (dz - 12 + H * 0.55) / 2, 10.5, 5.2, H * 0.55 - dz + 12, m, yaw)  # thicker lower legs
    for zb in (dz + 16, dz + 34, H - 4):
        xb, yb = W(u, 0)
        k.box(xb, yb, zb, 6.0, 43.0, 3.2, m, yaw)                                       # portals
    # X bracing between the portals
    for (za, zb) in ((dz + 17.6, dz + 32.4), (dz + 35.6, H - 5.6)):
        pa, pb = W(u, -21), W(u, 21)
        k.strut((pa[0], pa[1], za), (pb[0], pb[1], zb), 0.6, m)
        k.strut((pb[0], pb[1], za), (pa[0], pa[1], zb), 0.6, m)
    for v in (-21.5, 21.5):                                                              # saddles / finials
        xl, yl = W(u, v)
        k.box(xl, yl, H + 1.5, 7.0, 5.5, 3.0, m, yaw)
        k.cyl_z(xl, yl, H + 3.0, H + 7.0, 0.8, m)


def nyc_statue(city):
    k = city.kit
    x0, y0 = city.ll(40.68925, -74.04450)
    g = float(city.ground(x0, y0))
    # star fort (two rotated squares) and plinth
    for yaw in (0.0, 45.0):
        k.box(x0, y0, g + 3.5, 62.0, 62.0, 9.0, "granite", yaw + 10)
    k.box(x0, y0, g + 11.0, 32.0, 32.0, 6.0, "granite", 10)
    # pedestal: tapered stack
    z = g + 14.0
    for i, (w, h) in enumerate(((26.0, 6.0), (22.0, 10.0), (19.5, 8.0), (21.0, 2.0), (17.5, 9.0), (19.0, 2.5))):
        k.box(x0, y0, z + h / 2, w, w, h, "granite", 10)
        z += h
    # figure (generic robed figure with a raised torch), copper green
    m = "verdigris"
    base = z
    for i, (r, h) in enumerate(((8.6, 8.0), (7.8, 8.0), (7.0, 8.0), (6.0, 6.0), (5.2, 4.0))):
        k.cyl_z(x0, y0, base, base + h, r, m)
        base += h
    shoulder = base
    k.cyl_z(x0, y0, shoulder, shoulder + 3.0, 2.0, m)                     # neck
    k.cyl_z(x0, y0, shoulder + 3.0, shoulder + 8.5, 3.0, m)               # head
    for i in range(7):                                                    # crown rays
        a = math.radians(-60 + i * 20)
        k.strut((x0, y0, shoulder + 7.0), (x0 + 6.5 * math.cos(a), y0 + 6.5 * math.sin(a), shoulder + 9.0), 0.35, m)
    # raised arm to the torch
    ax, ay = x0 + 3.5, y0 - 1.0
    tx, ty, tz = x0 + 5.0, y0 - 2.0, shoulder + 26.0
    k.strut((ax, ay, shoulder - 1.0), (tx, ty, tz - 3.0), 1.4, m)
    k.cyl_z(tx, ty, tz - 3.0, tz + 1.0, 1.6, m)
    k.cyl_z(tx, ty, tz + 1.0, tz + 3.6, 1.3, "torch")
    # tablet arm
    k.box(x0 - 4.5, y0 + 2.5, shoulder - 6.0, 2.0, 4.5, 7.0, m, 15.0, 10.0)
    city.exclude.append(Point(x0, y0).buffer(70))
    return x0, y0, g, shoulder + 30.0


def nyc_high_line(city):
    cs = [c for c, t in city.f["rails"] if "High Line" in t.get("name", "")]
    if not cs:
        return None
    k = city.kit
    n = 0
    longest = None
    for c in cs:
        cc, ss = resample_line(c, 18.0)
        for i in range(len(cc) - 1):
            p0, p1 = cc[i], cc[i + 1]
            d = p1 - p0
            L = float(np.hypot(*d))
            if L < 0.5:
                continue
            mid = (p0 + p1) / 2
            yaw = math.degrees(math.atan2(d[1], d[0]))
            gz = float(city.ground(mid[0], mid[1]))
            top = gz + 9.0
            k.box(mid[0], mid[1], top - 0.6, L + 0.4, 10.0, 1.2, "hl_deck", yaw)
            k.box(mid[0], mid[1], top - 2.1, L + 0.4, 9.0, 1.8, "steel_dark", yaw)
            nx, ny = -d[1] / L, d[0] / L
            for sg in (-1, 1):
                k.box(mid[0] + nx * sg * 4.9, mid[1] + ny * sg * 4.9, top + 0.55, L + 0.4, 0.2, 1.1, "steel_dark", yaw)
            if i % 2 == 0:
                for sg in (-1, 1):
                    k.box(p0[0] + nx * sg * 3.8, p0[1] + ny * sg * 3.8, (gz - 1 + top - 3) / 2, 0.9, 0.9, top - 3 - gz + 1,
                          "steel_dark", yaw)
            n += 1
        if longest is None or len(cc) > len(longest):
            longest = cc
    city.skip_names.append(r"High Line")
    print(f"  NewYork: High Line {n} segments")
    return longest


def nyc_est(city):
    rng = city.rng

    def est(r):
        a = r["area"]
        z = r.get("zone")
        if z in ("commercial", "retail"):
            return rng.uniform(14, 40)
        if z == "industrial":
            return rng.uniform(8, 14)
        if a < 160:
            return rng.uniform(9, 12.5)
        return rng.uniform(12, 24)
    return est


def nyc_style(city):
    rng = city.rng

    def st(r):
        h = r["h"]
        p = rng.random()
        if h > 170:
            mat = "fac_glass" if p < 0.55 else ("fac_glass2" if p < 0.75 else "fac_stone")
        elif h > 70:
            mat = ["fac_glass", "fac_stone", "fac_concrete", "fac_glass2", "fac_brick2"][int(rng.choice(5, p=[0.3, 0.3, 0.15, 0.1, 0.15]))]
        elif h > 25:
            mat = ["fac_brick", "fac_brick2", "fac_stone", "fac_concrete"][int(rng.choice(4, p=[0.35, 0.25, 0.25, 0.15]))]
        else:
            mat = ["fac_brick", "fac_brick2", "fac_stone", "fac_beige"][int(rng.choice(4, p=[0.45, 0.3, 0.15, 0.1]))]
        return {"mat": mat}
    return st


def nyc_details(city):
    rng = city.rng
    k = city.kit

    def det(r):
        h, top = r["h"], r["top"]
        if r["part"] and r["min_h"] > 0:
            return
        if 22 < h < 95 and r["area"] > 250 and rng.random() < 0.22:          # wooden rooftop water tank
            a = math.radians(r["ang"])
            off = (rng.random() - 0.5) * r["L"] * 0.5
            x, y = r["cx"] + off * math.cos(a), r["cy"] + off * math.sin(a)
            for dx, dy in ((-1.6, -1.6), (1.6, -1.6), (1.6, 1.6), (-1.6, 1.6)):
                k.box(x + dx, y + dy, top + 2.0, 0.35, 0.35, 4.0, "steel_dark")
            k.cyl_z(x, y, top + 4.0, top + 9.0, 2.6, "tank")
            k.cyl_z(x, y, top + 9.0, top + 10.2, 2.0, "tank_roof")
            k.cyl_z(x, y, top + 10.2, top + 11.0, 1.0, "tank_roof")
        if h > 150:
            k.box(r["cx"], r["cy"], top + 0.6, 1.0, 1.0, 1.2, "aviation")
        if 30 < h < 150 and r["area"] > 400 and rng.random() < 0.35:          # rooftop mechanical box
            k.box(r["cx"], r["cy"], top + 2.0, min(10, r["L"] * 0.35), min(8, r["W"] * 0.35), 4.0, "fac_concrete", r["ang"])
    return det


def build_newyork():
    """NewYork lives in newyork.py (full street grid at planimetric widths, NYC footprint heights, lidar setbacks,
    procedural landmarks from real dimensions); the older version is below."""
    import newyork
    return newyork.build()


def build_newyork_v1():
    t0 = time.time()
    c = City("NewYork", 40.7300, -73.9950, 5000.0, os.path.join(RAW, "newyork"), seed=4001)
    c.night = True
    c.load_features()
    c.build_terrain(os.path.join(RAW, "newyork", "dem.npy"), dsm=False)
    c.ground_mask()
    # landmarks first (they claim space from OSM buildings)
    sx, sy, sg, stop = nyc_statue(c)
    bb = suspension_bridge(c, r"^Brooklyn Bridge", 486.0, 84.0, 40.0, 283.0,
                           {"tower": nyc_tower_brooklyn, "tower_depth": 18.0, "openings": (-7.0, 7.0), "opening_w": 8.0,
                            "cables": (-12.5, -5.0, 5.0, 12.5), "stays": True},
                           26.0, "granite", "deck", "steel_dark", "granite")
    mb = suspension_bridge(c, r"^Manhattan Bridge", 448.0, 103.0, 41.0, 221.0,
                           {"tower": nyc_tower_manhattan, "tower_depth": 10.0, "cables": (-18.5, -10.0, 10.0, 18.5),
                            "pier_mat": "granite"},
                           37.0, "granite", "deck", "steel_blue", "steel_blue", lower_deck=8.5)
    hl = nyc_high_line(c)
    c.load_buildings()
    c.build_buildings(nyc_est(c), nyc_style(c), budget=95000, details=nyc_details(c), merge_area=700.0, merge_h=24.0)
    c.build_transport(lamp="lamp", deck_lamp="lamp")
    c.build_piers()
    c.make_blocked()
    c.place_trees({"plane": ("island_tree_02", 1.7, 2.6, 1, 0.75, [600, 1300]),
                   "oak": ("island_tree_01", 1.6, 2.4, 1, 0.25, [600, 1300])}, budget=9000,
                  street={"primary": 16.0, "secondary": 18.0})
    # ---- gates: Battery -> Liberty -> back up the East River under both bridges -> Wall St canyon -> High Line -> Midtown
    g = c.gate
    bat = c.ll(40.7020, -74.0165)
    yaw_l = math.degrees(math.atan2(sy - bat[1], sx - bat[0]))
    for f_ in (0.25, 0.5, 0.75):
        g(lerp(bat[0], sx, f_), lerp(bat[1], sy, f_), 0, yaw_l, 6.0, 6.0, agl=4.0)               # skim the harbour
    # loop the statue: around the plinth and up past the torch
    for i, ang in enumerate((200.0, 290.0, 20.0)):
        a = math.radians(ang)
        g(sx + 44 * math.cos(a), sy + 44 * math.sin(a), sg + 22, ang + 90.0, 6.0, 6.0)
    g(sx + 14.0, sy - 2.0, stop + 4.0, 90.0, 7.0, 7.0, pitch=90.0)                                  # dive past the torch
    if bb:
        W, yb = bb["W"], bb["yaw"]
        for tu in (bb["t2"], bb["t1"]):   # through the Brooklyn tower arches, then under the span
            x, y = W(tu, 7.0)
            g(x, y, bb["deck"](tu) + 14.0, yb + 180.0, 6.0, 8.0)
        x, y = W(0.0, 0.0)
        g(x, y, 18.0, yb + 90.0, 10.0, 10.0)                                                       # under mid-span
    if mb:
        W, ym = mb["W"], mb["yaw"]
        x, y = W(0.0, 0.0)
        g(x, y, mb["deck"](0.0) - 4.25, ym + 180.0, 12.0, 5.0)                                     # between the two decks
        x, y = W(mb["t1"], 0.0)
        g(x, y, mb["deck"](mb["t1"]) + 24.0, ym + 180.0, 10.0, 10.0)                               # through the portal
        x, y = W(mb["t2"] + 120, 0.0)
        g(x, y, 20.0, ym + 90.0, 10.0, 10.0)
    # Wall Street / Broadway canyon, then One-WTC-ish dive
    for (la, lo, yaw, z) in ((40.70645, -74.00910, -60.0, 14.0), (40.70760, -74.01120, -60.0, 16.0),
                             (40.70910, -74.01040, -120.0, 22.0), (40.71240, -74.00870, -120.0, 24.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 6.0, 6.0, agl=z)
    if hl is not None and len(hl) > 10:
        for f_ in (0.2, 0.5, 0.8):
            i = int(f_ * (len(hl) - 2))
            p0, p1 = hl[i], hl[i + 1]
            gz = float(c.ground(p0[0], p0[1]))
            g(p0[0], p0[1], gz + 12.0, math.degrees(math.atan2(p1[1] - p0[1], p1[0] - p0[0])), 6.0, 5.0)
    # Midtown: Fifth Ave canyon toward the park, and a high gate by the tallest tower
    for (la, lo) in ((40.7484, -73.9845), (40.7545, -73.9803), (40.7605, -73.9760)):
        x, y = c.ll(la, lo)
        g(x, y, 0, -61.0, 6.0, 6.0, agl=22.0)
    tall = sorted(c.buildings, key=lambda r: -r["top"])[:1]
    for r in tall:
        a = math.radians(r["ang"] + 90)
        off = r["W"] / 2 + 14
        g(r["cx"] + off * math.cos(a), r["cy"] + off * math.sin(a), r["top"] - 30, r["ang"], 10.0, 10.0)
    c.check_gates()
    spawn = (bat[0], bat[1], float(c.ground(*bat)), yaw_l)

    def P(la, lo, z):
        x, y = c.ll(la, lo)
        return (x, y, z)
    c.views = [(P(40.6960, -74.0300, 160), P(40.7130, -74.0080, 120), "Lower Manhattan from the harbour"),
               (P(40.7000, -73.9890, 70), P(40.7080, -73.9980, 40), "Brooklyn and Manhattan bridges"),
               (P(40.7300, -73.9950, 350), P(40.7560, -73.9850, 150), "Midtown from the south"),
               (P(40.6850, -74.0400, 60), P(40.68925, -74.04450, 50), "the island statue")]
    c.box_opts = default_box_opts()
    t, layout = c.save(DATA, spawn)
    print(f"  NewYork done in {time.time() - t0:.0f}s")
    return c, t, layout


# ============================================================================ shared defaults

GLOWS = ("lamp", "aviation", "torch", "neon_pink", "neon_cyan", "neon_yellow", "neon_green", "neon_red", "neon_blue",
         "screen_a", "screen_b", "pool", "flame", "capsule", "tree_glow", "deck_light", "ferry_light")


def default_box_opts():
    o = {}
    for m in GLOWS:
        o[m] = {"shadows": False, "lumen": False, "collision": m not in ("lamp", "aviation", "neon_pink", "neon_cyan",
                                                                         "neon_yellow", "neon_green", "neon_red", "neon_blue")}
    for m in ("road", "rail", "zebra"):
        o[m] = {"shadows": False, "lumen": False}
    for m in ("pole", "steel_dark", "tank", "tank_roof", "roof_clay", "roof_grey", "roof_tin"):
        o.setdefault(m, {})
        o[m]["lumen"] = False
    for m in ("pole", "tank", "tank_roof"):
        o[m]["cull_m"] = [900, 1500]
    return o


def palm(k, x, y, g, h, rng, lean=4.0):
    """Coconut-style palm: the procedural palm meshes of fpvmaps/realcity.py (variant 0 = 16.5 m tall slender trunk,
    variant 1 = 9.5 m stocky), scaled to height h and leaned a little."""
    v = 0 if h > 10.5 else 1
    base = 16.5 if v == 0 else 9.5
    k.palms.append([round(float(x), 2), round(float(y), 2), round(float(g) - 0.3, 2), round(rng.random() * 360.0, 1),
                    round(rng.uniform(-lean, lean), 1), round(rng.uniform(-lean, lean), 1), round(h / base, 3), v])


def backdrop(city, dem_file, peak_ll, place_km, name, half_m, n_out=257):
    """Distant mountain as a scaled heightfield mesh on the horizon (same bearing and apparent size as the real one)."""
    Z = np.load(os.path.join(RAW, dem_file)).astype(np.float64)
    Z = np.nan_to_num(Z, nan=float(np.nanmin(Z)))
    n = Z.shape[0]
    idx = np.linspace(0, n - 1, n_out).round().astype(int)
    Z = Z[np.ix_(idx, idx)]
    px, py = city.ll(*peak_ll)
    real = math.hypot(px, py)
    s = place_km * 1000.0 / real
    base = float(np.percentile(Z, 5))
    Zs = (Z - base) * s
    # fade the edges down so the tile has no walls
    c = np.linspace(-1, 1, n_out)
    X, Y = np.meshgrid(c, c)
    r = np.maximum(np.abs(X), np.abs(Y))
    Zs = Zs * np.clip((1.0 - r) / 0.25, 0, 1) - 60.0 * (r > 0.92)
    zmin, zmax = float(Zs.min() - 1), float(Zs.max() + 1)
    q = np.round((Zs - zmin) / (zmax - zmin) * 65535).astype(np.uint16)
    fn = f"{city.name.lower()}_{name}.r16"
    q.astype("<u2").tofile(os.path.join(DATA, fn))
    d = place_km * 1000.0 / real
    spacing = 2 * half_m / (n_out - 1) * s
    return {"heightmap": fn, "grid": n_out, "spacing_m": round(spacing, 4), "z_min_m": round(zmin, 3),
            "z_max_m": round(zmax, 3), "loc": [round(px * d, 1), round(py * d, 1), -20.0], "name": name,
            "scale": round(s, 5), "real_km": round(real / 1000, 1)}


# ============================================================================ JAKARTA

JKT_CORRIDOR = [(-6.1800, 106.8228), (-6.1878, 106.8228), (-6.1950, 106.8231), (-6.2010, 106.8228), (-6.2085, 106.8190),
                (-6.2195, 106.8137), (-6.2275, 106.8030)]
JKT_KUNINGAN = [(-6.2050, 106.8300), (-6.2180, 106.8310), (-6.2300, 106.8330)]
JKT_GATSU = [(-6.2195, 106.8137), (-6.2270, 106.8230), (-6.2335, 106.8325)]
JKT_SCBD = (-6.2260, 106.8085)


def jkt_monas(city):
    k = city.kit
    x0, y0 = city.ll(-6.17539, 106.82718)
    g = float(city.ground(x0, y0))
    # sunken courtyard + base hall
    k.box(x0, y0, g + 0.4, 118.0, 118.0, 1.6, "stone_white")
    k.box(x0, y0, g + 2.5, 80.0, 80.0, 5.0, "stone_white")
    # the cup: a stepped frustum widening to 45 m at 17 m
    z = g + 5.0
    for i in range(6):
        w = 30.0 + i * 3.0
        k.box(x0, y0, z + 1.0, w, w, 2.0, "stone_white")
        z += 2.0
    k.box(x0, y0, z + 0.5, 45.0, 45.0, 1.0, "stone_white")      # platform rim
    k.box(x0, y0, z + 1.6, 45.0, 1.0, 1.2, "stone_white")
    z0 = z + 1.0
    # obelisk: square section, tapering 8.2 m -> 5.6 m over ~98 m
    n = 14
    top = g + 115.0
    for i in range(n):
        za = lerp(z0, top, i / n)
        zb = lerp(z0, top, (i + 1) / n)
        w = lerp(8.2, 5.6, (i + 0.5) / n)
        k.box(x0, y0, (za + zb) / 2, w, w, zb - za + 0.02, "stone_white")
    k.box(x0, y0, top + 1.2, 7.6, 7.6, 2.4, "stone_white")        # observation deck
    k.box(x0, y0, top + 2.8, 4.0, 4.0, 0.8, "gold")
    # the flame: stacked, twisting gold blocks
    fz = top + 3.2
    for i, (w, h, rot) in enumerate(((3.6, 3.0, 0), (4.4, 2.6, 18), (3.6, 2.6, 36), (2.8, 2.4, 54), (2.0, 2.2, 72), (1.2, 2.0, 90))):
        k.box(x0, y0, fz + h / 2, w, w, h, "flame", rot)
        fz += h
    city.exclude.append(Point(x0, y0).buffer(62))
    # palm ring around the courtyard
    for i in range(36):
        a = 2 * math.pi * i / 36
        px, py = x0 + 78 * math.cos(a), y0 + 78 * math.sin(a)
        palm(k, px, py, float(city.ground(px, py)), 11.0 + city.rng.random() * 3.0, city.rng)
    return x0, y0, g, fz


def jkt_welcome(city):
    """Generic roundabout fountain with a tall column and figure group (Bundaran HI-like)."""
    k = city.kit
    x0, y0 = city.ll(-6.19494, 106.82301)
    g = float(city.ground(x0, y0))
    k.cyl_z(x0, y0, g - 0.5, g + 0.8, 52.0, "stone_white")
    k.cyl_z(x0, y0, g + 0.6, g + 0.9, 48.0, "pool")
    k.cyl_z(x0, y0, g + 0.8, g + 3.0, 7.0, "stone_white")
    k.box(x0, y0, g + 3.0 + 13.0, 3.0, 3.0, 26.0, "stone_white", 20)
    k.cyl_z(x0, y0, g + 29.0, g + 33.5, 1.3, "verdigris")
    k.strut((x0 + 0.6, y0, g + 32.5), (x0 + 2.2, y0 - 0.8, g + 36.0), 0.35, "verdigris")
    k.strut((x0 - 0.6, y0, g + 32.5), (x0 - 2.2, y0 + 0.8, g + 36.0), 0.35, "verdigris")
    city.exclude.append(Point(x0, y0).buffer(55))
    return x0, y0, g


def jkt_est(city):
    rng = city.rng
    cor = [city.ll(*p) for p in JKT_CORRIDOR]
    kun = [city.ll(*p) for p in JKT_KUNINGAN]
    gat = [city.ll(*p) for p in JKT_GATSU]
    scbd = city.ll(*JKT_SCBD)

    def est(r):
        x, y, a = r["cx"], r["cy"], r["area"]
        d = min(dist_to_polyline(x, y, cor), dist_to_polyline(x, y, kun), dist_to_polyline(x, y, gat),
                math.hypot(x - scbd[0], y - scbd[1]) - 300)
        cbd = math.exp(-(max(d, 0) / 420.0) ** 2)
        z = r.get("zone")
        if a > 900 and cbd > 0.25:
            return 45 + 190 * cbd * rng.random() ** 0.6
        if a > 400 and cbd > 0.4:
            return 20 + 70 * rng.random()
        if a > 2500:
            return 14 + 18 * rng.random()          # malls, ministries
        if z in ("commercial", "retail") or (a > 250 and rng.random() < 0.3):
            return 8 + 12 * rng.random()           # ruko shophouses
        return 3.6 + (3.4 if rng.random() < 0.35 else 0.0) + rng.random() * 0.8   # kampung: 1-2 storeys
    return est


def jkt_style(city):
    rng = city.rng

    def st(r):
        h = r["h"]
        p = rng.random()
        if h > 60:
            mat = ["fac_glass", "fac_glass2", "fac_concrete", "fac_white"][int(rng.choice(4, p=[0.4, 0.25, 0.15, 0.2]))]
            return {"mat": mat}
        if h > 18:
            return {"mat": ["fac_white", "fac_concrete", "fac_beige", "fac_glass"][int(rng.choice(4, p=[0.35, 0.25, 0.25, 0.15]))]}
        if h > 7.5:
            return {"mat": ["fac_beige", "fac_white", "fac_panel"][int(rng.choice(3, p=[0.45, 0.4, 0.15]))]}
        roof = "roof_clay" if p < 0.62 else ("roof_tin" if p < 0.9 else None)
        return {"mat": "fac_beige" if rng.random() < 0.55 else "fac_white", "roof": roof}
    return st


def jkt_details(city):
    rng = city.rng
    k = city.kit

    def det(r):
        if r["h"] > 120:
            k.box(r["cx"], r["cy"], r["top"] + 0.6, 1.0, 1.0, 1.2, "aviation")
        if 20 < r["h"] < 120 and r["area"] > 500 and rng.random() < 0.3:
            k.box(r["cx"], r["cy"], r["top"] + 2.5, min(12, r["L"] * 0.4), min(9, r["W"] * 0.4), 5.0, "fac_concrete", r["ang"])
    return det


def pick_waterway(city, names, n=3, agl=3.0, frac=(0.3, 0.5, 0.7)):
    cs = [(c, w, t) for c, w, t in city.f["waterway"] if any(nm in (t.get("name", "") + t.get("name:en", "")) for nm in names)]
    if not cs:
        return []
    c = max(cs, key=lambda e: len(e[0]))[0]
    c = c[city.inside(c[:, 0], c[:, 1], 200)]
    if len(c) < 4:
        return []
    cc, ss = resample_line(c, 10.0)
    out = []
    for f_ in frac[:n]:
        i = int(f_ * (len(cc) - 2))
        p0, p1 = cc[i], cc[i + 1]
        lv = city.level[int(round((p0[1] + city.half) / city.sp)), int(round((p0[0] + city.half) / city.sp))]
        z = (0.0 if np.isnan(lv) else float(lv)) + agl
        out.append((p0[0], p0[1], z, math.degrees(math.atan2(p1[1] - p0[1], p1[0] - p0[0]))))
    return out


def build_jakarta():
    t0 = time.time()
    c = City("Jakarta", -6.2000, 106.8220, 4500.0, os.path.join(RAW, "jakarta"), seed=6206)
    c.load_features()
    c.drop_minor_service()
    c.build_terrain(os.path.join(RAW, "jakarta", "dem.npy"), dsm=True, land_min=1.0)
    c.ground_mask()
    c.flatten_roads()
    mx, my, mg, mtop = jkt_monas(c)
    wx, wy_, wg = jkt_welcome(c)
    c.load_buildings(level_h=3.4)
    c.build_buildings(jkt_est(c), jkt_style(c), budget=60000, details=jkt_details(c), merge_area=260.0, merge_h=12.0,
                      merge_gap=1.8, merge_cell=200.0)
    c.build_transport(elev_h=7.5)
    c.build_piers()
    c.make_blocked()
    c.place_trees({"rain_tree": ("island_tree_02", 2.0, 3.0, 1, 0.6, [600, 1300]),
                   "angsana": ("island_tree_01", 1.8, 2.6, 1, 0.25, [600, 1300]),
                   "mahogany": ("island_tree_03", 1.8, 2.6, 1, 0.15, [600, 1300])}, budget=10000,
                  street={"primary": 14.0, "trunk": 14.0, "secondary": 16.0})
    # palms along the Thamrin / Sudirman median
    cor = np.array([c.ll(*p) for p in JKT_CORRIDOR[:6]])
    cc, _ = resample_line(cor, 26.0)
    for p in cc:
        if c.is_free(np.array([p[0]]), np.array([p[1]]))[0]:
            palm(c.kit, p[0], p[1], float(c.ground(p[0], p[1])), 9.0 + c.rng.random() * 3, c.rng)
    g = c.gate
    # spawn: the south lawn of the square, looking north at the monument
    sxy = (mx + 30.0, my + 330.0)
    yaw_s = math.degrees(math.atan2(my - sxy[1], mx - sxy[0]))
    g(mx, my + 200, 0, -90.0, 7.0, 7.0, agl=6.0)
    for i, ang in enumerate((90.0, 180.0, 270.0, 0.0)):          # spiral up the obelisk
        a = math.radians(ang)
        g(mx + 26 * math.cos(a), my + 26 * math.sin(a), mg + 30 + i * 18, ang + 90.0, 6.0, 6.0)
    g(mx, my, mtop + 10.0, 0.0, 7.0, 7.0, pitch=90.0)              # dive over the flame
    g(mx, my - 210, 0, -90.0, 7.0, 7.0, agl=5.0)
    # down Thamrin to the roundabout, through the corridor
    path = [c.ll(*p) for p in JKT_CORRIDOR]
    for i in range(1, len(path)):
        (ax, ay), (bx, by) = path[i - 1], path[i]
        yaw = math.degrees(math.atan2(by - ay, bx - ax))
        for f_ in ((0.5,) if i != 2 else (0.3, 0.8)):
            g(lerp(ax, bx, f_), lerp(ay, by, f_), 0, yaw, 7.0, 7.0, agl=26.0 if i > 2 else 14.0)
    g(wx, wy_ - 60, 0, 90.0, 8.0, 8.0, agl=18.0)                   # over the fountain
    # SCBD tower gap: between the two tallest towers near SCBD
    sc = c.ll(*JKT_SCBD)
    near = sorted([r for r in c.buildings if math.hypot(r["cx"] - sc[0], r["cy"] - sc[1]) < 700 and r["h"] > 80],
                  key=lambda r: -r["h"])[:2]
    if len(near) == 2:
        a, b = near
        zz = min(a["top"], b["top"]) * 0.6
        yaw = math.degrees(math.atan2(b["cy"] - a["cy"], b["cx"] - a["cx"])) + 90.0
        g((a["cx"] + b["cx"]) / 2, (a["cy"] + b["cy"]) / 2, zz, yaw, 8.0, 8.0)
    # under the toll-road flyovers at Semanggi
    sem = c.ll(-6.2195, 106.8137)
    decks = [b for b in c.kit.boxes if b[7] == "deck" and math.hypot(b[0] - sem[0], b[1] - sem[1]) < 450 and b[2] > 9]
    for b in decks[::max(1, len(decks) // 3)][:3]:
        gz = float(c.ground(b[0], b[1]))
        g(b[0], b[1], gz + (b[2] - b[5] / 2 - gz) / 2, b[6] + 90.0, 5.0, min(6.0, (b[2] - gz) * 0.6))
    for (x, y, z, yaw) in pick_waterway(c, ["Banjir Kanal", "Kanal Banjir", "Ciliwung", "Krukut"], 3, agl=3.0):
        g(x, y, z, yaw, 7.0, 5.0)
    c.check_gates()
    c.box_opts = default_box_opts()
    c.views = [((mx + 60, my + 420, 45), (mx, my, 70), "Merdeka Square and the national monument"),
               ((mx - 500, my + 2500, 220), (mx, my + 5200, 60), "the Thamrin / Sudirman corridor"),
               ((sem[0] + 400, sem[1] - 300, 60), (sem[0], sem[1], 20), "Semanggi flyovers"),
               ((sem[0] - 1200, sem[1] - 1400, 160), (sem[0] + 600, sem[1] + 800, 30), "kampung roofs and towers")]
    t, layout = c.save(DATA, (sxy[0], sxy[1], float(c.ground(*sxy)), yaw_s))
    print(f"  Jakarta done in {time.time() - t0:.0f}s")
    return c, t, layout


# ============================================================================ SINGAPORE

def sg_skypark(city):
    """Three hotel towers carrying one long sky deck (generic silhouette at the real site)."""
    k = city.kit
    T = [city.ll(1.28270, 103.86024), city.ll(1.28368, 103.86071), city.ll(1.28459, 103.86102)]
    T = np.array(T)
    d = T[2] - T[0]
    yaw_line = math.degrees(math.atan2(d[1], d[0]))
    ax = d / np.linalg.norm(d)
    nrm = np.array([-ax[1], ax[0]])
    g = float(np.mean([city.ground(*p) for p in T]))
    H = 194.0
    for i, p in enumerate(T):
        # each tower: two slab legs, the east one leaning in and meeting the west one near the top
        for side, lean in ((-1, 0.0), (1, 1.0)):
            for j in range(10):
                za, zb = g + H * j / 10, g + H * (j + 1) / 10
                spread = 13.0 + 9.0 * lean * (1 - (j + 0.5) / 10) ** 1.4
                c_ = p + nrm * side * spread
                k.box(c_[0], c_[1], (za + zb) / 2, 24.0, 10.0, zb - za + 0.05, "fac_glass2", yaw_line + 90.0)
        k.box(p[0], p[1], g + 30, 24.0, 16.0, 60.0, "fac_glass2", yaw_line + 90.0)
        city.exclude.append(Point(*p).buffer(30))
    # sky deck: 340 m long, 38 m wide, cantilevered past the north tower
    c0 = T[0] - ax * 40.0
    c1 = T[2] + ax * 90.0
    cm = (c0 + c1) / 2
    Ld = float(np.linalg.norm(c1 - c0))
    k.box(cm[0], cm[1], g + H + 3.0, Ld, 38.0, 6.0, "skydeck", yaw_line)
    k.box(cm[0], cm[1], g + H + 6.4, Ld * 0.45, 10.0, 0.8, "pool", yaw_line)
    for t in np.linspace(-0.45, 0.45, 9):
        q = cm + ax * Ld * t
        k.box(q[0], q[1], g + H + 6.0, 6.0, 30.0, 0.4, "frond", yaw_line)
    return T, g, H, ax, nrm, c1


def sg_supertrees(city):
    k = city.kit
    cx, cy = city.ll(1.28198, 103.86388)
    rng = city.rng
    trees = []
    spots = [(0, 0, 50), (-38, -12, 42), (35, -20, 40), (-20, 32, 33), (28, 30, 30), (-60, 22, 26), (58, 8, 27),
             (2, -52, 28), (-48, -46, 25), (48, -50, 25), (70, -30, 26), (-75, -20, 25)]
    for dx, dy, h in spots:
        x, y = cx + dx, cy + dy
        g = float(city.ground(x, y))
        k.cyl_z(x, y, g - 0.5, g + 3, 4.0, "tree_trunk")
        n = 6
        for i in range(n):
            za, zb = g + 3 + (h - 9) * i / n, g + 3 + (h - 9) * (i + 1) / n
            k.cyl_z(x, y, za, zb, lerp(3.2, 1.6, (i + 0.5) / n), "tree_trunk")
        for i, (r, dz) in enumerate(((5.0, 0.0), (8.0, 2.0), (11.0, 4.0), (13.0, 5.5))):
            k.cyl_z(x, y, g + h - 6 + dz, g + h - 5.2 + dz, r, "tree_trunk" if i < 3 else "tree_glow")
        # ribs
        for j in range(8):
            a = 2 * math.pi * j / 8
            k.strut((x + 1.6 * math.cos(a), y + 1.6 * math.sin(a), g + h - 12),
                    (x + 12.5 * math.cos(a), y + 12.5 * math.sin(a), g + h - 0.6), 0.25, "tree_trunk")
        trees.append((x, y, g, h))
    # skyway between the three tallest
    tt = sorted(trees, key=lambda t: -t[3])[:3]
    for a, b in ((tt[0], tt[1]), (tt[0], tt[2])):
        k.beam((a[0], a[1], a[2] + 22), (b[0], b[1], b[2] + 22), 2.2, 0.5, "white_steel")
        for sg_ in (-1, 1):
            dx, dy = b[0] - a[0], b[1] - a[1]
            L = math.hypot(dx, dy)
            nx, ny = -dy / L * 1.1 * sg_, dx / L * 1.1 * sg_
            k.beam((a[0] + nx, a[1] + ny, a[2] + 23.1), (b[0] + nx, b[1] + ny, b[2] + 23.1), 0.08, 1.2, "white_steel")
    city.exclude.append(Point(cx, cy).buffer(95))
    return trees, tt


def sg_wheel(city):
    """Generic observation wheel: rim, spokes, capsules, A-frame (150 m wheel, 165 m to the top)."""
    k = city.kit
    cx, cy = city.ll(1.28933, 103.86302)
    g = float(city.ground(cx, cy))
    R = 75.0
    hz = g + 165.0 - R
    yaw = 30.0          # wheel plane heading (deg); the axle is perpendicular
    a = math.radians(yaw)
    ux, uy = math.cos(a), math.sin(a)          # in-plane horizontal
    ax_, ay_ = -uy, ux                        # axle direction
    nseg = 56
    for off in (-2.2, 2.2):
        pts = []
        for i in range(nseg + 1):
            t = 2 * math.pi * i / nseg
            pts.append((cx + ux * R * math.cos(t) + ax_ * off, cy + uy * R * math.cos(t) + ay_ * off, hz + R * math.sin(t)))
        for p0, p1 in zip(pts[:-1], pts[1:]):
            k.beam(p0, p1, 0.9, 0.9, "wheel")
    for i in range(28):                       # rim braces + capsules
        t = 2 * math.pi * i / 28
        p = (cx + ux * R * math.cos(t), cy + uy * R * math.cos(t), hz + R * math.sin(t))
        k.beam((p[0] - ax_ * 2.2, p[1] - ay_ * 2.2, p[2]), (p[0] + ax_ * 2.2, p[1] + ay_ * 2.2, p[2]), 0.5, 0.5, "wheel")
        q = (cx + ux * (R + 4.5) * math.cos(t), cy + uy * (R + 4.5) * math.cos(t), hz + (R + 4.5) * math.sin(t) - 1.0)
        k.box(q[0], q[1], q[2], 7.0, 4.0, 3.2, "capsule", yaw + 90.0)
    for i in range(24):                       # spokes from both hub ends
        t = 2 * math.pi * i / 24
        for off in (-6.0, 6.0):
            p = (cx + ux * R * math.cos(t) + ax_ * off * 0.36, cy + uy * R * math.cos(t) + ay_ * off * 0.36, hz + R * math.sin(t))
            k.strut((cx + ax_ * off, cy + ay_ * off, hz), p, 0.18, "wheel")
    k.strut((cx - ax_ * 9, cy - ay_ * 9, hz), (cx + ax_ * 9, cy + ay_ * 9, hz), 2.4, "wheel")
    for off in (-1, 1):                       # A-frame legs on one side (cantilevered like the real thing)
        k.strut((cx + ax_ * 14 + ux * off * 30, cy + ay_ * 14 + uy * off * 30, g), (cx + ax_ * 8, cy + ay_ * 8, hz), 1.6, "wheel")
    k.box(cx + ax_ * 10, cy + ay_ * 10, g + 7, 90.0, 40.0, 14.0, "fac_glass", yaw)  # terminal building
    city.exclude.append(Point(cx, cy).buffer(70))
    return cx, cy, g, hz, R, yaw


def sg_domes(city):
    """Two spiky-shelled theatre domes on the bay (generic)."""
    k = city.kit
    for la, lo, r in ((1.28977, 103.85568, 32.0), (1.28945, 103.85660, 28.0)):
        x, y = city.ll(la, lo)
        g = float(city.ground(x, y))
        for i in range(7):
            f = i / 7
            rr = r * math.sqrt(max(0.0, 1 - f * f))
            k.cyl_z(x, y, g + r * 0.7 * f, g + r * 0.7 * (f + 1 / 7) + 0.2, max(rr, 3.0), "dome")
        city.exclude.append(Point(x, y).buffer(r + 4))


SG_CBD = [(1.2840, 103.8514), (1.2800, 103.8540), (1.2765, 103.8455), (1.2880, 103.8510)]


def sg_est(city):
    rng = city.rng
    cbd = [city.ll(*p) for p in SG_CBD]

    def est(r):
        x, y, a = r["cx"], r["cy"], r["area"]
        d = min(math.hypot(x - px, y - py) for px, py in cbd)
        k = math.exp(-(d / 650.0) ** 2)
        z = r.get("zone")
        if a > 800 and k > 0.3:
            return 60 + 180 * k * rng.random() ** 0.7
        if z == "residential" and a > 450:
            return 36 + 15 * rng.random()          # slab blocks, 12-16 storeys
        if z == "residential":
            return 9 + 6 * rng.random()
        if a > 3000:
            return 15 + 20 * rng.random()
        return 9 + 9 * rng.random()                 # shophouses and low blocks
    return est


def sg_style(city):
    rng = city.rng

    def st(r):
        h = r["h"]
        if h > 70:
            return {"mat": ["fac_glass", "fac_glass2", "fac_white", "fac_concrete"][int(rng.choice(4, p=[0.4, 0.3, 0.15, 0.15]))]}
        if h > 30:
            return {"mat": ["fac_white", "fac_panel", "fac_beige", "fac_glass"][int(rng.choice(4, p=[0.35, 0.25, 0.2, 0.2]))]}
        return {"mat": ["fac_beige", "fac_white", "fac_panel"][int(rng.choice(3, p=[0.45, 0.4, 0.15]))],
                "roof": "roof_clay" if h < 13 and rng.random() < 0.4 else None}
    return st


def sg_details(city):
    k = city.kit
    rng = city.rng

    def det(r):
        if r["h"] > 140:
            k.box(r["cx"], r["cy"], r["top"] + 0.6, 1.0, 1.0, 1.2, "aviation")
        if r["h"] > 80 and rng.random() < 0.35:
            k.box(r["cx"], r["cy"], r["top"] + 3.0, min(14, r["L"] * 0.5), min(14, r["W"] * 0.5), 6.0, "fac_glass", r["ang"])
    return det


def build_singapore():
    t0 = time.time()
    c = City("Singapore", 1.2850, 103.8550, 4000.0, os.path.join(RAW, "singapore"), seed=1965)
    c.night = True
    c.load_features()
    c.drop_minor_service()
    c.build_terrain(os.path.join(RAW, "singapore", "dem.npy"), dsm=True, land_min=1.2)
    c.ground_mask()
    c.flatten_roads()
    T, sg_g, H, ax, nrm, deck_end = sg_skypark(c)
    trees, tt = sg_supertrees(c)
    wx, wy_, wg, whz, R, wyaw = sg_wheel(c)
    sg_domes(c)
    c.load_buildings(level_h=3.3)
    c.build_buildings(sg_est(c), sg_style(c), budget=90000, details=sg_details(c), merge_area=300.0, merge_h=14.0)
    c.build_transport(lamp="lamp", deck_lamp="lamp", elev_h=7.0)
    c.build_piers()
    c.make_blocked()
    c.place_trees({"rain_tree": ("island_tree_02", 2.0, 3.0, 1, 0.55, [600, 1300]),
                   "angsana": ("island_tree_01", 1.8, 2.7, 1, 0.3, [600, 1300]),
                   "tembusu": ("island_tree_03", 1.8, 2.6, 1, 0.15, [600, 1300])}, budget=11000,
                  street={"primary": 13.0, "trunk": 13.0, "secondary": 15.0, "tertiary": 18.0})
    g = c.gate
    # spawn: the waterfront promenade west of the bay, looking east at the towers
    sp = c.ll(1.28680, 103.85420)
    tm = T[1]
    yaw_s = math.degrees(math.atan2(tm[1] - sp[1], tm[0] - sp[0]))
    for f_ in (0.3, 0.6):
        g(lerp(sp[0], tm[0], f_), lerp(sp[1], tm[1], f_), 0, yaw_s, 7.0, 6.0, agl=4.0)      # skim the bay
    yl = math.degrees(math.atan2(ax[1], ax[0]))
    for i in (0, 1):                                        # between the towers
        m = (T[i] + T[i + 1]) / 2
        g(m[0], m[1], sg_g + 90.0, yl + 90.0 + 180.0, 10.0, 10.0)
    q = deck_end - ax * 30.0                                # under the cantilever
    g(q[0], q[1], sg_g + H - 14.0, yl + 90.0, 12.0, 10.0)
    g((T[0] + T[2])[0] / 2, (T[0] + T[2])[1] / 2, sg_g + H + 22.0, yl, 10.0, 10.0, pitch=90.0)   # dive at the pool
    # through the supertrees, under the skyway
    for a, b in ((tt[0], tt[1]), (tt[0], tt[2])):
        g((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, a[2] + 16.0, math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) + 90, 6.0, 6.0)
    for tr in trees[3:6]:
        g(tr[0] + 9.0, tr[1], tr[2] + 10.0, 90.0, 5.0, 5.0)
    # the wheel: through the spokes and between the rim and the hub
    a = math.radians(wyaw)
    for t in (math.radians(200), math.radians(270), math.radians(340)):
        rr = R * 0.55
        g(wx + math.cos(a) * rr * math.cos(t), wy_ + math.sin(a) * rr * math.cos(t), whz + rr * math.sin(t), wyaw + 90.0, 6.0, 6.0)
    # up the river past the bridges and the old shophouse quays
    for (x, y, z, yaw) in pick_waterway(c, ["Singapore River"], 3, agl=3.5, frac=(0.25, 0.55, 0.8)):
        g(x, y, z, yaw, 7.0, 4.0)
    # CBD canyon
    for la, lo, yaw in ((1.2832, 103.8512, -45.0), (1.2808, 103.8497, -45.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 7.0, 7.0, agl=40.0)
    tall = sorted(c.buildings, key=lambda r: -r["top"])[:1]
    for r in tall:
        aa = math.radians(r["ang"] + 90)
        off = r["W"] / 2 + 12
        g(r["cx"] + off * math.cos(aa), r["cy"] + off * math.sin(aa), r["top"] - 20, r["ang"], 9.0, 9.0)
    c.check_gates()
    c.box_opts = default_box_opts()
    c.views = [((sp[0] - 60, sp[1] + 40, 40), (tm[0], tm[1], 120), "Marina Bay from the promenade"),
               ((trees[0][0] - 220, trees[0][1] + 160, 45), (trees[0][0], trees[0][1], 30), "the supertree grove"),
               ((wx - 300, wy_ - 260, 120), (wx, wy_, 90), "the observation wheel"),
               ((sp[0] - 900, sp[1] + 600, 260), (sp[0] - 300, sp[1] - 300, 80), "CBD towers")]
    t, layout = c.save(DATA, (sp[0], sp[1], float(c.ground(*sp)), yaw_s))
    print(f"  Singapore done in {time.time() - t0:.0f}s")
    return c, t, layout


# ============================================================================ TOKYO

def tk_lattice_tower(city):
    """Generic red/white lattice tower, 333 m (Tokyo Tower-like silhouette)."""
    k = city.kit
    cx, cy = city.ll(35.65858, 139.74543)
    g = float(city.ground(cx, cy))
    H, Hm = 333.0, 250.0

    def half(z):
        f = min(1.0, z / Hm)
        return 1.6 + 38.0 * (1 - f) ** 1.9

    def col(z):
        return "red_paint" if int(z // 25) % 2 == 0 else "white_paint"
    levels = [0, 8, 18, 30, 45, 62, 80, 100, 122, 145, 155, 175, 200, 225, 250]
    for i in range(len(levels) - 1):
        za, zb = levels[i], levels[i + 1]
        ha, hb = half(za), half(zb)
        for sx, sy in ((1, 1), (1, -1), (-1, -1), (-1, 1)):
            k.strut((cx + sx * ha, cy + sy * ha, g + za), (cx + sx * hb, cy + sy * hb, g + zb), 0.9 if za < 120 else 0.6, col(za))
        # horizontal ring + X braces on each face
        for (x0, y0, x1, y1) in ((1, 1, 1, -1), (1, -1, -1, -1), (-1, -1, -1, 1), (-1, 1, 1, 1)):
            k.beam((cx + x0 * hb, cy + y0 * hb, g + zb), (cx + x1 * hb, cy + y1 * hb, g + zb), 0.6, 0.6, col(zb))
            if za >= 18:
                k.strut((cx + x0 * ha, cy + y0 * ha, g + za), (cx + x1 * hb, cy + y1 * hb, g + zb), 0.25, col(za))
                k.strut((cx + x1 * ha, cy + y1 * ha, g + za), (cx + x0 * hb, cy + y0 * hb, g + zb), 0.25, col(za))
    # base arch portals between the legs (fly through these)
    for (x0, y0, x1, y1) in ((1, 1, 1, -1), (1, -1, -1, -1), (-1, -1, -1, 1), (-1, 1, 1, 1)):
        h0 = half(30)
        k.beam((cx + x0 * h0, cy + y0 * h0, g + 30), (cx + x1 * h0, cy + y1 * h0, g + 30), 1.2, 2.5, "red_paint")
    k.box(cx, cy, g + 150, 2 * half(150) + 6, 2 * half(150) + 6, 10, "fac_glass")     # main deck
    k.box(cx, cy, g + 150, 2 * half(150) + 6.4, 2 * half(150) + 6.4, 1.2, "deck_light")
    k.box(cx, cy, g + 250, 9.0, 9.0, 6.0, "fac_glass")                                # top deck
    for i in range(6):
        za, zb = 250 + i * (H - 250) / 6, 250 + (i + 1) * (H - 250) / 6
        k.cyl_z(cx, cy, g + za, g + zb, lerp(1.6, 0.4, i / 6), col(za))
    k.box(cx, cy, g + H + 0.6, 1.0, 1.0, 1.2, "aviation")
    k.box(cx, cy, g + 6, 95, 70, 12, "fac_white", 10)                                    # podium
    city.exclude.append(Point(cx, cy).buffer(60))
    return cx, cy, g, half


def tk_tall_tower(city):
    """Generic 634 m broadcast tower: triangular base morphing to a round lattice shaft, two observation decks."""
    k = city.kit
    cx, cy = city.ll(35.71006, 139.81070)
    g = float(city.ground(cx, cy))
    lv = list(range(0, 350, 25)) + [350, 375, 400, 425, 450, 475, 497]

    def rad(z):
        return lerp(34.0, 11.0, min(1, z / 350.0) ** 0.8) if z <= 350 else lerp(11.0, 7.5, (z - 350) / 147.0)
    for i in range(len(lv) - 1):
        za, zb = lv[i], lv[i + 1]
        ra, rb = rad(za), rad(zb)
        n = 3 if za < 60 else 12
        for j in range(n):
            a = 2 * math.pi * j / n
            k.strut((cx + ra * math.cos(a), cy + ra * math.sin(a), g + za), (cx + rb * math.cos(a), cy + rb * math.sin(a), g + zb),
                    1.1 if n == 3 else 0.5, "white_steel")
        ring(k, cx, cy, g + zb, rb, 12, 0.5, 0.6, "white_steel")
        if za < 60:   # big triangular legs at the base
            for j in range(3):
                a = 2 * math.pi * j / 3
                k.strut((cx + 34 * math.cos(a), cy + 34 * math.sin(a), g), (cx + rb * math.cos(a + 1.0), cy + rb * math.sin(a + 1.0), g + zb), 1.2, "white_steel")
    k.cyl_z(cx, cy, g, g + 497, 4.5, "white_steel")                                       # core
    k.cyl_z(cx, cy, g + 340, g + 355, 18.0, "fac_glass")                                  # deck 1
    k.cyl_z(cx, cy, g + 350.5, g + 351.5, 18.4, "deck_light")
    k.cyl_z(cx, cy, g + 440, g + 452, 13.5, "fac_glass")                                  # deck 2 (ring)
    k.cyl_z(cx, cy, g + 446, g + 447, 13.9, "deck_light")
    for i in range(6):
        za, zb = 497 + i * 137 / 6, 497 + (i + 1) * 137 / 6
        k.cyl_z(cx, cy, g + za, g + zb, lerp(3.0, 0.8, i / 6), "white_steel")
    k.box(cx, cy, g + 634.6, 1.2, 1.2, 1.2, "aviation")
    k.box(cx, cy, g + 350, 1.2, 40.0, 1.0, "aviation")
    city.exclude.append(Point(cx, cy).buffer(45))
    return cx, cy, g


def tk_crossing(city):
    """Five-way scramble crossing: zebra bands and big generic screens on the corner buildings."""
    k = city.kit
    cx, cy = city.ll(35.65951, 139.70056)
    g = float(city.ground(cx, cy))
    for ang in (15.0, 105.0, 60.0, 150.0):
        a = math.radians(ang)
        for side in (-1, 1) if ang in (15.0, 105.0) else (0,):
            ox, oy = (cx + math.cos(a + math.pi / 2) * 20 * side, cy + math.sin(a + math.pi / 2) * 20 * side) if side else (cx, cy)
            for i in range(-6, 7):
                px, py = ox + math.cos(a) * i * 1.8, oy + math.sin(a) * i * 1.8
                k.box(px, py, g + 0.26, 0.9, 7.0 if side else 5.0, 0.06, "zebra", ang)
    return cx, cy, g


TK_NEON = [(35.6938, 139.7034, 450.0), (35.6595, 139.7005, 450.0), (35.6905, 139.7005, 300.0), (35.7020, 139.7740, 300.0),
           (35.6717, 139.7650, 350.0), (35.6605, 139.7292, 300.0)]
TK_HUBS = [(35.6905, 139.6940, 600.0), (35.6580, 139.7016, 600.0), (35.6812, 139.7671, 700.0), (35.6717, 139.7650, 500.0),
           (35.6650, 139.7600, 500.0), (35.6605, 139.7292, 500.0), (35.6960, 139.7000, 450.0), (35.6290, 139.7400, 500.0)]


def tk_est(city):
    rng = city.rng
    hubs = [(*city.ll(la, lo), r) for la, lo, r in TK_HUBS]

    def est(r):
        x, y, a = r["cx"], r["cy"], r["area"]
        k = max(math.exp(-(math.hypot(x - hx, y - hy) / rr) ** 2) for hx, hy, rr in hubs)
        z = r.get("zone")
        if a > 1200 and k > 0.3:
            return 50 + 170 * k * rng.random() ** 0.7
        if z in ("commercial", "retail") or k > 0.2:
            return 12 + (25 + 30 * k) * rng.random()
        if a < 140:
            return 6.5 + 2.5 * rng.random()          # 2-storey houses
        if a < 500:
            return 9 + 12 * rng.random()
        return 15 + 20 * rng.random()
    return est


def tk_style(city):
    rng = city.rng

    def st(r):
        h = r["h"]
        if h > 80:
            return {"mat": ["fac_glass", "fac_glass2", "fac_concrete", "fac_panel"][int(rng.choice(4, p=[0.45, 0.2, 0.15, 0.2]))]}
        if h > 15:
            return {"mat": ["fac_white", "fac_panel", "fac_concrete", "fac_beige", "fac_glass"][int(rng.choice(5, p=[0.3, 0.25, 0.2, 0.15, 0.1]))]}
        return {"mat": ["fac_white", "fac_beige", "fac_panel"][int(rng.choice(3, p=[0.4, 0.35, 0.25]))],
                "roof": "roof_grey" if h < 10 and rng.random() < 0.55 else None}
    return st


def tk_details(city):
    k = city.kit
    rng = city.rng
    neon = [(*city.ll(la, lo), r) for la, lo, r in TK_NEON]
    cols = ["neon_pink", "neon_cyan", "neon_yellow", "neon_green", "neon_red", "neon_blue"]

    def det(r):
        h, top = r["h"], r["top"]
        if h > 120:
            for sx in (-1, 1):
                a = math.radians(r["ang"])
                k.box(r["cx"] + sx * r["L"] * 0.4 * math.cos(a), r["cy"] + sx * r["L"] * 0.4 * math.sin(a), top + 0.6, 1, 1, 1.2, "aviation")
        if h > 40 and rng.random() < 0.3:
            k.box(r["cx"], r["cy"], top + 2.5, min(12, r["L"] * 0.4), min(10, r["W"] * 0.4), 5.0, "fac_concrete", r["ang"])
        if 9 < h < 70 and r["area"] > 120:
            near = any(math.hypot(r["cx"] - nx, r["cy"] - ny) < rr for nx, ny, rr in neon)
            if near and rng.random() < 0.7:
                # vertical signs on the long face + a horizontal band
                a = math.radians(r["ang"])
                for j in range(1 + int(rng.random() * 3)):
                    side = 1 if rng.random() < 0.5 else -1
                    u = (rng.random() - 0.5) * r["L"] * 0.8
                    ox = r["cx"] + u * math.cos(a) - side * (r["W"] / 2 + 0.6) * math.sin(a)
                    oy = r["cy"] + u * math.sin(a) + side * (r["W"] / 2 + 0.6) * math.cos(a)
                    hh = min(h - 5, 4 + rng.random() * 14)
                    z0 = r["zg"] + 4 + rng.random() * max(0.5, h - hh - 6)
                    k.box(ox, oy, z0 + hh / 2, 0.5, 1.6, hh, cols[int(rng.random() * len(cols))], r["ang"])
                if rng.random() < 0.5:
                    side = 1 if rng.random() < 0.5 else -1
                    ox = r["cx"] - side * (r["W"] / 2 + 0.15) * math.sin(a)
                    oy = r["cy"] + side * (r["W"] / 2 + 0.15) * math.cos(a)
                    k.box(ox, oy, r["zg"] + 3.4, r["L"] * 0.8, 0.2, 0.9, cols[int(rng.random() * len(cols))], r["ang"])
    return det


def build_tokyo():
    t0 = time.time()
    c = City("Tokyo", 35.6840, 139.7490, 6000.0, os.path.join(RAW, "tokyo"), seed=1964)
    c.night = True
    c.load_features()
    c.drop_minor_service()
    c.build_terrain(os.path.join(RAW, "tokyo", "dem.npy"), dsm=True, land_min=1.0)
    c.ground_mask()
    c.flatten_roads()
    tx, ty, tg, thalf = tk_lattice_tower(c)
    sx_, sy_, sg_ = tk_tall_tower(c)
    xx, xy, xg = tk_crossing(c)
    c.load_buildings(level_h=3.3)
    c.build_buildings(tk_est(c), tk_style(c), budget=62000, details=tk_details(c), merge_area=700.0, merge_h=16.0,
                      merge_gap=1.5, merge_cell=200.0)
    c.build_transport(lamp="lamp", deck_lamp="lamp", elev_h=8.0, lamp_step=100.0, deck_step=50.0, parapets=False,
                      pier_every=3)
    c.build_piers()
    c.make_blocked()
    c.place_trees({"zelkova": ("island_tree_02", 1.7, 2.5, 1, 0.5, [600, 1200]),
                   "ginkgo": ("island_tree_01", 1.6, 2.3, 1, 0.3, [600, 1200]),
                   "pine": ("pine_sapling_small", 4.0, 6.0, 1, 0.2, [500, 1000])}, budget=10000,
                  street={"primary": 16.0, "trunk": 16.0})
    g = c.gate
    sp = c.ll(35.65520, 139.74680)           # Shiba park lawn, looking at the lattice tower
    yaw_s = math.degrees(math.atan2(ty - sp[1], tx - sp[0]))
    g(lerp(sp[0], tx, 0.5), lerp(sp[1], ty, 0.5), 0, yaw_s, 7.0, 7.0, agl=8.0)
    h0 = thalf(14)
    g(tx, ty + 0.0, tg + 14.0, yaw_s, 2 * h0 - 8, 14.0)                                   # under the tower legs
    g(tx, ty, tg + 120.0, 0.0, 8.0, 8.0, pitch=90.0)                                     # down the lattice core? (skipped if blocked)
    g(tx + thalf(200) + 10, ty, tg + 200.0, 90.0, 8.0, 8.0)
    g(tx, ty, tg + 340.0, 0.0, 8.0, 8.0, pitch=90.0)                                     # over the mast tip
    # elevated expressway: under three of the highest decks near the tower / Shiodome / Ginza
    for la, lo in ((35.6620, 139.7560), (35.6690, 139.7630), (35.6760, 139.7690)):
        px, py = c.ll(la, lo)
        decks = sorted([b for b in c.kit.boxes if b[7] == "deck" and math.hypot(b[0] - px, b[1] - py) < 350], key=lambda b: -b[2])
        if decks:
            b = decks[0]
            gz = float(max(c.ground(b[0], b[1]), 0))
            if b[2] - b[5] / 2 - gz > 7:
                g(b[0], b[1], gz + (b[2] - b[5] / 2 - gz) * 0.5, b[6], min(6.0, b[4] * 0.6), (b[2] - b[5] / 2 - gz) * 0.6)
    # scramble crossing low pass, then Shibuya and Shinjuku canyons
    g(xx, xy, 0, 105.0, 8.0, 6.0, agl=6.0)
    for la, lo, yaw in ((35.6620, 139.6990, -90.0), (35.6700, 139.7010, -80.0), (35.6890, 139.6960, -90.0), (35.6925, 139.6965, -90.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 7.0, 7.0, agl=30.0)
    shin = c.ll(35.6905, 139.6940)
    near = sorted([r for r in c.buildings if math.hypot(r["cx"] - shin[0], r["cy"] - shin[1]) < 600 and r["h"] > 150], key=lambda r: -r["h"])[:2]
    if len(near) == 2:
        a, b = near
        g((a["cx"] + b["cx"]) / 2, (a["cy"] + b["cy"]) / 2, min(a["top"], b["top"]) * 0.7,
          math.degrees(math.atan2(b["cy"] - a["cy"], b["cx"] - a["cx"])) + 90.0, 9.0, 9.0)
    # the tall tower: around the first deck and down through the base legs
    for ang in (0.0, 120.0, 240.0):
        a = math.radians(ang)
        g(sx_ + 34 * math.cos(a), sy_ + 34 * math.sin(a), sg_ + 330.0, ang + 90.0, 8.0, 8.0)
    g(sx_, sy_ - 22.0, sg_ + 25.0, 90.0, 10.0, 12.0)
    for (x, y, z, yaw) in pick_waterway(c, ["Sumida", "隅田川"], 3, agl=4.0, frac=(0.2, 0.5, 0.8)):
        g(x, y, z, yaw, 8.0, 6.0)
    # Ginza main street, the station plaza, the palace moat and the river by the old temple district
    for la, lo, yaw, agl in ((35.6705, 139.7635, -45.0, 14.0), (35.6745, 139.7672, -45.0, 14.0),
                             (35.6812, 139.7655, 180.0, 10.0), (35.6838, 139.7590, 90.0, 5.0),
                             (35.7080, 139.7985, 90.0, 5.0), (35.7020, 139.7960, 90.0, 5.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 8.0, 7.0, agl=agl)
    c.check_gates()
    c.box_opts = default_box_opts()
    fuji = backdrop(c, "fuji_dem.npy", (35.3606, 138.7274), 38.0, "bd_fuji", 16000.0)
    c.views = [((sp[0] - 60, sp[1] + 80, 30), (tx, ty, 160), "the lattice tower from the park"),
               ((xx + 200, xy + 150, 60), (xx, xy, 20), "scramble crossing and neon"),
               ((shin[0] + 900, shin[1] + 500, 250), (shin[0], shin[1], 120), "Shinjuku towers"),
               ((sx_ - 700, sy_ + 600, 200), (sx_, sy_, 320), "the tall tower")]
    t, layout = c.save(DATA, (sp[0], sp[1], float(c.ground(*sp)), yaw_s), extra={"backdrops": [fuji], "water_size_m": 2 * c.half + 3000})
    print(f"  Tokyo done in {time.time() - t0:.0f}s")
    return c, t, layout


# ============================================================================ SEATTLE

def sea_needle(city):
    k = city.kit
    cx, cy = city.ll(47.62050, -122.34930)
    g = float(city.ground(cx, cy))
    waist, saucer = 113.0, 158.0
    for j in range(3):
        a = 2 * math.pi * j / 3 + 0.3
        for off in (-0.08, 0.08):
            b0 = (cx + 19.0 * math.cos(a + off), cy + 19.0 * math.sin(a + off), g)
            b1 = (cx + 5.0 * math.cos(a + off * 2), cy + 5.0 * math.sin(a + off * 2), g + waist)
            b2 = (cx + 13.5 * math.cos(a + off * 1.5), cy + 13.5 * math.sin(a + off * 1.5), g + saucer - 2)
            k.strut(b0, b1, 0.75, "white_steel")
            k.strut(b1, b2, 0.6, "white_steel")
        # cross ties
        for z in (30.0, 60.0, 90.0):
            f = z / waist
            r = lerp(19.0, 5.0, f)
            pa = (cx + r * math.cos(a - 0.08), cy + r * math.sin(a - 0.08), g + z)
            pb = (cx + r * math.cos(a + 0.08), cy + r * math.sin(a + 0.08), g + z + 6)
            k.strut(pa, pb, 0.3, "white_steel")
    ring(k, cx, cy, g + waist, 6.5, 12, 0.8, 1.2, "white_steel")
    k.cyl_z(cx, cy, g, g + saucer, 2.8, "white_steel")                    # core / elevators
    k.cyl_z(cx, cy, g + saucer - 2.0, g + saucer + 0.5, 14.5, "white_steel")
    k.cyl_z(cx, cy, g + saucer + 0.5, g + saucer + 6.0, 21.0, "fac_glass")     # rotating floor ring
    k.cyl_z(cx, cy, g + saucer + 6.0, g + saucer + 7.0, 20.0, "deck_light")
    k.cyl_z(cx, cy, g + saucer + 7.0, g + saucer + 11.0, 16.0, "white_steel")
    k.cyl_z(cx, cy, g + saucer + 11.0, g + saucer + 14.0, 9.0, "gold")
    k.cyl_z(cx, cy, g + saucer + 14.0, g + 184.0 + 0.0, 0.7, "white_steel")
    k.box(cx, cy, g + 184.6, 1.0, 1.0, 1.2, "aviation")
    city.exclude.append(Point(cx, cy).buffer(30))
    return cx, cy, g, waist, saucer


def sea_ferry(city, la, lo, yaw):
    k = city.kit
    x, y = city.ll(la, lo)
    W = frame(x, y, yaw)
    k.box(x, y, 1.5, 140.0, 27.0, 6.0, "hull", yaw)
    k.box(x, y, 0.2, 141.0, 27.4, 1.2, "hull_green", yaw)
    k.box(x, y, 6.0, 120.0, 25.0, 3.0, "hull", yaw)
    k.box(x, y, 8.8, 104.0, 23.0, 2.6, "hull", yaw)
    k.box(x, y, 7.3, 121.0, 25.4, 0.6, "ferry_light", yaw)
    for u in (-48.0, 48.0):
        xw, yw = W(u, 0)
        k.box(xw, yw, 11.4, 8.0, 18.0, 2.6, "fac_glass", yaw)
    xs, ys = W(0, 0)
    k.box(xs, ys, 12.5, 6.0, 4.0, 5.0, "hull", yaw)


SEA_CBD = (47.6080, -122.3350)
SEA_MID = [(47.6250, -122.3380, 500.0), (47.6150, -122.3420, 500.0), (47.6020, -122.3300, 400.0), (47.6190, -122.3200, 500.0)]


def sea_est(city):
    rng = city.rng
    cbd = city.ll(*SEA_CBD)
    mids = [(*city.ll(la, lo), r) for la, lo, r in SEA_MID]

    def est(r):
        x, y, a = r["cx"], r["cy"], r["area"]
        k = math.exp(-(math.hypot(x - cbd[0], y - cbd[1]) / 750.0) ** 2)
        m = max(math.exp(-(math.hypot(x - mx, y - my) / rr) ** 2) for mx, my, rr in mids)
        z = r.get("zone")
        if a > 900 and k > 0.25:
            return 50 + 170 * k * rng.random() ** 0.7
        if a > 600 and m > 0.3:
            return 18 + 35 * rng.random()
        if z == "industrial":
            return 8 + 7 * rng.random()
        if a < 260:
            return 6.5 + 2.5 * rng.random()          # houses
        return 11 + 14 * rng.random()
    return est


def sea_style(city):
    rng = city.rng

    def st(r):
        h = r["h"]
        if h > 70:
            return {"mat": ["fac_glass", "fac_glass2", "fac_concrete"][int(rng.choice(3, p=[0.5, 0.3, 0.2]))]}
        if h > 14:
            return {"mat": ["fac_brick", "fac_concrete", "fac_panel", "fac_glass", "fac_beige"][int(rng.choice(5, p=[0.25, 0.25, 0.2, 0.15, 0.15]))]}
        return {"mat": ["fac_white", "fac_beige", "fac_panel", "fac_brick"][int(rng.choice(4, p=[0.35, 0.3, 0.2, 0.15]))],
                "roof": "roof_grey" if h < 10 and rng.random() < 0.8 else None}
    return st


def sea_details(city):
    k = city.kit

    def det(r):
        if r["h"] > 140:
            k.box(r["cx"], r["cy"], r["top"] + 0.6, 1.0, 1.0, 1.2, "aviation")
    return det


def build_seattle():
    """Seattle lives in seattle.py (lidar heights, 1 m DEM, detailed landmarks); the older 10 km version is below."""
    import seattle
    return seattle.build()


def build_seattle_v1():
    t0 = time.time()
    c = City("Seattle", 47.6150, -122.3450, 5000.0, os.path.join(RAW, "seattle"), seed=1962)
    c.terrain_rough = True
    c.load_features()
    c.build_terrain(os.path.join(RAW, "seattle", "dem.npy"), dsm=False, land_min=0.8)
    c.ground_mask(residential_grass=0.55)
    nx_, ny_, ng, waist, saucer = sea_needle(c)
    c.load_buildings(level_h=3.3)
    c.build_buildings(sea_est(c), sea_style(c), budget=90000, details=sea_details(c), merge_area=120.0, merge_h=8.0)
    c.build_transport(elev_h=7.5)
    c.build_piers()
    sea_ferry(c, 47.60240, -122.34000, 180.0)
    sea_ferry(c, 47.60500, -122.37600, 200.0)
    c.make_blocked()
    c.place_trees({"fir": ("fir_sapling", 5.0, 8.0, 1, 0.45, [600, 1300]),
                   "pine": ("pine_sapling_small", 5.0, 7.5, 1, 0.25, [600, 1300]),
                   "maple": ("island_tree_02", 1.6, 2.4, 1, 0.3, [600, 1300])}, budget=11000,
                  street={"primary": 18.0, "secondary": 22.0, "tertiary": 26.0})
    g = c.gate
    sp = c.ll(47.62200, -122.35300)
    yaw_s = math.degrees(math.atan2(ny_ - sp[1], nx_ - sp[0]))
    g(lerp(sp[0], nx_, 0.45), lerp(sp[1], ny_, 0.45), 0, yaw_s, 7.0, 7.0, agl=6.0)
    for j in range(3):                                   # between the legs
        a = 2 * math.pi * j / 3 + 0.3 + math.pi / 3
        g(nx_ + 10 * math.cos(a), ny_ + 10 * math.sin(a), ng + 18.0, math.degrees(a) + 90.0, 6.0, 6.0)
    g(nx_ + 28, ny_, ng + saucer - 12.0, 90.0, 8.0, 8.0)                       # under the saucer
    g(nx_, ny_, ng + 200.0, 0.0, 8.0, 8.0, pitch=90.0)
    # downtown canyon (4th / 5th Ave) toward the waterfront
    for la, lo in ((47.6130, -122.3400), (47.6095, -122.3365), (47.6060, -122.3330), (47.6030, -122.3300)):
        x, y = c.ll(la, lo)
        g(x, y, 0, 45.0, 7.0, 7.0, agl=26.0)
    # waterfront piers and the ferries
    for la, lo, yaw in ((47.6060, -122.3440, 135.0), (47.6020, -122.3420, 120.0), (47.6000, -122.3445, 180.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 7.0, 6.0, agl=6.0)
    # Lake Union skim and the freeway viaduct
    lu = c.ll(47.6380, -122.3340)
    g(lu[0], lu[1], 0, -90.0, 8.0, 6.0, agl=4.0)
    lu2 = c.ll(47.6290, -122.3370)
    g(lu2[0], lu2[1], 0, -90.0, 8.0, 6.0, agl=4.0)
    i5 = c.ll(47.6200, -122.3290)
    decks = sorted([b for b in c.kit.boxes if b[7] == "deck" and math.hypot(b[0] - i5[0], b[1] - i5[1]) < 900], key=lambda b: -(b[2] - float(c.ground(b[0], b[1]))))
    for b in decks[:1]:
        gz = float(max(c.ground(b[0], b[1]), 0))
        g(b[0], b[1], gz + (b[2] - b[5] / 2 - gz) * 0.5, b[6], min(6.0, b[4] * 0.6), min(8.0, (b[2] - b[5] / 2 - gz) * 0.6))
    tall = sorted(c.buildings, key=lambda r: -r["top"])[:2]
    for r in tall:
        aa = math.radians(r["ang"] + 90)
        off = r["W"] / 2 + 12
        g(r["cx"] + off * math.cos(aa), r["cy"] + off * math.sin(aa), r["top"] - 25, r["ang"], 9.0, 9.0)
    # market hill, the hilltop viewpoint, the ship canal and the old gasworks shore
    for la, lo, yaw, agl in ((47.6097, -122.3422, 135.0, 14.0), (47.6295, -122.3600, 90.0, 12.0),
                             (47.6478, -122.3497, 0.0, 5.0), (47.6462, -122.3344, 0.0, 6.0),
                             (47.6340, -122.3420, -90.0, 5.0)):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, 8.0, 7.0, agl=agl)
    c.check_gates()
    c.box_opts = default_box_opts()
    rainier = backdrop(c, "rainier_dem.npy", (46.85290, -121.76040), 34.0, "bd_rainier", 14000.0)
    c.views = [((sp[0] - 120, sp[1] + 90, float(c.ground(sp[0] - 120, sp[1] + 90)) + 25), (nx_, ny_, ng + 120),
                "the needle from the lawn"),
               ((nx_ - 1500, ny_ + 2200, 140), (nx_ + 1500, ny_ + 3600, 100), "downtown and the waterfront"),
               ((lu[0] + 300, lu[1] - 900, 120), (lu[0], lu[1] + 400, 10), "Lake Union"),
               ((nx_ - 2600, ny_ + 3900, 60), (nx_ + 1000, ny_ + 2600, 60), "Elliott Bay ferries")]
    t, layout = c.save(DATA, (sp[0], sp[1], float(c.ground(*sp)), yaw_s), extra={"backdrops": [rainier]})
    print(f"  Seattle done in {time.time() - t0:.0f}s")
    return c, t, layout


def build_cornell():
    """Cornell lives in cornell.py."""
    import cornell
    return cornell.build()
