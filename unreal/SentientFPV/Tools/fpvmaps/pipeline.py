"""Top-level build: download -> import -> materials -> one level per map. Safe to re-run."""
import json
import os
import struct
import time
import zlib

import unreal

from . import assets, levels, perf, ue
from .maps_config import MAPS, ORDER

TOOLS_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA_DIR = os.path.join(TOOLS_DIR, "data")
CACHE_DIR = os.path.join(TOOLS_DIR, "_downloads")
GATE_FRAME_TEXTURE = "rusty_metal_02"


def _png(path, rgb, size=4):
    """Tiny solid-colour PNG (no PIL inside the editor's Python)."""
    if os.path.isfile(path):
        return path
    raw = b"".join(b"\x00" + bytes(rgb) * size for _ in range(size))

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)
    return path


def _project_dir():
    return os.path.abspath(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))


def _needs(names):
    models, textures = set(), {GATE_FRAME_TEXTURE}
    for name in names:
        cfg = MAPS[name]
        with open(os.path.join(DATA_DIR, cfg["data"])) as f:
            layout = json.load(f)
        models.update(g["asset"] for g in layout["scatter"].values())
        textures.update(cfg["terrain"][k] for k in "ABCD")
        textures.update(k.split("@", 1)[0] for k in cfg.get("kit", {}))   # "set@variant" = same set, other tint
        if layout.get("palms"):
            textures.update((cfg.get("palm", {}).get("bark", "palm_tree_bark"), cfg.get("palm", {}).get("leaf", "leafy_grass")))
        if layout.get("backdrops"):
            textures.add(cfg.get("backdrop", {}).get("texture", "snow_02"))
        if cfg.get("moss_texture"):
            textures.add(cfg["moss_texture"])
        textures.update(a[7] for a in layout.get("arches", []))
        street = os.path.join(DATA_DIR, os.path.splitext(cfg["data"])[0] + "_street.json")
        if os.path.exists(street):     # street layer kit (streets.py)
            textures.update(("concrete_wall_008", "rusty_metal_02", "rusty_painted_metal", "painted_concrete",
                             "asphalt_02", "leafy_grass"))
    return sorted(models), sorted(textures)


def run(selected=None):
    t0 = time.time()
    project = _project_dir()
    ue.set_log_file(os.path.join(project, "Saved", "Logs", "FpvBuildMaps.log"))
    work = os.path.join(project, "Intermediate", "FpvMaps")
    os.makedirs(work, exist_ok=True)

    names = [n for n in ORDER if not selected or n.lower() in {s.lower() for s in selected}]
    if not names:
        ue.error(f"no maps match {selected}; choose from {ORDER}")
        return False
    ue.log(f"building maps: {', '.join(names)}  (project {project})")

    with open(os.path.join(DATA_DIR, "polyhaven_manifest.json")) as f:
        manifest = json.load(f)
    model_ids, texture_ids = _needs(names)

    # 1. downloads (cached in Tools/_downloads)
    if not assets.download_all(manifest, CACHE_DIR, model_ids, texture_ids):
        ue.warn("some downloads failed; the assets that use them will be skipped")

    # 2. shared textures, axis calibration, master materials
    white = assets.import_local_texture(_png(os.path.join(work, "T_White.png"), (255, 255, 255)), "T_White", "color")
    white_mask = assets.import_local_texture(_png(os.path.join(work, "T_WhiteMask.png"), (255, 255, 255)),
                                             "T_WhiteMask", "masks")
    flat_n = assets.import_local_texture(_png(os.path.join(work, "T_FlatNormal.png"), (128, 128, 255)),
                                         "T_FlatNormal", "normal")
    water_n = assets.import_local_texture(os.path.join(DATA_DIR, "T_WaterNormal.png"), "T_WaterNormal", "normal")
    axis = assets.calibrate_axes(work)
    masters = assets.build_masters(white, white_mask, flat_n)

    # 3. texture sets
    textures = {}
    with unreal.ScopedSlowTask(len(texture_ids), "SentientFPV: importing textures") as task:
        task.make_dialog(True)
        for t in texture_ids:
            task.enter_progress_frame(1, t)
            try:
                textures[t] = assets.import_texture_set(manifest, CACHE_DIR, t)
            except Exception:
                ue.log_exception(f"texture set {t}")

    # 4. models
    models = {}
    with unreal.ScopedSlowTask(len(model_ids), "SentientFPV: importing models") as task:
        task.make_dialog(True)
        for m in model_ids:
            task.enter_progress_frame(1, m)
            try:
                models[m] = assets.import_model(manifest, CACHE_DIR, work, m, white_mask)
            except Exception:
                ue.log_exception(f"model {m}")
    ue.save_dirty()
    try:
        perf.cap_textures()
    except Exception:
        ue.log_exception("texture cap")

    # 5. levels, each on its own so one failure doesn't block the rest
    ctx = levels.Ctx(axis, DATA_DIR, work, textures, models, masters, white_mask, water_n)
    built, failed = [], []
    for name in names:
        try:
            levels.build_map(ctx, name, MAPS[name])
            built.append(name)
        except Exception:
            ue.log_exception(f"map {name}")
            failed.append(name)
        ue.save_dirty()
    try:
        levels.ensure_freefly()
    except Exception:
        ue.log_exception("FreeFly level")
    if built:
        ue.level_load(f"/Game/Maps/{built[0]}")

    ue.log("=" * 60)
    ue.log(f"done in {(time.time() - t0) / 60:.1f} min. built: {built or 'none'}  failed: {failed or 'none'}")
    if ue.WARNINGS:
        ue.log(f"{len(ue.WARNINGS)} warning(s):")
        for w in ue.WARNINGS[:60]:
            ue.log("  - " + w.splitlines()[0])
    ue.log(f"full log: {os.path.join(project, 'Saved', 'Logs', 'FpvBuildMaps.log')}")
    return not failed


def run_perf_only(selected=None):
    """Re-apply the perf pass to levels that are already built. Minutes, not the full rebuild."""
    t0 = time.time()
    project = _project_dir()
    ue.set_log_file(os.path.join(project, "Saved", "Logs", "FpvApplyPerf.log"))
    names = [n for n in ORDER if not selected or n.lower() in {s.lower() for s in selected}]
    ue.log(f"perf pass: {', '.join(names)}  (project {project})")
    done, missing = perf.apply_all(DATA_DIR, MAPS, names)
    if done:
        ue.level_load(f"/Game/Maps/{done[0]}")
    ue.log(f"perf pass done in {(time.time() - t0) / 60:.1f} min. updated: {done or 'none'}  "
           f"not built / failed: {missing or 'none'}")
    if ue.WARNINGS:
        ue.log(f"{len(ue.WARNINGS)} warning(s):")
        for w in ue.WARNINGS[:60]:
            ue.log("  - " + w.splitlines()[0])
    return not missing
