# Anime / cartoon render style

Settings -> DISPLAY -> **Render style = ANIME** (or **F8** in flight). Ink outlines (depth + world-normal edges, distance-aware
width and fade) and cel shading (2-4 flat light bands, a little extra saturation, sky/haze left smooth). Screen-space post
process: cost does not depend on instance counts, so it works on every map. Settings persist in `GameUserSettings.ini`
(section `[SentientFPV.Display]`: RenderStyle, ToonOutline, ToonLineWidth, ToonBands, optional ToonLineColor=R,G,B) and apply live.

## One-time: generate the material (Content/ is not in git)

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV
$env:FPV_QUIT = "1"
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_toon.py" -unattended -nosplash -stdout -FullStdOutLogOutput
```

Creates `/Game/Rendering/PP_FpvToon` (also created by `build_maps.py`). Log: `Saved\Logs\FpvBuildToon.log`.
Force a rebuild: `$env:FPV_TOON_FORCE = "1"`. If the asset is missing the DISPLAY tab says so instead of failing.

Tuning on the asset (Material parameters): OutlineStrength, Bands, LineWidth, LineColor, Saturation, FadeStart/FadeEnd (cm,
where lines fade out), DepthThresh, NormalThresh, Softness, SkyDepth.
