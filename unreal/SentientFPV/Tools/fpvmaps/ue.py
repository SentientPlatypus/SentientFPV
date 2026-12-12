"""Thin, defensive wrappers around the Unreal editor Python API.

Every call that has changed between engine versions goes through here with fallbacks, so the
rest of the pipeline stays readable and one API hiccup never aborts the whole build.
"""
import time
import traceback

import unreal

EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary

_LOG_FILE = None
WARNINGS = []


def set_log_file(path):
    global _LOG_FILE
    _LOG_FILE = path
    with open(path, "w", encoding="utf-8") as f:
        f.write(f"SentientFPV build_maps log {time.strftime('%Y-%m-%d %H:%M:%S')}\n")


def _write(level, msg):
    line = f"[FpvMaps] {msg}"
    if level == "warn":
        unreal.log_warning(line)
        WARNINGS.append(msg)
    elif level == "error":
        unreal.log_error(line)
        WARNINGS.append("ERROR: " + msg)
    else:
        unreal.log(line)
    if _LOG_FILE:
        try:
            with open(_LOG_FILE, "a", encoding="utf-8") as f:
                f.write(f"{time.strftime('%H:%M:%S')} {level.upper():5s} {msg}\n")
        except OSError:
            pass


def log(msg):
    _write("info", msg)


def warn(msg):
    _write("warn", msg)


def error(msg):
    _write("error", msg)


def log_exception(what):
    error(f"{what} failed:\n{traceback.format_exc()}")


def subsystem(cls_name):
    cls = getattr(unreal, cls_name, None)
    if cls is None:
        return None
    try:
        return unreal.get_editor_subsystem(cls)
    except Exception:
        return None


def try_set(obj, prop, value, quiet=False):
    try:
        obj.set_editor_property(prop, value)
        return True
    except Exception as e:
        if not quiet:
            warn(f"set {type(obj).__name__}.{prop} failed: {e}")
        return False


def try_call(obj, method, *args, quiet=False):
    fn = getattr(obj, method, None)
    if fn is None:
        if not quiet:
            warn(f"{type(obj).__name__}.{method} not available")
        return None
    try:
        return fn(*args)
    except Exception as e:
        if not quiet:
            warn(f"{type(obj).__name__}.{method}{args!r:.80} failed: {e}")
        return None


def enum(enum_name, *members):
    """First existing member of unreal.<enum_name> among `members` (names change across versions)."""
    e = getattr(unreal, enum_name, None)
    if e is None:
        return None
    for m in members:
        v = getattr(e, m, None)
        if v is not None:
            return v
    return None


# ----------------------------------------------------------------------------- assets

def ensure_dir(path):
    if not EAL.does_directory_exist(path):
        EAL.make_directory(path)


def exists(path):
    return EAL.does_asset_exist(path)


def load(path):
    if not EAL.does_asset_exist(path):
        return None
    return EAL.load_asset(path)


def save(asset_or_path):
    try:
        if isinstance(asset_or_path, str):
            return EAL.save_asset(asset_or_path, only_if_is_dirty=False)
        return EAL.save_loaded_asset(asset_or_path, only_if_is_dirty=False)
    except Exception as e:
        warn(f"save failed for {asset_or_path}: {e}")
        return False


def delete(path):
    if EAL.does_asset_exist(path):
        try:
            EAL.delete_asset(path)
        except Exception as e:
            warn(f"delete {path} failed: {e}")


def version_ok(asset, version):
    try:
        return EAL.get_metadata_tag(asset, "FpvBuildVersion") == str(version)
    except Exception:
        return False


def stamp(asset, version):
    try:
        EAL.set_metadata_tag(asset, "FpvBuildVersion", str(version))
    except Exception:
        pass


def asset_tools():
    return unreal.AssetToolsHelpers.get_asset_tools()


def find_assets(folder, cls):
    """All assets under `folder` that load as `cls` (e.g. unreal.StaticMesh)."""
    out = []
    if not EAL.does_directory_exist(folder):
        return out
    for p in EAL.list_assets(folder, recursive=True, include_folder=False):
        path = str(p).split(".")[0]
        try:
            a = EAL.load_asset(path)
        except Exception:
            a = None
        if a is not None and isinstance(a, cls):
            out.append(a)
    return out


def import_file(filename, dest_path, dest_name=None, replace=True):
    """Import one file (texture / glTF) with AssetImportTask (Interchange handles glTF and images in UE5)."""
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", filename.replace("\\", "/"))
    task.set_editor_property("destination_path", dest_path)
    if dest_name:
        task.set_editor_property("destination_name", dest_name)
    task.set_editor_property("replace_existing", replace)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", True)
    try_set(task, "async_", False, quiet=True)
    asset_tools().import_asset_tasks([task])
    paths = []
    try:
        paths = [str(p) for p in task.get_editor_property("imported_object_paths")]
    except Exception:
        pass
    return paths


# ----------------------------------------------------------------------------- levels

def level_new(path):
    les = subsystem("LevelEditorSubsystem")
    if les is not None:
        try:
            if les.new_level(path):
                return True
        except Exception as e:
            warn(f"LevelEditorSubsystem.new_level failed: {e}")
    try:
        if unreal.EditorLevelLibrary.new_level(path):
            return True
    except Exception as e:
        warn(f"EditorLevelLibrary.new_level failed: {e}")
    return False


def level_load(path):
    les = subsystem("LevelEditorSubsystem")
    if les is not None:
        try:
            if les.load_level(path):
                return True
        except Exception as e:
            warn(f"LevelEditorSubsystem.load_level failed: {e}")
    try:
        return bool(unreal.EditorLevelLibrary.load_level(path))
    except Exception as e:
        warn(f"EditorLevelLibrary.load_level failed: {e}")
    return False


def level_save():
    les = subsystem("LevelEditorSubsystem")
    if les is not None:
        try:
            if les.save_current_level():
                return True
        except Exception as e:
            warn(f"LevelEditorSubsystem.save_current_level failed: {e}")
    try:
        return bool(unreal.EditorLevelLibrary.save_current_level())
    except Exception as e:
        warn(f"EditorLevelLibrary.save_current_level failed: {e}")
    return False


def save_dirty():
    try:
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    except Exception as e:
        warn(f"save_dirty_packages failed: {e}")


def actor_subsystem():
    return subsystem("EditorActorSubsystem")


def all_actors():
    eas = actor_subsystem()
    if eas is not None:
        return list(eas.get_all_level_actors())
    return list(unreal.EditorLevelLibrary.get_all_level_actors())


def destroy(actor):
    eas = actor_subsystem()
    try:
        if eas is not None:
            return eas.destroy_actor(actor)
        return unreal.EditorLevelLibrary.destroy_actor(actor)
    except Exception as e:
        warn(f"destroy_actor failed: {e}")
        return False


def spawn(cls, loc=(0, 0, 0), rot=(0, 0, 0), label=None, folder=None):
    """rot = (pitch, yaw, roll) degrees."""
    v = unreal.Vector(float(loc[0]), float(loc[1]), float(loc[2]))
    r = unreal.Rotator(pitch=float(rot[0]), yaw=float(rot[1]), roll=float(rot[2]))
    eas = actor_subsystem()
    if eas is not None:
        a = eas.spawn_actor_from_class(cls, v, r)
    else:
        a = unreal.EditorLevelLibrary.spawn_actor_from_class(cls, v, r)
    if a is None:
        raise RuntimeError(f"spawn {cls} failed")
    # spawn_actor_from_class takes the rotation, but set it explicitly too (cheap, and immune to arg order).
    try:
        a.set_actor_rotation(r, False)
    except Exception:
        pass
    if label:
        try_call(a, "set_actor_label", label, quiet=True)
    if folder:
        try_call(a, "set_folder_path", unreal.Name(folder), quiet=True)
    return a


def add_tags(actor, *tags):
    try:
        cur = list(actor.get_editor_property("tags"))
        cur.extend(unreal.Name(t) for t in tags)
        actor.set_editor_property("tags", cur)
    except Exception as e:
        warn(f"tagging {actor} failed: {e}")


def component(actor, cls_name):
    cls = getattr(unreal, cls_name, None)
    if cls is None:
        return None
    try:
        return actor.get_component_by_class(cls)
    except Exception:
        return None


def vec(x, y, z):
    return unreal.Vector(float(x), float(y), float(z))


def color(r, g, b, a=1.0):
    return unreal.LinearColor(float(r), float(g), float(b), float(a))
