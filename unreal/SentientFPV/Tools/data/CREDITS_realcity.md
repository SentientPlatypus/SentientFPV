# Credits for the real-city maps

The real-city maps (`losangeles.*`, and any other `Tools/data/<city>.*` produced by `Tools/mapgen/realcity.py`,
plus `newyork.*`, `jakarta.*`, `singapore.*`, `tokyo.*`, `seattle.*` and the `*_bd_*.r16` mountain backdrops produced
by `Tools/mapgen/osmcities.py`) are derived from open data. The derived layouts (`<city>.json`, `<city>.r16`, `<city>_lu.bin.z`) are produced works
of the sources below.

## OpenStreetMap

Building footprints and heights, roads and freeways, waterways, parks, beaches, piers and power lines:
**(c) OpenStreetMap contributors**, available under the Open Database License (ODbL) 1.0.
https://www.openstreetmap.org/copyright

The derived layout data in this repository is a Derivative Database of OpenStreetMap data and is made available
under the same ODbL 1.0 terms. Any public build or distribution of these maps must keep this attribution visible
(e.g. in the game's credits screen): "Map data (c) OpenStreetMap contributors".

## Elevation

- United States: USGS 3D Elevation Program (3DEP), 1/3 arc-second seamless DEM via the 3DEP ImageServer.
  Public domain (U.S. Government work). https://www.usgs.gov/3d-elevation-program
- NewYork and the Rainier / Olympics backdrops: USGS 3DEP 1/3 arc-second tiles (public domain).
- Seattle terrain: USGS 3DEP 1 m lidar-derived DEM (3DEP ImageServer, resampled to 5.4 m), public domain.

## Lidar (Seattle building and bridge heights)

Building heights, tower setbacks and bridge deck elevations in `seattle.*` are measured from the USGS 3DEP lidar
point cloud **WA_KingCo_1_2021** (King County 2021, USGS Entwine Point Tile on the AWS Open Data registry,
https://s3-us-west-2.amazonaws.com/usgs-lidar-public/WA_KingCo_1_2021). Public domain (U.S. Government work /
3DEP). Only derived per-building numbers are stored; no point data is in the repo. Script:
`Tools/mapgen/lidar_heights.py`.
- Jakarta, Singapore, Tokyo and the Fuji backdrop, and elsewhere (when a city config uses `"dem": "copernicus"`): Copernicus GLO-30 DEM,
  (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the
  European Union and ESA; all rights reserved. Free use with attribution.

Sea floor depths are synthetic (a sloping shelf from the coastline), not survey data.

## Textures and plant models

Poly Haven (https://polyhaven.com), CC0. See `polyhaven_manifest.json` for every file used.

## Optional landmark models (not in the repo)

`Tools/landmark_models/README.md` lists CC-BY models the player can download himself (Sketchfab needs a login);
when present the build swaps them in for the procedural landmark. Currently: "Space Needle" by alkatraz_1988 on
Sketchfab, CC-BY 4.0 (https://sketchfab.com/3d-models/space-needle-c27d90cadcf64c03bea1c433ae32c1c6). Keep that
attribution in the credits if a build ships with it.

## Not used

Seattle: no Google Photorealistic 3D Tiles, Apple or Bing meshes, no game rips (e.g. driving-game Seattle maps on
Sketchfab), no NC/ND models, and no Trimble 3D Warehouse models (not CC licensed). The City of Seattle 2012 roof
outline dataset (Mapcon) was not used because its licence is unclear; heights come from the public-domain lidar.
The market sign reads the generic words "PUBLIC MARKET"; no logos.


No assets, models, textures, names or logos from any commercial game are used. Landmark-like structures (the
hillside letter sign, the observatory, the pier wheel and coaster, tower crowns) are procedurally generated
boxes and primitives; the sign reads "SENTIENT" and billboards are blank or read "SENTIENT FPV". No real company
signage is reproduced. In the OSM city maps the statue, bridges, obelisk, three-tower hotel, steel tree grove,
wheel, lattice and broadcast towers, needle tower and ferries are generic procedural silhouettes from primitives;
the neon signs are plain coloured panels with no text or brands.
