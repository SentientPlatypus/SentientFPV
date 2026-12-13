War Mode target roster
======================

Content/WarData/TargetRoster_Anime.json  = the named fan-character War Mode targets (key, name, series, height, credit).
The characters' MODELS live in Content/WarData/Targets_Anime/<Key>/  (imported by Tools/import_anime_targets.py from
Tools/anime_targets/*.glb). Each is a third-party model that keeps its creator's own skeleton, skin weights, meshes and
materials; we only added Idle/Walk/Run loops on the model's native bones (Tools/make_anime_targets.py).
Nothing in the C++ code names the characters.

Remove them (e.g. before selling / shipping) - delete these three paths:

    unreal/SentientFPV/Content/WarData/TargetRoster_Anime.json
    unreal/SentientFPV/Content/WarData/Targets_Anime/
    unreal/SentientFPV/Tools/anime_targets/                (source GLBs; optional, only needed to re-import)

or just launch with   -FpvSafeTargets   to ignore them.

Either way War Mode falls back, with no errors, to the 12 original characters built into FpvWarDirector.cpp
(RONIN VEX, CAPTAIN TIDEMARROW, PROFESSOR HALLOWAY, NEON KITSUNE, IRONCLAD MK-IV, VOLT ARMS, SABLE MONARCH,
ORCHID SERPENT, GLACIER WARDEN, EMBER ORACLE, PHANTOM COURIER, STARFALL DUELIST).
The log says which roster is active: "FPV war: target roster: anime roster (N characters ...)" or "safe (...)".
An entry whose assets are missing is skipped (warning in the log); if none import, the safe roster is used.

Licences / sources per model: Tools/anime_targets/CREDITS.md. Most are CC-BY 4.0 (credit required if you ever ship);
Gojo, Sukuna and Genos are fan / game-rip files with NO declared licence, and the characters themselves are third-party IP:
personal / non-commercial use only. The civilian base bodies are CC0 (see NPCs/LICENSE.txt).
