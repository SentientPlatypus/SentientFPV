use gilrs::ev::AxisOrBtn;
use gilrs::{Axis, Button, EventType, Gamepad, GamepadId, Gilrs};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;

pub mod radio;
#[cfg(windows)]
mod wgi_raw;
pub use radio::{
    ArmBlock, ArmCommand, ArmLogic, AuxSource, AuxSwitch, RadioConfig, RawChannels, RisingEdge, MAX_AXES, MAX_BUTTONS,
};

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub struct AxisMapping {
    pub axis: usize,
    pub inverted: bool,
    pub min: f32,
    pub center: f32,
    pub max: f32,
    pub deadband: f32,
}

impl Default for AxisMapping {
    fn default() -> Self {
        Self {
            axis: 0,
            inverted: false,
            min: -1.0,
            center: 0.0,
            max: 1.0,
            deadband: 0.02,
        }
    }
}

impl AxisMapping {
    pub fn apply(&self, raw: f32) -> f32 {
        let raw = if self.inverted { -raw } else { raw };
        
        let normalized = if (self.center - self.min).abs() < 0.001 {
            (raw - self.min) / (self.max - self.min) * 2.0 - 1.0
        } else if raw < self.center {
            (raw - self.center) / (self.center - self.min)
        } else {
            (raw - self.center) / (self.max - self.center)
        };
        
        if normalized.abs() < self.deadband {
            0.0
        } else {
            let sign = normalized.signum();
            let abs_val = (normalized.abs() - self.deadband) / (1.0 - self.deadband);
            sign * abs_val.clamp(0.0, 1.0)
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct InputProfile {
    pub device_name: String,
    pub throttle: AxisMapping,
    pub roll: AxisMapping,
    pub pitch: AxisMapping,
    pub yaw: AxisMapping,
    pub arm_button: usize,
    pub mode_button: usize,
}

impl Default for InputProfile {
    fn default() -> Self {
        Self {
            device_name: "Default".to_string(),
            throttle: AxisMapping { axis: 2, inverted: true, ..Default::default() },
            roll: AxisMapping { axis: 0, inverted: false, ..Default::default() },
            pitch: AxisMapping { axis: 1, inverted: true, ..Default::default() },
            yaw: AxisMapping { axis: 3, inverted: false, ..Default::default() },
            arm_button: 0,
            mode_button: 1,
        }
    }
}

impl InputProfile {
    pub fn taranis_usb() -> Self {
        Self {
            device_name: "FrSky Taranis".to_string(),
            throttle: AxisMapping {
                axis: if cfg!(windows) { 3 } else { 2 },
                // WGI reports throttle up as +1 (evdev reports it as -1).
                inverted: !cfg!(windows),
                min: -1.0,
                center: -1.0,
                max: 1.0,
                deadband: 0.0,
            },
            roll: AxisMapping {
                axis: 0,
                inverted: false,
                min: -1.0,
                center: 0.0,
                max: 1.0,
                deadband: 0.02,
            },
            pitch: AxisMapping {
                axis: 1,
                inverted: !cfg!(windows),
                min: -1.0,
                center: 0.0,
                max: 1.0,
                deadband: 0.02,
            },
            yaw: AxisMapping {
                axis: if cfg!(windows) { 6 } else { 3 },
                inverted: false,
                min: -1.0,
                // WGI trigger rests at ~0.44, i.e. -0.12 after rescaling to -1..1.
                center: if cfg!(windows) { -0.12 } else { 0.0 },
                max: 1.0,
                deadband: if cfg!(windows) { 0.03 } else { 0.02 },
            },
            arm_button: 4,
            mode_button: 5,
        }
    }
    
    pub fn from_toml(toml_str: &str) -> Result<Self, toml::de::Error> {
        toml::from_str(toml_str)
    }
    
    pub fn to_toml(&self) -> Result<String, toml::ser::Error> {
        toml::to_string_pretty(self)
    }
}

/// Kind of device currently driving the sticks.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DeviceKind {
    None,
    /// RC transmitter / generic joystick (Taranis, EdgeTX, OpenTX, ...).
    Radio,
    /// Standard gamepad (Xbox / XInput, PlayStation, ...).
    Gamepad,
}

impl DeviceKind {
    pub fn as_u32(self) -> u32 {
        match self {
            DeviceKind::None => 0,
            DeviceKind::Radio => 1,
            DeviceKind::Gamepad => 2,
        }
    }
}

/// Button edges latched since the last `take_events` call.
pub const EVENT_ARM: u32 = 1;
pub const EVENT_RESET: u32 = 2;
pub const EVENT_MAP_NEXT: u32 = 4;
pub const EVENT_MAP_PREV: u32 = 8;
/// Radio arm switch entered its range and arming is allowed: arm now (level-based, not a toggle).
pub const EVENT_ARM_ON: u32 = 16;
/// Radio arm switch left its range: disarm.
pub const EVENT_ARM_OFF: u32 = 32;

const RADIO_KEYWORDS: [&str; 5] = ["taranis", "frsky", "edgetx", "opentx", "radiomaster"];
const GAMEPAD_KEYWORDS: [&str; 11] = [
    "xbox", "xinput", "gamepad", "dualshock", "dualsense", "playstation", "wireless controller",
    "pro controller", "8bitdo", "stadia", "joy-con",
];

/// Decide what a connected device is from its name.
/// `driver_gamepad` is true when the OS reports it as a standard gamepad (Windows WGI gamepad
/// class, i.e. the gilrs uuid is nil). Radios are always checked first so a Taranis can never be
/// mistaken for a gamepad.
pub fn classify_device(name: &str, driver_gamepad: bool) -> (DeviceKind, &'static str) {
    let lower = name.to_lowercase();
    if RADIO_KEYWORDS.iter().any(|k| lower.contains(k)) {
        return (DeviceKind::Radio, "Taranis");
    }
    if driver_gamepad || GAMEPAD_KEYWORDS.iter().any(|k| lower.contains(k)) {
        return (DeviceKind::Gamepad, "Gamepad");
    }
    (DeviceKind::Radio, "Default")
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum ThrottleMode {
    /// Throttle stick across its full travel: down = 0%, centre = 50%, up = 100%.
    Stick,
    /// Right trigger = throttle 0..100%.
    Triggers,
}

/// Raw (already gilrs-normalised) gamepad state: sticks -1..1 with up/right positive,
/// triggers 0..1.
#[derive(Debug, Clone, Copy, Default)]
pub struct GamepadRaw {
    pub left_x: f32,
    pub left_y: f32,
    pub right_x: f32,
    pub right_y: f32,
    pub left_trigger: f32,
    pub right_trigger: f32,
}

/// Radial deadzone: zero inside `dz`, rescaled so the output ramps from 0 at the edge of the
/// deadzone to 1 at full deflection, direction preserved. Output is clamped per axis.
pub fn radial_deadzone(x: f32, y: f32, dz: f32) -> (f32, f32) {
    let dz = dz.clamp(0.0, 0.95);
    let mag = (x * x + y * y).sqrt();
    if mag <= dz || mag <= f32::EPSILON {
        return (0.0, 0.0);
    }
    let scale = (mag - dz) / (1.0 - dz) / mag;
    ((x * scale).clamp(-1.0, 1.0), (y * scale).clamp(-1.0, 1.0))
}

/// Axial deadzone on one axis: zero inside `dz`, rescaled to reach 1 at full deflection.
pub fn axial_deadzone(v: f32, dz: f32) -> f32 {
    let dz = dz.clamp(0.0, 0.95);
    let a = v.abs();
    if a <= dz {
        0.0
    } else {
        (v.signum() * (a - dz) / (1.0 - dz)).clamp(-1.0, 1.0)
    }
}

/// Gamepad mapping. Defaults: Mode 2 (left stick Y = throttle, X = yaw; right stick = pitch/roll),
/// throttle across the full stick range. No expo here: Betaflight rates shape the response.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct GamepadProfile {
    pub device_name: String,
    pub throttle_mode: ThrottleMode,
    /// 2 = left Y throttle / left X yaw / right = pitch+roll. 1 = left Y pitch / left X yaw /
    /// right Y throttle / right X roll.
    pub stick_mode: u8,
    pub deadzone: f32,
    pub trigger_deadzone: f32,
    /// Extra axial deadzone on the axis that shares the throttle stick (yaw in Mode 2, roll in
    /// Mode 1). Thumbs drift sideways while pushing throttle, which otherwise leaks into yaw.
    pub throttle_stick_cross_deadzone: f32,
    pub invert_throttle: bool,
    pub invert_roll: bool,
    pub invert_pitch: bool,
    pub invert_yaw: bool,
}

impl Default for GamepadProfile {
    fn default() -> Self {
        Self {
            device_name: "Gamepad".to_string(),
            throttle_mode: ThrottleMode::Stick,
            stick_mode: 2,
            deadzone: 0.05,
            trigger_deadzone: 0.02,
            throttle_stick_cross_deadzone: 0.18,
            invert_throttle: false,
            invert_roll: false,
            invert_pitch: false,
            invert_yaw: false,
        }
    }
}

impl GamepadProfile {
    pub fn from_toml(toml_str: &str) -> Result<Self, toml::de::Error> {
        toml::from_str(toml_str)
    }

    pub fn to_toml(&self) -> Result<String, toml::ser::Error> {
        toml::to_string_pretty(self)
    }

    /// Returns `[throttle 0..1, roll, pitch, yaw]` (roll right +, pitch forward +, yaw right +).
    pub fn map_sticks(&self, raw: &GamepadRaw) -> [f32; 4] {
        let (lx, ly) = radial_deadzone(raw.left_x, raw.left_y, self.deadzone);
        let (rx, ry) = radial_deadzone(raw.right_x, raw.right_y, self.deadzone);

        let (mut yaw, pitch, mut roll, thr_axis) = if self.stick_mode == 1 {
            (lx, ly, rx, ry)
        } else {
            (lx, ry, rx, ly)
        };
        if self.throttle_mode == ThrottleMode::Stick {
            let dz = self.throttle_stick_cross_deadzone;
            if self.stick_mode == 1 {
                roll = axial_deadzone(roll, dz);
            } else {
                yaw = axial_deadzone(yaw, dz);
            }
        }

        let throttle = match self.throttle_mode {
            ThrottleMode::Stick => {
                let a = if self.invert_throttle { -thr_axis } else { thr_axis };
                (a + 1.0) * 0.5
            }
            ThrottleMode::Triggers => {
                let tdz = self.trigger_deadzone.clamp(0.0, 0.95);
                let t = raw.right_trigger.clamp(0.0, 1.0);
                if t <= tdz { 0.0 } else { (t - tdz) / (1.0 - tdz) }
            }
        };

        let sgn = |inv: bool, v: f32| if inv { -v } else { v };
        [
            throttle.clamp(0.0, 1.0),
            sgn(self.invert_roll, roll).clamp(-1.0, 1.0),
            sgn(self.invert_pitch, pitch).clamp(-1.0, 1.0),
            sgn(self.invert_yaw, yaw).clamp(-1.0, 1.0),
        ]
    }
}

#[derive(Debug, Clone, Copy, Default)]
struct ButtonEdges {
    arm: bool,
    reset: bool,
    map_next: bool,
    map_prev: bool,
}

#[derive(Debug, Clone, Copy)]
pub struct InputState {
    pub sticks: [f32; 4],
    pub armed: bool,
    pub mode: usize,
}

impl Default for InputState {
    fn default() -> Self {
        Self {
            sticks: [0.0; 4],
            armed: false,
            mode: 0,
        }
    }
}

pub struct InputManager {
    gilrs: Gilrs,
    profiles: HashMap<String, InputProfile>,
    active_profile: Option<String>,
    state: InputState,
    arm_toggle: bool,
    mode_toggle: bool,
    gamepad_profile: GamepadProfile,
    /// True once `detect_controller` ran: the active device follows hot-plug.
    auto_detect: bool,
    active_id: Option<GamepadId>,
    active_kind: DeviceKind,
    prev_buttons: ButtonEdges,
    pending_events: u32,
    needs_prime: bool,
    radio_cfg: RadioConfig,
    arm_logic: ArmLogic,
    reset_edge: RisingEdge,
    next_edge: RisingEdge,
    prev_edge: RisingEdge,
    raw: RawChannels,
    /// While a menu is open the radio is only observed: no arm/reset/map events are produced and the
    /// arm state machine is not advanced.
    ui_mode: bool,
    aux: AuxStatus,
    active_name: String,
    /// Windows: direct HID reader for the active radio (all axes / buttons from frame one).
    #[cfg(windows)]
    wgi: Option<wgi_raw::WgiRadio>,
    #[cfg(windows)]
    wgi_retry: u32,
    /// What the direct reader / gilrs says the device declares, for logs and the input test.
    hid_summary: String,
}

/// Result of the last AUX evaluation, for the HUD and the RADIO tab.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AuxStatus {
    pub arm_switch_on: bool,
    pub arm_block: ArmBlock,
    pub throttle_us: f32,
    pub reset_active: bool,
    pub map_next_active: bool,
    pub map_prev_active: bool,
}

impl Default for AuxStatus {
    fn default() -> Self {
        Self {
            arm_switch_on: false,
            arm_block: ArmBlock::None,
            throttle_us: 1000.0,
            reset_active: false,
            map_next_active: false,
            map_prev_active: false,
        }
    }
}

/// Everything the RADIO tab / input test shows about the active device.
#[derive(Debug, Clone)]
pub struct RadioSnapshot {
    pub device_name: String,
    pub device_kind: DeviceKind,
    pub raw: RawChannels,
    pub status: AuxStatus,
    pub sticks: [f32; 4],
}

impl InputManager {
    pub fn new() -> Result<Self, String> {
        let gilrs = Gilrs::new().map_err(|e| format!("Failed to initialize gilrs: {}", e))?;
        
        let mut profiles = HashMap::new();
        // On Windows (WGI) an unrecognised joystick is almost always an RC radio in AETR order,
        // and the evdev-style default axes don't exist there, so reuse the Taranis WGI mapping.
        let default_profile = if cfg!(windows) {
            InputProfile { device_name: "Default".to_string(), ..InputProfile::taranis_usb() }
        } else {
            InputProfile::default()
        };
        profiles.insert("Default".to_string(), default_profile);
        profiles.insert("Taranis".to_string(), InputProfile::taranis_usb());
        
        Ok(Self {
            gilrs,
            profiles,
            active_profile: None,
            state: InputState::default(),
            arm_toggle: false,
            mode_toggle: false,
            gamepad_profile: GamepadProfile::default(),
            auto_detect: false,
            active_id: None,
            active_kind: DeviceKind::None,
            prev_buttons: ButtonEdges::default(),
            pending_events: 0,
            needs_prime: false,
            radio_cfg: RadioConfig::default(),
            arm_logic: ArmLogic::default(),
            reset_edge: RisingEdge::default(),
            next_edge: RisingEdge::default(),
            prev_edge: RisingEdge::default(),
            raw: RawChannels::default(),
            ui_mode: false,
            aux: AuxStatus::default(),
            active_name: String::new(),
            #[cfg(windows)]
            wgi: None,
            #[cfg(windows)]
            wgi_retry: 0,
            hid_summary: String::new(),
        })
    }
    
    pub fn add_profile(&mut self, name: String, profile: InputProfile) {
        self.profiles.insert(name, profile);
    }
    
    pub fn load_profile(&mut self, name: &str) -> Result<(), String> {
        if self.profiles.contains_key(name) {
            self.active_profile = Some(name.to_string());
            // Explicit radio profile: behave as before (first connected device, no hot-plug).
            self.auto_detect = false;
            self.active_id = None;
            self.active_kind = DeviceKind::Radio;
            Ok(())
        } else {
            Err(format!("Profile '{}' not found", name))
        }
    }
    
    /// Pick the device to fly with and enable hot-plug re-detection.
    /// Priority: radio (Taranis/EdgeTX/OpenTX/...) > gamepad (Xbox/XInput/...) > any other joystick.
    pub fn detect_controller(&mut self) -> Option<String> {
        self.auto_detect = true;
        self.select_device()
    }

    fn select_device(&mut self) -> Option<String> {
        let mut radio: Option<GamepadId> = None;
        let mut pad: Option<GamepadId> = None;
        let mut generic: Option<GamepadId> = None;
        for (id, gp) in self.gilrs.gamepads() {
            if !gp.is_connected() {
                continue;
            }
            // WGI may report a generic name, so also recognise the OpenTX/EdgeTX USB joystick by VID:PID.
            let known_radio = gp.vendor_id() == Some(0x0483) && gp.product_id() == Some(0x5710);
            let class = if known_radio {
                (DeviceKind::Radio, "Taranis")
            } else {
                classify_device(gp.name(), gp.uuid() == [0u8; 16])
            };
            match class {
                (DeviceKind::Radio, "Taranis") => radio = radio.or(Some(id)),
                (DeviceKind::Gamepad, _) => pad = pad.or(Some(id)),
                (DeviceKind::Radio, _) => generic = generic.or(Some(id)),
                _ => {}
            }
        }

        let (id, kind, profile) = if let Some(id) = radio {
            (id, DeviceKind::Radio, "Taranis")
        } else if let Some(id) = pad {
            (id, DeviceKind::Gamepad, "Gamepad")
        } else if let Some(id) = generic {
            (id, DeviceKind::Radio, "Default")
        } else {
            self.active_id = None;
            self.active_kind = DeviceKind::None;
            self.active_profile = None;
            self.state.sticks = [0.0; 4];
            self.raw = RawChannels::default();
            self.aux = AuxStatus::default();
            self.active_name.clear();
            self.hid_summary.clear();
            #[cfg(windows)]
            {
                self.wgi = None;
                self.wgi_retry = 0;
            }
            return None;
        };

        if self.active_id != Some(id) || self.active_kind != kind {
            self.needs_prime = true;
            self.arm_toggle = false;
            self.mode_toggle = false;
            self.arm_logic = ArmLogic::default();
            self.raw = RawChannels::default();
            self.aux = AuxStatus::default();
            self.active_name = self.gilrs.gamepad(id).name().to_string();
            self.hid_summary.clear();
            #[cfg(windows)]
            {
                self.wgi = None;
                self.wgi_retry = 0;
            }
        }
        self.active_id = Some(id);
        self.active_kind = kind;
        self.active_profile = Some(profile.to_string());
        Some(profile.to_string())
    }

    /// The radio stick profile in use (the active one, else the Taranis default).
    pub fn radio_profile(&self) -> &InputProfile {
        self.active_profile
            .as_ref()
            .and_then(|n| self.profiles.get(n))
            .filter(|_| self.active_kind == DeviceKind::Radio)
            .or_else(|| self.profiles.get("Taranis"))
            .expect("built-in Taranis profile")
    }

    pub fn set_gamepad_profile(&mut self, profile: GamepadProfile) {
        self.gamepad_profile = profile;
    }

    pub fn gamepad_profile(&self) -> &GamepadProfile {
        &self.gamepad_profile
    }

    pub fn device_kind(&self) -> DeviceKind {
        self.active_kind
    }

    /// Button edges (EVENT_* bits) since the last call: gamepad buttons, and the radio's AUX modes
    /// (EVENT_ARM_ON / EVENT_ARM_OFF / EVENT_RESET / EVENT_MAP_*).
    pub fn take_events(&mut self) -> u32 {
        std::mem::take(&mut self.pending_events)
    }

    pub fn set_radio_config(&mut self, cfg: RadioConfig) {
        self.radio_cfg = cfg;
    }

    pub fn radio_config(&self) -> &RadioConfig {
        &self.radio_cfg
    }

    /// The game's real armed state (keyboard / pad arm, crash, reset), so the arm switch logic can
    /// require a cycle after the quad was disarmed behind its back.
    pub fn notify_armed(&mut self, armed: bool) {
        self.arm_logic.notify_armed(armed);
    }

    /// Menu open: observe only (no events, arm state machine frozen).
    pub fn set_ui_mode(&mut self, ui: bool) {
        self.ui_mode = ui;
        if !ui {
            self.pending_events = 0;
        }
    }

    /// What the radio declares ("WGI HID 0483:5710: 8 axes / 24 buttons / 0 hats") or how it is read.
    pub fn hid_summary(&self) -> &str {
        &self.hid_summary
    }

    pub fn active_device_name(&self) -> &str {
        &self.active_name
    }

    pub fn radio_snapshot(&self) -> RadioSnapshot {
        RadioSnapshot {
            device_name: self.active_name.clone(),
            device_kind: self.active_kind,
            raw: self.raw,
            status: self.aux,
            sticks: self.state.sticks,
        }
    }

    /// Evaluate the AUX modes against `raw`. `throttle` is the mapped throttle 0..1.
    fn update_aux(&mut self, throttle: f32) {
        let cfg = self.radio_cfg;
        let throttle_us = 1000.0 + throttle.clamp(0.0, 1.0) * 1000.0;
        let switch_on = cfg.arm.is_active(&self.raw);
        let reset_on = cfg.reset.is_active(&self.raw);
        let next_on = cfg.map_next.is_active(&self.raw);
        let prev_on = cfg.map_prev.is_active(&self.raw);

        if self.needs_prime {
            // Don't fire edges for switches already held when the device was selected.
            self.reset_edge.prime(reset_on);
            self.next_edge.prime(next_on);
            self.prev_edge.prime(prev_on);
            self.needs_prime = false;
        }

        let block;
        if self.ui_mode {
            // Dry run on a copy so the real state machine is untouched while a menu is open.
            let mut dry = self.arm_logic;
            dry.update(switch_on, throttle_us, cfg.arm_throttle_max);
            block = dry.block();
            self.reset_edge.prime(reset_on);
            self.next_edge.prime(next_on);
            self.prev_edge.prime(prev_on);
        } else {
            match self.arm_logic.update(switch_on, throttle_us, cfg.arm_throttle_max) {
                ArmCommand::Arm => self.pending_events |= EVENT_ARM_ON,
                ArmCommand::Disarm => self.pending_events |= EVENT_ARM_OFF,
                ArmCommand::None => {}
            }
            block = self.arm_logic.block();
            if self.reset_edge.update(reset_on) {
                self.pending_events |= EVENT_RESET;
            }
            if self.next_edge.update(next_on) {
                self.pending_events |= EVENT_MAP_NEXT;
            }
            if self.prev_edge.update(prev_on) {
                self.pending_events |= EVENT_MAP_PREV;
            }
        }

        self.aux = AuxStatus {
            arm_switch_on: switch_on,
            arm_block: block,
            throttle_us,
            reset_active: reset_on,
            map_next_active: next_on,
            map_prev_active: prev_on,
        };
    }

    fn pick<'a>(gilrs: &'a Gilrs, id: Option<GamepadId>) -> Option<Gamepad<'a>> {
        match id {
            Some(id) => {
                let gp = gilrs.gamepad(id);
                if gp.is_connected() { Some(gp) } else { None }
            }
            None => gilrs.gamepads().next().map(|(_, gp)| gp),
        }
    }

    pub fn update(&mut self) -> InputState {
        let mut topology_changed = false;
        while let Some(event) = self.gilrs.next_event() {
            if matches!(event.event, EventType::Connected | EventType::Disconnected) {
                topology_changed = true;
            }
        }

        if self.auto_detect {
            let lost = match self.active_id {
                Some(id) => !self.gilrs.gamepad(id).is_connected(),
                None => self.has_controller(),
            };
            if topology_changed || lost {
                self.select_device();
            }
        }

        if self.active_kind == DeviceKind::Gamepad {
            self.update_gamepad();
        } else {
            self.update_radio();
        }
        self.state
    }

    fn update_gamepad(&mut self) {
        let (raw, edges) = match Self::pick(&self.gilrs, self.active_id) {
            Some(gp) => (read_gamepad_raw(&gp), read_gamepad_buttons(&gp)),
            None => return,
        };

        let sticks = self.gamepad_profile.map_sticks(&raw);
        if let Some(gp) = Self::pick(&self.gilrs, self.active_id) {
            self.raw = read_raw_channels(&gp);
        }
        self.aux = AuxStatus { throttle_us: 1000.0 + sticks[0] * 1000.0, ..AuxStatus::default() };

        if self.needs_prime {
            // Don't fire edges for buttons already held when the device was selected.
            self.prev_buttons = edges;
            self.needs_prime = false;
        }
        let prev = self.prev_buttons;
        if edges.arm && !prev.arm {
            self.pending_events |= EVENT_ARM;
            self.state.armed = !self.state.armed;
        }
        if edges.reset && !prev.reset {
            self.pending_events |= EVENT_RESET;
        }
        if edges.map_next && !prev.map_next {
            self.pending_events |= EVENT_MAP_NEXT;
        }
        if edges.map_prev && !prev.map_prev {
            self.pending_events |= EVENT_MAP_PREV;
        }
        self.prev_buttons = edges;
        self.state.sticks = sticks;
    }

    fn update_radio(&mut self) {
        let profile_name = self.active_profile.clone();
        if let Some(name) = profile_name {
            if let Some(profile) = self.profiles.get(&name).cloned() {
                if let Some(gamepad) = Self::pick(&self.gilrs, self.active_id) {
                    let throttle_raw = self.read_axis(&gamepad, profile.throttle.axis);
                    let throttle = profile.throttle.apply(throttle_raw);
                    let throttle_normalized = (throttle + 1.0) * 0.5;
                    
                    let roll_raw = self.read_axis(&gamepad, profile.roll.axis);
                    let roll = profile.roll.apply(roll_raw);
                    
                    let pitch_raw = self.read_axis(&gamepad, profile.pitch.axis);
                    let pitch = profile.pitch.apply(pitch_raw);
                    
                    let yaw_raw = self.read_axis(&gamepad, profile.yaw.axis);
                    let yaw = profile.yaw.apply(yaw_raw);
                    
                    let arm_pressed = self.read_button(&gamepad, profile.arm_button);
                    let armed = if arm_pressed && !self.arm_toggle {
                        self.arm_toggle = true;
                        !self.state.armed
                    } else {
                        if !arm_pressed {
                            self.arm_toggle = false;
                        }
                        self.state.armed
                    };
                    
                    let mode_pressed = self.read_button(&gamepad, profile.mode_button);
                    let mode = if mode_pressed && !self.mode_toggle {
                        self.mode_toggle = true;
                        (self.state.mode + 1) % 3
                    } else {
                        if !mode_pressed {
                            self.mode_toggle = false;
                        }
                        self.state.mode
                    };
                    
                    self.raw = Self::read_channels(
                        &gamepad,
                        #[cfg(windows)]
                        &mut self.wgi,
                        #[cfg(windows)]
                        &mut self.wgi_retry,
                        &mut self.hid_summary,
                    );
                    self.state = InputState {
                        sticks: [throttle_normalized, roll, pitch, yaw],
                        armed,
                        mode,
                    };
                    self.update_aux(throttle_normalized);
                }
            }
        }
    }

    /// Every channel the device reports. On Windows the radio's HID report is read directly (all axes,
    /// buttons and hats, current values from the first frame); anywhere else, or if that fails, from
    /// what gilrs has seen move.
    fn read_channels(
        gp: &Gamepad,
        #[cfg(windows)] wgi: &mut Option<wgi_raw::WgiRadio>,
        #[cfg(windows)] wgi_retry: &mut u32,
        hid_summary: &mut String,
    ) -> RawChannels {
        #[cfg(windows)]
        {
            if wgi.is_none() {
                if *wgi_retry > 0 {
                    *wgi_retry -= 1;
                } else if let (Some(v), Some(p)) = (gp.vendor_id(), gp.product_id()) {
                    *wgi = wgi_raw::WgiRadio::open(v, p);
                    if let Some(w) = wgi.as_ref() {
                        *hid_summary = w.describe();
                    } else {
                        *wgi_retry = 120;
                    }
                }
            }
            if let Some(w) = wgi.as_mut() {
                match w.read() {
                    Some(raw) => return raw,
                    None => {
                        *wgi = None;
                        *wgi_retry = 30;
                    }
                }
            }
        }
        if hid_summary.is_empty() {
            *hid_summary = "gilrs (channels appear once they move)".to_string();
        }
        read_raw_channels(gp)
    }

    fn read_axis(&self, gamepad: &Gamepad, axis: usize) -> f32 {
        // WGI exposes the fourth USB joystick axis as an analog trigger.
        #[cfg(windows)]
        if axis == 6 {
            return gamepad.button_data(Button::LeftTrigger2)
                .map(|data| data.value() * 2.0 - 1.0)
                .unwrap_or(0.0);
        }

        let axis_code = match axis {
            0 => Axis::LeftStickX,
            1 => Axis::LeftStickY,
            2 => Axis::LeftZ,
            3 => Axis::RightStickX,
            4 => Axis::RightStickY,
            5 => Axis::RightZ,
            _ => return 0.0,
        };
        
        gamepad.axis_data(axis_code)
            .map(|data| data.value())
            .unwrap_or(0.0)
    }
    
    fn read_button(&self, gamepad: &Gamepad, button: usize) -> bool {
        let button_code = match button {
            0 => Button::South,
            1 => Button::East,
            2 => Button::North,
            3 => Button::West,
            4 => Button::LeftTrigger,
            5 => Button::RightTrigger,
            6 => Button::LeftTrigger2,
            7 => Button::RightTrigger2,
            _ => return false,
        };
        
        gamepad.is_pressed(button_code)
    }
    
    pub fn get_state(&self) -> InputState {
        self.state
    }
    
    pub fn has_controller(&self) -> bool {
        self.gilrs.gamepads().count() > 0
    }
    
    pub fn list_devices(&self) -> Vec<String> {
        self.gilrs.gamepads()
            .map(|(_id, gamepad)| gamepad.name().to_string())
            .collect()
    }

    /// Same sticks as a physical gamepad would produce with the active gamepad profile.
    pub fn map_gamepad_raw(&self, raw: &GamepadRaw) -> [f32; 4] {
        self.gamepad_profile.map_sticks(raw)
    }

    /// `"<name> (radio|gamepad)"` for each connected gilrs device, for host-side logging.
    pub fn describe_devices(&self) -> Vec<String> {
        self.gilrs
            .gamepads()
            .map(|(_id, gamepad)| {
                let (kind, _) = classify_device(gamepad.name(), gamepad.uuid() == [0u8; 16]);
                let kind_s = match kind {
                    DeviceKind::Radio => "radio",
                    DeviceKind::Gamepad => "gamepad",
                    DeviceKind::None => "none",
                };
                #[cfg(windows)]
                {
                    if let (Some(v), Some(p)) = (gamepad.vendor_id(), gamepad.product_id()) {
                        if let Some(w) = wgi_raw::WgiRadio::open(v, p) {
                            return format!("{} ({}) {}", gamepad.name(), kind_s, w.describe());
                        }
                    }
                }
                format!("{} ({})", gamepad.name(), kind_s)
            })
            .collect()
    }
    
    pub fn calibrate_axis(&mut self, axis_name: &str, raw_values: Vec<f32>) -> Result<(), String> {
        if raw_values.is_empty() {
            return Err("No values provided for calibration".to_string());
        }
        
        let min = raw_values.iter().copied().fold(f32::INFINITY, f32::min);
        let max = raw_values.iter().copied().fold(f32::NEG_INFINITY, f32::max);
        let center = raw_values.iter().sum::<f32>() / raw_values.len() as f32;
        
        let profile_name = self.active_profile.as_ref()
            .ok_or("No active profile")?
            .clone();
        
        let profile = self.profiles.get_mut(&profile_name)
            .ok_or("Active profile not found")?;
        
        let mapping = match axis_name {
            "throttle" => &mut profile.throttle,
            "roll" => &mut profile.roll,
            "pitch" => &mut profile.pitch,
            "yaw" => &mut profile.yaw,
            _ => return Err(format!("Unknown axis: {}", axis_name)),
        };
        
        mapping.min = min;
        mapping.max = max;
        mapping.center = center;
        
        Ok(())
    }
}

/// Every axis / button the device reported, by native index and independent of any stick mapping
/// (so AUX switches work whatever gilrs calls them). Elements that never moved since connect are
/// not known to gilrs and stay "unseen".
fn read_raw_channels(gp: &Gamepad) -> RawChannels {
    use radio::{decode_native, NativeElement};
    let mut raw = RawChannels::default();
    let state = gp.state();
    // gilrs negates axes it maps to a stick Y (or D-pad Y) on Windows / Linux / macOS. Undo that so
    // every channel reads straight from the radio's HID report: CH1 = HID axis 1, 1000..2000 us.
    let undo_y = |code: gilrs::ev::Code, value: f32| -> f32 {
        let reversed = cfg!(any(windows, target_os = "linux", target_os = "macos"));
        match gp.axis_or_btn_name(code) {
            Some(AxisOrBtn::Axis(Axis::LeftStickY | Axis::RightStickY | Axis::DPadY)) if reversed => -value,
            _ => value,
        }
    };
    // Every native code gilrs tracks is read, mapped or not: plain axes, hat switches, and axes that
    // gilrs' default mapping turned into trigger buttons (CH4/CH5/CH7/CH8 of an 8-axis radio on WGI).
    for (code, data) in state.axes() {
        match decode_native(code.into_u32()) {
            Some(NativeElement::Axis(i)) => raw.set_axis(i, undo_y(code, data.value())),
            // A hat shows as two axes; park them at the top so they never shadow a real channel.
            Some(NativeElement::Switch(i)) => raw.set_axis(14 + i.min(1), undo_y(code, data.value())),
            Some(NativeElement::Button(i)) => raw.set_button(i, data.value() > 0.5),
            None => {}
        }
    }
    for (code, data) in state.buttons() {
        match decode_native(code.into_u32()) {
            Some(NativeElement::Button(i)) => raw.set_button(i, data.is_pressed()),
            // An axis that an SDL mapping turned into a button: value is 0..1 across its travel.
            Some(NativeElement::Axis(i)) => raw.set_axis(i, data.value() * 2.0 - 1.0),
            _ => {}
        }
    }
    raw
}

fn read_gamepad_raw(gp: &Gamepad) -> GamepadRaw {
    let trigger = |b: Button| gp.button_data(b).map(|d| d.value()).unwrap_or(0.0);
    GamepadRaw {
        left_x: gp.value(Axis::LeftStickX),
        left_y: gp.value(Axis::LeftStickY),
        right_x: gp.value(Axis::RightStickX),
        right_y: gp.value(Axis::RightStickY),
        left_trigger: trigger(Button::LeftTrigger2),
        right_trigger: trigger(Button::RightTrigger2),
    }
}

/// A = arm toggle, Start = arm toggle, B = reset, Back/View = reset,
/// D-pad right / Y = next map, D-pad left = previous map.
fn read_gamepad_buttons(gp: &Gamepad) -> ButtonEdges {
    ButtonEdges {
        arm: gp.is_pressed(Button::South) || gp.is_pressed(Button::Start),
        reset: gp.is_pressed(Button::East) || gp.is_pressed(Button::Select),
        map_next: gp.is_pressed(Button::DPadRight) || gp.is_pressed(Button::North),
        map_prev: gp.is_pressed(Button::DPadLeft),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    
    #[test]
    fn test_axis_mapping() {
        let mapping = AxisMapping {
            axis: 0,
            inverted: false,
            min: -1.0,
            center: 0.0,
            max: 1.0,
            deadband: 0.05,
        };
        
        assert_eq!(mapping.apply(0.0), 0.0);
        assert_eq!(mapping.apply(0.03), 0.0);
        assert!((mapping.apply(1.0) - 1.0).abs() < 0.01);
        assert!((mapping.apply(-1.0) + 1.0).abs() < 0.01);
    }
    
    #[test]
    fn test_inverted_axis() {
        let mapping = AxisMapping {
            axis: 0,
            inverted: true,
            min: -1.0,
            center: 0.0,
            max: 1.0,
            deadband: 0.0,
        };
        
        assert!((mapping.apply(1.0) + 1.0).abs() < 0.01);
        assert!((mapping.apply(-1.0) - 1.0).abs() < 0.01);
    }
    
    #[test]
    fn test_throttle_mapping() {
        let mapping = AxisMapping {
            axis: 2,
            inverted: true,
            min: -1.0,
            center: -1.0,
            max: 1.0,
            deadband: 0.0,
        };
        
        let normalized = mapping.apply(-1.0);
        assert!((normalized - 1.0).abs() < 0.01, "Min throttle stick with invert should give max output");
        
        let normalized = mapping.apply(1.0);
        assert!((normalized + 1.0).abs() < 0.01, "Max throttle stick with invert should give min output");
    }
    
    #[test]
    fn test_profile_serialization() {
        let profile = InputProfile::taranis_usb();
        let toml_str = profile.to_toml().unwrap();
        let parsed = InputProfile::from_toml(&toml_str).unwrap();
        
        assert_eq!(profile.device_name, parsed.device_name);
        assert_eq!(profile.throttle.axis, parsed.throttle.axis);
    }

    #[test]
    fn test_classify_device() {
        assert_eq!(classify_device("FrSky Taranis Joystick", false), (DeviceKind::Radio, "Taranis"));
        assert_eq!(classify_device("EdgeTX Joystick", false), (DeviceKind::Radio, "Taranis"));
        assert_eq!(classify_device("RadioMaster TX16S", true), (DeviceKind::Radio, "Taranis"));
        assert_eq!(classify_device("Xbox Controller", true), (DeviceKind::Gamepad, "Gamepad"));
        assert_eq!(classify_device("Xbox Wireless Controller", false), (DeviceKind::Gamepad, "Gamepad"));
        assert_eq!(classify_device("DualSense Wireless Controller", false), (DeviceKind::Gamepad, "Gamepad"));
        assert_eq!(classify_device("Some HID Joystick", false), (DeviceKind::Radio, "Default"));
        // A radio is never taken for a gamepad even if the OS says so.
        assert_eq!(classify_device("FrSky Simulator", true).0, DeviceKind::Radio);
    }

    #[test]
    fn test_throttle_stick_does_not_leak_into_yaw() {
        let p = GamepadProfile::default();
        // Full throttle with a typical 12% sideways thumb drift: no yaw.
        let raw = GamepadRaw { left_x: 0.12, left_y: 1.0, ..Default::default() };
        let s = p.map_sticks(&raw);
        assert!(s[0] > 0.95);
        assert_eq!(s[3], 0.0);
        // Deliberate yaw still reaches full deflection.
        let raw = GamepadRaw { left_x: 1.0, left_y: 0.0, ..Default::default() };
        assert!((p.map_sticks(&raw)[3] - 1.0).abs() < 1e-5);
    }

    #[test]
    fn test_radial_deadzone() {
        assert_eq!(radial_deadzone(0.03, 0.03, 0.05), (0.0, 0.0));
        assert_eq!(radial_deadzone(0.0, 0.0, 0.05), (0.0, 0.0));
        let (x, y) = radial_deadzone(1.0, 0.0, 0.05);
        assert!((x - 1.0).abs() < 1e-6 && y == 0.0);
        // Direction preserved, ramps from zero at the edge of the deadzone.
        let (x, y) = radial_deadzone(0.30, 0.40, 0.05);
        assert!((x / y - 0.75).abs() < 1e-5);
        let mag = (x * x + y * y).sqrt();
        assert!((mag - (0.5 - 0.05) / 0.95).abs() < 1e-5);
        // Square-gate corners stay within range.
        let (x, y) = radial_deadzone(1.0, 1.0, 0.05);
        assert!(x <= 1.0 && y <= 1.0 && x > 0.99);
    }

    fn raw(lx: f32, ly: f32, rx: f32, ry: f32, rt: f32) -> GamepadRaw {
        GamepadRaw { left_x: lx, left_y: ly, right_x: rx, right_y: ry, left_trigger: 0.0, right_trigger: rt }
    }

    #[test]
    fn test_gamepad_mode2_stick_throttle() {
        let p = GamepadProfile::default();
        let [t, r, pi, y] = p.map_sticks(&raw(0.0, 0.0, 0.0, 0.0, 0.0));
        assert!((t - 0.5).abs() < 1e-6, "centre stick = 50% throttle");
        assert_eq!((r, pi, y), (0.0, 0.0, 0.0));

        assert!((p.map_sticks(&raw(0.0, -1.0, 0.0, 0.0, 0.0))[0]).abs() < 1e-6, "down = 0%");
        assert!((p.map_sticks(&raw(0.0, 1.0, 0.0, 0.0, 0.0))[0] - 1.0).abs() < 1e-6, "up = 100%");

        // Left X = yaw right, right X = roll right, right Y up = pitch forward.
        let s = p.map_sticks(&raw(1.0, 0.0, 0.0, 0.0, 0.0));
        assert!((s[3] - 1.0).abs() < 1e-6 && s[1] == 0.0 && s[2] == 0.0);
        let s = p.map_sticks(&raw(0.0, 0.0, 1.0, 0.0, 0.0));
        assert!((s[1] - 1.0).abs() < 1e-6 && s[2] == 0.0 && s[3] == 0.0);
        let s = p.map_sticks(&raw(0.0, 0.0, 0.0, 1.0, 0.0));
        assert!((s[2] - 1.0).abs() < 1e-6 && s[1] == 0.0 && s[3] == 0.0);
    }

    #[test]
    fn test_gamepad_triggers_throttle() {
        let p = GamepadProfile { throttle_mode: ThrottleMode::Triggers, ..Default::default() };
        // Left stick Y is ignored for throttle in trigger mode.
        let s = p.map_sticks(&raw(0.0, 1.0, 0.0, 0.0, 0.0));
        assert_eq!(s[0], 0.0);
        assert!((p.map_sticks(&raw(0.0, 0.0, 0.0, 0.0, 1.0))[0] - 1.0).abs() < 1e-6);
        let half = p.map_sticks(&raw(0.0, 0.0, 0.0, 0.0, 0.51))[0];
        assert!((half - 0.5).abs() < 1e-5);
        assert_eq!(p.map_sticks(&raw(0.0, 0.0, 0.0, 0.0, 0.01))[0], 0.0);
    }

    #[test]
    fn test_gamepad_mode1_and_invert() {
        let p = GamepadProfile { stick_mode: 1, ..Default::default() };
        // Mode 1: left Y = pitch, right Y = throttle.
        let s = p.map_sticks(&raw(0.0, 1.0, 0.0, -1.0, 0.0));
        assert!((s[2] - 1.0).abs() < 1e-6 && s[0].abs() < 1e-6);

        let p = GamepadProfile { invert_pitch: true, invert_roll: true, invert_yaw: true, ..Default::default() };
        let s = p.map_sticks(&raw(1.0, 0.0, 1.0, 1.0, 0.0));
        assert!((s[1] + 1.0).abs() < 1e-6 && (s[2] + 1.0).abs() < 1e-6 && (s[3] + 1.0).abs() < 1e-6);
    }

    #[test]
    fn test_gamepad_deadzone_applies() {
        let p = GamepadProfile::default();
        let s = p.map_sticks(&raw(0.03, 0.02, 0.04, 0.03, 0.0));
        assert_eq!(s, [0.5, 0.0, 0.0, 0.0]);
    }

    #[test]
    fn test_gamepad_profile_toml() {
        let p = GamepadProfile::from_toml("throttle_mode = \"triggers\"\nstick_mode = 1\ndeadzone = 0.1\n").unwrap();
        assert_eq!(p.throttle_mode, ThrottleMode::Triggers);
        assert_eq!(p.stick_mode, 1);
        assert!((p.deadzone - 0.1).abs() < 1e-6);
        assert!((p.trigger_deadzone - 0.02).abs() < 1e-6, "missing keys fall back to defaults");

        let default = GamepadProfile::from_toml("").unwrap();
        assert_eq!(default.throttle_mode, ThrottleMode::Stick);
        let round = GamepadProfile::from_toml(&p.to_toml().unwrap()).unwrap();
        assert_eq!(round.throttle_mode, ThrottleMode::Triggers);
    }

    fn manager_with(raw: RawChannels) -> Option<InputManager> {
        let mut m = InputManager::new().ok()?; // needs no device, but may fail without udev
        m.raw = raw;
        Some(m)
    }

    #[test]
    fn test_aux_events_through_manager() {
        let mut raw = RawChannels::default();
        raw.set_axis(4, -1.0); // CH5 arm low
        raw.set_axis(5, -1.0); // CH6 reset low
        let Some(mut m) = manager_with(raw) else { return };

        m.update_aux(0.0);
        assert_eq!(m.take_events(), 0, "nothing fires at rest");
        assert_eq!(m.radio_snapshot().status.throttle_us, 1000.0);

        // Arm switch high with throttle at 40% (1400 us): refused, HUD reason is throttle.
        m.raw.set_axis(4, 1.0);
        m.update_aux(0.4);
        assert_eq!(m.take_events() & EVENT_ARM_ON, 0);
        let st = m.radio_snapshot().status;
        assert!(st.arm_switch_on);
        assert_eq!(st.arm_block, ArmBlock::Throttle);

        // Throttle to the bottom: arms, once.
        m.update_aux(0.0);
        assert_eq!(m.take_events() & EVENT_ARM_ON, EVENT_ARM_ON);
        m.update_aux(0.0);
        assert_eq!(m.take_events(), 0);
        assert_eq!(m.radio_snapshot().status.arm_block, ArmBlock::None);

        // Reset switch up fires reset once; holding does not repeat.
        m.raw.set_axis(5, 1.0);
        m.update_aux(0.0);
        assert_eq!(m.take_events() & EVENT_RESET, EVENT_RESET);
        m.update_aux(0.0);
        assert_eq!(m.take_events() & EVENT_RESET, 0);

        // Arm switch low disarms.
        m.raw.set_axis(4, -1.0);
        m.update_aux(0.0);
        assert_eq!(m.take_events() & EVENT_ARM_OFF, EVENT_ARM_OFF);
    }

    #[test]
    fn test_aux_button_config_and_ui_mode() {
        let mut raw = RawChannels::default();
        raw.set_button(2, false);
        let Some(mut m) = manager_with(raw) else { return };
        m.set_radio_config(RadioConfig { arm: AuxSwitch::on_button(3), reset: AuxSwitch::on_button(4), ..RadioConfig::default() });

        m.update_aux(0.0);
        m.take_events();
        m.raw.set_button(2, true);
        m.update_aux(0.0);
        assert_eq!(m.take_events() & EVENT_ARM_ON, EVENT_ARM_ON, "BTN3 arms");

        // While a menu is open nothing is emitted and the real arm state is untouched.
        m.set_ui_mode(true);
        m.raw.set_button(2, false);
        m.raw.set_button(3, true);
        m.update_aux(0.0);
        assert_eq!(m.take_events(), 0);
        assert!(!m.radio_snapshot().status.arm_switch_on);
        assert!(m.radio_snapshot().status.reset_active, "still shown live");
        m.set_ui_mode(false);
    }

    #[test]
    fn test_shipped_gamepad_toml_matches_defaults() {
        let shipped = GamepadProfile::from_toml(include_str!("../../../unreal/SentientFPV/Config/gamepad.toml")).unwrap();
        let d = GamepadProfile::default();
        assert_eq!(shipped.throttle_mode, d.throttle_mode);
        assert_eq!(shipped.stick_mode, d.stick_mode);
        assert!((shipped.deadzone - d.deadzone).abs() < 1e-6);
    }
}
