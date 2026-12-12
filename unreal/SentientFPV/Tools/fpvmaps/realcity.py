"""Unreal side of the real-city maps (layouts with "realcity": true, from Tools/mapgen/realcity.py).

- terrain: Nanite tiles with landuse vertex colours (grass / sand / dry) on M_FpvTerrainVC
- structures: hundreds of thousands of boxes as Nanite instances (generated unit cube / cylinder / sphere),
  grouped per material and per size class so small things get cull distances and stay out of Lumen
- kit materials accept "texture@variant" keys (same Poly Haven set, different tint)
- procedural palms (trunk + crown meshes, instanced)
"""
import os
import zlib

import unreal

from . import assets, geom, materials, ue

ROOT = assets.ROOT
GEN_TAG = "FpvGenerated"
PRIM_VERSION = "rc1"


def texture_id(key):
    return key.split("@", 1)[0]


# ----------------------------------------------------------------------------- terrain


def _landuse(ctx, layout):
    path = os.path.join(ctx.data_dir, layout["landuse"])
    with open(path, "rb") as f:
        raw = zlib.decompress(f.read())
    n = layout["grid"]
    if len(raw) != n * n * 3:
        raise ValueError(f"{path}: expected {n * n * 3} bytes, got {len(raw)}")
    return raw


def build_terrain(ctx, name, cfg, layout):
    tcfg = cfg["terrain"]
    tx = {}
    for layer in "ABCD":
        t = ctx.textures[tcfg[layer]]
        tx[f"{layer}_D"], tx[f"{layer}_N"], tx[f"{layer}_ARM"] = t["color"], t["normal"], t["masks"]
    flat = {"color": tx["A_D"], "normal": tx["A_N"], "masks": tx["A_ARM"]}
    master = materials.build_terrain(f"{ROOT}/Materials/M_FpvTerrainVC", flat, vc=True)
    mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Terrain", master, tx, tcfg.get("scalars"), tcfg.get("vectors"))
    r16 = os.path.join(ctx.data_dir, layout["heightmap"])
    hf = geom.Heightfield(r16, layout["grid"], layout["spacing_m"], layout["z_min_m"], layout["z_max_m"])
    lu = _landuse(ctx, layout)
    n = layout["grid"]
    tiles = cfg["tiles"]
    quads = (n - 1) // tiles
    key = (f"tvc{assets.file_digest(r16)}{assets.file_digest(os.path.join(ctx.data_dir, layout['landuse']))}"
           f"_{tiles}_{ctx.axis.src}{ctx.axis.sign}")
    meshes = []
    with unreal.ScopedSlowTask(tiles * tiles, f"SentientFPV: {name} terrain") as task:
        task.make_dialog(True)
        for ty in range(tiles):
            for txi in range(tiles):
                task.enter_progress_frame(1, f"tile {txi},{ty}")
                m = _vc_tile_mesh(ctx, f"{ROOT}/Terrain/{name}", f"T_{txi}_{ty}", hf, lu, n, txi, ty, quads, key, mi)
                if m is not None:
                    meshes.append((txi, ty, m))
    ue.log(f"{name}: {len(meshes)}/{tiles * tiles} terrain tiles ready (vertex-coloured)")
    return meshes, mi


def _vc_tile_mesh(ctx, folder, name, hf, lu, n, txi, ty, quads, key, material):
    asset_folder = f"{folder}/{name}"
    found = ue.find_assets(asset_folder, unreal.StaticMesh)
    if found and ue.version_ok(found[0], key):
        mesh = found[0]
    else:
        for m in found:
            ue.delete(m.get_path_name().split(".")[0])
        glb = os.path.join(ctx.work, "generated", folder.strip("/").replace("/", "_"), f"{name}.glb")
        os.makedirs(os.path.dirname(glb), exist_ok=True)
        v, nr, uv, t = hf.tile(txi, ty, quads)
        cols = []
        x0, y0 = txi * quads, ty * quads
        for j in range(quads + 1):
            row = (y0 + j) * n
            for i in range(quads + 1):
                o = (row + x0 + i) * 3
                cols.extend((lu[o] / 255.0, lu[o + 1] / 255.0, lu[o + 2] / 255.0, 1.0))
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
        geom.write_glb(glb, P, N, T, I, name, colors=cols)
        mesh, _ = assets.import_mesh_file(glb, asset_folder)
        if mesh is None:
            return None
        assets.enable_nanite(mesh, full_fallback=True)
        assets.complex_collision(mesh)
        ue.stamp(mesh, key)
    try:
        mesh.set_material(0, material)
    except Exception as e:
        ue.warn(f"{name}: set_material failed: {e}")
    ue.save(mesh)
    return mesh


# ----------------------------------------------------------------------------- primitives


def primitives(ctx):
    """Nanite unit box / cylinder / sphere (same sizes and pivots as /Engine/BasicShapes)."""
    out = {}
    for nm, fn in (("Box", geom.box_mesh), ("Cylinder", geom.cylinder_mesh), ("Sphere", geom.sphere_mesh)):
        m = None
        try:
            m = assets.generated_mesh(ctx.work, f"{ROOT}/Generated/Primitives", f"SM_Fpv{nm}", ctx.axis, fn,
                                      f"{PRIM_VERSION}_{nm}_{ctx.axis.src}{ctx.axis.sign}", None, nanite_full=True)
        except Exception:
            ue.log_exception(f"primitive {nm}")
        if m is None:
            m = ue.load({"Box": "/Engine/BasicShapes/Cube.Cube", "Cylinder": "/Engine/BasicShapes/Cylinder.Cylinder",
                         "Sphere": "/Engine/BasicShapes/Sphere.Sphere"}[nm])
            ue.warn(f"using engine {nm} (not Nanite) for real-city instancing")
        out[nm] = m
    return out


def kit_materials(ctx, name, cfg):
    mis = {}
    for key, spec in cfg.get("kit", {}).items():
        tile, tint, moss_amt, metal, dirt = spec[:5]
        rough = spec[5] if len(spec) > 5 else 1.0
        t = ctx.textures.get(texture_id(key))
        if t is None:
            ue.warn(f"{name}: kit texture {key} missing")
            continue
        safe = key.replace("@", "_")
        mis[key] = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{safe}", ctx.masters["triplanar"],
                                      {"Base_D": t["color"], "Base_N": t["normal"], "Base_ARM": t["masks"]},
                                      {"Tile": tile, "MossAmount": 0.0, "MetallicScale": metal, "DirtAmount": dirt,
                                       "RoughnessScale": rough},
                                      {"Tint": tint})
    for gid, (rgb, intensity) in cfg.get("glow", {}).items():
        mis[gid] = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{gid}", ctx.masters["gate"], {},
                                      {"Intensity": intensity, "PulseSpeed": 0.0}, {"Color": rgb})
    return mis


def _size_class(sx, sy, sz, rules):
    if max(sx, sy, sz) < rules.get("detail_max_dim", 3.0):
        return "detail"
    if sz < rules.get("small_max_h", 9.0) and sx * sy < rules.get("small_max_area", 260.0):
        return "small"
    return "big"


def _component_settings(actor, cls, rules, glow):
    try:
        comp = actor.get_editor_property("instances")
    except Exception:
        return
    if comp is None:
        return
    cull = {"detail": rules.get("detail_m", 900), "small": rules.get("small_m", 4500)}.get(cls, 0)
    if cull:
        start, end = int(cull * 70), int(cull * 100)
        if ue.try_call(comp, "set_cull_distances", start, end, quiet=True) is None:
            ue.try_set(comp, "instance_start_cull_distance", start, quiet=True)
            ue.try_set(comp, "instance_end_cull_distance", end, quiet=True)
    ue.try_set(comp, "evaluate_world_position_offset", False, quiet=True)
    if cls != "big":
        # small/detail instances stay out of Lumen's scene + distance fields (the big cost with 100k+ instances)
        ue.try_set(comp, "affect_distance_field_lighting", False, quiet=True)
        ue.try_set(comp, "affect_dynamic_indirect_lighting", False, quiet=True)
    if cls == "detail" or glow:
        comp.set_cast_shadow(False if cls == "detail" or glow else True)


def build_structures(ctx, name, cfg, layout):
    from .levels import _xf, scatter_actor
    from . import osmextras
    models = osmextras.available_models(ctx, layout)
    if models:
        nb, nc = osmextras.strip_replaced(layout, models)
        ue.log(f"{name}: {len(models)} real landmark models replace {nb} boxes / {nc} cylinders")
    prims = primitives(ctx)
    mis = kit_materials(ctx, name, cfg)
    names = layout.get("box_materials")
    rules = layout.get("box_cull", {})
    glow = cfg.get("glow", {})
    groups = {}
    drop = layout.get("_drop_boxes") or set()
    for bi, b in enumerate(layout.get("boxes", [])):
        if bi in drop:
            continue
        mat = names[b[7]] if names is not None and isinstance(b[7], int) else b[7]
        pitch = b[8] if len(b) > 8 else 0.0
        roll = b[9] if len(b) > 9 else 0.0
        cls = _size_class(b[3], b[4], b[5], rules)
        groups.setdefault((mat, cls), []).append(
            _xf((b[0] * 100, b[1] * 100, b[2] * 100), (pitch, b[6], roll), (b[3], b[4], b[5])))
    n_box = 0
    with unreal.ScopedSlowTask(len(groups) + 3, f"SentientFPV: {name} structures") as task:
        task.make_dialog(True)
        for (mat, cls), xfs in sorted(groups.items(), key=lambda kv: (kv[0][0], kv[0][1])):
            task.enter_progress_frame(1, f"{mat} / {cls}: {len(xfs)}")
            if mat not in mis:
                ue.warn(f"{name}: no material '{mat}' in maps_config kit/glow; using default")
            a = scatter_actor(prims["Box"], xfs, f"rc_{mat.replace('@', '_')}_{cls}", f"Structures/{cls}",
                              mis.get(mat), shadows=mat not in glow and cls != "detail")
            if a is not None:
                _component_settings(a, cls, rules, mat in glow)
            n_box += len(xfs)
        task.enter_progress_frame(1, "cylinders")
        cyl = {}
        drop_cyl = layout.get("_drop_cylinders") or set()
        for ci, c in enumerate(layout.get("cylinders", [])):
            if ci in drop_cyl:
                continue           # old bridge columns, replaced by the street layer's piers
            cx, cy, cz, r, h, pitch, yaw, mat = c
            cls = "detail" if r < 0.2 else _size_class(2 * r, 2 * r, h, rules)
            cyl.setdefault((mat, cls), []).append(_xf((cx * 100, cy * 100, cz * 100), (pitch, yaw, 0), (2 * r, 2 * r, h)))
        for (mat, cls), xfs in cyl.items():
            a = scatter_actor(prims["Cylinder"], xfs, f"rc_cyl_{mat.replace('@', '_')}_{cls}", f"Structures/{cls}",
                              mis.get(mat), shadows=mat not in glow and cls != "detail")
            if a is not None:
                _component_settings(a, cls, rules, mat in glow)
        task.enter_progress_frame(1, "spheres")
        sph = {}
        for s in layout.get("spheres", []):
            x, y, z, r, mat = s
            sph.setdefault(mat, []).append(_xf((x * 100, y * 100, z * 100), (0, 0, 0), (2 * r, 2 * r, 2 * r)))
        for mat, xfs in sph.items():
            scatter_actor(prims["Sphere"], xfs, f"rc_sph_{mat.replace('@', '_')}", "Structures/big", mis.get(mat))
        task.enter_progress_frame(1, "palms")
        build_palms(ctx, name, cfg, layout)
    if models:
        osmextras.build_models(ctx, name, models)
    ue.log(f"{name}: {n_box} boxes in {len(groups)} groups, {len(layout.get('cylinders', []))} cylinders, "
           f"{len(layout.get('spheres', []))} spheres, {len(layout.get('palms', []))} palms")


# ----------------------------------------------------------------------------- palms


def build_palms(ctx, name, cfg, layout):
    from .levels import _xf, scatter_actor
    palms = layout.get("palms", [])
    if not palms:
        return
    pc = cfg.get("palm", {})
    bark = ctx.textures.get(pc.get("bark", "palm_tree_bark"))
    leaf = ctx.textures.get(pc.get("leaf", "leafy_grass"))
    mi_bark = mi_leaf = None
    if bark:
        mi_bark = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_PalmBark", ctx.masters["triplanar"],
                                     {"Base_D": bark["color"], "Base_N": bark["normal"], "Base_ARM": bark["masks"]},
                                     {"Tile": 120.0, "MossAmount": 0.0, "MetallicScale": 0.0, "DirtAmount": 0.2},
                                     {"Tint": tuple(pc.get("bark_tint", (0.9, 0.82, 0.7)))})
    if leaf:
        mi_leaf = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_PalmLeaf", ctx.masters["triplanar"],
                                     {"Base_D": leaf["color"], "Base_N": leaf["normal"], "Base_ARM": leaf["masks"]},
                                     {"Tile": 90.0, "MossAmount": 0.0, "MetallicScale": 0.0, "DirtAmount": 0.0},
                                     {"Tint": tuple(pc.get("leaf_tint", (0.55, 0.75, 0.38)))})
    cull = pc.get("cull_m", 2500)
    for v in range(len(geom.PALMS)):
        rows = [p for p in palms if p[7] % len(geom.PALMS) == v]
        if not rows:
            continue
        xfs = [_xf((p[0] * 100, p[1] * 100, p[2] * 100), (p[4], p[3], p[5]), (p[6], p[6], p[6])) for p in rows]
        trunk = assets.generated_mesh(ctx.work, f"{ROOT}/Generated/Palms", f"SM_PalmTrunk_{v}", ctx.axis,
                                      lambda v=v: geom.palm_trunk(v), f"palm{PRIM_VERSION}t{v}_{ctx.axis.src}{ctx.axis.sign}",
                                      mi_bark)
        crown = assets.generated_mesh(ctx.work, f"{ROOT}/Generated/Palms", f"SM_PalmCrown_{v}", ctx.axis,
                                      lambda v=v: geom.palm_crown(v), f"palm{PRIM_VERSION}c{v}_{ctx.axis.src}{ctx.axis.sign}",
                                      mi_leaf)
        if crown is not None:
            assets.no_collision(crown)
        for mesh, label, mi, coll in ((trunk, "trunk", mi_bark, True), (crown, "crown", mi_leaf, False)):
            if mesh is None:
                continue
            a = scatter_actor(mesh, xfs, f"palm_{label}_{v}", "Scatter/palms", mi, collision=coll, cull_m=(cull * 0.7, cull))
            if a is not None:
                try:
                    comp = a.get_editor_property("instances")
                    ue.try_set(comp, "evaluate_world_position_offset", False, quiet=True)
                except Exception:
                    pass
