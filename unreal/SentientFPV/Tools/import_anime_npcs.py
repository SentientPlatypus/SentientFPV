"""Import the War Mode anime-style NPCs (Tools/npc_models/*.glb, made by Tools/make_anime_npcs.py) into Unreal.

    UnrealEditor-Cmd.exe <project>.uproject -ExecutePythonScript="<this file>"

Creates, per model <N>, in /Game/WarData/NPCs/<N>/:
    SK_Npc_<N>                       skeletal mesh (23-bone humanoid, 1 material, auto LODs)
    A_Npc_<N>_Idle / _Walk / _Run    in-place loops
    MI_Npc_<N>                       instance of M_FpvNpcAnime (atlas + per-model luminance refs)
and the shared master /Game/WarData/NPCs/M_FpvNpcAnime (masked, two-sided, region recolour by vertex-colour mask:
R hair, G top, B bottom, A skin; parameters HairTint / TopTint / BottomTint (rgb + strength in alpha), SkinTint, Burnt).
The game (AFpvWarDirector) loads these at runtime; if they are missing it falls back to the primitive people.

FPV_QUIT=1 closes the editor when done; FPV_NPC_FORCE=1 re-imports even when the assets exist.
Log: Saved/Logs/FpvImportNpcs.log
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import unreal  # noqa: E402

from fpvmaps import ue  # noqa: E402
from fpvmaps.materials import Graph  # noqa: E402

ROOT = "/Game/WarData/NPCs"
MASTER = f"{ROOT}/M_FpvNpcAnime"
MODELS = ["HairSample_Male", "Sakurada_Fumiriya", "HairSample_Female", "Victoria_Rubin", "Darkness_Shibu"]
MAT_VERSION = 2
MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary


def build_master(force):
    mat = ue.load(MASTER)
    if mat is not None and ue.version_ok(mat, MAT_VERSION) and not force:
        return mat
    ue.ensure_dir(ROOT)
    if mat is None:
        mat = ue.asset_tools().create_asset("M_FpvNpcAnime", ROOT, unreal.Material, unreal.MaterialFactoryNew())
    else:
        MEL.delete_all_material_expressions(mat)
    ue.try_set(mat, "blend_mode", unreal.BlendMode.BLEND_MASKED)
    ue.try_set(mat, "two_sided", True)
    ue.try_set(mat, "opacity_mask_clip_value", 0.4)
    ue.try_set(mat, "used_with_skeletal_mesh", True)
    g = Graph(mat)
    tex = g.node("MaterialExpressionTextureSampleParameter2D", parameter_name=unreal.Name("Atlas"), group=unreal.Name("Npc"))
    ue.try_set(tex, "sampler_type", ue.enum("MaterialSamplerType", "SAMPLERTYPE_COLOR"))
    base = g.mask((tex, "RGB"), r=True, g=True, b=True)
    vc = g.node("MaterialExpressionVertexColor")
    lum = g.bin("MaterialExpressionDotProduct", base, g.vec3(0.2126, 0.7152, 0.0722))

    def recolor(col, tint_name, ref_name, default_ref, mask_out):
        tint = g.vp(tint_name, (1, 1, 1), "Npc")
        ratio = g.div(lum, g.sp(ref_name, default_ref, "Npc"))
        pw = g.node("MaterialExpressionPower")
        g.link(ratio, pw, "Base")
        g.link(0.6, pw, "Exponent")
        cl = g.unary("MaterialExpressionClamp", pw, min_default=0.22, max_default=1.9)
        rc = g.mul(g.mask(tint, r=True, g=True, b=True), cl)
        alpha = g.mul((vc, mask_out), (tint, "A"))
        return g.lerp(col, rc, alpha)

    c = recolor(base, "HairTint", "HairRef", 0.3, "R")
    c = recolor(c, "TopTint", "TopRef", 0.3, "G")
    c = recolor(c, "BottomTint", "BottomRef", 0.25, "B")
    skin = g.lerp(1.0, g.mask(g.vp("SkinTint", (1, 1, 1), "Npc"), r=True, g=True, b=True), (vc, "A"))
    c = g.mul(c, skin)
    burnt = g.add(g.vec3(0.018, 0.016, 0.014), g.mul(lum, 0.05))
    c = g.lerp(c, burnt, g.sp("Burnt", 0.0, "Npc"))
    g.out(c, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.sp("Roughness", 0.85, "Npc"), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.sp("Specular", 0.2, "Npc"), unreal.MaterialProperty.MP_SPECULAR)
    g.out((tex, "A"), unreal.MaterialProperty.MP_OPACITY_MASK)
    try:
        MEL.layout_material_expressions(mat)
    except Exception:
        pass
    MEL.recompile_material(mat)
    ue.stamp(mat, MAT_VERSION)
    ue.save(mat)
    ue.log(f"master {MASTER}: {g.n} nodes, {g.failed} failed links")
    return mat


def assets_in(folder):
    out = []
    for p in EAL.list_assets(folder, recursive=True, include_folder=False):
        a = EAL.load_asset(p.split(".")[0])
        if a is not None:
            out.append(a)
    return out


def rename(asset, folder, new_name):
    cur = asset.get_path_name().split(".")[0]
    dst = f"{folder}/{new_name}"
    if cur == dst:
        return asset
    if EAL.does_asset_exist(dst):
        EAL.delete_asset(dst)
    if EAL.rename_asset(cur, dst):
        return ue.load(dst)
    ue.warn(f"rename {cur} -> {dst} failed")
    return asset


def setup_lods(sk):
    sub = ue.subsystem("SkeletalMeshEditorSubsystem")
    try:
        n0 = sk.get_lod_num() if hasattr(sk, "get_lod_num") else -1
    except Exception:
        n0 = -1
    ok = False
    for args in ((sk, 4, True, False), (sk, 4)):
        for fn in ((lambda *a: sub.regenerate_lod(*a)) if sub else None,
                   (lambda *a: unreal.SkeletalMeshEditorSubsystem.regenerate_lod(*a))):
            if fn is None:
                continue
            try:
                ok = bool(fn(*args))
                if ok:
                    break
            except Exception as e:
                ue.warn(f"regenerate_lod{args[1:]}: {e}")
        if ok:
            break
    try:
        infos = sk.get_editor_property("lod_info")
        screens = [1.0, 0.32, 0.14, 0.05]
        for i, info in enumerate(infos):
            ss = info.get_editor_property("screen_size")
            try:
                ss.set_editor_property("default", screens[min(i, 3)])
                info.set_editor_property("screen_size", ss)
            except Exception:
                info.set_editor_property("screen_size", unreal.PerPlatformFloat(screens[min(i, 3)]))
        sk.set_editor_property("lod_info", infos)
        n1 = len(infos)
    except Exception as e:
        ue.warn(f"lod screen sizes: {e}")
        n1 = -1
    ue.log(f"{sk.get_name()}: LODs {n0} -> {n1} (regenerate {'ok' if ok else 'FAILED'})")


def import_model(name, master, force):
    src_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "npc_models")
    glb = os.path.join(src_dir, f"{name}.glb")
    meta = json.load(open(os.path.join(src_dir, f"{name}.json")))
    folder = f"{ROOT}/{name}"
    sk_path = f"{folder}/SK_Npc_{name}"
    if EAL.does_asset_exist(sk_path) and EAL.does_asset_exist(f"{folder}/MI_Npc_{name}") and not force:
        ue.log(f"{name}: present, skipping (FPV_NPC_FORCE=1 to re-import)")
        return True
    if EAL.does_directory_exist(folder):
        EAL.delete_directory(folder)
    ue.ensure_dir(folder)
    ue.import_file(glb, folder)
    got = assets_in(folder)
    sks = [a for a in got if isinstance(a, unreal.SkeletalMesh)]
    anims = [a for a in got if isinstance(a, unreal.AnimSequence)]
    texs = [a for a in got if isinstance(a, unreal.Texture2D)]
    ue.log(f"{name}: imported {[a.get_name() + ':' + type(a).__name__ for a in got]}")
    if not sks:
        ue.error(f"{name}: no SkeletalMesh came out of {glb}")
        return False
    sk = rename(sks[0], folder, f"SK_Npc_{name}")
    for kind in ("Idle", "Walk", "Run"):
        hits = [a for a in anims if kind.lower() in a.get_name().lower()]
        if not hits:
            ue.error(f"{name}: no {kind} animation (have {[a.get_name() for a in anims]})")
            return False
        a = rename(hits[0], folder, f"A_Npc_{name}_{kind}")
        try:
            ue.try_set(a, "enable_root_motion", False, quiet=True)
            ue.save(a)
        except Exception:
            pass
    tex = None
    if texs:
        tex = max(texs, key=lambda t: t.blueprint_get_size_x() if hasattr(t, "blueprint_get_size_x") else 0)
        tex = rename(tex, folder, f"T_Npc_{name}")
        ue.try_set(tex, "lod_group", ue.enum("TextureGroup", "TEXTUREGROUP_CHARACTER"), quiet=True)
        ue.try_set(tex, "srgb", True, quiet=True)
        ue.save(tex)
    mi = ue.asset_tools().create_asset(f"MI_Npc_{name}", folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, master)
    if tex is not None:
        MEL.set_material_instance_texture_parameter_value(mi, "Atlas", tex)
    for k in ("HairRef", "TopRef", "BottomRef"):
        MEL.set_material_instance_scalar_parameter_value(mi, k, float(meta.get(k, 0.3)))
    MEL.update_material_instance(mi)
    ue.save(mi)
    mats = sk.get_editor_property("materials")
    for m in mats:
        m.set_editor_property("material_interface", mi)
    sk.set_editor_property("materials", mats)
    setup_lods(sk)
    b = sk.get_bounds()
    ext = b.box_extent
    ue.log(f"{name}: bounds origin {b.origin} extent {ext} (height {ext.z * 2:.0f} cm), "
           f"{len(sk.skeleton.get_editor_property('bone_tree')) if hasattr(sk.skeleton, 'bone_tree') else '?'} bones")
    ue.save(sk)
    # drop the importer's leftover materials (we use MI_Npc_*)
    for a in assets_in(folder):
        if isinstance(a, (unreal.MaterialInstanceConstant, unreal.Material)) and a.get_name() != f"MI_Npc_{name}":
            try:
                EAL.delete_asset(a.get_path_name().split(".")[0])
            except Exception:
                pass
    return True


def main():
    try:
        ue.set_log_file(os.path.join(str(unreal.Paths.project_saved_dir()), "Logs", "FpvImportNpcs.log"))
    except Exception:
        pass
    force = os.environ.get("FPV_NPC_FORCE", "") == "1"
    ok = True
    try:
        master = build_master(force)
        for n in MODELS:
            try:
                ok &= import_model(n, master, force)
            except Exception:
                ue.log_exception(f"npc {n}")
                ok = False
        ue.save_dirty()
    except Exception:
        ue.log_exception("npc import")
        ok = False
    print("SentientFPV import_anime_npcs: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvImportNpcs.log)"))
    if os.environ.get("FPV_QUIT", "") == "1":
        unreal.SystemLibrary.quit_editor()


main()
