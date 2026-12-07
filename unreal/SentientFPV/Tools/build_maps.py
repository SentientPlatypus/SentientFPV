"""Build the SentientFPV maps (Alpine, Canyon, Bando) inside the Unreal Editor.

    UnrealEditor.exe <project>.uproject -ExecutePythonScript="<this file>"

Optional: set FPV_MAPS=Alpine,Bando (or pass names after the script path) to build a subset.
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
    print("SentientFPV build_maps: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvBuildMaps.log)"))


main()
