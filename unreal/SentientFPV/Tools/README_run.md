# Run Mode

Endless procedural gate racing on any built map. No map rebuild: the course is generated at runtime
(`AFpvRunDirector`, `Plugins/SentientFlight/.../FpvRunDirector.cpp`).

- Main menu → **RUN** → pick a map. Pause menu: **NEW RUN**, **FREE FLY** / **RUN MODE** (switch on the current map, no reload), **CHANGE MAP**.
- `-FpvNoMenu -FpvRun` on the command line boots straight into a run.
- Course: 7 gates ahead, recycled behind the quad. Every gate is checked against the map's collision
  (surface trace from above → never under a roof / bridge / inside a building, box overlap around the opening,
  swept Bezier flight line from the previous gate, clear exit). Intents: flow, carved banked curves, climb, dive,
  low skim, gaps between buildings / trees. Difficulty ramps over ~45 gates (longer legs, sharper turns, 5.2 m → 3.6 m openings).
- Timer: 22 s, frozen until the green start gate (or 40 m from spawn while armed). Each gate adds ~5.2 s scaled by
  the next leg length, tapering to 2.6 s; capped at 35 s.
- Score per gate: (100 + 4 × (km/h − 50) + 150 bullseye [inner 30 %]) × streak multiplier (+0.5 every 5 gates, max ×5).
  Missing a gate (crossing its plane outside the frame) resets the streak.
- Run over: timer 0 or a real crash (the pawn's existing 7 m/s normal-impact threshold; scrapes just bounce).
- Reset (radio reset switch CH6, pad B, R, or Enter / A on the card) = instant new run.
- Bests per map: `Saved/Config/WindowsEditor/GameUserSettings.ini` → `[SentientFPV.Run]` `<Map>_BestScore / _BestStreak / _BestGates`.
- Gates use `/Game/Environment/Materials/M_FpvGate` (Color / Intensity / PulseSpeed), falling back to the engine basic shape material.
  Gates have no collision. Sounds are synthesized tones (no assets).
