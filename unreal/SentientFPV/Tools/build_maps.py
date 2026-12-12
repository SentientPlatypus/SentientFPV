"""Build the SentientFPV maps (Alpine, Canyon, Bando, Coast, Autumn, Snow, City) inside the Unreal Editor.

    UnrealEditor.exe <project>.uproject -ExecutePythonScript="<this file>"

Optional: set FPV_MAPS=Coast,City (or pass names after the script path) to build a subset.
Optional: set FPV_QUIT=1 to close the editor when the script finishes.
Safe to re-run: downloads are cached, imported assets are reused, and only actors this script
generated are replaced in the levels.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from fpvmaps import pipeline  # noqa: E402


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    env = os.environ.get("FPV_MAPS", "")
    names = [n.strip() for n in (",".join(args) + "," + env).split(",") if n.strip()]
    ok = pipeline.run(names or None)
    try:
        from fpvmaps import anime, toon
        toon.build()   # anime render style: post-process + world materials (skipped when already current)
        anime.build()
    except Exception as e:  # never fail a map build over the optional render style
        print("SentientFPV build_maps: anime material not built: %s" % e)
    print("SentientFPV build_maps: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvBuildMaps.log)"))
    if os.environ.get("FPV_QUIT", "") == "1":
        import unreal
        unreal.SystemLibrary.quit_editor()


main()
