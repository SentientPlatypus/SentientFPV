"""Cornell University, Ithaca NY: West / Central / North campus, the Engineering and Arts quads, Libe Slope,
Beebe Lake, Fall Creek and Cascadilla gorges and Collegetown, 4.8 x 4.8 km at 1:1.

Open data only:
  - terrain: USGS 3DEP seamless DEM from the 3DEP ImageServer at ~2.5 m (1 m lidar DEM underneath), public domain
  - footprints, roads, paths, water, parks, bridges: OpenStreetMap (ODbL), fetched 2026-12-21
Landmarks are procedural silhouettes from published dimensions (no logos or signage).

    python3 osmcity_fetch.py cornell && python3 osmcity_fetch.py --street cornell
    python3 osmcities_main.py --only Cornell --preview /workspace/fpv-cornell/preview
"""
import gzip
import json
import math
import os
import time

import numpy as np
import shapely
from shapely.geometry import LineString, Point, Polygon
from shapely.ops import unary_union

import osmcity as oc
from osmcity import City, mrr, polys_of

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("FPV_DATA_OUT", os.path.normpath(os.path.join(HERE, "..", "data")))
RAW = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")

CENTER = (42.4496, -76.4842)
HALF = 2400.0
GRID = 2049                      # 2.34 m terrain cells

CREDITS = ["Map data (c) OpenStreetMap contributors, ODbL 1.0 (openstreetmap.org/copyright)",
           "Elevation: USGS 3D Elevation Program (3DEP) 1 m lidar DEM (seamless), public domain"]


def frame(cx, cy, yaw):
    a = math.radians(yaw)
    ca, sa = math.cos(a), math.sin(a)

    def W(u, v):
        return cx + u * ca - v * sa, cy + u * sa + v * ca
    return W


def lbox(k, W, yaw, u, v, z0, z1, su, sv, mat, dyaw=0.0, pitch=0.0):
    x, y = W(u, v)
    if pitch:
        k.box(x, y, (z0 + z1) / 2, su, sv, z1 - z0, mat, yaw + dyaw, pitch)
    else:
        k.box_z(x, y, z0, z1, su, sv, mat, yaw + dyaw)


def by_name(c, name):
    for r in c.recs:
        if r["t"].get("name") == name:
            return r
    return None


def by_id(c, oid):
    for r in c.recs:
        if r["id"] == oid:
            return r
    return None


def rec_frame(r):
    cx, cy, L, Wd, ang = mrr(r["poly"])
    return cx, cy, L, Wd, ang


def ground_min(c, poly):
    xs, ys = poly.exterior.xy
    zs = [float(c.ground(x, y)) for x, y in zip(xs, ys)]
    cc = poly.centroid
    zs.append(float(c.ground(cc.x, cc.y)))
    return min(zs)


def drop_rec(c, r):
    if r is not None and r in c.recs:
        c.recs.remove(r)


def DECOMP(p, max_rects=6, min_res=1.5):
    out = []
    for q in polys_of(p):
        out += oc.decompose(q, max_rects=max_rects, min_res=min_res)
    return out


def pyramid(k, x, y, z0, h, s, mat, yaw=0.0, steps=None):
    """Square pyramid approximated by stacked shrinking slabs (reads as a spire from the air)."""
    steps = steps or max(6, int(h / 0.9))
    for i in range(steps):
        f0, f1 = i / steps, (i + 1) / steps
        si = s * (1.0 - f0) + 0.15
        k.box_z(x, y, z0 + h * f0, z0 + h * f1 + 0.02, si, si, mat, yaw)


def gable(k, W, yaw, u0, u1, v, z_eave, rise, half_w, mat, along_u=True):
    """Gable roof prism: a 45-degree rotated box (diamond) like the generator's house roofs."""
    s = half_w * math.sqrt(2.0) * 1.02
    if along_u:
        x, y = W((u0 + u1) / 2, v)
        k.box(x, y, z_eave + rise * 0.5 - half_w * 0.5 + half_w * 0.5, s, (u1 - u0), s, mat, yaw - 90.0 + 0.0, 45.0)
    else:
        x, y = W(u0, (v) )


# ============================================================================= landmarks

def mcgraw_tower(c):
    """McGraw Tower (1891), 52 m: square stone shaft with corner turrets, clock stage with four lit faces,
    open belfry and a red-tiled pyramidal spire."""
    k = c.kit
    r = by_name(c, "McGraw Tower")
    if r is None:
        print("  McGraw Tower not found")
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    yaw = ang
    W = frame(cx, cy, yaw)
    s = 7.6
    stone, trim = "granite", "fac_stone"
    k.box_z(cx, cy, g - 2.0, g + 3.0, s + 1.6, s + 1.6, stone, yaw)            # base
    k.box_z(cx, cy, g + 3.0, g + 33.5, s, s, stone, yaw)                         # shaft
    for u in (-1, 1):
        for v in (-1, 1):                                                        # corner turrets / buttresses
            x, y = W(u * s / 2, v * s / 2)
            k.box_z(x, y, g - 1.0, g + 35.0, 1.7, 1.7, trim, yaw)
    for z in (9.0, 16.0, 23.0, 30.0):                                             # string courses
        k.box_z(cx, cy, g + z, g + z + 0.35, s + 0.5, s + 0.5, trim, yaw)
    # tall lancet windows on each face (dark)
    for z0, z1 in ((6.0, 9.0), (12.0, 16.0), (19.0, 23.0), (25.5, 29.5)):
        for (u, v, su, sv) in ((s / 2, 0, 0.25, 1.3), (-s / 2, 0, 0.25, 1.3), (0, s / 2, 1.3, 0.25), (0, -s / 2, 1.3, 0.25)):
            x, y = W(u * 1.005, v * 1.005)
            k.box_z(x, y, g + z0, g + z1, su, sv, "fac_black", yaw)
    # clock stage
    k.box_z(cx, cy, g + 33.5, g + 39.6, s + 0.6, s + 0.6, stone, yaw)
    for (u, v, su, sv, dyaw) in ((1, 0, 0.3, 3.6, 0), (-1, 0, 0.3, 3.6, 0), (0, 1, 3.6, 0.3, 0), (0, -1, 3.6, 0.3, 0)):
        x, y = W(u * (s + 0.6) / 2 + u * 0.05, v * (s + 0.6) / 2 + v * 0.05)
        k.box_z(x, y, g + 34.6, g + 38.4, su * 1.1, sv * 1.1, "win_warm", yaw)    # lit clock face (square; disc below)
        # disc: thin cylinder lying on the face
        if u:
            k.cylinder(x + u * 0.12, y, g + 36.5, 1.75, 0.18, "win_warm", 90.0, yaw)
        else:
            k.cylinder(x, y + v * 0.12, g + 36.5, 1.75, 0.18, "win_warm", 90.0, yaw + 90.0)
    k.box_z(cx, cy, g + 39.6, g + 40.4, s + 1.4, s + 1.4, trim, yaw)            # cornice
    # belfry: corner piers with open arches
    for u in (-1, 1):
        for v in (-1, 1):
            x, y = W(u * (s / 2 - 0.5), v * (s / 2 - 0.5))
            k.box_z(x, y, g + 40.4, g + 45.0, 1.6, 1.6, stone, yaw)
    k.box_z(cx, cy, g + 40.4, g + 44.8, 3.2, 3.2, "fac_black", yaw)             # dark bell chamber
    k.box_z(cx, cy, g + 45.0, g + 46.0, s + 0.8, s + 0.8, trim, yaw)
    pyramid(k, cx, cy, g + 46.0, 7.2, s + 0.6, "roof_clay", yaw, steps=12)
    x, y = cx, cy
    k.cyl_z(x, y, g + 53.0, g + 54.6, 0.18, "steel_dark")
    c.focus["mcgraw"] = (cx, cy, g)
    print(f"  McGraw Tower at ({cx:.0f},{cy:.0f}) g {g:.1f}")
    return cx, cy, g


def uris_library(c):
    """Uris Library (1891): grey stone, steep slate roofs, attached to McGraw on its south side."""
    r = by_name(c, "Uris Library")
    if r is None:
        return
    k = c.kit
    cx, cy, L, Wd, ang = rec_frame(r)
    g = ground_min(c, r["poly"])
    top = g + r.get("h", 20.0)
    # slate hip roof: stepped slabs
    for i in range(5):
        f = i / 5.0
        k.box_z(cx, cy, top + i * 0.8, top + (i + 1) * 0.8 + 0.02, max(L - 4 - f * (L - 8), 3), max(Wd - 4 - f * (Wd - 8), 3),
                "roof_grey", ang)


def bowers_cis(c):
    """Ann S. Bowers College of Computing and Information Science building (opened Oct 2025) next to Gates Hall:
    glass lower floors, warm timber-clad upper volume cantilevered out over the quad, roof terrace."""
    k = c.kit
    r = by_name(c, "Computing and Information Science Building")
    if r is None:
        print("  Bowers CIS not found")
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    yaw = ang
    W = frame(cx, cy, yaw)
    # lower two floors: glass curtain wall, slightly inset
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"], max_rects=6, min_res=1.5):
        k.box_z(u, v, g - 1.5, g + 8.6, su, sv, "fac_glass", ryaw)
    # upper volume: timber / warm panel, cantilevered 3 m past the footprint on the long sides
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"].buffer(2.2, join_style=2), max_rects=6, min_res=1.5):
        k.box_z(u, v, g + 8.6, g + 21.5, su, sv, "fac_wood", ryaw)
    # vertical timber fins on the upper volume
    ring_pts = list(r["poly"].buffer(2.3, join_style=2).exterior.coords)
    for (x0, y0), (x1, y1) in zip(ring_pts[:-1], ring_pts[1:]):
        seg = math.hypot(x1 - x0, y1 - y0)
        n = int(seg / 2.4)
        a = math.degrees(math.atan2(y1 - y0, x1 - x0))
        for i in range(n):
            t = (i + 0.5) / max(n, 1)
            k.box_z(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, g + 9.0, g + 21.2, 0.28, 0.45, "fac_beige", a + 90.0)
    # roof slab + parapet, penthouse
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"].buffer(2.6, join_style=2), max_rects=6, min_res=1.5):
        k.box_z(u, v, g + 21.5, g + 22.2, su, sv, "steel_dark", ryaw)
    lbox(k, W, yaw, L * 0.2, 0.0, g + 22.2, g + 25.0, 14.0, 9.0, "fac_panel")
    c.focus["bowers"] = (cx, cy, g)
    print(f"  Bowers CIS at ({cx:.0f},{cy:.0f}) g {g:.1f} L {L:.0f} W {Wd:.0f} ang {ang:.0f}")
    return cx, cy, g


def gates_hall(c):
    """Gates Hall: glass and steel, upper floors cantilevered over a recessed glass base, steel brise-soleil."""
    k = c.kit
    r = by_name(c, "Bill and Melinda Gates Hall")
    if r is None:
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"].buffer(-1.8, join_style=2), max_rects=6, min_res=1.5):
        k.box_z(u, v, g - 1.5, g + 5.0, su, sv, "fac_glass2", ryaw)
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"].buffer(1.2, join_style=2), max_rects=6, min_res=1.5):
        k.box_z(u, v, g + 5.0, g + 20.0, su, sv, "fac_glass", ryaw)
    # horizontal steel louvres
    ring_pts = list(r["poly"].buffer(1.35, join_style=2).exterior.coords)
    for z in np.arange(6.2, 19.8, 1.6):
        for (x0, y0), (x1, y1) in zip(ring_pts[:-1], ring_pts[1:]):
            seg = math.hypot(x1 - x0, y1 - y0)
            if seg < 1.0:
                continue
            a = math.degrees(math.atan2(y1 - y0, x1 - x0))
            k.box((x0 + x1) / 2, (y0 + y1) / 2, g + z, seg, 0.5, 0.18, "white_steel", a)
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"].buffer(1.4, join_style=2), max_rects=6, min_res=1.5):
        k.box_z(u, v, g + 20.0, g + 20.8, su, sv, "roof_dark", ryaw)
    c.focus["gates"] = (cx, cy, g)
    print(f"  Gates Hall at ({cx:.0f},{cy:.0f}) g {g:.1f}")
    return cx, cy, g


def sage_chapel(c):
    """Sage Chapel: stone nave with a steep slate roof and the square corner tower with its tall spire."""
    k = c.kit
    r = by_name(c, "Sage Chapel")
    if r is None:
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    yaw = ang
    W = frame(cx, cy, yaw)
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"], max_rects=6, min_res=1.5):
        k.box_z(u, v, g - 1.5, g + 9.5, su, sv, "granite", ryaw)
    # steep gable roof along the long axis (u)
    ridge = g + 9.5
    s = (Wd / 2) * math.sqrt(2.0) * 1.0
    k.box(cx, cy, ridge + 2.2, s, L - 1.0, s, "roof_grey", yaw - 90.0, 45.0)
    # tower at the west end (Arts Quad side, -u if u points east... choose the end nearer the quad centre)
    qx, qy = c.ll(42.4490, -76.4848)
    ends = [W(-L / 2 + 3.0, -Wd / 2 + 3.0), W(L / 2 - 3.0, -Wd / 2 + 3.0)]
    tx, ty = min(ends, key=lambda p: math.hypot(p[0] - qx, p[1] - qy))
    k.box_z(tx, ty, g - 1.0, g + 22.0, 6.4, 6.4, "granite", yaw)
    for u in (-1, 1):
        for v in (-1, 1):
            x, y = frame(tx, ty, yaw)(u * 3.2, v * 3.2)
            k.box_z(x, y, g - 1.0, g + 23.0, 1.1, 1.1, "fac_stone", yaw)
    k.box_z(tx, ty, g + 22.0, g + 23.2, 7.2, 7.2, "fac_stone", yaw)
    pyramid(k, tx, ty, g + 23.2, 17.0, 6.6, "roof_grey", yaw, steps=16)
    c.focus["sage"] = (cx, cy, g)
    print(f"  Sage Chapel at ({cx:.0f},{cy:.0f}) g {g:.1f} L {L:.0f} W {Wd:.0f}")
    return cx, cy, g


def bradfield_hall(c):
    """Bradfield Hall (Ag Quad): tall brick tower, ~11 storeys, flat roof with a lighter parapet."""
    k = c.kit
    r = by_name(c, "Bradfield Hall")
    if r is None:
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    H = 46.0
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"], max_rects=4, min_res=1.5):
        k.box_z(u, v, g - 1.5, g + H, su, sv, "fac_brick", ryaw)
    # vertical window strips
    W = frame(cx, cy, ang)
    for sgn in (-1, 1):
        for i in range(-3, 4):
            x, y = W(i * (L / 8.0), sgn * (Wd / 2 + 0.08))
            k.box_z(x, y, g + 4.0, g + H - 3.0, 1.4, 0.2, "fac_black", ang)
        for i in range(-2, 3):
            x, y = W(sgn * (L / 2 + 0.08), i * (Wd / 6.0))
            k.box_z(x, y, g + 4.0, g + H - 3.0, 0.2, 1.4, "fac_black", ang)
    k.box_z(cx, cy, g + H, g + H + 1.2, L + 0.8, Wd + 0.8, "fac_stone", ang)
    lbox(k, W, ang, L * 0.2, Wd * 0.15, g + H + 1.2, g + H + 4.0, 7.0, 6.0, "fac_brick2")
    c.focus["bradfield"] = (cx, cy, g, H)
    print(f"  Bradfield Hall at ({cx:.0f},{cy:.0f}) g {g:.1f}")
    return cx, cy, g


def barton_hall(c):
    """Barton Hall: long brick drill hall under its arched barrel roof."""
    k = c.kit
    r = by_name(c, "Barton Hall")
    if r is None:
        return None
    cx, cy, L, Wd, ang = rec_frame(r)
    drop_rec(c, r)
    g = ground_min(c, r["poly"])
    wall_h = 11.0
    for (u, v, su, sv, ryaw) in DECOMP(r["poly"], max_rects=4, min_res=1.5):
        k.box_z(u, v, g - 1.5, g + wall_h, su, sv, "fac_brick2", ryaw)
    # barrel vault: horizontal cylinder along the long axis, lower part sunk into the walls
    R = Wd / 2 + 0.6
    k.cylinder(cx, cy, g + wall_h - R * 0.42, R, L - 1.0, "roof_grey", 90.0, ang + 180.0)
    # end gables close the vault ends: brick boxes
    W = frame(cx, cy, ang)
    for sgn in (-1, 1):
        x, y = W(sgn * (L / 2 - 0.6), 0)
        k.box_z(x, y, g + wall_h - 0.5, g + wall_h + R * 0.5, 1.4, Wd - 2.0, "fac_brick2", ang)
    c.focus["barton"] = (cx, cy, g)
    print(f"  Barton Hall at ({cx:.0f},{cy:.0f}) g {g:.1f} L {L:.0f} W {Wd:.0f} ang {ang:.0f}")
    return cx, cy, g


def schoellkopf(c):
    """Schoellkopf Field: turf with yard lines, end zones and the concrete crescent stands on the east side."""
    k = c.kit
    k.cyl  # noqa
    fld = None
    for p, cat_, t in c.f["parks"]:
        if t.get("name") == "Schoellkopf Field":
            fld = p
            break
    cres = by_name(c, "Schoellkopf Crescent")
    info = {}
    if cres is not None:
        cx, cy, L, Wd, ang = rec_frame(cres)
        drop_rec(c, cres)
        g = ground_min(c, cres["poly"])
        # crescent: stepped tiers following the footprint, rising away from the field (field is to the west)
        base = cres["poly"]
        for i, (inset, h) in enumerate(((0.0, 3.0), (4.0, 6.5), (8.0, 10.0), (12.0, 13.5), (16.0, 16.5))):
            q = base.buffer(-inset, join_style=2)
            if q.is_empty:
                break
            for pp in polys_of(q):
                for (u, v, su, sv, ryaw) in DECOMP(pp, max_rects=8, min_res=1.5):
                    k.box_z(u, v, g - 1.5, g + h, su, sv, "fac_concrete", ryaw)
        # press box on top
        pb = by_name(c, "Schoellkopf Pressbox")
        if pb is not None:
            px, py, pL, pW, pa = rec_frame(pb)
            drop_rec(c, pb)
            k.box_z(px, py, g + 16.5, g + 21.0, pL, pW, "fac_white", pa)
            k.box_z(px, py, g + 21.0, g + 21.6, pL + 1.5, pW + 1.5, "roof_dark", pa)
        info["crescent"] = (cx, cy, g)
        print(f"  Schoellkopf Crescent at ({cx:.0f},{cy:.0f}) g {g:.1f}")
    if fld is not None:
        cx, cy, L, Wd, ang = mrr(fld)
        g = float(c.ground(cx, cy))
        # field orientation: long axis
        W = frame(cx, cy, ang)
        fl, fw = min(L, 110.0), min(Wd, 50.0)
        lbox(k, W, ang, 0, 0, g + 0.05, g + 0.12, fl, fw, "hl_deck")
        # yard lines every 5 yards (4.57 m) across the field, end zones
        for i in range(-10, 11):
            u = i * 4.572
            if abs(u) > fl / 2 - 9.2:
                continue
            lbox(k, W, ang, u, 0, g + 0.12, g + 0.14, 0.15 if i % 2 else 0.25, fw - 1.0, "white_paint")
        for sgn in (-1, 1):
            lbox(k, W, ang, sgn * (fl / 2 - 4.6), 0, g + 0.12, g + 0.14, 9.1, fw - 1.0, "red_paint")
            lbox(k, W, ang, sgn * (fl / 2 - 9.15), 0, g + 0.125, g + 0.145, 0.3, fw - 1.0, "white_paint")
        info["field"] = (cx, cy, g, ang)
        print(f"  Schoellkopf Field at ({cx:.0f},{cy:.0f}) g {g:.1f} L {L:.0f} W {Wd:.0f} ang {ang:.0f}")
    c.focus["schoellkopf"] = info
    return info


def foot_bridges(c):
    """Suspension Bridge over Fall Creek gorge (and the other gorge footbridges): decks at rim level with
    railings, towers and catenary cables for the suspension bridge."""
    k = c.kit
    paths = json.load(gzip.open(os.path.join(c.raw, "paths.json.gz")))["elements"]
    out = {}
    for e in paths:
        t = e.get("tags", {})
        nm = t.get("name")
        if t.get("bridge") in (None, "no") or nm not in ("Suspension Bridge", "Triphammer Foot Bridge", "Sackett Foot Bridge",
                                                        "Trolley Foot Bridge"):
            continue
        pts = np.array([c.proj.xy(p["lat"], p["lon"]) for p in e["geometry"]], float)
        if len(pts) < 2:
            continue
        p0, p1 = pts[0], pts[-1]
        d = p1 - p0
        L = float(np.hypot(*d))
        yaw = math.degrees(math.atan2(d[1], d[0]))
        z0 = float(c.ground(p0[0], p0[1]))
        z1 = float(c.ground(p1[0], p1[1]))
        deck = max(z0, z1) + 0.3
        w = 3.2 if nm == "Suspension Bridge" else 2.6
        mid = (p0 + p1) / 2
        susp = nm == "Suspension Bridge" or t.get("bridge:structure") == "suspension"
        k.box(mid[0], mid[1], deck - 0.25, L, w, 0.5, "pier", yaw)
        nx, ny = -d[1] / L, d[0] / L
        for sgn in (-1, 1):
            k.box(mid[0] + nx * sgn * w / 2, mid[1] + ny * sgn * w / 2, deck + 0.65, L, 0.08, 1.3, "steel_dark", yaw)
        if susp:
            th = 11.0
            for p, zg in ((p0, z0), (p1, z1)):
                for sgn in (-1, 1):
                    k.box_z(p[0] + nx * sgn * (w / 2 + 0.3), p[1] + ny * sgn * (w / 2 + 0.3), min(zg, deck) - 1.0, deck + th,
                            0.9, 0.9, "granite", yaw)
                k.box(p[0], p[1], deck + th - 0.4, 0.9, w + 1.6, 0.8, "granite", yaw + 90.0)
            for sgn in (-1, 1):
                prev = None
                n = 24
                for i in range(n + 1):
                    s = i / n
                    sag = 4 * (th - 1.6) * s * (1 - s)
                    x = p0[0] + d[0] * s + nx * sgn * (w / 2 + 0.3)
                    y = p0[1] + d[1] * s + ny * sgn * (w / 2 + 0.3)
                    z = deck + th - 0.6 - sag
                    if prev is not None:
                        k.strut(prev, (x, y, z), 0.09, "steel_dark")
                        if i % 2 == 0 and 0 < i < n:
                            k.strut((x, y, z), (x, y, deck + 1.2), 0.035, "steel_dark")
                    prev = (x, y, z)
        out[nm] = (float(mid[0]), float(mid[1]), deck, yaw, L)
        print(f"  {nm}: deck {deck:.1f}, ends {z0:.1f}/{z1:.1f}, L {L:.0f}, yaw {yaw:.0f}")
    c.focus["bridges"] = out
    return out



def _thin(mask):
    """Zhang-Suen thinning -> 1-cell skeleton."""
    img = mask.astype(np.uint8).copy()

    def nb(im):
        P = np.pad(im, 1)
        return (P[:-2, 1:-1], P[:-2, 2:], P[1:-1, 2:], P[2:, 2:], P[2:, 1:-1], P[2:, :-2], P[1:-1, :-2], P[:-2, :-2])

    changed = True
    while changed:
        changed = False
        for step in (0, 1):
            p2, p3, p4, p5, p6, p7, p8, p9 = nb(img)
            B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
            seq = [p2, p3, p4, p5, p6, p7, p8, p9, p2]
            A = sum(((seq[i] == 0) & (seq[i + 1] == 1)).astype(np.uint8) for i in range(8))
            if step == 0:
                c1, c2 = (p2 * p4 * p6 == 0), (p4 * p6 * p8 == 0)
            else:
                c1, c2 = (p2 * p4 * p8 == 0), (p2 * p6 * p8 == 0)
            rem = (img == 1) & (B >= 2) & (B <= 6) & (A == 1) & c1 & c2
            if rem.any():
                img[rem] = 0
                changed = True
    return img.astype(bool)


def _trace(sk):
    """Skeleton pixels -> polylines of (row, col), split at junctions and ends."""
    pts = set(map(tuple, np.argwhere(sk)))
    nbrs = {}
    for p in pts:
        nbrs[p] = [(p[0] + dy, p[1] + dx) for dy in (-1, 0, 1) for dx in (-1, 0, 1)
                   if (dy or dx) and (p[0] + dy, p[1] + dx) in pts]
    nodes = {p for p in pts if len(nbrs[p]) != 2}
    used = set()
    lines = []
    for s0 in nodes:
        for q in nbrs[s0]:
            if (s0, q) in used:
                continue
            line = [s0, q]
            used.add((s0, q)); used.add((q, s0))
            prev, cur = s0, q
            while cur not in nodes:
                nxt = [r for r in nbrs[cur] if r != prev]
                if not nxt:
                    break
                prev, cur = cur, nxt[0]
                used.add((prev, cur)); used.add((cur, prev))
                line.append(cur)
            lines.append(line)
    # closed loops without nodes
    for s0 in pts:
        for q in nbrs[s0]:
            if (s0, q) in used:
                continue
            line = [s0, q]
            used.add((s0, q)); used.add((q, s0))
            prev, cur = s0, q
            while True:
                nxt = [r for r in nbrs[cur] if r != prev and (cur, r) not in used]
                if not nxt:
                    break
                prev, cur = cur, nxt[0]
                used.add((prev, cur)); used.add((cur, prev))
                line.append(cur)
            lines.append(line)
    return lines


def stream_ribbons(c):
    """Gorge streams (Fall Creek, Cascadilla Creek, ...) drop tens of metres. The generic water level follows the
    banks, so their flat slabs step down in terraces. Find the sloping parts of the elevated water, drop those
    slabs and lay pitched water ribbons along the stream centreline (skeleton) that follow the water surface.
    Flat lakes (Beebe Lake, ponds) keep their slabs."""
    from scipy import ndimage
    k = c.kit
    sp = c.sp
    S = c.water_slabs
    if not S:
        return
    # grid of the slab generator: n cells across 2*half, cell = 2*half/n? infer from slab sizes

    n = c.n
    Z = np.full((n, n), np.nan)
    for x, y, z, sx, sy, _ in S:
        i0 = int(math.floor((x - sx / 2 + HALF) / sp)); i1 = int(math.ceil((x + sx / 2 + HALF) / sp))
        j0 = int(math.floor((y - sy / 2 + HALF) / sp)); j1 = int(math.ceil((y + sy / 2 + HALF) / sp))
        Z[max(j0, 0):min(j1, n), max(i0, 0):min(i1, n)] = z
    M = ~np.isnan(Z)
    kk = 11
    mx = ndimage.maximum_filter(np.where(M, Z, -1e9), kk)
    mn = ndimage.minimum_filter(np.where(M, Z, 1e9), kk)
    sl = M & ((mx - mn) > 1.0)
    sl = ndimage.binary_closing(sl, iterations=2) & ndimage.binary_dilation(M, iterations=1)
    lab, nl = ndimage.label(sl, structure=np.ones((3, 3)))
    if nl:
        sz = ndimage.sum(sl, lab, range(1, nl + 1))
        sl = np.isin(lab, [i + 1 for i, v in enumerate(sz) if v >= 12])
    # drop slabs whose footprint is mostly sloping
    keep, removed = [], 0
    sld = ndimage.binary_dilation(sl, iterations=1)
    for s in S:
        x, y, z, sx, sy, _ = s
        i0 = int(math.floor((x - sx / 2 + HALF) / sp)); i1 = max(int(math.ceil((x + sx / 2 + HALF) / sp)), i0 + 1)
        j0 = int(math.floor((y - sy / 2 + HALF) / sp)); j1 = max(int(math.ceil((y + sy / 2 + HALF) / sp)), j0 + 1)
        sub = sld[max(j0, 0):min(j1, n), max(i0, 0):min(i1, n)]
        if sub.size and sub.mean() > 0.5:
            removed += 1
            continue
        keep.append(s)
    c.water_slabs = keep
    # water surface: slab level, filled into dilated cells, smoothed
    Zs = np.where(M, Z, np.nan)
    idx = ndimage.distance_transform_edt(np.isnan(Zs), return_distances=False, return_indices=True)
    Zs = Zs[idx[0], idx[1]]
    dist = ndimage.distance_transform_edt(ndimage.binary_dilation(M, iterations=1))
    sk = _thin(sl)
    lines = _trace(sk)

    def xy(rc):
        return -HALF + (rc[1] + 0.5) * sp, -HALF + (rc[0] + 0.5) * sp

    nrib = 0
    for line in lines:
        if len(line) < 3:
            continue
        P = np.array([xy(rc) for rc in line])
        zz = np.array([Zs[rc] for rc in line])
        ww = np.array([dist[rc] for rc in line]) * sp * 2.0 + sp
        # resample every ~7 m
        seg = np.hypot(*np.diff(P, axis=0).T)
        s_ = np.concatenate([[0], np.cumsum(seg)])
        if s_[-1] < 4.0:
            continue
        m = max(2, int(math.ceil(s_[-1] / 7.0)) + 1)
        ss = np.linspace(0, s_[-1], m)
        Q = np.stack([np.interp(ss, s_, P[:, 0]), np.interp(ss, s_, P[:, 1])], 1)
        zq = np.interp(ss, s_, zz)
        wq = np.interp(ss, s_, ww)
        if len(zq) > 2:
            zq = np.convolve(np.pad(zq, 1, mode="edge"), [0.25, 0.5, 0.25], mode="valid")
        for i in range(len(Q) - 1):
            p0, p1 = Q[i], Q[i + 1]
            d = p1 - p0
            Lh = float(np.hypot(*d))
            if Lh < 0.5:
                continue
            za, zb = zq[i] + 0.15, zq[i + 1] + 0.15
            L3 = math.hypot(Lh, zb - za)
            yaw = math.degrees(math.atan2(d[1], d[0]))
            pitch = math.degrees(math.atan2(zb - za, Lh))
            w = float(np.clip((wq[i] + wq[i + 1]) / 2, 3.0, 60.0))
            mid = (p0 + p1) / 2
            k.box(mid[0], mid[1], (za + zb) / 2 - 0.25, L3 + max(3.0, min(w * 0.35, 10.0)), w, 0.5, "fac_glass", yaw, pitch)
            nrib += 1
    c.stats["stream_ribbons"] = nrib
    c.stats["stream_slabs_removed"] = removed
    print(f"  streams: {removed} stepped slabs replaced by {nrib} pitched ribbons; {len(keep)} flat lake slabs kept")


def cliff_texture(c):
    """Steep gorge walls read as rock: mark terrain vertices with slope > ~38 deg as slope (channel C)."""
    return

def campus_paths(c):
    """Campus walkways (OSM footway / path / pedestrian / steps), draped on the terrain as pale slabs."""
    k = c.kit
    paths = json.load(gzip.open(os.path.join(c.raw, "paths.json.gz")))["elements"]
    n = 0
    bpolys = [b["poly"] for b in getattr(c, "buildings", []) if "poly" in b]
    btree = shapely.STRtree(bpolys) if bpolys else None
    clipped = 0
    for e in paths:
        t = e.get("tags", {})
        hw = t.get("highway")
        if hw not in ("footway", "path", "pedestrian", "steps", "cycleway"):
            continue
        if t.get("bridge") not in (None, "no") or t.get("tunnel") not in (None, "no"):
            continue
        if t.get("footway") == "crossing" or t.get("area") == "yes":
            continue
        pts = np.array([c.proj.xy(p["lat"], p["lon"]) for p in e["geometry"] if p is not None], float)
        if len(pts) < 2:
            continue
        w = oc.parse_len(t.get("width")) or {"footway": 2.6, "path": 2.0, "pedestrian": 6.0, "steps": 2.6,
                                          "cycleway": 3.0}[hw]
        w = float(min(max(w, 1.4), 8.0))
        mat = "deck" if hw == "steps" else "deck"
        cc, ss = oc.resample_line(pts, 12.0)
        for p0, p1 in zip(cc[:-1], cc[1:]):
            d = p1 - p0
            Lh = float(np.hypot(*d))
            if Lh < 0.8:
                continue
            mid = (p0 + p1) / 2
            if btree is not None:
                seg = LineString([p0, p1]).buffer(w / 2 * 0.6)
                inside_b = False
                for i in btree.query(seg, predicate="intersects"):
                    if bpolys[i].intersection(seg).area > 0.35 * seg.area:
                        inside_b = True
                        break
                if inside_b:
                    clipped += 1
                    continue
            if not c.inside(mid[0], mid[1], 1.0):
                continue
            if c.Wm_at(np.array([mid]))[0]:
                continue
            za = float(c.ground(p0[0], p0[1]))
            zb = float(c.ground(p1[0], p1[1]))
            zm = float(c.ground(mid[0], mid[1]))
            lift = max(0.0, zm - (za + zb) / 2)
            th = 0.25 + lift
            yaw = math.degrees(math.atan2(d[1], d[0]))
            pitch = math.degrees(math.atan2(zb - za, Lh))
            k.box(mid[0], mid[1], (za + zb) / 2 + lift + 0.06 - th / 2, Lh + 0.3, w, th, mat, yaw, pitch)
            n += 1
    c.stats["campus_paths"] = n
    c.stats["campus_path_slabs_in_buildings_dropped"] = clipped
    print(f"  campus paths: {n} slabs ({clipped} inside buildings dropped)")


def arts_quad_walks(c):
    """Arts Quad: the lawn is OSM grass; nothing extra needed beyond paths."""
    return


# ============================================================================= heights / style

CAMPUS_H = {
    "Olin Library": 34.0, "Uris Library": 21.0, "McGraw Hall": 22.0, "Goldwin Smith Hall": 17.0, "Klarman Hall": 16.0,
    "Willard Straight Hall": 20.0, "Day Hall": 22.0, "Statler Hall": 20.0, "The Statler Hotel": 30.0,
    "Barton Hall": 20.0, "Bailey Hall": 22.0, "Mann Library": 19.0, "Sibley Hall": 17.0, "Rand Hall": 18.0,
    "Milstein Hall": 9.0, "Uris Hall": 20.0, "Duffield Hall": 24.0, "Phillips Hall": 18.0, "Frank H T Rhodes Hall": 26.0,
    "Upson Hall": 20.0, "Kimball Hall": 20.0, "Carpenter Hall": 22.0, "Hollister Hall": 20.0,
    "Baker Laboratory": 22.0, "Rockefeller Hall": 17.0, "Clark Hall": 27.0, "Physical Sciences Building": 24.0,
    "Space Sciences Building": 27.0, "Stimson Hall": 18.0, "Lincoln Hall": 16.0, "White Hall": 18.0,
    "Ives Hall": 16.0, "Kennedy Hall": 18.0, "Weill Hall": 26.0, "Martha Van Rensselaer Hall": 22.0,
    "Stocking Hall": 18.0, "Myron Taylor Hall": 24.0, "Anabel Taylor Hall": 18.0, "Baker Tower": 30.0,
    "Balch Hall": 18.0, "Risley Hall": 20.0, "Cascadilla Hall": 18.0, "Appel Commons": 12.0,
    "Robert Purcell Community Center": 12.0, "Helen Newman Hall": 14.0, "Toni Morrison Hall": 24.0,
    "Sage Hall": 22.0, "Schoellkopf Memorial Hall": 14.0, "Ives Hall ": 16.0,
}


def estimate(c):
    rng = c.rng

    def est(r):
        t = r["t"]
        nm = t.get("name")
        if nm in CAMPUS_H:
            return CAMPUS_H[nm]
        b = t.get("building")
        a = r["area"]
        if b == "university":
            return 17.0 + 5.0 * rng.random()
        if b == "dormitory":
            return 19.0 + 5.0 * rng.random() if a > 700 else 12.0
        if b in ("church", "cathedral", "chapel"):
            return 14.0
        if b in ("apartments",):
            return 12.0 + 6.0 * rng.random()
        if b in ("garage", "garages", "shed", "roof", "greenhouse", "static_caravan", "carport", "hut"):
            return 3.0 + 1.5 * rng.random()
        if b in ("retail", "commercial", "office"):
            return 9.0 + 4.0 * rng.random()
        if b in ("industrial", "warehouse"):
            return 8.0 + 4.0 * rng.random()
        if a < 60:
            return 3.2 + 1.0 * rng.random()
        return 7.0 + 2.5 * rng.random()
    return est


def style(c):
    rng = c.rng
    central = c.ll(42.4480, -76.4845)

    def st(r):
        t = r["t"]
        b = t.get("building")
        nm = t.get("name") or ""
        h = r["h"]
        if b in ("university", "dormitory", "church", "chapel") or nm in CAMPUS_H:
            if any(s in nm for s in ("Duffield", "Physical Sciences", "Weill", "Gates", "Milstein", "Klarman")):
                return {"mat": "fac_glass2" if "Klarman" not in nm else "fac_stone"}
            if any(s in nm for s in ("Uris Hall", "Bradfield", "Clark Hall", "Space Sciences", "Day Hall", "Statler", "Morrison",
                                     "Ginsburg", "McClintock", "Hu Shih", "Ganedag", "Gan\u1ebd")):
                return {"mat": "fac_brick"}
            m = ["fac_stone", "granite", "fac_brick", "fac_stone"][int(rng.choice(4, p=[0.45, 0.2, 0.15, 0.2]))]
            return {"mat": m, "roof": "roof_grey" if h < 24 else None}
        if b in ("house", "detached", "semidetached_house", "residential", "terrace"):
            wall = ["fac_white", "fac_beige", "fac_wood", "fac_brick", "fac_panel"][int(rng.choice(5, p=[0.3, 0.2, 0.25, 0.15, 0.1]))]
            return {"mat": wall, "roof": "roof_dark" if rng.random() < 0.7 else "roof_grey"}
        if b in ("apartments",):
            return {"mat": ["fac_brick", "fac_beige", "fac_white"][int(rng.choice(3))], "roof": "roof_dark" if h < 14 else None}
        if b in ("garage", "garages", "shed", "greenhouse"):
            return {"mat": "fac_white", "roof": "roof_grey"}
        if h > 14:
            return {"mat": ["fac_brick", "fac_concrete", "fac_panel", "fac_beige"][int(rng.choice(4))]}
        wall = ["fac_brick", "fac_white", "fac_beige", "fac_panel"][int(rng.choice(4, p=[0.4, 0.25, 0.2, 0.15]))]
        return {"mat": wall, "roof": "roof_dark" if h < 12 and rng.random() < 0.6 else None}
    return st


# ============================================================================= gates / spawn

def cornell_gates(c):
    g = c.gate
    mg = c.focus.get("mcgraw")

    def LL(la, lo, agl, yaw, w=6.0, h=6.0, pitch=0.0):
        x, y = c.ll(la, lo)
        g(x, y, 0, yaw, w, h, agl=agl, pitch=pitch)

    # Arts Quad loop
    LL(42.44900, -76.48460, 6.0, 0.0, 7.0, 6.0)
    LL(42.44960, -76.48380, 8.0, 40.0, 7.0, 6.0)
    LL(42.44940, -76.48560, 7.0, 90.0, 7.0, 6.0)
    LL(42.44830, -76.48530, 6.0, 20.0, 6.0, 6.0)
    # around McGraw / Uris toward Libe Slope
    if mg:
        cx, cy, gz = mg
        g(cx - 26, cy, gz + 30.0, 90.0, 7.0, 7.0)
        g(cx + 22, cy - 6, gz + 44.0, 80.0, 6.0, 6.0)
        g(cx, cy, gz + 62.0, 0.0, 7.0, 7.0, pitch=90.0)
    LL(42.44780, -76.48760, 8.0, 100.0, 8.0, 6.0)       # Libe Slope
    LL(42.44860, -76.48950, 6.0, 110.0, 8.0, 6.0)
    # Ho Plaza -> Engineering Quad
    LL(42.44620, -76.48390, 6.0, 170.0, 7.0, 6.0)
    LL(42.44500, -76.48270, 7.0, 150.0, 7.0, 6.0)
    bw = c.focus.get("bowers")
    if bw:
        g(bw[0], bw[1], bw[2] + 30.0, 40.0, 7.0, 7.0)
    gh = c.focus.get("gates")
    if gh:
        g(gh[0] - 30, gh[1], gh[2] + 12.0, 0.0, 6.0, 6.0)
    LL(42.44420, -76.48230, 6.0, 90.0, 7.0, 6.0)
    # Barton / Schoellkopf
    LL(42.44480, -76.47960, 8.0, 90.0, 7.0, 6.0)
    sch = c.focus.get("schoellkopf", {}).get("field")
    if sch:
        g(sch[0], sch[1], sch[2] + 5.0, sch[3], 8.0, 6.0)
    # gorges
    br = c.focus.get("bridges", {})
    for nm in ("Suspension Bridge", "Triphammer Foot Bridge"):
        if nm in br:
            x, y, deck, yaw, L = br[nm]
            g(x, y, deck + 4.0, yaw + 90.0, 5.0, 5.0)
            g(x, y, deck - 9.0, yaw + 90.0, 6.0, 5.0)
    LL(42.45130, -76.47630, 4.0, 90.0, 8.0, 6.0)        # Beebe Lake skim
    LL(42.44310, -76.48720, 6.0, 100.0, 6.0, 5.0)       # Cascadilla gorge
    # North campus and Ag quad
    LL(42.45530, -76.47750, 8.0, 0.0, 7.0, 6.0)
    bf = c.focus.get("bradfield")
    if bf:
        g(bf[0], bf[1], bf[2] + bf[3] + 8.0, 0.0, 7.0, 7.0)
    LL(42.44820, -76.47650, 6.0, 90.0, 7.0, 6.0)
    # West campus
    LL(42.44930, -76.49250, 7.0, 0.0, 7.0, 6.0)
    c.check_gates()


def build():
    t0 = time.time()
    raw = os.path.join(RAW, "cornell")
    c = City("Cornell", CENTER[0], CENTER[1], HALF, raw, n=GRID, seed=1865)
    c.focus = {}
    c.terrain_rough = True
    c.load_features()
    from newyork import drop_minor_service
    drop_minor_service(c)
    c.build_terrain(os.path.join(raw, "dem.npy"), dsm=False, land_min=0.8)
    c.ground_mask(residential_grass=0.5)
    c.flatten_roads()
    c.load_buildings(level_h=3.6)
    mcgraw_tower(c)
    bowers_cis(c)
    gates_hall(c)
    sage_chapel(c)
    bradfield_hall(c)
    barton_hall(c)
    schoellkopf(c)
    c.build_buildings(estimate(c), style(c), budget=60000, details=None, merge_area=200.0, merge_h=10.0)
    uris_library(c)
    foot_bridges(c)
    campus_paths(c)
    stream_ribbons(c)
    c.build_transport(elev_h=7.5, lamp="lamp", lamp_classes=("primary", "secondary", "tertiary"), lamp_step=55.0)
    c.build_piers()
    c.make_blocked()
    c.place_trees({"maple": ("island_tree_02", 1.8, 2.8, 1, 0.55, [600, 1300]),
                   "oak": ("island_tree_01", 1.7, 2.6, 1, 0.25, [600, 1300]),
                   "pine": ("pine_sapling_small", 5.0, 8.0, 1, 0.20, [600, 1300])}, budget=22000,
                  street={"primary": 18.0, "secondary": 20.0, "tertiary": 24.0, "residential": 18.0})
    # spawn: on Libe Slope west of McGraw Tower, looking east over the slope to the tower and the Arts Quad
    mg = c.focus.get("mcgraw")
    sx, sy = c.ll(42.44745, -76.48725)
    yaw_s = math.degrees(math.atan2(mg[1] - sy, mg[0] - sx)) if mg else 0.0
    cornell_gates(c)
    from osmcities import default_box_opts
    c.box_opts = default_box_opts()
    sz = float(c.ground(sx, sy))

    def V(cam_ll, agl, tgt_ll, tgt_agl, label):
        x, y = c.ll(*cam_ll)
        tx, ty = c.ll(*tgt_ll)
        return ((x, y, float(c.ground(x, y)) + agl), (tx, ty, float(c.ground(tx, ty)) + tgt_agl), label)
    c.views = [V((42.44745, -76.48725), 22, (42.44780, -76.48480), 25, "McGraw Tower, Libe Slope and the Arts Quad"),
               V((42.44320, -76.48260), 40, (42.44470, -76.48090), 12, "Engineering Quad, Gates and Bowers CIS"),
               V((42.45300, -76.48690), 25, (42.45205, -76.48606), 2, "Suspension Bridge over Fall Creek gorge"),
               V((42.44960, -76.48620), 120, (42.44760, -76.48460), 10, "Central campus from above")]
    t, layout = c.save(DATA, (sx, sy, sz + 2.0, yaw_s), extra={"credits": CREDITS})
    print(f"  Cornell done in {time.time() - t0:.0f}s", flush=True)
    return c, t, layout
