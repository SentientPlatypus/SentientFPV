"""Real-city maps from open data: USGS 3DEP / Copernicus DEM + OpenStreetMap, city-agnostic.

    python3 realcity.py fetch LosAngeles          # download DEM + OSM into the cache (not the repo)
    python3 realcity.py build LosAngeles [--preview DIR]

or through gen_map_data.py (`--only LosAngeles`). Each city is a module in mapgen/cities/ exporting
CONFIG plus optional hooks (terrain_edits, landmarks, gates). Output is the usual Tools/data/<city>.r16 +
<city>.json, plus <city>_lu.bin.z (zlib, n*n*3 uint8 landuse used as terrain vertex colours).

Coordinates: the map is a square of `real_size_km` around `center` (lat, lon), equirectangular around the
centre, scaled by `scale_h` horizontally and `scale_v` vertically. Unreal metres: x = east, y = south, z up
(north is up in the top-down previews and in the editor's top view).

Raw downloads go to $FPV_REALCITY_CACHE (default ~/.cache/sentientfpv-realcity/<city>/). Licenses:
OSM data (c) OpenStreetMap contributors, ODbL 1.0; USGS 3DEP is public domain; Copernicus GLO-30 is
(c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the
European Union and ESA. See Tools/data/CREDITS_realcity.md.
"""
import gzip
import json
import math
import os
import re
import sys
import time
import urllib.parse
import urllib.request
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import gen_map_data as G  # noqa: E402  (Terrain, items, gate helpers, DATA)

UA = "SentientFPV-mapgen/1.0 (github.com/SentientPlatypus/SentientFPV)"
OVERPASS = ["https://maps.mail.ru/osm/tools/overpass/api/interpreter",
            "https://overpass.kumi.systems/api/interpreter",
            "https://overpass-api.de/api/interpreter"]

# ============================================================================= config / projection


def city_module(name):
    from cities import CITIES
    for k, mod in CITIES.items():
        if k.lower() == name.lower():
            return k, mod
    raise SystemExit(f"unknown city {name}; known: {sorted(CITIES)}")


def cache_dir(name):
    root = os.environ.get("FPV_REALCITY_CACHE", os.path.join(os.path.expanduser("~"), ".cache", "sentientfpv-realcity"))
    d = os.path.join(root, name)
    os.makedirs(os.path.join(d, "osm"), exist_ok=True)
    return d


class Proj:
    """lat/lon <-> Unreal metres (x east, y south) for a square map around cfg['center']."""

    def __init__(self, cfg):
        self.lat0, self.lon0 = cfg["center"]
        self.sh = float(cfg["scale_h"])
        self.real = float(cfg["real_size_km"]) * 1000.0
        self.kx = 111320.0 * math.cos(math.radians(self.lat0))
        self.ky = 110574.0
        self.size = self.real * self.sh

    def xy(self, lat, lon):
        lat = np.asarray(lat, dtype=np.float64)
        lon = np.asarray(lon, dtype=np.float64)
        return (lon - self.lon0) * self.kx * self.sh, -(lat - self.lat0) * self.ky * self.sh

    def ll(self, x, y):
        x = np.asarray(x, dtype=np.float64)
        y = np.asarray(y, dtype=np.float64)
        return self.lat0 - y / self.sh / self.ky, self.lon0 + x / self.sh / self.kx

    def bbox(self, margin=0.02):
        """(south, west, north, east) in degrees, with a fractional margin."""
        h = self.real / 2 * (1 + margin)
        return (self.lat0 - h / self.ky, self.lon0 - h / self.kx, self.lat0 + h / self.ky, self.lon0 + h / self.kx)


# ============================================================================= fetch


def _http(url, data=None, timeout=400):
    req = urllib.request.Request(url, data=data, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def overpass(query, path, tries=8):
    if os.path.exists(path):
        return True
    for attempt in range(tries):
        url = OVERPASS[attempt % len(OVERPASS)]
        try:
            body = _http(url, urllib.parse.urlencode({"data": query}).encode())
            if not body.lstrip().startswith(b"{"):
                raise RuntimeError(body[:120])
            j = json.loads(body)
            if "error" in str(j.get("remark", "")).lower():
                raise RuntimeError(j["remark"])
            with gzip.open(path + ".tmp", "wb") as f:
                f.write(body)
            os.replace(path + ".tmp", path)
            print("  osm", os.path.basename(path), f"{len(body) / 1e6:.1f} MB", flush=True)
            return True
        except Exception as e:  # noqa: BLE001
            print("  retry", os.path.basename(path), url, str(e)[:160], flush=True)
            time.sleep(10 + 10 * attempt)
    return False


FEATURE_QUERY = """[out:json][timeout:380][bbox:{s},{w},{n},{e}];
(way["highway"~"^(motorway|motorway_link|trunk|trunk_link|primary|primary_link|secondary|tertiary)$"];
 way["waterway"~"^(river|canal|stream)$"];way["natural"~"^(water|beach|coastline|wood|scrub)$"];
 way["leisure"~"^(park|golf_course|pitch|stadium|marina)$"];way["landuse"~"^(grass|forest|cemetery|commercial|retail|industrial|residential|railway)$"];
 way["man_made"~"^(pier|breakwater|groyne|tower|water_tower)$"];way["power"="line"];node["power"="tower"];
 way["railway"~"^(rail|light_rail|subway)$"];way["aeroway"~"^(runway|taxiway|apron)$"];
 relation["leisure"="park"];relation["natural"="water"];relation["landuse"];relation["natural"="wood"];);
out tags geom qt;"""


def building_tiles(proj, step=0.034):
    s, w, n, e = proj.bbox()
    out = []
    lat = s
    while lat < n - 1e-9:
        lon = w
        while lon < e - 1e-9:
            out.append((lat, lon, min(lat + step, n), min(lon + step, e)))
            lon += step
        lat += step
    return out


def fetch_dem(cfg, proj, cdir):
    path = os.path.join(cdir, "dem.tif")
    if os.path.exists(path):
        return path
    s, w, n, e = proj.bbox(0.04)
    src = cfg.get("dem", "3dep")
    if src == "3dep":
        # USGS 3DEP seamless DEM (1/3 arc-second where available), public domain
        px = int(min(4000, max(1024, proj.real * 1.08 / 10.0)))
        url = ("https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage?"
               f"bbox={w},{s},{e},{n}&bboxSR=4326&imageSR=4326&size={px},{px}&format=tiff&pixelType=F32"
               "&noDataInterpretation=esriNoDataMatchAny&interpolation=RSP_BilinearInterpolation&f=image")
        body = _http(url, timeout=600)
        with open(path, "wb") as f:
            f.write(body)
    elif src == "copernicus":
        # Copernicus GLO-30 DSM, 1x1 degree COG tiles on AWS open data; mosaicked with rasterio
        import rasterio
        from rasterio.merge import merge
        tiles = []
        for la in range(int(math.floor(s)), int(math.floor(n)) + 1):
            for lo in range(int(math.floor(w)), int(math.floor(e)) + 1):
                ns = f"{'N' if la >= 0 else 'S'}{abs(la):02d}_00"
                ew = f"{'E' if lo >= 0 else 'W'}{abs(lo):03d}_00"
                nm = f"Copernicus_DSM_COG_10_{ns}_{ew}_DEM"
                tiles.append(f"/vsicurl/https://copernicus-dem-30m.s3.amazonaws.com/{nm}/{nm}.tif")
        srcs = []
        for t in tiles:
            try:
                srcs.append(rasterio.open(t))
            except Exception:  # noqa: BLE001  (ocean tiles do not exist)
                print("  (no DEM tile)", t)
        arr, tr = merge(srcs, bounds=(w, s, e, n))
        prof = srcs[0].profile
        prof.update(height=arr.shape[1], width=arr.shape[2], transform=tr, driver="GTiff", count=1, compress="deflate")
        with rasterio.open(path, "w", **prof) as dst:
            dst.write(arr[0], 1)
    else:
        raise SystemExit(f"unknown dem source {src}")
    print("  dem", path)
    return path


def fetch(name):
    name, mod = city_module(name)
    cfg = mod.CONFIG
    proj = Proj(cfg)
    cdir = cache_dir(name)
    fetch_dem(cfg, proj, cdir)
    s, w, n, e = proj.bbox()
    overpass(FEATURE_QUERY.format(s=s, w=w, n=n, e=e), os.path.join(cdir, "osm", "features.json.gz"))
    for i, (a, b, c, d) in enumerate(building_tiles(proj)):
        bb = f"{a:.4f},{b:.4f},{c:.4f},{d:.4f}"
        q = (f'[out:json][timeout:380];(way["building"]({bb});relation["building"]({bb});'
             f'way["building:part"]({bb}););out tags geom qt;')
        overpass(q, os.path.join(cdir, "osm", f"b_{i:03d}.json.gz"))
    print("fetched", name, "->", cdir)


# ============================================================================= OSM parsing


def _num(v):
    if v is None:
        return None
    s = str(v).split(";")[0].strip().lower().replace(",", ".")
    m = re.match(r"^(-?\d+(?:\.\d+)?)\s*(m|ft|')?", s)
    if not m:
        return None
    x = float(m.group(1))
    if m.group(2) in ("ft", "'"):
        x *= 0.3048
    return x


def _ring(geom, proj):
    lat = np.array([p["lat"] for p in geom if p])
    lon = np.array([p["lon"] for p in geom if p])
    x, y = proj.xy(lat, lon)
    return np.stack([x, y], 1)


def _relation_rings(el, proj, role="outer"):
    segs = [m.get("geometry") for m in el.get("members", []) if m.get("role") == role and m.get("geometry")]
    rings, cur = [], []
    for g in segs:
        pts = [(p["lat"], p["lon"]) for p in g if p]
        if not pts:
            continue
        if pts[0] == pts[-1] and not cur:
            rings.append(pts)
            continue
        if cur and cur[-1] != pts[0]:
            if cur[-1] == pts[-1]:
                pts = pts[::-1]
        cur.extend(pts if not cur else pts[1:])
        if cur[0] == cur[-1]:
            rings.append(cur)
            cur = []
    if len(cur) > 3:
        rings.append(cur)
    out = []
    for r in rings:
        a = np.array(r)
        x, y = proj.xy(a[:, 0], a[:, 1])
        out.append(np.stack([x, y], 1))
    return out


class OSM:
    def __init__(self, cdir, proj):
        self.proj = proj
        half = proj.size / 2 + 50
        self.buildings, self.parts = [], []
        seen = set()
        files = sorted(f for f in os.listdir(os.path.join(cdir, "osm")) if f.startswith("b_") and f.endswith(".gz"))
        for fn in files:
            with gzip.open(os.path.join(cdir, "osm", fn)) as f:
                els = json.load(f)["elements"]
            for el in els:
                key = (el["type"], el["id"])
                if key in seen:
                    continue
                seen.add(key)
                t = el.get("tags", {})
                if el["type"] == "way":
                    if len(el.get("geometry", [])) < 4:
                        continue
                    rings = [_ring(el["geometry"], proj)]
                else:
                    rings = _relation_rings(el, proj)
                for r in rings:
                    if len(r) < 4:
                        continue
                    c = r.mean(0)
                    if abs(c[0]) > half or abs(c[1]) > half:
                        continue
                    (self.parts if "building:part" in t and "building" not in t else self.buildings).append((r, t))
        with gzip.open(os.path.join(cdir, "osm", "features.json.gz")) as f:
            self.features = json.load(f)["elements"]
        print(f"  osm: {len(self.buildings)} buildings, {len(self.parts)} parts, {len(self.features)} features")

    def ways(self, pred):
        for el in self.features:
            if el["type"] == "way" and el.get("geometry") and pred(el.get("tags", {})):
                yield _ring(el["geometry"], self.proj), el.get("tags", {}), el["id"]

    def areas(self, pred):
        for el in self.features:
            t = el.get("tags", {})
            if not pred(t):
                continue
            if el["type"] == "way" and el.get("geometry") and len(el["geometry"]) >= 4:
                g = el["geometry"]
                if g[0] == g[-1]:
                    yield _ring(g, self.proj), t
            elif el["type"] == "relation":
                for r in _relation_rings(el, self.proj):
                    yield r, t

    def nodes(self, pred):
        for el in self.features:
            if el["type"] == "node" and pred(el.get("tags", {})):
                x, y = self.proj.xy(el["lat"], el["lon"])
                yield float(x), float(y), el.get("tags", {})


# ============================================================================= small geometry helpers


def rect_of(poly):
    """Oriented rectangle (cx, cy, sx, sy, yaw_deg) of a shapely rectangle polygon."""
    c = np.asarray(poly.exterior.coords)[:4]
    e0 = c[1] - c[0]
    e1 = c[2] - c[1]
    l0, l1 = float(np.hypot(*e0)), float(np.hypot(*e1))
    cx, cy = c.mean(0)
    if l0 >= l1:
        yaw = math.degrees(math.atan2(e0[1], e0[0]))
        return float(cx), float(cy), l0, l1, yaw
    yaw = math.degrees(math.atan2(e1[1], e1[0]))
    return float(cx), float(cy), l1, l0, yaw


def polyline_resample(pts, step):
    pts = np.asarray(pts, dtype=np.float64)
    if len(pts) < 2:
        return pts
    d = np.hypot(*np.diff(pts, axis=0).T)
    s = np.concatenate([[0], np.cumsum(d)])
    if s[-1] < 1e-6:
        return pts[:1]
    n = max(2, int(math.ceil(s[-1] / step)) + 1)
    t = np.linspace(0, s[-1], n)
    return np.stack([np.interp(t, s, pts[:, 0]), np.interp(t, s, pts[:, 1])], 1)


def split_long(pts, max_len):
    """Polyline with its own vertices, long segments subdivided (so decks can follow the terrain)."""
    out = [pts[0]]
    for a, b in zip(pts[:-1], pts[1:]):
        L = float(np.hypot(*(b - a)))
        k = int(math.ceil(L / max_len)) if L > max_len else 1
        for i in range(1, k + 1):
            out.append(a + (b - a) * i / k)
    out = np.array(out)
    keep = np.concatenate([[True], np.hypot(*np.diff(out, axis=0).T) > 0.5])
    return out[keep]


def clip_polyline(pts, half):
    """Keep runs of a polyline inside the square |x|,|y| < half (split where it leaves)."""
    inside = (np.abs(pts[:, 0]) < half) & (np.abs(pts[:, 1]) < half)
    runs, cur = [], []
    for p, ok in zip(pts, inside):
        if ok:
            cur.append(p)
        elif cur:
            runs.append(np.array(cur))
            cur = []
    if cur:
        runs.append(np.array(cur))
    return [r for r in runs if len(r) >= 2]


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def stable_hash(*a):
    h = 2166136261
    for v in a:
        for ch in str(v):
            h = ((h ^ ord(ch)) * 16777619) & 0xFFFFFFFF
    return h / 4294967295.0


# 5x7 pixel font for signs and billboards (rows top to bottom)
FONT = {
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "E": ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "I": ["11111", "00100", "00100", "00100", "00100", "00100", "11111"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "N": ["10001", "11001", "10101", "10101", "10011", "10001", "10001"],
    "O": ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    "P": ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "S": ["01111", "10000", "10000", "01110", "00001", "00001", "11110"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "V": ["10001", "10001", "10001", "10001", "10001", "01010", "00100"],
    " ": ["00000"] * 7,
}


# ============================================================================= the build


class City:
    """Everything generated for one city. Boxes: [cx, cy, cz, sx, sy, sz, yaw, mat, pitch?, roll?] (metres)."""

    def __init__(self, name, mod):
        self.name, self.mod = name, mod
        self.cfg = mod.CONFIG
        self.proj = Proj(self.cfg)
        self.rng = np.random.default_rng(self.cfg.get("seed", 1234))
        self.n = int(self.cfg["grid"])
        self.size = self.proj.size
        self.sp = self.size / (self.n - 1)
        self.half = self.size / 2
        self.sv = float(self.cfg["scale_v"])
        self.boxes, self.cyl, self.spheres, self.palms = [], [], [], []
        self.water_slabs, self.gates, self.notes = [], [], []
        self.scatter = {}
        self.stats = {}
        self.focus = {}            # named points (UE x, y) for gates / spawn
        self.no_pilings = []       # (x, y, r) circles where pier pilings are skipped (gate lanes)
        self.towers = []           # (x, y, base_z, top_z, hx, hy, yaw) of tall buildings, for gates
        self.bridges = []          # elevated deck samples for underpass gates: (x, y, deck_bottom, ground, yaw, width)

    # -- emit
    def box(self, cx, cy, cz, sx, sy, sz, mat, yaw=0.0, pitch=0.0, roll=0.0):
        r = [round(float(cx), 1), round(float(cy), 1), round(float(cz), 2), round(float(sx), 2), round(float(sy), 2),
             round(float(sz), 2), round(float(yaw), 1), mat]
        if pitch or roll:
            r.append(round(float(pitch), 2))
        if roll:
            r.append(round(float(roll), 2))
        self.boxes.append(r)

    def cylinder(self, cx, cy, cz, r, h, mat, pitch=0.0, yaw=0.0):
        self.cyl.append([round(float(cx), 2), round(float(cy), 2), round(float(cz), 2), round(float(r), 3),
                         round(float(h), 2), round(float(pitch), 2), round(float(yaw), 2), mat])

    def cable(self, a, b, r, mat):
        x0, y0, z0 = a
        x1, y1, z1 = b
        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        L = math.sqrt(dx * dx + dy * dy + dz * dz)
        if L < 1e-3:
            return
        # cylinder axis is local Z; FRotator(pitch, yaw) tips Z towards -X, hence yaw + 180 (as cable_cyl)
        pitch = math.degrees(math.atan2(math.hypot(dx, dy), dz))
        yaw = math.degrees(math.atan2(dy, dx)) + 180.0
        self.cylinder((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, r, L, mat, pitch, yaw)

    def beam(self, a, b, w, t, mat):
        """Box spanning two 3D points (local x along a->b)."""
        x0, y0, z0 = a
        x1, y1, z1 = b
        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        L = math.sqrt(dx * dx + dy * dy + dz * dz)
        if L < 1e-3:
            return
        yaw = math.degrees(math.atan2(dy, dx))
        pitch = math.degrees(math.atan2(dz, math.hypot(dx, dy)))
        self.box((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2, L, w, t, mat, yaw, pitch)

    def sphere(self, cx, cy, cz, r, mat):
        self.spheres.append([round(float(cx), 2), round(float(cy), 2), round(float(cz), 2), round(float(r), 2), mat])

    def text(self, s, x, y, z_bottom, yaw, height, depth, mat):
        """Pixel-font text standing upright, its front facing `yaw`. Reads left-to-right for a viewer in front
        (viewer's right = yaw - 90 with Unreal's clockwise-from-east yaw). Returns the letters' (x, y) centres."""
        cell = height / 7.0
        right = (math.cos(math.radians(yaw - 90)), math.sin(math.radians(yaw - 90)))
        adv = 6 * cell
        total = adv * len(s) - cell
        centres = []
        for li, ch in enumerate(s.upper()):
            glyph = FONT.get(ch, FONT[" "])
            u0 = -total / 2 + li * adv
            centres.append((x + right[0] * (u0 + 2.5 * cell), y + right[1] * (u0 + 2.5 * cell)))
            for row, bits in enumerate(glyph):
                zc = z_bottom + (6 - row + 0.5) * cell
                col = 0
                while col < 5:
                    if bits[col] == "1":
                        c0 = col
                        while col < 5 and bits[col] == "1":
                            col += 1
                        u = u0 + (c0 + col) / 2 * cell
                        self.box(x + right[0] * u, y + right[1] * u, zc, depth, (col - c0) * cell + 0.02, cell + 0.02,
                                 mat, yaw)
                    else:
                        col += 1
        return centres

    # -- grid helpers
    def grid_xy(self):
        c = np.arange(self.n) * self.sp - self.half
        return np.meshgrid(c, c)

    def to_px(self, x, y, res):
        """World -> pixel coords of a raster with `res` pixels across the map."""
        k = res / self.size
        return (np.asarray(x) + self.half) * k, (np.asarray(y) + self.half) * k

    def ground(self, x, y):
        return self.terr.height(x, y)

    def inside(self, x, y, margin=0.0):
        return (np.abs(x) < self.half - margin) & (np.abs(y) < self.half - margin)


# ----------------------------------------------------------------------------- terrain


def load_dem(c, path):
    import rasterio
    from scipy.ndimage import map_coordinates
    X, Y = c.grid_xy()
    lat, lon = c.proj.ll(X, Y)
    with rasterio.open(path) as r:
        a = r.read(1).astype(np.float64)
        nod = r.nodata
        inv = ~r.transform
        col, row = inv * (lon.ravel(), lat.ravel())
    if nod is not None:
        a[a == nod] = np.nan
    a[(a < -500) | (a > 9000)] = np.nan
    a = np.where(np.isnan(a), 0.0, a)
    h = map_coordinates(a, [np.asarray(row) - 0.5, np.asarray(col) - 0.5], order=1, mode="nearest")
    return h.reshape(X.shape)


def ocean_and_bathymetry(c, h_real):
    """Sea = low cells connected to the map border; depth grows with distance from the coast."""
    from scipy.ndimage import binary_opening, distance_transform_edt, label
    oc = c.cfg.get("ocean")
    if not oc:
        return h_real, np.zeros(h_real.shape, bool)
    low = h_real < oc.get("sea_level_cut_m", 0.6)
    lab, nl = label(low)
    border = set(np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))) - {0}
    sizes = np.bincount(lab.ravel())
    keep = [i for i in border if sizes[i] > oc.get("min_cells", 4000)]
    sea = np.isin(lab, keep)
    sea = binary_opening(sea, iterations=1) | (sea & (h_real < -1))
    d_real = distance_transform_edt(sea) * (c.sp / c.proj.sh)
    depth = np.minimum(oc.get("shore_depth_m", 1.5) + d_real * oc.get("shelf_slope", 0.01), oc.get("max_depth_m", 60.0))
    h = np.where(sea, -depth, np.maximum(h_real, 0.3))
    return h, sea


def carve_channels(c, h, osm):
    """Concrete flood channels (LA River style): trapezoid carved into the terrain + concrete panels + low-flow water."""
    from scipy.spatial import cKDTree
    X, Y = c.grid_xy()
    for ch in c.cfg.get("channels", []):
        lines = []
        for pts, t, _ in osm.ways(lambda t, ch=ch: t.get("name") == ch["name"] and t.get("waterway") in ch.get("waterway", ("river", "stream", "canal"))):
            if t.get("tunnel") or t.get("covered") == "yes":
                continue
            for run in clip_polyline(pts, c.half - 5):
                lines.append(polyline_resample(run, 4.0))
        if not lines:
            c.notes.append(f"channel {ch['name']}: not found in OSM")
            continue
        sh = c.proj.sh
        bot, top = ch["bottom_m"] * sh / 2, ch["top_m"] * sh / 2
        depth = ch["depth_m"] * c.sv
        pts = np.concatenate(lines)
        tree = cKDTree(pts)
        cells = np.stack([X.ravel(), Y.ravel()], 1)
        d, idx = tree.query(cells, distance_upper_bound=top + c.sp * 1.5)
        hit = np.isfinite(d)
        # bed elevation along the line: smoothed ground at the centreline, minus depth
        from scipy.ndimage import map_coordinates, uniform_filter1d
        gx = (pts[:, 0] + c.half) / c.sp
        gy = (pts[:, 1] + c.half) / c.sp
        g_line = map_coordinates(h, [gy, gx], order=1, mode="nearest")
        bed = np.empty_like(g_line)
        o = 0
        for ln in lines:
            seg = g_line[o:o + len(ln)]
            seg = uniform_filter1d(seg, size=min(len(seg), 75), mode="nearest")
            bed[o:o + len(ln)] = seg - depth
            o += len(ln)
        flat = h.ravel().copy()
        dd = d[hit]
        bz = bed[idx[hit]]
        prof = bz + np.clip((dd - bot) / max(top - bot, 1e-3), 0, 1) * depth - 0.6
        flat[hit] = np.minimum(flat[hit], prof)
        h[:] = flat.reshape(h.shape)
        c.channels = getattr(c, "channels", []) + [(ch, lines, bed, bot, top, depth)]
        c.focus.setdefault("channel_" + ch["name"], lines)
    return h


def emit_channels(c):
    """Concrete panels and water once the terrain exists (bed heights already decided in carve_channels)."""
    mat = c.cfg["mat"]["channel"]
    for ch, lines, bed, bot, top, depth in getattr(c, "channels", []):
        o = 0
        slope = math.degrees(math.atan2(depth, top - bot))
        wall_w = math.hypot(depth, top - bot)
        for ln in lines:
            b = bed[o:o + len(ln)]
            o += len(ln)
            step = 4
            for i in range(0, len(ln) - step, step):
                j = i + step
                (x0, y0), (x1, y1) = ln[i], ln[j]
                L = math.hypot(x1 - x0, y1 - y0)
                if L < 0.5:
                    continue
                yaw = math.degrees(math.atan2(y1 - y0, x1 - x0))
                pitch = math.degrees(math.atan2(b[j] - b[i], L))
                cx, cy, zb = (x0 + x1) / 2, (y0 + y1) / 2, (b[i] + b[j]) / 2
                nx, ny = -math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
                c.box(cx, cy, zb - 0.25, L + 0.6, 2 * bot + 0.4, 0.5, mat, yaw, pitch)
                for side in (-1, 1):
                    off = (bot + top) / 2 * side
                    roll = -slope * side
                    c.box(cx + nx * off, cy + ny * off, zb + depth / 2 - 0.15, L + 0.6, wall_w, 0.45, mat, yaw, pitch, roll)
                if ch.get("water", True):
                    c.water_slabs.append([round(cx, 2), round(cy, 2), round(zb + 0.25, 2), round(L + 0.8, 2),
                                          round(min(2 * bot - 2, ch.get("lowflow_m", 10) * c.proj.sh), 2), round(yaw, 1)])


def landuse_grid(c, osm, sea):
    """uint8 n x n x 3, 255 = urban default. R: 0 = grass, G: 0 = sand, B: 0 = dry chaparral."""
    from PIL import Image, ImageDraw
    from scipy.ndimage import gaussian_filter
    n = c.n

    def raster(pred, extra=None):
        im = Image.new("L", (n, n), 0)
        dr = ImageDraw.Draw(im)
        for ring, t in osm.areas(pred):
            px, py = c.to_px(ring[:, 0], ring[:, 1], n - 1)
            if len(px) >= 3:
                dr.polygon(list(zip(px.tolist(), py.tolist())), fill=255)
        return np.asarray(im) > 0

    grass = raster(lambda t: t.get("leisure") in ("park", "golf_course", "pitch") or
                   t.get("landuse") in ("grass", "cemetery", "forest") or t.get("natural") == "wood")
    sand = raster(lambda t: t.get("natural") == "beach")
    scrub = raster(lambda t: t.get("natural") == "scrub")
    urban = raster(lambda t: t.get("landuse") in ("residential", "commercial", "retail", "industrial"))
    sl = c.terr.slope_deg
    h_real = c.terr.h / c.sv
    hills = (sl > c.cfg.get("dry_slope_deg", 16)) | (h_real > c.cfg.get("dry_above_m", 300))
    dry = scrub | ((grass | ~urban) & hills)
    grass = grass & ~dry
    # beaches: also low, flat land right next to the sea
    from scipy.ndimage import binary_dilation
    near_sea = binary_dilation(sea, iterations=int(max(1, 60 / c.sp))) & ~sea & (h_real < 8) & (sl < 6)
    sand = (sand | near_sea) & ~sea
    lu = np.full((n, n, 3), 255, np.float32)
    lu[..., 0] -= 255 * gaussian_filter(grass.astype(np.float32), 0.7)
    lu[..., 1] -= 255 * gaussian_filter(sand.astype(np.float32), 0.7)
    lu[..., 2] -= 255 * gaussian_filter(dry.astype(np.float32), 0.9)
    lu[sea] = (255, 0, 255)  # sea floor reads as sand
    c.lu_masks = {"grass": grass, "sand": sand, "dry": dry, "urban": urban}
    return np.clip(lu, 0, 255).astype(np.uint8)


# ----------------------------------------------------------------------------- obstacle mask (for scatter)


class Mask:
    def __init__(self, c, res_m=2.0):
        from PIL import Image, ImageDraw
        self.c = c
        self.res = int(c.size / res_m)
        self.im = Image.new("L", (self.res, self.res), 0)
        self.dr = ImageDraw.Draw(self.im)
        self.arr = None

    def rect(self, cx, cy, sx, sy, yaw, pad=0.0):
        a = math.radians(yaw)
        ca, sa = math.cos(a), math.sin(a)
        hx, hy = sx / 2 + pad, sy / 2 + pad
        pts = [(cx + dx * ca - dy * sa, cy + dx * sa + dy * ca) for dx, dy in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))]
        px, py = self.c.to_px([p[0] for p in pts], [p[1] for p in pts], self.res)
        self.dr.polygon(list(zip(px.tolist(), py.tolist())), fill=255)
        self.arr = None

    def free(self, x, y):
        if self.arr is None:
            self.arr = np.asarray(self.im) > 0
        px, py = self.c.to_px(x, y, self.res)
        px = np.clip(px.astype(int), 0, self.res - 1)
        py = np.clip(py.astype(int), 0, self.res - 1)
        return ~self.arr[py, px]


# ----------------------------------------------------------------------------- buildings

HOUSE = {"house", "detached", "residential", "semidetached_house", "bungalow", "terrace", "garage", "garages", "shed",
         "carport", "hut", "cabin", "static_caravan"}


def building_height_real(t, area_real):
    h = _num(t.get("height"))
    if h is None:
        lv = _num(t.get("building:levels"))
        if lv is not None:
            h = lv * 3.4 + 1.0
    if h is None:
        b = t.get("building", "yes")
        h = {"house": 6.0, "detached": 6.0, "residential": 7.0, "garage": 3.2, "garages": 3.2, "shed": 3.0,
             "apartments": 12.0, "commercial": 9.0, "retail": 6.5, "industrial": 9.0, "warehouse": 10.0,
             "office": 18.0, "hotel": 20.0, "school": 9.0, "church": 14.0, "hospital": 25.0,
             "parking": 12.0}.get(b, 7.0 if area_real < 600 else 10.0)
    mh = _num(t.get("min_height"))
    if mh is None:
        ml = _num(t.get("building:min_level"))
        mh = ml * 3.4 if ml is not None else 0.0
    return float(np.clip(h, 2.5, 500.0)), float(max(0.0, min(mh, h - 1.0)))


def emit_buildings(c, osm, mask):
    import shapely
    from shapely.geometry import box as sbox
    from shapely import affinity
    cfg = c.cfg
    M = cfg["mat"]
    sh, sv = c.proj.sh, c.sv
    excl = getattr(c, "exclude", [])

    polys, tags = [], []
    for ring, t in osm.buildings:
        polys.append(ring)
        tags.append(t)
    parts = [(r, t) for r, t in osm.parts if _num(t.get("height")) or _num(t.get("building:levels"))]
    geoms = np.array([shapely.Polygon(p) for p in polys], dtype=object)
    geoms = shapely.make_valid(geoms)
    area = shapely.area(geoms)
    # outlines replaced by their parts (tiered towers)
    replaced = np.zeros(len(polys), bool)
    part_geoms = []
    if parts:
        pg = shapely.make_valid(np.array([shapely.Polygon(r) for r, _ in parts], dtype=object))
        tree = shapely.STRtree(geoms)
        cen = shapely.centroid(pg)
        pi, oi = tree.query(cen, predicate="within")
        owner = {}
        for p_, o_ in zip(pi, oi):
            owner.setdefault(p_, o_)
        for p_, o_ in owner.items():
            replaced[o_] = True
            part_geoms.append((pg[p_], parts[p_][1]))
    items = []   # (geom, tags, h_real, min_h_real, area_real, is_part)
    for g, t, a, rep in zip(geoms, tags, area, replaced):
        if rep or a <= 0:
            continue
        ar = a / (sh * sh)
        if ar < cfg.get("min_building_m2", 25):
            continue
        h, mh = building_height_real(t, ar)
        items.append((g, t, h, mh, ar, False))
    for g, t in part_geoms:
        a = g.area
        ar = a / (sh * sh)
        if ar < 4:
            continue
        h, mh = building_height_real(t, ar)
        items.append((g, t, h, mh, ar, True))
    # budget: keep everything big or tall; drop the smallest low buildings first
    budget = cfg.get("max_buildings", 250000)
    if len(items) > budget:
        big = [it for it in items if it[2] >= 12 or it[4] >= 400 or it[5]]
        small = [it for it in items if not (it[2] >= 12 or it[4] >= 400 or it[5])]
        small.sort(key=lambda it: -it[4])
        dropped = len(items) - budget
        items = big + small[: max(0, budget - len(big))]
        c.notes.append(f"building budget {budget}: dropped {dropped} smallest low-rise footprints")
    c.stats["buildings"] = len(items)

    tall_h = cfg.get("tower_m", 60.0)
    glass = M["glass"]
    n_win = 0
    for gi, (g, t, h, mh, ar, is_part) in enumerate(items):
        if g.geom_type != "Polygon":
            g = max(getattr(g, "geoms", [g]), key=lambda q: q.area) if hasattr(g, "geoms") else g
            if g.geom_type != "Polygon" or g.area <= 0:
                continue
        gc = g.centroid
        if any((gc.x - ex) ** 2 + (gc.y - ey) ** 2 < er * er for ex, ey, er in excl):
            continue
        hsh = stable_hash(gi, round(gc.x, 1))
        btype = t.get("building", t.get("building:part", "yes"))
        H = h * sv
        mH = mh * sv
        ring = np.asarray(g.exterior.coords)
        zs = c.ground(ring[:, 0], ring[:, 1])
        base = float(zs.min()) - 0.4
        is_parking = btype == "parking" or t.get("parking") == "multi-storey" or t.get("amenity") == "parking"
        # pieces: oriented rectangles (round towers -> cylinders)
        perim = g.length
        circ = 4 * math.pi * g.area / max(perim * perim, 1e-6)
        if circ > 0.86 and len(ring) > 14 and ar > 300:
            r_ = math.sqrt(g.area / math.pi)
            mat = glass if h >= tall_h * 0.6 else M["office"][0]
            c.cylinder(g.centroid.x, g.centroid.y, base + mH + (H - mH) / 2, r_, H - mH, mat)
            mask.rect(g.centroid.x, g.centroid.y, 2 * r_, 2 * r_, 0)
            if h >= tall_h:
                c.towers.append((g.centroid.x, g.centroid.y, base, base + H, r_, r_, 0.0, gi))
                for zl in np.arange(base + 4 * 3.4 * sv, base + H - 2, 4 * 3.4 * sv):
                    c.cylinder(g.centroid.x, g.centroid.y, zl, r_ + 0.25, 0.35, M["trim"])
            continue
        rects = []
        mrr = g.minimum_rotated_rectangle
        fill = g.area / max(mrr.area, 1e-6)
        if fill < 0.72 and ar > 500:
            cx, cy, sx, sy, yaw = rect_of(mrr)
            # split along the long side into 2..4 slabs, each slab's own oriented rectangle
            k = 2 if ar < 3000 else 4
            for i in range(k):
                u0 = -sx / 2 + sx * i / k
                slab = sbox(u0, -sy, u0 + sx / k, sy)
                slab = affinity.translate(affinity.rotate(slab, yaw, origin=(0, 0)), cx, cy)
                q = g.intersection(slab)
                for qq in getattr(q, "geoms", [q]):
                    if qq.geom_type == "Polygon" and qq.area > 4:
                        rects.append(rect_of(qq.minimum_rotated_rectangle))
        if not rects:
            rects = [rect_of(mrr)]
        house = btype in HOUSE and h < 12
        # material
        if is_parking:
            mat = M["parking"]
        elif house:
            mat = M["house"][int(hsh * len(M["house"]))]
        elif h >= tall_h:
            mat = glass if hsh < cfg.get("glass_share", 0.55) else M["tower"][int(hsh * 997) % len(M["tower"])]
        elif btype in ("industrial", "warehouse", "manufacture", "hangar"):
            mat = M["industrial"][int(hsh * len(M["industrial"]))]
        else:
            mat = M["office"][int(hsh * len(M["office"]))]
        for (cx, cy, sx, sy, yaw) in rects:
            if sx < 0.6 or sy < 0.6:
                continue
            mask.rect(cx, cy, sx, sy, yaw, pad=0.8)
            if is_parking and H > 4 and sx * sy > 120:
                parking_structure(c, cx, cy, sx, sy, yaw, base, H)
                continue
            c.box(cx, cy, base + mH + (H - mH) / 2, sx, sy, H - mH, mat, yaw)
            top = base + H
            if house and hsh < cfg.get("tile_roof_share", 0.4) and sx * sy > 20:
                # terracotta tile cap with eaves (reads as Spanish tile roofs from the air; one instance per house)
                c.box(cx, cy, top + 0.18, sx + 0.6, sy + 0.6, 0.36, M["roof_tile"], yaw)
            elif not house and sx * sy > 400 and H < 40 and hsh > 0.45:
                # rooftop clutter: AC units, a stair/elevator box
                for k_ in range(1 + int(hsh * 2.2)):
                    u = (stable_hash(gi, k_, 1) - 0.5) * (sx - 4)
                    v = (stable_hash(gi, k_, 2) - 0.5) * (sy - 4)
                    a = math.radians(yaw)
                    c.box(cx + u * math.cos(a) - v * math.sin(a), cy + u * math.sin(a) + v * math.cos(a), top + 0.7,
                          2.2, 1.6, 1.4, M["roof_unit"], yaw)
            if h >= cfg.get("bands_m", 24) and not house:
                n_win += facade_bands(c, cx, cy, sx, sy, yaw, base + mH, top, h, hsh, mat)
            if h >= tall_h:
                c.towers.append((cx, cy, base, top, sx / 2, sy / 2, yaw, gi))
                tower_top(c, cx, cy, sx, sy, yaw, top, h, hsh)
    c.stats["window_bands"] = n_win


def facade_bands(c, cx, cy, sx, sy, yaw, z0, z1, h_real, hsh, mat):
    """Ledges / spandrels every few floors (one ring box per band covers all four faces) and a few lit floors."""
    M = c.cfg["mat"]
    fl = 3.4 * c.sv
    every = 2 if mat == M["glass"] else 3
    n = 0
    lit_p = c.cfg.get("lit_floor_share", 0.07)
    glow = c.cfg.get("window_glow", ["win_warm"])
    for k, z in enumerate(np.arange(z0 + fl * every, z1 - fl * 0.8, fl * every)):
        c.box(cx, cy, z, sx + 0.3, sy + 0.3, 0.35 if mat == M["glass"] else 0.45, M["trim"], yaw)
        n += 1
    nf = int((z1 - z0) / fl)
    for f in range(2, nf - 1):
        if stable_hash(cx, cy, f) < lit_p:
            c.box(cx, cy, z0 + f * fl + fl * 0.5, sx + 0.12, sy + 0.12, fl * 0.42,
                  glow[int(stable_hash(f, cy) * len(glow))], yaw)
            n += 1
    return n


def tower_top(c, cx, cy, sx, sy, yaw, top, h_real, hsh):
    """Crowns, helipads, aviation lights for tall buildings (no logos or signage)."""
    M = c.cfg["mat"]
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)
    corners = [(cx + dx * ca - dy * sa, cy + dx * sa + dy * ca) for dx, dy in
               ((-sx / 2 + 0.6, -sy / 2 + 0.6), (sx / 2 - 0.6, -sy / 2 + 0.6), (sx / 2 - 0.6, sy / 2 - 0.6), (-sx / 2 + 0.6, sy / 2 - 0.6))]
    for x, y in corners:
        c.box(x, y, top + 0.6, 0.5, 0.5, 0.5, "aviation")
    if h_real >= c.cfg.get("helipad_m", 120) and hsh < 0.6 and sx > 14 and sy > 14:
        c.box(cx, cy, top + 0.9, min(sx, sy) * 0.7, min(sx, sy) * 0.7, 0.3, M["helipad"], yaw)
        c.box(cx, cy, top + 1.07, min(sx, sy) * 0.55, 0.6, 0.05, "crown", yaw)          # light bars (no lettering)
        c.box(cx, cy, top + 1.07, 0.6, min(sx, sy) * 0.55, 0.05, "crown", yaw)
    else:
        # crown: setback penthouse with a lit band
        c.box(cx, cy, top + 3.0, sx * 0.62, sy * 0.62, 6.0, M["trim"], yaw)
        c.box(cx, cy, top + 5.5, sx * 0.62 + 0.15, sy * 0.62 + 0.15, 0.8, "crown", yaw)
    if h_real >= c.cfg.get("spire_m", 250):
        sp = h_real * 0.12 * c.sv
        c.cylinder(cx, cy, top + 6 + sp / 2, 0.45, sp, M["steel"])
        c.box(cx, cy, top + 6 + sp + 0.3, 0.6, 0.6, 0.6, "aviation")


def parking_structure(c, cx, cy, sx, sy, yaw, base, H):
    """Open decks on columns you can fly through."""
    M = c.cfg["mat"]
    fl = 3.0
    levels = max(2, min(7, int(H / fl)))
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)
    for lv in range(1, levels + 1):
        z = base + lv * fl
        c.box(cx, cy, z, sx, sy, 0.35, M["parking"], yaw)
        for s_ in (-1, 1):  # parapets (low, leave the openings)
            c.box(cx - sa * s_ * (sy / 2 - 0.1), cy + ca * s_ * (sy / 2 - 0.1), z + 0.55, sx, 0.2, 0.8, M["parking"], yaw)
            c.box(cx + ca * s_ * (sx / 2 - 0.1), cy + sa * s_ * (sx / 2 - 0.1), z + 0.55, 0.2, sy, 0.8, M["parking"], yaw)
    nx_, ny_ = max(2, int(sx / 9) + 1), max(2, int(sy / 9) + 1)
    for i in range(nx_):
        for j in range(ny_):
            u = -sx / 2 + 0.4 + (sx - 0.8) * i / (nx_ - 1)
            v = -sy / 2 + 0.4 + (sy - 0.8) * j / (ny_ - 1)
            c.box(cx + u * ca - v * sa, cy + u * sa + v * ca, base + levels * fl / 2, 0.5, 0.5, levels * fl, M["parking"], yaw)
    c.stats["parking_structures"] = c.stats.get("parking_structures", 0) + 1


# ----------------------------------------------------------------------------- roads, freeways


ROAD_W = {"motorway": None, "motorway_link": 7.5, "trunk": 18.0, "trunk_link": 7.5, "primary": 19.0,
          "primary_link": 8.0, "secondary": 15.0, "tertiary": 11.0}


def emit_roads(c, osm, mask):
    cfg = c.cfg
    M = cfg["mat"]
    sh = c.proj.sh
    n_seg = 0
    light_acc = {}
    lamps = 0
    billboards = []
    palm_lines = []
    for pts, t, wid in osm.ways(lambda t: t.get("highway") in ROAD_W):
        if t.get("tunnel") in ("yes", "building_passage") or _num(t.get("layer") or 0) < 0:
            continue
        hw = t["highway"]
        if hw == "motorway":
            lanes = _num(t.get("lanes")) or 4
            w_real = lanes * 3.7 + 3.5
        else:
            w_real = ROAD_W[hw]
            lanes = _num(t.get("lanes"))
            if lanes:
                w_real = max(w_real * 0.6, lanes * 3.4 + 2)
        w = max(3.5, w_real * sh)
        bridge = t.get("bridge") in ("yes", "viaduct") or hw.startswith("motorway") and t.get("bridge") not in (None, "no")
        layer = int(_num(t.get("layer")) or (1 if bridge else 0))
        major = hw.startswith(("motorway", "trunk"))
        for run in clip_polyline(pts, c.half - 2):
            from shapely.geometry import LineString
            run = np.asarray(LineString(run).simplify(cfg.get("road_simplify_m", 1.2)).coords)
            res = split_long(run, cfg.get("road_seg_max_m", 45.0))
            if len(res) < 2:
                continue
            g = c.ground(res[:, 0], res[:, 1])
            s = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(res, axis=0).T))])
            L = s[-1]
            if bridge:
                base = np.maximum(np.interp(s, [0, L], [g[0], g[-1]]), g * 0 + np.minimum(g[0], g[-1]))
                clr = cfg.get("deck_clearance_m", 6.0) * max(1, layer) if major else 0.0
                ramp = min(cfg.get("ramp_m", 45.0), L / 2.5)
                lift = clr * smoothstep(0, ramp, s) * smoothstep(0, ramp, L - s) if clr else 0 * s
                top = np.maximum(base, g + 0.4) + 0.6 + lift
                thick = 1.4
            else:
                top = g + (0.55 if major else 0.15)
                thick = 1.1 if major else 0.4
            for i in range(len(res) - 1):
                (x0, y0), (x1, y1) = res[i], res[i + 1]
                seg = math.hypot(x1 - x0, y1 - y0)
                if seg < 0.3:
                    continue
                yaw = math.degrees(math.atan2(y1 - y0, x1 - x0))
                pitch = math.degrees(math.atan2(top[i + 1] - top[i], seg))
                zc = (top[i] + top[i + 1]) / 2 - thick / 2
                cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
                mat = M["freeway"] if major else M["road"]
                c.box(cx, cy, zc, seg + 0.4, w, thick, mat, yaw, pitch)
                n_seg += 1
                mask.rect(cx, cy, seg, w, yaw, pad=1.0)
                nx, ny = -math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
                if major or bridge:
                    for side in (-1, 1):  # jersey barriers / parapets
                        c.box(cx + nx * side * (w / 2 - 0.2), cy + ny * side * (w / 2 - 0.2), zc + thick / 2 + 0.45,
                              seg + 0.4, 0.4, 0.9, M["barrier"], yaw, pitch)
                elevated = bridge and (top[i] - g[i]) > 3.0
                if elevated and (i % 2 == 0):
                    for off in ((0.0,) if w < 12 else (-w / 3, w / 3)):
                        px, py = x0 + nx * off, y0 + ny * off
                        gz = float(c.ground(px, py))
                        hcol = top[i] - thick - gz
                        if hcol > 1.0:
                            c.cylinder(px, py, gz + hcol / 2, 0.9 if major else 0.6, hcol + 0.2, M["pillar"])
                    if major:
                        c.bridges.append((cx, cy, float(zc - thick / 2), float(g[i]), yaw, w))
                if hw == "motorway":
                    acc = light_acc.get(wid, 0.0) + seg
                    if acc >= cfg.get("freeway_light_m", 42.0):
                        acc = 0.0
                        lx, ly = x0 + nx * (-w / 2 - 0.3), y0 + ny * (-w / 2 - 0.3)
                        lz = top[i] if bridge else float(c.ground(lx, ly))
                        c.cylinder(lx, ly, lz + 5.0, 0.13, 10.0, M["steel"])
                        c.box(lx + nx * 1.2, ly + ny * 1.2, lz + 10.0, 0.3, 2.6, 0.18, M["steel"], yaw)
                        c.box(lx + nx * 2.3, ly + ny * 2.3, lz + 9.85, 0.9, 0.45, 0.12, "lamp", yaw)
                        lamps += 1
                    light_acc[wid] = acc
            if hw == "motorway" and not bridge and L > 300:
                billboards.append((res, w))
            if hw in ("primary", "secondary", "trunk") and not bridge:
                palm_lines.append((res, w, wid))
    c.stats["road_segments"] = n_seg
    c.stats["freeway_lights"] = lamps
    c.palm_lines = palm_lines
    c.billboard_runs = billboards


def emit_billboards(c, mask):
    cfg = c.cfg
    M = cfg["mat"]
    text = cfg.get("billboard_text", "")
    every = cfg.get("billboard_every_m", 700.0)
    acc = 0.0
    n = 0
    for res, w in c.billboard_runs:
        s = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(res, axis=0).T))])
        for i in range(len(res) - 1):
            acc += s[i + 1] - s[i]
            if acc < every:
                continue
            acc = 0.0
            (x0, y0), (x1, y1) = res[i], res[i + 1]
            yaw = math.degrees(math.atan2(y1 - y0, x1 - x0))
            side = 1 if n % 2 else -1
            nx, ny = -math.sin(math.radians(yaw)) * side, math.cos(math.radians(yaw)) * side
            spot = None
            for d_ in (9.0, 13.0, 18.0, 24.0):
                bx, by = x0 + nx * (w / 2 + d_), y0 + ny * (w / 2 + d_)
                ax_, ay_ = math.cos(math.radians(yaw)) * 6.5, math.sin(math.radians(yaw)) * 6.5
                if c.inside(bx, by, 50) and mask.free(np.array([bx, bx + ax_, bx - ax_]), np.array([by, by + ay_, by - ay_])).all():
                    spot = (bx, by)
                    break
            if spot is None:
                acc = every * 0.8
                continue
            bx, by = spot
            gz = float(c.ground(bx, by))
            face_yaw = yaw + 90 * side + 180  # panel normal faces the freeway
            ux, uy = math.cos(math.radians(face_yaw + 90)), math.sin(math.radians(face_yaw + 90))
            for k in (-1, 1):
                c.cylinder(bx + ux * 3.5 * k, by + uy * 3.5 * k, gz + 5.5, 0.35, 11.0, M["steel"])
            c.box(bx, by, gz + 13.0, 0.4, 13.0, 5.0, M["billboard"], face_yaw)
            fx, fy = math.cos(math.radians(face_yaw)), math.sin(math.radians(face_yaw))
            if text and n % 3 == 0:
                c.text(text, bx + fx * 0.3, by + fy * 0.3, gz + 11.6, face_yaw, 2.6, 0.12, M["billboard_ink"])
            else:
                c.box(bx + fx * 0.25, by + fy * 0.25, gz + 11.2, 0.08, 13.0, 0.5,
                      cfg.get("billboard_stripes", ["neon_cyan"])[n % len(cfg.get("billboard_stripes", ["neon_cyan"]))], face_yaw)
            c.box(bx - fx * 0.6, by - fy * 0.6, gz + 10.4, 1.2, 13.0, 0.15, M["steel"], face_yaw)   # catwalk
            mask.rect(bx, by, 2, 13, face_yaw)
            n += 1
    c.stats["billboards"] = n


# ----------------------------------------------------------------------------- piers, power lines


def emit_piers(c, osm, mask, sea):
    from shapely.geometry import Point, Polygon
    M = c.cfg["mat"]
    deck = c.cfg.get("pier_deck_m", 6.0)
    n = 0
    for pts, t, wid in osm.ways(lambda t: t.get("man_made") in ("pier",)):
        closed = len(pts) > 3 and np.allclose(pts[0], pts[-1])
        if closed:
            g = Polygon(pts).buffer(0)
            if g.area < 30:
                continue
            mrr = g.minimum_rotated_rectangle
            cx, cy, sx, sy, yaw = rect_of(mrr)
            pieces = [rect_of(mrr)] if g.area / mrr.area > 0.8 else []
            if not pieces:
                k = max(2, int(sx / 25))
                from shapely.geometry import box as sbox
                from shapely import affinity
                for i in range(k):
                    u0 = -sx / 2 + sx * i / k
                    slab = affinity.translate(affinity.rotate(sbox(u0, -sy, u0 + sx / k, sy), yaw, origin=(0, 0)), cx, cy)
                    q = g.intersection(slab)
                    for qq in getattr(q, "geoms", [q]):
                        if qq.geom_type == "Polygon" and qq.area > 4:
                            pieces.append(rect_of(qq.minimum_rotated_rectangle))
            big = g.area > 2000
            for (px, py, sx_, sy_, yw) in pieces:
                z = deck if big else 1.6
                c.box(px, py, z - 0.4, sx_, sy_, 0.8, M["pier"], yw)
                for s_ in (-1, 1):
                    nx, ny = -math.sin(math.radians(yw)), math.cos(math.radians(yw))
                    c.box(px + nx * s_ * (sy_ / 2 - 0.1), py + ny * s_ * (sy_ / 2 - 0.1), z + 0.55, sx_, 0.12, 1.1, M["pier"], yw)
                mask.rect(px, py, sx_, sy_, yw, pad=1.0)
            if big:
                c.focus.setdefault("piers", []).append((g, deck))
                minx, miny, maxx, maxy = g.bounds
                for x in np.arange(minx, maxx, 6.0):
                    for y in np.arange(miny, maxy, 6.0):
                        if not g.contains(Point(x, y)):
                            continue
                        if any((x - qx) ** 2 + (y - qy) ** 2 < qr * qr for qx, qy, qr in c.no_pilings):
                            continue
                        gz = float(c.ground(x, y))
                        if gz > deck - 1.0:
                            continue
                        c.cylinder(x, y, (gz + deck - 0.8) / 2, 0.3, deck - 0.8 - gz + 0.5, M["piling"])
            n += 1
        else:
            w = max(2.0, (_num(t.get("width")) or 4.0) * c.proj.sh)
            for run in clip_polyline(pts, c.half - 2):
                for i in range(len(run) - 1):
                    (x0, y0), (x1, y1) = run[i], run[i + 1]
                    L = math.hypot(x1 - x0, y1 - y0)
                    if L < 0.5:
                        continue
                    yaw = math.degrees(math.atan2(y1 - y0, x1 - x0))
                    z = 1.4 if L < 80 else deck * 0.7
                    c.box((x0 + x1) / 2, (y0 + y1) / 2, z - 0.3, L, w, 0.6, M["pier"], yaw)
                    if L >= 80:
                        for f in np.arange(0, 1, 8.0 / L):
                            x, y = x0 + (x1 - x0) * f, y0 + (y1 - y0) * f
                            gz = float(c.ground(x, y))
                            if gz < z - 1:
                                c.cylinder(x, y, (gz + z - 0.6) / 2, 0.25, z - 0.6 - gz + 0.4, M["piling"])
            n += 1
    c.stats["piers"] = n


def emit_power(c, osm, mask):
    cfg = c.cfg
    M = cfg["mat"]
    towers = {}
    lines = []
    for pts, t, wid in osm.ways(lambda t: t.get("power") == "line"):
        v = _num((t.get("voltage") or "0").split(";")[0]) or 0
        if v and v < cfg.get("power_min_v", 60000):
            continue
        hv = v >= 130000 or v == 0
        runs = clip_polyline(pts, c.half - 5)
        for run in runs:
            lines.append((run, hv))
    n_t = 0
    max_t = cfg.get("max_power_towers", 1400)
    for run, hv in lines:
        H = (42.0 if hv else 26.0) * c.sv * cfg.get("power_tower_scale", 1.0)
        arm = (8.0 if hv else 5.0) * c.proj.sh * 1.3
        prev = None
        for i, (x, y) in enumerate(run):
            if n_t >= max_t:
                break
            j0, j1 = max(0, i - 1), min(len(run) - 1, i + 1)
            dirx, diry = run[j1] - run[j0]
            yaw = math.degrees(math.atan2(diry, dirx))
            key = (round(x / 3), round(y / 3))
            gz = float(c.ground(x, y))
            if gz < 0.2:
                prev = None
                continue
            if key not in towers:
                towers[key] = True
                lattice_tower(c, x, y, gz, H, arm, yaw, hv)
                mask.rect(x, y, 8, 8, yaw)
                n_t += 1
            nx, ny = -math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
            tips = [(x + nx * arm * s, y + ny * arm * s, gz + H * zf) for zf in ((0.93, 0.75) if hv else (0.93,)) for s in (-1, 1)]
            if prev is not None:
                for a, b in zip(prev, tips):
                    c.cable(a, b, 0.07, M["cable"])
            prev = tips
    c.stats["power_towers"] = n_t


def lattice_tower(c, x, y, gz, H, arm, yaw, hv):
    M = c.cfg["mat"]
    st = M["steel"]
    base = 2.6 if hv else 1.8
    waist = 0.7
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)

    def P(u, v, z):
        return (x + u * ca - v * sa, y + u * sa + v * ca, z)
    zw = gz + H * 0.72
    for su in (-1, 1):
        for sv_ in (-1, 1):
            c.beam(P(su * base, sv_ * base, gz), P(su * waist, sv_ * waist, zw), 0.22, 0.22, st)
            c.beam(P(su * waist, sv_ * waist, zw), P(su * 0.35, sv_ * 0.35, gz + H), 0.16, 0.16, st)
    for zf in (0.25, 0.5):  # horizontal bracing rings
        z = gz + H * 0.72 * zf
        r = base + (waist - base) * zf
        c.box(*P(0, -r, z), 2 * r, 0.12, 0.12, st, yaw)
        c.box(*P(0, r, z), 2 * r, 0.12, 0.12, st, yaw)
        c.box(*P(-r, 0, z), 0.12, 2 * r, 0.12, st, yaw)
        c.box(*P(r, 0, z), 0.12, 2 * r, 0.12, st, yaw)
    for zf in ((0.93, 0.75) if hv else (0.93,)):
        c.box(*P(0, 0, gz + H * zf), 0.45, 2 * arm + 0.4, 0.35, st, yaw)
        for s in (-1, 1):  # insulator strings
            c.box(*P(0, s * arm, gz + H * zf - 0.9), 0.18, 0.18, 1.6, M["insulator"], yaw)


# ----------------------------------------------------------------------------- scatter (trees, palms)


def emit_vegetation(c, osm, mask):
    cfg = c.cfg
    V = cfg["vegetation"]
    rng = c.rng
    terr = c.terr
    lm = c.lu_masks

    def sample(maskgrid, count, extra_ok=None):
        idx = np.argwhere(maskgrid)
        if len(idx) == 0 or count <= 0:
            return np.zeros(0), np.zeros(0)
        pick = idx[rng.integers(0, len(idx), int(count * 2.2))]
        x = pick[:, 1] * c.sp - c.half + (rng.random(len(pick)) - 0.5) * c.sp
        y = pick[:, 0] * c.sp - c.half + (rng.random(len(pick)) - 0.5) * c.sp
        ok = mask.free(x, y) & c.inside(x, y, 20)
        if extra_ok is not None:
            ok &= extra_ok(x, y)
        x, y = x[ok][:count], y[ok][:count]
        return x, y

    above = lambda x, y: terr.height(x, y) > 0.8  # noqa: E731
    total = 0
    for gname, g in V["groups"].items():
        grid = np.zeros_like(lm["grass"])
        for k in g["where"]:
            grid |= lm[k]
        if "urban" in g["where"]:
            grid &= ~lm["dry"]
        x, y = sample(grid, g["count"], above)
        if len(x) == 0:
            continue
        c.scatter[gname] = {"asset": g["asset"], "kind": g.get("kind", "tree"), "cull_m": g.get("cull_m", [0, 1400]),
                            "items": G.items(rng, terr, x, y, g["scale"][0], g["scale"][1], 1, sink=g.get("sink", 0.2))}
        if g.get("tint"):
            c.scatter[gname]["tint"] = g["tint"]
        total += len(x)
    # palms: along a share of the boulevards (always near the coast), plus the beach front
    P = cfg["palms"]
    spacing = P["spacing_m"]
    pts = []
    for res, w, wid in getattr(c, "palm_lines", []):
        mid = res[len(res) // 2]
        coastal = getattr(c, "sea_dist", None) is not None and float(c.sea_dist_at(mid[0], mid[1])) < P.get("coast_m", 600)
        if not coastal and stable_hash("palm", wid) > P.get("road_share", 0.18):
            continue
        s = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(res, axis=0).T))])
        for d in np.arange(spacing * 0.5, s[-1], spacing):
            i = min(np.searchsorted(s, d), len(res) - 1)
            i0 = max(i - 1, 0)
            dx, dy = res[i] - res[i0]
            ln = math.hypot(dx, dy) or 1.0
            px_, py_ = np.interp(d, s, res[:, 0]), np.interp(d, s, res[:, 1])
            for side in (-1, 1):
                pts.append((px_ - dy / ln * side * (w / 2 + 1.6), py_ + dx / ln * side * (w / 2 + 1.6)))
    pts = np.array(pts) if pts else np.zeros((0, 2))
    if len(pts):
        ok = mask.free(pts[:, 0], pts[:, 1]) & c.inside(pts[:, 0], pts[:, 1], 20)
        pts = pts[ok]
        if len(pts) > P["max"]:
            pts = pts[rng.choice(len(pts), P["max"], replace=False)]
    z = terr.height(pts[:, 0], pts[:, 1]) if len(pts) else []
    for (x, y), zz in zip(pts, z):
        if zz < 0.5:
            continue
        s = P["scale"][0] + rng.random() * (P["scale"][1] - P["scale"][0])
        c.palms.append([round(float(x), 2), round(float(y), 2), round(float(zz) - 0.3, 2), round(float(rng.random() * 360), 1),
                        round(float((rng.random() - 0.5) * 2 * P.get("lean_deg", 6)), 1),
                        round(float((rng.random() - 0.5) * 2 * P.get("lean_deg", 6)), 1), round(float(s), 2),
                        int(rng.integers(0, 2))])
    c.stats["trees"] = total
    c.stats["palms"] = len(c.palms)


# ----------------------------------------------------------------------------- gates (generic)


def generic_gates(c):
    cfg = c.cfg.get("gates", {})
    gates = []
    # tower gaps: pairs of distinct tall buildings whose facing sides leave a 12-45 m slot
    best = {}
    for t in c.towers:
        if t[7] not in best or t[4] * t[5] > best[t[7]][4] * best[t[7]][5]:
            best[t[7]] = t
    tw = sorted(best.values(), key=lambda t: -(t[3] - t[2]))
    for i, a in enumerate(tw[:80]):
        if len([g for g in gates if g[-1] == "gap"]) >= cfg.get("tower_gaps", 4):
            break
        for b in tw[i + 1:80]:
            d = math.hypot(a[0] - b[0], a[1] - b[1])
            gap = d - min(a[4], a[5]) - min(b[4], b[5])
            gap_max = d - max(a[4], a[5]) - max(b[4], b[5])
            if gap_max > 10 and gap < 45:
                mx, my = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
                if any((mx - g[0]) ** 2 + (my - g[1]) ** 2 < 110 ** 2 for g in gates):
                    continue
                yaw = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) + 90  # fly through the slot
                z = max(a[2], b[2]) + 0.45 * (min(a[3], b[3]) - max(a[2], b[2]))
                gates.append([mx, my, z, yaw, 0.0, 6.0, 6.0, len(gates) % 4, "gap"])
                break
    # dive off the tallest tower: horizontal gate beside a clear face at ~65% height, exit gate near the street
    for t in tw[:3]:
        x, y, zb, zt, hx, hy, yaw = t[:7]
        a = math.radians(yaw)
        placed = False
        for fy_, half in ((1, hy), (-1, hy), (2, hx), (-2, hx)):
            if abs(fy_) == 1:
                ox, oy = -math.sin(a) * (half + 7.0) * fy_, math.cos(a) * (half + 7.0) * fy_
            else:
                ox, oy = math.cos(a) * (half + 7.0) * (fy_ / 2), math.sin(a) * (half + 7.0) * (fy_ / 2)
            gx_, gy_ = x + ox, y + oy
            near = [b for b in c.boxes if abs(b[0] - gx_) < 60 and abs(b[1] - gy_) < 60]
            zc = zb + (zt - zb) * 0.65
            if G.gate_hits(G.gate_row(gx_, gy_, zc, yaw, 6.0, 6.0, 1, pitch=90.0), near, 0.2):
                continue
            gates.append([gx_, gy_, zc, yaw, 90.0, 6.0, 6.0, 1, "dive"])
            gates.append([gx_, gy_, zb + (zt - zb) * 0.3, yaw, 90.0, 6.0, 6.0, 2, "dive_2"])
            placed = True
            break
        if placed:
            break
    # under freeway overpasses: closest elevated deck samples to focus points with enough clearance
    for fx, fy in cfg.get("underpass_focus", []):
        cand = [b for b in c.bridges if b[2] - b[3] > 6.5]
        if not cand:
            break
        cand.sort(key=lambda b: (b[0] - fx) ** 2 + (b[1] - fy) ** 2)
        for b in cand[:40]:
            if all((b[0] - g[0]) ** 2 + (b[1] - g[1]) ** 2 > 60 ** 2 for g in gates):
                hgt = min(5.0, b[2] - b[3] - 1.5)
                gates.append([b[0], b[1], b[3] + hgt / 2 + 0.4, b[4], 0.0, 5.0, hgt, len(gates) % 4, "underpass"])
                break
    # along each channel: evenly spaced low gates, normal along the flow
    for ch, lines, bed, bot, top, depth in getattr(c, "channels", []):
        k = cfg.get("channel_gates", {}).get(ch["name"], 0)
        if not k:
            continue
        longest = max(lines, key=len)
        o = 0
        for ln in lines:
            if ln is longest:
                break
            o += len(ln)
        for f in np.linspace(0.2, 0.8, k):
            i = int(f * (len(longest) - 2))
            (x0, y0), (x1, y1) = longest[i], longest[i + 1]
            yaw = math.degrees(math.atan2(y1 - y0, x1 - x0))
            gates.append([x0, y0, max(bed[o + i] + 2.8, 2.7), yaw, 0.0, min(8.0, 2 * bot - 3), 4.5, len(gates) % 4, "channel"])
    return gates


def finish_gates(c, gates):
    """Lift above terrain, drop gates whose frame hits a box, round."""
    out, dropped = [], 0
    for g in gates:
        row = G.gate_row(g[0], g[1], g[2], g[3], g[5], g[6], g[7], pitch=g[4])
        if not c.inside(row[0], row[1], 30):
            dropped += 1
            continue
        row = G.lift_gate(c.terr, row, clearance=1.0)
        near = [b for b in c.boxes if abs(b[0] - row[0]) < 120 and abs(b[1] - row[1]) < 120]
        if G.gate_hits(row, near, margin=0.15):
            # try nudging up a little before giving up
            ok = False
            for dz in (1.5, 3.0, 5.0):
                r2 = list(row)
                r2[2] = round(row[2] + dz, 2)
                if not G.gate_hits(r2, near, margin=0.15):
                    row, ok = r2, True
                    break
            if not ok:
                dropped += 1
                c.notes.append(f"gate dropped (blocked): {g[-1]} at {row[0]:.0f},{row[1]:.0f}")
                continue
        out.append(row)
    return out, dropped


# ----------------------------------------------------------------------------- main build


def build(name, preview_dir=None):
    name, mod = city_module(name)
    c = City(name, mod)
    cfg = c.cfg
    cdir = cache_dir(name)
    t0 = time.time()
    print(f"{name}: {cfg['real_size_km']} km real -> {c.size:.0f} m in game (1:{1 / c.proj.sh:.1f} h, x{c.sv} v)")
    osm = OSM(cdir, c.proj)
    c.osm = osm
    h_real = load_dem(c, os.path.join(cdir, "dem.tif"))
    h_real, sea = ocean_and_bathymetry(c, h_real)
    if hasattr(mod, "terrain_edits"):
        h_real = mod.terrain_edits(c, h_real)
    h = h_real * c.sv
    h = carve_channels(c, h, osm)
    c.terr = G.Terrain(name, c.n, c.sp, h)
    c.sea = sea
    from scipy.ndimage import distance_transform_edt
    c.sea_dist = distance_transform_edt(~sea) * c.sp
    c.sea_dist_at = lambda x, y: c.sea_dist[int(np.clip((y + c.half) / c.sp, 0, c.n - 1)), int(np.clip((x + c.half) / c.sp, 0, c.n - 1))]
    lu = landuse_grid(c, osm, sea)
    print(f"  terrain {c.n}x{c.n} @ {c.sp:.2f} m, z {c.terr.zmin}..{c.terr.zmax}  ({time.time() - t0:.0f}s)")
    mask = Mask(c)
    if hasattr(mod, "reserve"):
        mod.reserve(c, mask)      # landmark sites: keep buildings/trees off them
    emit_channels(c)
    emit_buildings(c, osm, mask)
    print(f"  buildings {c.stats['buildings']}  boxes so far {len(c.boxes)}  ({time.time() - t0:.0f}s)")
    emit_roads(c, osm, mask)
    emit_piers(c, osm, mask, sea)
    emit_power(c, osm, mask)
    emit_billboards(c, mask)
    if hasattr(mod, "landmarks"):
        mod.landmarks(c, mask)
    emit_vegetation(c, osm, mask)
    gates = generic_gates(c)
    if hasattr(mod, "gates"):
        gates += mod.gates(c)
    c.gates, dropped = finish_gates(c, gates)
    spawn = mod.spawn(c) if hasattr(mod, "spawn") else [0.0, 0.0, float(c.ground(0, 0)) + 0.5, 0.0]
    lu_file = f"{name.lower()}_lu.bin.z"
    with open(os.path.join(G.DATA, lu_file), "wb") as f:
        f.write(zlib.compress(lu.tobytes(), 9))
    # boxes reference materials by index (layout["box_materials"]) to keep the JSON small
    mats = sorted({b[7] for b in c.boxes})
    mi = {m: i for i, m in enumerate(mats)}
    for b in c.boxes:
        b[7] = mi[b[7]]
    layout = {
        "realcity": True, "box_materials": mats, "landuse": lu_file, "spawn": [round(float(v), 2) for v in spawn],
        "water_z_m": 0.0 if sea.any() else None, "water_size_m": round(c.size * 2.2, 0),
        "hard_floor_z_m": round(c.terr.zmin - 0.5, 2),
        "scatter": c.scatter, "gates": c.gates, "arches": [], "boxes": c.boxes, "cylinders": c.cyl, "tubes": [],
        "spheres": c.spheres, "palms": c.palms, "water_slabs": c.water_slabs, "dropped_gates": dropped,
        "scale": {"h": c.proj.sh, "v": c.sv, "real_size_km": cfg["real_size_km"], "center": cfg["center"]},
        "box_cull": cfg.get("box_cull", {}), "stats": c.stats, "notes": c.notes,
        "credits": cfg.get("credits", []),
    }
    c.terr.save(layout)
    print(f"  {name}: boxes {len(c.boxes)}, cylinders {len(c.cyl)}, spheres {len(c.spheres)}, palms {len(c.palms)}, "
          f"gates {len(c.gates)} (dropped {dropped}), stats {c.stats}  ({time.time() - t0:.0f}s)")
    for nt in c.notes[:30]:
        print("   note:", nt)
    if preview_dir:
        import realcity_preview
        realcity_preview.render(c, layout, preview_dir)
    return c.terr, layout


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("fetch", "build"):
        print(__doc__)
        sys.exit(1)
    if sys.argv[1] == "fetch":
        fetch(sys.argv[2])
    else:
        prev = sys.argv[sys.argv.index("--preview") + 1] if "--preview" in sys.argv else None
        build(sys.argv[2], prev)


if __name__ == "__main__":
    main()
