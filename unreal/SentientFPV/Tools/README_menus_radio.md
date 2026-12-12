# Menus, radio switches, input test

## Flow

Boot goes to the **main menu** over the default map (Alpine, slow camera orbit behind it). `-FpvNoMenu` on the command line skips it.

- **FREE FLY** opens the map picker (every entry of `AFpvDronePawn::MapCycle`; maps that are not built are greyed out and say NOT BUILT).
- **RUN** and **WAR** are COMING SOON tiles (disabled).
- **SETTINGS**: RATES, QUAD, CONTROLS, RADIO, DISPLAY, CLI IMPORT.
- **INPUT TEST**: live sticks, rate command in deg/s per axis, throttle curve output, every raw channel in us (CH1-CH16, arm / reset ranges highlighted), 32 button lights, ARMED / DISARMED + source, arm switch state and the block reason, the active device. Updates every frame.
- **QUIT**.

In flight, **Esc**, **P** (the editor eats Esc in PIE) or gamepad **D-pad Up** opens the pause menu: RESUME, SETTINGS, INPUT TEST, CHANGE MAP, MAIN MENU.
Esc / B / right click goes back one screen; on the pause menu Esc, P and Start resume.
All previous hotkeys still work in flight (1-9, 0, M / N, F6 / F7, R, Enter).

The menu content is laid out for 1080p inside a scale box (scales down, never up) on top of the viewport's DPI scaling, so it does not clip at 1080p / 1440p or in small windows.

## Radio arm / reset (Betaflight style AUX modes)

`Config/radio.toml` is the shipped default; `Saved/Config/SentientFPV/radio.toml` (written by the RADIO tab) overrides it.

```toml
arm_throttle_max = 1050          # us, arming is refused above this throttle
arm   = { channel = 5, min = 1700, max = 2100 }   # level based: armed while the channel is in range
reset = { channel = 6, min = 1700, max = 2100 }   # fires once each time the range is entered
# map_next = { channel = 7, min = 1700, max = 2100 }
# map_prev = { button = 3 }                       # a source is either channel = N or button = N (1-based)
```

Axis -1..1 maps to 1000..2000 us. Channels are the raw axes of the USB joystick (CH5 = fifth axis in the HID report), buttons are the raw buttons, independent of any SDL mapping and of the stick mapping.

Arming follows Betaflight: refused while the throttle is above `arm_throttle_max` (HUD: ARM BLOCKED: THROTTLE) and a switch that is already on at start, after a crash, after a reset or after a keyboard / pad disarm has to go off first (HUD: ARM BLOCKED: FLIP ARM SWITCH OFF FIRST). Menus observe the radio only; closing a menu with the switch up needs one off-on cycle.

## RADIO tab

Live bars (us) for every axis, button lights, device name. For each of ARM / RESET / MAP NEXT / MAP PREV pick SOURCE (OFF / CHANNEL / BUTTON), the number and the FROM / TO range, or press **DETECT** and flip the switch off, then to the position you want and hold it for a moment (or press a button). Changes apply and save immediately. A channel only appears once it has moved since the game started.
