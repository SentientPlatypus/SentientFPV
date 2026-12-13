# Stylized render style (internal asset names still say "Anime")

v6: ground and street detail stays readable to ~2 km. Pavement (tile / brick joints, 6 m slabs, 30 m paving bands) and
road markings (dashes, edge lines, crossings) are box-filtered pattern averages, so they converge instead of fading to
a flat colour. Anime height fog is reduced to a faint sky-coloured veil starting >= 400 m (the PP haze does the
distance fade), city terrain no longer gets the blue soft-shadow tint, and the cel band fades out later (1 km - 3.5 km).

v5: city maps are high-key (exposure bias +0.15, light pastels, light cool shadows); natural maps use a soft terrain
path (CustomStencil 77 on terrain / rocks, set at runtime with r.CustomDepth=3), restyled terrain layers and a blue
aerial haze; facades keep windows out to ~1.5-2 km (filtered pattern, no shimmer); six procedural tree variants
picked per instance and per map biome. Settings -> DISPLAY -> **Stylized brightness** (0.5-2, saved) scales exposure.
Haze knobs on PP_FpvToon: HazeColor, HazeMax (HazeStart / HazeScale / HazeBright are set per map type at runtime).
Terrain knobs: TerrainSoft, TerrainShadowLevel, TerrainShadowTint.

v4 art direction: Initial D / Shinkai street reference - muted dusty pastels, realistic window spacing, pale
curtain walls, grey asphalt / tile pavement, natural greens, 2-tone cel (lit / slightly cool shadow), thin dark
warm-grey lines that thin out with distance. Saved settings from v1-v3 are migrated once to 2 bands / 1 px lines
(`AnimeLook=4` in GameUserSettings.ini).

Fast tuning (open the material, change the parameter default, save; PIE picks it up):
- `PP_FpvToon` (group Toon): `LineDarkness` (line opacity), `LineColor`, `LineColorMix` (1 = pure LineColor,
  0 = darkened surface colour), `ShadowTint`, `ShadowLevel`, `LitTint`, `Saturation`, `Vibrance`, `DistantLine`,
  `FadeStart`/`FadeEnd`, `DepthThresh`. Note: `LineColor` is overridden at runtime by ToonLineColor (C++ default
  0.035, 0.03, 0.028 or GameUserSettings.ini ToonLineColor=R,G,B).
- `M_FpvAnimeSurface` / `M_FpvAnimeGround` / `M_FpvAnimeFoliage` / `M_FpvAnimeTree` (group Look): `PaletteSat`
  (1 = authored palette, <1 dustier), `PinkFraction` (foliage + tree, 0.08), `BlossomGlow`, `RimGlow`.

Settings -> DISPLAY -> **Render style = STYLIZED** (or **F8** in flight). Applies live, saved in `GameUserSettings.ini`
(`[SentientFPV.Display]`: RenderStyle, ToonOutline, ToonLineWidth, ToonBands, optional ToonLineColor=R,G,B).

What switches on:
- **World restyle** (runtime, no map rebuild): every mesh slot whose material derives from the map masters
  (M_FpvTriplanar / M_FpvProp / M_FpvTerrain(VC) / M_FpvFoliage / M_FpvWater) gets a dynamic instance of an anime master
  from `/Game/Rendering/Anime`. Building kit materials become pastel procedural facades (palette per building via
  PerInstanceRandom; window grid with frames, shutters, balconies, AC units, storefront awnings, cornices; roofs with
  parapets, AC boxes, water tanks); glass towers get curtain walls; roads get blue-grey asphalt, lane lines and zebra
  crossings; ground gets brick/tan pavers and saturated grass; foliage goes saturated green.
- **Trees**: tall foliage ISMs (the realistic, often bare winter trees; palms excluded) are hidden and replaced by
  `SM_FpvAnimeTree` (procedural round sphere-cluster canopy + trunk, Nanite) with the same instance transforms, fitted
  to the original bounds. `M_FpvAnimeTree`: per-instance greens, ~18% cherry pink, soft rim light (RimGlow).
  Replacement components are built once per map and re-used; realistic mode restores the originals.
  Kind is picked from the kit material name (`fac_*`, `roof_*`, `road`, `*_glass`...).
- **Sky / light**: a painted sky dome (gradient + cel cumulus) replaces the sky and volumetric clouds, the sun moves to
  a warm afternoon (9 lux, 40 deg, 5300 K, hard shadows, low sky fill), fog thins out, volumetric fog off. Night maps become day.
- **Post-process** (`PP_FpvToon`, before tonemapping): real cel shading - lighting = scene colour / GBuffer albedo,
  quantised into shadow / mid / lit bands (blue-violet shadows, warm lit), whole-pixel ink outlines coloured as the
  darkened surface colour, saturation + vibrance. Sky pixels and invalid depth pass through; NaN-guarded.
- **Lumen reflections off** in Stylized mode (the painted sky reflects via the sky light). They caused black flashes on
  glossy glass when turning fast.
Switching back restores every original material, the sun, fog, clouds and sky.

## One-time: generate the assets (Content/ is not in git)

Close the editor first, then in PowerShell:

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV
$env:FPV_QUIT = "1"
$env:FPV_ANIME_FORCE = "1"
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_anime.py" -unattended -nosplash -stdout -FullStdOutLogOutput
Remove-Item Env:FPV_QUIT
Remove-Item Env:FPV_ANIME_FORCE
```

Log: `Saved\Logs\FpvBuildAnime.log` (look for "FAILED" and for shader errors mentioning FpvAnime / FpvToon).
`build_toon.py` still works (same script). `build_maps.py` also builds these. Maps do NOT need rebuilding.

Tuning: PP_FpvToon parameters (LineWidth, NormalWeight, InkDarken, LineColorMix, Saturation, Vibrance,
ShadowThresh/LitThresh, ShadowLevel/MidLevel, CelBright, FadeStart/FadeEnd...), M_FpvAnimeTree (RimGlow) and M_FpvAnimeSky (SkyBrightness, CloudCoverage) are material parameters.
