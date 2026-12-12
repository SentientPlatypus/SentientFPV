"""Assemble one map level from its layout JSON: terrain, water, lighting, scatter, structures, gates."""
import json
import math
import os

import unreal

from . import assets, geom, materials, perf, ue
from .maps_config import GATE_COLORS

ROOT = assets.ROOT
GEN_TAG = "FpvGenerated"
CUBE = "/Engine/BasicShapes/Cube.Cube"
CYLINDER = "/Engine/BasicShapes/Cylinder.Cylinder"

TRUNK = {  # trunk collider radius as a fraction of the tree's footprint, and height fraction
    "pine_sapling_small": (0.05, 0.8), "fir_sapling": (0.05, 0.8), "quiver_tree_01": (0.16, 0.55),
    "quiver_tree_02": (0.22, 0.6), "dead_quiver_trunk": (0.35, 0.9),
}


class Ctx:
    def __init__(self, axis, data_dir, work, textures, models, masters, white_mask, water_normal):
        self.axis = axis
        self.data_dir = data_dir
        self.work = work
        self.textures = textures      # set id -> {"color","normal","masks"}
        self.models = models          # asset id -> assets.ModelInfo
        self.masters = masters
        self.white_mask = white_mask
        self.water_normal = water_normal


# ----------------------------------------------------------------------------- actor helpers

def _xf(loc, rot, scale):
    r = unreal.Rotator(pitch=float(rot[0]), yaw=float(rot[1]), roll=float(rot[2]))
    v = ue.vec(*loc)
    s = ue.vec(*scale)
    try:
        return unreal.Transform(location=v, rotation=r, scale=s)
    except Exception:
        return unreal.Transform(v, r.quaternion(), s)


def sm_actor(mesh, loc, rot=(0, 0, 0), scale=(1, 1, 1), label=None, folder=None, material=None,
             collision=True, shadows=True):
    a = ue.spawn(unreal.StaticMeshActor, loc, rot, label, folder)
    ue.add_tags(a, GEN_TAG)
    c = a.get_editor_property("static_mesh_component")
    if c.set_static_mesh(mesh) is False:
        ue.try_set(c, "static_mesh", mesh)
    a.set_actor_scale3d(ue.vec(*scale))
    if material is not None:
        c.set_material(0, material)
    if not collision:
        c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    if not shadows:
        c.set_cast_shadow(False)
    return a


_SCATTER_FALLBACK_WARNED = [False]


def scatter_actor(mesh, transforms, label, folder, material=None, collision=True, cull_m=(0, 0), shadows=True,
                  visible=True, wpo_disable_m=0, slot_materials=None):
    if not transforms:
        return None
    cls = getattr(unreal, "FpvScatterActor", None)
    if cls is None:
        if not _SCATTER_FALLBACK_WARNED[0]:
            ue.warn("FpvScatterActor class not found (C++ not rebuilt?). Falling back to individual actors, "
                    "capped at 250 per group, no grass. Rebuild the project and re-run for full density.")
            _SCATTER_FALLBACK_WARNED[0] = True
        if not visible or len(transforms) > 2000:
            return None
        for i, t in enumerate(transforms[:250]):
            a = sm_actor(mesh, (t.translation.x, t.translation.y, t.translation.z), (0, 0, 0), (1, 1, 1),
                         f"{label}_{i}", folder, material, collision, shadows)
            a.set_actor_transform(t, False, False)
        return None
    a = ue.spawn(cls, (0, 0, 0), (0, 0, 0), label, folder)
    ue.add_tags(a, GEN_TAG)
    comp = a.get_editor_property("instances")
    if comp.set_static_mesh(mesh) is False:
        ue.try_set(comp, "static_mesh", mesh)
    if material is not None:
        comp.set_material(0, material)
    for si, smat in enumerate(slot_materials or []):
        if smat is not None:
            comp.set_material(si, smat)
    if not collision:
        comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    if not shadows:
        comp.set_cast_shadow(False)
    if cull_m and cull_m[1] > 0:
        if ue.try_call(comp, "set_cull_distances", int(cull_m[0] * 100), int(cull_m[1] * 100), quiet=True) is None:
            ue.try_set(comp, "instance_start_cull_distance", int(cull_m[0] * 100), quiet=True)
            ue.try_set(comp, "instance_end_cull_distance", int(cull_m[1] * 100), quiet=True)
    if wpo_disable_m:
        ue.try_set(comp, "world_position_offset_disable_distance", int(wpo_disable_m * 100), quiet=True)
    if not visible:
        comp.set_visibility(False, False)
        ue.try_set(comp, "hidden_in_game", True, quiet=True)
        ue.try_set(comp, "affect_distance_field_lighting", False, quiet=True)
        ue.try_set(comp, "affect_dynamic_indirect_lighting", False, quiet=True)
        comp.set_cast_shadow(False)
    for i in range(0, len(transforms), 4000):
        comp.add_instances(transforms[i:i + 4000], False)
    return a


# ----------------------------------------------------------------------------- level lifecycle

def open_clean_level(path):
    ue.save_dirty()
    if ue.exists(path):
        if not ue.level_load(path):
            raise RuntimeError(f"could not load {path}")
        removed = 0
        for a in ue.all_actors():
            try:
                if a.actor_has_tag(GEN_TAG):
                    ue.destroy(a)
                    removed += 1
            except Exception:
                pass
        ue.log(f"{path}: removed {removed} previously generated actors (your own actors are kept)")
    else:
        if not ue.level_new(path):
            raise RuntimeError(f"could not create {path}")
        ue.log(f"{path}: created")


# ----------------------------------------------------------------------------- lighting

def build_lighting(cfg):
    folder = "Lighting"
    sun = cfg["sun"]
    a = ue.spawn(unreal.DirectionalLight, (0, 0, 50000), (sun["pitch"], sun["yaw"], 0), "Sun", folder)
    ue.add_tags(a, GEN_TAG)
    c = ue.component(a, "DirectionalLightComponent")
    if c is not None:
        ue.try_call(c, "set_mobility", unreal.ComponentMobility.MOVABLE, quiet=True)
        ue.try_call(c, "set_intensity", float(sun["lux"]))
        ue.try_set(c, "use_temperature", True, quiet=True)
        ue.try_set(c, "temperature", float(sun["temperature"]), quiet=True)
        ue.try_set(c, "atmosphere_sun_light", True, quiet=True)
        ue.try_set(c, "cast_shadows", True, quiet=True)
        ue.try_set(c, "cast_cloud_shadows", True, quiet=True)
        ue.try_set(c, "cast_shadows_on_clouds", True, quiet=True)
        ue.try_set(c, "light_source_angle", float(sun["source_angle"]), quiet=True)
        ue.try_set(c, "volumetric_scattering_intensity", float(sun["volumetric"]), quiet=True)
        ue.try_set(c, "cast_volumetric_shadow", True, quiet=True)

    sky = ue.spawn(unreal.SkyAtmosphere, (0, 0, 0), (0, 0, 0), "SkyAtmosphere", folder)
    ue.add_tags(sky, GEN_TAG)
    sc = ue.component(sky, "SkyAtmosphereComponent")
    if sc is not None:
        ue.try_set(sc, "mie_scattering_scale", float(cfg["sky"]["mie_scale"]), quiet=True)
        ue.try_set(sc, "mie_anisotropy", float(cfg["sky"]["mie_anisotropy"]), quiet=True)

    sl = ue.spawn(unreal.SkyLight, (0, 0, 1000), (0, 0, 0), "SkyLight", folder)
    ue.add_tags(sl, GEN_TAG)
    slc = ue.component(sl, "SkyLightComponent")
    if slc is not None:
        ue.try_call(slc, "set_mobility", unreal.ComponentMobility.MOVABLE, quiet=True)
        ue.try_set(slc, "real_time_capture", True, quiet=True)
        ue.try_call(slc, "set_intensity", float(cfg["sky"]["skylight"]), quiet=True)

    cl = ue.spawn(unreal.VolumetricCloud, (0, 0, 0), (0, 0, 0), "VolumetricCloud", folder)
    ue.add_tags(cl, GEN_TAG)
    cc = ue.component(cl, "VolumetricCloudComponent")
    if cc is not None:
        mat = ue.load("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")
        if mat is not None:
            ue.try_set(cc, "material", mat, quiet=True)
        ue.try_set(cc, "layer_bottom_altitude", float(cfg["clouds"]["bottom_km"]), quiet=True)
        ue.try_set(cc, "layer_height", float(cfg["clouds"]["height_km"]), quiet=True)

    fog = cfg["fog"]
    f = ue.spawn(unreal.ExponentialHeightFog, (0, 0, fog["z_m"] * 100), (0, 0, 0), "HeightFog", folder)
    ue.add_tags(f, GEN_TAG)
    fc = ue.component(f, "ExponentialHeightFogComponent")
    if fc is not None:
        ue.try_set(fc, "fog_density", float(fog["density"]), quiet=True)
        ue.try_set(fc, "fog_height_falloff", float(fog["falloff"]), quiet=True)
        ue.try_set(fc, "start_distance", float(fog["start_m"] * 100), quiet=True)
        ue.try_set(fc, "volumetric_fog", bool(fog["volumetric"]), quiet=True)
        ue.try_set(fc, "volumetric_fog_scattering_distribution", float(fog["scattering"]), quiet=True)
        ue.try_set(fc, "volumetric_fog_extinction_scale", float(fog["extinction"]), quiet=True)
        alb = fog["albedo"]
        ue.try_set(fc, "volumetric_fog_albedo", unreal.Color(r=alb[0], g=alb[1], b=alb[2], a=255), quiet=True)

    post = cfg["post"]
    p = ue.spawn(unreal.PostProcessVolume, (0, 0, 0), (0, 0, 0), "PostProcess", folder)
    ue.add_tags(p, GEN_TAG)
    ue.try_set(p, "unbound", True)
    try:
        s = p.get_editor_property("settings")

        def put(name, value):
            ue.try_set(s, "override_" + name, True, quiet=True)
            ue.try_set(s, name, value, quiet=True)

        put("auto_exposure_bias", float(post["exposure_bias"]))
        put("bloom_intensity", float(post["bloom"]))
        sat, con = float(post["saturation"]), float(post["contrast"])
        put("color_saturation", unreal.Vector4(sat, sat, sat, 1.0))
        put("color_contrast", unreal.Vector4(con, con, con, 1.0))
        put("white_temp", float(post["white_temp"]))
        put("vignette_intensity", float(post["vignette"]))
        put("scene_color_tint", ue.color(*post["tint"]))
        put("motion_blur_amount", float(post["motion_blur"]))
        put("film_grain_intensity", 0.0)
        p.set_editor_property("settings", s)
    except Exception as e:
        ue.warn(f"post process settings failed: {e}")


# ----------------------------------------------------------------------------- terrain

def build_terrain(ctx, name, cfg, layout):
    tcfg = cfg["terrain"]
    tx = {}
    for layer in "ABCD":
        t = ctx.textures[tcfg[layer]]
        tx[f"{layer}_D"], tx[f"{layer}_N"], tx[f"{layer}_ARM"] = t["color"], t["normal"], t["masks"]
    mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Terrain", ctx.masters["terrain"], tx,
                            tcfg.get("scalars"), tcfg.get("vectors"))
    r16 = os.path.join(ctx.data_dir, layout["heightmap"])
    hf = geom.Heightfield(r16, layout["grid"], layout["spacing_m"], layout["z_min_m"], layout["z_max_m"])
    tiles = cfg["tiles"]
    quads = (layout["grid"] - 1) // tiles
    key = f"t{assets.file_digest(r16)}_{tiles}_{ctx.axis.src}{ctx.axis.sign}"
    meshes = []
    with unreal.ScopedSlowTask(tiles * tiles, f"SentientFPV: {name} terrain") as task:
        task.make_dialog(True)
        for ty in range(tiles):
            for txi in range(tiles):
                task.enter_progress_frame(1, f"tile {txi},{ty}")
                m = assets.generated_mesh(ctx.work, f"{ROOT}/Terrain/{name}", f"T_{txi}_{ty}", ctx.axis,
                                          lambda txi=txi, ty=ty: hf.tile(txi, ty, quads), key, mi)
                if m is not None:
                    meshes.append((txi, ty, m))
    ue.log(f"{name}: {len(meshes)}/{tiles * tiles} terrain tiles ready")
    return meshes, mi


def build_water(ctx, name, cfg, layout):
    wz = layout.get("water_z_m")
    if wz is None or not cfg.get("water"):
        return
    mat = materials.build_water(f"{ROOT}/Materials/M_FpvWater", ctx.water_normal)
    mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Water", mat, {"WaterN": ctx.water_normal}, {},
                            {"WaterColor": cfg["water"]["color"]})
    size = layout.get("water_size_m") or layout["size_m"]
    cube = ue.load(CUBE)
    # a 1 m thick slab (not a one-sided plane) so the quad's sweep can never tunnel through the surface
    sm_actor(cube, (0, 0, wz * 100 - 50), (0, 0, 0), (size, size, 1.0), "Water", "Terrain", mi, True, False)
    # river sections above the main water level: [x, y, surface z, length, width, yaw]
    slabs = [_xf((x * 100, y * 100, z * 100 - 50), (0, yaw, 0), (ln, w, 1.0))
             for x, y, z, ln, w, yaw in layout.get("water_slabs", [])]
    if slabs:
        scatter_actor(cube, slabs, "WaterSlabs", "Terrain", mi, collision=True, shadows=False)
    # waterfalls: [x, y, center z, sx, sy, sz, yaw], no collision so you can fly through them
    for i, (x, y, z, sx, sy, sz, yaw) in enumerate(layout.get("water_curtains", [])):
        sm_actor(cube, (x * 100, y * 100, z * 100), (0, yaw, 0), (sx, sy, sz), f"Waterfall_{i}", "Terrain", mi,
                 False, False)


# ----------------------------------------------------------------------------- scatter

def _item_transforms(info, items, vi):
    mesh, mn, mx = info.variants[vi]
    cx, cy, bz = (mn[0] + mx[0]) / 2, (mn[1] + mx[1]) / 2, mn[2]
    out = []
    n_var = len(info.variants)
    for it in items:
        if it[7] % n_var != vi:
            continue
        x, y, z, yaw, pitch, roll, s = it[:7]
        m = geom.rot_matrix(pitch, yaw, roll)
        off = geom.rotate(m, (cx * s, cy * s, bz * s))
        out.append(_xf((x * 100 - off[0], y * 100 - off[1], z * 100 - off[2]), (pitch, yaw, roll), (s, s, s)))
    return out


def _trunks(info, items):
    frac_r, frac_h = TRUNK.get(info.id, (0.06, 0.7))
    out = []
    n_var = len(info.variants)
    for it in items:
        mesh, mn, mx = info.variants[it[7] % n_var]
        s = it[6]
        foot = min(mx[0] - mn[0], mx[1] - mn[1]) * s
        h = (mx[2] - mn[2]) * s * frac_h
        r = max(10.0, foot * frac_r)
        out.append(_xf((it[0] * 100, it[1] * 100, it[2] * 100 + h / 2), (0, 0, 0), (2 * r / 100, 2 * r / 100, h / 100)))
    return out


def _tinted_materials(ctx, name, mesh, tint):
    """Per-map children of a foliage mesh's leaf materials (the slots with a cutout map), recoloured with
    the foliage master's Tint/TintB (e.g. autumn leaves). Only "leaf" slots when the mesh names any (some bark
    slots carry an alpha map too). Bark and the shared parent materials are untouched."""
    out = []
    white = ctx.white_mask.get_path_name() if ctx.white_mask is not None else ""
    bases = [slot.get_editor_property("material_interface") for slot in mesh.get_editor_property("static_materials")]
    leafy = [b is not None and "leaf" in b.get_name().lower() for b in bases]
    for i, base in enumerate(bases):
        mi = None
        if base is not None and (leafy[i] or not any(leafy)):
            alpha = None
            try:
                alpha = unreal.MaterialEditingLibrary.get_material_instance_texture_parameter_value(base, unreal.Name("Alpha"))
            except Exception:
                pass
            if alpha is not None and alpha.get_path_name() != white:
                mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{base.get_name()}_Tint", base, {}, {},
                                        {"Tint": tint[0], "TintB": tint[1]})
        out.append(mi)
    return out


def build_scatter(ctx, name, layout):
    cyl = ue.load(CYLINDER)
    total = 0
    for gname, g in layout["scatter"].items():
        info = ctx.models.get(g["asset"])
        if info is None or not info.variants:
            ue.warn(f"{name}: skipping scatter '{gname}' ({g['asset']} not imported)")
            continue
        kind = g["kind"]
        cull = g.get("cull_m", [0, 0])
        for vi in range(len(info.variants)):
            xfs = _item_transforms(info, g["items"], vi)
            if not xfs:
                continue
            slot_mats = None
            if g.get("tint"):
                try:
                    slot_mats = _tinted_materials(ctx, name, info.variants[vi][0], g["tint"])
                except Exception:
                    ue.log_exception(f"{name}: tint for {gname}")
            scatter_actor(info.variants[vi][0], xfs, f"{gname}_{vi}", f"Scatter/{gname}",
                          collision=kind in ("rock", "prop"), cull_m=cull,
                          shadows=kind != "grass", wpo_disable_m={"grass": 25, "tree": 60}.get(kind, 0),
                          slot_materials=slot_mats)
            total += len(xfs)
        if kind == "tree":
            scatter_actor(cyl, _trunks(info, g["items"]), f"{gname}_trunks", f"Scatter/{gname}",
                          collision=True, visible=False)
    ue.log(f"{name}: {total} scattered instances")


# ----------------------------------------------------------------------------- structures

def _kit_materials(ctx, name, cfg):
    mis = {}
    moss = ctx.textures.get(cfg.get("moss_texture", ""), None)
    for set_id, spec in cfg.get("kit", {}).items():
        tile, tint, moss_amt, metal, dirt = spec[:5]
        t = ctx.textures[set_id]
        tex = {"Base_D": t["color"], "Base_N": t["normal"], "Base_ARM": t["masks"]}
        if moss:
            tex.update({"Moss_D": moss["color"], "Moss_N": moss["normal"], "Moss_ARM": moss["masks"]})
        mis[set_id] = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{set_id}", ctx.masters["triplanar"], tex,
                                         {"Tile": tile, "MossAmount": moss_amt if moss else 0.0,
                                          "MetallicScale": metal, "DirtAmount": dirt},
                                         {"Tint": tint})
    # emissive kit materials (window lights, neon, aviation lights): name -> (rgb, intensity)
    for gid, (rgb, intensity) in cfg.get("glow", {}).items():
        mis[gid] = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{gid}", ctx.masters["gate"], {},
                                      {"Intensity": intensity, "PulseSpeed": 0.0}, {"Color": rgb})
    return mis


def _tube_boxes(t):
    cx, cy, zb, R, H, yaw, mat = t
    seg = 20
    w = 2 * math.pi * R / seg * 1.12
    out = []
    for i in range(seg):
        ang = 360.0 * i / seg + yaw
        z0 = 6.5 if 0 <= (360.0 * i / seg) < 54 else 0.0  # opening at the bottom to fly out of
        a = math.radians(ang)
        out.append([cx + R * math.cos(a), cy + R * math.sin(a), zb + (z0 + H) / 2, 0.45, w, H - z0, ang, mat])
    return out


def build_structures(ctx, name, cfg, layout):
    boxes = list(layout.get("boxes", []))
    for t in layout.get("tubes", []):
        boxes.extend(_tube_boxes(t))
    if not boxes and not layout.get("cylinders"):
        return
    mis = _kit_materials(ctx, name, cfg)
    cube = ue.load(CUBE)
    cyl = ue.load(CYLINDER)
    by_mat = {}
    for b in boxes:
        pitch = b[8] if len(b) > 8 else 0.0  # optional 9th field: pitch (ramps)
        by_mat.setdefault(b[7], []).append(_xf((b[0] * 100, b[1] * 100, b[2] * 100), (pitch, b[6], 0), (b[3], b[4], b[5])))
    glow = cfg.get("glow", {})
    for mat, xfs in by_mat.items():
        scatter_actor(cube, xfs, f"blocks_{mat}", "Structures", mis.get(mat), shadows=mat not in glow)
    by_mat = {}
    for c in layout.get("cylinders", []):
        cx, cy, cz, r, h, pitch, yaw, mat = c
        by_mat.setdefault(mat, []).append(_xf((cx * 100, cy * 100, cz * 100), (pitch, yaw, 0), (2 * r, 2 * r, h)))
    for mat, xfs in by_mat.items():
        scatter_actor(cyl, xfs, f"cylinders_{mat}", "Structures", mis.get(mat), shadows=mat not in glow)
    ue.log(f"{name}: {len(boxes)} blocks, {len(layout.get('cylinders', []))} cylinders")


def build_arches(ctx, name, cfg, layout):
    if not layout.get("arches"):
        return
    for i, a in enumerate(layout["arches"]):
        x, y, z, span, height, thick, yaw, tex_id = a
        t = ctx.textures[tex_id]
        mi = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Arch", ctx.masters["triplanar"],
                                {"Base_D": t["color"], "Base_N": t["normal"], "Base_ARM": t["masks"],
                                 "Moss_D": t["color"], "Moss_N": t["normal"], "Moss_ARM": t["masks"]},
                                {"Tile": 900.0, "MossAmount": 0.0, "MetallicScale": 0.0},
                                {"Tint": cfg.get("arch_tint", (1, 1, 1))})
        key = f"a{span}_{height}_{thick}_{i}_{ctx.axis.src}{ctx.axis.sign}"
        mesh = assets.generated_mesh(ctx.work, f"{ROOT}/Generated/{name}", f"Arch_{i}", ctx.axis,
                                     lambda span=span, height=height, thick=thick, i=i:
                                     geom.arch(span * 100, height * 100, thick * 100, seed=1.7 + i), key, mi)
        if mesh is not None:
            sm_actor(mesh, (x * 100, y * 100, z * 100), (0, yaw, 0), (1, 1, 1), f"Arch_{i}", "Structures", mi)


def build_gates(ctx, name, layout):
    cube = ue.load(CUBE)
    frame_t = ctx.textures.get("rusty_metal_02")
    frame_mi = None
    if frame_t:
        frame_mi = materials.instance(f"{ROOT}/Materials/MI_GateFrame", ctx.masters["triplanar"],
                                      {"Base_D": frame_t["color"], "Base_N": frame_t["normal"], "Base_ARM": frame_t["masks"],
                                       "Moss_D": frame_t["color"], "Moss_N": frame_t["normal"], "Moss_ARM": frame_t["masks"]},
                                      {"Tile": 120.0, "MossAmount": 0.0, "MetallicScale": 1.0},
                                      {"Tint": (0.25, 0.25, 0.27)})
    glow = [materials.instance(f"{ROOT}/Materials/MI_GateGlow_{i}", ctx.masters["gate"], {}, {"Intensity": 40.0},
                               {"Color": c}) for i, c in enumerate(GATE_COLORS)]
    for gi, g in enumerate(layout.get("gates", [])):
        x, y, z, yaw, pitch, w, h, ci = g
        m = geom.rot_matrix(pitch, yaw, 0)
        t = 0.18
        bars = [((0, -(w / 2 + t / 2), 0), (t, t, h + 2 * t)), ((0, w / 2 + t / 2, 0), (t, t, h + 2 * t)),
                ((0, 0, h / 2 + t / 2), (t, w + 2 * t, t)), ((0, 0, -(h / 2 + t / 2)), (t, w + 2 * t, t))]
        strips = [((0, -w / 2 + 0.02, 0), (t * 0.6, 0.04, h)), ((0, w / 2 - 0.02, 0), (t * 0.6, 0.04, h)),
                  ((0, 0, h / 2 - 0.02), (t * 0.6, w, 0.04)), ((0, 0, -h / 2 + 0.02), (t * 0.6, w, 0.04))]
        for bi, (off, size) in enumerate(bars + strips):
            o = geom.rotate(m, (off[0] * 100, off[1] * 100, off[2] * 100))
            is_strip = bi >= 4
            sm_actor(cube, (x * 100 + o[0], y * 100 + o[1], z * 100 + o[2]), (pitch, yaw, 0), size,
                     f"Gate_{gi:02d}_{bi}", f"Gates/Gate_{gi:02d}",
                     glow[ci % len(glow)] if is_strip else frame_mi, collision=not is_strip, shadows=not is_strip)
    ue.log(f"{name}: {len(layout.get('gates', []))} gates")


def build_spawn(layout):
    sx, sy, sz, yaw = layout["spawn"]
    ps = ue.spawn(unreal.PlayerStart, (sx * 100, sy * 100, sz * 100 + 150), (0, yaw, 0), "PlayerStart", "Gameplay")
    ue.add_tags(ps, GEN_TAG, "FpvAuthoredMap")
    hf = ue.spawn(unreal.TargetPoint, (sx * 100, sy * 100, layout["hard_floor_z_m"] * 100), (0, 0, 0),
                  "HardFloor", "Gameplay")
    ue.add_tags(hf, GEN_TAG, "FpvHardFloor")


# ----------------------------------------------------------------------------- one map

def _backdrops(ctx, name, cfg, layout):
    if layout.get("backdrops"):
        from . import osmextras   # distant mountains for the OSM city maps (Tokyo, Seattle)
        osmextras.build_backdrops(ctx, name, cfg, layout)


def build_map(ctx, name, cfg):
    with open(os.path.join(ctx.data_dir, cfg["data"])) as f:
        layout = json.load(f)
    path = f"/Game/Maps/{name}"
    ue.log(f"===== {name}: {layout['size_m']:.0f} m, z {layout['z_min_m']}..{layout['z_max_m']} m =====")
    realcity = None
    if layout.get("realcity"):
        from . import realcity   # real-city maps: vertex-coloured terrain, Nanite box instancing, palms
    if realcity is not None:
        tiles, _ = realcity.build_terrain(ctx, name, cfg, layout)
    else:
        tiles, _ = build_terrain(ctx, name, cfg, layout)   # assets first (no level needed)
    street = None
    if realcity is not None:
        from . import streets
        street = streets.load(ctx, cfg)
        if street is not None:
            layout["_drop_boxes"] = set(street.get("drop_boxes", []))   # old lamps / deck boxes, replaced by the layer
            layout["_drop_cylinders"] = set(street.get("drop_cylinders", []))
    open_clean_level(path)
    for txi, ty, mesh in tiles:
        sm_actor(mesh, (0, 0, 0), (0, 0, 0), (1, 1, 1), f"Terrain_{txi}_{ty}", "Terrain")
    steps = [("water", lambda: build_water(ctx, name, cfg, layout)),
             ("lighting", lambda: build_lighting(cfg)),
             ("scatter", lambda: build_scatter(ctx, name, layout)),
             ("structures", lambda: (realcity.build_structures if realcity else build_structures)(ctx, name, cfg, layout)),
             ("arches", lambda: build_arches(ctx, name, cfg, layout)),
             ("backdrops", lambda: _backdrops(ctx, name, cfg, layout)),
             ("streets", lambda: street is not None and streets.build(ctx, name, cfg, layout, street)),
             ("gates", lambda: build_gates(ctx, name, layout)),
             ("spawn", lambda: build_spawn(layout))]
    for step, fn in steps:
        try:
            fn()
        except Exception:
            ue.log_exception(f"{name}/{step}")
    try:
        ue.log(f"{name}: perf pass on {perf.apply_level(layout)} scatter components")
    except Exception:
        ue.log_exception(f"{name}/perf")
    if not ue.level_save():
        raise RuntimeError(f"saving {path} failed")
    ue.log(f"{name}: saved {path}")
    return True


def ensure_freefly():
    path = "/Game/Maps/FreeFly"
    if ue.exists(path):
        return
    ue.save_dirty()
    if ue.level_new(path) and ue.level_save():
        ue.log("created empty /Game/Maps/FreeFly (the game mode fills it with the procedural map)")
