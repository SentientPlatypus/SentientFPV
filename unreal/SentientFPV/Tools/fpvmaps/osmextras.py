"""Extras for the OSM city maps (Tools/mapgen/osmcity.py + osmcities.py: NewYork, Jakarta, Singapore, Tokyo, Seattle).

Everything else in those layouts goes through realcity.py (same format as LosAngeles). This adds distant mountain
backdrops: a small DEM heightfield, pre-scaled to the real mountain's apparent size and bearing, placed far outside
the playable square with no collision and no shadows.
"""
import math
import os

import unreal

from . import assets, geom, materials, ue

ROOT = assets.ROOT


def _mesh(ctx, folder, name, hf, quads, key, material):
    asset_folder = f"{folder}/{name}"
    found = ue.find_assets(asset_folder, unreal.StaticMesh)
    if found and ue.version_ok(found[0], key):
        mesh = found[0]
    else:
        for m in found or []:
            ue.delete(m.get_path_name().split(".")[0])
        glb = os.path.join(ctx.work, "generated", folder.strip("/").replace("/", "_"), f"{name}.glb")
        os.makedirs(os.path.dirname(glb), exist_ok=True)
        v, nr, uv, t = hf.tile(0, 0, quads)
        P, N, T, I = [], [], [], []
        for (x, y, z) in v:
            P.extend(ctx.axis.to_gltf(x, y, z))
        for (x, y, z) in nr:
            N.extend(ctx.axis.dir_to_gltf(x, y, z))
        for (a, b) in uv:
            T.extend((a, b))
        flip = ctx.axis.flips_handedness()
        for a, b, c in t:
            I.extend((a, c, b) if flip else (a, b, c))
        geom.write_glb(glb, P, N, T, I, name)
        mesh, _ = assets.import_mesh_file(glb, asset_folder)
        if mesh is None:
            return None
        assets.enable_nanite(mesh, full_fallback=True)
        assets.no_collision(mesh)
        ue.stamp(mesh, key)
    if material is not None:
        try:
            mesh.set_material(0, material)
        except Exception as e:
            ue.warn(f"{name}: set_material failed: {e}")
    ue.save(mesh)
    return mesh


def build_backdrops(ctx, name, cfg, layout):
    from .levels import sm_actor
    bds = layout.get("backdrops") or []
    if not bds:
        return
    bc = cfg.get("backdrop", {})
    t = ctx.textures.get(bc.get("texture", "snow_02"))
    mi = None
    if t is not None:
        mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Backdrop", ctx.masters["triplanar"],
                                {"Base_D": t["color"], "Base_N": t["normal"], "Base_ARM": t["masks"]},
                                {"Tile": bc.get("tile", 8000.0), "MossAmount": 0.0, "MetallicScale": 0.0,
                                 "DirtAmount": bc.get("dirt", 0.2)},
                                {"Tint": tuple(bc.get("tint", (0.92, 0.95, 1.0)))})
    for b in bds:
        r16 = os.path.join(ctx.data_dir, b["heightmap"])
        hf = geom.Heightfield(r16, b["grid"], b["spacing_m"], b["z_min_m"], b["z_max_m"])
        key = f"bd{assets.file_digest(r16)}_{ctx.axis.src}{ctx.axis.sign}"
        mesh = _mesh(ctx, f"{ROOT}/Terrain/{name}", f"BD_{b['name']}", hf, b["grid"] - 1, key, mi)
        if mesh is None:
            ue.warn(f"{name}: backdrop {b['name']} mesh failed")
            continue
        x, y, z = b["loc"]
        sm_actor(mesh, (x * 100.0, y * 100.0, z * 100.0), (0, 0, 0), (1, 1, 1), f"Backdrop_{b['name']}", "Backdrop",
                 mi, collision=False, shadows=False)
        ue.log(f"{name}: backdrop {b['name']} at {x / 1000:.1f},{y / 1000:.1f} km")


# ----------------------------------------------------------------------------- optional real landmark models
# layout["models"]: [{"id", "file", "loc": [x, y, ground_z] m, "yaw", "height_m", "replace": [x, y, r]}]. A model is
# used only when its file is present in Tools/landmark_models/ (or $FPV_LANDMARK_MODELS); otherwise the procedural
# landmark stays. Licensed CC-BY models are downloaded by the player, never committed (see landmark_models/README.md).

def model_dir(ctx):
    return os.environ.get("FPV_LANDMARK_MODELS") or os.path.join(os.path.dirname(ctx.data_dir), "landmark_models")


def available_models(ctx, layout):
    d = model_dir(ctx)
    return [dict(m, path=os.path.join(d, m["file"])) for m in layout.get("models") or []
            if os.path.isfile(os.path.join(d, m["file"]))]


def strip_replaced(layout, models):
    """Drop the procedural boxes / cylinders inside each present model's replace circle."""
    circles = [m["replace"] for m in models]

    def keep(x, y):
        return all((x - cx) ** 2 + (y - cy) ** 2 > r * r for cx, cy, r in circles)

    nb, nc = len(layout.get("boxes", [])), len(layout.get("cylinders", []))
    layout["boxes"] = [b for b in layout.get("boxes", []) if keep(b[0], b[1])]
    layout["cylinders"] = [c for c in layout.get("cylinders", []) if keep(c[0], c[1])]
    return nb - len(layout["boxes"]), nc - len(layout["cylinders"])


def build_models(ctx, name, models):
    from .levels import sm_actor
    for m in models:
        mesh, new = assets.import_mesh_file(m["path"], f"{ROOT}/Landmarks/{name}/{m['id']}")
        if mesh is None:
            ue.warn(f"{name}: landmark model {m['file']} failed to import; procedural {m['id']} was removed")
            continue
        if new:
            assets.enable_nanite(mesh, full_fallback=False)
            sme = ue.subsystem("StaticMeshEditorSubsystem")
            if sme is not None:   # simplified collision: a few convex hulls, never per-triangle
                ue.try_call(sme, "remove_collisions", mesh, quiet=True)
                ue.try_call(sme, "set_convex_decomposition_collisions", mesh, 6, 12, 50000, quiet=True)
            ue.save(mesh)
        (x0, y0, z0), (x1, y1, z1) = assets.mesh_bounds(mesh)
        s = m["height_m"] * 100.0 / max(z1 - z0, 1.0)
        ox_, oy_ = (x0 + x1) / 2 * s, (y0 + y1) / 2 * s
        yaw = math.radians(m.get("yaw", 0.0))
        rx, ry = ox_ * math.cos(yaw) - oy_ * math.sin(yaw), ox_ * math.sin(yaw) + oy_ * math.cos(yaw)
        x, y, z = m["loc"]
        sm_actor(mesh, (x * 100.0 - rx, y * 100.0 - ry, z * 100.0 - z0 * s), (0, m.get("yaw", 0.0), 0), (s, s, s),
                 f"Landmark_{m['id']}", "Landmarks")
        ue.log(f"{name}: real model {m['file']} ({m.get('license', '?')}) at scale {s:.3f}")
