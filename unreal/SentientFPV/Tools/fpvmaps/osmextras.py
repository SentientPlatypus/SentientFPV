"""Extras for the OSM city maps (Tools/mapgen/osmcity.py + osmcities.py: NewYork, Jakarta, Singapore, Tokyo, Seattle).

Everything else in those layouts goes through realcity.py (same format as LosAngeles). This adds distant mountain
backdrops: a small DEM heightfield, pre-scaled to the real mountain's apparent size and bearing, placed far outside
the playable square with no collision and no shadows.
"""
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
