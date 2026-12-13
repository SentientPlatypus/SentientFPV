# SentientFPV maps

Seven hand-designed FreeFly maps plus real-city maps from open data, built inside the editor by one Python script:

| # | Map | Look | What to fly |
|---|-----|------|-------------|
| 1 | **Alpine** (`/Game/Maps/Alpine`) | Lake valley at golden hour, 3.8 km, low sun behind the peaks, volumetric haze | Pine forest gaps, the lake loop (12 gates skimming the water), two dive gates, two rock arches, cliff lines, snow ridges up to 1 km |
| 2 | **Canyon** (`/Game/Maps/Canyon`) | Red desert canyon at dusk, 3.6 km, sun straight down the main canyon | Meandering slot canyons, mesas and hoodoos, five sandstone arches, 11 gates through the canyon line, quiver trees |
| 3 | **Bando** (`/Game/Maps/Bando`) | Abandoned industrial yard, overcast and foggy, 1.3 km | Main hall (windows, doors, roof holes, catwalk, crane), 3-storey open office deck, silos + gantry, pipe rack, container stacks, a 48 m chimney you can dive into and exit at the bottom, 8 gates |
| 4 | **FreeFly** (`/Game/Maps/FreeFly`) | The original procedural map | Generated at play time |
| 5 | **Coast** (`/Game/Maps/Coast`) | Tropical volcanic island, clear afternoon, 3 km of sea (2.5 km island ring) | Sea cliffs, 7 sea stacks, 3 rock arches over the water, beaches, palm-like broadleaf trees, 15 gates (offshore loop, arch gates, a dive off a stack top) |
| 6 | **Autumn** (`/Game/Maps/Autumn`) | River gorge on a misty morning, low warm sun, red/gold deciduous forest, 2.5 km | Two-step gorge along a meandering river, a 34 m waterfall with a dive gate into the plunge pool, a 3-arch stone viaduct with a collapsed deck slot to dive through, a ruined footbridge, 16 gates |
| 7 | **Snow** (`/Game/Maps/Snow`) | Alpine ridge at sunset, 3.2 km, 900 m of vertical | Spawn on the ridge, six couloirs down the north face, sparse pines, an abandoned chairlift (11 towers, one collapsed, swinging chairs), a frozen lake, 17 gates |
| 8 | **City** (`/Game/Maps/City`) | Downtown at night, 1.3 km, lit windows, neon, aviation lights | 11 x 11 blocks with alleys, rooftops, water tanks and antennas; twin towers with skybridges and a tunnel through one; an open 4-deck parking structure; a skeleton building with an atrium dive; a tower crane; 12 gates |
| 9 | **LosAngeles** (`/Game/Maps/LosAngeles`) | Real Los Angeles from USGS elevation + OpenStreetMap, late-afternoon smoggy sun, 14 km (28 km of LA at 1:2, heights x0.6) | Santa Monica / Venice beach and pier (wheel + coaster), Downtown towers at their OSM heights with crowns / helipads, elevated freeways and interchanges with lights, the concrete LA River and Ballona Creek channels, Griffith-style observatory on its ridge, a hillside letter sign reading SENTIENT, palm boulevards, power-line towers, parking structures, billboards; ~24 gates (tower gaps, a tower dive, freeway underpasses, the river channel, under the pier, the sign slot, the observatory) |
| 0 | **NewYork** (`/Game/Maps/NewYork`) | Real Lower / Midtown Manhattan + Brooklyn waterfront, 10 km at 1:1, blue hour with wet asphalt: USGS 3DEP 1 m lidar DEM, the full OSM street grid (16k ways) at curb-to-curb widths from the NYC planimetric roadbed, 93k buildings at NYC Open Data roof heights with lidar setbacks (670 stepped towers) | Battery spawn facing the harbour statue; One World Trade Center (tapered shaft, 541 m spire), Empire State mast, Chrysler crown and needle, Washington Square Arch up Fifth Avenue, Times Square light panels (no text), Brooklyn / Manhattan / Williamsburg suspension bridges, Wall St / Broadway canyons, the High Line, rooftop water tanks, piers; 29 gates; optional CC-BY models for One WTC / Empire State / Chrysler (Tools/landmark_models) |
| - | **Jakarta** (`/Game/Maps/Jakarta`) | Real central Jakarta from Copernicus GLO-30 + OpenStreetMap, hazy late-afternoon sun, 9 km | A 115 m obelisk with a gold flame on the big square (dive gate), the Thamrin / Sudirman tower corridor and SCBD, the roundabout fountain, toll-road flyovers on pillars, dense clay / tin kampung roofscape, canals, palms; ~20 gates |
| - | **Singapore** (`/Game/Maps/Singapore`) | Real Marina Bay / CBD from Copernicus GLO-30 + OpenStreetMap, blue hour, 8 km | Three-tower hotel with a sky deck and pool, glowing steel "supertree" grove, a giant observation wheel, glass domes, the reservoir bay, river bridges, CBD towers; ~19 gates |
| - | **Tokyo** (`/Game/Maps/Tokyo`) | Real central Tokyo (Shinjuku to the river towers) from Copernicus GLO-30 + OpenStreetMap, night, 12 km | A red / white 333 m lattice tower, a 634 m broadcast tower, stacked elevated expressways, the scramble crossing, Shinjuku / Shibuya towers, generic neon signs (no real brands), the palace moat, the bay; Fuji-shaped backdrop on the horizon; ~20 gates |
| - | **Seattle** (`/Game/Maps/Seattle`) | Real Seattle, 11 km: USGS 3DEP 1 m lidar DEM, 75k OSM buildings at lidar-measured heights (King County 2021 point cloud, stepped towers), overcast with low sun breaks, wet streets | Spawn at Kerry Park facing the skyline. Space Needle (184 m, saucer + halo), Columbia Center (284 m stepped black tower), Smith Tower, 1201 Third, Rainier Square, Great Wheel, piers, Colman Dock + ferries, PUBLIC MARKET clock sign, arena saddle roof, monorail Westlake to Seattle Center, both stadiums, Harbor Island / T-5 container cranes at their OSM positions, Aurora + I-5 Ship Canal (two decks) + West Seattle bridges at lidar deck heights, Gas Works towers, Lake Union, Elliott Bay; Rainier and Olympics backdrops; 29 gates |

The game starts in **Alpine** (`GameDefaultMap` / `EditorStartupMap` in `Config/DefaultEngine.ini`).

## Switching maps in game

| Input | Action |
|-------|--------|
| `1` `2` `3` `4` | Alpine / Canyon / Bando / FreeFly |
| `5` `6` `7` `8` | Coast / Autumn / Snow / City |
| `9` | LosAngeles |
| `0` | NewYork (then `M` for Jakarta, Singapore, Tokyo, Seattle) |
| `M` or `Tab` | next map |
| `N` | previous map |
| Gamepad D-pad Right or `Y` | next map |
| Gamepad D-pad Left | previous map |

The current map shows on the HUD above the telemetry line. Maps that have not been built are skipped.
The list lives in `AFpvDronePawn::MapCycle` (editable in the pawn's details panel).

## Build the maps (Windows, PowerShell)

1. Close the Unreal Editor.
2. Update the repo and rebuild the C++ (the map switching and the `FpvScatterActor` used for foliage are C++):

```powershell
cd D:\Code\SentientFPV
git checkout -- "D:\Code\SentientFPV\unreal\SentientFPV\Plugins\SentientFlight\Source\ThirdParty\fpv-ffi\include\fpv_ffi.h"
git pull origin cursor/unreal-integration-b155
cd D:\Code\SentientFPV\unreal\SentientFPV\scripts
.\build_ffi.ps1
cd D:\Code\SentientFPV
git checkout -- "D:\Code\SentientFPV\unreal\SentientFPV\Plugins\SentientFlight\Source\ThirdParty\fpv-ffi\include\fpv_ffi.h"
& "D:\Epic\UE_5.8\Engine\Build\BatchFiles\Build.bat" SentientFPVEditor Win64 Development -Project="D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -WaitMutex
```

3. Build the maps (opens the editor, runs the script, leaves the editor open on the first built map when done;
   set `$env:FPV_QUIT = "1"` first to close it automatically):

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_maps.py"
```

First run downloads ~290 MB (Alpine/Canyon/Bando) + ~300 MB (Coast/Autumn/Snow/City) from Poly Haven into `Tools\_downloads` and imports everything; expect
15-40 minutes plus shader compilation. Re-runs reuse the downloads and imported assets and only
replace actors the script generated (anything you add to the levels yourself is kept).

Progress is in the editor dialog and in `D:\Code\SentientFPV\unreal\SentientFPV\Saved\Logs\FpvBuildMaps.log`
(the last lines list every warning).

Build only some maps:

```powershell
$env:FPV_MAPS = "Coast,Autumn,Snow,City"
$env:FPV_QUIT = "1"
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_maps.py"
Remove-Item Env:FPV_MAPS
Remove-Item Env:FPV_QUIT
```

Headless alternative (no editor window; same script):

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -run=pythonscript -script="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_maps.py" -unattended -nosplash
```

4. Play:

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject"
```

The generated content (`Content/Environment`, `Content/Maps/*.umap`) is git-ignored; it is rebuilt by the script.

## How it works

- `Tools/data/*.r16 + *.json`: heightmaps (16-bit) and layouts (spawn, gates, arches, structures, scatter
  transforms) produced by `Tools/mapgen/gen_map_data.py` (numpy). They are committed, so the build is deterministic.
- `Tools/data/polyhaven_manifest.json`: every Poly Haven file the build uses, with sizes, from
  `Tools/mapgen/make_manifest.py --verify`.
- `Tools/build_maps.py` → `Tools/fpvmaps/`:
  - `assets.py` downloads, imports textures and glTF models (Nanite on, complex collision for rocks/props,
    none for foliage), and calibrates the glTF axis mapping with a test triangle.
  - `materials.py` builds the master materials: 4-layer world-projected terrain (grass / patches / slope rock /
    height snow, plus canyon strata), triplanar mossy concrete and rust for the bando, wind-animated foliage,
    water, and pulsing emissive gates.
  - `levels.py` builds terrain tiles (Nanite static meshes with exact collision), lighting (sun, sky atmosphere,
    real-time sky light, volumetric clouds, volumetric height fog, post process), scatter as hierarchical
    instances, structures, gates, the `PlayerStart` (tagged `FpvAuthoredMap`, so the game mode skips the
    procedural generator) and a `FpvHardFloor` marker for the lowest flyable point.
  - `maps_config.py` holds each map's look (terrain layers, sun angle/colour, fog, post). Edit it and re-run.
- Trees have invisible cylinder trunk colliders; grass and shrubs have no collision.

Regenerate the layouts or the manifest (any machine with Python 3 + numpy + Pillow):

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV\Tools\mapgen
python gen_map_data.py
python make_manifest.py --verify
```

`python gen_map_data.py --only Coast,City --preview <folder>` regenerates just those maps and writes top-down and
perspective previews. `python make_manifest.py --missing --verify` adds new asset ids to the manifest without
touching existing entries.

## Performance (RTX 4070 laptop, 1080p, Lumen)

Everything is Nanite + virtual shadow maps. `fpvmaps/perf.py` runs at the end of every level build: grass is
culled at <= 100 m, has wind only within 25 m, casts no shadows and stays out of Lumen / distance fields; tree
wind stops at 60 m; textures are capped at 2048 px. Re-apply it to already-built maps without rebuilding:

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\apply_perf.py"
```

In game F6 cycles the graphics preset and F7 the stat overlays; see "Performance on an 8 GB laptop GPU" in the
top-level README.

## Credits

All textures and models are from [Poly Haven](https://polyhaven.com) and are **CC0** (public domain).

**Textures:** [asphalt_02](https://polyhaven.com/a/asphalt_02), [brown_mud_leaves_01](https://polyhaven.com/a/brown_mud_leaves_01), [coast_sand_01](https://polyhaven.com/a/coast_sand_01), [coast_sand_rocks_02](https://polyhaven.com/a/coast_sand_rocks_02), [concrete_moss](https://polyhaven.com/a/concrete_moss), [concrete_tile_facade](https://polyhaven.com/a/concrete_tile_facade), [concrete_wall_008](https://polyhaven.com/a/concrete_wall_008), [cracked_red_ground](https://polyhaven.com/a/cracked_red_ground), [damaged_concrete_floor](https://polyhaven.com/a/damaged_concrete_floor), [dark_brick_wall](https://polyhaven.com/a/dark_brick_wall), [forest_ground_04](https://polyhaven.com/a/forest_ground_04), [forest_leaves_04](https://polyhaven.com/a/forest_leaves_04), [leafy_grass](https://polyhaven.com/a/leafy_grass), [metal_grate_rusty](https://polyhaven.com/a/metal_grate_rusty), [mossy_rock](https://polyhaven.com/a/mossy_rock), [mossy_stone_wall](https://polyhaven.com/a/mossy_stone_wall), [old_stone_wall](https://polyhaven.com/a/old_stone_wall), [painted_concrete](https://polyhaven.com/a/painted_concrete), [quarry_wall](https://polyhaven.com/a/quarry_wall), [rectangular_facade_tiles](https://polyhaven.com/a/rectangular_facade_tiles), [red_sand](https://polyhaven.com/a/red_sand), [rubble](https://polyhaven.com/a/rubble), [rusty_corrugated_iron](https://polyhaven.com/a/rusty_corrugated_iron), [rusty_metal_02](https://polyhaven.com/a/rusty_metal_02), [rusty_painted_metal](https://polyhaven.com/a/rusty_painted_metal), [sandstone_cracks](https://polyhaven.com/a/sandstone_cracks), [seaside_rock](https://polyhaven.com/a/seaside_rock), [snow_02](https://polyhaven.com/a/snow_02), [snow_03](https://polyhaven.com/a/snow_03)

**Models:** [Barrel_01](https://polyhaven.com/a/Barrel_01), [barrel_03](https://polyhaven.com/a/barrel_03), [boulder_01](https://polyhaven.com/a/boulder_01), [coast_rocks_01](https://polyhaven.com/a/coast_rocks_01), [coast_rocks_05](https://polyhaven.com/a/coast_rocks_05), [coastal_cliff_02](https://polyhaven.com/a/coastal_cliff_02), [concrete_road_barrier](https://polyhaven.com/a/concrete_road_barrier), [covered_car](https://polyhaven.com/a/covered_car), [dead_quiver_trunk](https://polyhaven.com/a/dead_quiver_trunk), [dead_tree_trunk_02](https://polyhaven.com/a/dead_tree_trunk_02), [exterior_aircon_unit](https://polyhaven.com/a/exterior_aircon_unit), [fern_02](https://polyhaven.com/a/fern_02), [fir_sapling](https://polyhaven.com/a/fir_sapling), [grass_medium_01](https://polyhaven.com/a/grass_medium_01), [grass_medium_02](https://polyhaven.com/a/grass_medium_02), [island_tree_02](https://polyhaven.com/a/island_tree_02), [metal_trash_can](https://polyhaven.com/a/metal_trash_can), [mountainside](https://polyhaven.com/a/mountainside), [namaqualand_boulder_02](https://polyhaven.com/a/namaqualand_boulder_02), [namaqualand_boulder_05](https://polyhaven.com/a/namaqualand_boulder_05), [namaqualand_cliff_01](https://polyhaven.com/a/namaqualand_cliff_01), [namaqualand_cliff_02](https://polyhaven.com/a/namaqualand_cliff_02), [pine_sapling_small](https://polyhaven.com/a/pine_sapling_small), [quiver_tree_01](https://polyhaven.com/a/quiver_tree_01), [quiver_tree_02](https://polyhaven.com/a/quiver_tree_02), [rock_face_01](https://polyhaven.com/a/rock_face_01), [rock_face_02](https://polyhaven.com/a/rock_face_02), [rock_moss_set_01](https://polyhaven.com/a/rock_moss_set_01), [rock_moss_set_02](https://polyhaven.com/a/rock_moss_set_02), [searsia_lucida](https://polyhaven.com/a/searsia_lucida), [shrub_01](https://polyhaven.com/a/shrub_01), [shrub_04](https://polyhaven.com/a/shrub_04), [street_lamp_01](https://polyhaven.com/a/street_lamp_01), [tree_stump_01](https://polyhaven.com/a/tree_stump_01), [utility_box_01](https://polyhaven.com/a/utility_box_01), [wild_rooibos_bush](https://polyhaven.com/a/wild_rooibos_bush)


## Real-city maps (LosAngeles, ...)

Built from open data only (no game assets, no real company signage or logos):

- `Tools/mapgen/realcity.py`: city-agnostic generator. Each city is a module in `Tools/mapgen/cities/` exporting
  `CONFIG` (centre lat/lon, real size, horizontal / vertical scale, grid, DEM source `3dep` or `copernicus`, ocean,
  flood channels, materials, vegetation, palms, gates) plus optional hooks `terrain_edits`, `reserve`, `landmarks`,
  `gates`, `spawn`, `preview_views`. Register it in `cities/__init__.py` and add a `MAPS` entry in
  `fpvmaps/maps_config.py` (kit keys may be `texture@variant` to reuse a Poly Haven set with another tint).
- Data: DEM -> heightmap (sea = low cells connected to the border, with a sloping shelf for bathymetry); OSM
  buildings -> oriented boxes / cylinders at their tagged `height` / `building:levels` (tiered `building:part`s
  replace their outline; budget drops the smallest low-rise footprints first); roads -> pitched deck segments,
  motorways with barriers, lights and elevated decks on pillars where tagged `bridge` (height by `layer`); flood
  channels carved as concrete trapezoids with low-flow water; piers on pilings; power lines as lattice towers with
  cables; parks / beach / scrub -> terrain vertex colours; trees, chaparral and palms scattered off the obstacle mask.
- `fpvmaps/realcity.py` (Unreal side): vertex-coloured terrain material `M_FpvTerrainVC`, Nanite unit
  box / cylinder / sphere instanced per material and size class (small and detail instances get cull distances and
  stay out of Lumen), procedural palm meshes.
- `Tools/data/<city>.json` stores box materials by index (`box_materials`) to stay compact; `<city>_lu.bin.z` is the
  zlib landuse grid (n x n x RGB).

Regenerate (box or any machine with Python 3.10+, `pip install numpy pillow scipy shapely rasterio osmium`):

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV\Tools\mapgen
python realcity.py fetch LosAngeles
python gen_map_data.py --only LosAngeles --preview D:\Code\SentientFPV\previews
```

`fetch` downloads the DEM (USGS 3DEP export) and OSM via Overpass into `%USERPROFILE%\.cache\sentientfpv-realcity`
(override with `FPV_REALCITY_CACHE`). For big cities Overpass is slow; `python realcity_pbf.py LosAngeles <extract.osm.pbf>`
converts buildings from a Geofabrik / BBBike extract instead (both sources are merged and de-duplicated by OSM id).

Attribution (see `Tools/data/CREDITS_realcity.md`): map data (c) OpenStreetMap contributors, ODbL 1.0;
elevation USGS 3DEP (public domain); textures and plants Poly Haven (CC0).

## OSM city maps (NewYork, Jakarta, Singapore, Tokyo, Seattle)

Same Unreal path as LosAngeles (`"realcity": true` layouts through `fpvmaps/realcity.py`), produced by a separate
generator written before `realcity.py` landed and tuned for dense cores at 1:1 scale:

- `Tools/mapgen/osmcity_fetch.py`: Overpass download (tiled; relations refetched whole) + DEM sampling (USGS 3DEP
  1/3" for NewYork / Seattle, Copernicus GLO-30 elsewhere) into `$FPV_CITY_RAW` (default `/workspace/fpv-cities-data`).
- `Tools/mapgen/osmcity.py`: generic city builder (terrain with coastline sea, rivers / canals / lakes at their real
  levels, OSM buildings at `height` / `building:levels` or zone estimates, small low buildings merged into blocks,
  gable roofs, elevated roads / rail on piers with ramps, piers, trees, gate validation against the geometry).
- `Tools/mapgen/osmcities.py`: per-city landmarks (all generic procedural silhouettes, no logos or signage), gates,
  spawn, distant mountain backdrops (`<city>_bd_<name>.r16`, built by `fpvmaps/osmextras.py`).
- `fpvmaps/maps_config.py`: `OSM_CITY_KIT` maps the generator's material ids to `texture@id` kit materials; per-city
  lighting (NewYork / Singapore blue hour, Jakarta hazy late sun, Tokyo night, Seattle overcast).

Seattle has its own module, `Tools/mapgen/seattle.py` (called by `osmcities.build_seattle`): 1 m 3DEP DEM
(`osmcity_fetch.py seattle`), lidar heights from `lidar_heights.py seattle` (streams ~2.5 GB of the public
WA_KingCo_1_2021 EPT, needs `pip install "laspy[lazrs]"`, writes `lidar_*.npy` to `$FPV_CITY_RAW/seattle`), all
landmarks from real dimensions, and optional real CC-BY models from `Tools/landmark_models/` (see its README).

NewYork has its own module, `Tools/mapgen/newyork.py` (called by `osmcities.build_newyork`): the fetch adds the
residential / unclassified / living_street / service streets for newyork, jakarta, singapore and tokyo
(`FEAT_HW` in `osmcity_fetch.py`; the default list stops at tertiary, which drops most side streets). Those four
cities drop driveways / parking aisles (`drop_minor_service`) and smooth the terrain under at-grade streets
(`flatten_roads`), and use darker wet asphalt (`kit_scale` / `rough` in `maps_config.py`), the 1 m 3DEP DEM, and the NYC Open Data footprints / planimetrics (`fetch_nyc_open`); setbacks from
`lidar_heights.py newyork` (~2.6 GB of the public NY_NewYorkCity EPT).

Regenerate on the box (`pip install numpy scipy shapely pillow rasterio`):

```bash
cd /workspace/SentientFPV/unreal/SentientFPV/Tools/mapgen
python3 osmcity_fetch.py newyork jakarta singapore tokyo seattle
python3 lidar_heights.py seattle newyork
python3 osmcities_main.py --only NewYork,Jakarta,Singapore,Tokyo,Seattle --preview /workspace/fpv-maps-preview
```

Attribution (see `Tools/data/CREDITS_realcity.md`): map data (c) OpenStreetMap contributors, ODbL 1.0; elevation
USGS 3DEP (public domain) and Copernicus GLO-30 (c) DLR e.V. / Airbus, provided under COPERNICUS by the EU and ESA;
textures Poly Haven (CC0).


## Street detail layer (NewYork; generic for OSM cities)

Generated on the box/WSL (no Unreal needed), committed as data, built into the level by the `streets` step of `levels.build_map`:

```bash
cd /workspace/SentientFPV-radio/unreal/SentientFPV/Tools/mapgen
python3 osmcity_fetch.py --street newyork          # Overpass street nodes + all drivable ways, NYC open-data sidewalks
python3 streetdetail.py newyork --preview /workspace/fpv-maps-preview
```

Outputs `Tools/data/<city>_street.json`, `Tools/data/streets/<city>_sidewalks.bin` (zlib, 1 km tiles), `Tools/data/streets/<city>_glyphs.png` (SDF atlas). A map without a `_street.json` builds exactly as before.

- **Sidewalks/curbs**: NYC Planimetric sidewalk polygons (real widths, corner radii, crossings cut out), CDT-triangulated, top +0.32 m over terrain with 0.45 m curb walls; Nanite tile meshes with collision. Other cities: road buffer + sidewalk width minus the closed carriageway union (rounded corners, crossings open).
- **Lamps**: OSM `highway=street_lamp` snapped to the curb; gaps filled by road-class spacing (NYC cobra-head davit). Emissive head, no light components. Replaces the old box lamps (`drop_boxes`).
- **Signals/signs**: OSM `traffic_signals`/`stop`/`give_way` -> mast-arm signal poles at intersection corners, double-faced heads (green on the major street). Street-name blades (NYC green, abbreviated like the real ones: `W 23 St`, `5 Av`) with the actual OSM way names; octagonal STOP plates.
- **Shop names**: named OSM shop/amenity/craft/office/tourism POIs, ray-cast from the street onto the ground-floor facade; sign board + text styled by category (bank navy, pharmacy, cafe, bar, hotel serif, ...).
- **Extras**: hydrants, benches, bins, bus-stop plates (route_ref), real zebra crosswalks from OSM crossing nodes on the road slab.
- **Text**: one SDF glyph atlas per city (2048², 64 px cells) + one instanced quad per character (HISM per 1 km tile; per-instance custom data = glyph cell + colour; masked at the 0.5 iso-line). ~364k characters in NYC cost a few draws per tile and one texture; per-label baked textures would need ~30 4k pages. SDF stays sharp up close.
- **Cull distances**: glyphs 160–230 m, sign panels 420–600 m, small props 220–320 m, poles 500–700 m, signals 700–950 m, lamps 900–1200 m, crosswalks 1.3–1.7 km; sidewalks never cull (Nanite).
- **Stylized**: sidewalks get Kind 8 (pale slabs with filtered 5 ft score lines); the fake stylized zebras are disabled when the street layer (actor tag `FpvStreetDetail`) is present.

### Other cities (Seattle, Jakarta, Singapore, Tokyo)

Same layer, per-city rules in `CITY_STYLE` (Tools/mapgen/streetdetail.py):

| City | Sidewalks | Name blades | Stop plate | Traffic | Notes |
|---|---|---|---|---|---|
| NewYork | NYC Planimetric polygons | green, `W 23 St` / `5 Av` | octagon STOP | right | blue hour glow |
| Seattle | generated from OSM roads (sidewalk=separate counts as present) | green, `3rd Ave` / `NE 45th St` | octagon STOP | right | |
| Jakarta | generated; minor streets only when tagged | green, `Jalan` -> `Jl.` | octagon STOP | left | no procedural hydrants |
| Singapore | generated | white on dark blue, full names | octagon STOP | left | night glow |
| Tokyo | generated; minor streets only when tagged (no kerb on back streets) | blue, Japanese names | inverted red triangle 止まれ | left | horizontal signal heads, night glow |

Stop signs go on the driver's near-side corner of the approach (left in LHT cities).
Text: Latin in Barlow / Playfair, CJK in Noto Sans CJK (JP glyph forms). Names a font can't render (Tamil, Thai, ...) fall back to `name:en`, else the label is skipped.
Atlas grows with the glyph count: 2048² up to 1024 glyphs, 4096² up to 4096 (Tokyo: 2,333 glyphs → 4096², 2.1 MB PNG); `perf.cap_textures` skips `*_Glyphs_*`.

```bash
cd /workspace/SentientFPV-radio/unreal/SentientFPV/Tools/mapgen
python3 osmcity_fetch.py --street seattle jakarta singapore tokyo
for c in seattle jakarta singapore tokyo; do python3 streetdetail.py $c --preview /workspace/fpv-maps-preview; done
```


### Street layer v3: continuous decks, road fill, real bushes, grounded props

- **Elevated decks / ramps** (`Tools/mapgen/streetextra.py`): every elevated OSM way (bridge/viaduct ways matched to the layout's deck boxes) is one continuous extruded ribbon: Chaikin-smoothed plan, 3 m stations, mitred edges, asphalt top + concrete sides / soffit / parapets. Heights come from the layout's own deck boxes (keeps the lidar / measured deck tops), median-filtered, smoothed, and pinned where ways meet (ramp ends sit 3 cm under their mainline). Ramps too short to reach the street at ≤7 % run out along the at-grade way they join. The old deck / parapet / pillar / ramp-end boxes, pillar cylinders and floating deck-lamp cubes are dropped (`drop_boxes` / `drop_cylinders`); new columns stand on the terrain every ~24 m (none in water), cobra lamps on the parapets.
- **Road fill**: draped asphalt (terrain + 0.12 m, 4 m vertex spacing) for at-grade drivable ways whose layout slab is missing or under the terrain. Seattle's layout had no residential slabs (3 % coverage), hence the pale side streets.
- **Grounded props**: signal heads hang from the mast arm (Japanese horizontal heads sit right under it); arm thicker; every pole / hydrant / bench / bin stands on the sidewalk top only where there is a sidewalk, else on the terrain.
- **Bushes**: OSM `barrier=hedge` (bush every 0.8 m, height/width tags), `natural=scrub|shrubbery|heath`, `landuse=flowerbed`, `natural=shrub` nodes; instanced blobs (`MI_<map>_hedge`, anime foliage kind), cull 500–750 m, no shadows. Fetch: `osmcity_fetch.py --street <city>` (writes `bush_*.json.gz`).

| City | Elevated ways / km | Boxes replaced | Columns | Ramp run-outs | Junction dz p95 | Road fill | Bushes (hedge m) |
|---|---|---|---|---|---|---|---|
| NewYork | 408 / 128 | 12,941 | 4,532 | 68 | 0.03 m | 0.05 km² | 77,942 (7,440) |
| Seattle | 369 / 92 | 8,839 | 2,676 | 103 | 0.04 m | 6.63 km² | 53,101 (5,471) |
| Jakarta | 412 / 101 | 9,986 | 3,634 | 114 | 0.05 m | 1.24 km² | 17,280 (1,307) |
| Singapore | 198 / 77 | 8,596 | 2,657 | 55 | 0.03 m | 0.39 km² | 1,728 (379) |
| Tokyo | 1,380 / 442 | 16,637 | 13,973 | 313 | 0.08 m | 2.26 km² | 131,183 (94,521) |
