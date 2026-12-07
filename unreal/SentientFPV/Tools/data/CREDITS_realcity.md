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
- NewYork, Seattle and the Rainier backdrop: USGS 3DEP 1/3 arc-second tiles (public domain).
- Jakarta, Singapore, Tokyo and the Fuji backdrop, and elsewhere (when a city config uses `"dem": "copernicus"`): Copernicus GLO-30 DEM,
  (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the
  European Union and ESA; all rights reserved. Free use with attribution.

Sea floor depths are synthetic (a sloping shelf from the coastline), not survey data.

## Textures and plant models

Poly Haven (https://polyhaven.com), CC0. See `polyhaven_manifest.json` for every file used.

## Not used

No assets, models, textures, names or logos from any commercial game are used. Landmark-like structures (the
hillside letter sign, the observatory, the pier wheel and coaster, tower crowns) are procedurally generated
boxes and primitives; the sign reads "SENTIENT" and billboards are blank or read "SENTIENT FPV". No real company
signage is reproduced. In the OSM city maps the statue, bridges, obelisk, three-tower hotel, steel tree grove,
wheel, lattice and broadcast towers, needle tower and ferries are generic procedural silhouettes from primitives;
the neon signs are plain coloured panels with no text or brands.
