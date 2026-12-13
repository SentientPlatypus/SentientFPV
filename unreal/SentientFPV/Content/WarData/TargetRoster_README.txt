War Mode target roster
======================

Content/WarData/TargetRoster_Anime.json  = 16 fan-character War Mode targets (names + likeness data: colours, props, scale).
It is the ONLY place those characters exist. Nothing in the C++ code names them.

Remove them (e.g. before selling / shipping):

    rm unreal/SentientFPV/Content/WarData/TargetRoster_Anime.json        (Windows: del Content\WarData\TargetRoster_Anime.json)

or just launch with   -FpvSafeTargets   to ignore the file.

Either way War Mode falls back, with no errors, to the 12 original characters built into FpvWarDirector.cpp
(RONIN VEX, CAPTAIN TIDEMARROW, PROFESSOR HALLOWAY, NEON KITSUNE, IRONCLAD MK-IV, VOLT ARMS, SABLE MONARCH,
ORCHID SERPENT, GLACIER WARDEN, EMBER ORACLE, PHANTOM COURIER, STARFALL DUELIST).
The log says which roster is active: "FPV war: target roster: anime roster (16 characters...)" or "safe (...)".

The base bodies are CC0 (see NPCs/LICENSE.txt). The characters themselves are third-party IP: personal / non-commercial use only.
