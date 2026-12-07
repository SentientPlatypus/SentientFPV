"""Download the open data behind the OSM city maps (NewYork, Jakarta, Singapore, Tokyo, Seattle) into
$FPV_CITY_RAW (default /workspace/fpv-cities-data)/<city>/:

- OpenStreetMap via Overpass (features in 3x3 tiles, buildings in ~2 km tiles, relations refetched whole), gzipped JSON
- DEM sampled on the map's local metric grid (dem.npy, y = south): USGS 3DEP 1/3" (NewYork, Seattle, Rainier) or
  Copernicus GLO-30 (Jakarta, Singapore, Tokyo, Fuji), windowed COG reads (needs rasterio)

    python3 osmcity_fetch.py                  # all five
    python3 osmcity_fetch.py tokyo seattle    # some
Then: python3 osmcities_main.py --only Tokyo --preview <dir>
"""
import gzip, json, math, os, sys, time, urllib.parse, urllib.request

OUT = os.environ.get("FPV_CITY_RAW", "/workspace/fpv-cities-data")
EP = ["https://overpass.openstreetmap.fr/api/interpreter", "https://maps.mail.ru/osm/tools/overpass/api/interpreter", "https://overpass-api.de/api/interpreter"]
CITIES = {  # name: (lat, lon, half_m, building tile m)
    "newyork": (40.7300, -73.9950, 5000, 2500),
    "jakarta": (-6.2000, 106.8220, 4500, 1800),
    "singapore": (1.2850, 103.8550, 4000, 2000),
    "tokyo": (35.6840, 139.7490, 6000, 1500),
    "seattle": (47.6150, -122.3450, 5000, 2500),
}
MARGIN = 250.0

def bbox(lat, lon, half):
    dlat = half / 111320.0
    dlon = half / (111320.0 * math.cos(math.radians(lat)))
    return lat - dlat, lon - dlon, lat + dlat, lon + dlon

def query(q, dest):
    if os.path.exists(dest) and os.path.getsize(dest) > 100:
        return True
    data = urllib.parse.urlencode({"data": q}).encode()
    for attempt in range(8):
        ep = EP[attempt % len(EP)]
        try:
            req = urllib.request.Request(ep, data=data, headers={"User-Agent": "SentientFPV-mapgen/1.0"})
            t0 = time.time()
            with urllib.request.urlopen(req, timeout=1200) as r:
                body = r.read()
            if not body.lstrip().startswith(b"{") or b'"remark"' in body[-2000:] and b"runtime error" in body[-2000:]:
                raise RuntimeError("bad body: " + body[:200].decode("utf8", "replace") + body[-300:].decode("utf8", "replace"))
            json.loads(body)
            with gzip.open(dest + ".tmp", "wb", 6) as f:
                f.write(body)
            os.replace(dest + ".tmp", dest)
            print(f"  ok {os.path.basename(dest)} {len(body)/1e6:.1f} MB in {time.time()-t0:.0f}s via {ep.split('/')[2]}", flush=True)
            return True
        except Exception as e:
            print(f"  fail {os.path.basename(dest)} attempt {attempt} {ep.split('/')[2]}: {str(e)[:300]}", flush=True)
            time.sleep(20 + 20 * attempt)
    return False

FEAT = """[out:json][timeout:900][maxsize:2000000000][bbox:{b}];
(
 way["highway"~"^(motorway|trunk|primary|secondary|tertiary|motorway_link|trunk_link|primary_link|secondary_link|tertiary_link|pedestrian)$"];
 way["railway"~"^(rail|subway|light_rail|monorail|narrow_gauge|tram|abandoned|disused)$"];
 way["natural"~"^(water|coastline|wood|scrub|beach|sand|tree_row)$"];
 relation["natural"~"^(water|wood|beach)$"];
 way["waterway"~"^(river|canal|stream|drain|riverbank|dock)$"];
 way["water"]; relation["water"];
 way["leisure"~"^(park|garden|pitch|golf_course|nature_reserve|marina|stadium|track)$"];
 relation["leisure"~"^(park|garden|golf_course|nature_reserve|stadium)$"];
 way["landuse"~"^(grass|forest|recreation_ground|cemetery|meadow|village_green|residential|commercial|retail|industrial|railway|construction|basin|reservoir|port)$"];
 relation["landuse"~"^(grass|forest|recreation_ground|cemetery|residential|commercial|retail|industrial|basin|reservoir)$"];
 way["man_made"~"^(pier|bridge|breakwater|water_tower|tower|groyne|quay)$"];
 relation["man_made"~"^(bridge|pier)$"];
 way["amenity"="ferry_terminal"];
 way["route"="ferry"];
 node["natural"="tree"];
 way["place"="island"]; relation["place"="island"];
);
out tags geom qt;"""

BLD = """[out:json][timeout:900][maxsize:2000000000][bbox:{b}];
( way["building"]; way["building:part"]; relation["building"]; relation["building:part"]; );
out tags geom qt;"""

def fetch_osm(names):
    for name in names:
        lat, lon, half, tile = CITIES[name]
        d = os.path.join(OUT, name)
        os.makedirs(d, exist_ok=True)
        s, w, n, e = bbox(lat, lon, half + MARGIN)
        print(f"== {name} bbox {s:.5f},{w:.5f},{n:.5f},{e:.5f}", flush=True)
        kf = 3
        for i in range(kf):
            for j in range(kf):
                ts = s + (n - s) * i / kf; tn = s + (n - s) * (i + 1) / kf
                tw = w + (e - w) * j / kf; te = w + (e - w) * (j + 1) / kf
                query(FEAT.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}"), os.path.join(d, f"feat_{i}_{j}.json.gz"))
        k = int(math.ceil(2 * (half + MARGIN) / tile))
        for i in range(k):
            for j in range(k):
                ts = s + (n - s) * i / k; tn = s + (n - s) * (i + 1) / k
                tw = w + (e - w) * j / k; te = w + (e - w) * (j + 1) / k
                query(BLD.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}"), os.path.join(d, f"bld_{i}_{j}.json.gz"))


def fetch_relations(names):
    """`out tags` drops relation members; refetch every relation (multipolygon water, parks, building relations)
    whole, without the tile bbox, into feat_rel / bld_rel (osmcity.load_elements merges them over the tiles)."""
    import glob
    for city in names:
        d = os.path.join(OUT, city)
        for kind in ("feat", "bld"):
            ids = set()
            for f in glob.glob(os.path.join(d, f"{kind}_[0-9]*.json.gz")):
                for e in json.load(gzip.open(f))["elements"]:
                    if e["type"] == "relation":
                        ids.add(e["id"])
            if ids:
                query("[out:json][timeout:900];rel(id:%s);out geom qt;" % ",".join(map(str, sorted(ids))),
                      os.path.join(d, f"{kind}_rel.json.gz"))


COP = "/vsicurl/https://copernicus-dem-30m.s3.amazonaws.com/Copernicus_DSM_COG_10_{ns}{la:02d}_00_{ew}{lo:03d}_00_DEM/Copernicus_DSM_COG_10_{ns}{la:02d}_00_{ew}{lo:03d}_00_DEM.tif"
USGS = "/vsicurl/https://prd-tnm.s3.amazonaws.com/StagedProducts/Elevation/13/TIFF/current/{t}/USGS_13_{t}.tif"

def cop_url(lat, lon):
    la, lo = math.floor(lat), math.floor(lon)
    return COP.format(ns="N" if la >= 0 else "S", la=abs(la), ew="E" if lo >= 0 else "W", lo=abs(lo))

def usgs_url(lat, lon):
    la, lo = math.floor(lat) + 1, math.floor(lon)
    return USGS.format(t=f"n{la:02d}w{abs(lo):03d}")

def sample(urlfn, lat0, lon0, half, n):
    """Grid n x n over [-half, half] m, x east, y south. Bilinear in lat/lon; tiles stitched by cell."""
    import numpy as np
    import rasterio
    from rasterio.windows import from_bounds
    from scipy.ndimage import map_coordinates
    c = np.linspace(-half, half, n)
    X, Y = np.meshgrid(c, c)
    k = 111320.0
    LAT = lat0 - Y / k
    LON = lon0 + X / (k * math.cos(math.radians(lat0)))
    Z = np.full(X.shape, np.nan, np.float32)
    keys = set(zip(np.floor(LAT).astype(int).ravel(), np.floor(LON).astype(int).ravel()))
    for la, lo in keys:
        m = (np.floor(LAT).astype(int) == la) & (np.floor(LON).astype(int) == lo)
        url = urlfn(la + 0.5, lo + 0.5)
        with rasterio.open(url) as ds:
            s, w, nn, e = LAT[m].min() - 0.01, LON[m].min() - 0.01, LAT[m].max() + 0.01, LON[m].max() + 0.01
            win = from_bounds(w, s, e, nn, ds.transform).round_offsets().round_lengths()
            a = ds.read(1, window=win, boundless=True, fill_value=0).astype(np.float32)
            nod = ds.nodata
            if nod is not None:
                a[a == nod] = np.nan
            a[a < -500] = np.nan
            tr = ds.window_transform(win)
            inv = ~tr
            col, row = inv * (LON[m], LAT[m])
            v = map_coordinates(np.nan_to_num(a, nan=0.0), [row - 0.5, col - 0.5], order=1, mode="nearest")
            Z[m] = v
            print(f"  tile {la},{lo}: {a.shape} res {tr.a*3600:.2f}\" range {np.nanmin(a):.1f}..{np.nanmax(a):.1f}", flush=True)
    return Z

DEM_CITIES = {
    "newyork": (40.7300, -73.9950, 5000, usgs_url),
    "jakarta": (-6.2000, 106.8220, 4500, cop_url),
    "singapore": (1.2850, 103.8550, 4000, cop_url),
    "tokyo": (35.6840, 139.7490, 6000, cop_url),
    "seattle": (47.6150, -122.3450, 5000, usgs_url),
}
BACKDROPS = {  # name: lat, lon, half_m, n
    "rainier": (46.8529, -121.7604, 14000, 513, usgs_url),
    "fuji": (35.3606, 138.7274, 16000, 513, cop_url),
}

def fetch_dem(names):
    import numpy as np
    for name, (lat, lon, half, fn) in DEM_CITIES.items():
        if name not in names:
            continue
        d = os.path.join(OUT, name); os.makedirs(d, exist_ok=True)
        p = os.path.join(d, "dem.npy")
        if os.path.exists(p): continue
        print(name, flush=True)
        Z = sample(fn, lat, lon, half + 250.0, 1025)
        np.save(p, Z)
        print(f"  {name}: {np.nanmin(Z):.1f}..{np.nanmax(Z):.1f}", flush=True)
    for name, (lat, lon, half, n, fn) in BACKDROPS.items():
        p = os.path.join(OUT, f"{name}_dem.npy")
        if os.path.exists(p): continue
        print(name, flush=True)
        Z = sample(fn, lat, lon, half, n)
        np.save(p, Z)
        print(f"  {name}: {np.nanmin(Z):.1f}..{np.nanmax(Z):.1f}", flush=True)


if __name__ == "__main__":
    sel = sys.argv[1:] or list(CITIES)
    fetch_osm(sel)
    fetch_relations(sel)
    fetch_dem(sel)
    print("ALL DONE", flush=True)
