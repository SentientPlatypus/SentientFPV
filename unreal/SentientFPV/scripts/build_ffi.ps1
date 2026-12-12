# Build script for fpv-ffi library
# Builds the Rust FFI for Windows x64 MSVC and copies artifacts to the Unreal plugin

param(
    [switch]$Release = $true,
    [switch]$Clean = $false
)

$ErrorActionPreference = "Stop"

Write-Host "=====================================" -ForegroundColor Cyan
Write-Host "FPV FFI Build Script" -ForegroundColor Cyan
Write-Host "=====================================" -ForegroundColor Cyan

$RepoRoot = Split-Path -Parent $PSScriptRoot | Split-Path -Parent | Split-Path -Parent
$CrateRoot = Join-Path $RepoRoot "crates\fpv-ffi"
$PluginThirdParty = Join-Path $PSScriptRoot "..\Plugins\SentientFlight\Source\ThirdParty\fpv-ffi"
$TargetDir = Join-Path $RepoRoot "target\x86_64-pc-windows-msvc"

if ($Release) {
    $BuildType = "release"
    $TargetDir = Join-Path $TargetDir "release"
} else {
    $BuildType = "debug"
    $TargetDir = Join-Path $TargetDir "debug"
}

Write-Host "`nRepository root: $RepoRoot" -ForegroundColor Yellow
Write-Host "Crate root: $CrateRoot" -ForegroundColor Yellow
Write-Host "Build type: $BuildType" -ForegroundColor Yellow

if ($Clean) {
    Write-Host "`nCleaning previous build..." -ForegroundColor Yellow
    Push-Location $RepoRoot
    cargo clean -p fpv-ffi
    Pop-Location
}

Write-Host "`nBuilding fpv-ffi for x86_64-pc-windows-msvc..." -ForegroundColor Green
Push-Location $RepoRoot

$BuildArgs = @("build", "-p", "fpv-ffi", "--target", "x86_64-pc-windows-msvc")
if ($Release) {
    $BuildArgs += "--release"
}

& cargo $BuildArgs

if ($LASTEXITCODE -ne 0) {
    Pop-Location
    Write-Error "Cargo build failed with exit code $LASTEXITCODE"
    exit $LASTEXITCODE
}

Pop-Location

Write-Host "`nCopying artifacts to plugin..." -ForegroundColor Green

$IncludeDir = Join-Path $PluginThirdParty "include"
$LibDir = Join-Path $PluginThirdParty "lib\Win64"

New-Item -ItemType Directory -Force -Path $IncludeDir | Out-Null
New-Item -ItemType Directory -Force -Path $LibDir | Out-Null

$HeaderSrc = Join-Path $CrateRoot "fpv_ffi.h"
$HeaderDst = Join-Path $IncludeDir "fpv_ffi.h"
Copy-Item -Path $HeaderSrc -Destination $HeaderDst -Force
Write-Host "  Copied: fpv_ffi.h" -ForegroundColor Gray

# Import library for the DLL (not the staticlib). Remove any stale staticlib copy.
$LibSrc = Join-Path $TargetDir "fpv_ffi.dll.lib"
$LibDst = Join-Path $LibDir "fpv_ffi.lib"
if (-not (Test-Path $LibSrc)) {
    Write-Error "fpv_ffi.dll.lib not found at $LibSrc (cargo build must have failed)"
    exit 1
}
Remove-Item -Path $LibDst -Force -ErrorAction SilentlyContinue
Copy-Item -Path $LibSrc -Destination $LibDst -Force
Write-Host "  Copied: fpv_ffi.dll.lib -> fpv_ffi.lib" -ForegroundColor Gray

$DllSrc = Join-Path $TargetDir "fpv_ffi.dll"
$DllDst = Join-Path $LibDir "fpv_ffi.dll"
if (Test-Path $DllSrc) {
    Copy-Item -Path $DllSrc -Destination $DllDst -Force
    Write-Host "  Copied: fpv_ffi.dll" -ForegroundColor Gray
} else {
    Write-Warning "fpv_ffi.dll not found at $DllSrc"
}

Write-Host "`n=====================================" -ForegroundColor Green
Write-Host "Build complete!" -ForegroundColor Green
Write-Host "=====================================" -ForegroundColor Green

Write-Host "`nArtifacts location:" -ForegroundColor Cyan
Write-Host "  Header: $HeaderDst" -ForegroundColor Gray
Write-Host "  Library: $LibDst" -ForegroundColor Gray
Write-Host "  DLL: $DllDst" -ForegroundColor Gray
