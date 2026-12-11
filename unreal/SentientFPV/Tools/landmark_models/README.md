# Optional real landmark models

The map build swaps a procedural landmark for a real model when the model file is in this folder (or in
`$FPV_LANDMARK_MODELS`). The models are not committed: they are licensed CC-BY and Sketchfab requires a free login to
download them. Without the file the procedural landmark is used, which is built from the real dimensions.

| file | landmark | source | license | attribution |
|---|---|---|---|---|
| `space_needle.glb` | Space Needle, Seattle (184 m) | https://sketchfab.com/3d-models/space-needle-c27d90cadcf64c03bea1c433ae32c1c6 | CC-BY 4.0 | "Space Needle" by alkatraz_1988 on Sketchfab |

Setup: download the glTF/GLB ("Download 3D Model" → glTF, or the auto-converted .glb), rename it to the file name
above, put it here, and rebuild the map. The build imports it as Nanite with convex (simplified) collision, scales it
to `height_m`, places it at the real position, and removes the procedural primitives inside `replace_r`
(see `MODELS` in `mapgen/seattle.py`). Keep the attribution line in the game credits if you ship it.

Do not put game rips, NC/ND models, or Google/Apple/Bing photogrammetry here.
