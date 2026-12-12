# War Mode

Kamikaze FPV strike contracts on any built map. No map rebuild: targets, crowd and traffic are spawned at runtime
(`AFpvWarDirector`, `Plugins/SentientFlight/.../FpvWarDirector.cpp`).

- Main menu → **WAR** → pick a map (tiles show per-map BEST score / kills / chain). Pause menu: **NEW CONTRACT**,
  **RUN MODE** / **FREE FLY** (switch on the current map, no reload), **CHANGE MAP**. Free Fly and Run pause menus have **WAR MODE**.
- `-FpvNoMenu -FpvWar` boots straight into a contract.
- Goal: ram the marked **TARGET** (person, car or van) with the **blade out**. One target per contract at a time; the kind rotates
  (never the same twice in a row). Targets wander, then flee and weave once you are within ~30 m (person) / ~45 m (vehicles),
  and get faster with every kill.
- Civilians: pedestrians and cars / vans by crowd tier (see **Crowd density** below), recycled around the hunt. They are grounded by traces,
  steer around walls / props / water / ledges, brake for traffic, and pedestrians scatter from a buzzing drone.
  **Any touch of a civilian = COLLATERAL HIT – MISSION FAILED** (blade or not, zero tolerance).
- Contact is analytic (agents have no collision): the drone's swept path (12 cm steps) against each body (person capsule,
  vehicle box), plus 7 samples along the blade when it is out. Target + blade = **KILL**; target without the blade =
  **NO KILL – DEPLOY BLADE TO STRIKE** (contract over).
- Kill: hitstop + camera shake + explosion + debris / sparks / smoke, confirm cue, banner. ~1.25 s later the quad is re-launched
  armed from a clear vantage point 70–115 m from the next target (≥ 26 m above it, line of sight preferred), nose on the target,
  moving 7 m/s, with 1.6 s of grace.
- Timer: 75 s, frozen until you are armed and moving. Each kill adds max(10, 22 − 1.2 × (kills − 1)) s, capped at 120 s.
  Beeps under 10 s.
- Score per kill: (1000 + 6 × (km/h − 30) + 40 × (30 − hunt seconds) + 350 precision [blade tip]) × chain multiplier.
  Kills under 30 s apart chain (+0.25× each, max ×3).
- Contract over: COLLATERAL HIT, BLADE NOT DEPLOYED, CRASHED (the pawn's normal 7 m/s impact threshold) or TIME EXPIRED.
- Reset (radio reset switch CH6, pad B, R, or Enter / A on the card) = instant new contract (no reload).
- Bests per map: `Saved/Config/WindowsEditor/GameUserSettings.ini` → `[SentientFPV.War]` `<Map>_BestScore / _BestKills / _BestStreak`.

## Road traffic

- Cars and vans drive on roads only. On maps with a road graph they follow lane polylines (right-hand lanes, or left-hand in
  Jakarta / Singapore / Tokyo), turn at junctions along smoothed corners, keep lane gaps, and U-turn at dead ends.
- Road graphs: `Content/WarData/Roads_<Map>.txt` for City, LosAngeles, NewYork, Seattle, Jakarta, Singapore, Tokyo, written by
  `Tools/export_war_roads.py` (same OSM / layout data as the map build, so no map rebuild). Wilderness maps (Alpine, Canyon,
  Bando, FreeFly, Coast, Autumn, Snow) have no graph and keep open-ground routing.
- Lane and corner points are checked against the surface below (sidewalk / plaza / park / grass / curb / water = not
  carriageway). Edges whose travel lane is not carriageway are not entered; path points and the driven position that land on
  such a surface are slid toward the road centreline (`CarriagewayPoint`).
- Self-test `roads`: every vehicle sample over the 20 s simulation must be on the graph and on carriageway (100 % road ratio).

## Crowd density

- Pause menu → **CROWD: VARYING / LIGHT / MODERATE / HEAVY / PACKED** (click to cycle, saved in
  `GameUserSettings.ini` `[SentientFPV.War] Crowd`). The HUD shows the tier in effect (`CROWD: HEAVY (VARYING)`).
- VARYING (default) rolls a tier per contract and tends to escalate as the hunt goes on.
- Tier targets (street people / vehicles / indoor people per building): LIGHT 8–12 / 4–6 / 12–16, MODERATE 22–28 / 10–12 /
  18–24, HEAVY 40–55 / 16–20 / 26–34, PACKED 70–95 / 22–28 / 36–46. Crowds gather around hotspots.
- Self-test `crowd-tiers`, `crowd-varying`, `packed-perf` (PACKED crowd update < 6 ms/frame).

## Enterable buildings and indoor targets

- Each contract places 2–3 multi-floor buildings (`AFpvWarBuilding`) near the hunt: glass or concrete, 2–4 floors, furnished
  rooms, corridors, a stair / shaft open floor to roof, open entrance doorways, windows / balconies and a skylight.
- Indoor crowds walk between rooms and floors; many people per building, scaled by the crowd tier.
- Targets can be people indoors (`TARGET: PERSON (INDOOR · 3F)`). While outside, the HUD marks the nearest way in
  (`ENTRY`, `ENTRY BALCONY`, `ENTRY SKYLIGHT`). Indoor targets flee along their floor.
- Self-test: `buildings`, `doorways` (every opening clear), `shafts`, `indoor-crowd`, `indoor-floor`, `indoor-walls`,
  `indoor-target`, `entry-hint`, `indoor-kill`, `indoor-no-blade`, `indoor-collateral`, `indoor-flee`.

## Attack blade

- Hold to deploy (9/s out, 6/s back). Kills only count when it is ≥ 75 % out.
- Radio: AUX switch, default **CH7 1700–2100 us** (Settings → RADIO → ATTACK row: source / channel / range / DETECT, live
  IN RANGE indicator). Saved in `GameUserSettings.ini` `[SentientFPV.Controls]` `AttackKind / AttackIndex / AttackMinUs / AttackMaxUs`.
  RADIO → DEFAULTS restores CH7.
- Gamepad: **RB** or **X**; also **RT** when the gamepad throttle is on the stick (not the triggers).
- Keyboard / mouse: **F** or **left mouse**.
- Input Test shows ATTACK state and tags the attack channel.

## Visuals

- Third-person PiP (mid-right): `USceneCaptureComponent2D` on a damped chase boom (1.5 m behind the direction of travel, wall
  pull-in) into a 320² `SCS_FinalColorLDR` target at 30 Hz, War Mode only (motion blur, DOF, volumetric fog, SSR,
  Lumen reflections, contact shadows, DFAO off in the capture). Bezel, corner ticks, `3P CAM`, `BLADE ARMED` badge, red pulse.
- Matte black 5" quad (X frame, plates, stack, camera cage + 30° camera, LiPo + strap + XT60, antenna, motors, 3-blade props
  that spin with throttle, rear LED green / cyan armed / red blade out, blade housing). Visible only to the PiP capture.
- Twin-edge steel blade with carbon spine, red emissive edges and a diamond tip: on the model (PiP) and as a view-model at the
  bottom-centre of the FPV view (below the crosshair, hidden from the PiP).
- HUD: tactical crosshair (closes in and turns red with the blade), BLADE ARMED / SAFE, target bracket from the projected body box
  with `TARGET: VAN  84 m` pill, screen-edge chevrons when off screen, amber civilian ticks within 30 m,
  CAUTION: CIVILIANS under 8 m, timer / score / kills / chain / best, kill & fail flashes, end card. Works in Realistic and Anime.
- People / cars / vans are procedural (engine basic shapes, palette materials): swinging limbs, spinning wheels, ground-aligned
  vehicles. The target wears red markings (armband / visor / stripes / bull bar) plus a rotating beacon ring and a beam beyond 45 m.
- Sounds are synthesized (no assets): blade shing / retract click, kill boom + confirm, collateral alarm, no-blade thud, beeps.

## Self-test (headless, one process per map)

`-FpvWarSelfTest` builds a contract, then checks: target + civilian counts, grounding error at spawn and after 20 s of
simulated crowd / traffic (400 × 0.05 s), movement per kind, blade-kill / no-blade / miss / collateral (with and without blade) /
graze / clear classification, the relaunch vantage point, and the full kill → next target → re-launch flow.
Logs `FPV war selftest: ...` and `FPV war selftest done: <Map> PASS`.

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV
foreach ($m in "Alpine","Canyon","Bando","FreeFly","Coast","Autumn","Snow","City","LosAngeles","NewYork","Seattle","Jakarta","Singapore","Tokyo") {
  & "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" "/Game/Maps/$m" -game -nullrhi -nosound -unattended -nosplash -FpvNoMenu -FpvWar -FpvWarSelfTest -testexit="FPV war selftest done" -abslog="D:\Code\SentientFPV\unreal\SentientFPV\Saved\Logs\FpvWarSmoke_$m.log" | Out-Null
  Select-String -Path "D:\Code\SentientFPV\unreal\SentientFPV\Saved\Logs\FpvWarSmoke_$m.log" -Pattern "FPV war selftest" | ForEach-Object { $_.Line }
}
```

## Enterable real buildings (city maps)

`Tools/export_war_buildings.py` picks 14-15 real OSM buildings per city map (exact footprint / yaw / height from the
map layout; OSM shop/amenity/building/brand/name tags -> archetype + palette) and writes
`Content/WarData/Buildings_<Map>.txt`:

    B <type> <cx> <cy> <yaw> <hx> <hy> <ground> <top> <openmask> <osmtag> <name> <theme> <primary> <secondary> <accent>
    R <n> <x> <y> <z> ...                          layout part centres to remove
    E <n> <x_cm> ...                               optional: real OSM entrances (local facade offsets)
    I <n> + <level> <kind> <x0> <y0> <x1> <y1>     optional: real OSM indoor rooms/corridors (local rects)

At contract start AFpvWarDirector::ConvertRealBuildings removes those layout instances (restored on exit), hides loose
map meshes / scatter inside the footprint, skips blocks crossed by large structures, and spawns an AFpvWarBuilding in
place. Real entrances / indoor rooms are used whenever the export has them; otherwise the per-archetype procedural plan.
Wilderness maps keep the fallback lots. Archetypes: Mall, Office, Apartment, Cafe, Florist, Hardware, Market, Boutique,
Shop, Warehouse.

    cd /workspace/SentientFPV-radio/unreal/SentientFPV && /workspace/fpv-maps-venv/bin/python Tools/export_war_buildings.py
