# Fetch Valdrada data, convert it and build /Game/Maps/Manhattan. Needs Node 18+, Python 3.10+, UE 5.8.
#   .\run_pipeline.ps1                 everything
#   .\run_pipeline.ps1 -SkipImport     stop before the Unreal import
param([string]$UE = "D:\Epic\UE_5.8", [switch]$SkipImport)
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$proj = (Resolve-Path (Join-Path $here "..\..")).Path
$vd = Join-Path $proj "Saved\Valdrada"
$node = Join-Path $vd "work\node"
New-Item -ItemType Directory -Force -Path $vd, $node | Out-Null

function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }

$py = Join-Path $vd "venv\Scripts\python.exe"
if (-not (Test-Path $py)) { python -m venv (Join-Path $vd "venv"); Check "venv" }
& $py -m pip install -q numpy mapbox_earcut pillow; Check "pip"
& $py (Join-Path $here "fetch.py") (Join-Path $vd "cache"); Check "fetch"

Copy-Item (Join-Path $here "convert_assets.mjs"), (Join-Path $here "package.json") $node -Force
Push-Location $node
npm install --no-audit --no-fund --loglevel=error; Check "npm install"
$env:FPV_VD_ROOT = $vd
node convert_assets.mjs; Check "convert_assets"
Pop-Location

# Valdrada's own tower kit and measured massing, run over the cached tiles
$kit = Join-Path $vd "work\kit"
New-Item -ItemType Directory -Force -Path $kit | Out-Null
Copy-Item (Join-Path $here "vd_export.mjs"), (Join-Path $here "vendor\package.json") $kit -Force
Copy-Item (Join-Path $here "vendor") $kit -Recurse -Force
Push-Location $kit
npm install --no-audit --no-fund --loglevel=error; Check "npm install (kit)"
node vd_export.mjs (Join-Path $vd "cache"); Check "vd_export"
Pop-Location

& $py (Join-Path $here "build_geo.py") (Join-Path $vd "cache") (Join-Path $vd "out") (Join-Path $proj "Content\WarData"); Check "build_geo"
if ($SkipImport) { return }

$uproject = Join-Path $proj "SentientFPV.uproject"
$script = Join-Path $here "ue_build.py"
& "$UE\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" $uproject "-ExecutePythonScript=$script" -unattended -nosplash -RenderOffScreen -nopause
Select-String -Path (Join-Path $proj "Saved\Logs\FpvValdrada.log") -Pattern "valdrada|ERROR|warning" | Select-Object -Last 30 | ForEach-Object { $_.Line }
