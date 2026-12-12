"""Build every asset the Anime render style needs, inside the Unreal Editor:

    /Game/Rendering/PP_FpvToon                 post-process: coloured ink outlines, hue-shifted cel bands, glow
    /Game/Rendering/Anime/M_FpvAnime{Surface,Ground,Foliage,Water,Sky}
                                               world materials swapped in at runtime (pastel facades, painted sky...)

    UnrealEditor-Cmd.exe <project>.uproject -ExecutePythonScript="<this file>"

FPV_QUIT=1 closes the editor when done; FPV_ANIME_FORCE=1 rebuilds even if the assets are current.
Maps do NOT need rebuilding: the game swaps materials on the existing maps at runtime.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from fpvmaps import anime, toon, ue  # noqa: E402


def main():
    import unreal
    try:
        ue.set_log_file(os.path.join(str(unreal.Paths.project_saved_dir()), "Logs", "FpvBuildAnime.log"))
    except Exception:
        pass
    force = os.environ.get("FPV_ANIME_FORCE", "") == "1" or os.environ.get("FPV_TOON_FORCE", "") == "1"
    ok = True
    for label, fn in (("post-process", lambda: toon.build(force=force)), ("world materials", lambda: anime.build(force=force))):
        try:
            ok &= bool(fn())
        except Exception:
            ue.log_exception("anime " + label)
            ok = False
    print("SentientFPV build_anime: " + ("OK" if ok else "FINISHED WITH ERRORS (see Saved/Logs/FpvBuildAnime.log)"))
    if os.environ.get("FPV_QUIT", "") == "1":
        unreal.SystemLibrary.quit_editor()


main()
