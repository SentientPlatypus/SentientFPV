"""Import the War Mode named-target characters (Tools/anime_targets/*.glb, made by Tools/make_anime_targets.py) into Unreal.

    UnrealEditor-Cmd.exe <project>.uproject -ExecutePythonScript="<this file>"

Per character <Key> -> /Game/WarData/Targets_Anime/<Key>/ :
    SK_<Key>            skeletal mesh WITH THE CREATOR'S OWN SKELETON, skin weights and materials/textures (nothing re-rigged)
    A_<Key>_Idle|Walk|Run   in-place loops authored on that skeleton's native bones
The whole folder is removable: delete Content/WarData/Targets_Anime/ and Content/WarData/TargetRoster_Anime.json and the game
falls back to the 12 original characters.

FPV_QUIT=1 closes the editor when done; FPV_TARGET_FORCE=1 re-imports even when assets exist; FPV_TARGET_ONLY=Makima,Gojo limits it.
Log: Saved/Logs/FpvImportTargets.log
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import unreal  # noqa: E402

from fpvmaps import ue  # noqa: E402

ROOT = "/Game/WarData/Targets_Anime"
EAL = unreal.EditorAssetLibrary
HERE = os.path.dirname(os.path.abspath(__file__))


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


def import_model(m, force):
    key = m["key"]
    folder = f"{ROOT}/{key}"
    glb = os.path.join(HERE, "anime_targets", m["file"])
    sk_path = f"{folder}/SK_{key}"
    if EAL.does_asset_exist(sk_path) and EAL.does_asset_exist(f"{folder}/A_{key}_Run") and not force:
        ue.log(f"{key}: present, skipping (FPV_TARGET_FORCE=1 to re-import)")
        return True
    if EAL.does_directory_exist(folder):
        EAL.delete_directory(folder)
    ue.ensure_dir(folder)
    ue.import_file(glb, folder)
    got = assets_in(folder)
    sks = [a for a in got if isinstance(a, unreal.SkeletalMesh)]
    anims = [a for a in got if isinstance(a, unreal.AnimSequence)]
    ue.log(f"{key}: imported {[a.get_name() + ':' + type(a).__name__ for a in got]}")
    if not sks:
        ue.error(f"{key}: no SkeletalMesh came out of {glb}")
        return False
    sk = rename(max(sks, key=lambda s: len(s.get_editor_property('materials'))), folder, f"SK_{key}")
    for kind in ("Idle", "Walk", "Run"):
        hits = [a for a in anims if a.get_name().lower().endswith(kind.lower())] or [a for a in anims if kind.lower() in a.get_name().lower()]
        if not hits:
            ue.error(f"{key}: no {kind} animation (have {[a.get_name() for a in anims]})")
            return False
        a = rename(hits[0], folder, f"A_{key}_{kind}")
        try:
            ue.try_set(a, "enable_root_motion", False, quiet=True)
            ue.save(a)
        except Exception:
            pass
    b = sk.get_bounds()
    ue.log(f"{key}: bounds origin {b.origin} extent {b.box_extent} (height {b.box_extent.z * 2:.1f}), {len(sk.get_editor_property('materials'))} materials")
    ue.save(sk)
    return True


def main():
    try:
        ue.set_log_file(os.path.join(str(unreal.Paths.project_saved_dir()), "Logs", "FpvImportTargets.log"))
    except Exception:
        pass
    force = os.environ.get("FPV_TARGET_FORCE", "") == "1"
    only = [x for x in os.environ.get("FPV_TARGET_ONLY", "").split(",") if x]
    manifest = json.load(open(os.path.join(HERE, "anime_targets.json")))
    ok = True
    try:
        for m in manifest["models"]:
            if only and m["key"] not in only:
                continue
            try:
                ok &= import_model(m, force)
            except Exception:
                ue.log_exception(f"target {m['key']}")
                ok = False
        ue.save_dirty()
    except Exception:
        ue.log_exception("target import")
        ok = False
    print("SentientFPV import_anime_targets: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvImportTargets.log)"))
    if os.environ.get("FPV_QUIT", "") == "1":
        unreal.SystemLibrary.quit_editor()


main()
