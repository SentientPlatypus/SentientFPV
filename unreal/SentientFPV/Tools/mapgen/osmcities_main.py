"""Entry point: python3 cities_main.py [--only NewYork,...] [--preview DIR]"""
import math
import os
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import osmcities as cities  # noqa: E402
import citypreview as cp  # noqa: E402

COLORS = {
    "fac_glass": (95, 120, 150), "fac_glass2": (80, 110, 105), "fac_stone": (200, 190, 170), "fac_concrete": (170, 168, 162),
    "fac_brick": (150, 85, 65), "fac_brick2": (110, 70, 60), "fac_white": (225, 222, 215), "fac_beige": (210, 190, 160),
    "fac_panel": (185, 185, 180), "roof_clay": (180, 90, 55), "roof_grey": (90, 92, 98), "roof_tin": (150, 120, 95),
    "road": (55, 55, 58), "rail": (95, 85, 75), "deck": (165, 160, 150), "pillar": (160, 155, 148), "pier": (130, 115, 95),
    "pole": (60, 60, 60), "granite": (175, 160, 140), "verdigris": (110, 170, 150), "steel_blue": (95, 115, 140),
    "steel_dark": (60, 62, 66), "tank": (120, 85, 60), "tank_roof": (70, 60, 55), "hl_deck": (120, 135, 95),
    "red_paint": (220, 70, 40), "white_paint": (235, 235, 235), "gold": (230, 180, 70), "zebra": (240, 240, 240),
    "white_steel": (215, 222, 230), "stone_white": (230, 225, 215), "hull": (235, 235, 235), "hull_green": (40, 110, 70),
    "tree_trunk": (110, 70, 110), "wheel": (225, 228, 235), "skydeck": (200, 205, 210),
    "fac_black": (38, 40, 46), "fac_wood": (150, 140, 120), "roof_dark": (58, 60, 64), "steel_green": (95, 120, 105),
    "rust": (125, 70, 45),
}
GLOW = {"lamp": (255, 200, 120), "aviation": (255, 30, 20), "torch": (255, 200, 80), "neon_pink": (255, 40, 160),
        "neon_cyan": (40, 230, 255), "neon_yellow": (255, 230, 60), "neon_green": (80, 255, 120), "neon_red": (255, 50, 40),
        "neon_blue": (60, 100, 255), "screen_a": (120, 200, 255), "screen_b": (255, 150, 220), "pool": (80, 200, 255),
        "flame": (255, 190, 60), "capsule": (240, 245, 255), "tree_glow": (200, 80, 255), "deck_light": (255, 230, 180),
        "ferry_light": (255, 235, 200), "clock": (255, 245, 220)}

BUILDERS = {"NewYork": "build_newyork", "Jakarta": "build_jakarta", "Singapore": "build_singapore",
            "Tokyo": "build_tokyo", "Seattle": "build_seattle",
            "Cornell": "build_cornell"}
SKY = {"NewYork": "dusk", "Jakarta": "haze", "Singapore": "dusk", "Tokyo": "night", "Seattle": "overcast", "Cornell": "day"}


def previews(c, layout, out_dir):
    # back to plain material ids (the saved layout uses "texture@id" keys) and palms as simple prisms
    names = layout.get("box_materials") or []
    lay = dict(layout)
    lay["boxes"] = [b[:7] + [names[b[7]].split("@")[-1] if isinstance(b[7], int) else b[7]] + b[8:] for b in layout["boxes"]]
    lay["cylinders"] = [cy[:7] + [str(cy[7]).split("@")[-1]] for cy in layout["cylinders"]]
    for x, y, z, yaw, pitch, roll, s, v in layout.get("palms", []):
        h = (16.5 if v == 0 else 9.5) * s
        lay["cylinders"].append([x, y, z + h / 2, 0.25, h, 0.0, 0.0, "palm_trunk"])
        lay["boxes"].append([x, y, z + h, 7.0 * s, 7.0 * s, 1.2, yaw, "frond"])
    layout = lay
    name = c.name.lower()
    cp.topdown(layout, c.Z, c.half, c.mask, os.path.join(out_dir, f"{name}_topdown.png"), COLORS, GLOW)
    views = c.views if hasattr(c, "views") else []
    for i, (cam, tgt, title) in enumerate(views):
        cp.render(layout, c.Z, c.half, c.mask, os.path.join(out_dir, f"{name}_view{i + 1}.png"), cam, tgt, COLORS, GLOW,
                  sky=SKY.get(c.name, "day"), title=f"{c.name}: {title}", max_dist=5000.0)


def main():
    only = None
    out_dir = None
    if "--only" in sys.argv:
        only = [s.strip() for s in sys.argv[sys.argv.index("--only") + 1].split(",")]
    if "--preview" in sys.argv:
        out_dir = sys.argv[sys.argv.index("--preview") + 1]
        os.makedirs(out_dir, exist_ok=True)
    for name, fn in BUILDERS.items():
        if only and name not in only:
            continue
        if not hasattr(cities, fn):
            print("skip (not implemented)", name)
            continue
        print(f"== {name}", flush=True)
        c, t, layout = getattr(cities, fn)()
        s = layout["stats"]
        inst = len(layout["boxes"]) + len(layout["cylinders"]) + 2 * len(layout.get("palms", [])) + sum(len(g["items"]) for g in layout["scatter"].values())
        print(f"{name}: {t.n}x{t.n} @ {t.spacing:.2f} m ({t.size:.0f} m), z {t.zmin}..{t.zmax}, gates {len(layout['gates'])}, "
              f"boxes {len(layout['boxes'])}, cylinders {len(layout['cylinders'])}, instances {inst}, stats {s}", flush=True)
        if out_dir:
            t0 = time.time()
            previews(c, layout, out_dir)
            print(f"  previews in {time.time() - t0:.0f}s", flush=True)


if __name__ == "__main__":
    main()
