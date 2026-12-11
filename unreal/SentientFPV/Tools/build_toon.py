"""Build the anime / cartoon post-process material (/Game/Rendering/PP_FpvToon) inside the Unreal Editor.

    UnrealEditor.exe <project>.uproject -ExecutePythonScript="<this file>"

Optional: FPV_QUIT=1 closes the editor when done; FPV_TOON_FORCE=1 rebuilds even if the asset is current.
Safe to re-run. build_maps.py also calls this, so a normal map build creates the material too.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from fpvmaps import toon, ue  # noqa: E402


def main():
    import unreal
    try:
        ue.set_log_file(os.path.join(str(unreal.Paths.project_saved_dir()), "Logs", "FpvBuildToon.log"))
    except Exception:
        pass
    ok = False
    try:
        ok = toon.build(force=os.environ.get("FPV_TOON_FORCE", "") == "1")
    except Exception:
        ue.log_exception("toon material")
    print("SentientFPV build_toon: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvBuildToon.log)"))
    if os.environ.get("FPV_QUIT", "") == "1":
        unreal.SystemLibrary.quit_editor()


main()
