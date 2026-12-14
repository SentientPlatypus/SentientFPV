# SentientFPV

A free FPV drone simulator for Windows, built in Unreal Engine 5 with a Rust flight core.

I built SentientFPV to practice FPV flying. The FPV sims on Steam aren't free, so I made my own, and it flies with my real radio: a FrSky Taranis plugged in over USB. Physics and rates are modeled on a real Betaflight quad, so practice carries over to the real thing.

![New York skyline with full-facade glass skyscrapers](docs/screenshots/newyork_glass_skyline.jpg)

## Features

### Real quad flight physics and Betaflight rates

- Rigid-body quadcopter simulation in Rust (`fpv-core`): four motors with ESC lag, Betaflight quad-X mixer, rate PID with feedforward, and airmode that keeps control authority at zero throttle.
- Thrust-to-weight, anisotropic body drag, rotor drag, thrust loss with airspeed, and prop wash on descent.
- Betaflight, Actual and Quick rate curves, matching the Betaflight firmware math (RC rate, Super rate, Expo).
- In-game setup menu (**P** or **Esc**): edit rates with a live curve preview, set quad weight and thrust, or paste your Betaflight `diff all` / `dump` into CLI import.
- Input priority: radio (Taranis / EdgeTX / OpenTX over USB joystick mode) > gamepad (XInput) > keyboard. Arm and reset can be bound to radio switches like Betaflight AUX modes.

### Enterable cities and War Mode

- Real-city maps (New York, Los Angeles, Seattle, Jakarta, Singapore, Tokyo) built from OpenStreetMap and lidar data. New York has about 85,000 buildings, and buildings near the drone stream into enterable versions on the fly.
- Every building window is enterable: openings are at least 1.9 x 1.9 m, glass panes shatter on contact, and there are furnished interiors behind them.
- Glass skyscrapers have full-facade curtain-wall glass, floor to ceiling and corner to corner, and you can fly through it.
- **War Mode**: kamikaze FPV strike contracts. Hunt the marked target through a live crowd. The blade has to physically hit them: a head or torso hit cuts through and ragdolls them, a limb hit only takes off that limb (three limbs is a kill). The separate detonator (CH8 / LB / G) is an 8 m area blast, the only way to kill vehicle targets, and it kills civilians nearby too. Any civilian hurt fails the mission. Targets are Realistic or Stylized characters. You fly a smaller 3.5" strike quad here (380 g, thrust-to-weight 4.7, about 100 km/h flat out) on your own Betaflight rates, and the blade cuts straight through a limb without bouncing you off.

![War Mode kamikaze strikes, ending on a Stylized window break-in](docs/gifs/kamikaze_compilation.gif)

*War Mode strikes on street targets in New York (Realistic and Stylized): a blade kill and ragdoll, a severed limb, a car detonation, then a Stylized indoor contract entered through the shop window in FPV.*

![Glass skyscraper curtain-wall facades in New York](docs/screenshots/glass_tower_facade.jpg)

![Flying through a shattered window into a building interior](docs/screenshots/through_window_interior.jpg)

![Street-level building with enterable windows](docs/screenshots/street_enterable_windows.jpg)

### Freestyle, endless racing, and visual styles

- **Free Fly**: freestyle with no timer and no rules on open maps: Alpine, Canyon, Bando, Coast, Autumn, Snow, City, the real cities, and the original procedural FreeFly map.
- **Run Mode**: endless procedural gate racing on any map, with a timer, score and streak.
- **F8** switches the render style between Stylized (cel shading, ink outlines, painted sky) and Realistic. **F6** cycles graphics presets (Low / Medium / High / Epic), **F7** cycles performance stats.

![Free Fly over the Coast map in the Realistic look](docs/screenshots/free_fly_coast.jpg)

*Free Fly over the Coast map, Realistic look.*

![Run Mode gates in the Canyon, Stylized look](docs/gifs/run_gates_stylized.gif)

*Run Mode in the Canyon, Stylized look.*

![Run Mode gates in the Canyon, Realistic look](docs/gifs/run_gates_realistic.gif)

*The same mode in the Realistic look. Every course is generated fresh, so no two runs are the same.*

![Free Fly across several maps](docs/gifs/freefly_maps.gif)

*Free Fly: Alpine, Coast, Snow, Autumn, Bando and Tokyo.*

## Installation (Windows)

### Prerequisites

- **Unreal Engine 5.8** (developed on 5.8.4), installed from the Epic Games Launcher.
- **Visual Studio 2022** with the *Desktop development with C++* and *Game development with C++* workloads, MSVC v143 and a Windows 10/11 SDK.
- **Rust** MSVC toolchain from <https://rustup.rs>.
- **Git**.

The examples below use `D:\Code\SentientFPV` for the repo and `D:\Epic\UE_5.8` for the engine. Change them if yours are elsewhere.

### 1. Clone

Clone the repository:

```powershell
git clone https://github.com/SentientPlatypus/SentientFPV.git D:\Code\SentientFPV
```

### 2. Build the Rust flight core

This builds `fpv-ffi` and copies the DLL, import library and header into the Unreal plugin:

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV\scripts
.\build_ffi.ps1
```

### 3. Build the Unreal project

```powershell
cd D:\Code\SentientFPV\unreal\SentientFPV
& "D:\Epic\UE_5.8\Engine\Build\BatchFiles\Build.bat" SentientFPVEditor Win64 Development -Project="D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -WaitMutex
```

### 4. Build the maps

The map levels aren't stored in git. This editor script downloads CC0 assets from Poly Haven, imports them and builds every map (Alpine, Canyon, Bando, Coast, Autumn, Snow, City, LosAngeles, NewYork, Seattle, Jakarta, Singapore, Tokyo). It needs internet on the first run and takes a while:

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -ExecutePythonScript="D:\Code\SentientFPV\unreal\SentientFPV\Tools\build_maps.py"
```

Log: `D:\Code\SentientFPV\unreal\SentientFPV\Saved\Logs\FpvBuildMaps.log`.

### 5. Fly

Launch with the menu, where you pick Free Fly, Run Mode or War Mode and a map:

```powershell
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -game -windowed -ResX=1600 -ResY=900
```

Or jump straight into a mode on New York (`-FpvNoMenu` skips the menu):

```powershell
# Freestyle
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" /Game/Maps/NewYork -game -windowed -ResX=1600 -ResY=900 -FpvNoMenu

# Endless racing
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" /Game/Maps/NewYork -game -windowed -ResX=1600 -ResY=900 -FpvNoMenu -FpvRun

# War Mode
& "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" /Game/Maps/NewYork -game -windowed -ResX=1600 -ResY=900 -FpvNoMenu -FpvWar
```

Add `-FpvSafeTargets` to War Mode to use the original target characters instead of the optional Stylized roster.

## Controls

### Radio (FrSky Taranis / EdgeTX / OpenTX)

1. On the radio, set **RADIO SETUP > USB Mode > Joystick**, then plug it in over USB.
2. Fly Mode 2: left stick throttle/yaw, right stick pitch/roll.
3. Arm and reset default to CH5 and CH6 high (`unreal/SentientFPV/Config/radio.toml`). Change channels, axis mapping and calibration in **SETTINGS > RADIO / CONTROLS**, or use **INPUT TEST** in the menu to see live channels.

### Gamepad and keyboard

| Action | Gamepad | Keyboard |
|---|---|---|
| Throttle | Left stick Y | Space / Left Shift |
| Yaw | Left stick X | Q / E |
| Pitch / roll | Right stick | W / S / A / D |
| Arm / disarm | A or Start | Enter |
| Reset | B or Back | R |
| Menu / settings | D-pad Up | P or Esc |
| Graphics preset / stats / style | | F6 / F7 / F8 |

## Technical details

Architecture, rate-curve math, physics model, TOML configuration, radio calibration, command-line flags, self-tests and performance notes are in **[TECHNICAL.md](TECHNICAL.md)**. Windows build and troubleshooting notes for the Unreal project are in [unreal/README.md](unreal/README.md).

## License

MIT. Map assets downloaded by the map builder are CC0 from Poly Haven; see `unreal/SentientFPV/Tools/data/CREDITS_realcity.md` for city data sources.

Built by Geneustace Wicaksono ([@SentientPlatypus](https://github.com/SentientPlatypus)).
