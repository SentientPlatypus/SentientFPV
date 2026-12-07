"""Downloads (Poly Haven, CC0) and imports: textures, glTF models, generated meshes."""
import copy
import hashlib
import json
import os
import re
import subprocess
import urllib.request

import unreal

from . import geom, materials, ue

ROOT = "/Game/Environment"


# ----------------------------------------------------------------------------- download

def download(url, dest, size=None):
    if os.path.isfile(dest) and (size is None or os.path.getsize(dest) == size):
        return True
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".part"
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "SentientFPV-build-maps"})
        with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
            while True:
                chunk = r.read(1 << 20)
                if not chunk:
                    break
                f.write(chunk)
    except Exception as e:
        ue.warn(f"urllib download failed ({e}); trying curl.exe for {url}")
        try:
            subprocess.run(["curl.exe", "-L", "-s", "-f", "-o", tmp, url], check=True, timeout=600)
        except Exception as e2:
            ue.error(f"download failed: {url}: {e2}")
            return False
    if size is not None and os.path.getsize(tmp) != size:
        ue.error(f"download size mismatch for {url}: {os.path.getsize(tmp)} != {size}")
        os.remove(tmp)
        return False
    os.replace(tmp, dest)
    return True


def _cache_file(cache, url):
    # .../Models/jpg/1k/<asset>/<file>  or  .../Textures/jpg/2k/<asset>/<file>
    parts = url.split("/")
    return os.path.join(cache, parts[-2], parts[-1])


def download_all(manifest, cache, model_ids, texture_ids):
    jobs = []
    for t in texture_ids:
        for e in manifest["textures"][t].values():
            jobs.append((e["url"], e["size"]))
    for m in model_ids:
        entry = manifest["models"][m]
        jobs.append((entry["gltf"]["url"], entry["gltf"]["size"]))
        for e in entry["bin"].values():
            jobs.append((e["url"], e["size"]))
        for mat in entry["materials"]:
            for e in mat["maps"].values():
                jobs.append((e["url"], e["size"]))
    seen = set()
    total = sum(s for u, s in jobs if not (u in seen or seen.add(u)))
    ue.log(f"downloads: {len(seen)} files, {total / 1e6:.0f} MB (cached files are skipped)")
    seen = set()
    ok = True
    with unreal.ScopedSlowTask(len(jobs), "SentientFPV: downloading Poly Haven assets (CC0)") as task:
        task.make_dialog(True)
        for url, size in jobs:
            task.enter_progress_frame(1, url.rsplit("/", 1)[-1])
            if url in seen:
                continue
            seen.add(url)
            ok &= download(url, _cache_file(cache, url), size)
    return ok


# ----------------------------------------------------------------------------- textures

TEX_KIND = {"diff": "color", "nor": "normal", "arm": "masks", "alpha": "masks"}


def configure_texture(tex, kind):
    if kind == "normal":
        ue.try_set(tex, "srgb", False)
        ue.try_set(tex, "compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        ue.try_set(tex, "flip_green_channel", False, quiet=True)
        ue.try_set(tex, "lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP, quiet=True)
    elif kind == "masks":
        ue.try_set(tex, "srgb", False)
        ue.try_set(tex, "compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
    else:
        ue.try_set(tex, "srgb", True)
        ue.try_set(tex, "compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)


def import_texture(path_on_disk, dest_folder, name, kind):
    full = f"{dest_folder}/{name}"
    tex = ue.load(full)
    if tex is None:
        ue.ensure_dir(dest_folder)
        ue.import_file(path_on_disk, dest_folder, name)
        tex = ue.load(full)
        if tex is None:
            # Interchange may ignore destination_name; pick up whatever landed for this file
            stem = os.path.splitext(os.path.basename(path_on_disk))[0]
            alt = ue.load(f"{dest_folder}/{stem}") or ue.load(f"{dest_folder}/T_{stem}")
            if alt is not None:
                try:
                    unreal.EditorAssetLibrary.rename_asset(alt.get_path_name().split(".")[0], full)
                    tex = ue.load(full)
                except Exception:
                    tex = alt
        if tex is None:
            ue.error(f"texture import failed: {path_on_disk}")
            return None
    if not ue.version_ok(tex, kind):
        configure_texture(tex, kind)
        ue.stamp(tex, kind)
        ue.save(tex)
    return tex


def import_texture_set(manifest, cache, set_id):
    out = {}
    folder = f"{ROOT}/Textures/{set_id}"
    for role, e in manifest["textures"][set_id].items():
        kind = TEX_KIND[role]
        t = import_texture(_cache_file(cache, e["url"]), folder, f"T_{set_id}_{role}", kind)
        out[{"diff": "color", "nor": "normal", "arm": "masks"}[role]] = t
    return out


def import_local_texture(png, name, kind):
    return import_texture(png, f"{ROOT}/Textures/Shared", name, kind)


# ----------------------------------------------------------------------------- static mesh settings

def enable_nanite(mesh, full_fallback=False):
    try:
        ns = mesh.get_editor_property("nanite_settings")
        ns.set_editor_property("enabled", True)
        if full_fallback:
            tgt = ue.enum("NaniteFallbackTarget", "PERCENT_TRIANGLES")
            if tgt is not None:
                ue.try_set(ns, "fallback_target", tgt, quiet=True)
            ue.try_set(ns, "fallback_percent_triangles", 1.0, quiet=True)
        sme = ue.subsystem("StaticMeshEditorSubsystem")
        if sme is not None and hasattr(sme, "set_nanite_settings"):
            sme.set_nanite_settings(mesh, ns, True)
        else:
            mesh.set_editor_property("nanite_settings", ns)
        return True
    except Exception as e:
        ue.warn(f"Nanite on {mesh.get_name()} failed: {e}")
        return False


def complex_collision(mesh):
    """Use the render triangles for collision (terrain, rocks, arches): exact, no invisible hulls."""
    sme = ue.subsystem("StaticMeshEditorSubsystem")
    if sme is not None:
        ue.try_call(sme, "remove_collisions", mesh, quiet=True)
    try:
        body = mesh.get_editor_property("body_setup")
        if body is None:
            raise RuntimeError("no body_setup")
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        return True
    except Exception as e:
        ue.warn(f"complex collision on {mesh.get_name()} failed ({e}); adding convex collision instead")
        if sme is not None:
            ue.try_call(sme, "set_convex_decomposition_collisions", mesh, 8, 16, 100000, quiet=True)
        return False


def no_collision(mesh):
    sme = ue.subsystem("StaticMeshEditorSubsystem")
    if sme is not None:
        ue.try_call(sme, "remove_collisions", mesh, quiet=True)


def mesh_bounds(mesh):
    try:
        b = mesh.get_bounding_box()
        return (b.min.x, b.min.y, b.min.z), (b.max.x, b.max.y, b.max.z)
    except Exception:
        try:
            bb = mesh.get_bounds()
            o, e = bb.origin, bb.box_extent
            return (o.x - e.x, o.y - e.y, o.z - e.z), (o.x + e.x, o.y + e.y, o.z + e.z)
        except Exception:
            return (0, 0, 0), (100, 100, 100)


def import_mesh_file(path_on_disk, folder):
    """Import a glTF/GLB into its own folder and return the StaticMesh that came out."""
    meshes = ue.find_assets(folder, unreal.StaticMesh)
    if meshes:
        return meshes[0], False
    ue.ensure_dir(folder)
    ue.import_file(path_on_disk, folder)
    meshes = ue.find_assets(folder, unreal.StaticMesh)
    if not meshes:
        ue.error(f"mesh import produced no StaticMesh: {path_on_disk} -> {folder}")
        return None, False
    if len(meshes) > 1:
        ue.warn(f"{path_on_disk}: {len(meshes)} meshes imported, using {meshes[0].get_name()}")
    return meshes[0], True


# ----------------------------------------------------------------------------- calibration

def calibrate_axes(work):
    """Import a known triangle to learn exactly how the glTF importer maps axes and units."""
    glb = os.path.join(work, "calibration.glb")
    pos, nrm, uv, idx = geom.calibration_triangle()
    geom.write_glb(glb, [c for p in pos for c in p], [c for n in nrm for c in n], [c for t in uv for c in t], idx, "Calib")
    mesh, _ = import_mesh_file(glb, f"{ROOT}/_Calibration")
    if mesh is None:
        ue.warn("calibration import failed; assuming Unreal = (x, z, y) * 100")
        return geom.AxisMap()
    mn, mx = mesh_bounds(mesh)
    axis = geom.AxisMap.from_calibration(list(zip(mn, mx)))
    if axis is None:
        ue.warn(f"calibration bounds {mn}..{mx} not understood; assuming Unreal = (x, z, y) * 100")
        return geom.AxisMap()
    ue.log(f"glTF import axis mapping: {axis}")
    return axis


# ----------------------------------------------------------------------------- Poly Haven models

def _safe(name):
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def _variant_gltf(src_gltf, variant, out_path):
    g = copy.deepcopy(src_gltf)
    node = {k: v for k, v in g["nodes"][variant["node"]].items() if k not in ("translation", "children")}
    node["mesh"] = 0
    g["meshes"] = [g["meshes"][variant["mesh"]]]
    g["nodes"] = [node]
    g["scenes"] = [{"nodes": [0]}]
    g["scene"] = 0
    for k in ("textures", "images", "samplers", "extensionsUsed", "extensionsRequired", "animations", "skins"):
        g.pop(k, None)
    mats = []
    for m in g.get("materials", []):
        mats.append({"name": m.get("name", "M"), "doubleSided": m.get("doubleSided", False),
                     "pbrMetallicRoughness": {"baseColorFactor": [0.6, 0.6, 0.6, 1.0], "metallicFactor": 0.0}})
    g["materials"] = mats
    with open(out_path, "w") as f:
        json.dump(g, f)


class ModelInfo:
    def __init__(self, asset_id, kind):
        self.id = asset_id
        self.kind = kind
        self.variants = []  # list of (mesh, bounds_min, bounds_max)


def import_model(manifest, cache, work, asset_id, white_mask):
    entry = manifest["models"][asset_id]
    kind = entry["kind"]
    base = f"{ROOT}/Models/{asset_id}"
    src_path = _cache_file(cache, entry["gltf"]["url"])
    with open(src_path) as f:
        src = json.load(f)
    # bin must sit next to the gltf files we write
    for rel, e in entry["bin"].items():
        want = os.path.join(work, "models", asset_id, rel)
        if not os.path.isfile(want) or os.path.getsize(want) != e["size"]:
            os.makedirs(os.path.dirname(want), exist_ok=True)
            with open(_cache_file(cache, e["url"]), "rb") as fi, open(want, "wb") as fo:
                fo.write(fi.read())

    # textures + material instances (one per glTF material)
    foliage = kind in ("foliage", "grass")
    mis = {}
    for mat in entry["materials"]:
        tex = {}
        for role, e in mat["maps"].items():
            tex[role] = import_texture(_cache_file(cache, e["url"]), f"{base}/Textures",
                                       f"T_{_safe(os.path.splitext(os.path.basename(e['url']))[0])}", TEX_KIND[role])
        if foliage:
            parent = MASTERS["foliage"]
            wind = {"foliage": (900.0, 8.0, 1.1), "grass": (70.0, 7.0, 1.9)}[kind]
            mi = materials.instance(f"{base}/MI_{_safe(mat['name'])}", parent,
                                    {"Base_D": tex.get("diff"), "Base_N": tex.get("nor"), "Base_ARM": tex.get("arm"),
                                     "Alpha": tex.get("alpha") or white_mask},
                                    {"WindHeight": wind[0], "WindAmount": wind[1], "WindSpeed": wind[2]})
        else:
            mi = materials.instance(f"{base}/MI_{_safe(mat['name'])}", MASTERS["prop"],
                                    {"Base_D": tex.get("diff"), "Base_N": tex.get("nor"), "Base_ARM": tex.get("arm")})
        mis[mat["name"]] = mi

    info = ModelInfo(asset_id, kind)
    for v in entry["variants"]:
        vname = _safe(v["name"])
        gpath = os.path.join(work, "models", asset_id, f"{asset_id}__{vname}.gltf")
        if not os.path.isfile(gpath):
            _variant_gltf(src, v, gpath)
        mesh, fresh = import_mesh_file(gpath, f"{base}/{vname}")
        if mesh is None:
            continue
        if fresh or not ue.version_ok(mesh, "m2"):
            # materials by slot name, falling back to primitive order
            prim_mats = []
            for p in src["meshes"][v["mesh"]]["primitives"]:
                mi_name = src["materials"][p["material"]]["name"] if "material" in p else None
                if mi_name not in prim_mats:
                    prim_mats.append(mi_name)
            try:
                slots = list(mesh.get_editor_property("static_materials"))
            except Exception:
                slots = []
            for i, slot in enumerate(slots):
                nm = str(slot.get_editor_property("material_slot_name"))
                imp = str(slot.get_editor_property("imported_material_slot_name")) if hasattr(slot, "imported_material_slot_name") else nm
                match = None
                for mname, mi in mis.items():
                    if _safe(mname) in (_safe(nm), _safe(imp)) or mname in (nm, imp):
                        match = mi
                        break
                if match is None and i < len(prim_mats) and prim_mats[i] in mis:
                    match = mis[prim_mats[i]]
                if match is None and mis:
                    match = list(mis.values())[min(i, len(mis) - 1)]
                if match is not None:
                    try:
                        mesh.set_material(i, match)
                    except Exception as e:
                        ue.warn(f"{asset_id}/{vname}: set_material({i}) failed: {e}")
            enable_nanite(mesh)
            if kind in ("rock", "prop"):
                complex_collision(mesh)
            else:
                no_collision(mesh)  # foliage collides through invisible trunk cylinders
            ue.stamp(mesh, "m2")
            ue.save(mesh)
        mn, mx = mesh_bounds(mesh)
        info.variants.append((mesh, mn, mx))
    ue.log(f"model {asset_id}: {len(info.variants)} variant(s)")
    return info


MASTERS = {}


def build_masters(white_color, white_mask, flat_normal):
    tex = {"color": white_color, "normal": flat_normal, "masks": white_mask}
    MASTERS["terrain"] = materials.build_terrain(f"{ROOT}/Materials/M_FpvTerrain", tex)
    MASTERS["triplanar"] = materials.build_triplanar(f"{ROOT}/Materials/M_FpvTriplanar", tex)
    MASTERS["prop"] = materials.build_prop(f"{ROOT}/Materials/M_FpvProp", tex)
    MASTERS["foliage"] = materials.build_foliage(f"{ROOT}/Materials/M_FpvFoliage", tex)
    MASTERS["gate"] = materials.build_gate(f"{ROOT}/Materials/M_FpvGate")
    return MASTERS


# ----------------------------------------------------------------------------- generated meshes

def file_digest(path):
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:12]


def generated_mesh(work, folder, name, axis, build_fn, stamp_key, material, nanite_full=True):
    """build_fn() -> (verts, norms, uvs, tris) in Unreal cm. Re-imported when stamp_key changes."""
    asset_folder = f"{folder}/{name}"
    meshes = ue.find_assets(asset_folder, unreal.StaticMesh)
    if meshes and ue.version_ok(meshes[0], stamp_key):
        mesh = meshes[0]
    else:
        for m in meshes:
            ue.delete(m.get_path_name().split(".")[0])
        glb = os.path.join(work, "generated", folder.strip("/").replace("/", "_"), f"{name}.glb")
        os.makedirs(os.path.dirname(glb), exist_ok=True)
        v, n, uv, t = build_fn()
        geom.emit_mesh(glb, axis, v, n, uv, t, name)
        mesh, _ = import_mesh_file(glb, asset_folder)
        if mesh is None:
            return None
        enable_nanite(mesh, full_fallback=nanite_full)
        complex_collision(mesh)
        ue.stamp(mesh, stamp_key)
    if material is not None:
        try:
            mesh.set_material(0, material)
        except Exception as e:
            ue.warn(f"{name}: set_material failed: {e}")
    ue.save(mesh)
    return mesh
