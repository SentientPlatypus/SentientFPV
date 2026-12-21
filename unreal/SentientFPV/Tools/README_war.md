# War Mode

Kamikaze FPV strike contracts on any built map. No map rebuild: targets, crowd and traffic are spawned at runtime
(`AFpvWarDirector`, `Plugins/SentientFlight/.../FpvWarDirector.cpp`).

- Main menu → **WAR** → pick a map (tiles show per-map BEST score / kills / chain). Pause menu: **NEW CONTRACT**,
  **RUN MODE** / **FREE FLY** (switch on the current map, no reload), **CHANGE MAP**. Free Fly and Run pause menus have **WAR MODE**.
- `-FpvNoMenu -FpvWar` boots straight into a contract.
- Goal: take out the marked **TARGET** (person, person in a car, car or van): people with the **blade out** (real contact)
  or the **detonator**, vehicles with the **detonator** only. One target per contract at a time; the kind rotates
  (never the same twice in a row). Targets wander, then flee and weave once you are within ~30 m (person) / ~45 m (vehicles),
  and get faster with every kill.
- Civilians: pedestrians and cars / vans by crowd tier (see **Crowd density** below), recycled around the hunt. They are grounded by traces,
  steer around walls / props / water / ledges, brake for traffic, and pedestrians scatter from a buzzing drone.
  **Any civilian killed or cut (blade, impact or blast) = COLLATERAL – MISSION FAILED** (zero tolerance).
- Contact on people is real physics contact (see **Blade contact** below). Vehicles keep an analytic box. Target without
  the blade = **NO KILL – DEPLOY BLADE TO STRIKE** (contract over); blade on a vehicle does nothing (the quad crashes).
- Kill: hitstop + camera shake + explosion + debris / sparks / smoke, confirm cue, banner. ~1.25 s later the quad is re-launched
  armed from a clear vantage point 70–115 m from the next target (≥ 26 m above it, line of sight preferred), nose on the target,
  moving 7 m/s, with 1.6 s of grace.
- Timer: 75 s, frozen until you are armed and moving. Each kill adds max(10, 22 − 1.2 × (kills − 1)) s, capped at 120 s.
  Beeps under 10 s.
- Score per kill: (1000 + 6 × (km/h − 30) + 40 × (30 − hunt seconds) + 350 precision [blade tip]) × chain multiplier.
  Kills under 30 s apart chain (+0.25× each, max ×3).
- Contract over: COLLATERAL HIT, BLADE NOT DEPLOYED, CRASHED (the pawn's normal 7 m/s impact threshold, or hitting a vehicle),
  DETONATED with no target in the lethal radius, or TIME EXPIRED.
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

## Blade contact, limb cuts and ragdolls

- No proximity radius. People within 35 m of the quad get query-only physics bodies from their physics asset (they ignore
  every trace channel; dropped again beyond 50 m). Each frame the director sweeps the blade edge, the blade tip's path and
  the quad's body sphere directly against those bodies (`FBodyInstance::Sweep`), which gives the hit bone.
- Blade out (≥ 75 %) and ≥ 18 km/h (5 m/s) needed; slower = **TOO SLOW TO CUT** (no kill, keep flying).
- **Head / neck / torso hit = kill**: full ragdoll (`SetAllBodiesSimulatePhysics`, physics-only collision against the world,
  never blocks the drone), the joint at the hit bone (or its nearest constrained parent) is broken with an impulse at the
  hit point along the drone's velocity, scaled by speed and limb mass, plus a red cut burst.
- **Limb hit (hand / forearm / upper arm / foot / calf / thigh) = not a kill**: the bone chain from the hit bone down is
  hidden (`HideBoneByName`) and a simulated chunk drops off; the person staggers, flinches and keeps its animation and AI
  (flees). A lost leg = hard limp at 30 % speed; a lost arm / hand = they keep going without it. Target limb hit:
  **LIMB HIT n/3** (+150), the blade cuts straight through: no bounce, the quad keeps its line, attitude and spin at
  94 % of its speed, and that limb is ignored by the contact sweeps for 0.5 s (no second cut). The hunt goes on.
  **3 severs, or both legs, = kill** (ragdoll).
- Civilians follow the same rules (a limb hit leaves them alive and running) but any cut or kill is still collateral.
- Person in a car (road maps, ~30 % of person contracts, `-FpvWarKind=incar`): seated driver, translucent cabin glass that
  shatters when the quad gets close; go in through a side window or the windshield. The car body bounces the blade. A
  seated kill ragdolls the upper body only.
- Meshes without a physics asset fall back to the old body volume and a tip-over fall (logged once per mesh).

## Detonator

- Separate trigger, rising edge: radio AUX **CH8 1700–2100 us** (Settings → RADIO → DETONATE row, saved as
  `DetonateKind / DetonateIndex / DetonateMinUs / DetonateMaxUs` in `[SentientFPV.Controls]`), gamepad **LB**, keyboard **G**.
- Safe until the quad is armed and has hunted for 1 s after spawn / re-launch (HUD: DETONATOR SAFE / DETONATE).
- Blast: lethal **8 m**, injure / knock down **15 m** (walls between double the distance). People in the lethal radius
  ragdoll and are thrown; vehicles in it are destroyed. Civilian killed = collateral (fails); civilian injured in the
  outer ring = knocked down, −250 each. Target dead = kill (no precision bonus), else DETONATED – NO KILL.
- The quad is always lost; an outside blast camera (15 m back, shake, orange flash) shows the explosion, then the next
  contract / re-launch. `-FpvBlastLethal=<m>` / `-FpvBlastInjure=<m>` override the radii.

## Visuals

- Third-person PiP (mid-right): `USceneCaptureComponent2D` on a damped chase boom (1.5 m behind the direction of travel, wall
  pull-in) into a 320² `SCS_FinalColorLDR` target at 30 Hz, War Mode only (motion blur, DOF, volumetric fog, SSR,
  Lumen reflections, contact shadows, DFAO off in the capture). Bezel, corner ticks, `3P CAM`, `BLADE ARMED` badge, red pulse.
- Airframe: every mode (Free Fly, Run, War) flies the pilot's own profile airframe and rates (never changed).
- Drone selection (every mode): main-menu tile `DRONE: <name>` toggles Standard 5" (default) and Micro; saved in
  GameUserSettings.ini `[SentientFPV.Drone] Drone=0|1`. `-FpvDrone=micro|standard` overrides for one session;
  `-FpvMicroScale=<0.2..1>` (or `MicroScale=` in the ini) sets the Micro factor, default 0.35 (~90 mm motor-to-motor).
  Standard is the profile airframe untouched (same numbers as before the drone picker). Micro keeps the same airframe,
  thrust, tune and rates and flies under the same gravity; the model, collision sphere (12 -> 4.2 cm), body contact
  sphere (15 -> 5.3 cm), FPV camera offset and blade reach scale by the factor, the near clip plane drops to 2 cm so it
  can hug walls and people, and it gets a small airframe's extra quadratic drag (0.0377 x (1/scale - 1) per m;
  `-FpvMicroDrag=<k>` overrides) so its top speed goes as sqrt(size). The PiP boom stays the 5"'s, so the Micro
  reads small in the 3P CAM.
- `-FpvFlightBench`: measures punch, 45° acceleration, level top speed and full-stick roll rate through the Unreal step
  path for Standard and Micro, logs `FPV flight bench [...]` and exits. On the 580 g / 1650 g profile: Standard 55.4 m/s²
  net punch (0-0.5 s), 43.3 m/s (156 km/h) level top speed; Micro 0.35: 44.2 m/s², 25.5 m/s (92 km/h); roll rate
  identical (685 °/s after 0.4 s full stick).
- `-FpvWarScaleShot`: drone hovering 75 cm in front of a person (street, then indoors), a side camera shot and the FPV
  shot of each, saved as `Saved/Screenshots/WindowsEditor/FpvScale_<map>_<drone>_<where>_<side|fpv>.png`, then exits.
- Matte black 5" quad (X frame, plates, stack, camera cage + 30° camera, LiPo + strap + XT60, antenna, motors, 3-blade props
  that spin with throttle, rear LED green / cyan armed / red blade out, blade housing). Visible only to the PiP capture.
- Twin-edge steel blade with carbon spine, red emissive edges and a diamond tip: on the model (PiP) and as a view-model at the
  bottom-centre of the FPV view (below the crosshair, hidden from the PiP).
- HUD: tactical crosshair (closes in and turns red with the blade), BLADE ARMED / SAFE, target bracket from the projected body box
  with `TARGET: VAN  84 m` pill, screen-edge chevrons when off screen, amber civilian ticks within 30 m,
  CAUTION: CIVILIANS under 8 m, timer / score / kills / chain / best, kill & fail flashes, end card. Works in Realistic and Stylized.
- People / cars / vans are procedural (engine basic shapes, palette materials): swinging limbs, spinning wheels, ground-aligned
  vehicles. The target wears red markings (armband / visor / stripes / bull bar) plus a rotating beacon ring and a beam beyond 45 m.
- Sounds are synthesized (no assets): blade shing / retract click, kill boom + confirm, collateral alarm, no-blade thud, beeps.

## Self-test (headless, one process per map)

`-FpvWarSelfTest` builds a contract, then checks: target + civilian counts, grounding error at spawn and after 20 s of
simulated crowd / traffic (400 × 0.05 s), movement per kind, blade-kill / no-blade / miss / collateral (with and without blade) /
graze / clear classification, the relaunch vantage point, and the full kill → next target → re-launch flow.
Combat checks: `blade-contact` (physics-body hit with a bone), `blade-miss`, `blade-too-slow`, `blade-sever-ragdoll`,
`war-airframe` (War flies the profile airframe at full size, no extra drag), `war-rates-unchanged` (sim rate curves == profile),
`other-modes-airframe` (Micro keeps the profile airframe mass / T/W and rates; only size and drag change),
`limb-hit-alive` (bone hidden, still the target, +150), `limb-pass-through` (same direction, >= 90 % speed, no crash),
`limb-no-rehit` (the cut limb is ignored), `limb-hit-moving` (limps away), `limb-third-kills`, `head-kills`,
`detonate-safety`, `detonate-vehicle`, `detonate-collateral`.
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

## Real-building streaming, glass, doors (Dec 2026)

- `export_war_buildings.py` now exports **every** usable OSM building per city (no commercial-only filter; untagged blocks get a heuristic archetype). It rejects candidates that overlap another map building (solid elevated boxes) or sit within 90 m of a landmark model, so towers don't poke through converted buildings.
- `FpvWarDirector` streams them: the target's building stays pinned, plus the nearest `StreamK` (6) within 200 m (hysteresis out to 270 m), at most **one** activation/deactivation per frame. Deactivation destroys the generated building and restores the exact map instances; restored parts reaching into a still-live neighbour are re-removed, so the result doesn't depend on activation order.
- Building generation batches ISM adds per component and frame/band trim has no collision: worst swap ~10-60 ms (was ~550 ms for a 34-floor tower). Point lights never cast shadows; budget 12/14/24 (+2 per entrance).
- Windows use `/Game/WarData/M_FpvWarGlass` (translucent, two-sided; regenerate with `Tools/make_war_glass.py` via `-run=pythonscript`). Exteriors no longer reuse the map's facade texture (its painted windows looked like openings).
- Blade-out hits near a window bay shatter that pane and pass through (`AFpvWarBuilding::BladeWindowAssist`); a stowed blade still crashes/blocks.
- Entrances: open recess, glowing jambs + lintel, warm lobby spill light, lamp over the door, lit canopy.
- `-FpvWarShot`: rendered camera tour (street / window close-up / entrance for 6 buildings) saved as `Saved/Screenshots/WindowsEditor/FpvShot_<Map>_<nn>_<TYPE>_<k>.png`, then exits.
- Selftest adds `no-overlap`, `no-floating`, `fly-stowed-blocked`, `fly-blade-through` (live FpvDronePawn physics at 20 m/s) and `streaming` (fly 0.4-2.2 km and back: far side streams in, home set restored, map+removed instance count conserved, peak live <= K+3, 0 overlap/floating at both ends).

## Dec 12 2026: floaters, full coverage, painted-grid windows

- **Floating boxes (NY "building inside a building")**: the base maps contain elevated OSM `building:part` /
  LiDAR tier boxes that hang over nothing (NY: 711, e.g. a 68 x 20 x 10 m tan stone band 60 m up the side of a
  204 m tower east of Battery Park, only 16 % of it over the tower). `export_war_buildings.py` now finds every
  elevated facade box with > max(8 m², 25 %) unsupported area and either extends it down to the roof below / the
  ground or (over a road) removes it; the list is written to `Content/WarData/Fixups_<Map>.txt` and applied to the
  map ISMs once per map at runtime (`AFpvWarDirector::ApplyMapFixups`, matched by instance centre within 6 cm).
- **Coverage**: candidates are no longer rejected for slope (a plinth goes down to the lowest ground + 2 m), missing
  street, size, or overlap (the smaller block is shrunk to clear its neighbour). `FPVBUILDINGS 2` records carry the
  lowest ground and the original map block (centre, bottom, height). NY 3,571 -> 82,622 enterable records.
- **Runtime**: records live in a 100 m grid; streaming ranks by where the quad will be in 0.6–3 s (velocity
  lookahead), keeps 10 live at >= 50 fps (8 at >= 40, else 6), and the block straight ahead is a must-have. Any
  unlisted ground-standing facade block ahead or hit with the blade out gets a dynamic record and converts on the
  spot (`ConvertAtHit`, the sweep retries against the real panes). Elevated parts or blocks overlapping another
  building are refused.
- **Windows where the painted ones are**: the anime facade hash is now a pure function of the instance position
  (`anime.py` v8; rebuild with `FPV_ANIME_FORCE=1`), so C++ reproduces the storey height, bay pitch, world-aligned
  phase, window size, one-storey shop band and wall colour (`AnimeWindowGrid`). The twin's storeys use that
  storey height and every pane sits on the painted grid (curtain walls: one pane per three panels).
- Selftests added: `floaters`, `coverage` (>= 85 % of ground-standing blocks within 300 m), `convert-on-hit`,
  `lookahead`, `window-grid` (0 off-grid panes).
- Screenshots at a spot: `-FpvWar -FpvWarShot -FpvWarShotAt=-1431,3126` (map metres) adds 4 skyline views.
