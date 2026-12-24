#!/usr/bin/env python3
"""Download the Valdrada v0.7.1 files the Manhattan map needs (tiles, textures, vehicles, people, trees).

Usage: python fetch.py <cache_dir>   (cache stays outside git; re-runs skip files already present)
Data: https://github.com/mkturkcan/valdrada  (city tiles ODbL 1.0, CARLA vehicles CC BY 4.0, Rocketbox people MIT)
"""
import concurrent.futures as cf
import json, os, sys, urllib.request

REPO = "https://huggingface.co/datasets/mehmetkeremturkcan/valdrada"
TAG = "v0.7.1"
BASE = f"{REPO}/resolve/{TAG}/Content/"

# 512 m tiles: core is flyable Midtown (Central Park South down to ~W 36th, 8th Ave to 3rd Ave); the ring is skyline
CORE = [(x, z) for x in range(-3, 1) for z in range(3, 8)]
RING = [(x, z) for x in range(-5, 3) for z in range(1, 10) if (x, z) not in CORE]

VEHICLES = ["taxi", "taxinv200", "mtalfs", "mtaxd40", "nypd", "suv", "model3", "impala", "lincoln", "mercedes",
            "mini", "charger", "van", "cargovan", "boxtruck26", "stepvan", "uspsllv", "foodtruck", "dsny", "ambulance"]
PBR = ["asphalt", "asphalt_patch", "sidewalk", "concrete_smooth", "concrete_precast", "brick_red", "brick_brown",
       "brick_tan", "brownstone", "stone_lime", "granite", "stucco", "panel_paint", "roof_gravel", "roof_tpo",
       "paving_brick", "mulch"]
PED_BODIES = 18
# the tower records and measured roof levels the facade exporter (vd_export.mjs) reads, from Valdrada's repository
VDDATA = "https://raw.githubusercontent.com/mkturkcan/valdrada/30009f5/client/public/data/"


def get(url, dst):
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return 0
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=300) as r, open(dst + ".part", "wb") as f:
                while chunk := r.read(1 << 20):
                    f.write(chunk)
            os.replace(dst + ".part", dst)
            return os.path.getsize(dst)
        except Exception as e:  # noqa: BLE001
            if attempt == 3:
                raise RuntimeError(f"{url}: {e}")
    return 0


def main(cache):
    get(BASE + "tiles/manifest.json", f"{cache}/tiles/manifest.json")
    have = json.load(open(f"{cache}/tiles/manifest.json"))["tiles"]
    files = [f"tiles/{have[f'{x}_{z}']['f']}" for x, z in CORE + RING if f"{x}_{z}" in have]
    files += [f"models/fleet24/{v}.glb" for v in VEHICLES]
    files += [f"textures/pbr/{t}/{m}.ktx2" for t in PBR for m in ("albedo", "normal", "orm")]
    files += ["textures/grass_col.jpg", "textures/grass_nrm.jpg"]
    files += ["models/trees25/trees25.bin", "models/trees25/trees25.json", "models/peds24/clips.json",
              "models/peds24/clips_gen2.bin", "models/peds24/manifest.json", "models/peds24/rb27/manifest.json",
              "models/peds24/rb27/NOTICE.md", "models/trees25/NOTICE.md"]
    files += [f"models/peds24/rb27/tex/{m}.ktx2" for m in ("albedo", "hair")]
    total = 0
    with cf.ThreadPoolExecutor(8) as ex:
        total += sum(ex.map(lambda f: get(BASE + f, f"{cache}/{f}"), files))
    peds = json.load(open(f"{cache}/models/peds24/rb27/manifest.json"))
    adults = [b for b in peds["bodies"] if "_Adult_" in b or "Business" in b]
    pick = adults[:: max(1, len(adults) // PED_BODIES)][:PED_BODIES]
    with cf.ThreadPoolExecutor(8) as ex:
        total += sum(ex.map(lambda b: get(BASE + "models/peds24/" + peds["bodies"][b]["file"],
                                          f"{cache}/models/peds24/" + peds["bodies"][b]["file"]), pick))
    get(VDDATA + "towers/records.json", f"{cache}/vddata/towers/records.json")
    with cf.ThreadPoolExecutor(8) as ex:
        total += sum(ex.map(lambda t: get(VDDATA + f"m64/t_{t[0]}_{t[1]}.json", f"{cache}/vddata/m64/t_{t[0]}_{t[1]}.json"), CORE))
    json.dump({"tag": TAG, "core": CORE, "ring": RING, "vehicles": VEHICLES, "pbr": PBR, "peds": pick},
              open(f"{cache}/selection.json", "w"))
    print(f"valdrada cache ready: {len(files) + len(pick)} files, downloaded {total / 1e6:.0f} MB")


if __name__ == "__main__":
    main(sys.argv[1])
