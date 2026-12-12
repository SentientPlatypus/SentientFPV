# Optional real landmark models

The map build swaps a procedural landmark for a real model when the model file is in this folder (or in
`$FPV_LANDMARK_MODELS`). The models are not committed: they are licensed CC-BY and Sketchfab requires a free login to
download them. Without the file the procedural landmark is used, which is built from the real dimensions.

| file | landmark | source | license | attribution |
|---|---|---|---|---|
| `space_needle.glb` | Space Needle, Seattle (184 m) | https://sketchfab.com/3d-models/space-needle-c27d90cadcf64c03bea1c433ae32c1c6 | CC-BY 4.0 | "Space Needle" by alkatraz_1988 on Sketchfab |
| `one_world_trade_center.glb` | One World Trade Center, NYC (541.3 m) | https://sketchfab.com/3d-models/one-world-trade-center-44e60b2d0d764fdab74d33703847d38e | CC-BY 4.0 | "One World Trade Center" by NanoRay on Sketchfab |
| `empire_state_building.glb` | Empire State Building, NYC (443.2 m) | https://sketchfab.com/3d-models/empire-state-building-2174e71baa1d43e896461ed149dad54a | CC-BY 4.0 | "Empire State Building" by NanoRay on Sketchfab |
| `chrysler_building.glb` | Chrysler Building, NYC (318.9 m) | https://sketchfab.com/3d-models/chrysler-building-26be9287b12d4234af009e4162135897 | CC-BY 4.0 | "Chrysler Building" by NanoRay on Sketchfab |

The NYC models are hand-built (SketchUp / ZBrush), not photogrammetry. Positions, heights and replace circles are in
`MODELS` in `mapgen/newyork.py`; if a model's origin or up axis is off, fix `yaw` there. A CC-BY Statue of Liberty exists ("Statue Of
Liberty" by Gravity Jack, https://sketchfab.com/3d-models/statue-of-liberty-84094e8d5e724b5c882cf576ca12e44e) but it is
the figure only and the procedural pedestal and fort share its centre, so it is not wired up yet.

Setup: download the glTF/GLB ("Download 3D Model" → glTF, or the auto-converted .glb), rename it to the file name
above, put it here, and rebuild the map. The build imports it as Nanite with convex (simplified) collision, scales it
to `height_m`, places it at the real position, and removes the procedural primitives inside `replace_r`
(see `MODELS` in `mapgen/seattle.py` and `mapgen/newyork.py`). Keep the attribution line in the game credits if you ship it.

Do not put game rips, NC/ND models, or Google/Apple/Bing photogrammetry here.
