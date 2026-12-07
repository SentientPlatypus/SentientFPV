"""Re-apply the laptop performance settings to the already-built maps (no download / rebuild).

    UnrealEditor.exe <project>.uproject -ExecutePythonScript="<this file>"

Optional: FPV_MAPS=Alpine,Bando to limit it. Log: Saved/Logs/FpvApplyPerf.log
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from fpvmaps import pipeline  # noqa: E402


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    env = os.environ.get("FPV_MAPS", "")
    names = [n.strip() for n in (",".join(args) + "," + env).split(",") if n.strip()]
    ok = pipeline.run_perf_only(names or None)
    print("SentientFPV apply_perf: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvApplyPerf.log)"))


main()
