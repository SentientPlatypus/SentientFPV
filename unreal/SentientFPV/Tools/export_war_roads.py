#!/usr/bin/env python3
"""Export lightweight drivable road graphs for War Mode traffic.

Writes unreal/SentientFPV/Content/WarData/Roads_<Map>.txt, read at runtime by AFpvWarDirector:

    FPVROADS 1
    drive right|left
    N <count>
    <x_cm> <y_cm> <z_cm>            (one per node, UE world space)
    E <count>
    <a> <b> <halfwidth_cm> <oneway>   (oneway 1 = only a->b)

Sources: City = procedural 64 m street grid (validated against the layout boxes); LosAngeles = at-grade
asphalt road slabs from the realcity layout; NewYork/Seattle/Jakarta/Singapore/Tokyo = at-grade drivable OSM
ways (same filter as mapgen/streetdetail.py). Junctions are found geometrically (crossings + T snaps), so
no map rebuild is needed. Run:  /workspace/fpv-maps-venv/bin/python Tools/export_war_roads.py [map ...]
"""
import json, math, os, sys
import numpy as np
from shapely.geometry import LineString
from shapely import STRtree

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "mapgen"))
DATA = os.path.join(HERE, "data")
OUT = os.path.join(HERE, "..", "Content", "WarData")
RAW = "/workspace/fpv-cities-data"
OSM_CITIES = {"NewYork": "newyork", "Seattle": "seattle", "Jakarta": "jakarta", "Singapore": "singapore", "Tokyo": "tokyo", "Cornell": "cornell"}
LEFT = {"jakarta", "singapore", "tokyo"}
DRIVE = {"motorway", "trunk", "primary", "secondary", "tertiary", "residential", "unclassified", "living_street",
         "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link"}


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


def build_graph(lines, snap=0.6, tsnap=2.0):
    """lines: [(Nx2 array, halfwidth_m, oneway)] -> nodes [(x,y)], edges [(a,b,hw,oneway)] with junction splits."""
    segs = []
    for c, hw, ow in lines:
        for i in range(len(c) - 1):
            p, q = c[i], c[i + 1]
            if math.hypot(q[0] - p[0], q[1] - p[1]) > 0.05:
                segs.append((tuple(p), tuple(q), hw, ow))
    geoms = [LineString([s[0], s[1]]) for s in segs]
    tree = STRtree(geoms)
    cuts = [[0.0, 1.0] for _ in segs]
    # proper crossings
    a_idx, b_idx = tree.query(geoms, predicate="intersects")
    for i, j in zip(a_idx, b_idx):
        if j <= i:
            continue
        x = geoms[i].intersection(geoms[j])
        if x.geom_type != "Point":
            continue
        for k in (i, j):
            L = geoms[k].length
            t = geoms[k].project(x) / L
            if 1e-3 < t < 1 - 1e-3:
                cuts[k].append(t)
    # T junctions: a way end within tsnap of another segment's interior
    ends = []
    for k, s in enumerate(segs):
        ends.append((k, s[0])); ends.append((k, s[1]))
    from shapely.geometry import Point
    pts = [Point(e[1]) for e in ends]
    pi, gj = tree.query(pts, predicate="dwithin", distance=tsnap)
    for i, j in zip(pi, gj):
        k, p = ends[i]
        if k == j:
            continue
        L = geoms[j].length
        t = geoms[j].project(pts[i]) / L
        if 0.02 < t < 0.98:
            cuts[j].append(t)
    nodes, keymap, edges = [], {}, {}

    def node(x, y):
        key = (round(x / snap), round(y / snap))
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                n = keymap.get((key[0] + dx, key[1] + dy))
                if n is not None and math.hypot(nodes[n][0] - x, nodes[n][1] - y) <= snap * 1.5:
                    return n
        keymap[key] = len(nodes)
        nodes.append((x, y))
        return len(nodes) - 1

    for k, (p, q, hw, ow) in enumerate(segs):
        ts = sorted(set(cuts[k]))
        prev = node(*p)
        for t in ts[1:]:
            n = node(p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t)
            if n != prev:
                key = (min(prev, n), max(prev, n))
                old = edges.get(key)
                if old is None or old[2] < hw:
                    edges[key] = (prev, n, hw, ow)
            prev = n
    # T snap: connect dangling ends to nodes created on the other segment
    deg = [0] * len(nodes)
    for a, b, _, _ in edges.values():
        deg[a] += 1; deg[b] += 1
    arr = np.array(nodes)
    ntree = STRtree([Point(p) for p in nodes])
    for n in range(len(nodes)):
        if deg[n] != 1:
            continue
        cand = ntree.query(Point(nodes[n]), predicate="dwithin", distance=tsnap)
        best, bd = None, 1e9
        for m in cand:
            if m == n or deg[m] < 2 or (min(n, m), max(n, m)) in edges:
                continue
            d = float(np.hypot(*(arr[m] - arr[n])))
            if d < bd:
                best, bd = int(m), d
        if best is not None:
            hw = max(e[2] for e in edges.values() if n in (e[0], e[1]))
            edges[(min(n, best), max(n, best))] = (n, best, hw, 0)
            deg[n] += 1; deg[best] += 1
    return nodes, list(edges.values())


def largest_components(nodes, edges, min_frac=0.0, min_nodes=12):
    adj = [[] for _ in nodes]
    for a, b, _, _ in edges:
        adj[a].append(b); adj[b].append(a)
    comp = [-1] * len(nodes)
    sizes = []
    for s in range(len(nodes)):
        if comp[s] >= 0 or not adj[s]:
            continue
        cid, stack, n = len(sizes), [s], 0
        comp[s] = cid
        while stack:
            u = stack.pop(); n += 1
            for v in adj[u]:
                if comp[v] < 0:
                    comp[v] = cid; stack.append(v)
        sizes.append(n)
    keep = {c for c, n in enumerate(sizes) if n >= min_nodes}
    remap, out_nodes = {}, []
    for i, p in enumerate(nodes):
        if comp[i] in keep:
            remap[i] = len(out_nodes); out_nodes.append(p)
    out_edges = [(remap[a], remap[b], hw, ow) for a, b, hw, ow in edges if a in remap and b in remap]
    return out_nodes, out_edges, sizes


def write(map_name, drive, nodes, zs, edges):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, f"Roads_{map_name}.txt")
    with open(path, "w") as f:
        f.write("FPVROADS 1\n")
        f.write(f"drive {drive}\n")
        f.write(f"N {len(nodes)}\n")
        for (x, y), z in zip(nodes, zs):
            f.write(f"{round(x * 100)} {round(y * 100)} {round(z * 100)}\n")
        f.write(f"E {len(edges)}\n")
        for a, b, hw, ow in edges:
            f.write(f"{a} {b} {round(hw * 100)} {1 if ow else 0}\n")
    total = sum(math.hypot(nodes[b][0] - nodes[a][0], nodes[b][1] - nodes[a][1]) for a, b, _, _ in edges)
    print(f"  {map_name}: {len(nodes)} nodes, {len(edges)} edges, {total / 1000:.1f} km, drive {drive} -> {os.path.relpath(path, HERE)} ({os.path.getsize(path) // 1024} KB)")


def export_city():
    L = json.load(open(os.path.join(DATA, "city.json")))
    G = Ground(L)
    lines = [-352.0 + 64.0 * k for k in range(12)]
    # low boxes that would sit on the carriageway (parks, plinths, tunnel walls): cut the street there
    blockers = []
    for b in L["boxes"]:
        x, y, z, sx, sy, sz, yaw = b[:7]
        if z - sz / 2 < G(x, y) + 2.5 and sz > 0.35:
            blockers.append((x, y, sx / 2, sy / 2, math.radians(yaw)))

    def blocked(px, py):
        for x, y, hx, hy, yaw in blockers:
            if abs(px - x) > 120 or abs(py - y) > 120:
                continue
            c, s = math.cos(yaw), math.sin(yaw)
            lx, ly = (px - x) * c + (py - y) * s, -(px - x) * s + (py - y) * c
            if abs(lx) < hx + 2.2 and abs(ly) < hy + 2.2:
                return True
        return False

    polylines = []
    for fixed in lines:
        for axis in (0, 1):
            run = []
            for v in np.arange(-352.0, 352.01, 4.0):
                p = (fixed, v) if axis == 0 else (v, fixed)
                lane_ok = all(not blocked(p[0] + ox, p[1] + oy) for ox, oy in
                              ([(-4, 0), (4, 0)] if axis == 0 else [(0, -4), (0, 4)]))
                if lane_ok:
                    run.append(p)
                else:
                    if len(run) >= 3:
                        polylines.append(np.array([run[0], run[-1]]))
                    run = []
            if len(run) >= 3:
                polylines.append(np.array([run[0], run[-1]]))
    nodes, edges = build_graph([(c, 8.0, 0) for c in polylines])
    nodes, edges, _ = largest_components(nodes, edges, min_nodes=8)
    write("City", "right", nodes, [G(x, y) for x, y in nodes], edges)


def export_la():
    L = json.load(open(os.path.join(DATA, "losangeles.json")))
    G = Ground(L)
    names = L["box_materials"]
    lines = []
    for b in L["boxes"]:
        m = names[b[7]] if isinstance(b[7], int) else b[7]
        if m != "asphalt_02":
            continue
        x, y, z, sx, sy, sz, yaw = b[:7]
        if z + sz / 2 - G(x, y) > 1.2:   # elevated deck / ramp: not at grade
            continue
        L2 = max(sx - 0.4, 0.5) / 2
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        lines.append((np.array([[x - c * L2, y - s * L2], [x + c * L2, y + s * L2]]), sy / 2, 0))
    nodes, edges = build_graph(lines, snap=0.8, tsnap=2.5)
    nodes, edges, _ = largest_components(nodes, edges)
    write("LosAngeles", "right", nodes, [G(x, y) for x, y in nodes], edges)


def export_osm(map_name):
    import osmcity as oc
    from osmcity_fetch import CITIES
    city = OSM_CITIES[map_name]
    lat0, lon0, _, _ = CITIES[city]
    L = json.load(open(os.path.join(DATA, f"{city}.json")))
    G = Ground(L)
    half = L["size_m"] / 2.0 - 30.0
    proj = oc.Proj(lat0, lon0)
    seen, lines = set(), []
    for e in oc.load_elements(os.path.join(RAW, city), "roads_*.json.gz") + oc.load_elements(os.path.join(RAW, city), "feat_*.json.gz"):
        if e["type"] != "way" or e["id"] in seen:
            continue
        seen.add(e["id"])
        t = e.get("tags", {})
        hw = t.get("highway")
        if hw not in DRIVE or t.get("area") == "yes" or t.get("tunnel") not in (None, "no"):
            continue
        if t.get("bridge") not in (None, "no") or (oc.parse_len(t.get("layer")) or 0) > 0:
            continue
        if t.get("access") in ("private", "no") or t.get("service"):
            continue
        c = oc.way_line(e, proj)
        if c is None or len(c) < 2:
            continue
        ls = LineString(c).simplify(0.6)
        c = np.asarray(ls.coords, float)
        inside = (np.abs(c[:, 0]) < half) & (np.abs(c[:, 1]) < half)
        if not inside.any():
            continue
        # keep inside runs only
        run = []
        for p, ok in zip(c, inside):
            if ok:
                run.append(p)
            else:
                if len(run) >= 2:
                    lines.append((np.array(run), oc.ROAD_W[hw] / 2, 0))
                run = []
        ow = t.get("oneway") in ("yes", "1", "true") or hw in ("motorway", "motorway_link") or t.get("junction") == "roundabout"
        rev = t.get("oneway") == "-1"
        if len(run) >= 2:
            arr = np.array(run)
            if rev:
                arr = arr[::-1]
            lines.append((arr, oc.ROAD_W[hw] / 2, 1 if (ow or rev) else 0))
    nodes, edges = build_graph(lines)
    nodes, edges, _ = largest_components(nodes, edges)
    write(map_name, "left" if city in LEFT else "right", nodes, [G(x, y) for x, y in nodes], edges)


if __name__ == "__main__":
    want = sys.argv[1:] or ["City", "LosAngeles"] + list(OSM_CITIES)
    for m in want:
        if m == "City":
            export_city()
        elif m == "LosAngeles":
            export_la()
        else:
            export_osm(m)
