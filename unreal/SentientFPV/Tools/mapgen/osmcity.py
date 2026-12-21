"""Real-city layouts from open data (OSM via Overpass + public DEMs) for the gen_map_data pipeline.

Generic part: projection, OSM parsing, water/coastline, ground mask, terrain, building footprints ->
instanced blocks, roads / viaducts / rail, parks and trees, gates. Per-city landmarks, palettes and
gate lines live in cities.py. Raw downloads are NOT committed (see fetch_city_data.py); only the
derived .r16 / .json / _lu.bin.z in Tools/data are.

World frame (same as every other map): x east, y SOUTH (Unreal's left-handed top view), z up, meters.
"""
import glob
import gzip
import json
import math
import os
import re

import numpy as np
import shapely
from shapely.geometry import LineString, MultiPolygon, Polygon, box as sbox
from shapely.ops import polygonize, unary_union
from scipy import ndimage

K_LAT = 111320.0

# ground mask categories, written per terrain vertex into UV0.x by the Unreal script (see materials.build_terrain_city)
G_PAVE, G_GRASS, G_SAND, G_FOREST = 0, 1, 3, 5


class Proj:
    def __init__(self, lat0, lon0):
        self.lat0, self.lon0 = lat0, lon0
        self.kx = K_LAT * math.cos(math.radians(lat0))

    def xy(self, lat, lon):
        return (np.asarray(lon) - self.lon0) * self.kx, -(np.asarray(lat) - self.lat0) * K_LAT


# ----------------------------------------------------------------------------- OSM loading

def load_elements(raw_dir, pattern):
    els = {}
    for f in sorted(glob.glob(os.path.join(raw_dir, pattern))):
        with gzip.open(f) as fh:
            for e in json.load(fh)["elements"]:
                k = (e["type"], e["id"])
                if k in els:
                    _merge_geom(els[k], e)
                else:
                    els[k] = e
    return list(els.values())


def _merge_list(a, b):
    """Overpass clips geometry to the query bbox (nodes outside become null): fill gaps from another tile."""
    if a is None:
        return b
    if b is None or len(a) != len(b):
        return a
    return [x if x is not None else y for x, y in zip(a, b)]


def _merge_geom(a, b):
    if "geometry" in a or "geometry" in b:
        a["geometry"] = _merge_list(a.get("geometry"), b.get("geometry"))
    ma, mb = a.get("members"), b.get("members")
    if mb and not ma:
        a["members"] = mb
        return
    if ma and mb and len(ma) == len(mb):
        for x, y in zip(ma, mb):
            if "geometry" in x or "geometry" in y:
                x["geometry"] = _merge_list(x.get("geometry"), y.get("geometry"))


def _coords(geom, proj):
    pts = [(g["lat"], g["lon"]) for g in geom if g is not None]
    if len(pts) < 2:
        return None
    a = np.array(pts)
    x, y = proj.xy(a[:, 0], a[:, 1])
    return np.stack([x, y], 1)


def way_line(e, proj):
    return _coords(e.get("geometry", []), proj)


def element_polygon(e, proj):
    """Polygon (with holes) for a closed way or a multipolygon relation, or None."""
    try:
        if e["type"] == "way":
            c = way_line(e, proj)
            if c is None or len(c) < 4:
                return None
            p = Polygon(c)
        else:
            outer, inner = [], []
            for m in e.get("members", []):
                if m.get("type") != "way" or "geometry" not in m:
                    continue
                c = _coords(m["geometry"], proj)
                if c is None:
                    continue
                (inner if m.get("role") == "inner" else outer).append(LineString(c))
            if not outer:
                return None
            po = unary_union(list(polygonize(unary_union(outer))))
            if inner:
                pi = unary_union(list(polygonize(unary_union(inner))))
                po = po.difference(pi)
            p = po
        if not p.is_valid:
            p = p.buffer(0)
        if p.is_empty:
            return None
        return p
    except Exception:
        return None


def parse_len(s):
    """'12', '12 m', '12.5m', '40 ft', "40'", '12,5', '10;12' -> meters or None."""
    if s is None:
        return None
    s = str(s).strip().lower().split(";")[0].replace(",", ".")
    m = re.match(r"^(-?[0-9]*\.?[0-9]+)\s*(m|meters|metres|ft|feet|')?", s)
    if not m:
        return None
    v = float(m.group(1))
    if m.group(2) in ("ft", "feet", "'"):
        v *= 0.3048
    return v


def polys_of(geom):
    if geom is None or geom.is_empty:
        return []
    if isinstance(geom, Polygon):
        return [geom]
    if isinstance(geom, MultiPolygon):
        return list(geom.geoms)
    return [g for g in getattr(geom, "geoms", []) if isinstance(g, Polygon)]


# ----------------------------------------------------------------------------- rectangles

def mrr(p):
    """(cx, cy, long, short, yaw_deg of the long axis) of the minimum rotated rectangle."""
    r = shapely.minimum_rotated_rectangle(p)
    c = np.array(r.exterior.coords)[:4]
    e0, e1 = c[1] - c[0], c[2] - c[1]
    l0, l1 = np.hypot(*e0), np.hypot(*e1)
    if l0 >= l1:
        ang = math.degrees(math.atan2(e0[1], e0[0]))
        L, W = l0, l1
    else:
        ang = math.degrees(math.atan2(e1[1], e1[0]))
        L, W = l1, l0
    cx, cy = c.mean(0)
    return float(cx), float(cy), float(L), float(W), ang


def decompose(p, max_rects=8, min_res=1.5, cover=0.9, max_cells=44):
    """Approximate a polygon with up to max_rects rectangles in its own min-rect frame.
    Returns [(cx, cy, sx, sy, yaw_deg)], sx along yaw."""
    cx, cy, L, W, ang = mrr(p)
    if L < 0.5 or W < 0.5:
        return []
    area = p.area
    if area / max(L * W, 1e-6) > 0.8 or max_rects <= 1:
        return [(cx, cy, L, W, ang)]
    res = max(min_res, L / max_cells, W / max_cells)
    nu, nv = max(1, int(math.ceil(L / res))), max(1, int(math.ceil(W / res)))
    a = math.radians(ang)
    ca, sa = math.cos(a), math.sin(a)
    u = (np.arange(nu) + 0.5) * (L / nu) - L / 2
    v = (np.arange(nv) + 0.5) * (W / nv) - W / 2
    U, V = np.meshgrid(u, v, indexing="ij")
    X = cx + U * ca - V * sa
    Y = cy + U * sa + V * ca
    grid = shapely.contains_xy(p, X, Y)
    total = grid.sum()
    if total == 0:
        return [(cx, cy, L, W, ang)]
    du, dv = L / nu, W / nv
    out = []
    covered = 0
    g = grid.copy()
    while len(out) < max_rects and covered < cover * total:
        # largest all-true rectangle (histogram method over rows of u)
        best = (0, 0, 0, 0, 0)
        hgt = np.zeros(nv, dtype=int)
        for i in range(nu):
            hgt = np.where(g[i], hgt + 1, 0)
            stack = []
            for j in range(nv + 1):
                hj = hgt[j] if j < nv else 0
                start = j
                while stack and stack[-1][1] >= hj:
                    s0, h0 = stack.pop()
                    ar = h0 * (j - s0)
                    if ar > best[0]:
                        best = (ar, i - h0 + 1, i, s0, j - 1)
                    start = s0
                stack.append((start, hj))
        ar, i0, i1, j0, j1 = best
        if ar == 0 or (out and ar < 0.03 * total):
            break
        g[i0:i1 + 1, j0:j1 + 1] = False
        covered += ar
        uc = (u[i0] + u[i1]) / 2
        vc = (v[j0] + v[j1]) / 2
        out.append((cx + uc * ca - vc * sa, cy + uc * sa + vc * ca, (i1 - i0 + 1) * du, (j1 - j0 + 1) * dv, ang))
    return out


# ----------------------------------------------------------------------------- the layout kit

# my material id -> Poly Haven texture set; the layout uses "texture@id" kit keys (maps_config.OSM_CITY_KIT)
MAT_TEX = {
    "fac_glass": "metal_plate", "fac_glass2": "metal_plate", "fac_stone": "concrete_tile_facade",
    "fac_concrete": "concrete_panels", "fac_brick": "dark_brick_wall", "fac_brick2": "dark_brick_wall",
    "fac_white": "white_stucco", "fac_beige": "beige_wall_001", "fac_panel": "rectangular_facade_tiles",
    "roof_clay": "clay_roof_tiles", "roof_grey": "clay_roof_tiles", "roof_tin": "rusty_corrugated_iron",
    "road": "asphalt_02", "rail": "concrete_wall_008", "deck": "concrete_wall_008", "pillar": "concrete_wall_008",
    "pier": "painted_concrete", "pole": "rusty_metal_02", "granite": "old_stone_wall", "verdigris": "rusty_metal_02",
    "steel_blue": "rusty_painted_metal", "steel_dark": "rusty_metal_02", "tank": "painted_concrete",
    "tank_roof": "rusty_metal_02", "hl_deck": "painted_concrete", "red_paint": "painted_concrete",
    "white_paint": "painted_concrete", "gold": "rusty_metal_02", "zebra": "painted_concrete",
    "white_steel": "painted_concrete", "stone_white": "concrete_tile_facade", "hull": "painted_concrete",
    "hull_green": "painted_concrete", "tree_trunk": "rusty_painted_metal", "wheel": "painted_concrete",
    "skydeck": "painted_concrete", "dome": "metal_plate", "palm_trunk": "palm_tree_bark", "frond": "leafy_grass",
    "fac_black": "metal_plate", "fac_wood": "beige_wall_001", "roof_dark": "clay_roof_tiles",
    "steel_green": "rusty_painted_metal", "rust": "rusty_metal_02",
}
DEM_CREDIT = {
    "Cornell": "Elevation: USGS 3D Elevation Program (3DEP) 1 m lidar DEM (seamless), public domain",
    "NewYork": "Elevation: USGS 3D Elevation Program (3DEP) 1/3 arc-second, public domain",
    "Seattle": "Elevation, building and bridge heights: USGS 3D Elevation Program (3DEP) 1 m lidar DEM and lidar point "
               "cloud WA_KingCo_1_2021, public domain",
    "*": "Elevation: Copernicus DEM GLO-30 (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, "
         "provided under COPERNICUS by the European Union and ESA; all rights reserved",
}
GLOW_IDS = {"lamp", "aviation", "torch", "flame", "pool", "capsule", "tree_glow", "deck_light", "ferry_light",
            "neon_pink", "neon_cyan", "neon_yellow", "neon_green", "neon_red", "neon_blue", "screen_a", "screen_b",
            "win_warm", "win_cool", "clock"}



class Kit:
    """Boxes [cx, cy, cz, sx, sy, sz, yaw, mat(, pitch)] and cylinders [cx, cy, cz, r, h, pitch, yaw, mat]."""

    def __init__(self):
        self.boxes = []
        self.cyl = []
        self.palms = []   # [x, y, z, yaw, pitch, roll, scale, variant] -> procedural palms (fpvmaps/realcity.py)

    def box(self, cx, cy, cz, sx, sy, sz, mat, yaw=0.0, pitch=0.0):
        row = [round(float(cx), 2), round(float(cy), 2), round(float(cz), 2), round(float(sx), 2),
               round(float(sy), 2), round(float(sz), 2), round(float(yaw), 1), mat]
        if pitch:
            row.append(round(float(pitch), 2))
        self.boxes.append(row)

    def box_z(self, cx, cy, z0, z1, sx, sy, mat, yaw=0.0):
        if z1 - z0 > 0.01:
            self.box(cx, cy, (z0 + z1) / 2, sx, sy, z1 - z0, mat, yaw)

    def cylinder(self, cx, cy, cz, r, h, mat, pitch=0.0, yaw=0.0):
        self.cyl.append([round(float(cx), 2), round(float(cy), 2), round(float(cz), 2), round(float(r), 2),
                         round(float(h), 2), round(float(pitch), 2), round(float(yaw), 2), mat])

    def cyl_z(self, cx, cy, z0, z1, r, mat):
        if z1 - z0 > 0.01:
            self.cylinder(cx, cy, (z0 + z1) / 2, r, z1 - z0, mat)

    def strut(self, p0, p1, r, mat):
        """Cylinder between two 3D points."""
        x0, y0, z0 = p0
        x1, y1, z1 = p1
        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        L = math.sqrt(dx * dx + dy * dy + dz * dz)
        if L < 1e-3:
            return
        elev = math.degrees(math.asin(max(-1.0, min(1.0, dz / L))))
        head = math.degrees(math.atan2(dy, dx))
        self.cylinder((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, r, L, mat, 90.0 - elev, head + 180.0)

    def beam(self, p0, p1, w, h, mat):
        """Box beam between two 3D points (width w across, height h)."""
        x0, y0, z0 = p0
        x1, y1, z1 = p1
        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        Lh = math.hypot(dx, dy)
        L = math.sqrt(Lh * Lh + dz * dz)
        if L < 1e-3:
            return
        if Lh < 1e-3:  # vertical
            self.box((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, w, h, L, mat)
            return
        self.box((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, L, w, h, mat, math.degrees(math.atan2(dy, dx)),
                 math.degrees(math.atan2(dz, Lh)))


# ----------------------------------------------------------------------------- water + terrain

def coast_sea(coast_lines, half):
    """Sea polygons inside the square from coastline ways (land on the left in lat/lon, i.e. on the RIGHT
    in our y-south frame)."""
    sq = sbox(-half, -half, half, half)
    lines = [LineString(c) for c in coast_lines if c is not None and len(c) >= 2]
    lines = [l.intersection(sq) for l in lines]
    segs = []
    for l in lines:
        segs.extend([g for g in getattr(l, "geoms", [l]) if isinstance(g, LineString) and not g.is_empty])
    if not segs:
        return None
    faces = list(polygonize(unary_union(segs + [sq.exterior])))
    if not faces:
        return None
    # vote: probe both sides of every coastline segment (sea is where cross(d, w) > 0 in our y-south frame)
    tree = shapely.STRtree(faces)
    votes = np.zeros(len(faces))
    for s_ in segs:
        c = np.asarray(s_.coords)
        d = np.diff(c, axis=0)
        L = np.hypot(d[:, 0], d[:, 1])
        ok = L > 0.5
        if not ok.any():
            continue
        m = (c[:-1] + c[1:])[ok] * 0.5
        nrm = np.stack([-d[ok, 1], d[ok, 0]], 1) / L[ok, None]
        eps = np.minimum(0.25 * L[ok], 2.0)[:, None]
        for pts, sgn in ((m + nrm * eps, 1.0), (m - nrm * eps, -1.0)):
            pi, fi = tree.query(shapely.points(pts), predicate="within")
            np.add.at(votes, fi, sgn * L[ok][pi])
    sea = [f for f, v in zip(faces, votes) if v > 0]
    return unary_union(sea) if sea else None


def rasterize(geom, n, half, buffer_cells=0):
    """Boolean grid [iy, ix] of vertices inside geom (vertex (ix,iy) at -half + i*spacing)."""
    c = np.linspace(-half, half, n)
    X, Y = np.meshgrid(c, c)
    if geom is None or geom.is_empty:
        return np.zeros((n, n), bool)
    shapely.prepare(geom)
    m = shapely.contains_xy(geom, X, Y)
    if buffer_cells:
        m = ndimage.binary_dilation(m, iterations=buffer_cells)
    return m


def bilinear(Z, half, x, y):
    n = Z.shape[0]
    sp = 2 * half / (n - 1)
    gx = np.clip((np.asarray(x) + half) / sp, 0, n - 1.0001)
    gy = np.clip((np.asarray(y) + half) / sp, 0, n - 1.0001)
    ix, iy = np.floor(gx).astype(int), np.floor(gy).astype(int)
    fx, fy = gx - ix, gy - iy
    return (Z[iy, ix] * (1 - fx) * (1 - fy) + Z[iy, ix + 1] * fx * (1 - fy) + Z[iy + 1, ix] * (1 - fx) * fy +
            Z[iy + 1, ix + 1] * fx * fy)


# ----------------------------------------------------------------------------- per-way helpers

def resample_line(c, step):
    seg = np.hypot(*np.diff(c, axis=0).T)
    s = np.concatenate([[0], np.cumsum(seg)])
    if s[-1] < 1e-6:
        return c, s
    k = max(2, int(math.ceil(s[-1] / step)) + 1)
    ss = np.linspace(0, s[-1], k)
    return np.stack([np.interp(ss, s, c[:, 0]), np.interp(ss, s, c[:, 1])], 1), ss


def simplify_runs(c, max_turn=6.0, max_len=90.0):
    """Split a polyline into straight-ish runs [(p0, p1)]: merges nodes while the heading changes < max_turn."""
    out = []
    i0 = 0
    for i in range(1, len(c)):
        d0 = c[i] - c[i0]
        L = np.hypot(*d0)
        ok = L <= max_len
        if ok and i - i0 >= 1:
            h0 = math.atan2(d0[1], d0[0])
            for j in range(i0 + 1, i):
                dj = c[j] - c[i0]
                if np.hypot(*dj) < 0.5:
                    continue
                if abs((math.atan2(dj[1], dj[0]) - h0 + math.pi) % (2 * math.pi) - math.pi) > math.radians(max_turn):
                    ok = False
                    break
        if not ok:
            if i - 1 > i0:
                out.append((c[i0], c[i - 1]))
                i0 = i - 1
            else:
                out.append((c[i0], c[i]))
                i0 = i
    if i0 < len(c) - 1:
        out.append((c[i0], c[-1]))
    return out


def chain_ways(ways, key):
    """Join ground ways that share an end node and have the same name and class into longer polylines."""
    groups = {}
    for w in ways:
        groups.setdefault((w["t"].get("name", "") or id(w), w["cls"], w["rail"], round(w["w"], 1)), []).append(w)
    out = []
    for g in groups.values():
        if len(g) == 1:
            out.extend(g)
            continue
        ends = {}
        for i, w in enumerate(g):
            ends.setdefault(key(w["c"][0]), []).append(i)
            ends.setdefault(key(w["c"][-1]), []).append(i)
        used = [False] * len(g)
        for i, w in enumerate(g):
            if used[i]:
                continue
            used[i] = True
            line = [p for p in w["c"]]
            for direction in (1, 0):
                while True:
                    tip = key(line[-1] if direction else line[0])
                    nxt = [j for j in ends.get(tip, []) if not used[j]]
                    if not nxt:
                        break
                    j = nxt[0]
                    used[j] = True
                    c = g[j]["c"]
                    if key(c[0]) != tip:
                        c = c[::-1]
                    if direction:
                        line.extend(list(c[1:]))
                    else:
                        line = list(c[::-1][:-1]) + line if key(c[0]) == tip else list(c[:-1]) + line
            nw = dict(w)
            nw["c"] = np.array(line)
            out.append(nw)
    return out


def gate_row(x, y, z, yaw, w=4.0, h=4.0, color=0, pitch=0.0):
    return [round(float(x), 2), round(float(y), 2), round(float(z), 2), round(float(yaw), 1), round(float(pitch), 1),
            w, h, color]


# ----------------------------------------------------------------------------- the city builder

ROAD_W = {"motorway": 11.0, "trunk": 14.0, "primary": 14.0, "secondary": 11.0, "tertiary": 9.0,
          "motorway_link": 7.0, "trunk_link": 7.0, "primary_link": 7.0, "secondary_link": 6.5, "tertiary_link": 6.0,
          "pedestrian": 6.0, "residential": 8.5, "unclassified": 7.5, "living_street": 6.0, "service": 5.0}
RAIL_W = {"rail": 4.6, "subway": 4.6, "light_rail": 4.4, "monorail": 2.6, "narrow_gauge": 3.6, "tram": 0.0}
WATERWAY_W = {"river": 30.0, "canal": 14.0, "stream": 4.0, "drain": 4.0, "dock": 20.0}
PARK_CAT = {
    ("leisure", "park"): (G_GRASS, 17.0), ("leisure", "garden"): (G_GRASS, 13.0),
    ("leisure", "golf_course"): (G_GRASS, 40.0), ("leisure", "nature_reserve"): (G_FOREST, 9.0),
    ("leisure", "pitch"): (G_GRASS, 0.0), ("leisure", "track"): (G_SAND, 0.0), ("leisure", "stadium"): (G_PAVE, 0.0),
    ("landuse", "grass"): (G_GRASS, 0.0), ("landuse", "forest"): (G_FOREST, 9.0),
    ("landuse", "recreation_ground"): (G_GRASS, 22.0), ("landuse", "cemetery"): (G_GRASS, 20.0),
    ("landuse", "meadow"): (G_GRASS, 45.0), ("landuse", "village_green"): (G_GRASS, 20.0),
    ("natural", "wood"): (G_FOREST, 9.0), ("natural", "scrub"): (G_FOREST, 18.0),
    ("natural", "beach"): (G_SAND, 0.0), ("natural", "sand"): (G_SAND, 0.0),
}


class City:
    def __init__(self, name, lat0, lon0, half, raw_dir, n=1025, seed=1):
        self.name = name
        self.proj = Proj(lat0, lon0)
        self.half = float(half)
        self.n = n
        self.sp = 2 * self.half / (n - 1)
        self.raw = raw_dir
        self.rng = np.random.default_rng(seed)
        self.kit = Kit()
        self.scatter = {}
        self.gates = []
        self.exclude = []            # shapely polygons: no OSM buildings / trees here (landmarks)
        self.skip_names = []         # regexes: road/rail ways handled by landmark code
        self.water_slabs = []
        self.stats = {}
        self.buildings = []          # dicts for gate picks / signage
        self.blocked = None          # fine raster of buildings + roads + water (tree placement)
        self.night = False
        self.box_opts = {}

    # -- coordinates
    def ll(self, lat, lon):
        x, y = self.proj.xy(lat, lon)
        return float(x), float(y)

    def ground(self, x, y):
        return bilinear(self.Z, self.half, x, y)

    def inside(self, x, y, m=0.0):
        return (np.abs(np.asarray(x)) < self.half - m) & (np.abs(np.asarray(y)) < self.half - m)

    # -- features
    def load_features(self):
        els = load_elements(self.raw, "feat_*.json.gz")
        f = self.f = {"water": [], "coast": [], "waterway": [], "parks": [], "roads": [], "rails": [], "piers": [],
                      "trees": [], "landuse": [], "bridges": [], "ferry": []}
        for e in els:
            t = e.get("tags", {})
            if e["type"] == "node":
                if t.get("natural") == "tree":
                    x, y = self.proj.xy(e["lat"], e["lon"])
                    f["trees"].append((float(x), float(y)))
                continue
            nat, ww, lu, le, mm = t.get("natural"), t.get("waterway"), t.get("landuse"), t.get("leisure"), t.get("man_made")
            if nat == "coastline":
                f["coast"].append(way_line(e, self.proj))
                continue
            if nat == "water" or "water" in t or ww == "riverbank" or lu in ("basin", "reservoir") or ww == "dock" and e["type"] != "way" or (ww == "dock" and self._closed(e)):
                p = element_polygon(e, self.proj)
                if p is not None:
                    f["water"].append((p, t))
                continue
            if ww in WATERWAY_W and not t.get("tunnel") and e["type"] == "way":
                c = way_line(e, self.proj)
                if c is not None:
                    w = parse_len(t.get("width")) or WATERWAY_W[ww]
                    f["waterway"].append((c, min(max(w, 3.0), 80.0), t))
                continue
            hw, rw = t.get("highway"), t.get("railway")
            if hw in ROAD_W and e["type"] == "way":
                c = way_line(e, self.proj)
                if c is not None:
                    f["roads"].append((c, t))
            if rw and e["type"] == "way":
                c = way_line(e, self.proj)
                if c is not None:
                    f["rails"].append((c, t))
            if mm in ("pier", "breakwater", "groyne", "quay"):
                if self._closed(e) or e["type"] == "relation":
                    p = element_polygon(e, self.proj)
                    if p is not None:
                        f["piers"].append((p, t))
                else:
                    c = way_line(e, self.proj)
                    if c is not None:
                        f["piers"].append((LineString(c).buffer((parse_len(t.get("width")) or 6.0) / 2, cap_style=2), t))
            if mm == "bridge":
                p = element_polygon(e, self.proj)
                if p is not None:
                    f["bridges"].append((p, t))
            if t.get("route") == "ferry":
                c = way_line(e, self.proj)
                if c is not None:
                    f["ferry"].append(c)
            for key in ("leisure", "landuse", "natural"):
                v = t.get(key)
                if (key, v) in PARK_CAT:
                    p = element_polygon(e, self.proj) if (self._closed(e) or e["type"] == "relation") else None
                    if p is not None:
                        f["parks"].append((p, PARK_CAT[(key, v)], t))
                    break
            if lu in ("residential", "commercial", "retail", "industrial", "railway", "construction", "port"):
                p = element_polygon(e, self.proj)
                if p is not None:
                    f["landuse"].append((p, lu))
        print(f"  {self.name}: features " + ", ".join(f"{k} {len(v)}" for k, v in f.items()), flush=True)

    @staticmethod
    def _closed(e):
        g = e.get("geometry") or []
        return len(g) >= 4 and g[0] is not None and g[-1] is not None and g[0] == g[-1]

    def skipped(self, t):
        nm = " ".join(str(t.get(k, "")) for k in ("name", "name:en", "bridge:name"))
        return any(re.search(p, nm) for p in self.skip_names)

    # -- terrain + water
    def build_terrain(self, dem_path, dsm=False, land_min=0.8, sea_depth=7.0, extra_water=None):
        n, half, sp = self.n, self.half, self.sp
        src = np.load(dem_path).astype(np.float64)
        src = np.nan_to_num(src, nan=0.0)
        src_half = half + 250.0
        c = np.linspace(-half, half, n)
        X, Y = np.meshgrid(c, c)
        Z = bilinear(src, src_half, X, Y)
        if dsm:   # Copernicus / SRTM are surface models: strip buildings and trees
            k = max(3, int(round(140.0 / sp)))
            Z = ndimage.grey_opening(Z, size=(k, k))
            Z = ndimage.gaussian_filter(Z, 2.0)
        else:
            Z = ndimage.gaussian_filter(Z, 0.8)
        f = self.f
        sea = coast_sea(f["coast"], half)
        polys = [p for p, t in f["water"]]
        lines = [LineString(cc).buffer(w / 2, cap_style=1) for cc, w, t in f["waterway"]]
        geoms = polys + lines + ([sea] if sea is not None else []) + (extra_water or [])
        water = unary_union(geoms).intersection(sbox(-half - 10, -half - 10, half + 10, half + 10)) if geoms else None
        self.water_geom = water
        Wm = rasterize(water, n, half)
        # narrow waterways (canals): make sure they cut at least one grid line
        if lines:
            thin = unary_union([LineString(cc).buffer(max(w / 2, sp * 0.75)) for cc, w, t in f["waterway"]])
            Wm |= rasterize(thin, n, half)
        sea_m = rasterize(sea, n, half) if sea is not None else np.zeros_like(Wm)
        # shoreline level for every water vertex: nearest land height, smoothed
        land = ~Wm
        if land.any() and Wm.any():
            idx = ndimage.distance_transform_edt(Wm, return_distances=False, return_indices=True)
            S = Z[idx[0], idx[1]]
            S = ndimage.gaussian_filter(S, 3.0)
            dist = ndimage.distance_transform_edt(Wm) * sp
        else:
            S = np.zeros_like(Z)
            dist = np.zeros_like(Z)
        level = np.where(S - 1.4 > 1.2, S - 1.4, 0.0)
        level[sea_m] = 0.0
        # connected water bodies touching the sea or low ground stay at sea level
        lab, nl = ndimage.label(Wm)
        if nl:
            for i in range(1, nl + 1):
                m = lab == i
                if (sea_m & m).any() or np.median(S[m]) < 2.6:
                    level[m] = 0.0
                elif np.percentile(level[m], 90) - np.percentile(level[m], 10) < 3.0:
                    level[m] = float(np.percentile(level[m], 25))   # lakes / ponds: one flat surface
        depth = np.clip(1.5 + dist * 0.06, 1.5, sea_depth)
        Zw = level - depth
        Z = np.where(Wm, np.minimum(Z, Zw), Z)
        # land never below the water next to it
        near = ndimage.binary_dilation(Wm, iterations=2) & ~Wm
        Z = np.where(~Wm, np.maximum(Z, land_min), Z)
        Z = np.where(near, np.maximum(Z, ndimage.maximum_filter(np.where(Wm, level, -1e9), 5) + 0.6), Z)
        self.Z = Z
        self.Wm = Wm
        self.level = np.where(Wm, level, np.nan)
        # elevated water (canals, lakes, ponds above sea level): row runs of slabs, edges tucked under the banks
        up = ndimage.binary_dilation(Wm & (level > 0.3), iterations=1)
        lv = ndimage.maximum_filter(np.where(Wm, level, -1e9), 3)
        slabs = self._slab_rects(up & (lv >= 0.3), lv, n, half, sp)
        self.water_slabs = slabs
        self.stats["water_slabs"] = len(slabs)
        print(f"  {self.name}: terrain {Z.min():.1f}..{Z.max():.1f} m, water {Wm.mean() * 100:.1f}% "
              f"(sea {sea_m.mean() * 100:.1f}%), elevated water slabs {len(slabs)}", flush=True)

    def ground_mask(self, residential_grass=0.0):
        """Per-vertex ground category for the terrain material: 0 pavement, 1 grass, 3 sand, 5 forest floor."""
        n, half = self.n, self.half
        M = np.zeros((n, n), np.float32)
        if residential_grass > 0:
            res = unary_union([p for p, lu in self.f["landuse"] if lu == "residential"] or [Polygon()])
            M[rasterize(res, n, half)] = residential_grass
        for cat in (G_GRASS, G_FOREST, G_SAND):
            g = [p for p, (c, sp_), t in self.f["parks"] if c == cat]
            if g:
                M[rasterize(unary_union(g), n, half)] = cat
        M[self.Wm] = G_SAND if False else M[self.Wm]
        self.mask = M

    # -- fine raster of things trees and spawns must avoid
    def make_blocked(self, res=3.0):
        from PIL import Image, ImageDraw
        m = int(2 * self.half / res)
        img = Image.new("L", (m, m), 0)
        d = ImageDraw.Draw(img)

        def pts(c):
            return [((x + self.half) / res, (y + self.half) / res) for x, y in c]

        for b in self.kit.boxes:
            if str(b[7]).startswith(("road", "rail", "deck")) or b[5] > 2.0:
                cx, cy, sx, sy, yaw = b[0], b[1], b[3], b[4], math.radians(b[6])
                ca, sa = math.cos(yaw), math.sin(yaw)
                cs = [(cx + u * ca - v * sa, cy + u * sa + v * ca) for u, v in
                      ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2))]
                d.polygon(pts(cs), fill=255)
        a = np.array(img) > 0
        # water
        wm = np.array(Image.fromarray(self.Wm.astype(np.uint8) * 255).resize((m, m), Image.NEAREST)) > 0
        self.blocked = a | wm
        self.blocked_res = res

    def is_free(self, x, y, pad=0):
        res = self.blocked_res
        m = self.blocked.shape[0]
        ix = np.clip(((np.asarray(x) + self.half) / res).astype(int), 0, m - 1)
        iy = np.clip(((np.asarray(y) + self.half) / res).astype(int), 0, m - 1)
        ok = ~self.blocked[iy, ix]
        if pad:
            for dx in (-pad, pad):
                for dy in (-pad, pad):
                    ok &= ~self.blocked[np.clip(iy + dy, 0, m - 1), np.clip(ix + dx, 0, m - 1)]
        return ok

    # -- buildings
    def load_buildings(self, level_h=3.3):
        els = load_elements(self.raw, "bld_*.json.gz")
        sq = sbox(-self.half + 1, -self.half + 1, self.half - 1, self.half - 1)
        ex = unary_union(self.exclude) if self.exclude else None
        outlines, parts = [], []
        for e in els:
            t = e.get("tags", {})
            b = t.get("building")
            bp = t.get("building:part")
            if b in ("no", "demolished", "razed", "proposed") and not bp:
                continue
            if t.get("location") == "underground" or (parse_len(t.get("layer")) or 0) < 0 and not bp:
                continue
            if e["type"] == "relation" and t.get("type") not in ("multipolygon", None):
                continue
            p = element_polygon(e, self.proj)
            if p is None:
                continue
            p = p.intersection(sq) if not sq.contains(p) else p
            if p.is_empty or p.area < (8.0 if bp else 16.0):
                continue
            if ex is not None and p.intersects(ex):
                continue
            h = parse_len(t.get("height"))
            lv = parse_len(t.get("building:levels"))
            if h is None and lv is not None:
                h = lv * level_h + (1.5 if lv > 2 else 0.8)
            mh = parse_len(t.get("min_height"))
            mlv = parse_len(t.get("building:min_level"))
            if mh is None and mlv is not None:
                mh = mlv * level_h
            kind = bp if bp and not b else b
            if kind == "roof" and h is not None and mh is None:
                mh = max(h - 1.0, 2.5)
            rec = {"poly": p, "h": h, "min_h": mh or 0.0, "t": t, "part": bool(bp) and not b, "kind": kind,
                   "area": p.area, "id": e["id"]}
            (parts if rec["part"] else outlines).append(rec)
        # outlines fully described by their parts are dropped (OSM simple 3D buildings)
        if parts:
            tree = shapely.STRtree([r["poly"] for r in parts])
            keep = []
            for r in outlines:
                idx = tree.query(r["poly"], predicate="intersects")
                cov = 0.0
                for i in idx:
                    q = parts[i]["poly"]
                    try:
                        ia = r["poly"].intersection(q).area
                    except Exception:
                        continue
                    if ia > 0.5 * q.area:
                        cov += ia
                if cov < 0.45 * r["area"]:
                    keep.append(r)
                else:
                    r["has_parts"] = True
            outlines = keep
        recs = outlines + parts
        print(f"  {self.name}: {len(els)} OSM building elements -> {len(outlines)} outlines + {len(parts)} parts", flush=True)
        self.recs = recs
        return recs

    def zone_of(self, recs):
        """Landuse class at each building centroid (commercial/residential/industrial/...)."""
        lus = self.f["landuse"]
        if not lus:
            for r in recs:
                r["zone"] = None
            return
        tree = shapely.STRtree([p for p, lu in lus])
        pts = shapely.points([(r["poly"].centroid.x, r["poly"].centroid.y) for r in recs])
        pi, li = tree.query(pts, predicate="within")
        z = {}
        for a, b in zip(pi, li):
            z.setdefault(int(a), lus[int(b)][1])
        for i, r in enumerate(recs):
            r["zone"] = z.get(i)

    @staticmethod
    def _slab_rects(mask, lv, n, half, sp):
        """Cover mask with axis-aligned rectangles of (quantized) equal level: row runs merged across rows, and the
        same over columns; keep whichever needs fewer slabs."""
        zq = np.round(np.where(mask, lv, 0) / 0.4).astype(int)

        def scan(M, Q):
            out, open_ = [], {}
            for iy in range(M.shape[0]):
                row, runs = M[iy], []
                ix = 0
                while ix < M.shape[1]:
                    if not row[ix]:
                        ix += 1
                        continue
                    j = ix
                    while j + 1 < M.shape[1] and row[j + 1] and Q[iy, j + 1] == Q[iy, ix] and j + 1 - ix < 60:
                        j += 1
                    runs.append((ix, j, int(Q[iy, ix])))
                    ix = j + 1
                nxt = {}
                for k in runs:
                    if k in open_ and iy - open_[k] < 60:
                        nxt[k] = open_[k]
                    else:
                        nxt[k] = iy
                for k, y0 in open_.items():
                    if k not in nxt or nxt[k] != y0:
                        out.append((k, y0, iy - 1))
                open_ = nxt
            for k, y0 in open_.items():
                out.append((k, y0, M.shape[0] - 1))
            return out

        best = None
        for tr in (False, True):
            M, Q = (mask.T, zq.T) if tr else (mask, zq)
            r = scan(M, Q)
            if best is None or len(r) < len(best[1]):
                best = (tr, r)
        tr, rects = best
        slabs = []
        for (i0, i1, q), j0, j1 in rects:
            a0, a1 = -half + i0 * sp - sp / 2, -half + i1 * sp + sp / 2
            b0, b1 = -half + j0 * sp - sp / 2, -half + j1 * sp + sp / 2
            (x0, x1, y0, y1) = (b0, b1, a0, a1) if tr else (a0, a1, b0, b1)
            slabs.append([round((x0 + x1) / 2, 2), round((y0 + y1) / 2, 2), round(q * 0.4, 2),
                          round((x1 - x0) * 1.01, 2), round((y1 - y0) * 1.01, 2), 0.0])
        return slabs

    def build_buildings(self, est_height, style, budget=90000, details=None, merge_area=260.0, merge_h=16.0,
                        merge_gap=0.6, merge_cell=300.0):
        recs = self.recs
        self.zone_of(recs)
        for r in recs:
            c = r["poly"].centroid
            r["cx"], r["cy"] = c.x, c.y
            if r["h"] is None or r["h"] < 2.0:
                r["h"] = float(est_height(r))
                r["est"] = True
            r["h"] = float(min(max(r["h"], r["min_h"] + 1.0), 700.0))
        # piers: buildings on piers sit on the deck
        pier_u = unary_union([p for p, t in self.f["piers"]]) if self.f["piers"] else None
        self.pier_geom = pier_u
        Zs = ndimage.gaussian_filter(self.Z, 2.0)
        merged = []
        if len(recs) > budget * 0.8:
            cand = [r for r in recs if not r["part"] and r["area"] < merge_area and r["h"] <= merge_h and r["min_h"] == 0]
            rest = [r for r in recs if not (not r["part"] and r["area"] < merge_area and r["h"] <= merge_h and r["min_h"] == 0)]
            groups = {}
            for r in cand:
                key = (int(round(r["h"] / 3.0)), int((r["cx"] + self.half) // merge_cell),
                       int((r["cy"] + self.half) // merge_cell))
                groups.setdefault(key, []).append(r)
            for (hb, gx, gy), rs in groups.items():
                u = unary_union([r["poly"].buffer(merge_gap, join_style=2) for r in rs]).buffer(-merge_gap, join_style=2)
                hs = np.array([r["h"] for r in rs])
                for p in polys_of(u):
                    if p.area < 8:
                        continue
                    p = p.simplify(0.5)
                    c = p.centroid
                    merged.append({"poly": p, "h": float(np.median(hs)), "min_h": 0.0, "t": rs[0]["t"], "part": False,
                                   "kind": rs[0]["kind"], "area": p.area, "id": rs[0]["id"], "merged": len(rs),
                                   "cx": c.x, "cy": c.y, "zone": rs[0].get("zone"), "est": rs[0].get("est", False)})
            print(f"  {self.name}: merged {len(cand)} small low buildings into {len(merged)} blocks", flush=True)
            recs = rest + merged
        if len(recs) > budget:
            recs.sort(key=lambda r: -(r["area"] * max(r["h"], 3.0)))
            print(f"  {self.name}: over budget, dropping {len(recs) - budget} smallest buildings", flush=True)
            recs = recs[:budget]
        nbox = nroof = 0
        out = []
        for r in recs:
            p = r["poly"]
            if r.get("merged"):
                maxr = 8 if r["area"] > 600 else 3
            elif r["part"]:
                maxr = 6
            else:
                maxr = 1 if r["area"] < 120 else (3 if r["area"] < 600 else 8)
            rects = decompose(p, max_rects=maxr, min_res=1.2 if r["area"] < 2000 else 2.0)
            if not rects:
                continue
            zg = float(bilinear(Zs, self.half, r["cx"], r["cy"]))
            on_pier = pier_u is not None and pier_u.contains(shapely.Point(r["cx"], r["cy"]))
            wet = bool(self.Wm[int(round((r["cy"] + self.half) / self.sp)), int(round((r["cx"] + self.half) / self.sp))]) \
                if self.inside(r["cx"], r["cy"]) else False
            if on_pier:
                zg = max(zg, 3.2)
            elif wet:
                zg = max(zg, 0.4)
            st = style(r)
            mat = st["mat"]
            if r.get("merged") and st.get("roof") and r["h"] <= 12.0:
                mat = st["roof"]  # dense low roofscape: the merged block reads as roofs from the air
            top = zg + r["h"]
            cx_, cy_, L, W, ang = mrr(p)
            r.update({"zg": zg, "top": top, "mat": mat, "L": L, "W": W, "ang": ang})
            if len(rects) > 1:
                rects = [q for q in rects if q[2] * q[3] >= 12.0] or rects[:1]
            r["rects"] = rects
            for (cx, cy, sx, sy, yaw) in rects:
                if r["min_h"] > 0.5:
                    z0 = zg + r["min_h"]
                elif on_pier:
                    z0 = zg - 0.4
                else:
                    a = math.radians(yaw)
                    ca, sa = math.cos(a), math.sin(a)
                    xs = [cx + u * ca - v * sa for u, v in ((-sx / 2, -sy / 2), (sx / 2, sy / 2), (sx / 2, -sy / 2), (-sx / 2, sy / 2))]
                    ys = [cy + u * sa + v * ca for u, v in ((-sx / 2, -sy / 2), (sx / 2, sy / 2), (sx / 2, -sy / 2), (-sx / 2, sy / 2))]
                    z0 = float(np.min(self.ground(np.array(xs), np.array(ys)))) - 1.0
                    if wet:
                        z0 = min(z0, -2.0)
                if top - z0 < 0.5:
                    continue
                self.kit.box(cx, cy, (z0 + top) / 2, sx, sy, top - z0, mat, yaw)
                nbox += 1
            roof = st.get("roof")
            if roof and not r.get("merged") and len(rects) == 1 and W <= 13.0 and r["h"] < 14.0:
                # gable: a 45-degree diamond prism with the ridge along the long axis
                s = W / math.sqrt(2.0) * 1.04
                self.kit.box(cx_, cy_, top, s, L + 0.5, s, roof, ang - 90.0, 45.0)
                r["top"] = top + W / 2
                nroof += 1
            if details is not None:
                details(r)
            out.append(r)
        self.buildings = out
        self.stats.update({"buildings": len(out), "building_boxes": nbox, "roofs": nroof, "merged_blocks": len(merged)})
        print(f"  {self.name}: {len(out)} buildings -> {nbox} blocks + {nroof} roofs", flush=True)
        return out

    # -- street beds
    def drop_minor_service(self):
        """Drop driveways, parking aisles, drive-throughs and private service roads from the street list."""
        before = len(self.f["roads"])
        self.f["roads"] = [(c, t) for c, t in self.f["roads"]
                           if not (t.get("highway") == "service"
                                   and (t.get("service") in ("parking_aisle", "driveway", "drive-through",
                                                             "emergency_access") or t.get("access") == "private"))]
        cls = {}
        for _, t in self.f["roads"]:
            cls[t["highway"]] = cls.get(t["highway"], 0) + 1
        print(f"  {self.name}: {len(self.f['roads'])} street ways ({before - len(self.f['roads'])} driveways / parking "
              "aisles dropped): " + ", ".join(f"{k} {v}" for k, v in sorted(cls.items(), key=lambda kv: -kv[1])[:9]),
              flush=True)

    def flatten_roads(self, sigma_m=12.0, pad_m=1.5, classes=None):
        """Smooth the terrain under the at-grade streets (min of the terrain and a gaussian of it, so bumps go and
        nothing rises). The street slabs are straight boxes between sample points 0.12 m above the ground; on a
        bumpy lidar DEM the terrain otherwise pokes through them and the streets look missing."""
        from rasterio import features
        from rasterio.transform import Affine
        shapes = []
        for c, t in self.f["roads"]:
            if t.get("bridge") not in (None, "no") or t.get("tunnel") not in (None, "no") or len(c) < 2:
                continue
            if classes and t.get("highway") not in classes:
                continue
            w = parse_len(t.get("width")) or ROAD_W.get(t.get("highway"), 8.0)
            shapes.append((shapely.LineString(c).buffer(w / 2 + pad_m, cap_style=2), 1))
        if not shapes:
            return 0
        sp = self.sp
        tr = Affine(sp, 0, -self.half - sp / 2, 0, sp, -self.half - sp / 2)     # rows run +y (south)
        m = features.rasterize(shapes, out_shape=self.Z.shape, transform=tr, dtype=np.uint8).astype(bool)
        m &= ~self.Wm
        Zs = ndimage.gaussian_filter(self.Z, sigma_m / sp)
        self.Z = np.where(m, np.minimum(self.Z, Zs), self.Z)
        self.stats["flattened_street_cells"] = int(m.sum())
        print(f"  {self.name}: street beds smoothed on {int(m.sum())} terrain cells", flush=True)
        return int(m.sum())

    # -- roads, viaducts, rail
    def build_transport(self, road_mat="road", deck_mat="deck", barrier_mat="deck", pillar_mat="pillar",
                        rail_mat="rail", lamp=None, lamp_classes=("primary", "trunk"), deck_lamp=None, lamp_step=55.0,
                        elev_h=6.5, water_clear=14.0, min_bridge=45.0, road_scale=1.0, ground_roads=True,
                        deck_step=36.0, parapets=True, pier_every=2, deck_z=None):
        """deck_z(way, resampled_xy) -> measured deck-top elevations (nan = unknown) or None, e.g. from lidar."""
        f = self.f
        ways = []
        for c, t in f["roads"]:
            if t.get("tunnel") not in (None, "no") or t.get("covered") == "yes" or self.skipped(t):
                continue
            if (parse_len(t.get("layer")) or 0) < 0:
                continue
            hw = t["highway"]
            if hw == "pedestrian" or t.get("area") == "yes":
                continue
            w = parse_len(t.get("width"))
            lanes = parse_len(t.get("lanes"))
            if w is None:
                w = ROAD_W[hw] * road_scale
                if lanes and hw not in ("pedestrian",):
                    w = max(w * 0.6, min(lanes * 3.3 + 1.0, 26.0))
            ways.append({"c": c, "t": t, "w": float(min(max(w, 3.0), 30.0)), "rail": False, "cls": hw})
        for c, t in f["rails"]:
            rw = t.get("railway")
            if rw not in RAIL_W or RAIL_W[rw] == 0:
                if not (rw in ("abandoned", "disused") and t.get("bridge") in ("yes", "viaduct")):
                    continue
            if t.get("tunnel") not in (None, "no") or (parse_len(t.get("layer")) or 0) < 0 or self.skipped(t):
                continue
            if rw == "subway" and t.get("bridge") in (None, "no") and t.get("embankment") != "yes":
                continue   # subway lines at grade are almost always in tunnels with a missing tag
            ways.append({"c": c, "t": t, "w": RAIL_W.get(rw, 4.6), "rail": True, "cls": rw})
        # node elevation flags, matched by coordinates (Overpass `out geom` has no node ids)
        key = lambda p: (round(float(p[0]), 1), round(float(p[1]), 1))
        ground_nodes = set()
        for wy in ways:
            t = wy["t"]
            br = t.get("bridge") not in (None, "no")
            L = float(np.sum(np.hypot(*np.diff(wy["c"], axis=0).T)))
            lay = parse_len(t.get("layer")) or 0.0
            wet = self.Wm_at(wy["c"]).mean() if br else 0.0
            elev = br and (L >= min_bridge or lay >= 2 or wet > 0.3)
            wy["elev"], wy["layer"], wy["L"], wy["wet"] = elev, max(1.0, lay), L, wet
            if not elev:
                for p in wy["c"]:
                    ground_nodes.add(key(p))
        counts = {"road": 0, "deck": 0, "pillar": 0, "lamp": 0, "rail": 0}
        k = self.kit
        ways = [w for w in ways if w["elev"]] + chain_ways([w for w in ways if not w["elev"]], key)
        for wy in ways:
            c, w = wy["c"], wy["w"]
            if wy["elev"]:
                cc, ss = resample_line(c, deck_step)
                # target clearance per original node, ramps to 0 at nodes shared with ground ways
                s_orig = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(c, axis=0).T))])
                H = np.array([0.0 if key(p) in ground_nodes else elev_h * wy["layer"] + (1.0 if wy["rail"] else 0.0)
                              for p in c])
                g_orig = self.ground(c[:, 0], c[:, 1])
                wet_o = self.Wm_at(c)
                H = np.where(wet_o & (H > 0), np.maximum(H, water_clear), H)
                h = np.interp(ss, s_orig, H)
                g = np.maximum(self.ground(cc[:, 0], cc[:, 1]), 0.0)
                gz = np.interp(ss, s_orig, np.maximum(g_orig, 0.0))
                z = np.maximum(gz, g * 0 + gz) + h
                if deck_z is not None:
                    zz = deck_z(wy, cc)
                    if zz is not None:
                        zz = np.asarray(zz, float)
                        z = np.where(np.isfinite(zz), zz, z)
                # smooth so ramps read as ramps
                if len(z) > 3:
                    z = np.convolve(np.pad(z, 1, mode="edge"), [0.25, 0.5, 0.25], mode="valid")
                for i in range(len(cc) - 1):
                    p0, p1 = cc[i], cc[i + 1]
                    za, zb = z[i], z[i + 1]
                    th = 1.3 if not wy["rail"] else 1.6
                    mid = (p0 + p1) / 2
                    d = p1 - p0
                    Lh = float(np.hypot(*d))
                    if Lh < 0.5:
                        continue
                    yaw = math.degrees(math.atan2(d[1], d[0]))
                    pitch = math.degrees(math.atan2(zb - za, Lh))
                    zc = (za + zb) / 2 - th / 2
                    gm = float(max(self.ground(mid[0], mid[1]), 0.0))
                    if zc + th / 2 < gm + 0.6:   # ramp end on the ground: plain road slab
                        k.box(mid[0], mid[1], (za + zb) / 2 - 0.25, Lh + 0.6, w, 0.5, road_mat if not wy["rail"] else rail_mat, yaw, pitch)
                        counts["road"] += 1
                        continue
                    k.box(mid[0], mid[1], zc, Lh + 0.4, w, th, deck_mat, yaw, pitch)
                    counts["deck"] += 1
                    # parapets
                    nx, ny = -d[1] / Lh, d[0] / Lh
                    for sgn in ((-1, 1) if parapets else ()):
                        k.box(mid[0] + nx * sgn * (w / 2 - 0.2), mid[1] + ny * sgn * (w / 2 - 0.2), zc + th / 2 + 0.5,
                              Lh + 0.4, 0.4, 1.0, barrier_mat, yaw, pitch)
                    counts["deck"] += 2 if parapets else 0
                    # pier: column + cap beam every pier_every segments
                    if i % pier_every == 0 and zc - th / 2 - gm > 3.5:
                        zb_ = zc - th / 2
                        gl = float(self.ground(p0[0], p0[1]))
                        r = 0.9 if wy["rail"] else min(1.6, 0.7 + w * 0.06)
                        k.cyl_z(p0[0], p0[1], min(gl, 0.0) - 2.0 if gl < 0.3 else gl - 1.0, zb_ - 1.0, r, pillar_mat)
                        k.box(p0[0], p0[1], zb_ - 0.6, 2.2, w * 0.85, 1.2, pillar_mat, yaw)
                        counts["pillar"] += 2
                    if deck_lamp and i % 2 == 1:
                        k.box(mid[0] + nx * (w / 2 - 0.2), mid[1] + ny * (w / 2 - 0.2), zc + th / 2 + 1.15, 0.5, 0.5, 0.3, deck_lamp, yaw)
                        counts["lamp"] += 1
            else:
                if not ground_roads and not wy["rail"]:
                    continue
                if wy["rail"] and wy["cls"] in ("abandoned", "disused"):
                    continue
                cc, ss = resample_line(c, 30.0) if self.terrain_rough else (c, None)
                for (p0, p1) in simplify_runs(cc, 3.5, 60.0 if self.terrain_rough else 320.0):
                    d = p1 - p0
                    Lh = float(np.hypot(*d))
                    if Lh < 6.0:
                        continue
                    mid = (p0 + p1) / 2
                    if self.Wm_at(np.array([mid]))[0] and not wy["t"].get("bridge"):
                        continue
                    za = float(max(self.ground(p0[0], p0[1]), 0.0)) + 0.12
                    zb = float(max(self.ground(p1[0], p1[1]), 0.0)) + 0.12
                    zm = float(max(self.ground(mid[0], mid[1]), 0.0)) + 0.12
                    lift = max(0.0, zm - (za + zb) / 2)
                    th = 0.6 + lift
                    yaw = math.degrees(math.atan2(d[1], d[0]))
                    pitch = math.degrees(math.atan2(zb - za, Lh))
                    mat = rail_mat if wy["rail"] else road_mat
                    k.box(mid[0], mid[1], (za + zb) / 2 + lift - th / 2, Lh + (0.3 if wy["rail"] else w * 0.5), w, th, mat, yaw, pitch)
                    counts["rail" if wy["rail"] else "road"] += 1
                if lamp and not wy["rail"] and wy["cls"] in lamp_classes:
                    cc2, _ = resample_line(c, lamp_step)
                    for i, p in enumerate(cc2[1:-1]):
                        d = cc2[i + 2] - cc2[i]
                        Lh = float(np.hypot(*d)) or 1.0
                        nx, ny = -d[1] / Lh, d[0] / Lh
                        sgn = 1 if i % 2 else -1
                        x, y = p[0] + nx * sgn * (w / 2 + 1.0), p[1] + ny * sgn * (w / 2 + 1.0)
                        if not self.inside(x, y, 2):
                            continue
                        gz = float(max(self.ground(x, y), 0.0))
                        k.box(x, y, gz + 4.5, 0.22, 0.22, 9.0, "pole")
                        k.box(x - nx * sgn * 0.9, y - ny * sgn * 0.9, gz + 8.9, 1.9, 0.5, 0.25, lamp, math.degrees(math.atan2(ny, nx)))
                        counts["lamp"] += 2
        self.stats["transport"] = counts
        print(f"  {self.name}: transport {counts}", flush=True)

    def Wm_at(self, c):
        c = np.asarray(c)
        ix = np.clip(np.round((c[:, 0] + self.half) / self.sp).astype(int), 0, self.n - 1)
        iy = np.clip(np.round((c[:, 1] + self.half) / self.sp).astype(int), 0, self.n - 1)
        return self.Wm[iy, ix]

    terrain_rough = False

    # -- piers
    def build_piers(self, mat="pier", deck_z=3.2):
        n = 0
        for p, t in self.f["piers"]:
            for q in polys_of(p.intersection(sbox(-self.half, -self.half, self.half, self.half))):
                if q.area < 20:
                    continue
                for (cx, cy, sx, sy, yaw) in decompose(q, max_rects=10, min_res=2.0):
                    g = float(self.ground(cx, cy))
                    top = max(deck_z, g + 0.3)
                    z0 = min(g - 0.5, top - 1.2)
                    self.kit.box(cx, cy, (z0 + top) / 2, sx, sy, top - z0, mat, yaw)
                    n += 1
        self.stats["pier_blocks"] = n

    # -- trees
    def place_trees(self, groups, budget=10000, street=None):
        """groups: {name: (asset, scale_lo, scale_hi, nvar, weight)}; trees go into parks/forests by spacing,
        OSM tree nodes, and optional street rows (road classes -> spacing)."""
        if self.blocked is None:
            self.make_blocked()
        rng = self.rng
        xs, ys = [], []
        for p, (cat, spacing), t in self.f["parks"]:
            if spacing <= 0:
                continue
            q = p.intersection(sbox(-self.half, -self.half, self.half, self.half))
            if q.is_empty or q.area < 200:
                continue
            x0, y0, x1, y1 = q.bounds
            gx = np.arange(x0, x1, spacing)
            gy = np.arange(y0, y1, spacing)
            if len(gx) * len(gy) > 400000:
                continue
            X, Y = np.meshgrid(gx, gy)
            X = X.ravel() + rng.random(X.size) * spacing
            Y = Y.ravel() + rng.random(Y.size) * spacing
            ok = shapely.contains_xy(q, X, Y)
            xs.append(X[ok]); ys.append(Y[ok])
        if self.f["trees"]:
            a = np.array(self.f["trees"])
            xs.append(a[:, 0]); ys.append(a[:, 1])
        if street:
            for c, t in self.f["roads"]:
                sp_ = street.get(t.get("highway"))
                if not sp_ or t.get("bridge") or t.get("tunnel"):
                    continue
                w = ROAD_W[t["highway"]]
                cc, _ = resample_line(c, sp_)
                if len(cc) < 3:
                    continue
                d = np.gradient(cc, axis=0)
                ln = np.maximum(np.hypot(d[:, 0], d[:, 1]), 1e-6)
                nx, ny = -d[:, 1] / ln, d[:, 0] / ln
                for sgn in (-1, 1):
                    xs.append(cc[:, 0] + nx * sgn * (w / 2 + 2.5)); ys.append(cc[:, 1] + ny * sgn * (w / 2 + 2.5))
        if not xs:
            return 0
        X, Y = np.concatenate(xs), np.concatenate(ys)
        ok = self.inside(X, Y, 3) & self.is_free(X, Y, pad=1)
        if self.exclude:
            ex = unary_union(self.exclude)
            ok &= ~shapely.contains_xy(ex, X, Y)
        X, Y = X[ok], Y[ok]
        if len(X) > budget:
            sel = rng.permutation(len(X))[:budget]
            X, Y = X[sel], Y[sel]
        Z = self.ground(X, Y) - 0.25
        names = list(groups)
        wts = np.array([groups[nm][4] for nm in names], float)
        pick = rng.choice(len(names), size=len(X), p=wts / wts.sum())
        total = 0
        for gi, nm in enumerate(names):
            asset, lo, hi, nvar, _ = groups[nm][:5]
            cull = groups[nm][5] if len(groups[nm]) > 5 else [700, 1400]
            m = pick == gi
            if not m.any():
                continue
            yaw = rng.random(m.sum()) * 360
            s = lo + rng.random(m.sum()) * (hi - lo)
            var = rng.integers(0, max(1, nvar), m.sum())
            rows = [[round(float(a), 2), round(float(b), 2), round(float(c), 2), round(float(d), 1), 0.0, 0.0,
                     round(float(e), 2), int(v)] for a, b, c, d, e, v in zip(X[m], Y[m], Z[m], yaw, s, var)]
            self.scatter[nm] = {"asset": asset, "kind": "tree", "cull_m": cull, "items": rows}
            total += len(rows)
        self.stats["trees"] = total
        print(f"  {self.name}: {total} trees", flush=True)
        return total

    # -- gates
    def gate(self, x, y, z, yaw, w=5.0, h=5.0, color=None, pitch=0.0, agl=None):
        """Add a gate; z is absolute unless agl (meters above ground) is given."""
        if agl is not None:
            z = float(max(self.ground(x, y), 0.0)) + agl
        if color is None:
            color = len(self.gates) % 4
        self.gates.append(gate_row(x, y, z, yaw, w, h, color, pitch))

    def check_gates(self):
        from gen_map_data import gate_hits
        boxes = [b for b in self.kit.boxes]
        # cylinders as boxes for the overlap test
        for c in self.kit.cyl:
            if abs(c[5]) < 1:
                boxes.append([c[0], c[1], c[2], 2 * c[3], 2 * c[3], c[4], 0.0, "cyl"])
        arr = np.array([[b[0], b[1]] for b in boxes])
        ok, dropped = [], []
        for g in self.gates:
            placed = None
            for dz in (0.0, 2.0, -1.5, 4.0, 7.0):
                for dl in (0.0, 2.5, -2.5):
                    a = math.radians(g[3] + 90.0)
                    cand = list(g)
                    cand[0] = round(g[0] + math.cos(a) * dl, 2)
                    cand[1] = round(g[1] + math.sin(a) * dl, 2)
                    cand[2] = round(g[2] + dz, 2)
                    near = np.where(np.hypot(arr[:, 0] - cand[0], arr[:, 1] - cand[1]) < 400.0)[0]
                    sub = [boxes[i] for i in near]
                    gnd = float(max(self.ground(cand[0], cand[1]), 0.0))
                    if not g[4] and cand[2] - g[6] / 2 < gnd + 0.8:
                        continue
                    if not gate_hits(cand, sub):
                        placed = cand
                        break
                if placed:
                    break
            (ok if placed else dropped).append(placed or g)
        self.gates = ok
        self.stats["gates"] = len(ok)
        self.stats["gates_dropped"] = len(dropped)
        if dropped:
            print(f"  {self.name}: dropped {len(dropped)} blocked gates: {[d[:3] for d in dropped]}", flush=True)

    # -- output
    def dry_spawn(self, spawn, search=400.0):
        """Move the spawn to the nearest dry, unobstructed ground (never in water or inside a building)."""
        x, y, z, yaw = spawn

        def ok(px, py):
            if not self.inside(px, py, 50):
                return False
            ix, iy = int(round((px + self.half) / self.sp)), int(round((py + self.half) / self.sp))
            if self.Wm[max(iy - 1, 0):iy + 2, max(ix - 1, 0):ix + 2].any() or self.ground(px, py) < 0.4:
                return False
            return self.blocked is None or bool(np.all([self.is_free(px + dx, py + dy) for dx in (-3, 0, 3) for dy in (-3, 0, 3)]))

        if ok(x, y):
            return [x, y, float(self.ground(x, y)), yaw]
        for r in np.arange(4.0, search, 4.0):
            for a in np.linspace(0, 2 * np.pi, max(8, int(r)), endpoint=False):
                px, py = x + r * np.cos(a), y + r * np.sin(a)
                if ok(px, py):
                    print(f"  {self.name}: spawn moved {r:.0f} m to dry ground", flush=True)
                    return [float(px), float(py), float(self.ground(px, py)), yaw]
        return [x, y, max(float(self.ground(x, y)), 1.0), yaw]

    def save(self, data_dir, spawn, extra=None):
        """Write <city>.r16 / .json / _lu.bin.z in the LosAngeles real-city format (fpvmaps/realcity.py):
        boxes reference "texture@id" kit keys through box_materials, landuse vertex colours, procedural palms."""
        import zlib
        from gen_map_data import Terrain
        t = Terrain(self.name, self.n, self.sp, self.Z)
        lower = self.name.lower()

        def key(m):
            return m if m in GLOW_IDS else f"{MAT_TEX[m]}@{m}"

        names, index = [], {}
        boxes = []
        for b in self.kit.boxes:
            k = key(b[7])
            if k not in index:
                index[k] = len(names)
                names.append(k)
            boxes.append(b[:7] + [index[k]] + b[8:])
        cyls = [c[:7] + [key(c[7])] for c in self.kit.cyl]
        spawn = self.dry_spawn(spawn)
        layout = {
            "realcity": True, "box_materials": names, "landuse": f"{lower}_lu.bin.z",
            "spawn": [round(float(v), 2) for v in spawn], "water_z_m": 0.0, "hard_floor_z_m": round(t.zmin - 0.5, 2),
            "water_size_m": round(2 * self.half + 4000.0, 1),
            "scatter": self.scatter, "gates": self.gates, "arches": [], "boxes": boxes,
            "cylinders": cyls, "tubes": [], "spheres": [], "palms": self.kit.palms, "water_slabs": self.water_slabs,
            "box_cull": {"detail_max_dim": 3.0, "detail_m": 900, "small_max_h": 9.0, "small_max_area": 260,
                         "small_m": 4000},
            "stats": self.stats,
            "credits": ["Map data (c) OpenStreetMap contributors, ODbL 1.0 (openstreetmap.org/copyright)",
                        DEM_CREDIT.get(self.name, DEM_CREDIT["*"])],
        }
        if extra:
            layout.update(extra)
        # landuse vertex colours (white = urban pavement; 1-R grass, 1-G sand, 1-B dry tint)
        M = self.mask
        grass = np.clip(1.0 - np.abs(M - 1.0), 0, 1) + (M >= 4.5)
        sand = np.clip(1.0 - np.abs(M - 3.0), 0, 1)
        dry = np.where(M >= 4.5, 0.25, 0.0)
        grass, sand = ndimage.gaussian_filter(np.clip(grass, 0, 1), 0.6), ndimage.gaussian_filter(sand, 0.6)
        rgb = np.stack([1 - grass, 1 - sand, 1 - dry], -1)
        raw = np.clip(np.round(rgb * 255), 0, 255).astype(np.uint8).tobytes()
        with open(os.path.join(data_dir, f"{lower}_lu.bin.z"), "wb") as fh:
            fh.write(zlib.compress(raw, 9))
        import gen_map_data
        old = gen_map_data.DATA
        gen_map_data.DATA = data_dir
        try:
            t.save(layout)
        finally:
            gen_map_data.DATA = old
        return t, layout
