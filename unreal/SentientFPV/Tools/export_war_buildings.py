#!/usr/bin/env python3
"""Export the real city buildings War Mode turns into enterable interiors.

Writes unreal/SentientFPV/Content/WarData/Buildings_<Map>.txt, read at runtime by AFpvWarDirector:

    FPVBUILDINGS 1
    B <count>
    <type> <cx_cm> <cy_cm> <yaw_deg> <hx_cm> <hy_cm> <ground_cm> <top_cm> <open_mask> <tag> <name> <theme> <primary> <secondary> <trim>
    R <count>
    <x_cm> <y_cm> <z_cm>                         (centres of the layout boxes / cylinders that make up the
                                                  building: removed from the map's instanced meshes at runtime)

    [E <n> <x_cm> ...]                           (optional: real OSM entrance nodes on the -Y facade, local X)
    [I <n>                                       (optional: real OSM indoor=room|corridor|area outlines,
     <level> <kind> <x0> <y0> <x1> <y1>]          local axis-aligned cm rects; procedural layout elsewhere)

Frame: building-local -Y (south) faces the street the entrance opens onto. open_mask bits: 1 = -Y, 2 = +Y,
4 = -X, 8 = +X (sides with no neighbour within 3.5 m: windows / extra doors allowed). type is one of
Mall Florist Hardware Market Boutique Shop Cafe Office Apartment Warehouse. tag is the OSM tag that decided it
(or "heuristic"); name is the OSM name (ASCII, '_' for spaces, '-' when there is none). theme is the store palette
(real chain from OSM brand / name, or a rotating generic variant) with primary / secondary / trim sRGB hex colours
used for racking, fascia bands, endcaps, counters and light tint.

Selection: single-block buildings from the realcity / City layouts (one box from ground to roof, nothing stacked or
overlapping), flat ground, 12-90 m footprints, up to ~32 storeys, an open facade facing a drivable road from
Roads_<Map>.txt within 22 m, 200-1400 m around the spawn, spread out, with a quota per archetype. Archetypes come
from OSM building / shop / amenity / office tags (OpenStreetMap contributors, ODbL) where the outline matches,
footprint / height / facade heuristics otherwise. Run:
    /workspace/fpv-maps-venv/bin/python Tools/export_war_buildings.py [map ...]
"""
import json, math, os, sys, hashlib
import numpy as np
import shapely
from shapely.geometry import Polygon, LineString, Point
from shapely import STRtree

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "mapgen"))
DATA = os.path.join(HERE, "data")
OUT = os.path.join(HERE, "..", "Content", "WarData")
RAW = "/workspace/fpv-cities-data"
MAPS = {"City": "city", "NewYork": "newyork", "Tokyo": "tokyo", "LosAngeles": "losangeles", "Seattle": "seattle",
        "Jakarta": "jakarta", "Singapore": "singapore"}
OSM = {"newyork", "tokyo", "seattle", "jakarta", "singapore"}
ARCH = ["Mall", "Florist", "Hardware", "Market", "Boutique", "Shop", "Cafe", "Office", "Apartment", "Warehouse"]
QUOTA = {"Mall": 2, "Florist": 1, "Hardware": 1, "Market": 1, "Boutique": 1, "Shop": 1, "Cafe": 2, "Office": 3,
         "Apartment": 2, "Warehouse": 1}
RETAIL = ("Florist", "Hardware", "Market", "Boutique", "Shop", "Cafe")
# what a building of a given size could plausibly be (heuristic fill when tags are missing)
def compatible(c):
    H, area, w = c["H"], c["area"], min(c["hx"], c["hy"]) * 2
    out = []
    if area >= 1500 and 9.0 <= H <= 40.0 and w >= 28:
        out.append("Mall")
    if area >= 900 and H <= 16.0 and w >= 18:
        out += ["Warehouse", "Market", "Hardware"]
    if H <= 12.0 and area <= 1400:
        out += ["Florist", "Boutique", "Cafe", "Shop", "Hardware", "Market"]
    if H >= 10.0:
        out += ["Office", "Apartment"]
    return out
GLOWISH = ("win_", "neon", "aviation", "lamp", "flame", "deck_light", "ferry_light", "pool", "capsule", "crown")
NOT_BUILDING = ("asphalt", "deck", "pillar", "rail", "pole", "pier", "road", "fwy", "channel", "barrier", "helipad",
                "sign", "ride", "wheel", "hull", "frond", "skydeck", "red_paint", "zebra", "gold", "insul")


class Ground:
    def __init__(self, layout):
        n = layout["grid"]
        q = np.frombuffer(open(os.path.join(DATA, layout["heightmap"]), "rb").read(), dtype="<u2").reshape(n, n)
        self.Z = layout["z_min_m"] + q.astype(np.float64) * (layout["z_max_m"] - layout["z_min_m"]) / 65535.0
        self.n, self.sp = n, layout["spacing_m"]
        self.half = (n - 1) * self.sp / 2.0

    def __call__(self, x, y):
        fx = min(max((x + self.half) / self.sp, 0), self.n - 1.001)
        fy = min(max((y + self.half) / self.sp, 0), self.n - 1.001)
        ix, iy = int(fx), int(fy)
        tx, ty = fx - ix, fy - iy
        Z = self.Z
        return float(Z[iy, ix] * (1 - tx) * (1 - ty) + Z[iy, ix + 1] * tx * (1 - ty) + Z[iy + 1, ix] * (1 - tx) * ty
                     + Z[iy + 1, ix + 1] * tx * ty)


def obb(x, y, hx, hy, yaw):
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    return Polygon([(x + u * c - v * s, y + u * s + v * c) for u, v in ((-hx, -hy), (hx, -hy), (hx, hy), (-hx, hy))])


def to_local(px, py, x, y, yaw):
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    dx, dy = px - x, py - y
    return dx * c + dy * s, -dx * s + dy * c


def load_roads(map_name):
    path = os.path.join(OUT, f"Roads_{map_name}.txt")
    lines = open(path).read().split("\n")
    n = int(lines[2].split()[1])
    nodes = [tuple(float(v) / 100.0 for v in lines[3 + i].split()[:2]) for i in range(n)]
    m = int(lines[3 + n].split()[1])
    segs = []
    for i in range(m):
        a, b, hw, _ = lines[4 + n + i].split()
        segs.append((nodes[int(a)], nodes[int(b)], float(hw) / 100.0))
    return segs


def osm_index(city):
    import osmcity as oc
    from osmcity_fetch import CITIES
    lat0, lon0, _, _ = CITIES[city]
    proj = oc.Proj(lat0, lon0)
    polys, tags = [], []
    for e in oc.load_elements(os.path.join(RAW, city), "bld_*.json.gz"):
        t = e.get("tags", {})
        if not t.get("building") or t.get("building:part"):
            continue
        p = oc.element_polygon(e, proj)
        if p is None or p.is_empty or p.area < 60:
            continue
        polys.append(p)
        tags.append(t)
    return STRtree(polys), polys, tags


def indoor_index(city):
    """Real OSM entrance nodes and indoor=room|corridor|area polygons (with level) for a city, in layout metres."""
    import osmcity as oc
    from osmcity_fetch import CITIES
    lat0, lon0, _, _ = CITIES[city]
    proj = oc.Proj(lat0, lon0)
    ents, rooms = [], []
    for pat in ("bld_*.json.gz", "feat_*.json.gz"):
        for e in oc.load_elements(os.path.join(RAW, city), pat):
            t = e.get("tags", {})
            if e["type"] == "node" and ("entrance" in t or t.get("door") in ("yes", "automatic", "revolving", "sliding")):
                if t.get("entrance") in ("no", "emergency", "service", "garage") or "lat" not in e:
                    continue
                x, y = proj.xy(e["lat"], e["lon"])
                ents.append((float(x), float(y), 1 if t.get("entrance") == "main" else 0))
            elif t.get("indoor") in ("room", "corridor", "area"):
                p = oc.element_polygon(e, proj)
                if p is None or p.is_empty or p.area < 4:
                    continue
                lv = str(t.get("level", "0")).split(";")[0].strip()
                try:
                    lv = int(float(lv))
                except ValueError:
                    lv = 0
                if lv < 0:
                    continue
                rooms.append((p, lv, t["indoor"]))
    return ents, rooms


def real_layout(c, ents, rooms):
    """Local (final frame, cm) street-entrance offsets on the -Y facade and indoor rects for a picked building."""
    hx, hy, yaw = c["hx"], c["hy"], c["yaw"]
    ex = []
    for x, y, main in ents:
        if abs(x - c["x"]) > hx + hy + 5 or abs(y - c["y"]) > hx + hy + 5:
            continue
        lx, ly = to_local(x, y, c["x"], c["y"], yaw)
        if abs(lx) < hx - 2.0 and abs(ly + hy) < 3.0:
            ex.append((-main, round(lx * 100)))
    ex = [v for _, v in sorted(ex)][:3]
    rr = []
    for p, lv, kind in rooms:
        cx_, cy_ = p.centroid.x, p.centroid.y
        if abs(cx_ - c["x"]) > hx + hy or abs(cy_ - c["y"]) > hx + hy:
            continue
        pts = [to_local(x, y, c["x"], c["y"], yaw) for x, y in p.exterior.coords]
        xs, ys = [q[0] for q in pts], [q[1] for q in pts]
        x0, x1 = max(min(xs), -hx), min(max(xs), hx)
        y0, y1 = max(min(ys), -hy), min(max(ys), hy)
        if x1 - x0 < 1.5 or y1 - y0 < 1.5:
            continue
        rr.append((lv, kind, round(x0 * 100), round(y0 * 100), round(x1 * 100), round(y1 * 100)))
    return ex, rr[:60]


def clean_name(t):
    for k in ("name:en", "name"):
        v = t.get(k)
        if v and all(32 <= ord(ch) < 127 for ch in v):
            v = "".join(ch for ch in v if ch.isalnum() or ch in " &'-.").strip()
            if v:
                return v[:22].strip().replace(" ", "_")
    return "-"


SHOP_TYPE = {"mall": "Mall", "department_store": "Mall", "florist": "Florist", "garden_centre": "Florist",
             "hardware": "Hardware", "doityourself": "Hardware", "trade": "Hardware", "paint": "Hardware",
             "building_materials": "Hardware", "tools": "Hardware", "supermarket": "Market", "convenience": "Market",
             "grocery": "Market", "greengrocer": "Market", "general": "Market", "clothes": "Boutique",
             "shoes": "Boutique", "boutique": "Boutique", "fashion": "Boutique", "jewelry": "Boutique",
             "bag": "Boutique", "fashion_accessories": "Boutique", "bakery": "Cafe", "coffee": "Cafe",
             "pastry": "Cafe", "deli": "Cafe", "confectionery": "Cafe", "tea": "Cafe", "storage_rental": "Warehouse",
             "wholesale": "Warehouse"}


GENERIC_BUILDING = ("yes", "", None, "commercial", "retail", "residential", "apartments", "office")


def guessable(t):
    """Untagged / generic buildings may be given a plausible type; churches, mosques, schools, stations... may not."""
    if t is None:
        return True
    if t.get("amenity") or t.get("shop") or t.get("office") or t.get("tourism") or t.get("leisure") or t.get("religion"):
        return False
    return t.get("building") in GENERIC_BUILDING


# chain palettes: (match keys, theme, primary, secondary, trim)
BRANDS = [
    (("home depot",), "HomeDepot", "F96302", "D9D4CC", "3A3A3A"),
    (("lowe's", "lowes"), "Lowes", "004990", "F2F2F2", "9AA3AD"),
    (("target",), "Target", "CC0000", "FFFFFF", "E6E6E6"),
    (("walmart",), "Walmart", "0071CE", "FFC220", "F4F4F4"),
    (("costco",), "Costco", "E31837", "005DAA", "8C8C8C"),
    (("whole foods",), "WholeFoods", "00674B", "B07A45", "2B2B2B"),
    (("trader joe",), "TraderJoes", "C8102E", "A9773F", "2B2B2B"),
    (("starbucks",), "Starbucks", "00704A", "B5824E", "1E3932"),
    (("mcdonald",), "McDonalds", "DA291C", "FFC72C", "F2F2F2"),
    (("burger king",), "BurgerKing", "D62300", "F5EBDC", "502314"),
    (("wendy",), "Wendys", "E2203A", "F7F7F7", "0A2240"),
    (("cvs",), "CVS", "CC0000", "FFFFFF", "D9D9D9"),
    (("walgreens",), "Walgreens", "E31837", "FFFFFF", "D9D9D9"),
    (("duane reade",), "DuaneReade", "1F3F8F", "FFFFFF", "D9D9D9"),
    (("7-eleven", "7-11", "seven-eleven", "seven eleven", "セブン"), "SevenEleven", "F58220", "008163", "EE2526"),
    (("familymart", "family mart", "ファミリーマート"), "FamilyMart", "0067B1", "00A651", "FFFFFF"),
    (("lawson", "ローソン"), "Lawson", "0099D9", "FFFFFF", "1A3E8C"),
    (("uniqlo", "ユニクロ"), "Uniqlo", "E60012", "FFFFFF", "1A1A1A"),
    (("muji", "無印"), "Muji", "D8C3A0", "7F0019", "F2EDE4"),
    (("ikea",), "IKEA", "0058A3", "FFDB00", "F2F2F2"),
]
# rotating generic palettes so untagged stores never look copy-pasted
GENERIC = {
    "Hardware": [("OrangeHardware", "E8661A", "C9C2B8", "333333"), ("BlueHardware", "1D4F91", "EDEDED", "8F99A3"),
                 ("GreenHardware", "2E7D32", "F2E6C9", "3B3B3B")],
    "Market": [("RedWhiteMarket", "D0021B", "FFFFFF", "E0E0E0"), ("BlueYellowSuper", "0D5BA8", "FFC72C", "F2F2F2"),
               ("GreenOrganic", "3E7B3A", "B98A55", "2A2A2A")],
    "Shop": [("TealRetail", "00897B", "F5F5F5", "37474F"), ("MagentaRetail", "C2185B", "FFF3E0", "424242"),
             ("NavyRetail", "1A237E", "FFD54F", "ECEFF1")],
    "Cafe": [("EspressoCafe", "4E342E", "C8A27A", "1B1B1B"), ("MintCafe", "2A9D8F", "E9C46A", "264653"),
             ("BrickBistro", "9C2C1E", "D9B382", "2B2B2B")],
    "Boutique": [("NoirBoutique", "111111", "C9A35B", "EDE6DA"), ("BlushBoutique", "D98C9F", "F7EDE8", "3A3A3A"),
                 ("SageBoutique", "7D9471", "EFE9DD", "2E2E2E")],
    "Florist": [("RoseFlorist", "C2185B", "6A994E", "8D6E63"), ("SunFlorist", "F4A300", "4F772D", "A1887F")],
    "Mall": [("GalleriaMall", "B08D57", "F5F1E8", "2E2E2E"), ("NeonMall", "00B8D4", "FF4081", "1C1C1C")],
    "Office": [("SteelOffice", "607D8B", "ECEFF1", "263238"), ("WarmOffice", "8D6E63", "F5F0E8", "3E2723")],
    "Apartment": [("OakApartment", "A1754B", "F3E9DC", "4E342E"), ("SlateApartment", "546E7A", "ECE6DF", "37474F")],
    "Warehouse": [("YellowRack", "F2B705", "1F4E9A", "5A5A5A"), ("OrangeRack", "E35205", "2D5DA1", "5A5A5A")],
}
_generic_turn = {}


def theme_of(t, arch):
    keys = [(t or {}).get(k, "") for k in ("brand", "brand:en", "name:en", "name", "operator")]
    text = " ".join(k for k in keys if k).lower()
    if text:
        for match, key, p, s2, tr in BRANDS:
            if any(m in text for m in match):
                return key, p, s2, tr
    opts = GENERIC[arch]
    n = _generic_turn.get(arch, 0)
    _generic_turn[arch] = n + 1
    return opts[n % len(opts)]


def tag_archetype(t, h, area):
    """OSM tags -> (type, tag label) or None."""
    am = t.get("amenity")
    b = t.get("building", "")
    sh = t.get("shop")
    nm = (t.get("name:en") or t.get("name") or "").lower()
    if any(k in nm for k in ("storage", "warehouse", "logistics", "depot")) and h <= 22.0:
        return "Warehouse", "name"
    if any(k in nm for k in (" mall", "plaza", "shopping", "department")) and area >= 1500 and 9.0 <= h <= 45.0:
        return "Mall", "name"
    if sh in SHOP_TYPE:
        return SHOP_TYPE[sh], f"shop={sh}"
    if b in ("mall", "department_store"):
        return "Mall", f"building={b}"
    if b in ("retail", "commercial") and area >= 2000 and 9.0 <= h <= 40.0:
        return "Mall", f"building={b}"
    if b == "supermarket":
        return "Market", "building=supermarket"
    if am in ("cafe", "restaurant", "bar", "fast_food", "pub", "food_court", "ice_cream", "biergarten"):
        return "Cafe", f"amenity={am}"
    if sh or b in ("retail", "kiosk"):
        return "Shop", sh and f"shop={sh}" or f"building={b}"
    if b in ("warehouse", "industrial", "storage_tank", "hangar", "manufacture", "factory", "storage", "depot", "logistics"):
        return "Warehouse", f"building={b}"
    if t.get("office") or b in ("office", "government_office", "government"):
        return "Office", t.get("office") and f"office={t['office']}" or f"building={b}"
    if b in ("apartments", "residential", "dormitory", "hotel", "terrace", "flats"):
        return "Apartment", f"building={b}"
    if b == "commercial":
        return ("Office" if h >= 14.0 else ("Shop" if area < 900 else "Office")), "building=commercial"
    if b in ("house", "detached", "semidetached_house") and h >= 9.0:
        return "Apartment", f"building={b}"
    return None


def heuristic(mat, h, area, key):
    """Generic guess; the picker re-assigns heuristic buildings to whatever type is still missing (by size)."""
    r = int(hashlib.md5(key.encode()).hexdigest()[:6], 16) / float(0xFFFFFF)
    if h >= 26.0:
        return ("Office" if ("glass" in mat or "panel" in mat or "concrete" in mat or r < 0.55) else "Apartment"), "heuristic"
    if area >= 1100 and h <= 16.0:
        return "Warehouse", "heuristic"
    if h <= 9.5:
        return ("Shop" if r < 0.5 else "Cafe"), "heuristic"
    if "brick" in mat or "beige" in mat or "stucco" in mat or "white" in mat:
        return ("Apartment" if r < 0.75 else "Cafe"), "heuristic"
    return ("Office" if r < 0.5 else "Apartment"), "heuristic"


def export(map_name, verbose=True):
    city = MAPS[map_name]
    L = json.load(open(os.path.join(DATA, f"{city}.json")))
    G = Ground(L)
    names = L.get("box_materials")
    boxes = L["boxes"]
    mat = [names[b[7]] if names is not None and isinstance(b[7], int) else b[7] for b in boxes]
    B = np.array([b[:7] for b in boxes], float)
    X, Y, Z, SX, SY, SZ, YAW = B.T
    pitch = np.array([(b[8] if len(b) > 8 else 0.0) for b in boxes])
    roll = np.array([(b[9] if len(b) > 9 else 0.0) for b in boxes])
    sp = L["spawn"]
    sx0, sy0 = sp[0], sp[1]
    segs = load_roads(map_name)
    road_geoms = [LineString([a, b]).buffer(hw, cap_style=2) for a, b, hw in segs]
    road_tree = STRtree(road_geoms)
    osm = osm_index(city) if city in OSM else None

    def solid(i):
        m = mat[i]
        return SZ[i] > 2.5 and not any(g in m for g in GLOWISH) and abs(pitch[i]) < 1 and abs(roll[i]) < 1

    # structures standing on the ground (for overlap / neighbour tests)
    gz = np.array([G(x, y) for x, y in zip(X, Y)])
    bottom = Z - SZ / 2
    top = Z + SZ / 2
    struct_idx = [i for i in range(len(boxes)) if solid(i) and top[i] > gz[i] + 3.0 and bottom[i] < gz[i] + 4.0
                  and not any(k in mat[i] for k in ("asphalt", "road", "fwy"))]
    struct_polys = [obb(X[i], Y[i], SX[i] / 2, SY[i] / 2, YAW[i]) for i in struct_idx]
    struct_tree = STRtree(struct_polys)
    all_polys = None

    dist_sp = np.hypot(X - sx0, Y - sy0)
    cand = np.where((SZ >= 5.0) & (SX >= 12.0) & (SY >= 12.0) & (SX <= 120.0) & (SY <= 120.0) &
                    (dist_sp > 150.0) & (dist_sp < 2600.0) & (np.abs(pitch) < 0.5) & (np.abs(roll) < 0.5))[0]
    out = []
    rej = {}
    for i in cand:
        m = mat[i]
        if any(k in m for k in NOT_BUILDING) or any(g in m for g in GLOWISH):
            rej["material"] = rej.get("material", 0) + 1
            continue
        hx, hy, yaw = SX[i] / 2, SY[i] / 2, YAW[i]
        poly = obb(X[i], Y[i], hx, hy, yaw)
        corners = list(poly.exterior.coords)[:4]
        gs = [G(cx, cy) for cx, cy in corners] + [G(X[i], Y[i])]
        g_lo, g_hi = min(gs), max(gs)
        H = top[i] - g_hi
        if g_hi - g_lo > 1.5:
            rej["slope"] = rej.get("slope", 0) + 1
            continue
        if bottom[i] > g_lo + 0.6 or H < 5.0 or H > 140.0:
            rej["height"] = rej.get("height", 0) + 1
            continue
        # nothing overlapping (merged blocks, stepped towers, neighbours sharing the footprint)
        bad = False
        for k in struct_tree.query(poly, predicate="intersects"):
            j = struct_idx[k]
            if j == i:
                continue
            ia = poly.intersection(struct_polys[k]).area
            if ia > 1.0:
                bad = True
                break
        if bad:
            rej["overlap"] = rej.get("overlap", 0) + 1
            continue
        # stacked boxes above the roof bigger than roof clutter (setbacks / spires) -> not a simple block
        near = np.where((np.abs(X - X[i]) < hx + hy) & (np.abs(Y - Y[i]) < hx + hy) & (bottom > top[i] - 1.0))[0]
        stacked = False
        for j in near:
            if j == i:
                continue
            lx, ly = to_local(X[j], Y[j], X[i], Y[i], yaw)
            if abs(lx) < hx and abs(ly) < hy and SX[j] * SY[j] > 0.3 * SX[i] * SY[i] and SZ[j] > 3.0 and not any(g in mat[j] for g in GLOWISH):
                stacked = True
                break
        if stacked:
            rej["stacked"] = rej.get("stacked", 0) + 1
            continue
        # sides: open (no neighbour within 3.5 m) and road-facing (drivable road within 22 m)
        sides = {}
        for s, (ux, uy, half_len, depth_off) in {1: (0, -1, hx, hy), 2: (0, 1, hx, hy), 4: (-1, 0, hy, hx), 8: (1, 0, hy, hx)}.items():
            def strip(d0, d1, inset):
                pts = []
                for a, d in ((-half_len + inset, d0), (half_len - inset, d0), (half_len - inset, d1), (-half_len + inset, d1)):
                    lx_, ly_ = (a, depth_off + d) if ux == 0 else (depth_off + d, a)
                    if ux == 0 and uy < 0:
                        ly_ = -ly_
                    if uy == 0 and ux < 0:
                        lx_ = -lx_
                    c, s_ = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
                    pts.append((X[i] + lx_ * c - ly_ * s_, Y[i] + lx_ * s_ + ly_ * c))
                return Polygon(pts)
            near_strip = strip(0.15, 3.5, 0.8)
            neighbours = [k for k in struct_tree.query(near_strip, predicate="intersects") if struct_idx[k] != i]
            road_strip = strip(0.0, 22.0, min(3.0, half_len * 0.3))
            rd = road_tree.query(road_strip, predicate="intersects")
            dist = None
            if len(rd):
                face = strip(0.0, 0.05, min(3.0, half_len * 0.3))
                dist = min(face.distance(road_geoms[k]) for k in rd)
            sides[s] = (len(neighbours) == 0, dist)
        open_mask = sum(s for s, (ok, _) in sides.items() if ok)
        facing = [(d, s) for s, (ok, d) in sides.items() if ok and d is not None and d > 0.05]
        if not facing:
            rej["no-street"] = rej.get("no-street", 0) + 1
            continue
        d_road, ent = min(facing)
        # archetype
        area = SX[i] * SY[i]
        arch = None
        name = "-"
        osm_t = None
        if osm is not None:
            tree, polys, tags = osm
            best, best_iou = None, 0.0
            for k in tree.query(poly, predicate="intersects"):
                q = polys[k]
                try:
                    inter = poly.intersection(q).area
                except Exception:
                    continue
                iou = inter / max(poly.union(q).area, 1e-6)
                if iou > best_iou:
                    best, best_iou = k, iou
            if best is not None and best_iou > 0.55:
                osm_t = tags[best]
                arch = tag_archetype(osm_t, H, area)
                if arch is not None:
                    name = clean_name(osm_t)
        if arch is None:
            if not guessable(osm_t):
                rej["non-commercial"] = rej.get("non-commercial", 0) + 1
                continue
            arch = heuristic(m, H, area, f"{map_name}{i}")
        a, tag = arch
        # Warehouse: needs room for racking + a rollup door; office / apartment: at least 3 storeys
        if a == "Warehouse" and (min(SX[i], SY[i]) < 18.0 or H > 22.0):
            a, tag = ("Office" if H > 14 else "Shop"), tag + "~"
        if a == "Mall" and (min(SX[i], SY[i]) < 26.0 or H < 8.0):
            a, tag = "Shop", tag + "~"
        if a == "Mall" and H > 45.0:
            a, tag = "Office", tag + "~"
        if a == "Office" and H < 7.0:
            a, tag = "Shop", tag + "~"
        if a == "Apartment" and H < 6.0:
            rej["low-apartment"] = rej.get("low-apartment", 0) + 1
            continue
        if a in RETAIL and H > 30.0:
            a, tag = "Office", tag + "~"
        if a not in ("Mall", "Warehouse") and max(SX[i], SY[i]) > 90.0:
            rej["too-big"] = rej.get("too-big", 0) + 1
            continue
        # rotate so local -Y faces the entrance side
        ryaw = {1: 0.0, 2: 180.0, 4: -90.0, 8: 90.0}[ent]
        bx, by = (hx, hy) if ent in (1, 2) else (hy, hx)
        remap = {1: {1: 1, 2: 2, 4: 4, 8: 8}, 2: {1: 2, 2: 1, 4: 8, 8: 4},
                 4: {4: 1, 8: 2, 2: 4, 1: 8}, 8: {8: 1, 4: 2, 1: 4, 2: 8}}[ent]
        mask2 = sum(remap[s] for s in (1, 2, 4, 8) if open_mask & s)
        branded = osm_t is not None and any(any(m in " ".join(str(osm_t.get(k, "")) for k in ("brand", "name", "name:en")).lower() for m in b[0]) for b in BRANDS)
        score = 1.0 + (3.0 if branded else 0.0) + (2.0 if not tag.startswith("heuristic") else 0.0) + (1.0 if name != "-" else 0.0)             + (1.0 if d_road < 10.0 else 0.0) - dist_sp[i] / 1300.0 + (1.0 if a == "Mall" else 0.0)
        if H > 40:
            score += 1.5
        out.append({"i": int(i), "arch": a, "tag": tag, "x": X[i], "y": Y[i], "yaw": (yaw + ryaw + 180.0) % 360.0 - 180.0,
                    "hx": bx, "hy": by, "g": g_hi, "glo": g_lo, "top": top[i], "mask": mask2, "score": score, "H": H, "mat": m,
                    "road": d_road, "poly": poly, "open_raw": open_mask, "name": name, "area": area, "osm_t": osm_t})
    # pick: quota per archetype, spread out, at least one tall office / apartment when there is one
    out.sort(key=lambda c: -c["score"])
    picked = []
    count = {a: 0 for a in ARCH}

    def far(c, min_d):
        return all(math.hypot(c["x"] - p["x"], c["y"] - p["y"]) > min_d for p in picked)
    tall = [c for c in out if c["arch"] in ("Office", "Apartment") and c["H"] >= 45.0]
    if tall:
        tall.sort(key=lambda c: (-c["H"] if c["H"] <= 130 else 0) - c["score"])
        picked.append(tall[0])
        count[tall[0]["arch"]] += 1
    real = [c for c in out if not c["tag"].startswith("heuristic")]
    guess = [c for c in out if c["tag"].startswith("heuristic")]
    for min_d in (140.0, 90.0, 60.0):
        for c in real:
            if c in picked or count[c["arch"]] >= QUOTA[c["arch"]] or not far(c, min_d):
                continue
            picked.append(c)
            count[c["arch"]] += 1
    # fill the types OSM didn't cover with size-plausible untagged buildings (nearest the spawn first)
    guess.sort(key=lambda c: -c["score"])
    for min_d in (140.0, 90.0, 60.0):
        for a in ARCH:
            while count[a] < QUOTA[a]:
                pick = next((c for c in guess if c not in picked and a in compatible(c) and far(c, min_d)), None)
                if pick is None:
                    break
                pick["arch"] = a
                picked.append(pick)
                count[a] += 1
    # removal sets: every layout box / cylinder / sphere that belongs to the block (facade strips, roofs, tanks)
    cyl = L.get("cylinders", [])
    sph = L.get("spheres", [])
    for c in picked:
        i = c["i"]
        hx0, hy0, yaw0 = SX[i] / 2, SY[i] / 2, YAW[i]
        exp = 1.2
        rem = []
        cand_j = np.where((np.abs(X - X[i]) < hx0 + hy0 + 3) & (np.abs(Y - Y[i]) < hx0 + hy0 + 3))[0]
        for j in cand_j:
            lx, ly = to_local(X[j], Y[j], X[i], Y[i], yaw0)
            if abs(lx) > hx0 + exp or abs(ly) > hy0 + exp:
                continue
            if Z[j] < c["glo"] - 4.0 or Z[j] > top[i] + 30.0:
                continue
            if SZ[j] < 0.8 and top[j] < c["glo"] + 0.8 and j != i:
                continue                      # ground slabs / kerbs
            rr = math.hypot(SX[j], SY[j]) / 2
            if j != i and (abs(lx) + min(rr, max(SX[j], SY[j]) / 2) > hx0 + 2.0 + max(SX[j], SY[j]) / 2 or rr > max(hx0, hy0) * 1.6):
                continue
            rem.append((X[j], Y[j], Z[j]))
        for cy_ in cyl:
            x, y, z, r = cy_[0], cy_[1], cy_[2], cy_[3]
            lx, ly = to_local(x, y, X[i], Y[i], yaw0)
            if abs(lx) <= hx0 + exp and abs(ly) <= hy0 + exp and c["glo"] - 4 < z < top[i] + 30 and r < max(hx0, hy0):
                rem.append((x, y, z))
        for s_ in sph:
            x, y, z, r = s_[0], s_[1], s_[2], s_[3]
            lx, ly = to_local(x, y, X[i], Y[i], yaw0)
            if abs(lx) <= hx0 + exp and abs(ly) <= hy0 + exp and c["glo"] - 4 < z < top[i] + 30:
                rem.append((x, y, z))
        c["rem"] = rem
    _generic_turn.clear()
    for k, v in GENERIC.items():
        _generic_turn[k] = int(hashlib.md5((map_name + k).encode()).hexdigest()[:4], 16) % len(v)
    for c in picked:
        c["theme"] = theme_of(c["osm_t"] if not c["tag"].startswith("heuristic") else None, c["arch"])
    ents, irooms = indoor_index(city) if city in OSM else ([], [])
    n_real = 0
    for c in picked:
        c["ent"], c["rooms"] = real_layout(c, ents, irooms)
        n_real += 1 if (c["ent"] or c["rooms"]) else 0
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, f"Buildings_{map_name}.txt")
    with open(path, "w") as f:
        f.write("FPVBUILDINGS 1\n")
        f.write(f"B {len(picked)}\n")
        for c in picked:
            f.write(f"{c['arch']} {round(c['x'] * 100)} {round(c['y'] * 100)} {c['yaw']:.2f} {round(c['hx'] * 100)} {round(c['hy'] * 100)} "
                    f"{round(c['g'] * 100)} {round(c['top'] * 100)} {c['mask']} {c['tag'].replace(' ', '_')} {c['name']} {' '.join(c['theme'])}\n")
            f.write(f"R {len(c['rem'])}\n")
            for x, y, z in c["rem"]:
                f.write(f"{round(x * 100, 1)} {round(y * 100, 1)} {round(z * 100, 1)}\n")
            if c["ent"]:
                f.write("E " + " ".join(str(v) for v in [len(c["ent"])] + c["ent"]) + "\n")
            if c["rooms"]:
                f.write(f"I {len(c['rooms'])}\n")
                for lv, kind, x0, y0, x1, y1 in c["rooms"]:
                    f.write(f"{lv} {kind} {x0} {y0} {x1} {y1}\n")
    if verbose:
        summ = ", ".join(f"{a} {count[a]}" for a in ARCH)
        print(f"  {map_name}: real OSM entrances / indoor rooms on {n_real} of {len(picked)} picks ({len(ents)} entrance nodes, {len(irooms)} indoor polys in city)")
        print(f"  {map_name}: {len(cand)} candidates -> {len(out)} usable (rejects {rej}) -> picked {len(picked)}: {summ}")
        for c in picked:
            print(f"     {c['arch']:9s} {c['theme'][0]:15s} {c['tag']:22s} {c['name'][:20]:20s} {2 * c['hx']:5.1f} x {2 * c['hy']:5.1f} m, {c['H']:5.1f} m tall, "
                  f"{math.hypot(c['x'] - sx0, c['y'] - sy0):5.0f} m from spawn, road {c['road']:4.1f} m, open {c['mask']:2d}, {len(c['rem'])} parts, {c['mat']}")
    return picked


if __name__ == "__main__":
    want = sys.argv[1:] or list(MAPS)
    for m in want:
        export(m)
