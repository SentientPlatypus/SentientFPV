"""Build Tools/data/polyhaven_manifest.json from the Poly Haven API.

Runs on any machine with network access (not inside Unreal). The Unreal build
script only reads the manifest, so it never depends on the API at build time.

    python3 make_manifest.py            # query API, write manifest
    python3 make_manifest.py --verify   # also HEAD-check every URL
"""
import json
import os
import sys
import urllib.request

API = "https://api.polyhaven.com"
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "data", "polyhaven_manifest.json")

# Terrain / surface texture sets (diff + nor_dx + arm), 2k.
TEXTURES = [
    # alpine
    "leafy_grass", "forest_ground_04", "quarry_wall", "snow_02",
    # canyon
    "red_sand", "cracked_red_ground", "sandstone_cracks",
    # bando
    "concrete_wall_008", "painted_concrete", "damaged_concrete_floor", "rusty_metal_02",
    "rusty_corrugated_iron", "metal_grate_rusty", "concrete_moss", "rubble",
    # coast
    "coast_sand_01", "coast_sand_rocks_02", "seaside_rock",
    # autumn
    "forest_leaves_04", "brown_mud_leaves_01", "mossy_rock", "old_stone_wall", "mossy_stone_wall",
    # snow
    "snow_03", "rusty_painted_metal",
    # city
    "asphalt_02", "concrete_tile_facade", "dark_brick_wall", "rectangular_facade_tiles",
    # real cities (realcity.py: Los Angeles, ...)
    "aerial_asphalt_01", "dry_ground_rocks", "white_stucco", "beige_wall_001", "metal_plate", "concrete_panels",
    "palm_tree_bark", "clay_roof_tiles",
]
TEX_RES = "2k"

# Models. "skip" lists glTF mesh names to leave out (variants with baked node rotation, tiny bits).
MODELS = {
    "pine_sapling_small": {"kind": "foliage"},
    "fir_sapling": {"kind": "foliage"},
    "boulder_01": {"kind": "rock"},
    "rock_moss_set_01": {"kind": "rock"},
    "rock_moss_set_02": {"kind": "rock", "skip": ["low.004"]},
    "grass_medium_01": {"kind": "grass", "max_variants": 8},
    "fern_02": {"kind": "grass"},
    "dead_tree_trunk_02": {"kind": "rock"},
    "tree_stump_01": {"kind": "rock"},
    "mountainside": {"kind": "rock"},
    "rock_face_01": {"kind": "rock"},
    "rock_face_02": {"kind": "rock"},
    "namaqualand_boulder_02": {"kind": "rock"},
    "namaqualand_boulder_05": {"kind": "rock"},
    "namaqualand_cliff_01": {"kind": "rock"},
    "namaqualand_cliff_02": {"kind": "rock"},
    "quiver_tree_01": {"kind": "foliage"},
    "quiver_tree_02": {"kind": "foliage"},
    "dead_quiver_trunk": {"kind": "rock"},
    "shrub_04": {"kind": "grass"},
    "wild_rooibos_bush": {"kind": "grass"},
    "concrete_road_barrier": {"kind": "prop"},
    "Barrel_01": {"kind": "prop"},
    "barrel_03": {"kind": "prop"},
    "utility_box_01": {"kind": "prop"},
    "street_lamp_01": {"kind": "prop"},
    # coast / autumn / snow / city
    "island_tree_02": {"kind": "foliage"},
    "searsia_lucida": {"kind": "foliage"},
    "coastal_cliff_02": {"kind": "rock"},
    "coast_rocks_01": {"kind": "rock"},
    "coast_rocks_05": {"kind": "rock"},
    "grass_medium_02": {"kind": "grass"},
    "shrub_01": {"kind": "grass"},
    "exterior_aircon_unit": {"kind": "prop"},
    "metal_trash_can": {"kind": "prop"},
    "covered_car": {"kind": "prop", "max_variants": 1},
    # real cities
    "jacaranda_tree": {"kind": "foliage"},
    "island_tree_01": {"kind": "foliage"},
    "island_tree_03": {"kind": "foliage"},
}
MODEL_RES = "1k"


def get_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": "SentientFPV-mapgen"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read().decode("utf-8"))


def head_ok(url):
    req = urllib.request.Request(url, method="HEAD", headers={"User-Agent": "SentientFPV-mapgen"})
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status == 200
    except Exception:
        return False


def file_entry(files, key, res, fmt="jpg"):
    e = files.get(key, {}).get(res, {}).get(fmt)
    if not e:
        return None
    return {"url": e["url"], "size": e["size"], "md5": e.get("md5", "")}


def texture_set(asset_id):
    files = get_json(f"{API}/files/{asset_id}")
    out = {}
    for role, keys in (("diff", ["Diffuse", "diff"]), ("nor", ["nor_dx"]), ("arm", ["arm"])):
        for k in keys:
            e = file_entry(files, k, TEX_RES)
            if e:
                out[role] = e
                break
        if role not in out:
            raise RuntimeError(f"{asset_id}: missing {role}")
    return out


def model_entry(asset_id, opts):
    files = get_json(f"{API}/files/{asset_id}")
    g = files["gltf"][MODEL_RES]["gltf"]
    gltf = get_json(g["url"])
    # basename -> files key, for every 1k jpg map
    by_base = {}
    for k, v in files.items():
        if isinstance(v, dict) and MODEL_RES in v and isinstance(v[MODEL_RES], dict) and "jpg" in v[MODEL_RES]:
            by_base[os.path.basename(v[MODEL_RES]["jpg"]["url"])] = k

    materials = []
    for m in gltf["materials"]:
        tex_idx = m.get("pbrMetallicRoughness", {}).get("baseColorTexture", {}).get("index")
        if tex_idx is None:
            raise RuntimeError(f"{asset_id}: material {m['name']} has no base color texture")
        uri = gltf["images"][gltf["textures"][tex_idx]["source"]]["uri"]
        diff_key = by_base[os.path.basename(uri)]
        prefix = "" if diff_key == "Diffuse" else diff_key[: -len("diff")]
        maps = {"diff": file_entry(files, diff_key, MODEL_RES)}
        nor = file_entry(files, prefix + "nor_dx", MODEL_RES)
        arm = file_entry(files, prefix + "arm", MODEL_RES)
        alpha = file_entry(files, (prefix + "alpha") if prefix else "Alpha", MODEL_RES)
        if nor:
            maps["nor"] = nor
        if arm:
            maps["arm"] = arm
        mode = m.get("alphaMode", "OPAQUE")
        if alpha and opts["kind"] in ("foliage", "grass"):
            mode = "MASK"  # needle / leaf cards: always cut out when a cutout map exists
        if mode in ("MASK", "BLEND"):
            if alpha:
                maps["alpha"] = alpha
                mode = "MASK"  # BLEND foliage is rendered masked (cheaper, sorts correctly)
            else:
                mode = "OPAQUE"  # geometric leaves / glass without a cutout map
        materials.append({"name": m["name"], "alpha_mode": mode, "two_sided": bool(m.get("doubleSided", False)),
                          "maps": maps})

    variants = []
    for ni, node in enumerate(gltf["nodes"]):
        if "mesh" not in node:
            continue
        mesh = gltf["meshes"][node["mesh"]]
        if mesh["name"] in opts.get("skip", []):
            continue
        if "rotation" in node or "scale" in node or "matrix" in node:
            continue
        mn = [1e9] * 3
        mx = [-1e9] * 3
        tris = 0
        for p in mesh["primitives"]:
            acc = gltf["accessors"][p["attributes"]["POSITION"]]
            mn = [min(a, b) for a, b in zip(mn, acc["min"])]
            mx = [max(a, b) for a, b in zip(mx, acc["max"])]
            tris += gltf["accessors"][p["indices"]]["count"] // 3
        variants.append({"node": ni, "mesh": node["mesh"], "name": mesh["name"],
                         "size_m": [round(b - a, 3) for a, b in zip(mn, mx)],
                         "height_m": round(mx[1] - mn[1], 3), "tris": tris})
    variants.sort(key=lambda v: -v["tris"])
    if "max_variants" in opts:
        variants = variants[: opts["max_variants"]]
    includes = {rel: {"url": v["url"], "size": v["size"]} for rel, v in g["include"].items() if rel.endswith(".bin")}
    return {"kind": opts["kind"], "gltf": {"url": g["url"], "size": g["size"]}, "bin": includes,
            "materials": materials, "variants": variants}


def main():
    verify = "--verify" in sys.argv
    # --missing: keep every existing entry byte-for-byte and only fetch ids not in the manifest yet
    manifest = {"source": "Poly Haven (polyhaven.com), all assets CC0", "textures": {}, "models": {}}
    if "--missing" in sys.argv and os.path.isfile(OUT):
        with open(OUT) as f:
            manifest = json.load(f)
    for t in TEXTURES:
        if t in manifest["textures"]:
            continue
        manifest["textures"][t] = texture_set(t)
        print("texture", t)
    for mid, opts in MODELS.items():
        if mid in manifest["models"]:
            continue
        manifest["models"][mid] = model_entry(mid, opts)
        print("model", mid, len(manifest["models"][mid]["variants"]), "variants")
    total = 0
    urls = []
    for t in manifest["textures"].values():
        for e in t.values():
            urls.append(e["url"]); total += e["size"]
    for m in manifest["models"].values():
        urls.append(m["gltf"]["url"]); total += m["gltf"]["size"]
        for e in m["bin"].values():
            urls.append(e["url"]); total += e["size"]
        for mat in m["materials"]:
            for e in mat["maps"].values():
                urls.append(e["url"]); total += e["size"]
    urls = sorted(set(urls))
    print(f"{len(urls)} files, {total / 1e6:.0f} MB")
    if verify:
        bad = [u for u in urls if not head_ok(u)]
        print("HEAD failures:", bad if bad else "none")
        if bad:
            sys.exit(1)
    with open(OUT, "w") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
    print("wrote", os.path.normpath(OUT))


if __name__ == "__main__":
    main()
