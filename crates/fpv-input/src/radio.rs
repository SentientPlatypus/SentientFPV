//! Betaflight-style AUX modes for an RC transmitter exposed as a USB joystick (FrSky Taranis /
//! EdgeTX / OpenTX / RadioMaster ...).
//!
//! The transmitter sends channels as joystick axes (CH1..CH8 by default, one axis each) and,
//! depending on the EdgeTX "USB joystick" mode, further channels or switches as buttons. Every axis
//! is mapped -1..1 -> 1000..2000 us like a receiver channel, and every AUX mode (arm, reset, map
//! next/previous) is a range on one channel (or one button): the mode is active while the channel is
//! inside [min, max]. Channels and buttons are numbered from 1 (CH5 = the fifth axis, BTN3 = the third
//! button), as in the EdgeTX UI.

use serde::{Deserialize, Serialize};

pub const MAX_AXES: usize = 16;
pub const MAX_BUTTONS: usize = 32;

/// Receiver-style microseconds for a normalised -1..1 axis value.
pub fn axis_to_us(v: f32) -> f32 {
    1500.0 + v.clamp(-1.0, 1.0) * 500.0
}

/// A button as a channel: pressed = 2000 us, released = 1000 us.
pub fn button_to_us(pressed: bool) -> f32 {
    if pressed {
        2000.0
    } else {
        1000.0
    }
}

/// Everything the transmitter reports, independent of any stick mapping: normalised axes by index
/// (axis 0 = CH1) and buttons by index (button 0 = BTN1). Axes and buttons that never reported a value
/// since the device was selected are not "seen"; axes read as centre (1500 us), buttons as released.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct RawChannels {
    pub axes: [f32; MAX_AXES],
    pub axis_seen: u32,
    pub buttons: u32,
    pub button_seen: u32,
}

impl Default for RawChannels {
    fn default() -> Self {
        Self { axes: [0.0; MAX_AXES], axis_seen: 0, buttons: 0, button_seen: 0 }
    }
}

impl RawChannels {
    pub fn set_axis(&mut self, index: usize, value: f32) {
        if index < MAX_AXES {
            self.axes[index] = value.clamp(-1.0, 1.0);
            self.axis_seen |= 1 << index;
        }
    }

    pub fn set_button(&mut self, index: usize, pressed: bool) {
        if index < MAX_BUTTONS {
            if pressed {
                self.buttons |= 1 << index;
            } else {
                self.buttons &= !(1 << index);
            }
            self.button_seen |= 1 << index;
        }
    }

    pub fn axis_us(&self, index: usize) -> f32 {
        if index < MAX_AXES {
            axis_to_us(self.axes[index])
        } else {
            1500.0
        }
    }

    pub fn button(&self, index: usize) -> bool {
        index < MAX_BUTTONS && self.buttons & (1 << index) != 0
    }

    /// Number of axes up to the highest one seen (0 if none).
    pub fn axis_count(&self) -> u32 {
        32 - self.axis_seen.leading_zeros()
    }

    /// Number of buttons up to the highest one seen (0 if none).
    pub fn button_count(&self) -> u32 {
        32 - self.button_seen.leading_zeros()
    }
}

/// Where an AUX mode reads from.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AuxSource {
    Off,
    /// 0-based axis index (CH1 = 0).
    Axis(usize),
    /// 0-based button index (BTN1 = 0).
    Button(usize),
}

/// One AUX mode: active while the chosen channel (axis) or button is within [min, max] us.
/// Set `channel` OR `button` (1-based); neither = the mode is off. If both are set the channel wins.
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct AuxSwitch {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub channel: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub button: Option<u32>,
    pub min: f32,
    pub max: f32,
}

impl Default for AuxSwitch {
    fn default() -> Self {
        Self { channel: None, button: None, min: 1700.0, max: 2100.0 }
    }
}

impl AuxSwitch {
    /// Active while channel `n` (1-based) is at 1700..2100 us (switch high).
    pub fn on_channel(n: u32) -> Self {
        Self { channel: Some(n), ..Self::default() }
    }

    pub fn on_button(n: u32) -> Self {
        Self { button: Some(n), ..Self::default() }
    }

    pub fn source(&self) -> AuxSource {
        if let Some(c) = self.channel {
            if c >= 1 && c as usize <= MAX_AXES {
                return AuxSource::Axis(c as usize - 1);
            }
            return AuxSource::Off;
        }
        if let Some(b) = self.button {
            if b >= 1 && b as usize <= MAX_BUTTONS {
                return AuxSource::Button(b as usize - 1);
            }
        }
        AuxSource::Off
    }

    /// Current value in us (a button is 1000 / 2000), or None if the mode is off.
    pub fn value_us(&self, raw: &RawChannels) -> Option<f32> {
        match self.source() {
            AuxSource::Off => None,
            AuxSource::Axis(i) => Some(raw.axis_us(i)),
            AuxSource::Button(i) => Some(button_to_us(raw.button(i))),
        }
    }

    pub fn is_active(&self, raw: &RawChannels) -> bool {
        match self.value_us(raw) {
            Some(us) => us >= self.min && us <= self.max,
            None => false,
        }
    }

    /// Short label such as "CH5" / "BTN3" / "OFF".
    pub fn label(&self) -> String {
        match self.source() {
            AuxSource::Off => "OFF".to_string(),
            AuxSource::Axis(i) => format!("CH{}", i + 1),
            AuxSource::Button(i) => format!("BTN{}", i + 1),
        }
    }
}

/// AUX mode assignments. `arm_throttle_max` is the throttle (us) above which arming is refused.
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct RadioConfig {
    pub arm_throttle_max: f32,
    pub arm: AuxSwitch,
    pub reset: AuxSwitch,
    pub map_next: AuxSwitch,
    pub map_prev: AuxSwitch,
}

impl Default for RadioConfig {
    fn default() -> Self {
        Self {
            arm_throttle_max: 1050.0,
            arm: AuxSwitch::on_channel(5),
            reset: AuxSwitch::on_channel(6),
            map_next: AuxSwitch::default(),
            map_prev: AuxSwitch::default(),
        }
    }
}

impl RadioConfig {
    pub fn from_toml(text: &str) -> Result<Self, toml::de::Error> {
        toml::from_str(text)
    }

    pub fn to_toml(&self) -> Result<String, toml::ser::Error> {
        toml::to_string_pretty(self)
    }
}

/// Why arming is currently refused.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ArmBlock {
    None = 0,
    /// Throttle above `arm_throttle_max` (Betaflight: "THROTTLE").
    Throttle = 1,
    /// The switch is high but must first be taken low (it was high at start, or the quad was
    /// disarmed by a crash / reset / key while it was high).
    SwitchCycle = 2,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ArmCommand {
    None,
    Arm,
    Disarm,
}

/// Level-based arming like a Betaflight arm range, with its safety checks.
///
/// * armed while the switch is in range; the switch going out of range disarms;
/// * arming needs throttle at or below `arm_throttle_max`; with the switch already high and the
///   throttle too high it arms as soon as the throttle comes down;
/// * a switch that is high at start, or still high after the quad was disarmed another way (crash,
///   reset, keyboard), must be cycled low first.
#[derive(Debug, Clone, Copy)]
pub struct ArmLogic {
    armed: bool,
    switch_prev: bool,
    latch_clear: bool,
    block: ArmBlock,
}

impl Default for ArmLogic {
    fn default() -> Self {
        Self { armed: false, switch_prev: false, latch_clear: false, block: ArmBlock::None }
    }
}

impl ArmLogic {
    pub fn block(&self) -> ArmBlock {
        self.block
    }

    pub fn is_armed(&self) -> bool {
        self.armed
    }

    pub fn update(&mut self, switch_on: bool, throttle_us: f32, throttle_max_us: f32) -> ArmCommand {
        let mut cmd = ArmCommand::None;
        if !switch_on {
            self.latch_clear = true;
            self.block = ArmBlock::None;
            if self.armed && self.switch_prev {
                self.armed = false;
                cmd = ArmCommand::Disarm;
            }
        } else if self.armed {
            self.block = ArmBlock::None;
        } else if !self.latch_clear {
            self.block = ArmBlock::SwitchCycle;
        } else if throttle_us > throttle_max_us {
            self.block = ArmBlock::Throttle;
        } else {
            self.block = ArmBlock::None;
            self.armed = true;
            cmd = ArmCommand::Arm;
        }
        self.switch_prev = switch_on;
        cmd
    }

    /// Tell the logic what the game's armed state really is (keyboard / pad arm, crash, reset).
    pub fn notify_armed(&mut self, armed: bool) {
        if self.armed && !armed && self.switch_prev {
            // Disarmed behind the switch's back while it is still high: it must be cycled.
            self.latch_clear = false;
        }
        self.armed = armed;
    }
}

/// Fires once when a mode's range is entered.
#[derive(Debug, Clone, Copy, Default)]
pub struct RisingEdge {
    prev: bool,
}

impl RisingEdge {
    pub fn update(&mut self, active: bool) -> bool {
        let fired = active && !self.prev;
        self.prev = active;
        fired
    }

    /// Adopt the current level without firing (device just selected).
    pub fn prime(&mut self, active: bool) {
        self.prev = active;
    }
}

/// Native joystick element decoded from gilrs' platform event code.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum NativeElement {
    Axis(usize),
    Button(usize),
    /// Hat switch half-axis (2 per hat), reported like an axis in -1..1.
    Switch(usize),
}

/// Decode `gilrs::ev::Code::into_u32`. Windows (WGI raw game controller): kind << 16 | index with
/// kind 0 = button, 1 = axis, 2 = hat switch, and the index is the position in the device's HID report.
#[cfg(windows)]
pub fn decode_native(code: u32) -> Option<NativeElement> {
    let index = (code & 0xFFFF) as usize;
    match code >> 16 {
        0 => Some(NativeElement::Button(index)),
        1 => Some(NativeElement::Axis(index)),
        2 => Some(NativeElement::Switch(index)),
        _ => None,
    }
}

/// Linux evdev: kind << 16 | code with EV_KEY = 1, EV_ABS = 3.
#[cfg(not(windows))]
pub fn decode_native(code: u32) -> Option<NativeElement> {
    let index = (code & 0xFFFF) as usize;
    match code >> 16 {
        1 => Some(NativeElement::Button(index.saturating_sub(0x120))),
        3 => Some(NativeElement::Axis(index)),
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn raw_with(axis: usize, v: f32) -> RawChannels {
        let mut r = RawChannels::default();
        r.set_axis(axis, v);
        r
    }

    #[test]
    fn axis_maps_to_receiver_microseconds() {
        assert_eq!(axis_to_us(-1.0), 1000.0);
        assert_eq!(axis_to_us(0.0), 1500.0);
        assert_eq!(axis_to_us(1.0), 2000.0);
        assert_eq!(axis_to_us(3.0), 2000.0);
        assert_eq!(RawChannels::default().axis_us(4), 1500.0, "unseen channels read as centre");
    }

    #[test]
    fn channel_arming_is_range_based() {
        let sw = AuxSwitch::on_channel(5);
        assert_eq!(sw.source(), AuxSource::Axis(4));
        assert!(sw.is_active(&raw_with(4, 1.0)), "2000 us is in 1700..2100");
        assert!(sw.is_active(&raw_with(4, 0.5)), "1750 us is in range");
        assert!(!sw.is_active(&raw_with(4, 0.3)), "1650 us is below the range");
        assert!(!sw.is_active(&raw_with(4, -1.0)));
        // A 3-position switch: only the middle position range.
        let mid = AuxSwitch { channel: Some(7), min: 1300.0, max: 1700.0, ..Default::default() };
        assert!(mid.is_active(&raw_with(6, 0.0)));
        assert!(!mid.is_active(&raw_with(6, 1.0)));
        assert!(!mid.is_active(&raw_with(6, -1.0)));
        // Wrong channel does not trigger it.
        assert!(!sw.is_active(&raw_with(5, 1.0)));
    }

    #[test]
    fn button_and_axis_sources_are_distinct() {
        let btn = AuxSwitch::on_button(3);
        assert_eq!(btn.source(), AuxSource::Button(2));
        let mut raw = RawChannels::default();
        assert!(!btn.is_active(&raw));
        raw.set_button(2, true);
        assert!(btn.is_active(&raw));
        assert!(!AuxSwitch::on_button(4).is_active(&raw));
        // Axis 3 high does not trip a button-3 binding.
        assert!(!btn.is_active(&raw_with(2, 1.0)));
        // A button used as a "released" switch via an explicit low range.
        let released = AuxSwitch { button: Some(3), min: 900.0, max: 1300.0, ..Default::default() };
        assert!(!released.is_active(&raw));
        raw.set_button(2, false);
        assert!(released.is_active(&raw));
        assert_eq!(btn.label(), "BTN3");
        assert_eq!(AuxSwitch::on_channel(5).label(), "CH5");
        assert_eq!(AuxSwitch::default().label(), "OFF");
        // Channel wins when both are given; out-of-range numbers turn the mode off.
        let both = AuxSwitch { channel: Some(2), button: Some(1), ..Default::default() };
        assert_eq!(both.source(), AuxSource::Axis(1));
        assert_eq!(AuxSwitch::on_channel(0).source(), AuxSource::Off);
        assert_eq!(AuxSwitch::on_channel(17).source(), AuxSource::Off);
        assert_eq!(AuxSwitch::on_button(33).source(), AuxSource::Off);
    }

    #[test]
    fn reset_fires_once_on_rising_edge() {
        let sw = AuxSwitch::on_channel(6);
        let mut edge = RisingEdge::default();
        let mut fired = 0;
        for v in [-1.0, -1.0, 1.0, 1.0, 1.0, -1.0, 1.0] {
            if edge.update(sw.is_active(&raw_with(5, v))) {
                fired += 1;
            }
        }
        assert_eq!(fired, 2, "once per entry into the range, not while held");
        // Primed while already high: no edge until it leaves and re-enters.
        let mut edge = RisingEdge::default();
        edge.prime(true);
        assert!(!edge.update(true));
        assert!(!edge.update(false));
        assert!(edge.update(true));
    }

    #[test]
    fn arm_refused_with_throttle_up_then_arms_when_low() {
        let max = 1050.0;
        let mut a = ArmLogic::default();
        assert_eq!(a.update(false, 1000.0, max), ArmCommand::None);
        // Switch high with throttle at 1400 us: blocked.
        assert_eq!(a.update(true, 1400.0, max), ArmCommand::None);
        assert_eq!(a.block(), ArmBlock::Throttle);
        assert!(!a.is_armed());
        // Exactly at the limit is allowed; bring the throttle down and it arms.
        assert_eq!(a.update(true, 1050.0, max), ArmCommand::Arm);
        assert_eq!(a.block(), ArmBlock::None);
        assert!(a.is_armed());
        // Once armed the throttle may go up.
        assert_eq!(a.update(true, 1800.0, max), ArmCommand::None);
        assert!(a.is_armed());
        // Switch low disarms, exactly once.
        assert_eq!(a.update(false, 1800.0, max), ArmCommand::Disarm);
        assert_eq!(a.update(false, 1800.0, max), ArmCommand::None);
        assert!(!a.is_armed());
    }

    #[test]
    fn arm_switch_high_at_start_must_be_cycled() {
        let max = 1050.0;
        let mut a = ArmLogic::default();
        // First reading already high (e.g. switch was up when the game started).
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::None);
        assert_eq!(a.block(), ArmBlock::SwitchCycle);
        assert_eq!(a.update(false, 1000.0, max), ArmCommand::None);
        assert_eq!(a.block(), ArmBlock::None);
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::Arm);
    }

    #[test]
    fn crash_or_keyboard_disarm_with_switch_high_needs_a_cycle() {
        let max = 1050.0;
        let mut a = ArmLogic::default();
        a.update(false, 1000.0, max);
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::Arm);
        // Game disarms (crash / reset / Enter) while the switch stays high.
        a.notify_armed(false);
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::None);
        assert_eq!(a.block(), ArmBlock::SwitchCycle);
        assert_eq!(a.update(false, 1000.0, max), ArmCommand::None);
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::Arm);
    }

    #[test]
    fn keyboard_arm_is_not_disarmed_by_a_low_switch_and_is_tracked() {
        let max = 1050.0;
        let mut a = ArmLogic::default();
        a.update(false, 1000.0, max);
        a.notify_armed(true); // Enter pressed
        assert_eq!(a.update(false, 1000.0, max), ArmCommand::None, "no falling edge, no disarm");
        assert!(a.is_armed());
        a.notify_armed(false);
        assert_eq!(a.update(false, 1000.0, max), ArmCommand::None);
        assert_eq!(a.update(true, 1000.0, max), ArmCommand::Arm, "switch still works afterwards");
    }

    #[test]
    fn default_radio_config_and_toml() {
        let c = RadioConfig::default();
        assert_eq!(c.arm.source(), AuxSource::Axis(4));
        assert_eq!(c.reset.source(), AuxSource::Axis(5));
        assert_eq!(c.map_next.source(), AuxSource::Off);
        assert_eq!(c.arm_throttle_max, 1050.0);

        let parsed = RadioConfig::from_toml(
            "arm_throttle_max = 1100\n\
             arm = { channel = 8, min = 1600, max = 2100 }\n\
             reset = { button = 3 }\n\
             map_next = { channel = 7, min = 1700, max = 2100 }\n",
        )
        .unwrap();
        assert_eq!(parsed.arm_throttle_max, 1100.0);
        assert_eq!(parsed.arm.source(), AuxSource::Axis(7));
        assert_eq!(parsed.arm.min, 1600.0);
        assert_eq!(parsed.reset.source(), AuxSource::Button(2));
        assert_eq!((parsed.reset.min, parsed.reset.max), (1700.0, 2100.0), "range defaults");
        assert_eq!(parsed.map_next.source(), AuxSource::Axis(6));
        assert_eq!(parsed.map_prev.source(), AuxSource::Off);

        // Missing sections keep their defaults (arm CH5, reset CH6).
        let sparse = RadioConfig::from_toml("map_prev = { button = 1 }\n").unwrap();
        assert_eq!(sparse.arm.source(), AuxSource::Axis(4));
        assert_eq!(sparse.map_prev.source(), AuxSource::Button(0));

        // Round trip.
        let round = RadioConfig::from_toml(&parsed.to_toml().unwrap()).unwrap();
        assert_eq!(round, parsed);
        let round = RadioConfig::from_toml(&c.to_toml().unwrap()).unwrap();
        assert_eq!(round, c);
    }

    #[test]
    fn shipped_radio_toml_matches_defaults() {
        let shipped = RadioConfig::from_toml(include_str!("../../../unreal/SentientFPV/Config/radio.toml")).unwrap();
        assert_eq!(shipped, RadioConfig::default());
    }

    #[test]
    fn raw_channel_counts() {
        let mut r = RawChannels::default();
        assert_eq!((r.axis_count(), r.button_count()), (0, 0));
        r.set_axis(4, 0.2);
        r.set_button(2, true);
        assert_eq!((r.axis_count(), r.button_count()), (5, 3));
        assert!(r.button(2) && !r.button(1));
        r.set_button(2, false);
        assert!(!r.button(2));
    }
}
