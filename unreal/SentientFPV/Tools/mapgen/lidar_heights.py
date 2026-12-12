"""Real building heights for the Seattle and NewYork maps from the USGS 3DEP lidar point cloud (WA_KingCo_1_2021, public domain),
read straight from the public Entwine Point Tile (EPT) copy on AWS (s3://usgs-lidar-public, no account needed).

Only the classified points matter: class 2 (ground), class 17 (bridge deck) and the above-ground surface (class 6
building where a project has it; WA_KingCo_1_2021 leaves buildings and trees in class 1 "unclassified", so class 1 is
binned too and the OSM footprints separate buildings from trees). They are binned on the map's local metric
grid (x east, y south, like osmcity.Proj) into
    lidar_bmax.npy   max above-ground (class 1 / 6) elevation per cell (res_m)
    lidar_gnd.npy    mean ground elevation per 4 m cell
    lidar_bridge.npy max bridge-deck elevation per 2 m cell
in $FPV_CITY_RAW/<city>/. osmcity.City.lidar_heights() then gives every OSM footprint its measured roof height.

    python3 lidar_heights.py seattle            # ~2 GB of LAZ, 10-20 min
    python3 lidar_heights.py newyork            # NY_NewYorkCity (USGS 3DEP), public domain
Needs laspy[lazrs] and numpy.
"""
import concurrent.futures as cf
import io
import json
import math
import os
import sys
import time
import urllib.request

import numpy as np

OUT = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")
EPT = {"seattle": "https://s3-us-west-2.amazonaws.com/usgs-lidar-public/WA_KingCo_1_2021",
       "newyork": "https://s3-us-west-2.amazonaws.com/usgs-lidar-public/NY_NewYorkCity"}
CITY = {"seattle": (47.6120, -122.3420, 5750.0), "newyork": (40.7300, -73.9950, 5250.0)}
DEPTH = {"seattle": 9, "newyork": 12}
K_LAT = 111320.0
R = 6378137.0


def get(url, tries=6):
    for a in range(tries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "SentientFPV-mapgen/1.0"})
            return urllib.request.urlopen(req, timeout=120).read()
        except Exception:  # noqa: BLE001
            if a == tries - 1:
                raise
            time.sleep(3 + 5 * a)


def merc(lat, lon):
    return R * math.radians(lon), R * math.log(math.tan(math.pi / 4 + math.radians(lat) / 2))


def nodes(base, bounds, box, max_depth):
    """EPT keys D-X-Y-Z whose cube intersects box (xmin, ymin, xmax, ymax in EPSG:3857), depth <= max_depth."""
    x0, y0, z0, x1, y1, z1 = bounds
    out = []
    todo = ["0-0-0-0"]
    hier = json.loads(get(f"{base}/ept-hierarchy/0-0-0-0.json"))
    while todo:
        k = todo.pop()
        n = hier.get(k, 0)
        if n == 0:
            continue
        if n == -1:                       # subtree in its own hierarchy file
            sub = json.loads(get(f"{base}/ept-hierarchy/{k}.json"))
            hier.update(sub)
            n = hier[k]
        d, X, Y, Z = map(int, k.split("-"))
        w = (x1 - x0) / 2 ** d
        bx0, by0 = x0 + X * w, y0 + Y * w
        if bx0 > box[2] or bx0 + w < box[0] or by0 > box[3] or by0 + w < box[1]:
            continue
        out.append((k, n))
        if d < max_depth:
            for dx in (0, 1):
                for dy in (0, 1):
                    for dz in (0, 1):
                        todo.append(f"{d + 1}-{2 * X + dx}-{2 * Y + dy}-{2 * Z + dz}")
    return out


def main(name, max_depth=None, res_m=1.5, gres_m=4.0):
    import laspy
    max_depth = max_depth or DEPTH.get(name, 9)
    lat0, lon0, half = CITY[name]
    base = EPT[name]
    meta = json.loads(get(base + "/ept.json"))
    dlat, dlon = half / K_LAT, half / (K_LAT * math.cos(math.radians(lat0)))
    mx0, my0 = merc(lat0 - dlat, lon0 - dlon)
    mx1, my1 = merc(lat0 + dlat, lon0 + dlon)
    ks = nodes(base, meta["bounds"], (mx0, my0, mx1, my1), max_depth)
    print(f"{name}: {len(ks)} EPT nodes, {sum(n for _, n in ks) / 1e6:.0f} M points", flush=True)
    kx = K_LAT * math.cos(math.radians(lat0))
    nb = int(math.ceil(2 * half / res_m))
    ng = int(math.ceil(2 * half / gres_m))
    bmax = np.full(nb * nb, -1e9, np.float32)
    gsum = np.zeros(ng * ng, np.float64)
    gcnt = np.zeros(ng * ng, np.int32)
    nr = int(math.ceil(2 * half / 2.0))
    rmax = np.full(nr * nr, -1e9, np.float32)          # class 17 bridge decks, 2 m cells
    stats = {"bytes": 0, "pts": 0, "bld": 0, "gnd": 0, "bridge": 0}
    hist = np.zeros(256, np.int64)

    def work(k):
        body = get(f"{base}/ept-data/{k}.laz")
        las = laspy.read(io.BytesIO(body))
        cls = np.asarray(las.classification)
        h = np.bincount(cls, minlength=256)
        keep = (cls == 1) | (cls == 6) | (cls == 2) | (cls == 17)
        x, y, z = np.asarray(las.x)[keep], np.asarray(las.y)[keep], np.asarray(las.z)[keep].astype(np.float32)
        lon = np.degrees(x / R)
        lat = np.degrees(2 * np.arctan(np.exp(y / R)) - math.pi / 2)
        lx = (lon - lon0) * kx
        ly = -(lat - lat0) * K_LAT
        return len(body), len(cls), cls[keep], lx, ly, z, h

    t0 = time.time()
    done = 0
    with cf.ThreadPoolExecutor(24) as ex:
        for nbytes, npts, c, lx, ly, z, h in ex.map(work, [k for k, _ in ks]):
            done += 1
            hist[:len(h)] += h[:256]
            stats["bytes"] += nbytes
            stats["pts"] += npts
            ok = (np.abs(lx) < half) & (np.abs(ly) < half)
            b = ok & ((c == 6) | (c == 1))
            if b.any():
                i = ((ly[b] + half) / res_m).astype(np.int64) * nb + ((lx[b] + half) / res_m).astype(np.int64)
                np.maximum.at(bmax, i, z[b])
                stats["bld"] += int(b.sum())
            g = ok & (c == 2)
            if g.any():
                i = ((ly[g] + half) / gres_m).astype(np.int64) * ng + ((lx[g] + half) / gres_m).astype(np.int64)
                np.add.at(gsum, i, z[g])
                np.add.at(gcnt, i, 1)
                stats["gnd"] += int(g.sum())
            r = ok & (c == 17)
            if r.any():
                i = ((ly[r] + half) / 2.0).astype(np.int64) * nr + ((lx[r] + half) / 2.0).astype(np.int64)
                np.maximum.at(rmax, i, z[r])
                stats["bridge"] += int(r.sum())
            if done % 1000 == 0:
                print(f"  {done}/{len(ks)} nodes, {stats['bytes'] / 1e9:.2f} GB, {time.time() - t0:.0f}s", flush=True)
    d = os.path.join(OUT, name)
    os.makedirs(d, exist_ok=True)
    bm = bmax.reshape(nb, nb)
    bm[bm < -1e8] = np.nan
    gm = np.where(gcnt > 0, gsum / np.maximum(gcnt, 1), np.nan).astype(np.float32).reshape(ng, ng)
    np.save(os.path.join(d, "lidar_bmax.npy"), bm)
    np.save(os.path.join(d, "lidar_gnd.npy"), gm)
    rm = rmax.reshape(nr, nr)
    rm[rm < -1e8] = np.nan
    np.save(os.path.join(d, "lidar_bridge.npy"), rm)
    with open(os.path.join(d, "lidar_meta.json"), "w") as f:
        json.dump({"source": base, "lat0": lat0, "lon0": lon0, "half": half, "res_m": res_m, "gres_m": gres_m,
                   "max_depth": max_depth, "classes": {int(i): int(v) for i, v in enumerate(hist) if v}, **stats}, f)
    print(f"{name}: done in {time.time() - t0:.0f}s, {stats}", flush=True)


if __name__ == "__main__":
    for nm in sys.argv[1:] or ["seattle"]:
        main(nm)
