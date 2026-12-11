"""NewYork, rebuilt from the best open data (all usable in a released game):

- terrain: USGS 3DEP 1 m lidar DEM (public domain), 2049 grid (4.9 m)
- streets: the full OpenStreetMap street grid (ODbL; residential / unclassified / service included, the old build
  stopped at tertiary and lost most of Manhattan's cross streets), each street at its real curb-to-curb width measured
  from the NYC Planimetric Database roadbed polygons (NYC Open Data, no restrictions on use)
- buildings: OSM footprints / building parts, roof heights from the NYC Building Footprints dataset (NYC Open Data,
  current) and setbacks from the USGS 3DEP lidar point cloud NY_NewYorkCity (public domain); where the lidar
  predates a building the footprint dataset height wins
- landmarks procedural from real dimensions (no permissively licensed model can be bundled): One World Trade Center,
  Empire State and Chrysler crowns and masts, the Washington Square Arch, Times Square light panels (no text or
  brands), the Brooklyn, Manhattan and Williamsburg bridges, the High Line, the harbour statue
"""
import gzip
import json
import math
import os
import re
import time

import numpy as np
import shapely
from scipy import ndimage
from shapely.geometry import Point, shape

import osmcity as oc
import osmcities as ocs
import seattle as sea
from osmcity import City, mrr, resample_line

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "data"))
RAW = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")

CENTER = (40.7300, -73.9950)
HALF = 5000.0
GRID = 2049                       # 4.9 m terrain cells
FT = 0.3048

ONE_WTC = (40.712742, -74.013382)      # 417 m roof, 541.3 m tip, 61 m square base
ESB = (40.748440, -73.985664)          # 381 m roof, 443 m tip
CHRYSLER = (40.751621, -73.975502)     # 282 m crown base region, 318.9 m spire
WSQ_ARCH = (40.731150, -73.997100)     # 23.5 m marble arch at the foot of Fifth Avenue
TSQ = (40.758000, -73.985500)          # Times Square bowtie
BATTERY = (40.7020, -74.0165)
GRID_YAW = -61.0                       # Manhattan avenues run 29 deg east of north: yaw along an avenue (bearing - 90)

CREDITS = [
    "Map data (c) OpenStreetMap contributors, ODbL 1.0 (openstreetmap.org/copyright)",
    "Building heights, street widths: NYC Open Data (Building Footprints, NYC Planimetric Database), City of New York / OTI",
    "Elevation and building setbacks: USGS 3D Elevation Program (3DEP) 1 m DEM and lidar point cloud NY_NewYorkCity, "
    "public domain",
]

# Optional CC-BY models the player downloads himself (Sketchfab needs a login); see Tools/landmark_models/README.md
MODELS = [
    {"id": "one_wtc", "file": "one_world_trade_center.glb", "height_m": 541.3, "at": ONE_WTC, "replace_r": 45.0,
     "yaw": 0.0, "license": "CC-BY 4.0",
     "source": "https://sketchfab.com/3d-models/one-world-trade-center-44e60b2d0d764fdab74d33703847d38e",
     "attribution": "\"One World Trade Center\" by NanoRay on Sketchfab, CC-BY 4.0"},
    {"id": "empire_state", "file": "empire_state_building.glb", "height_m": 443.2, "at": ESB, "replace_r": 50.0,
     "yaw": 0.0, "license": "CC-BY 4.0",
     "source": "https://sketchfab.com/3d-models/empire-state-building-2174e71baa1d43e896461ed149dad54a",
     "attribution": "\"Empire State Building\" by NanoRay on Sketchfab, CC-BY 4.0"},
    {"id": "chrysler", "file": "chrysler_building.glb", "height_m": 318.9, "at": CHRYSLER, "replace_r": 40.0,
     "yaw": 0.0, "license": "CC-BY 4.0",
     "source": "https://sketchfab.com/3d-models/chrysler-building-26be9287b12d4234af009e4162135897",
     "attribution": "\"Chrysler Building\" by NanoRay on Sketchfab, CC-BY 4.0"},
]


def lerp(a, b, t):
    return a + (b - a) * t


# ============================================================================= NYC Open Data

def load_geo(c, path):
    """GeoJSON features (lon/lat) -> [(local polygon, properties)]."""
    if not os.path.exists(path):
        print(f"  (no {os.path.basename(path)})")
        return []
    with gzip.open(path, "rt") as fh:
        d = json.load(fh)
    kx, lat0, lon0 = c.proj.kx, c.proj.lat0, c.proj.lon0

    def tf(a):
        return np.column_stack([(a[:, 0] - lon0) * kx, -(a[:, 1] - lat0) * oc.K_LAT])
    out = []
    for f in d["features"]:
        g = f.get("geometry")
        if not g:
            continue
        try:
            geom = shapely.transform(shape(g), tf)
            if not geom.is_valid:
                geom = geom.buffer(0)
        except Exception:
            continue
        if geom.is_empty:
            continue
        out.append((geom, f.get("properties") or {}))
    return out


def footprint_ref(c, raw):
    """BIN footprints with roof heights: returns ref(rec) -> roof height (m above ground) or None."""
    fps = load_geo(c, os.path.join(raw, "nyc_footprints.json.gz"))
    polys, hs = [], []
    for g, p in fps:
        try:
            h = float(p.get("height_roof") or 0) * FT
        except ValueError:
            continue
        if h < 2.0 or p.get("last_status_type") in ("Demolition",):
            continue
        polys.append(g)
        hs.append(h)
    if not polys:
        return None, 0
    tree = shapely.STRtree(polys)
    hs = np.array(hs)
    cache = {}

    def ref(r):
        k = id(r["poly"])
        if k in cache:
            return cache[k]
        p = r["poly"]
        idx = tree.query(p, predicate="intersects")
        best, ba = None, 0.0
        for i in idx:
            a = polys[i].intersection(p).area
            if a > ba:
                best, ba = i, a
        v = float(hs[best]) if best is not None and ba > 0.5 * min(p.area, polys[best].area) else None
        cache[k] = v
        return v
    print(f"  NewYork: {len(polys)} NYC building footprints with roof heights", flush=True)
    return ref, len(polys)


def apply_footprint_heights(c, ref):
    n = 0
    for r in c.recs:
        if r["part"] or r["min_h"] > 0.5:
            continue
        h = ref(r)
        if h is not None:
            r["h"] = h
            r["nyc_h"] = True
            n += 1
    c.stats["nyc_heights"] = n
    print(f"  NewYork: NYC footprint roof heights on {n} OSM buildings", flush=True)


def roadbed_widths(c, raw, res=1.0):
    """Curb-to-curb widths from the planimetric roadbed: 2 x distance-to-edge along each OSM centreline."""
    rb = load_geo(c, os.path.join(raw, "nyc_roadbed.json.gz"))
    if not rb:
        return 0
    from rasterio import features
    from rasterio.transform import from_origin
    n = int(math.ceil(2 * c.half / res))
    tr = from_origin(-c.half, -c.half, res, -res)   # rows run +y (south)
    mask = features.rasterize(((g, 1) for g, _ in rb), out_shape=(n, n), transform=tr, dtype=np.uint8)
    edt = ndimage.distance_transform_edt(mask).astype(np.float32) * res
    del mask
    c.roadbed_area = float(sum(g.area for g, _ in rb))
    n_set = 0
    for cc, t in c.f["roads"]:
        if t.get("bridge") not in (None, "no") or t.get("tunnel") not in (None, "no"):
            continue
        pts, _ = resample_line(cc, 4.0)
        j = ((pts[:, 0] + c.half) / res).astype(int)
        i = ((pts[:, 1] + c.half) / res).astype(int)
        ok = (i >= 0) & (j >= 0) & (i < n) & (j < n)
        if ok.sum() < 2:
            continue
        d = edt[i[ok], j[ok]]
        inside = d > 0.6
        if inside.mean() < 0.6:
            continue
        w = float(2.0 * np.percentile(d[inside], 60))
        t["width"] = str(round(min(max(w, 4.5), 34.0), 1))
        t["_rb"] = True
        n_set += 1
    del edt
    c.stats["roadbed_widths"] = n_set
    print(f"  NewYork: {len(rb)} roadbed polygons, {c.roadbed_area / 1e6:.1f} km2; real widths on {n_set} streets",
          flush=True)
    return n_set


def drop_minor_service(c):
    keep = []
    for cc, t in c.f["roads"]:
        if t.get("highway") == "service" and (t.get("service") in ("parking_aisle", "driveway", "drive-through",
                                                                    "emergency_access") or t.get("access") == "private"):
            continue
        keep.append((cc, t))
    n = len(c.f["roads"]) - len(keep)
    c.f["roads"] = keep
    cls = {}
    for _, t in keep:
        cls[t["highway"]] = cls.get(t["highway"], 0) + 1
    print(f"  NewYork: {len(keep)} street ways ({n} driveways / parking aisles dropped): "
          + ", ".join(f"{k} {v}" for k, v in sorted(cls.items(), key=lambda kv: -kv[1])[:8]), flush=True)


# ============================================================================= landmarks

def remove_recs_near(c, ll, rad):
    x, y = c.ll(*ll)
    p = Point(x, y).buffer(rad)
    best = None
    keep = []
    for r in c.recs:
        if r["poly"].intersects(p) and r["poly"].centroid.distance(Point(x, y)) < rad:
            if best is None or r["area"] > best["area"]:
                best = r
            continue
        keep.append(r)
    c.recs = keep
    c.exclude.append(p)
    return best


def one_wtc(c, ref_rec):
    """One World Trade Center: 61 m square podium, the tapering chamfered shaft (the square turns into a 45-degree
    square of the same footprint), parapet at 417 m and the spire to 541.3 m."""
    k = c.kit
    x, y = c.ll(*ONE_WTC)
    if ref_rec is not None:
        _, _, _, _, ang = mrr(ref_rec["poly"])
    else:
        ang = -29.0
    g = float(c.ground(x, y))
    k.box(x, y, g + 28.0, 61.0, 61.0, 58.0, "fac_glass2", ang)             # podium (glass fins over concrete)
    z0, z1, n = g + 56.0, g + 405.0, 22
    for i in range(n):
        f = (i + 0.5) / n
        za, zb = lerp(z0, z1, i / n), lerp(z0, z1, (i + 1) / n)
        sa = 61.0 - 30.5 * f                      # the base square shrinks...
        sb = 43.1                                 # ...inside the 45-degree square through its edge midpoints
        k.box(x, y, (za + zb) / 2, sa, sa, zb - za + 0.2, "fac_glass", ang)
        k.box(x, y, (za + zb) / 2, sb * (0.72 + 0.28 * f), sb * (0.72 + 0.28 * f), zb - za + 0.2, "fac_glass", ang + 45.0)
    k.box(x, y, g + 411.0, 30.5, 30.5, 12.0, "white_steel", ang)           # parapet ring
    k.box(x, y, g + 419.0, 14.0, 14.0, 4.0, "white_steel", ang)
    k.cyl_z(x, y, g + 421.0, g + 470.0, 1.8, "white_steel")
    k.cyl_z(x, y, g + 470.0, g + 539.0, 0.9, "white_steel")
    for z in (g + 440.0, g + 460.0):
        k.cyl_z(x, y, z, z + 2.0, 3.2, "white_steel")
    k.box(x, y, g + 540.5, 1.2, 1.2, 1.6, "aviation")
    c.focus["onewtc"] = (x, y, g, g + 541.3, ang)


def esb_mast(c):
    """Empire State Building: the observatory drum, mooring mast and antenna above the lidar/OSM setbacks."""
    k = c.kit
    r = sea.nearest_tall(c, ESB, 60.0, min_h=250.0)
    if r is None:
        print("  !! ESB not found")
        return
    x, y = c.ll(*ESB)
    g = r["zg"]
    roof = max(r["top"], g + 373.0)
    k.box(x, y, roof - 4.0 + 6.0, 14.0, 14.0, 12.0, "fac_stone", r["ang"])       # 86th-102nd floor drum
    k.cyl_z(x, y, roof + 2.0, g + 395.0, 6.0, "fac_stone")
    k.cyl_z(x, y, g + 395.0, g + 404.0, 3.6, "white_steel")                      # mast / 102nd floor
    k.cyl_z(x, y, g + 404.0, g + 425.0, 1.4, "white_steel")
    k.cyl_z(x, y, g + 425.0, g + 442.0, 0.5, "white_steel")
    k.box(x, y, g + 442.5, 0.9, 0.9, 1.0, "aviation")
    c.focus["esb"] = (x, y, g, g + 443.0, r["ang"])


def chrysler_crown(c):
    """Chrysler Building: seven terraced stainless arches (approximated as shrinking rings) and the needle to 318.9 m."""
    k = c.kit
    r = sea.nearest_tall(c, CHRYSLER, 45.0, min_h=150.0)
    if r is None:
        print("  !! Chrysler not found")
        return
    x, y = c.ll(*CHRYSLER)
    g, a = r["zg"], r["ang"]
    base = min(r["top"], g + 252.0)
    s0 = min(r["W"], r["L"], 30.0) * 0.8
    z = base
    for i in range(7):
        s = s0 * (1.0 - i / 8.5)
        h = 4.6
        k.box(x, y, z + h / 2, s, s, h, "white_steel", a)
        for sg in (-1, 1):                                    # sunburst windows: dark notches in each ring
            k.box(x, y, z + h * 0.55, s + 0.3, s * 0.18, h * 0.5, "win_warm", a + (0 if sg > 0 else 90))
        z += h
    k.cyl_z(x, y, z, g + 300.0, s0 * 0.12, "white_steel")
    k.cyl_z(x, y, g + 300.0, g + 318.9, 0.35, "white_steel")
    c.focus["chrysler"] = (x, y, g, g + 318.9, a)


def wsq_arch(c):
    """Washington Square Arch: 23.5 m marble arch, 9.1 m opening, facing up Fifth Avenue."""
    k = c.kit
    x, y = c.ll(*WSQ_ARCH)
    g = float(c.ground(x, y))
    yaw = GRID_YAW                     # flight direction through the arch (along Fifth Avenue)
    a = math.radians(yaw)
    ux, uy = -math.sin(a), math.cos(a)     # across the opening
    for sg in (-1, 1):
        px, py = x + ux * sg * 7.6, y + uy * sg * 7.6
        k.box(px, py, g + 9.0, 4.0, 6.1, 18.0, "stone_white", yaw)
    k.box(x, y, g + 20.75, 4.4, 21.4, 5.5, "stone_white", yaw)            # attic
    k.box(x, y, g + 18.0, 4.0, 9.4, 1.6, "stone_white", yaw)              # arch crown
    c.exclude.append(Point(x, y).buffer(16))
    c.focus["arch"] = (x, y, g, yaw)


def tsq_panels(c, rad=150.0, max_panels=90):
    """Times Square: big light panels on the faces that look onto the square. Plain colours, no text or brands."""
    k = c.kit
    x0, y0 = c.ll(*TSQ)
    cols = ("neon_pink", "neon_cyan", "neon_yellow", "neon_blue", "neon_red", "neon_green", "win_cool", "win_warm")
    rng = np.random.default_rng(1904)
    n = 0
    cand = sorted((r for r in c.buildings if math.hypot(r["cx"] - x0, r["cy"] - y0) < rad and r["top"] - r["zg"] > 14),
                  key=lambda r: math.hypot(r["cx"] - x0, r["cy"] - y0))
    for r in cand:
        a = math.radians(r["ang"])
        for (nx, ny, along, across) in ((math.cos(a), math.sin(a), r["W"], r["L"]),
                                        (-math.cos(a), -math.sin(a), r["W"], r["L"]),
                                        (-math.sin(a), math.cos(a), r["L"], r["W"]),
                                        (math.sin(a), -math.cos(a), r["L"], r["W"])):
            vx, vy = x0 - r["cx"], y0 - r["cy"]
            d = math.hypot(vx, vy) or 1.0
            if (nx * vx + ny * vy) / d < 0.55:
                continue
            fx, fy = r["cx"] + nx * (across / 2 + 0.4), r["cy"] + ny * (across / 2 + 0.4)
            hmax = min(r["top"] - r["zg"] - 2.0, 60.0)
            z = r["zg"] + 7.0
            while z + 6 < r["zg"] + hmax and n < max_panels:
                ph = float(rng.uniform(6, 16))
                pw = float(min(along * rng.uniform(0.5, 0.9), 30.0))
                k.box(fx, fy, z + ph / 2, 0.5, pw, ph, cols[int(rng.integers(len(cols)))],
                      math.degrees(math.atan2(ny, nx)))
                z += ph + float(rng.uniform(1.0, 6.0))
                n += 1
    c.stats["tsq_panels"] = n
    c.focus["tsq"] = (x0, y0)
    print(f"  NewYork: {n} Times Square light panels", flush=True)


# ============================================================================= gates

def street_gate(c, ll, agl, name=None, h=6.0, reverse=False, max_w=10.0, xy=None):
    """A gate snapped onto the nearest (named) street centreline, facing along the street, sized to its real width."""
    x, y = xy if xy is not None else c.ll(*ll)
    best = None
    for cc, t in c.f["roads"]:
        if name and not re.search(name, t.get("name", "")):
            continue
        if t.get("bridge") not in (None, "no") or t.get("tunnel") not in (None, "no") or len(cc) < 2:
            continue
        d = np.hypot(cc[:, 0] - x, cc[:, 1] - y)
        i = int(np.argmin(d))
        if best is None or d[i] < best[0]:
            best = (float(d[i]), cc, i, t)
    if best is None or best[0] > 80.0:
        print(f"  !! no street {name} near {ll}")
        return None
    _, cc, i, t = best
    i0, i1 = (i, i + 1) if i + 1 < len(cc) else (i - 1, i)
    p0, p1 = cc[i0], cc[i1]
    d = p1 - p0
    L2 = float(d @ d) or 1.0
    u = float(np.clip(((np.array([x, y]) - p0) @ d) / L2, 0.0, 1.0))
    px, py = p0 + u * d
    yaw = math.degrees(math.atan2(d[1], d[0])) + (180.0 if reverse else 0.0)
    w = oc.parse_len(t.get("width")) or oc.ROAD_W.get(t.get("highway"), 8.0)
    gw = float(min(max(w * 0.6, 5.0), max_w))
    c.gate(float(px), float(py), 0, yaw, gw, h, agl=agl)
    return float(px), float(py), yaw

def nyc_gates(c, sx, sy, sg, stop, bb, mb, wb, hl):
    g = c.gate
    bat = c.ll(*BATTERY)
    yaw_l = math.degrees(math.atan2(sy - bat[1], sx - bat[0]))
    for f_ in (0.25, 0.5, 0.75):
        g(lerp(bat[0], sx, f_), lerp(bat[1], sy, f_), 0, yaw_l, 6.0, 6.0, agl=4.0)               # skim the harbour
    for ang in (200.0, 290.0, 20.0):                                                             # loop the statue
        a = math.radians(ang)
        g(sx + 44 * math.cos(a), sy + 44 * math.sin(a), sg + 22, ang + 90.0, 6.0, 6.0)
    g(sx + 14.0, sy - 2.0, stop + 4.0, 90.0, 7.0, 7.0, pitch=90.0)                                  # past the torch
    if "onewtc" in c.focus:                                                                       # One WTC spire
        x, y, gz, tip, ang = c.focus["onewtc"]
        a = math.radians(ang)
        g(x + 40 * math.cos(a), y + 40 * math.sin(a), gz + 380.0, ang + 90.0, 12.0, 12.0)
        g(x, y, gz + 436.0, 0.0, 9.0, 9.0, pitch=90.0)                                             # dive round the spire
    street_gate(c, (40.70700, -74.01000), 16.0, name=r"^Wall Street", reverse=True)              # Wall St canyon
    street_gate(c, (40.70640, -74.00860), 16.0, name=r"^Wall Street", reverse=True)
    street_gate(c, (40.70910, -74.01040), 22.0, name=r"^Broadway")                              # up Broadway
    if bb:
        W, yb = bb["W"], bb["yaw"]
        for tu in (bb["t2"], bb["t1"]):
            x, y = W(tu, 7.0)
            g(x, y, bb["deck"](tu) + 14.0, yb + 180.0, 6.0, 8.0)
        x, y = W(0.0, 0.0)
        g(x, y, 18.0, yb + 90.0, 10.0, 10.0)
    if mb:
        W, ym = mb["W"], mb["yaw"]
        x, y = W(0.0, 0.0)
        g(x, y, mb["deck"](0.0) - 4.25, ym + 180.0, 12.0, 5.0)
        x, y = W(mb["t1"], 0.0)
        g(x, y, mb["deck"](mb["t1"]) + 24.0, ym + 180.0, 10.0, 10.0)
    if wb:
        W, yw = wb["W"], wb["yaw"]
        x, y = W(0.0, 0.0)
        g(x, y, wb["deck"](0.0) - 14.0, yw + 90.0, 12.0, 10.0)                                     # under the span
    if "arch" in c.focus:                                                                         # Washington Sq Arch
        x, y, gz, yaw = c.focus["arch"]
        g(x, y, gz + 8.5, yaw, 7.0, 7.0)
        for d in (260.0, 640.0):                                                                  # up Fifth Avenue
            a = math.radians(yaw)
            street_gate(c, None, 14.0, name=r"^(Fifth|5th) Avenue", xy=(x + d * math.cos(a), y + d * math.sin(a)))
    if hl is not None and len(hl) > 10:
        for f_ in (0.2, 0.5, 0.8):
            i = int(f_ * (len(hl) - 2))
            p0, p1 = hl[i], hl[i + 1]
            gz = float(c.ground(p0[0], p0[1]))
            g(p0[0], p0[1], gz + 12.0, math.degrees(math.atan2(p1[1] - p0[1], p1[0] - p0[0])), 6.0, 5.0)
    for (la, lo) in ((40.7484, -73.9845), (40.7545, -73.9803)):                                   # Fifth Ave canyon
        street_gate(c, (la, lo), 22.0, name=r"^(Fifth|5th) Avenue")
    if "tsq" in c.focus:
        street_gate(c, TSQ, 18.0, name=r"^(Broadway|Seventh Avenue|7th Avenue)", h=8.0)
    if "esb" in c.focus:
        x, y, gz, tip, ang = c.focus["esb"]
        a = math.radians(ang)
        g(x + 75 * math.cos(a), y + 75 * math.sin(a), gz + 330.0, ang + 90.0, 12.0, 12.0)
    if "chrysler" in c.focus:
        x, y, gz, tip, ang = c.focus["chrysler"]
        a = math.radians(ang + 90)
        g(x + 60 * math.cos(a), y + 60 * math.sin(a), gz + 300.0, ang, 12.0, 12.0)
    c.check_gates()
    return (bat[0], bat[1], float(c.ground(*bat)), yaw_l)


# ============================================================================= build

def street_pt(c, ll, name):
    x, y = c.ll(*ll)
    best = None
    for cc, t in c.f["roads"]:
        if not re.search(name, t.get("name", "")) or t.get("bridge") not in (None, "no"):
            continue
        d = np.hypot(cc[:, 0] - x, cc[:, 1] - y)
        i = int(np.argmin(d))
        if best is None or d[i] < best[0]:
            best = (float(d[i]), cc, i)
    _, cc, i = best
    j = i + 1 if i + 1 < len(cc) else i - 1
    d = cc[j] - cc[i]
    d = d / (np.hypot(*d) or 1.0)
    if j < i:
        d = -d
    return cc[i], d


def street_view(c, ll, name, agl, look_agl, label, ahead=400.0):
    p, d = street_pt(c, ll, name)
    if d[1] > 0:                       # look north (up the avenue)
        d = -d
    gz = max(float(c.ground(p[0], p[1])), 0.0)
    return ((float(p[0]), float(p[1]), gz + agl), (float(p[0] + d[0] * ahead), float(p[1] + d[1] * ahead), gz + look_agl), label)


def arch_view(c):
    x, y, gz, yaw = c.focus["arch"]
    a = math.radians(yaw)
    return ((x - 110 * math.cos(a), y - 110 * math.sin(a), gz + 7.0), (x + 500 * math.cos(a), y + 500 * math.sin(a), gz + 25.0),
            "up Fifth Avenue through the arch")


def models_layout(c):
    out = []
    for m in MODELS:
        x, y = c.ll(*m["at"])
        out.append({"id": m["id"], "file": m["file"], "loc": [round(x, 2), round(y, 2), round(float(c.ground(x, y)), 2)],
                    "yaw": m["yaw"], "height_m": m["height_m"], "replace": [round(x, 2), round(y, 2), m["replace_r"]],
                    "license": m["license"], "source": m["source"], "attribution": m["attribution"]})
    return out


def build():
    t0 = time.time()
    raw = os.path.join(RAW, "newyork")
    c = City("NewYork", CENTER[0], CENTER[1], HALF, raw, n=GRID, seed=4001)
    c.night = True
    c.terrain_rough = True        # 1 m lidar DEM: street slabs follow it every 30 m instead of spanning whole blocks
    c.focus = {}
    c.load_features()
    drop_minor_service(c)
    src = np.load(os.path.join(raw, "dem.npy")).astype(np.float64)
    c.build_terrain(os.path.join(raw, "dem.npy"), dsm=False)
    c.ground_mask()
    roadbed_widths(c, raw)
    c.flatten_roads()
    sx, sy, sg, stop = ocs.nyc_statue(c)
    bb = ocs.suspension_bridge(c, r"^Brooklyn Bridge", 486.0, 84.0, 40.0, 283.0,
                               {"tower": ocs.nyc_tower_brooklyn, "tower_depth": 18.0, "openings": (-7.0, 7.0),
                                "opening_w": 8.0, "cables": (-12.5, -5.0, 5.0, 12.5), "stays": True},
                               26.0, "granite", "deck", "steel_dark", "granite")
    mb = ocs.suspension_bridge(c, r"^Manhattan Bridge", 448.0, 103.0, 41.0, 221.0,
                               {"tower": ocs.nyc_tower_manhattan, "tower_depth": 10.0, "cables": (-18.5, -10.0, 10.0, 18.5),
                                "pier_mat": "granite"},
                               37.0, "granite", "deck", "steel_blue", "steel_blue", lower_deck=8.5)
    wb = ocs.suspension_bridge(c, r"^Williamsburg Bridge", 488.0, 102.0, 41.0, 181.0,
                               {"tower": ocs.nyc_tower_manhattan, "tower_depth": 12.0, "cables": (-17.0, -8.0, 8.0, 17.0),
                                "pier_mat": "granite"},
                               36.0, "granite", "deck", "steel_dark", "steel_dark")
    hl = ocs.nyc_high_line(c)
    wsq_arch(c)
    c.load_buildings()
    wtc = remove_recs_near(c, ONE_WTC, 40.0)
    one_wtc(c, wtc)
    ref, _ = footprint_ref(c, raw)
    if ref is not None:
        apply_footprint_heights(c, ref)
    if os.path.exists(os.path.join(raw, "lidar_meta.json")):
        lid = sea.Lidar(raw, np.nan_to_num(src, nan=0.0), HALF + 250.0)
        sea.lidar_buildings(c, lid, ref=ref)
    c.build_buildings(ocs.nyc_est(c), ocs.nyc_style(c), budget=125000, details=ocs.nyc_details(c),
                      merge_area=500.0, merge_h=20.0)
    esb_mast(c)
    chrysler_crown(c)
    tsq_panels(c)
    c.build_transport(lamp="lamp", deck_lamp="lamp", lamp_classes=("primary", "trunk", "secondary"), lamp_step=50.0)
    c.build_piers()
    c.make_blocked()
    c.place_trees({"plane": ("island_tree_02", 1.7, 2.6, 1, 0.75, [600, 1300]),
                   "oak": ("island_tree_01", 1.6, 2.4, 1, 0.25, [600, 1300])}, budget=18000,
                  street={"primary": 16.0, "secondary": 18.0, "tertiary": 20.0, "residential": 14.0})
    spawn = nyc_gates(c, sx, sy, sg, stop, bb, mb, wb, hl)

    def P(la, lo, z):
        x, y = c.ll(la, lo)
        return (x, y, z + max(float(c.ground(x, y)), 0.0))
    c.views = [(P(40.6960, -74.0300, 160), P(40.7130, -74.0080, 120), "Lower Manhattan from the harbour"),
               (P(40.7000, -73.9890, 70), P(40.7080, -73.9980, 40), "Brooklyn and Manhattan bridges"),
               (P(40.7300, -73.9950, 350), P(40.7560, -73.9850, 150), "Midtown from the south"),
               arch_view(c),
               street_view(c, (40.7398, -73.9918), r"^(Fifth|5th) Avenue", 18.0, 60.0, "Fifth Avenue past the Flatiron"),
               street_view(c, (40.7560, -73.9868), r"^(Broadway|Seventh Avenue|7th Avenue)", 22.0, 20.0, "Times Square"),
               (P(40.7380, -74.0050, 350), P(40.7480, -73.9860, 60), "the street grid from above"),
               (P(40.7160, -74.0060, 90), P(40.7127, -74.0134, 300), "One World Trade Center"),
               (P(40.6850, -74.0400, 60), P(40.68925, -74.04450, 50), "the island statue")]
    from osmcities import default_box_opts
    c.box_opts = default_box_opts()
    t, layout = c.save(DATA, spawn, extra={"models": models_layout(c), "credits": CREDITS})
    print(f"  NewYork done in {time.time() - t0:.0f}s", flush=True)
    return c, t, layout
