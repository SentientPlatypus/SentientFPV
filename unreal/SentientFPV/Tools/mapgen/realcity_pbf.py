"""Convert buildings from an .osm.pbf extract (Geofabrik / BBBike) into the same gzip JSON the Overpass
tiles use (Tools/mapgen/realcity.py reads both and de-duplicates by OSM id). Needs `pip install osmium`.

    python3 realcity_pbf.py <city> <extract.osm.pbf>
"""
import gzip
import json
import os
import sys

import osmium

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import realcity  # noqa: E402


class H(osmium.SimpleHandler):
    def __init__(self, bbox):
        super().__init__()
        self.s, self.w, self.n, self.e = bbox
        self.out = []

    def _keep(self, tags):
        return "building" in tags or "building:part" in tags

    def _inside(self, pts):
        la = sum(p[0] for p in pts) / len(pts)
        lo = sum(p[1] for p in pts) / len(pts)
        return self.s <= la <= self.n and self.w <= lo <= self.e

    def way(self, w):
        if not self._keep(w.tags) or len(w.nodes) < 4 or w.nodes[0].ref != w.nodes[-1].ref:
            return
        try:
            pts = [(n.lat, n.lon) for n in w.nodes]
        except osmium.InvalidLocationError:
            return
        if not self._inside(pts):
            return
        self.out.append({"type": "way", "id": w.id, "tags": dict(w.tags),
                         "geometry": [{"lat": round(a, 7), "lon": round(b, 7)} for a, b in pts]})

    def area(self, a):
        if a.from_way() or not self._keep(a.tags):
            return
        members = []
        for ring in a.outer_rings():
            try:
                pts = [(n.lat, n.lon) for n in ring]
            except osmium.InvalidLocationError:
                continue
            if len(pts) >= 4:
                members.append({"type": "way", "role": "outer",
                                "geometry": [{"lat": round(x, 7), "lon": round(y, 7)} for x, y in pts]})
        if members and self._inside([(g["lat"], g["lon"]) for m in members for g in m["geometry"]]):
            self.out.append({"type": "relation", "id": a.orig_id(), "tags": dict(a.tags), "members": members})


def main():
    name, mod = realcity.city_module(sys.argv[1])
    proj = realcity.Proj(mod.CONFIG)
    h = H(proj.bbox())
    h.apply_file(sys.argv[2], locations=True, idx="flex_mem")
    out = os.path.join(realcity.cache_dir(name), "osm", "b_pbf.json.gz")
    with gzip.open(out, "wt") as f:
        json.dump({"elements": h.out}, f, separators=(",", ":"))
    print(f"{len(h.out)} buildings/parts -> {out}")


if __name__ == "__main__":
    main()
