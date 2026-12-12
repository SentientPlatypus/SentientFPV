"""Performance pass for the generated levels, tuned for 8 GB laptop GPUs (RTX 4070 Laptop).

Idempotent: every value is absolute, so it can run any number of times. build_map() applies it
before saving a level, and Tools/apply_perf.py re-applies it to levels that are already built
(no downloads, no re-import, no regeneration).

What it changes and why:
- Grass/shrubs: end cull capped at 100 m, wind (WPO) off beyond 25 m, no shadows, kept out of
  Lumen's scene and distance fields (tens of thousands of masked two-sided instances were the
  biggest Lumen + overdraw cost), density scaling on so the F6 preset can thin them.
- Trees: wind off beyond 60 m (was 250 m). WPO forces Nanite's programmable raster and
  invalidates virtual shadow map pages every frame, which was the main VSM cost. End cull capped
  at 1.4 km.
- Rocks/props: WPO evaluation off (their material has none), shadows kept.
- Hidden trunk colliders: never rendered, never in Lumen / distance fields / shadows.
- Textures under /Game/Environment: anything above 2048 px is capped at 2048 (Poly Haven sets are
  downloaded at 1k-2k today; this guards future 4k additions).
"""
import json
import os

import unreal

from . import ue

ROOT = "/Game/Environment"
PERF_VERSION = "p1"
MAX_TEXTURE = 2048

KIND = {
    "grass": {"cull_cap_m": 100, "wpo_m": 25, "shadows": False, "lumen": False, "density": True},
    "tree": {"cull_cap_m": 1400, "wpo_m": 60, "shadows": True, "lumen": True, "density": False},
    "rock": {"cull_cap_m": 0, "wpo_m": None, "shadows": True, "lumen": True, "density": False},
    "prop": {"cull_cap_m": 0, "wpo_m": None, "shadows": True, "lumen": True, "density": False},
}


def scatter_settings(kind, cull_m):
    """(start_cm, end_cm, wpo_disable_cm or None, shadows, lumen, density) for one scatter group."""
    k = KIND.get(kind, KIND["rock"])
    start, end = (cull_m or (0, 0))[:2]
    if k["cull_cap_m"] and end > 0:
        end = min(end, k["cull_cap_m"])
        start = min(start, end * 0.7)
    wpo = None if k["wpo_m"] is None else int(k["wpo_m"] * 100)
    return int(start * 100), int(end * 100), wpo, k["shadows"], k["lumen"], k["density"]


def apply_component(comp, kind, cull_m, visible=True):
    """Apply the perf settings to one instanced component. Safe to call repeatedly."""
    if not visible:
        comp.set_cast_shadow(False)
        ue.try_set(comp, "affect_distance_field_lighting", False, quiet=True)
        ue.try_set(comp, "affect_dynamic_indirect_lighting", False, quiet=True)
        ue.try_set(comp, "evaluate_world_position_offset", False, quiet=True)
        return
    start, end, wpo, shadows, lumen, density = scatter_settings(kind, cull_m)
    if end > 0:
        if ue.try_call(comp, "set_cull_distances", start, end, quiet=True) is None:
            ue.try_set(comp, "instance_start_cull_distance", start, quiet=True)
            ue.try_set(comp, "instance_end_cull_distance", end, quiet=True)
    if wpo is None:
        ue.try_set(comp, "evaluate_world_position_offset", False, quiet=True)
    else:
        ue.try_set(comp, "evaluate_world_position_offset", True, quiet=True)
        ue.try_set(comp, "world_position_offset_disable_distance", wpo, quiet=True)
    comp.set_cast_shadow(bool(shadows))
    ue.try_set(comp, "affect_distance_field_lighting", bool(lumen), quiet=True)
    ue.try_set(comp, "affect_dynamic_indirect_lighting", bool(lumen), quiet=True)
    if density:
        ue.try_set(comp, "enable_density_scaling", True, quiet=True)


def _group_of(actor):
    """Scatter group name from the actor's outliner folder ("Scatter/<group>") or label ("<group>_<n>")."""
    try:
        folder = str(actor.get_folder_path())
        if folder.startswith("Scatter/"):
            return folder.split("/", 1)[1]
    except Exception:
        pass
    try:
        return str(actor.get_actor_label()).rsplit("_", 1)[0]
    except Exception:
        return None


def apply_level(layout):
    """Apply to every scatter actor in the currently loaded level. Returns the number of components touched."""
    groups = layout.get("scatter", {})
    cls = getattr(unreal, "FpvScatterActor", None)
    if cls is None:
        ue.warn("perf: FpvScatterActor class not found (C++ not built?); scatter perf settings skipped")
        return 0
    n = 0
    for a in ue.all_actors():
        if not isinstance(a, cls):
            continue
        gname = _group_of(a)
        g = groups.get(gname)
        if g is None:
            continue
        comp = a.get_editor_property("instances")
        if comp is None:
            continue
        try:
            a.modify()
        except Exception:
            pass
        label = ""
        try:
            label = str(a.get_actor_label())
        except Exception:
            pass
        visible = not label.endswith("_trunks")
        try:
            apply_component(comp, g.get("kind", "rock"), g.get("cull_m", [0, 0]), visible)
            n += 1
        except Exception as e:
            ue.warn(f"perf: {label}: {e}")
    return n


def _textures_under(root):
    """Texture2D assets under root, found through the asset registry so meshes/materials aren't loaded."""
    EAL = unreal.EditorAssetLibrary
    if not EAL.does_directory_exist(root):
        return
    for p in EAL.list_assets(root, recursive=True, include_folder=False):
        path = str(p).split(".")[0]
        try:
            ad = EAL.find_asset_data(path)
            try:
                cls = str(ad.asset_class_path.asset_name)
            except Exception:
                cls = str(ad.asset_class)
        except Exception:
            cls = ""
        if cls != "Texture2D":
            continue
        tex = ue.load(path)
        if tex is not None:
            yield tex


def cap_textures(root=ROOT, max_size=MAX_TEXTURE):
    """Cap imported textures at max_size. Only touches textures that are actually larger (no recompress otherwise)."""
    changed = 0
    for tex in _textures_under(root):
        try:
            w = int(tex.blueprint_get_size_x())
            h = int(tex.blueprint_get_size_y())
            cur = int(tex.get_editor_property("max_texture_size"))
        except Exception:
            continue
        if max(w, h) <= max_size or (0 < cur <= max_size):
            continue
        if "_Glyphs_" in tex.get_name():      # SDF sign-text atlases (Tokyo: 4096) need full resolution
            continue
        if ue.try_set(tex, "max_texture_size", max_size, quiet=True) is not False:
            ue.save(tex)
            changed += 1
    ue.log(f"perf: textures capped at {max_size} px: {changed} changed")
    return changed


def apply_all(data_dir, maps, names):
    """Load each built level, apply the perf pass, save. Returns (done, missing)."""
    done, missing = [], []
    cap_textures()
    for name in names:
        path = f"/Game/Maps/{name}"
        if not ue.exists(path):
            missing.append(name)
            continue
        with open(os.path.join(data_dir, maps[name]["data"])) as f:
            layout = json.load(f)
        ue.save_dirty()
        if not ue.level_load(path):
            ue.error(f"perf: could not load {path}")
            missing.append(name)
            continue
        n = apply_level(layout)
        if not ue.level_save():
            ue.error(f"perf: saving {path} failed")
            missing.append(name)
            continue
        ue.log(f"perf: {name}: {n} scatter components updated and saved")
        done.append(name)
    return done, missing
