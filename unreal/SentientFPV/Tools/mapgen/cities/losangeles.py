"""Los Angeles: Santa Monica / Venice coast to Downtown and the LA River, north to Griffith Park and the hills.

Original map from open data (USGS 3DEP + OpenStreetMap). No game assets, no real company signage: the hillside
sign reads SENTIENT, billboards are blank or read SENTIENT FPV, tower crowns are plain light bands.
"""
import math

import numpy as np

CONFIG = {
    "center": (34.0388, -118.37385),
    "real_size_km": 28.0,
    "scale_h": 0.5,           # 28 km of LA in a 14 km map
    "scale_v": 0.6,           # heights x0.6: hills and towers stay tall relative to the 1:2 footprints
    "grid": 1281,             # 10.9 m terrain cells (21.9 m real), 8 x 8 Nanite tiles
    "seed": 9090,
    "dem": "3dep",
    "ocean": {"sea_level_cut_m": 0.6, "shore_depth_m": 1.2, "shelf_slope": 0.009, "max_depth_m": 60.0},
    "channels": [
        {"name": "Los Angeles River", "waterway": ("river",), "bottom_m": 52, "top_m": 92, "depth_m": 7.5, "lowflow_m": 14},
        {"name": "Ballona Creek", "waterway": ("stream", "river", "canal"), "bottom_m": 24, "top_m": 44, "depth_m": 5.5,
         "lowflow_m": 10},
    ],
    "max_buildings": 230000,
    "min_building_m2": 22,
    "tower_m": 60.0,
    "bands_m": 24.0,
    "helipad_m": 120.0,
    "spire_m": 300.0,
    "glass_share": 0.55,
    "tile_roof_share": 0.38,
    "lit_floor_share": 0.06,
    "window_glow": ["win_warm", "win_warm", "win_cool"],
    "deck_clearance_m": 6.0,
    "ramp_m": 45.0,
    "freeway_light_m": 42.0,
    "pier_deck_m": 6.0,
    "power_min_v": 60000,
    "max_power_towers": 1300,
    "billboard_text": "SENTIENT FPV",
    "billboard_every_m": 650.0,
    "billboard_stripes": ["neon_cyan", "neon_pink", "win_warm"],
    "dry_slope_deg": 15.0,
    "dry_above_m": 250.0,
    "mat": {
        "house": ["white_stucco", "white_stucco@cream", "beige_wall_001", "white_stucco@peach", "beige_wall_001@sand"],
        "roof_tile": "clay_roof_tiles",
        "office": ["painted_concrete", "beige_wall_001", "concrete_tile_facade", "dark_brick_wall", "white_stucco@cream",
                   "concrete_panels"],
        "tower": ["rectangular_facade_tiles", "concrete_panels", "concrete_tile_facade"],
        "glass": "metal_plate@glass",
        "industrial": ["concrete_panels@warm", "painted_concrete@grey"],
        "parking": "concrete_wall_008",
        "trim": "concrete_panels@trim",
        "roof_unit": "painted_concrete@unit",
        "helipad": "metal_plate@helipad",
        "steel": "rusty_metal_02@steel",
        "cable": "rusty_metal_02@cable",
        "insulator": "painted_concrete@insul",
        "road": "asphalt_02",
        "freeway": "asphalt_02@fwy",
        "barrier": "concrete_wall_008@barrier",
        "pillar": "concrete_wall_008@barrier",
        "channel": "concrete_wall_008@channel",
        "pier": "painted_concrete@pierwood",
        "piling": "concrete_wall_008@piling",
        "billboard": "painted_concrete@white",
        "billboard_ink": "metal_plate@ink",
        "landmark": "white_stucco@bright",
        "dome": "metal_plate@dome",
        "sign": "painted_concrete@sign",
        "ride": "rusty_metal_02@ride",
    },
    "vegetation": {"groups": {
        "street_trees": {"asset": "island_tree_02", "where": ["urban"], "count": 12000, "scale": (2.0, 3.0), "cull_m": [0, 1400]},
        "park_trees": {"asset": "island_tree_02", "where": ["grass"], "count": 3500, "scale": (2.2, 3.3), "cull_m": [0, 1400]},
        "jacaranda": {"asset": "jacaranda_tree", "where": ["urban", "grass"], "count": 1100, "scale": (0.38, 0.52),
                      "cull_m": [0, 1400]},
        "chaparral": {"asset": "searsia_lucida", "where": ["dry"], "count": 5500, "scale": (0.9, 1.6), "cull_m": [0, 1200],
                      "sink": 0.1},
    }},
    "palms": {"spacing_m": 14.0, "road_share": 0.16, "coast_m": 700.0, "max": 7000, "scale": (0.8, 1.25), "lean_deg": 5.0},
    "box_cull": {"detail_max_dim": 3.0, "detail_m": 900, "small_max_h": 9.0, "small_max_area": 260, "small_m": 4500},
    "gates": {
        "tower_gaps": 4,
        "underpass_focus": [],      # filled below from lat/lon (needs the projection)
        "channel_gates": {"Los Angeles River": 4, "Ballona Creek": 2},
    },
    "credits": [
        "Map data (c) OpenStreetMap contributors, ODbL 1.0 (openstreetmap.org/copyright)",
        "Elevation: USGS 3D Elevation Program (3DEP), public domain",
        "Textures and plant models: Poly Haven (polyhaven.com), CC0",
    ],
}

# real places (lat, lon)
SIGN = (34.13410, -118.32150)          # hillside letter sign on the south face of Mt Lee
SIGN_FACING_BEARING = 195.0            # the letters face SSW over the basin
OBSERVATORY = (34.11842, -118.30040)   # observatory on its ridge in Griffith Park
STACK = (34.06235, -118.24680)         # four-level interchange (101 / 110)
I10_I405 = (34.03070, -118.43060)
I10_I110 = (34.03780, -118.27300)
I10_LACIENEGA = (34.03500, -118.37700)
DOWNTOWN = (34.05060, -118.25500)
GRIFFITH_RIDGE = (34.12560, -118.31100)


def _xy(c, ll):
    x, y = c.proj.xy(ll[0], ll[1])
    return float(x), float(y)


def _yaw_from_bearing(b):
    return b - 90.0


# ----------------------------------------------------------------------------- terrain


def terrain_edits(c, h_real):
    """Level a pad for the observatory on its ridge (real metres)."""
    X, Y = c.grid_xy()
    ox, oy = _xy(c, OBSERVATORY)
    r = np.hypot(X - ox, Y - oy)
    i = int((oy + c.half) / c.sp)
    j = int((ox + c.half) / c.sp)
    zp = float(h_real[max(0, i - 2):i + 3, max(0, j - 2):j + 3].max())
    w = np.clip((44.0 - r) / 22.0, 0.0, 1.0)
    w = w * w * (3 - 2 * w)
    c.obs_pad_real = zp
    return h_real * (1 - w) + zp * w


# ----------------------------------------------------------------------------- reserve sites


def _santa_monica_pier(c):
    from shapely.geometry import Polygon
    for pts, t, _ in c.osm.ways(lambda t: t.get("man_made") == "pier" and t.get("name") == "Santa Monica Pier"):
        if len(pts) > 3:
            g = Polygon(pts).buffer(0)
            mrr = g.minimum_rotated_rectangle
            import realcity as R
            cx, cy, sx, sy, yaw = R.rect_of(mrr)
            # shore end = the end with higher ground
            ux, uy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
            a = (cx - ux * sx / 2, cy - uy * sx / 2)
            b = (cx + ux * sx / 2, cy + uy * sx / 2)
            if float(c.ground(*a)) < float(c.ground(*b)):
                a, b = b, a
                yaw += 180.0
                ux, uy = -ux, -uy
            return {"poly": g, "shore": a, "sea": b, "yaw": yaw, "u": (ux, uy), "len": sx, "width": sy, "c": (cx, cy)}
    return None


def reserve(c, mask):
    c.exclude = getattr(c, "exclude", [])
    ox, oy = _xy(c, OBSERVATORY)
    c.exclude.append((ox, oy, 46.0))
    mask.rect(ox, oy, 90, 90, 0)
    sx, sy = _xy(c, SIGN)
    mask.rect(sx, sy, 90, 40, _yaw_from_bearing(SIGN_FACING_BEARING))
    pier = _santa_monica_pier(c)
    c.la_pier = pier
    if pier:
        ux, uy = pier["u"]
        vx, vy = -uy, ux
        L = pier["len"]
        # pier ride site (wheel + coaster) near the sea half, south side
        for f in (0.30, 0.48):  # gate lanes under the deck: no pilings
            px, py = pier["shore"][0] + ux * L * f, pier["shore"][1] + uy * L * f
            for k in np.linspace(-pier["width"] / 2, pier["width"] / 2, 7):
                c.no_pilings.append((px + vx * k, py + vy * k, 3.2))
        wx, wy = pier["shore"][0] + ux * L * 0.62, pier["shore"][1] + uy * L * 0.62
        c.exclude.append((wx, wy, 26.0))
    c.focus["underpass"] = [_xy(c, p) for p in (STACK, I10_I405, I10_I110, I10_LACIENEGA)]
    c.cfg["gates"]["underpass_focus"] = c.focus["underpass"]


# ----------------------------------------------------------------------------- landmarks


def landmarks(c, mask):
    sign(c)
    observatory(c)
    pier_rides(c)


def sign(c):
    M = c.cfg["mat"]
    sx, sy = _xy(c, SIGN)
    face = _yaw_from_bearing(SIGN_FACING_BEARING)   # letters' front normal
    right = math.radians(face - 90)                  # reading direction (viewer's right)
    rx, ry = math.cos(right), math.sin(right)
    fx, fy = math.cos(math.radians(face)), math.sin(math.radians(face))
    word = "SENTIENT"
    hgt = 9.0
    cell = hgt / 7.0
    adv = 6 * cell + 1.2
    big_gap = 4.6          # wider slot between SENT and IENT to thread a gate
    total = adv * len(word) + big_gap
    centres = []
    u = -total / 2
    for i, ch in enumerate(word):
        if i == 4:
            u += big_gap
        lx, ly = sx + rx * (u + 2.5 * cell), sy + ry * (u + 2.5 * cell)
        offs = np.linspace(-3.2, 3.2, 5)
        gz = float(np.max(c.ground(lx + rx * offs, ly + ry * offs)))
        zb = gz + 0.8
        c.text(ch, lx, ly, zb, face, hgt, 0.45, M["sign"])
        # scaffold behind each letter (uphill side)
        for k in (-1.6, 1.6):
            ax, ay = lx + rx * k - fx * 0.5, ly + ry * k - fy * 0.5
            bx, by = ax - fx * 4.0, ay - fy * 4.0
            c.beam((ax, ay, zb + hgt * 0.75), (bx, by, float(c.ground(bx, by)) - 0.3), 0.18, 0.18, M["steel"])
            c.beam((ax, ay, zb + hgt * 0.15), (ax, ay, float(c.ground(ax, ay)) - 0.3), 0.16, 0.16, M["steel"])
        centres.append((lx, ly, zb))
        u += adv
    c.focus["sign"] = {"centres": centres, "face": face, "right": (rx, ry), "front": (fx, fy), "hgt": hgt, "gap_after": 3,
                       "adv": adv, "big_gap": big_gap}
    c.stats["sign"] = word


def observatory(c):
    M = c.cfg["mat"]
    ox, oy = _xy(c, OBSERVATORY)
    zp = c.obs_pad_real * c.sv
    W, D = M["landmark"], M["dome"]
    # front faces south (+y), long axis east-west
    c.box(ox, oy, zp + 3.5, 26.0, 12.0, 7.0, W)                       # central hall
    c.cylinder(ox, oy, zp + 9.0, 6.6, 4.0, W)                         # drum
    c.sphere(ox, oy, zp + 11.0, 6.6, D)                               # main dome
    c.box(ox, oy, zp + 11.2, 13.6, 13.6, 0.3, M["trim"])              # cornice ring (square, reads at speed)
    for s in (-1, 1):
        wx = ox + s * 18.0
        c.box(wx, oy, zp + 3.0, 10.0, 9.0, 6.0, W)                    # wings
        c.cylinder(wx, oy, zp + 7.2, 3.6, 2.4, W)
        c.sphere(wx, oy, zp + 8.4, 3.6, D)
        # colonnade linking the wings along the front, with a wide central opening
        for k in range(4):
            px = ox + s * (3.4 + k * 2.6)
            c.cylinder(px, oy + 8.6, zp + 2.5, 0.34, 5.0, W)
        c.box(ox + s * (3.4 + 1.5 * 2.6), oy + 8.6, zp + 5.25, 4 * 2.6, 2.0, 0.5, W)
    c.box(ox, oy + 7.4, zp + 0.15, 40.0, 3.0, 0.3, M["trim"])            # terrace
    # monument on the lawn
    mx, my = ox, oy + 30.0
    c.box(mx, my, zp + 0.6, 4.0, 4.0, 1.2, W)
    c.box(mx, my, zp + 6.0, 1.4, 1.4, 10.0, W)
    c.sphere(mx, my, zp + 11.4, 0.9, D)
    c.focus["observatory"] = (ox, oy, zp)
    c.stats["observatory"] = True


def pier_rides(c):
    pier = getattr(c, "la_pier", None)
    if not pier:
        c.notes.append("Santa Monica Pier polygon not found: no wheel / coaster")
        return
    M = c.cfg["mat"]
    deck = c.cfg.get("pier_deck_m", 6.0)
    ux, uy = pier["u"]
    vx, vy = -uy, ux
    L = pier["len"]
    side = -1.0 if (vy > 0) else 1.0    # the south side of the pier (+y is south)
    off = pier["width"] * 0.22 * side
    wx = pier["shore"][0] + ux * L * 0.62 + vx * off
    wy = pier["shore"][1] + uy * L * 0.62 + vy * off
    R, hub = 11.0, deck + 13.5
    ride = M["ride"]
    lights = ["neon_pink", "neon_cyan", "win_warm"]
    axis_yaw = math.degrees(math.atan2(vy, vx))          # wheel axle across the pier, wheel plane along it
    rims = []
    for s in (-1.0, 1.0):
        pts = []
        for k in range(24):
            th = 2 * math.pi * k / 24
            pts.append((wx + ux * R * math.cos(th) + vx * s, wy + uy * R * math.cos(th) + vy * s, hub + R * math.sin(th)))
        for k in range(24):
            c.beam(pts[k], pts[(k + 1) % 24], 0.28, 0.28, ride)
        for k in range(0, 24, 2):
            c.beam((wx + vx * s, wy + vy * s, hub), pts[k], 0.14, 0.14, ride)
        rims.append(pts)
    c.cylinder(wx, wy, hub, 0.7, 3.0, ride, 90.0, axis_yaw)
    for k in range(0, 24, 2):  # gondolas + rim lights
        x, y, z = rims[0][k]
        c.box(x + vx, y + vy, z - 1.0, 1.4, 1.6, 1.4, M["landmark"], axis_yaw)
        c.box(x, y, z, 0.4, 0.4, 0.4, lights[k // 2 % 3])
        x, y, z = rims[1][k + 1]
        c.box(x, y, z, 0.4, 0.4, 0.4, lights[(k // 2 + 1) % 3])
    for s in (-1.0, 1.0):      # A-frame legs
        for t in (-1.0, 1.0):
            c.beam((wx + ux * 6.0 * t + vx * 2.2 * s, wy + uy * 6.0 * t + vy * 2.2 * s, deck),
                   (wx + vx * 1.4 * s, wy + vy * 1.4 * s, hub), 0.45, 0.45, ride)
    # coaster: an oval with hills and one vertical loop, on the shore side of the wheel
    kx = pier["shore"][0] + ux * L * 0.47 + vx * off
    ky = pier["shore"][1] + uy * L * 0.47 + vy * off
    pts = []
    N = 72
    for k in range(N):
        t = 2 * math.pi * k / N
        a, b = 19.0 * math.cos(t), 6.0 * math.sin(t)
        z = deck + 7.5 + 4.0 * math.sin(2 * t) + 1.5 * math.sin(5 * t)
        pts.append((kx + ux * a + vx * b, ky + uy * a + vy * b, z))
    for k in range(N):
        c.beam(pts[k], pts[(k + 1) % N], 1.4, 0.25, ride)
        if k % 4 == 0:
            x, y, z = pts[k]
            c.box(x, y, (deck + z) / 2, 0.35, 0.35, z - deck, ride)
    lx, ly, lr = kx - ux * 4.0 + vx * 6.0, ky - uy * 4.0 + vy * 6.0, 4.5
    lp = [(lx + ux * lr * math.sin(2 * math.pi * k / 20), ly + uy * lr * math.sin(2 * math.pi * k / 20),
           deck + 7.5 + lr - lr * math.cos(2 * math.pi * k / 20)) for k in range(21)]
    for k in range(20):
        c.beam(lp[k], lp[k + 1], 1.2, 0.25, ride)
    c.focus["wheel"] = (wx, wy, hub, R)
    c.stats["pier_rides"] = "wheel + coaster"


# ----------------------------------------------------------------------------- gates + spawn


def gates(c):
    g = []
    pier = getattr(c, "la_pier", None)
    deck = c.cfg.get("pier_deck_m", 6.0)
    if pier:
        ux, uy = pier["u"]
        yaw_along_shore = pier["yaw"] + 90.0
        for i, f in enumerate((0.30, 0.48)):
            px, py = pier["shore"][0] + ux * pier["len"] * f, pier["shore"][1] + uy * pier["len"] * f
            g.append([px, py, 2.6, yaw_along_shore, 0.0, 4.0, 3.4, i % 4, "under_pier"])
        wx, wy, hub, R = c.focus.get("wheel", (0, 0, 0, 0))
        if R:
            g.append([wx - ux * 13.5, wy - uy * 13.5, deck + 3.5, pier["yaw"], 0.0, 4.5, 4.5, 2, "pier_deck"])
    s = c.focus.get("sign")
    if s:
        lx, ly, zb = s["centres"][3]
        rx, ry = s["right"]
        gx_, gy_ = lx + rx * (s["adv"] / 2 + s["big_gap"] / 2 - 0.6), ly + ry * (s["adv"] / 2 + s["big_gap"] / 2 - 0.6)
        g.append([gx_, gy_, zb + 3.2, s["face"], 0.0, 3.2, 5.0, 1, "sign_slot"])
        ex, ey, ez = s["centres"][-1]
        g.append([ex + rx * 14.0, ey + ry * 14.0, ez + 4.0, s["face"] - 90.0, 0.0, 6.0, 6.0, 3, "sign_end"])
    o = c.focus.get("observatory")
    if o:
        ox, oy, zp = o
        g.append([ox, oy + 8.6, zp + 2.2, 90.0, 0.0, 3.6, 3.4, 0, "observatory_arcade"])
        g.append([ox - 10.4, oy, zp + 9.3, 0.0, 0.0, 3.6, 3.6, 1, "observatory_roof"])
        g.append([ox, oy + 48.0, zp + 3.5, 90.0, 0.0, 6.0, 6.0, 2, "observatory_lawn"])
    rx_, ry_ = _xy(c, GRIFFITH_RIDGE)
    g.append([rx_, ry_, float(c.ground(rx_, ry_)) + 4.0, 20.0, 0.0, 6.0, 6.0, 3, "ridge"])
    sp = spawn(c)
    a = math.radians(sp[3])
    g.append([sp[0] + math.cos(a) * 30, sp[1] + math.sin(a) * 30, sp[2] + 3.0, sp[3], 0.0, 6.0, 5.0, 0, "beach"])
    return g


def spawn(c):
    pier = getattr(c, "la_pier", None)
    if pier:
        ux, uy = pier["u"]
        vx, vy = -uy, ux
        if vy < 0:
            vx, vy = -vx, -vy       # point south (+y)
        x0, y0 = pier["shore"][0] + ux * pier["len"] * 0.18, pier["shore"][1] + uy * pier["len"] * 0.18
        for d in range(60, 200, 5):
            x, y = x0 + vx * d, y0 + vy * d
            z = float(c.ground(x, y))
            if 1.0 < z < 6.0:
                yaw = math.degrees(math.atan2(y0 - y, x0 - x))
                return [x, y, z + 0.3, yaw]
    x, y = _xy(c, DOWNTOWN)
    return [x, y, float(c.ground(x, y)) + 0.5, 0.0]


def preview_views(c):
    """(name, (crop cx, cy, size, res), camera xyz, look-at xyz, fov) for realcity_preview."""
    dx, dy = _xy(c, DOWNTOWN)
    gz = float(c.ground(dx, dy))
    views = [("downtown", (dx + 150, dy - 150, 2600, 1.4), (dx - 650, dy + 620, gz + 150), (dx + 60, dy - 80, gz + 70), 62)]
    if "wheel" in c.focus:
        wx, wy, hub, R = c.focus["wheel"]
        views.append(("pier", (wx + 150, wy - 150, 1500, 0.7), (wx - 170, wy + 200, 38), (wx + 20, wy - 10, 8), 60))
    sx, sy = _xy(c, SIGN)
    ox, oy = _xy(c, OBSERVATORY)
    mx, my = (sx + ox) / 2, (sy + oy) / 2
    views.append(("hills", (mx, my - 200, 2800, 1.4), (mx - 200, my + 950, float(c.ground(mx, my)) + 230),
                  (mx, my - 80, float(c.ground(mx, my)) + 60), 62))
    views.append(("wide", (0.0, 0.0, c.size, 7.0), (-c.half - 600, c.half * 0.25, 650), (dx, dy, 40), 58))
    return views
