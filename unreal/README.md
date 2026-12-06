# SentientFPV Unreal Engine 5.8 Integration

This directory contains the Unreal Engine 5.8 implementation of the FPV drone simulator, powered by the Rust `fpv-ffi` library.

## Project Structure

```
unreal/SentientFPV/
├── SentientFPV.uproject          # Main project file
├── Source/
│   ├── SentientFPV/              # Game module
│   │   ├── Public/
│   │   │   ├── FpvGameMode.h
│   │   │   └── FreeFlyMapGenerator.h
│   │   └── Private/
│   │       ├── FpvGameMode.cpp
│   │       └── FreeFlyMapGenerator.cpp
│   ├── SentientFPV.Target.cs
│   └── SentientFPVEditor.Target.cs
├── Plugins/
│   └── SentientFlight/           # Main flight plugin
│       ├── SentientFlight.uplugin
│       └── Source/
│           ├── SentientFlight/   # Plugin module
│           │   ├── Public/
│           │   │   ├── FpvDronePawn.h
│           │   │   ├── FpvInputManager.h
│           │   │   └── FpvHUD.h
│           │   └── Private/
│           │       ├── FpvDronePawn.cpp
│           │       ├── FpvInputManager.cpp
│           │       └── FpvHUD.cpp
│           └── ThirdParty/
│               └── fpv-ffi/      # Rust FFI library
│                   ├── include/
│                   │   └── fpv_ffi.h
│                   └── lib/
│                       └── Win64/
│                           ├── fpv_ffi.lib
│                           └── fpv_ffi.dll
├── Config/
│   ├── DefaultEngine.ini
│   ├── DefaultInput.ini
│   └── rates.toml                # Flight rate configuration
└── scripts/
    └── build_ffi.ps1             # FFI build automation
```

## Prerequisites

### Required Software

1. **Unreal Engine 5.8.4**
   - Download from Epic Games Launcher
   - Ensure UE 5.8 is installed and associated with `.uproject` files

2. **Visual Studio 2022**
   - Community Edition or higher
   - Workloads required:
     - Desktop development with C++
     - Game development with C++
   - Individual components:
     - Windows 10 SDK (10.0.19041.0 or later)
     - MSVC v143 build tools

3. **Rust (MSVC toolchain)**
   - Install from https://rustup.rs
   - Run: `rustup target add x86_64-pc-windows-msvc`
   - Verify: `rustc --version` and `cargo --version`

4. **Git**
   - For cloning the repository

## Build Instructions

### Step 1: Clone the Repository

```powershell
git clone https://github.com/SentientPlatypus/SentientFPV.git
cd SentientFPV
```

### Step 2: Build the Rust FFI Library

```powershell
cd unreal/SentientFPV/scripts
.\build_ffi.ps1
```

This script will:
- Build `fpv-ffi` for `x86_64-pc-windows-msvc` in release mode
- Generate the C header with `cbindgen`
- Copy `fpv_ffi.h`, `fpv_ffi.lib`, and `fpv_ffi.dll` to the plugin's `ThirdParty` folder

**Output:**
```
Plugins/SentientFlight/Source/ThirdParty/fpv-ffi/
├── include/fpv_ffi.h
└── lib/Win64/
    ├── fpv_ffi.lib
    └── fpv_ffi.dll
```

### Step 3: Generate Unreal Project Files

Right-click `SentientFPV.uproject` and select:
- **"Generate Visual Studio project files"**

Or via command line:
```powershell
cd unreal/SentientFPV
"C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" -projectfiles -project="SentientFPV.uproject" -game -rocket -progress
```

### Step 4: Build the Project

Open `SentientFPV.sln` in Visual Studio 2022:

1. Set build configuration to **"Development Editor"** and platform to **"Win64"**
2. Build the solution: **Build → Build Solution** (or `Ctrl+Shift+B`)

Build targets:
- `SentientFPV` (game module)
- `SentientFlight` (plugin module)

### Step 5: Launch Unreal Editor

- Double-click `SentientFPV.uproject`
- Or launch from Visual Studio: **Debug → Start Without Debugging** (`Ctrl+F5`)

The editor will compile shaders and load the project.

### Step 6: Play the Game

1. In the Unreal Editor, the **FreeFly** map should open by default
2. Click **Play** (or press `Alt+P`)
3. The map will auto-generate on first play:
   - Ground plane
   - Procedural gates (8 by default)
   - Pillars (15 by default)
   - Bando structure (hollow building)

## Flight Controls

### Keyboard Controls (Fallback)

| Key | Action |
|-----|--------|
| `Space` | Throttle up |
| `Left Shift` | Throttle down |
| `W` / `S` | Pitch forward / back |
| `A` / `D` | Roll left / right |
| `Q` / `E` | Yaw left / right |
| `Enter` | Arm / Disarm |
| `R` | Reset drone to spawn |

### Radio Controller Setup (FrSky Taranis)

#### 1. Enable USB Joystick Mode on Taranis

On your Taranis transmitter:
1. Go to `RADIO SETUP`
2. Navigate to `USB Mode`
3. Select **"Joystick"**
4. Connect USB cable to PC

Windows should detect it as a **DirectInput game controller**.

#### 2. Verify Controller in Windows

1. Open **Control Panel → Devices and Printers**
2. Right-click your Taranis → **Game controller settings**
3. Click **Properties** to test sticks and switches

#### 3. Controller Mapping (Default Taranis Profile)

The plugin includes a pre-configured Taranis profile:

| Stick/Switch | Axis | Channel |
|--------------|------|---------|
| Throttle (Left Y) | 2 (LeftZ) | Inverted, range [-1, 1] |
| Roll (Right X) | 0 (LeftStickX) | Normal, centered |
| Pitch (Right Y) | 1 (LeftStickY) | Inverted, centered |
| Yaw (Left X) | 3 (RightStickX) | Normal, centered |
| Arm switch | Button 4 | Toggle |
| Reset switch | Button 5 | Press |

#### 4. Calibration (if needed)

If sticks don't center or have drift:

1. Edit `Config/rates.toml` or create a custom profile
2. Adjust `min`, `center`, `max` values per axis
3. Increase `deadband` for drift (e.g., `0.05`)

Example custom profile:
```toml
device_name = "FrSky Taranis X9D"

[throttle]
axis = 2
inverted = true
min = -0.98
center = -0.98
max = 0.95
deadband = 0.0

[roll]
axis = 0
inverted = false
min = -0.95
center = 0.02
max = 0.97
deadband = 0.03
```

## Configuration

### Flight Rates

Edit `Config/rates.toml` to match your Betaflight rates:

```toml
rate_type = "Betaflight"

[roll]
rc_rate = 100.0   # RC rate
rate = 70.0       # Super rate
expo = 0.0        # Expo

[pitch]
rc_rate = 100.0
rate = 70.0
expo = 0.0

[yaw]
rc_rate = 100.0
rate = 70.0
expo = 0.0
```

**Rate types:**
- `"Betaflight"`: Standard Betaflight rates (default)
- `"Actual"`: Actual rates (direct center/max deg/s)
- `"Quick"`: Quick rates (simplified)

**Example freestyle rates:**
```toml
rate_type = "Betaflight"

[roll]
rc_rate = 180.0
rate = 90.0
expo = 50.0
```

This gives ~1000 deg/s max roll rate.

### Drone Physics

Drone physics are configured in the Rust `fpv-core` crate. The preset **"freestyle_5inch"** is used by default:

- **Mass:** 650g
- **Arm length:** 110mm
- **Thrust-to-weight:** 10:1
- **Motor time constant:** 20ms (ESC lag)
- **PIDs:** Betaflight defaults (P=0.045, I=0.08, D=0.03)

To customize, modify `fpv-ffi` to load from TOML or create a new preset in `fpv-core`.

### Camera Settings

Camera properties are exposed on `AFpvDronePawn`:

- **CameraUptiltDegrees**: FPV camera uptilt (default: 30°)
- **CameraFOV**: Field of view (default: 120°)

Adjust in Blueprint or C++.

### Map Generation

The `AFreeFlyMapGenerator` actor auto-generates the map. Configure in Blueprint or C++:

- `NumGates`: Number of gates (default: 8)
- `NumPillars`: Number of pillars (default: 15)
- `MapRadius`: Spawn radius in cm (default: 10,000 cm = 100m)
- `GateWidth`, `GateHeight`: Gate dimensions
- `PillarHeightMin`, `PillarHeightMax`: Pillar height range

## Coordinate System Conventions

### Rust `fpv-core` (NED variant):

- **X**: Forward
- **Y**: Left
- **Z**: Up (not down, despite "NED" name)

### Unreal Engine 5:

- **X**: Forward
- **Y**: Right
- **Z**: Up

### Conversion (implemented in `FpvDronePawn.cpp`):

```cpp
// Rust → Unreal position (meters → cm, negate Y)
FVector UnrealPos(RustPos.x * 100.0f, -RustPos.y * 100.0f, RustPos.z * 100.0f);

// Rust → Unreal rotation (negate Y component)
FQuat UnrealRot(RustQuat.x, -RustQuat.y, RustQuat.z, RustQuat.w);
```

## Physics Integration

### Fixed Timestep

The Rust simulation runs at a **fixed timestep** (default: 2ms) to ensure deterministic physics, independent of frame rate:

```cpp
void AFpvDronePawn::StepPhysicsSimulation(float DeltaTime)
{
    PhysicsAccumulator += DeltaTime;
    
    while (PhysicsAccumulator >= FixedPhysicsTimestep)
    {
        float Sticks[4] = { ThrottleInput, RollInput, PitchInput, YawInput };
        fpv_quad_step(QuadHandle, FixedPhysicsTimestep, Sticks, Armed, &Result);
        
        ApplySimulationToActor(Result.state);
        
        PhysicsAccumulator -= FixedPhysicsTimestep;
    }
}
```

### Collision Handling

**Unreal owns collision.** The Rust sim provides state; UE sweeps for hits:

```cpp
void AFpvDronePawn::HandleCollision()
{
    FHitResult HitResult;
    bool bHit = GetWorld()->SweepSingleByChannel(
        HitResult, LastPosition, CurrentPosition, ...);
    
    if (bHit)
    {
        if (ImpactSpeed > CrashImpactThreshold)
        {
            DroneState = EFpvDroneState::Crashed;  // Hard crash
        }
        else
        {
            FpvVector3 Impulse = /* bounce */;
            fpv_quad_apply_collision_impulse(QuadHandle, Impulse, ContactPt);
        }
    }
}
```

**Crash threshold:** 500 cm/s (default). Adjust `CrashImpactThreshold` on the pawn.

## On-Screen Display (OSD)

The `AFpvHUD` class renders a minimal OSD:

- **Crosshair** (center)
- **Armed state** (top-left, red when armed)
- **Throttle bar** (left side, vertical)
- **Speed** (top-right, km/h)
- **Motor outputs** (top-right, M1-M4)

Customize in `FpvHUD.cpp` or create a Blueprint HUD.

## Troubleshooting

### Build Errors

#### "Cannot find fpv_ffi.lib"

- Run `scripts/build_ffi.ps1` before building in UE
- Check that `Plugins/SentientFlight/Source/ThirdParty/fpv-ffi/lib/Win64/fpv_ffi.lib` exists

#### "Unresolved external symbol"

- Ensure the Rust library was built for `x86_64-pc-windows-msvc` (not MinGW or other targets)
- Verify `fpv_ffi.lib` matches the architecture (x64)

#### "RawInput module not found"

- RawInput plugin may not be enabled. The input system falls back to keyboard if unavailable.
- For radio support, consider using a dedicated HID library or the Rust `gilrs` FFI approach (see alternatives below).

### Runtime Errors

#### "Failed to create Rust quad simulation"

- Check that `fpv_ffi.dll` is in the same directory as the executable or in `Binaries/Win64/`
- Verify the DLL was copied by the build script

#### Drone not responding to input

- Press `Enter` to arm the drone
- Check that throttle is above idle (move left stick up on Taranis, or hold `Space` on keyboard)
- Verify controller is detected in Windows game controllers

#### Jittery flight / unstable

- Lower the fixed timestep (increase substep frequency): default is 2ms, try 1ms or 0.5ms
- Tune PIDs in the Rust `fpv-core` crate if needed

### Input Issues

#### Taranis not detected

- Ensure USB mode is set to "Joystick" on the Taranis
- Check Windows Device Manager for the controller
- Try unplugging/replugging the USB cable

#### Inverted controls

- Edit `Config/rates.toml` and set `inverted = true` for the affected axis

#### Stick drift

- Increase `deadband` in the axis calibration (e.g., `0.05`)

## Input Approach

The current implementation uses **keyboard fallback by default**, with radio controller support via Unreal's `RawInput` plugin (or similar HID interface).

### Alternative: Rust `fpv-input` via FFI

For a more robust radio solution, the Rust `fpv-input` crate (which uses `gilrs`) can be exposed through the FFI:

**Pros:**
- Cross-platform (Windows, Linux, macOS)
- Handles Taranis and other DirectInput/HID controllers automatically
- Calibration and profiles in Rust (portable across engines)

**Cons:**
- Requires extending the FFI with input polling functions
- Slight overhead for FFI calls per frame

If needed, add FFI functions like:
```c
bool fpv_input_poll(FpvInputHandle* handle, float sticks[4], bool* armed);
```

## Verifying the Build

Since this was developed without running UE5 on the agent VM, the following have been verified:

✅ **Verified:**
- Rust FFI builds successfully for `x86_64-pc-windows-msvc`
- `fpv_ffi.h` header matches the Rust FFI API
- C++ code is syntactically consistent with the header
- Build.cs paths are correct (relative to module directory)
- .uproject, .uplugin, and config files are valid JSON/INI

❓ **Unverified (requires Windows + UE 5.8):**
- UE project loads without errors
- C++ compiles in Visual Studio / UBT
- Rust DLL loads at runtime
- Input system works with Taranis controller
- Collision detection functions correctly
- OSD renders properly
- Map generation produces flyable geometry

## Next Steps

1. **Test on Windows:**
   - Open `SentientFPV.uproject` in UE 5.8.4
   - Fix any compilation errors
   - Press Play and verify the drone spawns

2. **Tune rates:**
   - Fly with keyboard to verify basic physics
   - Connect Taranis and test radio input
   - Adjust rates in `Config/rates.toml` to match your Betaflight profile

3. **Enhance the map:**
   - Add more varied geometry
   - Implement dynamic lighting (sun angle, time of day)
   - Add Lumen GI and volumetric clouds (requires Blueprint setup or C++ actors)

4. **Improve collision:**
   - Add bounce/friction physics
   - Implement prop collision damage
   - Add visual/audio feedback for crashes

5. **Polish OSD:**
   - Create UMG widgets for a nicer HUD
   - Add battery voltage, flight time, artificial horizon, etc.

6. **Multiplayer (optional):**
   - Replicate drone state over network
   - Implement ghost drones for racing

## License

MIT

## Credits

**Author:** Geneustace Wicaksono ([@SentientPlatypus](https://github.com/SentientPlatypus))

**Rust Core:** `fpv-core`, `fpv-rates`, `fpv-ffi` crates in this repository

**UE5 Integration:** This `unreal/` directory
