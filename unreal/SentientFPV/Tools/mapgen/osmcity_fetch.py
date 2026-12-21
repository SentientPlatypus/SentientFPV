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
    "seattle": (47.6120, -122.3420, 5500, 2500),   # Kerry Park / Queen Anne to the port and West Seattle bridge
    "cornell": (42.4496, -76.4842, 2400, 1600),    # Cornell University, Ithaca NY: West / Central / North campus, gorges, Collegetown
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
 way["highway"~"^(motorway|trunk|primary|secondary|tertiary|motorway_link|trunk_link|primary_link|secondary_link|tertiary_link|pedestrian{hw})$"];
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
 node["man_made"="crane"]; way["man_made"="crane"];
 node["tourism"="viewpoint"];
 way["aerialway"];
 way["place"="island"]; relation["place"="island"];
);
out tags geom qt;"""

BLD = """[out:json][timeout:900][maxsize:2000000000][bbox:{b}];
( way["building"]; way["building:part"]; relation["building"]; relation["building:part"]; );
out tags geom qt;"""

# extra street classes per city (the default list stops at tertiary, which drops most of a street grid: in Manhattan
# and Brooklyn most cross streets are highway=residential / unclassified, and alleys are service)
FEAT_HW = {c: "|residential|unclassified|living_street|service" for c in ("newyork", "jakarta", "singapore", "tokyo", "cornell")}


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
                query(FEAT.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}", hw=FEAT_HW.get(name, "")),
                      os.path.join(d, f"feat_{i}_{j}.json.gz"))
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

# street furniture and named businesses for Tools/mapgen/streetdetail.py
STREET = """[out:json][timeout:900][maxsize:1000000000][bbox:{b}];
(
 node["highway"~"^(street_lamp|traffic_signals|stop|give_way|crossing|bus_stop)$"];
 node["emergency"="fire_hydrant"];
 node["amenity"~"^(bench|waste_basket|post_box|bicycle_rental)$"];
 node["public_transport"="platform"]["bus"="yes"];
 node["name"]["shop"]; node["name"]["amenity"]; node["name"]["craft"]; node["name"]["office"];
 node["name"]["tourism"~"^(hotel|hostel|museum|gallery)$"]; node["name"]["leisure"~"^(fitness_centre|sports_centre)$"];
 way["name"]["shop"]; way["name"]["amenity"]; way["name"]["craft"]; way["name"]["office"];
 way["name"]["tourism"~"^(hotel|hostel|museum|gallery)$"];
 way["highway"="footway"]["footway"~"^(sidewalk|crossing)$"];
);
out tags center qt;
way["highway"="footway"]["footway"~"^(sidewalk|crossing)$"];
out geom qt;"""


ROADS = """[out:json][timeout:900][maxsize:1000000000][bbox:{b}];
way["highway"~"^(motorway|trunk|primary|secondary|tertiary|motorway_link|trunk_link|primary_link|secondary_link|tertiary_link|residential|unclassified|living_street|pedestrian)$"];
out tags geom qt;"""

BUSH = """[out:json][timeout:600][maxsize:500000000][bbox:{b}];
(
 way["barrier"="hedge"];
 way["natural"~"^(scrub|shrubbery|heath)$"];
 relation["natural"~"^(scrub|shrubbery|heath)$"];
 way["landuse"="flowerbed"];
 way["area:highway"="verge"]["vegetation"~"shrub|hedge"];
 node["natural"="shrub"];
);
out tags geom qt;"""


def fetch_street(names):
    for name in names:
        lat, lon, half, tile = CITIES[name]
        d = os.path.join(OUT, name)
        os.makedirs(d, exist_ok=True)
        s, w, n, e = bbox(lat, lon, half + MARGIN)
        k = 3
        for i in range(k):
            for j in range(k):
                ts = s + (n - s) * i / k; tn = s + (n - s) * (i + 1) / k
                tw = w + (e - w) * j / k; te = w + (e - w) * (j + 1) / k
                query(STREET.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}"), os.path.join(d, f"street_{i}_{j}.json.gz"))
                query(ROADS.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}"), os.path.join(d, f"roads_{i}_{j}.json.gz"))
                query(BUSH.format(b=f"{ts:.6f},{tw:.6f},{tn:.6f},{te:.6f}"), os.path.join(d, f"bush_{i}_{j}.json.gz"))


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

IS3DEP = ("https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage?"
          "bbox={w},{s},{e},{n}&bboxSR=4326&imageSR=4326&size={px},{py}&format=tiff&pixelType=F32"
          "&noDataInterpretation=esriNoDataMatchAny&interpolation=RSP_BilinearInterpolation&f=image")


def sample_3dep_is(lat0, lon0, half, n, res_m=2.5, chunk=1000):
    """USGS 3DEP seamless DEM from the 3DEP ImageServer at its best resolution (Seattle: the 1 m lidar DEMs from the
    2016 / 2021 King County lidar), fetched as geographic chunks at ~res_m and resampled onto the local n x n grid
    (x east, y south). Public domain."""
    import io
    import numpy as np
    import rasterio
    from scipy.ndimage import map_coordinates
    k = 111320.0
    dlat, dlon = (half + 60) / k, (half + 60) / (k * math.cos(math.radians(lat0)))
    s, w, nn, e = lat0 - dlat, lon0 - dlon, lat0 + dlat, lon0 + dlon
    # the ImageServer keeps square pixels in degrees (it widens the bbox otherwise): chunk widths follow the aspect
    py_ = int(math.ceil(2 * (half + 60) / res_m))
    nc = int(math.ceil(py_ / chunk))
    cw_px = int(round(chunk * (e - w) / (nn - s)))
    full = np.full((nc * chunk, nc * cw_px), np.nan, np.float32)
    for i in range(nc):          # rows from north
        for j in range(nc):
            cs, cn = nn - (nn - s) * (i + 1) / nc, nn - (nn - s) * i / nc
            cw, ce = w + (e - w) * j / nc, w + (e - w) * (j + 1) / nc
            url = IS3DEP.format(w=cw, s=cs, e=ce, n=cn, px=cw_px, py=chunk)
            for attempt in range(6):
                try:
                    req = urllib.request.Request(url, headers={"User-Agent": "SentientFPV-mapgen/1.0"})
                    body = urllib.request.urlopen(req, timeout=300).read()
                    with rasterio.open(io.BytesIO(body)) as ds:
                        a = ds.read(1).astype(np.float32)
                        if a.shape != (chunk, cw_px):
                            raise RuntimeError(f"chunk shape {a.shape}")
                        if ds.nodata is not None:
                            a[a == ds.nodata] = np.nan
                    break
                except Exception as ex:  # noqa: BLE001
                    print(f"  retry chunk {i},{j}: {str(ex)[:120]}", flush=True)
                    time.sleep(10 + 10 * attempt)
            else:
                raise SystemExit("3DEP ImageServer failed")
            a[a < -500] = np.nan
            full[i * chunk:(i + 1) * chunk, j * cw_px:(j + 1) * cw_px] = a
            print(f"  3dep chunk {i},{j}: {np.nanmin(a):.1f}..{np.nanmax(a):.1f}", flush=True)
    c = np.linspace(-half, half, n)
    X, Y = np.meshgrid(c, c)
    LAT = lat0 - Y / k
    LON = lon0 + X / (k * math.cos(math.radians(lat0)))
    row = (nn - LAT) / (nn - s) * full.shape[0] - 0.5
    col = (LON - w) / (e - w) * full.shape[1] - 0.5
    return map_coordinates(np.nan_to_num(full, nan=0.0), [row, col], order=1, mode="nearest").astype(np.float32)


DEM_CITIES = {
    "newyork": (40.7300, -73.9950, 5000, "3dep_1m"),
    "jakarta": (-6.2000, 106.8220, 4500, cop_url),
    "singapore": (1.2850, 103.8550, 4000, cop_url),
    "tokyo": (35.6840, 139.7490, 6000, cop_url),
    "seattle": (47.6120, -122.3420, 5500, "3dep_1m"),
    "cornell": (42.4496, -76.4842, 2400, "3dep_1m"),
}
DEM_N = {"seattle": 4097, "newyork": 4097, "cornell": 2049}   # 2.8 m samples of the 1 m lidar DEM (default 1025)
BACKDROPS = {  # name: lat, lon, half_m, n
    "rainier": (46.8529, -121.7604, 14000, 513, usgs_url),
    "fuji": (35.3606, 138.7274, 16000, 513, cop_url),
    "olympics": (47.72, -123.25, 28000, 513, usgs_url),   # Olympic Mountains skyline west of Seattle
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
        n = DEM_N.get(name, 1025)
        Z = sample_3dep_is(lat, lon, half + 250.0, n) if fn == "3dep_1m" else sample(fn, lat, lon, half + 250.0, n)
        np.save(p, Z)
        print(f"  {name}: {np.nanmin(Z):.1f}..{np.nanmax(Z):.1f}", flush=True)
    for name, (lat, lon, half, n, fn) in BACKDROPS.items():
        p = os.path.join(OUT, f"{name}_dem.npy")
        if os.path.exists(p): continue
        print(name, flush=True)
        Z = sample(fn, lat, lon, half, n)
        np.save(p, Z)
        print(f"  {name}: {np.nanmin(Z):.1f}..{np.nanmax(Z):.1f}", flush=True)


# NYC Open Data (no restrictions on use: https://www.nyc.gov/opendata/get-started/FAQs), Socrata GeoJSON export
NYC_OPEN = {  # file: (dataset id, columns)
    "nyc_footprints": ("5zhs-2jue", "the_geom,bin,height_roof,ground_elevation,construction_year,feature_code,last_status_type"),
    "nyc_roadbed": ("i36f-5ih7", "the_geom,feat_code,sub_code"),
    "nyc_sidewalk": ("52n9-sdep", "the_geom,feat_code"),
    "nyc_median": ("ees7-4ufv", "the_geom,feat_code"),
}


def fetch_nyc_open(name="newyork", page=40000):
    lat, lon, half, _ = CITIES[name]
    s, w, n, e = bbox(lat, lon, half + MARGIN)
    d = os.path.join(OUT, name)
    os.makedirs(d, exist_ok=True)
    for fn, (ds, cols) in NYC_OPEN.items():
        dest = os.path.join(d, fn + ".json.gz")
        if os.path.exists(dest):
            continue
        feats, off = [], 0
        while True:
            q = urllib.parse.urlencode({"$select": cols, "$where": f"within_box(the_geom, {n}, {w}, {s}, {e})",
                                        "$limit": page, "$offset": off, "$order": ":id"})
            url = f"https://data.cityofnewyork.us/resource/{ds}.geojson?{q}"
            for a in range(6):
                try:
                    req = urllib.request.Request(url, headers={"User-Agent": "SentientFPV-mapgen/1.0"})
                    with urllib.request.urlopen(req, timeout=600) as r:
                        got = json.loads(r.read())["features"]
                    break
                except Exception as ex:
                    print(f"  {fn} offset {off} attempt {a}: {ex}", flush=True)
                    time.sleep(10 + 10 * a)
            else:
                raise RuntimeError(f"{fn}: download failed")
            feats += got
            off += page
            print(f"  {fn}: {len(feats)}", flush=True)
            if len(got) < page:
                break
        with gzip.open(dest, "wt") as fh:
            json.dump({"type": "FeatureCollection", "features": feats}, fh)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--street"]:
        sel = sys.argv[2:] or list(CITIES)
        fetch_street(sel)
        if "newyork" in sel:
            fetch_nyc_open("newyork")
        print("ALL DONE", flush=True)
        sys.exit(0)
    sel = sys.argv[1:] or list(CITIES)
    fetch_osm(sel)
    fetch_relations(sel)
    fetch_dem(sel)
    if "newyork" in sel:
        fetch_nyc_open("newyork")
    print("ALL DONE", flush=True)
