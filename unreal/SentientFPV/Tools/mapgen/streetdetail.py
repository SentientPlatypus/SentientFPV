"""Street detail layer for the real-city maps: sidewalks + curbs, street lights, traffic signals, street-name signs,
stop signs, storefront signs with real business names, crosswalks, hydrants, benches, bins, bus stops.

Sources (all usable in a released game, attribution in the layout credits):
- OpenStreetMap via Overpass (ODbL): highway=street_lamp / traffic_signals / stop / give_way / crossing / bus_stop,
  emergency=fire_hydrant, amenity=bench / waste_basket, named shop / amenity / craft / tourism / leisure POIs,
  footway=crossing ways, street names from the highway ways (osmcity_fetch.py --street <city>)
- NewYork: NYC Planimetric Database sidewalk polygons (NYC Open Data, no restrictions); other cities: sidewalks are
  generated from the street graph (road buffers minus the rounded carriageway union, so corners get real radii and
  nothing crosses an intersection)

Writes Tools/data/<city>_street.json (read by fpvmaps/streets.py) and Tools/data/streets/<city>_glyphs.png (SDF glyph
atlas: text is drawn in Unreal as instanced glyph quads, see README_maps.md).

    python3 streetdetail.py newyork [--preview /workspace/fpv-maps-preview]
"""

import gzip
import json
import math
import os
import re
import sys
import time
import zlib

import numpy as np
import shapely
from shapely.geometry import LineString, Point, Polygon, shape, box as sbox
from shapely.strtree import STRtree

import osmcity as oc
import streetextra as stx
from osmcity_fetch import CITIES

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.normpath(os.path.join(HERE, "..", "data"))
RAW = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")
VERSION = 3

CURB_H = 0.20            # curb reveal above the road slab top
SIDEWALK_TOP = 0.32      # sidewalk top above the terrain (road slab tops sit at ground + 0.12)
DRIVE = {"motorway", "trunk", "primary", "secondary", "tertiary", "residential", "unclassified", "living_street",
         "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link"}
RANK = {"motorway": 0, "trunk": 1, "primary": 2, "secondary": 3, "tertiary": 4, "unclassified": 5, "residential": 6,
        "living_street": 7}
FONT_DIR = "/usr/share/fonts/truetype/sand-box/google"
FONTS = [  # 0 sans (signage), 1 serif (restaurants / hotels / bars), 2 CJK
    (os.path.join(FONT_DIR, "Barlow Semi Condensed", "BarlowSemiCondensed-Bold.ttf"), None, 0),
    (os.path.join(FONT_DIR, "Playfair Display", "PlayfairDisplay-VariableFont_wght.ttf"), b"Bold", 0),
    ("/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc", None, 0),
]
CELL, SPX, PADX, BASE = 64, 40, 10, 48     # atlas cell px, font px (1 em), pen origin x, baseline y (from top)
SPREAD = 6.0                                 # SDF spread in cell px

# blade: (background, text) sRGB; abbrev: street-name rule; stop: (plate shape 1 octagon / 2 inverted triangle, text);
# drive: traffic side (stop sign on the driver's near-side corner); sw_minor: minor streets without sidewalk tags get
# a raised sidewalk; hydrant_rate: procedural hydrants at that share of corners; signal_horizontal: Japanese heads
CITY_STYLE = {
    "newyork": {"blade": ((0.02, 0.36, 0.20), (0.97, 0.97, 0.95)), "abbrev": "nyc", "storefront_z": 3.4, "night": True},
    "seattle": {"blade": ((0.01, 0.38, 0.22), (0.97, 0.97, 0.95)), "abbrev": "us"},
    "jakarta": {"blade": ((0.02, 0.40, 0.22), (0.97, 0.97, 0.95)), "abbrev": "id", "drive": "left", "sw_minor": False,
                "hydrant_rate": 0.0},
    "singapore": {"blade": ((0.03, 0.15, 0.42), (0.97, 0.97, 0.95)), "abbrev": None, "drive": "left",
                  "hydrant_rate": 0.25, "night": True},
    "tokyo": {"blade": ((0.02, 0.24, 0.58), (0.97, 0.97, 0.95)), "abbrev": None, "drive": "left", "sw_minor": False,
              "hydrant_rate": 0.0, "stop": (2, "止まれ"), "signal_horizontal": True, "storefront_z": 3.0, "night": True},
    "*": {"blade": ((0.05, 0.25, 0.55), (0.97, 0.97, 0.95)), "abbrev": None, "lamp": "cobra", "storefront_z": 3.2,
          "night": False, "drive": "right", "sw_minor": True, "hydrant_rate": 0.6, "stop": (1, "STOP"),
          "signal_horizontal": False},
}
SHOP_AMENITY = {"restaurant", "fast_food", "cafe", "bar", "pub", "bank", "pharmacy", "ice_cream", "nightclub",
                "cinema", "theatre", "dentist", "clinic", "doctors", "bureau_de_change", "veterinary", "car_rental",
                "food_court", "biergarten", "post_office", "library", "community_centre", "arts_centre"}


# ----------------------------------------------------------------------------- terrain

class Ground:
    def __init__(self, layout):
        n = layout["grid"]
        q = np.frombuffer(open(os.path.join(DATA, layout["heightmap"]), "rb").read(), dtype="<u2").reshape(n, n)
        self.Z = layout["z_min_m"] + q.astype(np.float64) * (layout["z_max_m"] - layout["z_min_m"]) / 65535.0
        self.n, self.sp = n, layout["spacing_m"]
        self.half = (n - 1) * self.sp / 2.0

    def __call__(self, x, y):
        x = np.asarray(x, float)
        y = np.asarray(y, float)
        fx = np.clip((x + self.half) / self.sp, 0, self.n - 1.001)
        fy = np.clip((y + self.half) / self.sp, 0, self.n - 1.001)
        ix, iy = fx.astype(int), fy.astype(int)
        tx, ty = fx - ix, fy - iy
        Z = self.Z
        return (Z[iy, ix] * (1 - tx) * (1 - ty) + Z[iy, ix + 1] * tx * (1 - ty) + Z[iy + 1, ix] * (1 - tx) * ty
                + Z[iy + 1, ix + 1] * tx * ty)


# ----------------------------------------------------------------------------- text

def nyc_abbrev(name):
    s = name
    for a, b in ((r"\bWest\b", "W"), (r"\bEast\b", "E"), (r"\bNorth\b", "N"), (r"\bSouth\b", "S"),
                 (r"\bStreet\b", "St"), (r"\bAvenue\b", "Av"), (r"\bPlace\b", "Pl"), (r"\bBoulevard\b", "Blvd"),
                 (r"\bDrive\b", "Dr"), (r"\bRoad\b", "Rd"), (r"\bLane\b", "La"), (r"\bSquare\b", "Sq"),
                 (r"\bParkway\b", "Pkwy"), (r"\bTerrace\b", "Ter"), (r"\bCourt\b", "Ct"), (r"\bExpressway\b", "Expwy"),
                 (r"\bHighway\b", "Hwy"), (r"\bBridge\b", "Br"), (r"\bSaint\b", "St"),
                 (r"\b(\d+)(st|nd|rd|th)\b", r"\1")):
        s = re.sub(a, b, s)
    return s.strip()


def streetgeom_arm_z(x_m):
    """Centre height (m) of the signal mast arm at x_m along it (matches streetgeom.signal_pole)."""
    return float(np.interp(x_m * 100.0, [0, 380, 750], [600, 612, 620])) / 100.0


def us_abbrev(name):
    """Seattle-style blades: ordinals kept, suffix types and directionals abbreviated (3rd Ave, NE 45th St)."""
    s = name
    for a, b in ((r"\bNortheast\b", "NE"), (r"\bNorthwest\b", "NW"), (r"\bSoutheast\b", "SE"), (r"\bSouthwest\b", "SW"),
                 (r"\bNorth\b", "N"), (r"\bSouth\b", "S"), (r"\bEast\b", "E"), (r"\bWest\b", "W"),
                 (r"\bStreet\b", "St"), (r"\bAvenue\b", "Ave"), (r"\bPlace\b", "Pl"), (r"\bBoulevard\b", "Blvd"),
                 (r"\bDrive\b", "Dr"), (r"\bRoad\b", "Rd"), (r"\bLane\b", "Ln"), (r"\bCourt\b", "Ct"),
                 (r"\bParkway\b", "Pkwy"), (r"\bTerrace\b", "Ter"), (r"\bWay\b", "Way"), (r"\bHighway\b", "Hwy")):
        s = re.sub(a, b, s)
    return s.strip()


def id_abbrev(name):
    """Jakarta blades: 'Jalan' -> 'Jl.' (as on the DKI signs), 'Gang' -> 'Gg.'"""
    s = re.sub(r"^\s*Jalan\b", "Jl.", name)
    s = re.sub(r"^\s*Gang\b", "Gg.", s)
    return s.strip()


ABBREV = {"nyc": nyc_abbrev, "us": us_abbrev, "id": id_abbrev, None: lambda s: s.strip()}


def is_cjk(ch):
    o = ord(ch)
    return 0x2E80 <= o <= 0x9FFF or 0xAC00 <= o <= 0xD7AF or 0xF900 <= o <= 0xFAFF or 0xFF00 <= o <= 0xFFEF or 0x3000 <= o <= 0x30FF


class Atlas:
    """SDF glyph atlas over the fonts; glyph metrics in em for the Unreal-side layout."""

    def __init__(self):
        from PIL import ImageFont
        self.fonts = []
        for path, var, idx in FONTS:
            f = ImageFont.truetype(path, SPX * 4, index=idx)
            if var:
                try:
                    f.set_variation_by_name(var)
                except Exception:
                    pass
            self.fonts.append(f)
        self.cells = {}          # (font, ch) -> cell index
        self.adv = [{} for _ in FONTS]
        from fontTools.ttLib import TTFont
        self.cmap = []
        for path, _, idx in FONTS:
            tt = TTFont(path, fontNumber=idx, lazy=True)
            self.cmap.append(set(tt.getBestCmap().keys()))
            tt.close()

    def renderable(self, text):
        f = self.font_for(text, 0)
        cm = self.cmap[f]
        return all(ch == " " or ord(ch) in cm for ch in text)

    def font_for(self, text, pref):
        return 2 if any(is_cjk(c) for c in text) else pref

    def use(self, text, font):
        f = self.fonts[font]
        out = []
        for ch in text:
            if ch == " ":
                self.adv[font][" "] = round(f.getlength(" ") / (SPX * 4), 4)
                continue
            if (font, ch) not in self.cells:
                if ord(ch) not in self.cmap[font] or f.getmask(ch).getbbox() is None:
                    continue
                self.cells[(font, ch)] = len(self.cells)
                self.adv[font][ch] = round(f.getlength(ch) / (SPX * 4), 4)
        return text

    def width_em(self, text, font):
        a = self.adv[font]
        return sum(a.get(ch, 0.0) for ch in text)

    def render(self, path):
        from PIL import Image, ImageDraw
        from scipy import ndimage
        n = len(self.cells)
        cols = 32 if n <= 1024 else (64 if n <= 4096 else 128)   # 2048 / 4096 / 8192 px
        rows = max(1, int(math.ceil(n / cols)))
        size = cols * CELL
        img = np.zeros((rows * CELL, size), np.uint8)
        S = 4
        for (font, ch), i in self.cells.items():
            big = Image.new("L", (CELL * S, CELL * S), 0)
            ImageDraw.Draw(big).text((PADX * S, BASE * S), ch, font=self.fonts[font], fill=255, anchor="ls")
            m = np.asarray(big) > 127
            din = ndimage.distance_transform_edt(m)
            dout = ndimage.distance_transform_edt(~m)
            sd = (din - dout) / S                                     # cell px, + inside
            sd = sd.reshape(CELL, S, CELL, S).mean(axis=(1, 3))
            v = np.clip(0.5 + sd / (2 * SPREAD), 0, 1)
            r, c = divmod(i, cols)
            img[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL] = (v * 255).astype(np.uint8)
        full = np.zeros((size, size), np.uint8)    # square, power of two
        full[:img.shape[0]] = img
        Image.fromarray(full).save(path, optimize=True)
        return cols, size

    def meta(self):
        return {"cell_px": CELL, "em_px": SPX, "pen_x": PADX, "base_y": BASE,
                "cells": {f"{f}:{ord(ch)}": i for (f, ch), i in self.cells.items()}, "adv": self.adv}


# ----------------------------------------------------------------------------- helpers

def unit(v):
    v = np.asarray(v, float)
    n = np.linalg.norm(v)
    return v / n if n > 1e-9 else v


def yaw_of(d):
    return round(math.degrees(math.atan2(d[1], d[0])), 2)


def r2(v):
    return [round(float(a), 2) for a in v]


def ray_dir(line, i, step):
    """Unit direction from vertex i along the line by ~10 m (step = +1 / -1)."""
    p = line[i]
    j, acc = i, 0.0
    while 0 <= j + step < len(line):
        j += step
        acc = np.hypot(*(line[j] - p))
        if acc >= 10.0:
            break
    return unit(line[j] - p) if acc > 0.5 else None


# ----------------------------------------------------------------------------- main

def build(city, preview=None):
    t0 = time.time()
    lat0, lon0, half_osm, _ = CITIES[city]
    raw = os.path.join(RAW, city)
    layout = json.load(open(os.path.join(DATA, f"{city}.json")))
    half = layout["size_m"] / 2.0
    G = Ground(layout)
    proj = oc.Proj(lat0, lon0)
    style = dict(CITY_STYLE["*"], **CITY_STYLE.get(city, {}))
    abbrev = ABBREV[style["abbrev"]]
    lhs = style["drive"] == "left"
    stats = {}
    inner = sbox(-half + 30, -half + 30, half - 30, half - 30)

    atlas = Atlas()
    # --- streets
    roads = []
    seen = set()
    road_elems, rail_elems = [], []
    for e in oc.load_elements(raw, "roads_*.json.gz") + oc.load_elements(raw, "feat_*.json.gz"):
        if e["type"] != "way" or e["id"] in seen:
            continue
        seen.add(e["id"])
        t = e.get("tags", {})
        hw = t.get("highway")
        if hw in oc.ROAD_W and hw != "pedestrian" and t.get("area") != "yes":
            road_elems.append(e)
        elif t.get("railway") and t.get("bridge") not in (None, "no"):
            rail_elems.append(e)
        if e["type"] != "way" or hw not in oc.ROAD_W or t.get("tunnel") not in (None, "no"):
            continue
        if t.get("bridge") not in (None, "no") or (oc.parse_len(t.get("layer")) or 0) > 0:
            continue
        c = oc.way_line(e, proj)
        if c is None or len(c) < 2:
            continue
        c = np.asarray(c, float)
        roads.append({"c": c, "hw": hw, "name": t.get("name", ""), "t": t})
        if roads[-1]["name"] and not atlas.renderable(roads[-1]["name"]):
            roads[-1]["name"] = t.get("name:en", "") if atlas.renderable(t.get("name:en", "")) else ""
    drive = [r for r in roads if r["hw"] in DRIVE]
    print(f"  {city}: {len(roads)} at-grade ways, {len(drive)} drivable", flush=True)

    # --- road slabs from the layout (tops for crosswalks / curb checks), buildings for storefronts
    names = layout["box_materials"]
    boxes = layout["boxes"]
    road_rects, road_top, bld_rects, bld_meta, drop = [], [], [], [], []
    for bi, b in enumerate(boxes):
        mat = names[b[7]] if isinstance(b[7], int) else b[7]
        x, y, z, sx, sy, sz, yaw = b[:7]
        if mat.endswith("@pole") and abs(sx - 0.22) < 0.01 and abs(sz - 9.0) < 0.01:
            drop.append(bi)
            continue
        if mat == "lamp" and abs(sx - 1.9) < 0.01 and abs(sz - 0.25) < 0.01:
            drop.append(bi)
            continue
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        if mat.endswith("@road") and sz <= 3.0:
            hx, hy = sx / 2, sy / 2
            road_rects.append(Polygon([(x + c * u - s * v, y + s * u + c * v) for u, v in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))]))
            tp = math.tan(math.radians(b[8] if len(b) > 8 else 0.0))
            road_top.append((z + sz / 2, x, y, tp * c, tp * s))
        elif "@fac_" in mat or mat.split("@")[-1] in ("stone_white", "granite") and sz > 4.0:
            if sz < 4.0:
                continue
            g = float(G(x, y))
            if z - sz / 2 > g + 1.5:
                continue
            hx, hy = sx / 2, sy / 2
            bld_rects.append(Polygon([(x + c * u - s * v, y + s * u + c * v) for u, v in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))]))
            bld_meta.append((x, y, c, s, hx, hy))
    road_tree = STRtree(road_rects)
    bld_tree = STRtree(bld_rects)
    stats["dropped_old_lamp_boxes"] = len(drop)
    print(f"  road slabs {len(road_rects)}, ground-floor building boxes {len(bld_rects)}, old lamp boxes {len(drop)}", flush=True)

    def road_top_at(xs, ys):
        out = np.full(len(xs), np.nan)
        pts = shapely.points(xs, ys)
        pi, ri = road_tree.query(pts, predicate="within")
        out[pi] = np.asarray(road_top)[ri][:, 0]
        return out

    # --- sidewalks
    sw_polys = []
    src = os.path.join(raw, "nyc_sidewalk.json.gz")
    if city == "newyork" and os.path.exists(src):
        fc = json.load(gzip.open(src))
        for f in fc["features"]:
            try:
                g = shape(f["geometry"])
            except Exception:
                continue
            g = shapely.transform(g, lambda a: np.column_stack(proj.xy(a[:, 1], a[:, 0])))
            g = g.intersection(inner)
            for p in getattr(g, "geoms", [g]):
                if p.geom_type == "Polygon" and p.area > 2.0:
                    sw_polys.append(p.buffer(0))
        stats["sidewalk_source"] = "NYC Planimetric sidewalk polygons"
    else:
        lines_r, lines_s = [], []
        for r in drive:
            if r["hw"].startswith("motorway") or r["hw"].endswith("_link"):
                continue
            t = r["t"]
            lanes = oc.parse_len(t.get("lanes"))
            w = oc.parse_len(t.get("width")) or (min(lanes * 3.3 + 1.0, 26.0) if lanes else oc.ROAD_W[r["hw"]])
            swt = t.get("sidewalk", t.get("sidewalk:both", ""))
            major = r["hw"] in ("primary", "secondary", "trunk", "tertiary")
            if swt in ("no", "none") or (not swt and not major and not style["sw_minor"]):
                sw = 0.0
            else:
                sw = 3.0 if r["hw"] in ("primary", "secondary", "trunk") else 2.4
            ls = LineString(r["c"])
            r["w"] = w
            lines_r.append(ls.buffer(w / 2, cap_style=2))
            if sw > 0:
                lines_s.append(ls.buffer(w / 2 + sw, cap_style=2, join_style=2))
        R = shapely.union_all(lines_r)
        Rc = R.buffer(4.0).buffer(-4.0)          # closing: rounded curb corners at every junction
        S = shapely.union_all(lines_s).difference(Rc).intersection(inner)
        sw_polys = [p for p in getattr(S, "geoms", [S]) if p.geom_type == "Polygon" and p.area > 4.0]
        stats["sidewalk_source"] = "generated from the OSM street graph"
    SW = shapely.union_all(sw_polys) if sw_polys else Polygon()
    shapely.prepare(SW)
    stats["sidewalk_area_m2"] = round(float(SW.area))
    stats["curb_length_m"] = round(float(SW.boundary.length))
    print(f"  sidewalks: {len(sw_polys)} polygons, {SW.area / 1e6:.2f} km2, edge {SW.boundary.length / 1000:.0f} km", flush=True)

    os.makedirs(os.path.join(DATA, "streets"), exist_ok=True)
    sw_bin = f"streets/{city}_sidewalks.bin"
    tiles = sidewalk_tiles(sw_polys, G, half, binpath=os.path.join(DATA, sw_bin))
    stats["sidewalk_tris"] = sum(t["nt"] for t in tiles)

    # --- elevated decks (continuous ribbons replace the per-segment boxes), asphalt fill, bushes
    deck_top, deck_side, deck_drop, drop_cyl, deck_cover = stx.decks(layout, G, proj, road_elems, rail_elems, half, RANK,
                                                                     out_pre := {"lamps": []}, stats)
    drop = sorted(set(drop) | deck_drop)
    deck_top_tiles = deck_top.write(os.path.join(DATA, f"streets/{city}_decktop.bin"))
    deck_side_tiles = deck_side.write(os.path.join(DATA, f"streets/{city}_deckside.bin"))
    widths = []
    for r in drive:
        t = r["t"]
        if "w" not in r:
            lanes = oc.parse_len(t.get("lanes"))
            r["w"] = oc.parse_len(t.get("width")) or (min(lanes * 3.3 + 1.0, 26.0) if lanes else oc.ROAD_W[r["hw"]])
        widths.append(min(max(r["w"], 3.0), 30.0))
    good = [rr for rr, tp in zip(road_rects, road_top) if tp[0] > float(G(tp[1], tp[2])) + 0.03]
    fill, FILL = stx.road_fill(drive, widths, G, road_rects, road_top, half, stats,
                              exclude=shapely.union_all(good).buffer(-0.05) if good else None)
    fill_tiles = fill.write(os.path.join(DATA, f"streets/{city}_roadfill.bin"))
    print(f"  decks: {stats.get('elevated_ways')} ways / {stats.get('elevated_km')} km, {len(deck_drop)} boxes replaced; "
          f"road fill {stats['road_fill_m2'] / 1e6:.2f} km2", flush=True)

    def on_sw(x, y):
        return shapely.contains_xy(SW, x, y)

    def zfoot(x, y):
        """Prop base: sidewalk top on the sidewalk, else the terrain (no 0.32 m float where there is no sidewalk)."""
        return float(G(x, y)) + (SIDEWALK_TOP if bool(on_sw(x, y)) else 0.02)

    def curb_search(px, py, nx, ny, t0=1.0, t1=28.0, inset=0.7):
        """For rays p + t n (vectorised): first t where the ray enters the sidewalk, + inset. nan if none."""
        ts = np.arange(t0, t1, 0.5)
        X = px[:, None] + nx[:, None] * ts[None, :]
        Y = py[:, None] + ny[:, None] * ts[None, :]
        inside = shapely.contains_xy(SW, X.ravel(), Y.ravel()).reshape(X.shape)
        first = np.where(inside.any(axis=1), inside.argmax(axis=1), -1)
        out = np.where(first >= 0, ts[np.maximum(first, 0)] + inset, np.nan)
        return out

    # --- intersections
    keyidx = {}
    for ri, r in enumerate(drive):
        for vi, p in enumerate(r["c"]):
            keyidx.setdefault((round(p[0], 1), round(p[1], 1)), []).append((ri, vi))
    raw_x = []
    for k, occ in keyidx.items():
        rays = []
        for ri, vi in occ:
            line = drive[ri]["c"]
            for st in (-1, 1):
                if 0 <= vi + st < len(line):
                    d = ray_dir(line, vi, st)
                    if d is not None:
                        rays.append((d, ri))
        ways = {ri for _, ri in rays}
        if len(rays) >= 3 and (len(ways) >= 2 or len(rays) >= 3):
            raw_x.append((np.array(k), rays))
    # merge clusters (dual carriageways)
    pts = np.array([x[0] for x in raw_x]) if raw_x else np.zeros((0, 2))
    used = np.zeros(len(raw_x), bool)
    tree = STRtree(shapely.points(pts)) if len(pts) else None
    X = []
    for i in range(len(raw_x)):
        if used[i]:
            continue
        grp = [j for j in tree.query(Point(pts[i]).buffer(14.0)) if not used[j]]
        used[grp] = True
        c = pts[grp].mean(axis=0)
        rays = []
        for j in grp:
            for d, ri in raw_x[j][1]:
                if all(np.dot(d, e) < math.cos(math.radians(25)) for e, _ in rays):
                    rays.append((d, ri))
        if len(rays) >= 3 and inner.contains(Point(c)):
            rays.sort(key=lambda dr: math.atan2(dr[0][1], dr[0][0]))
            X.append({"c": c, "rays": rays})
    stats["intersections"] = len(X)

    # --- OSM nodes
    nodes = {}
    pois = []
    for e in oc.load_elements(raw, "street_*.json.gz"):
        t = e.get("tags", {})
        if e["type"] == "node":
            x, y = proj.xy(e["lat"], e["lon"])
        elif "center" in e:
            x, y = proj.xy(e["center"]["lat"], e["center"]["lon"])
        else:
            continue
        x, y = float(x), float(y)
        if abs(x) > half - 30 or abs(y) > half - 30:
            continue
        hw, am = t.get("highway"), t.get("amenity")
        if e["type"] == "node":
            if hw in ("street_lamp", "traffic_signals", "stop", "give_way", "bus_stop", "crossing"):
                nodes.setdefault(hw, []).append((x, y, t))
            if t.get("emergency") == "fire_hydrant":
                nodes.setdefault("hydrant", []).append((x, y, t))
            if am in ("bench", "waste_basket"):
                nodes.setdefault(am, []).append((x, y, t))
        if t.get("name") and (("shop" in t and t["shop"] not in ("vacant", "no")) or am in SHOP_AMENITY or "craft" in t
                              or t.get("tourism") in ("hotel", "hostel", "museum", "gallery")
                              or t.get("leisure") in ("fitness_centre", "sports_centre")):
            pois.append((x, y, t))
    for k in ("street_lamp", "traffic_signals", "stop", "give_way", "bus_stop", "hydrant", "bench", "waste_basket", "crossing"):
        stats[f"osm_{k}"] = len(nodes.get(k, []))
    stats["osm_named_pois"] = len(pois)

    out = {"piers": out_pre.get("piers", []), "pier_caps": out_pre.get("pier_caps", []),
           "lamps": list(out_pre["lamps"]), "lamp_heads": [], "signals": [], "signal_heads": [], "lens_red": [], "lens_green": [],
           "poles": [], "panels": [], "signs": [], "hydrants": [], "benches": [], "bins": [], "crosswalks": []}

    def add_sign(p, f, text, h, font, tc, bc, both=False, pad=0.22, ph=None, maxw=None, depth=0.06, panel=True, zt=0.0):
        """Panel (box) + glyph run. p: panel centre (x, y, z); f: facing (unit 2D); h: em height (m)."""
        font = atlas.font_for(text, font)
        text = atlas.use(text, font)
        w = atlas.width_em(text, font) * h
        if maxw and w + 2 * pad * h > maxw:
            s = maxw / (w + 2 * pad * h)
            if s < 0.55:
                while text and atlas.width_em(text, font) * h * 0.55 + 2 * pad * h * 0.55 > maxw:
                    text = text[:-1]
                text = text.rstrip() + "."
                w = atlas.width_em(text, font) * h
                s = 0.55
            h *= s
            w *= s
        if not text.strip():
            return 0.0
        pw = w + 2 * pad * h
        ph = ph or h * 1.45
        if panel:
            out["panels"].append(r2(p) + [yaw_of(f), round(depth, 3), round(pw, 3), round(ph, 3)] + [round(c, 3) for c in bc])
        out["signs"].append({"p": r2((p[0], p[1], p[2] + zt)), "f": [round(float(f[0]), 4), round(float(f[1]), 4)], "h": round(h, 3),
                             "font": font, "t": text, "c": [round(c, 3) for c in tc], "d": round(depth / 2 + 0.004, 3),
                             "two": bool(both)})
        return pw

    # --- traffic signals, name blades, stop signs
    sig = np.array([(x, y) for x, y, _ in nodes.get("traffic_signals", [])]) if nodes.get("traffic_signals") else np.zeros((0, 2))
    stops = nodes.get("stop", []) + nodes.get("give_way", [])
    stop_pts = np.array([(x, y) for x, y, _ in stops]) if stops else np.zeros((0, 2))
    sig_tree = STRtree(shapely.points(sig)) if len(sig) else None
    stop_tree = STRtree(shapely.points(stop_pts)) if len(stop_pts) else None
    blade_bg, blade_fg = style["blade"]
    n_sig = n_blade = n_stop = 0
    corner_pts = []
    for xi in X:
        c, rays = xi["c"], xi["rays"]
        signal = sig_tree is not None and len(sig_tree.query(Point(c).buffer(25.0))) > 0
        corners = []
        for k in range(len(rays)):
            a, ra = rays[k]
            b, rb = rays[(k + 1) % len(rays)]
            gap = (math.atan2(b[1], b[0]) - math.atan2(a[1], a[0])) % (2 * math.pi)
            if not (math.radians(35) < gap < math.radians(200)):
                continue
            bis = unit(a + b) if np.linalg.norm(a + b) > 1e-3 else np.array([-a[1], a[0]])
            corners.append((bis, a, ra, b, rb))
        if not corners:
            continue
        cb = np.array([cc[0] for cc in corners])
        t = curb_search(np.full(len(cb), c[0]), np.full(len(cb), c[1]), cb[:, 0], cb[:, 1], 2.0, 30.0, 0.6)
        placed = 0
        for (bis, a, ra, b, rb), tt in zip(corners, t):
            if not np.isfinite(tt):
                continue
            pp = c + bis * tt
            corner_pts.append(pp)
            g = zfoot(pp[0], pp[1])
            na, nb = drive[ra]["name"], drive[rb]["name"]
            if signal and placed < 4:
                street = (a, ra) if placed % 2 == 0 else (b, rb)
                d = street[0]
                v = pp - c
                perp = v - np.dot(v, d) * d
                arm = -unit(perp) if np.linalg.norm(perp) > 0.3 else np.array([-d[1], d[0]])
                out["signals"].append(r2((pp[0], pp[1], g)) + [yaw_of(arm)])
                major = RANK.get(drive[street[1]]["hw"], 6) <= min(RANK.get(drive[r]["hw"], 6) for _, r in rays)
                for off in (4.2, 6.4):
                    hp = pp + arm * off
                    az = streetgeom_arm_z(off)
                    # vertical heads hang from their hanger (top 0.72 m over the centre); Japanese horizontal heads
                    # sit right under the arm (their half height is the 0.18 m housing depth once turned)
                    hz = az - (0.20 if style["signal_horizontal"] else 0.68)
                    rec = r2((hp[0], hp[1], g + hz)) + [yaw_of(arm)]
                    out["signal_heads"].append(rec)
                    out["lens_green" if major else "lens_red"].append(rec)
                n_sig += 1
                pole_top = g + 4.3
            elif placed == 0:
                out["poles"].append(r2((pp[0], pp[1], g)) + [0.0, 3.6])
                pole_top = g + 3.35
            else:
                break
            # name blades on the first corner pole: one along each street of the corner (both faces readable)
            for zi, (d, nm) in enumerate(((a, na), (b, nb))):
                if not nm or placed > 0:
                    continue
                txt = abbrev(nm)
                fdir = np.array([-d[1], d[0]])
                bp = pp + d * 0.55
                add_sign((bp[0], bp[1], pole_top + 0.26 * zi), fdir, txt, 0.17, 0, blade_fg, blade_bg, both=True,
                         pad=0.35, ph=0.24, maxw=1.9, depth=0.02)
                n_blade += 1
            placed += 1
        # stop signs: one per approach with a stop / give_way node, on the corner at the driver's near side
        if stop_tree is not None:
            plate, word = style["stop"]
            done = set()
            for j in stop_tree.query(Point(c).buffer(30.0)):
                dd = unit(stop_pts[j] - c)
                best = None
                for k, (d, _) in enumerate(rays):
                    if np.dot(dd, d) > 0.85 and k not in done:
                        best = k
                if best is None:
                    continue
                done.add(best)
                d = rays[best][0]
                travel = -d
                for (bis, a, ra, b, rb), tt in zip(corners, t):
                    if not np.isfinite(tt) or max(np.dot(a, d), np.dot(b, d)) < 0.999:
                        continue
                    cross = travel[0] * bis[1] - travel[1] * bis[0]        # > 0: right of travel (y south)
                    if (cross > 0) == (not lhs):
                        pp = c + bis * tt
                        g = zfoot(pp[0], pp[1])
                        out["poles"].append(r2((pp[0], pp[1], g)) + [0.0, 2.75])
                        if plate == 2:     # Japanese inverted triangle, text in the upper half
                            add_sign((pp[0], pp[1], g + 2.35), d, word, 0.17, 2, (0.98, 0.98, 0.98),
                                     (0.80, 0.04, 0.05), pad=0.18, ph=0.80, depth=0.03, zt=0.12)
                        else:
                            add_sign((pp[0], pp[1], g + 2.3), d, word, 0.24, 0, (0.98, 0.98, 0.98),
                                     (0.75, 0.04, 0.04), pad=0.18, ph=0.75, depth=0.03)
                        out["panels"][-1].append(plate)
                        n_stop += 1
                        break
    stats.update(signal_poles=n_sig, name_blades=n_blade, stop_signs=n_stop)

    # --- street lights: OSM lamps snapped to the curb, plus procedural spacing where OSM has none
    seg_a, seg_b, seg_r = [], [], []
    for ri, r in enumerate(drive):
        c = r["c"]
        seg_a.append(c[:-1]); seg_b.append(c[1:]); seg_r.append(np.full(len(c) - 1, ri))
    seg_a, seg_b, seg_r = np.concatenate(seg_a), np.concatenate(seg_b), np.concatenate(seg_r)
    seg_tree = STRtree(shapely.linestrings(np.stack([seg_a, seg_b], axis=1)))

    def nearest_seg(px, py):
        idx = seg_tree.nearest(shapely.points(px, py))
        a, b = seg_a[idx], seg_b[idx]
        d = b - a
        L2 = np.maximum((d ** 2).sum(axis=1), 1e-9)
        u = np.clip(((np.column_stack([px, py]) - a) * d).sum(axis=1) / L2, 0, 1)
        q = a + d * u[:, None]
        return q, d / np.sqrt(L2)[:, None], idx

    lamps = []
    osm_l = nodes.get("street_lamp", [])
    if osm_l:
        P = np.array([(x, y) for x, y, _ in osm_l])
        q, d, _ = nearest_seg(P[:, 0], P[:, 1])
        nrm = np.column_stack([-d[:, 1], d[:, 0]])
        side = np.sign(((P - q) * nrm).sum(axis=1)); side[side == 0] = 1
        nrm *= side[:, None]
        t = curb_search(q[:, 0], q[:, 1], nrm[:, 0], nrm[:, 1], 1.0, 25.0, 0.55)
        ok = np.isfinite(t) & (np.hypot(*(P - q).T) < 30)
        for i in np.where(ok)[0]:
            lamps.append((q[i] + nrm[i] * t[i], -nrm[i]))
    stats["lamps_osm"] = len(lamps)
    lp = np.array([l[0] for l in lamps]) if lamps else np.zeros((0, 2))
    ltree = STRtree(shapely.points(lp)) if len(lp) else None
    cands = []
    for r in drive:
        if r["hw"].startswith("motorway"):
            continue
        step = 30.0 if RANK.get(r["hw"], 6) <= 4 else 36.0
        both = RANK.get(r["hw"], 6) <= 3
        cc, _ = oc.resample_line(r["c"], step / 2)
        for i in range(1, len(cc) - 1):
            d = unit(cc[i + 1] - cc[i - 1])
            n = np.array([-d[1], d[0]])
            if both:
                cands.append((cc[i], n if i % 2 else -n, d))
            elif i % 2:
                cands.append((cc[i], n if (i // 2) % 2 else -n, d))
    if cands:
        C = np.array([c[0] for c in cands]); N = np.array([c[1] for c in cands])
        keep = np.ones(len(C), bool)
        if ltree is not None:
            near = ltree.query(shapely.points(C).buffer(18.0) if False else shapely.buffer(shapely.points(C), 18.0))
            keep[np.unique(near[0])] = False
        if corner_pts:
            ct = STRtree(shapely.points(np.array(corner_pts)))
            near = ct.query(shapely.buffer(shapely.points(C), 9.0))
            keep[np.unique(near[0])] = False
        C, N = C[keep], N[keep]
        t = curb_search(C[:, 0], C[:, 1], N[:, 0], N[:, 1], 2.0, 22.0, 0.55)
        ok = np.isfinite(t)
        for i in np.where(ok)[0]:
            lamps.append((C[i] + N[i] * t[i], -N[i]))
    # thin duplicates (both sides of a dual carriageway, overlapping ways)
    if lamps:
        P = np.array([l[0] for l in lamps])
        grid = {}
        for i, p in enumerate(P):
            k = (int(p[0] // 9), int(p[1] // 9))
            if k in grid:
                continue
            grid[k] = i
        sel = sorted(grid.values())
        lamps = [lamps[i] for i in sel]
    for p, arm in lamps:
        g = zfoot(p[0], p[1])
        out["lamps"].append(r2((p[0], p[1], g)) + [yaw_of(arm)])
    stats["lamps_total"] = len(lamps)

    # --- storefront signs
    road_lines = STRtree([LineString(r["c"]) for r in drive])
    cat_n = {}
    occupied = {}
    placed = 0
    rng = np.random.default_rng(7)
    for x, y, t in pois:
        p = np.array([x, y])
        ri = road_lines.nearest(Point(p))
        rl = LineString(drive[ri]["c"])
        q = np.array(rl.interpolate(rl.project(Point(p))).coords[0])
        dq = np.hypot(*(p - q))
        if dq > 70:
            continue
        dirv = unit(p - q) if dq > 0.5 else None
        if dirv is None:
            continue
        L = LineString([q, p + dirv * 18.0])
        best = None
        for bi in bld_tree.query(L):
            inter = bld_rects[bi].boundary.intersection(L)
            for g in getattr(inter, "geoms", [inter]):
                if g.is_empty or g.geom_type != "Point":
                    continue
                dd = np.hypot(g.x - q[0], g.y - q[1])
                if dd > 1.5 and (best is None or dd < best[0]):
                    best = (dd, bi, np.array([g.x, g.y]))
        if best is None:
            continue
        _, bi, hp = best
        bx, by, c_, s_, hx, hy = bld_meta[bi]
        lu = (hp[0] - bx) * c_ + (hp[1] - by) * s_
        lv = -(hp[0] - bx) * s_ + (hp[1] - by) * c_
        if abs(abs(lu) - hx) < abs(abs(lv) - hy):
            nl = np.array([math.copysign(1, lu), 0.0]); along_l = np.array([0.0, 1.0]); edge = (bi, 0 if lu > 0 else 1)
            coord, ext = lv, hy
        else:
            nl = np.array([0.0, math.copysign(1, lv)]); along_l = np.array([1.0, 0.0]); edge = (bi, 2 if lv > 0 else 3)
            coord, ext = lu, hx
        nw = np.array([nl[0] * c_ - nl[1] * s_, nl[0] * s_ + nl[1] * c_])
        aw = np.array([along_l[0] * c_ - along_l[1] * s_, along_l[0] * s_ + along_l[1] * c_])
        if np.dot(nw, q - hp) < 0:
            continue
        name = t["name"].strip()
        if not atlas.renderable(name):
            name = (t.get("name:en") or "").strip()
            if not name or not atlas.renderable(name):
                continue
        font, tc, bc, h = shop_style(t, rng)
        # width first (so we can find room on the facade)
        fnt = atlas.font_for(name, font)
        atlas.use(name, fnt)
        w = min(atlas.width_em(name, fnt) * h + 0.5 * h, 9.0, 2 * ext - 0.4)
        if w < 1.0:
            continue
        occ = occupied.setdefault(edge, [])
        pos = None
        for shift in (0.0, 1, -1, 2, -2, 3, -3, 4, -4):
            cpos = coord + shift * (w / 2 + 0.6) if shift else coord
            cpos = float(np.clip(cpos, -ext + w / 2 + 0.2, ext - w / 2 - 0.2))
            if all(abs(cpos - o) > (w + ow) / 2 + 0.4 for o, ow in occ):
                pos = cpos
                break
        if pos is None:
            continue
        occ.append((pos, w))
        sp = hp + aw * (pos - coord) + nw * 0.07
        g = float(G(sp[0], sp[1]))
        z = g + style["storefront_z"] + rng.uniform(-0.25, 0.35)
        pw = add_sign((sp[0], sp[1], z), nw, name, h, font, tc, bc, maxw=w)
        if pw:
            placed += 1
            k = t.get("amenity") or ("shop" if "shop" in t else (t.get("tourism") or t.get("leisure") or "craft"))
            cat_n[k] = cat_n.get(k, 0) + 1
    stats["storefront_signs"] = placed
    stats["storefront_by_kind"] = dict(sorted(cat_n.items(), key=lambda kv: -kv[1])[:20])

    # --- bus stops: pole + blue route plate
    for x, y, t in nodes.get("bus_stop", []):
        q, d, _ = nearest_seg(np.array([x]), np.array([y]))
        n = np.array([-d[0, 1], d[0, 0]])
        if np.dot(np.array([x, y]) - q[0], n) < 0:
            n = -n
        tt = curb_search(q[:, 0], q[:, 1], n[None, 0], n[None, 1], 1.0, 22.0, 0.5)
        if not np.isfinite(tt[0]):
            continue
        p = q[0] + n * tt[0]
        g = zfoot(p[0], p[1])
        out["poles"].append(r2((p[0], p[1], g)) + [0.0, 3.0])
        ref = (t.get("route_ref") or "").replace(";", "  ")
        add_sign((p[0], p[1], g + 2.55), d[0], ref[:22] if ref else "BUS STOP", 0.16, 0, (0.98, 0.98, 0.98),
                 (0.04, 0.22, 0.58), both=True, pad=0.3, ph=0.42, depth=0.03)
    stats["bus_stops"] = len(nodes.get("bus_stop", []))

    # --- hydrants (OSM + one near ~60% of street corners without one), benches, bins
    hyd = [(x, y) for x, y, _ in nodes.get("hydrant", [])]
    hp_ = np.array(hyd) if hyd else np.zeros((0, 2))
    htree = STRtree(shapely.points(hp_)) if len(hp_) else None
    for i, cp in enumerate(corner_pts):
        if rng.random() < style["hydrant_rate"] and (htree is None or len(htree.query(Point(cp).buffer(40.0))) == 0):
            hyd.append((cp[0] + rng.uniform(-1.5, 1.5), cp[1] + rng.uniform(-1.5, 1.5)))
    for x, y in hyd:
        if shapely.contains_xy(SW, x, y) or city != "newyork":
            out["hydrants"].append(r2((x, y, zfoot(x, y))) + [round(float(rng.uniform(0, 360)), 1)])
    for key, dst in (("bench", "benches"), ("waste_basket", "bins")):
        for x, y, _ in nodes.get(key, []):
            q, d, _ = nearest_seg(np.array([x]), np.array([y]))
            z = zfoot(x, y)
            out[dst].append(r2((x, y, z)) + [yaw_of(d[0])])
    stats.update(hydrants=len(out["hydrants"]), benches=len(out["benches"]), bins=len(out["bins"]))

    # --- real bushes / hedges from OSM
    bld_tree_ = bld_tree
    fill_prep = FILL
    shapely.prepare(fill_prep)

    def blocked(X, Y):
        pts = shapely.points(X, Y)
        bad = np.zeros(len(X), bool)
        for tr in (bld_tree_, road_tree):
            pi, _ = tr.query(pts, predicate="within")
            bad[pi] = True
        bad |= shapely.contains_xy(fill_prep, X, Y)
        bad |= shapely.contains_xy(deck_cover, X, Y) & False
        return bad
    bush_list, bst = stx.bushes(oc.load_elements(raw, "bush_*.json.gz"), proj, G, half, blocked, on_sw)
    out["bushes"] = bush_list
    stats.update(bst)

    # --- crosswalks from OSM footway=crossing ways over the road slabs
    cw = 0
    for e in oc.load_elements(raw, "street_*.json.gz"):
        if e["type"] != "way" or "geometry" not in e or e.get("tags", {}).get("footway") != "crossing":
            continue
        c = oc.way_line(e, proj)
        if c is None or len(c) < 2:
            continue
        c = np.asarray(c, float)
        a, b = c[0], c[-1]
        L = float(np.hypot(*(b - a)))
        if L < 4 or L > 60:
            continue
        mid = (a + b) / 2
        top = road_top_at(np.array([mid[0]]), np.array([mid[1]]))[0]
        if not np.isfinite(top) or abs(mid[0]) > half - 30 or abs(mid[1]) > half - 30:
            continue
        d = unit(b - a)
        out["crosswalks"].append(r2((mid[0], mid[1], top + 0.012)) + [yaw_of(d), round(L, 2), 3.6])
        cw += 1
    stats["crosswalks"] = cw

    # --- glyph atlas + json
    os.makedirs(os.path.join(DATA, "streets"), exist_ok=True)
    png = f"streets/{city}_glyphs.png"
    cols, size = atlas.render(os.path.join(DATA, png))
    stats["glyphs"] = len(atlas.cells)
    stats["glyph_quads"] = sum(len(s["t"].replace(" ", "")) * (2 if s["two"] else 1) for s in out["signs"])
    doc = {"version": VERSION, "city": city, "drop_boxes": drop, "sidewalk_top_m": SIDEWALK_TOP,
           "sidewalk_tiles": tiles, "sidewalk_bin": sw_bin, "drop_cylinders": sorted(drop_cyl),
           "deck_top_tiles": deck_top_tiles, "deck_top_bin": f"streets/{city}_decktop.bin",
           "deck_side_tiles": deck_side_tiles, "deck_side_bin": f"streets/{city}_deckside.bin",
           "road_fill_tiles": fill_tiles, "road_fill_bin": f"streets/{city}_roadfill.bin", "atlas": dict(atlas.meta(), png=png, cols=cols, size=size),
           "night": style["night"], "lamp_style": style["lamp"], "stats": stats, "drive": style["drive"],
           "signal_horizontal": style["signal_horizontal"],
           "credits": ["Street furniture, business names, crossings, bridges / ramps, hedges and shrubs: "
                       "(c) OpenStreetMap contributors, ODbL 1.0"]
           + (["Sidewalks: NYC Planimetric Database (NYC Open Data, City of New York / OTI)"] if city == "newyork" else [])}
    doc.update(out)
    dst = os.path.join(DATA, f"{city}_street.json")
    with open(dst, "w") as fh:
        json.dump(doc, fh, separators=(",", ":"), ensure_ascii=False)
    print(f"  {city}: wrote {dst} ({os.path.getsize(dst) / 1e6:.1f} MB), atlas {size}px {len(atlas.cells)} glyphs, "
          f"{time.time() - t0:.0f}s", flush=True)
    print("  stats " + json.dumps(stats), flush=True)
    if preview:
        render_preview(city, doc, sw_polys, G, preview, layout)
    return doc


def shop_style(t, rng):
    """(font, text colour, panel colour, em height m) by category; colours sRGB-ish 0..1."""
    am, shop = t.get("amenity"), t.get("shop")
    pick = lambda opts: opts[int(rng.integers(len(opts)))]
    cream, gold, white, black = (0.96, 0.91, 0.78), (0.86, 0.70, 0.36), (0.97, 0.97, 0.96), (0.05, 0.05, 0.05)
    if am in ("restaurant", "food_court", "biergarten"):
        bg = pick([(0.42, 0.05, 0.06), (0.05, 0.22, 0.12), (0.06, 0.06, 0.06), (0.07, 0.10, 0.26), (0.30, 0.08, 0.14)])
        return 1, pick([cream, gold]), bg, 0.42
    if am == "cafe" or shop in ("coffee", "tea", "bakery", "pastry"):
        return pick([0, 1]), pick([cream, white]), pick([(0.25, 0.15, 0.09), (0.06, 0.20, 0.14), (0.10, 0.10, 0.10)]), 0.40
    if am in ("fast_food", "ice_cream"):
        return 0, pick([(1.0, 0.82, 0.10), white]), pick([(0.78, 0.08, 0.06), (0.85, 0.35, 0.05), (0.08, 0.30, 0.62)]), 0.44
    if am in ("bar", "pub", "nightclub"):
        return 1, pick([gold, (1.0, 0.35, 0.62), (0.40, 0.85, 1.0), cream]), pick([black, (0.12, 0.05, 0.03)]), 0.40
    if am in ("bank", "bureau_de_change"):
        return 0, white, pick([(0.02, 0.16, 0.42), (0.0, 0.32, 0.55), (0.55, 0.05, 0.10)]), 0.46
    if am in ("pharmacy", "clinic", "doctors", "dentist", "veterinary"):
        return 0, pick([(0.80, 0.06, 0.08), (0.05, 0.45, 0.22), (0.05, 0.25, 0.60)]), white, 0.42
    if t.get("tourism") in ("hotel", "hostel"):
        return 1, gold, black, 0.50
    if am in ("cinema", "theatre", "arts_centre") or t.get("tourism") in ("museum", "gallery"):
        return 1, pick([(1.0, 0.85, 0.40), white]), pick([(0.40, 0.02, 0.04), black]), 0.46
    if shop in ("supermarket", "convenience", "deli", "greengrocer", "butcher", "alcohol", "wine", "beverages"):
        return 0, white, pick([(0.70, 0.08, 0.08), (0.08, 0.42, 0.18), (0.10, 0.20, 0.55), (0.90, 0.55, 0.05)]), 0.46
    if shop in ("clothes", "shoes", "jewelry", "boutique", "fashion_accessories", "cosmetics", "beauty", "hairdresser", "perfumery"):
        return pick([0, 1]), pick([white, black, gold]), pick([black, white, (0.85, 0.82, 0.76), (0.12, 0.12, 0.14)]), 0.40
    bg = pick([(0.06, 0.06, 0.07), (0.90, 0.88, 0.84), (0.05, 0.18, 0.40), (0.35, 0.06, 0.08), (0.06, 0.26, 0.18), (0.60, 0.42, 0.10)])
    tc = black if sum(bg) > 1.8 else pick([white, cream, (1.0, 0.85, 0.3)])
    return 0, tc, bg, 0.42


def sidewalk_tiles(polys, G, half, tile=1000.0, binpath=None):
    """Triangulated sidewalk slabs (top at ground + SIDEWALK_TOP) with curb walls, chunked in tile x tile m.
    Written to one zlib'd binary (binpath): per tile int32 xyz cm (Unreal space), int8 normals, uint32 triangles
    (CCW seen from outside, plain math on x / y / z). Returns the tile index for the json."""
    buckets = {}
    for p in polys:
        c = p.representative_point()
        k = (int((c.x + half) // tile), int((c.y + half) // tile))
        buckets.setdefault(k, []).append(p)
    index, blobs, off = [], [], 0
    for k, ps in sorted(buckets.items()):
        V, N, T = [], [], []
        nv = 0
        for p in ps:
            p = shapely.orient_polygons(p.simplify(0.12))
            if p.is_empty or p.geom_type != "Polygon" or p.area < 2.0:
                continue
            ps8 = shapely.segmentize(p, 8.0)
            try:
                tri = shapely.constrained_delaunay_triangles(ps8)
            except Exception:
                continue
            A = np.array([np.asarray(t.exterior.coords)[:3] for t in tri.geoms])
            if len(A) == 0:
                continue
            cr = (A[:, 1, 0] - A[:, 0, 0]) * (A[:, 2, 1] - A[:, 0, 1]) - (A[:, 1, 1] - A[:, 0, 1]) * (A[:, 2, 0] - A[:, 0, 0])
            A[cr < 0] = A[cr < 0][:, ::-1]
            flat = A.reshape(-1, 2)
            uq, inv = np.unique(np.round(flat, 3), axis=0, return_inverse=True)
            z = G(uq[:, 0], uq[:, 1]) + SIDEWALK_TOP
            V.append(np.column_stack([uq, z]))
            N.append(np.tile([0, 0, 127], (len(uq), 1)))
            T.append(inv.reshape(-1, 3) + nv)
            nv += len(uq)
            # curb walls: one shared top / bottom vertex pair per ring vertex (outward = right of travel after orient)
            for ring in [ps8.exterior] + list(ps8.interiors):
                cc = np.asarray(ring.coords)[:-1]
                m = len(cc)
                if m < 3:
                    continue
                d = np.roll(cc, -1, axis=0) - cc
                L = np.maximum(np.hypot(d[:, 0], d[:, 1]), 1e-6)
                en = np.column_stack([d[:, 1], -d[:, 0]]) / L[:, None]          # edge normals
                vn = en + np.roll(en, 1, axis=0)
                vn /= np.maximum(np.hypot(vn[:, 0], vn[:, 1]), 1e-6)[:, None]
                zt = G(cc[:, 0], cc[:, 1]) + SIDEWALK_TOP
                top = np.column_stack([cc, zt])
                bot = np.column_stack([cc, zt - 0.45])
                V.append(np.vstack([top, bot]))
                n8 = np.column_stack([vn * 127, np.zeros(m)])
                N.append(np.vstack([n8, n8]))
                i = np.arange(m)
                j = (i + 1) % m
                a_t, b_t, a_b, b_b = i + nv, j + nv, i + m + nv, j + m + nv
                # quad (a_t, b_t, b_b, a_b): cross(b_t - a_t, b_b - a_t) = (d, 0) x (d, -h) -> right-hand normal for
                # outward = right of travel; emit (a_t, b_b, b_t) / (a_t, a_b, b_b) so the face points along en
                T.append(np.column_stack([a_t, b_b, b_t]))
                T.append(np.column_stack([a_t, a_b, b_b]))
                nv += 2 * m
        if not T:
            continue
        Vc = np.round(np.vstack(V) * 100.0).astype("<i4")
        Na = np.clip(np.vstack(N), -127, 127).astype(np.int8)
        Ta = np.vstack(T).astype("<u4")
        blob = zlib.compress(Vc.tobytes() + Na.tobytes() + Ta.tobytes(), 6)
        index.append({"k": list(k), "nv": int(len(Vc)), "nt": int(len(Ta)), "off": off, "len": len(blob)})
        blobs.append(blob)
        off += len(blob)
    if binpath:
        with open(binpath, "wb") as fh:
            for bl in blobs:
                fh.write(bl)
    return index


def render_preview(city, doc, polys, G, outdir, layout, center=None, span=420.0):
    """Top-down schematic (not an Unreal render): sidewalks, road slabs, buildings, lamps, signals, signs."""
    from PIL import Image, ImageDraw, ImageFont
    os.makedirs(outdir, exist_ok=True)
    if center is None:
        if city == "newyork":
            center = tuple(np.array(oc.Proj(*CITIES[city][:2]).xy(40.7398, -73.9918), float))   # Flatiron
        else:
            center = (0.0, 0.0)
    S = 2400
    sc = S / (2 * span)
    img = Image.new("RGB", (S, S), (60, 62, 66))
    dr = ImageDraw.Draw(img)
    tf = lambda x, y: ((x - center[0]) * sc + S / 2, (y - center[1]) * sc + S / 2)
    names = layout["box_materials"]
    win = sbox(center[0] - span, center[1] - span, center[0] + span, center[1] + span)
    for b in layout["boxes"]:
        if abs(b[0] - center[0]) > span + 60 or abs(b[1] - center[1]) > span + 60:
            continue
        mat = names[b[7]] if isinstance(b[7], int) else b[7]
        x, y, z, sx, sy, sz, yaw = b[:7]
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        pts = [tf(x + c * u - s * v, y + s * u + c * v) for u, v in ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2))]
        if mat.endswith("@road"):
            dr.polygon(pts, fill=(48, 48, 52))
    for p in polys:
        if not p.intersects(win):
            continue
        dr.polygon([tf(*q) for q in p.exterior.coords], fill=(190, 186, 178), outline=(120, 118, 112))
        for h in p.interiors:
            dr.polygon([tf(*q) for q in h.coords], fill=(60, 62, 66))
    for b in layout["boxes"]:
        if abs(b[0] - center[0]) > span + 60 or abs(b[1] - center[1]) > span + 60:
            continue
        mat = names[b[7]] if isinstance(b[7], int) else b[7]
        if "@fac_" not in mat and not mat.endswith(("@granite", "@stone_white")):
            continue
        x, y, z, sx, sy, sz, yaw = b[:7]
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        pts = [tf(x + c * u - s * v, y + s * u + c * v) for u, v in ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2))]
        dr.polygon(pts, fill=(150, 120, 110), outline=(90, 70, 64))
    for rec in doc["crosswalks"]:
        x, y, z, yaw, L, W = rec
        d = np.array([math.cos(math.radians(yaw)), math.sin(math.radians(yaw))])
        n = np.array([-d[1], d[0]])
        for k in np.arange(-L / 2 + 0.5, L / 2 - 0.3, 1.2):
            a = np.array([x, y]) + d * k
            dr.polygon([tf(*(a + n * W / 2)), tf(*(a + d * 0.6 + n * W / 2)), tf(*(a + d * 0.6 - n * W / 2)), tf(*(a - n * W / 2))], fill=(235, 235, 230))
    def dot(x, y, r, col):
        X, Y = tf(x, y)
        dr.ellipse([X - r, Y - r, X + r, Y + r], fill=col)
    for rec in doc["lamps"]:
        dot(rec[0], rec[1], 4, (255, 210, 120))
    for rec in doc["signals"]:
        dot(rec[0], rec[1], 6, (60, 220, 90))
    for rec in doc["hydrants"]:
        dot(rec[0], rec[1], 3, (230, 40, 40))
    try:
        fnt = ImageFont.truetype(FONTS[0][0], 15)
    except Exception:
        fnt = None
    for sgn in doc["signs"]:
        x, y = sgn["p"][:2]
        if abs(x - center[0]) > span or abs(y - center[1]) > span:
            continue
        X, Y = tf(x, y)
        dr.text((X, Y), sgn["t"], fill=(255, 255, 255) if sgn["two"] else (255, 230, 120), font=fnt, anchor="mm")
    dr.text((20, 20), f"{city} street detail, top-down schematic (NOT an Unreal render), {2 * span:.0f} m across",
            fill=(255, 255, 255), font=fnt)
    path = os.path.join(outdir, f"{city}_street_topdown.png")
    img.save(path)
    print(f"  preview {path}", flush=True)


if __name__ == "__main__":
    args = sys.argv[1:]
    prev = None
    if "--preview" in args:
        i = args.index("--preview")
        prev = args[i + 1]
        args = args[:i] + args[i + 2:]
    for c in args or ["newyork"]:
        build(c, prev)
