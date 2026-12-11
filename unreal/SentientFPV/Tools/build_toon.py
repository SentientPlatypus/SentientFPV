"""Kept for old commands: builds everything the Anime render style needs (same as build_anime.py)."""
import os
import runpy

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), "build_anime.py"), run_name="__main__")
