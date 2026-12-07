//! Betaflight rate curves, ported from Betaflight firmware `src/main/fc/rc.c`
//! (`applyBetaflightRates`, `applyRaceFlightRates`, `applyKissRates`, `applyActualRates`,
//! `applyQuickRates`) and the throttle curve from `generateThrottleCurve` / `rcLookupThrottle`.
//!
//! All per-axis values are stored in Betaflight's internal (CLI) units:
//! `rc_rate` = `roll_rc_rate` (1..255), `rate` = `roll_srate` (0..255), `expo` = `roll_expo`
//! (0..100), `rate_limit` = `roll_rate_limit` (200..1998). Throttle `mid`/`expo` are the
//! Configurator's 0.00..1.00 values (`thr_mid` / `thr_expo` divided by 100).
use serde::{Deserialize, Serialize};

const RC_RATE_INCREMENTAL: f32 = 14.54;
/// Betaflight `SETPOINT_RATE_LIMIT` / `CONTROL_RATE_CONFIG_RATE_LIMIT_MAX`.
pub const SETPOINT_RATE_LIMIT: f32 = 1998.0;
const SETPOINT_RATE_LIMIT_MIN: f32 = -SETPOINT_RATE_LIMIT;
const SETPOINT_RATE_LIMIT_MAX: f32 = SETPOINT_RATE_LIMIT;

#[inline]
fn power3(x: f32) -> f32 {
    x * x * x
}

#[inline]
fn power5(x: f32) -> f32 {
    let x2 = x * x;
    x2 * x2 * x
}

#[inline]
fn constrain(val: f32, min: f32, max: f32) -> f32 {
    val.max(min).min(max)
}

/// Betaflight `rates_type`. Discriminants follow the firmware enum (`RATES_TYPE_*`).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum RateType {
    #[serde(alias = "BETAFLIGHT", alias = "betaflight")]
    Betaflight = 0,
    #[serde(alias = "RACEFLIGHT", alias = "raceflight", alias = "RaceFlight")]
    Raceflight = 1,
    #[serde(alias = "KISS", alias = "kiss")]
    Kiss = 2,
    #[serde(alias = "ACTUAL", alias = "actual")]
    Actual = 3,
    #[serde(alias = "QUICK", alias = "quick")]
    Quick = 4,
}

impl RateType {
    pub const ALL: [RateType; 5] = [
        RateType::Betaflight,
        RateType::Raceflight,
        RateType::Kiss,
        RateType::Actual,
        RateType::Quick,
    ];

    pub fn from_index(i: u32) -> Option<Self> {
        Self::ALL.get(i as usize).copied()
    }

    pub fn index(self) -> u32 {
        self as u32
    }

    /// CLI spelling (`set rates_type = ACTUAL`).
    pub fn cli_name(self) -> &'static str {
        match self {
            RateType::Betaflight => "BETAFLIGHT",
            RateType::Raceflight => "RACEFLIGHT",
            RateType::Kiss => "KISS",
            RateType::Actual => "ACTUAL",
            RateType::Quick => "QUICK",
        }
    }

    pub fn from_cli_name(s: &str) -> Option<Self> {
        Self::ALL.iter().copied().find(|t| t.cli_name().eq_ignore_ascii_case(s.trim()))
    }

    /// Defaults the Configurator uses for this type (all land on ~670 deg/s at full stick).
    pub fn default_axis(self) -> AxisRates {
        let (rc_rate, rate, expo) = match self {
            RateType::Betaflight => (100.0, 70.0, 0.0), // RC Rate 1.00, Super 0.70  -> 667
            RateType::Raceflight => (37.0, 80.0, 50.0), // Rate 370, Acro+ 80, Expo 50 -> 666
            RateType::Kiss => (100.0, 70.0, 0.0),       // RC Rate 1.00, Rate 0.70   -> 667
            RateType::Actual => (7.0, 67.0, 0.0),       // Center 70, Max 670 (BF 4.3+ default)
            RateType::Quick => (100.0, 67.0, 0.0),      // RC Rate 1.00, Max 670
        };
        AxisRates { rc_rate, rate, expo, rate_limit: SETPOINT_RATE_LIMIT }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct AxisRates {
    /// `*_rc_rate` (1..255).
    pub rc_rate: f32,
    /// `*_srate` (0..255).
    pub rate: f32,
    /// `*_expo` (0..100).
    pub expo: f32,
    /// `*_rate_limit` (200..1998 deg/s).
    pub rate_limit: f32,
}

impl Default for AxisRates {
    fn default() -> Self {
        // Betaflight internal units: rc_rate 100 = 1.00, rate 70 = 0.70 super rate.
        Self {
            rc_rate: 100.0,
            rate: 70.0,
            expo: 0.0,
            rate_limit: SETPOINT_RATE_LIMIT,
        }
    }
}

/// Betaflight `throttle_limit_type`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
pub enum ThrottleLimitType {
    #[default]
    #[serde(alias = "OFF")]
    Off = 0,
    #[serde(alias = "SCALE")]
    Scale = 1,
    #[serde(alias = "CLIP")]
    Clip = 2,
}

impl ThrottleLimitType {
    pub fn from_index(i: u32) -> Self {
        match i {
            1 => ThrottleLimitType::Scale,
            2 => ThrottleLimitType::Clip,
            _ => ThrottleLimitType::Off,
        }
    }

    pub fn cli_name(self) -> &'static str {
        match self {
            ThrottleLimitType::Off => "OFF",
            ThrottleLimitType::Scale => "SCALE",
            ThrottleLimitType::Clip => "CLIP",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct ThrottleConfig {
    /// Throttle MID, 0.00..1.00 (`thr_mid` / 100).
    pub mid: f32,
    /// Throttle EXPO, 0.00..1.00 (`thr_expo` / 100).
    pub expo: f32,
    /// Extra low-end stick deadband (not a Betaflight setting; 0 = off).
    pub deadband: f32,
    pub limit_type: ThrottleLimitType,
    /// `throttle_limit_percent` (25..100).
    pub limit_percent: f32,
}

impl Default for ThrottleConfig {
    fn default() -> Self {
        Self {
            mid: 0.5,
            expo: 0.0,
            deadband: 0.0,
            limit_type: ThrottleLimitType::Off,
            limit_percent: 100.0,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct RateConfig {
    pub rate_type: RateType,
    pub roll: AxisRates,
    pub pitch: AxisRates,
    pub yaw: AxisRates,
    pub throttle: ThrottleConfig,
    /// `quickrates_rc_expo`
    pub quick_rates_rc_expo: bool,
}

impl Default for RateConfig {
    fn default() -> Self {
        Self {
            rate_type: RateType::Betaflight,
            roll: AxisRates::default(),
            pitch: AxisRates::default(),
            yaw: AxisRates::default(),
            throttle: ThrottleConfig::default(),
            quick_rates_rc_expo: false,
        }
    }
}

impl RateConfig {
    pub fn from_toml(toml_str: &str) -> Result<Self, toml::de::Error> {
        toml::from_str(toml_str)
    }

    pub fn to_toml(&self) -> Result<String, toml::ser::Error> {
        toml::to_string_pretty(self)
    }

    pub fn axis(&self, axis: usize) -> &AxisRates {
        match axis {
            0 => &self.roll,
            1 => &self.pitch,
            _ => &self.yaw,
        }
    }

    pub fn axis_mut(&mut self, axis: usize) -> &mut AxisRates {
        match axis {
            0 => &mut self.roll,
            1 => &mut self.pitch,
            _ => &mut self.yaw,
        }
    }

    pub fn apply_roll(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.roll)
    }

    pub fn apply_pitch(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.pitch)
    }

    pub fn apply_yaw(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.yaw)
    }

    /// Setpoint (deg/s) for axis 0 = roll, 1 = pitch, 2 = yaw at stick -1..1.
    pub fn apply_axis_index(&self, axis: usize, stick: f32) -> f32 {
        self.apply_axis(stick, self.axis(axis))
    }

    /// Configurator "Max Vel [deg/s]": setpoint at full stick.
    pub fn max_rate(&self, axis: usize) -> f32 {
        self.apply_axis_index(axis, 1.0)
    }

    /// Throttle stick 0..1 -> throttle 0..1 through Betaflight's thr_mid / thr_expo curve and
    /// throttle limit.
    pub fn apply_throttle(&self, stick: f32) -> f32 {
        let stick = constrain(stick, 0.0, 1.0);
        let t = &self.throttle;

        if stick < t.deadband {
            return 0.0;
        }
        let normalized = if t.deadband > 0.0 {
            (stick - t.deadband) / (1.0 - t.deadband)
        } else {
            stick
        };

        let mid8 = (constrain(t.mid, 0.0, 1.0) * 100.0).round() as i32;
        let expo8 = (constrain(t.expo, 0.0, 1.0) * 100.0).round() as i32;
        let curved = throttle_lookup(mid8, expo8, normalized);

        let percent = constrain(t.limit_percent, 25.0, 100.0) / 100.0;
        match t.limit_type {
            ThrottleLimitType::Off => curved,
            ThrottleLimitType::Scale => curved * percent,
            ThrottleLimitType::Clip => curved.min(percent),
        }
    }

    fn apply_axis(&self, stick: f32, rates: &AxisRates) -> f32 {
        let stick = constrain(stick, -1.0, 1.0);
        let stick_abs = stick.abs();

        let angle_rate = match self.rate_type {
            RateType::Betaflight => apply_betaflight_rates(stick, stick_abs, rates),
            RateType::Raceflight => apply_raceflight_rates(stick, stick_abs, rates),
            RateType::Kiss => apply_kiss_rates(stick, stick_abs, rates),
            RateType::Actual => apply_actual_rates(stick, stick_abs, rates),
            RateType::Quick => apply_quick_rates(stick, stick_abs, rates, self.quick_rates_rc_expo),
        };
        // calculateSetpointRate(): constrainf(angleRate, -rate_limit, rate_limit)
        let limit = constrain(rates.rate_limit, 0.0, SETPOINT_RATE_LIMIT);
        constrain(angle_rate, -limit, limit)
    }

    /// Apply the rate-profile settings found in a Betaflight CLI `diff` / `dump` (or a few
    /// pasted `set` lines). Returns how many settings were applied.
    ///
    /// Lines outside any `rateprofile N` block apply directly. If the text has rateprofile
    /// blocks, the one selected by the last `rateprofile N` line (Betaflight prints
    /// "restore original rateprofile selection" at the end) is used, else the first block.
    pub fn apply_betaflight_cli(&mut self, text: &str) -> usize {
        let mut loose: Vec<(String, String)> = Vec::new();
        let mut blocks: Vec<(i32, Vec<(String, String)>)> = Vec::new();
        let mut current: Option<i32> = None;
        let mut selected: Option<i32> = None;
        // `profile N` (PID profile) blocks also contain `set` lines; rate settings never live
        // there, but track them so their lines don't land in a rateprofile.
        let mut in_pid_profile = false;

        for raw in text.lines() {
            let line = raw.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let mut words = line.split_whitespace();
            let cmd = words.next().unwrap_or("").to_ascii_lowercase();
            match cmd.as_str() {
                "rateprofile" => {
                    if let Some(n) = words.next().and_then(|w| w.parse::<i32>().ok()) {
                        current = Some(n);
                        selected = Some(n);
                        in_pid_profile = false;
                        if !blocks.iter().any(|(id, _)| *id == n) {
                            blocks.push((n, Vec::new()));
                        }
                    }
                }
                "profile" => {
                    in_pid_profile = true;
                    current = None;
                }
                "set" => {
                    let rest = line[3..].trim();
                    let Some((k, v)) = rest.split_once('=') else { continue };
                    let key = k.trim().to_ascii_lowercase();
                    let val = v.trim().to_string();
                    match current {
                        Some(n) => {
                            if let Some((_, list)) = blocks.iter_mut().find(|(id, _)| *id == n) {
                                list.push((key, val));
                            }
                        }
                        None if !in_pid_profile => loose.push((key, val)),
                        None => {}
                    }
                }
                _ => {}
            }
        }

        let mut applied = 0;
        for (k, v) in &loose {
            applied += self.apply_cli_setting(k, v) as usize;
        }
        let block = selected
            .and_then(|n| blocks.iter().find(|(id, list)| *id == n && !list.is_empty()))
            .or_else(|| blocks.iter().find(|(_, list)| !list.is_empty()));
        if let Some((_, list)) = block {
            for (k, v) in list {
                applied += self.apply_cli_setting(k, v) as usize;
            }
        }
        applied
    }

    /// Apply one `set key = value` pair. Returns true if it was a rate setting.
    pub fn apply_cli_setting(&mut self, key: &str, value: &str) -> bool {
        let num = || value.trim().parse::<f32>().ok();
        let key = key.trim().to_ascii_lowercase();
        match key.as_str() {
            "rates_type" => match RateType::from_cli_name(value) {
                Some(t) => {
                    self.rate_type = t;
                    true
                }
                None => false,
            },
            "thr_mid" => num().map(|n| self.throttle.mid = constrain(n.round(), 0.0, 100.0) / 100.0).is_some(),
            "thr_expo" => num().map(|n| self.throttle.expo = constrain(n.round(), 0.0, 100.0) / 100.0).is_some(),
            "throttle_limit_type" => {
                let t = match value.trim().to_ascii_uppercase().as_str() {
                    "OFF" => ThrottleLimitType::Off,
                    "SCALE" => ThrottleLimitType::Scale,
                    "CLIP" => ThrottleLimitType::Clip,
                    _ => return false,
                };
                self.throttle.limit_type = t;
                true
            }
            "throttle_limit_percent" => {
                num().map(|n| self.throttle.limit_percent = constrain(n.round(), 25.0, 100.0)).is_some()
            }
            "quickrates_rc_expo" => {
                let v = value.trim().to_ascii_uppercase();
                self.quick_rates_rc_expo = v == "ON" || v == "1" || v == "TRUE";
                v == "ON" || v == "OFF" || v == "1" || v == "0" || v == "TRUE" || v == "FALSE"
            }
            _ => {
                let (axis, field) = if let Some(f) = key.strip_prefix("roll_") {
                    (0, f)
                } else if let Some(f) = key.strip_prefix("pitch_") {
                    (1, f)
                } else if let Some(f) = key.strip_prefix("yaw_") {
                    (2, f)
                } else {
                    return false;
                };
                let Some(n) = num() else { return false };
                let n = n.round();
                let a = self.axis_mut(axis);
                match field {
                    "rc_rate" => a.rc_rate = constrain(n, 1.0, 255.0),
                    "srate" => a.rate = constrain(n, 0.0, 255.0),
                    "expo" => a.expo = constrain(n, 0.0, 100.0),
                    "rate_limit" => a.rate_limit = constrain(n, 200.0, SETPOINT_RATE_LIMIT),
                    _ => return false,
                }
                true
            }
        }
    }

    /// The rate profile as Betaflight CLI `set` lines (paste into the Betaflight CLI, then `save`).
    pub fn to_betaflight_cli(&self) -> String {
        let mut out = String::from("# SentientFPV rate profile\n");
        out += &format!("set rates_type = {}\n", self.rate_type.cli_name());
        let axes = [("roll", &self.roll), ("pitch", &self.pitch), ("yaw", &self.yaw)];
        for (name, a) in axes {
            out += &format!("set {name}_rc_rate = {}\n", a.rc_rate.round() as i32);
        }
        for (name, a) in axes {
            out += &format!("set {name}_expo = {}\n", a.expo.round() as i32);
        }
        for (name, a) in axes {
            out += &format!("set {name}_srate = {}\n", a.rate.round() as i32);
        }
        for (name, a) in axes {
            out += &format!("set {name}_rate_limit = {}\n", a.rate_limit.round() as i32);
        }
        out += &format!("set thr_mid = {}\n", (self.throttle.mid * 100.0).round() as i32);
        out += &format!("set thr_expo = {}\n", (self.throttle.expo * 100.0).round() as i32);
        out += &format!("set throttle_limit_type = {}\n", self.throttle.limit_type.cli_name());
        out += &format!("set throttle_limit_percent = {}\n", self.throttle.limit_percent.round() as i32);
        out += &format!(
            "set quickrates_rc_expo = {}\n",
            if self.quick_rates_rc_expo { "ON" } else { "OFF" }
        );
        out += "save\n";
        out
    }
}

/// `generateThrottleCurve()` knots (integer maths as in the firmware) + `rcLookupThrottle()`
/// linear interpolation. `mid8`/`expo8` are `thr_mid`/`thr_expo` (0..100); x is 0..1.
fn throttle_lookup(mid8: i32, expo8: i32, x: f32) -> f32 {
    let knot = |i: i32| -> f32 {
        let tmp = 10 * i - mid8;
        let y = if tmp > 0 {
            100 - mid8
        } else if tmp < 0 {
            mid8
        } else {
            1
        };
        let y = y.max(1);
        let v = 10 * mid8 + tmp * (100 - expo8 + expo8 * (tmp * tmp) / (y * y)) / 10;
        v as f32 / 1000.0
    };
    let pos = constrain(x, 0.0, 1.0) * 10.0;
    let i = (pos.floor() as i32).min(9);
    let frac = pos - i as f32;
    let a = knot(i);
    let b = knot(i + 1);
    a + (b - a) * frac
}

fn apply_betaflight_rates(mut stick: f32, stick_abs: f32, rates: &AxisRates) -> f32 {
    if rates.expo != 0.0 {
        let expof = rates.expo / 100.0;
        stick = stick * power3(stick_abs) * expof + stick * (1.0 - expof);
    }

    let mut rc_rate = rates.rc_rate / 100.0;
    if rc_rate > 2.0 {
        rc_rate += RC_RATE_INCREMENTAL * (rc_rate - 2.0);
    }

    let mut angle_rate = 200.0 * rc_rate * stick;

    if rates.rate != 0.0 {
        let rc_superfactor = 1.0 / constrain(1.0 - (stick_abs * (rates.rate / 100.0)), 0.01, 1.0);
        angle_rate *= rc_superfactor;
    }

    angle_rate
}

fn apply_raceflight_rates(stick: f32, stick_abs: f32, rates: &AxisRates) -> f32 {
    // -1.0 to 1.0 ranged and curved
    let stick = (1.0 + 0.01 * rates.expo * (stick * stick - 1.0)) * stick;
    // convert to -2000 to 2000 range using acro+ modifier
    let angle_rate = 10.0 * rates.rc_rate * stick;
    angle_rate * (1.0 + stick_abs * rates.rate * 0.01)
}

fn apply_kiss_rates(stick: f32, stick_abs: f32, rates: &AxisRates) -> f32 {
    let rc_curvef = rates.expo / 100.0;
    let kiss_rpy_use_rates = 1.0 / constrain(1.0 - (stick_abs * (rates.rate / 100.0)), 0.01, 1.0);
    let kiss_rc_commandf = (power3(stick) * rc_curvef + stick * (1.0 - rc_curvef)) * (rates.rc_rate / 1000.0);
    constrain(
        (2000.0 * kiss_rpy_use_rates) * kiss_rc_commandf,
        SETPOINT_RATE_LIMIT_MIN,
        SETPOINT_RATE_LIMIT_MAX,
    )
}

fn apply_actual_rates(stick: f32, stick_abs: f32, rates: &AxisRates) -> f32 {
    let expof = rates.expo / 100.0;
    let expof_applied = stick_abs * (power5(stick) * expof + stick * (1.0 - expof));

    let center_sensitivity = rates.rc_rate * 10.0;
    let stick_movement = (rates.rate * 10.0 - center_sensitivity).max(0.0);
    stick * center_sensitivity + stick_movement * expof_applied
}

fn apply_quick_rates(stick: f32, stick_abs: f32, rates: &AxisRates, rc_expo_enabled: bool) -> f32 {
    // const uint16_t rcRate = rcRates[axis] * 2; const uint16_t maxDPS = MAX(rates[axis] * 10, rcRate);
    let rc_rate = ((rates.rc_rate.max(0.0) * 2.0) as u16).max(1) as f32;
    let max_dps = ((rates.rate.max(0.0) * 10.0) as u16 as f32).max(rc_rate) as u16 as f32;
    let expof = rates.expo / 100.0;
    let super_factor_config = (max_dps / rc_rate - 1.0) / (max_dps / rc_rate);

    let angle_rate = if rc_expo_enabled {
        let curve = power3(stick) * expof + stick * (1.0 - expof);
        let super_factor = 1.0 / constrain(1.0 - (stick_abs * super_factor_config), 0.01, 1.0);
        curve * rc_rate * super_factor
    } else {
        let curve = power3(stick_abs) * expof + stick_abs * (1.0 - expof);
        let super_factor = 1.0 / constrain(1.0 - (curve * super_factor_config), 0.01, 1.0);
        stick * rc_rate * super_factor
    };

    constrain(angle_rate, SETPOINT_RATE_LIMIT_MIN, SETPOINT_RATE_LIMIT_MAX)
}

#[cfg(test)]
mod tests {
    use super::*;
    use approx::assert_relative_eq;

    fn cfg(rate_type: RateType, rc_rate: f32, rate: f32, expo: f32) -> RateConfig {
        let axis = AxisRates { rc_rate, rate, expo, rate_limit: SETPOINT_RATE_LIMIT };
        RateConfig { rate_type, roll: axis, pitch: axis, yaw: axis, ..Default::default() }
    }

    // ---- BETAFLIGHT ------------------------------------------------------------------------

    #[test]
    fn betaflight_default_rates() {
        // RC Rate 1.00, Super Rate 0.70, Expo 0: 200 / (1 - 0.7) = 666.67 deg/s.
        let c = cfg(RateType::Betaflight, 100.0, 70.0, 0.0);
        assert_relative_eq!(c.apply_roll(0.0), 0.0);
        assert_relative_eq!(c.apply_roll(0.5), 100.0 / 0.65, epsilon = 1e-3);
        assert_relative_eq!(c.max_rate(0), 666.6667, epsilon = 1e-2);
        assert_relative_eq!(c.apply_roll(-1.0), -666.6667, epsilon = 1e-2);
    }

    #[test]
    fn betaflight_expo() {
        // RC Rate 1.80, Super 0.85, Expo 0.40 at 25% stick:
        // cmd = 0.25*0.25^3*0.4 + 0.25*0.6 = 0.1515625; 360*cmd / (1 - 0.2125) = 69.286
        let c = cfg(RateType::Betaflight, 180.0, 85.0, 40.0);
        assert_relative_eq!(c.apply_roll(0.25), 69.2857, epsilon = 1e-2);
        // Full stick: 360 / 0.15 = 2400, clamped to the 1998 setpoint limit.
        assert_relative_eq!(c.max_rate(0), 1998.0);
    }

    #[test]
    fn betaflight_rc_rate_above_two_is_boosted() {
        // rc_rate 3.00 -> 3 + 14.54 * 1 = 17.54 -> 200 * 17.54 = 3508, clamped 1998.
        let c = cfg(RateType::Betaflight, 300.0, 0.0, 0.0);
        assert_relative_eq!(c.max_rate(0), 1998.0);
        // At 10% stick: 0.1 * 3508 = 350.8
        assert_relative_eq!(c.apply_roll(0.1), 350.8, epsilon = 1e-2);
    }

    // ---- ACTUAL ----------------------------------------------------------------------------

    #[test]
    fn actual_default_rates() {
        // Betaflight 4.3+ default: Center Sensitivity 70, Max Rate 670, Expo 0.
        let c = cfg(RateType::Actual, 7.0, 67.0, 0.0);
        assert_relative_eq!(c.max_rate(0), 670.0, epsilon = 1e-3);
        // Center slope is 70 deg/s per unit stick: 1% stick ~= 0.7 deg/s (+ 600 * 0.01^2).
        assert_relative_eq!(c.apply_roll(0.01), 0.7 + 600.0 * 0.0001, epsilon = 1e-4);
        // 50%: 35 + 600 * 0.25 = 185
        assert_relative_eq!(c.apply_roll(0.5), 185.0, epsilon = 1e-3);
    }

    #[test]
    fn actual_with_expo() {
        // Center 70, Max 670, Expo 0.54 at 50%: expof = 0.5*(0.5^5*0.54 + 0.5*0.46) = 0.1234375
        // -> 35 + 600 * 0.1234375 = 109.0625
        let c = cfg(RateType::Actual, 7.0, 67.0, 54.0);
        assert_relative_eq!(c.apply_roll(0.5), 109.0625, epsilon = 1e-3);
        assert_relative_eq!(c.apply_roll(-0.5), -109.0625, epsilon = 1e-3);
        assert_relative_eq!(c.max_rate(0), 670.0, epsilon = 1e-3);
    }

    #[test]
    fn actual_max_below_center_is_linear() {
        // stickMovement = MAX(0, max - center): center 200, max 100 -> plain 200 deg/s linear.
        let c = cfg(RateType::Actual, 20.0, 10.0, 50.0);
        assert_relative_eq!(c.max_rate(0), 200.0, epsilon = 1e-3);
        assert_relative_eq!(c.apply_roll(0.5), 100.0, epsilon = 1e-3);
    }

    // ---- QUICK -----------------------------------------------------------------------------

    #[test]
    fn quick_rates() {
        // RC Rate 1.00 (200 deg/s center), Max Rate 670, Expo 0.
        let c = cfg(RateType::Quick, 100.0, 67.0, 0.0);
        assert_relative_eq!(c.max_rate(0), 670.0, epsilon = 1e-2);
        // superFactorConfig = (3.35 - 1) / 3.35; 50%: 100 / (1 - 0.5 * sfc) = 154.023
        assert_relative_eq!(c.apply_roll(0.5), 154.023, epsilon = 1e-2);
    }

    #[test]
    fn quick_rates_expo_modes() {
        // RC Rate 1.50 (300), Max 1000, Expo 0.5.
        let mut c = cfg(RateType::Quick, 150.0, 100.0, 50.0);
        let sfc = (1000.0f32 / 300.0 - 1.0) / (1000.0 / 300.0); // 0.7
        // quickrates_rc_expo OFF: expo bends the superfactor input.
        let curve = 0.125 * 0.5 + 0.5 * 0.5; // 0.3125
        assert_relative_eq!(c.apply_roll(0.5), 0.5 * 300.0 / (1.0 - curve * sfc), epsilon = 1e-2);
        // ON: expo bends the command itself.
        c.quick_rates_rc_expo = true;
        assert_relative_eq!(c.apply_roll(0.5), curve * 300.0 / (1.0 - 0.5 * sfc), epsilon = 1e-2);
        assert_relative_eq!(c.max_rate(0), 1000.0, epsilon = 1e-1);
    }

    // ---- KISS ------------------------------------------------------------------------------

    #[test]
    fn kiss_rates() {
        // RC Rate 1.00, Rate 0.70, RC Curve 0 equals Betaflight 1.00 / 0.70: 666.67.
        let c = cfg(RateType::Kiss, 100.0, 70.0, 0.0);
        assert_relative_eq!(c.max_rate(0), 666.6667, epsilon = 1e-2);
        // RC Curve 0.5 at 50%: (0.125*0.5 + 0.5*0.5) * 0.1 = 0.03125; 2000/(1-0.35)*0.03125
        let c = cfg(RateType::Kiss, 100.0, 70.0, 50.0);
        assert_relative_eq!(c.apply_roll(0.5), 96.1538, epsilon = 1e-2);
    }

    // ---- RACEFLIGHT ------------------------------------------------------------------------

    #[test]
    fn raceflight_rates() {
        // Rate 370, Acro+ 80, Expo 50.
        let c = cfg(RateType::Raceflight, 37.0, 80.0, 50.0);
        // Full: 370 * 1 * (1 + 0.8) = 666
        assert_relative_eq!(c.max_rate(0), 666.0, epsilon = 1e-2);
        // 50%: cmd = (1 + 0.5*(0.25 - 1)) * 0.5 = 0.3125; 370 * 0.3125 * 1.4 = 161.875
        assert_relative_eq!(c.apply_roll(0.5), 161.875, epsilon = 1e-2);
        assert_relative_eq!(c.apply_roll(-0.5), -161.875, epsilon = 1e-2);
    }

    #[test]
    fn rate_limit_caps_every_type() {
        for t in RateType::ALL {
            let mut c = cfg(t, 255.0, 255.0, 0.0);
            c.roll.rate_limit = 800.0;
            assert!(c.max_rate(0) <= 800.0 + 1e-3, "{t:?} exceeded rate_limit");
            assert!(c.max_rate(0) > 0.0);
        }
    }

    #[test]
    fn all_types_are_odd_and_monotonic() {
        for t in RateType::ALL {
            let c = RateConfig { rate_type: t, roll: t.default_axis(), ..Default::default() };
            let mut last = c.apply_roll(-1.0);
            for i in -99..=100 {
                let s = i as f32 / 100.0;
                let v = c.apply_roll(s);
                assert!(v >= last - 1e-3, "{t:?} not monotonic at {s}");
                assert_relative_eq!(v, -c.apply_roll(-s), epsilon = 1e-3);
                last = v;
            }
            // Type defaults all sit around 670 deg/s like the Configurator.
            assert!((c.max_rate(0) - 668.0).abs() < 5.0, "{t:?} default max {}", c.max_rate(0));
        }
    }

    // ---- Throttle --------------------------------------------------------------------------

    #[test]
    fn throttle_mid_without_expo_is_linear() {
        // Betaflight: thr_mid only shapes the curve when thr_expo > 0.
        let mut c = RateConfig::default();
        c.throttle.mid = 0.3;
        for i in 0..=20 {
            let x = i as f32 / 20.0;
            assert_relative_eq!(c.apply_throttle(x), x, epsilon = 1e-4);
        }
    }

    #[test]
    fn throttle_expo_matches_firmware_lookup() {
        let mut c = RateConfig::default();
        c.throttle.mid = 0.5;
        c.throttle.expo = 1.0;
        // Knot 6: tmp=10, y=50: 500 + 10*(0 + 100*100/2500)/10 = 504
        assert_relative_eq!(c.apply_throttle(0.6), 0.504, epsilon = 1e-4);
        // Between knot 7 (532) and 8 (608)
        assert_relative_eq!(c.apply_throttle(0.75), 0.570, epsilon = 1e-4);
        assert_relative_eq!(c.apply_throttle(0.0), 0.0, epsilon = 1e-4);
        assert_relative_eq!(c.apply_throttle(1.0), 1.0, epsilon = 1e-4);
        // Full expo flattens the curve around MID: stick at MID gives MID.
        c.throttle.mid = 0.3;
        assert_relative_eq!(c.apply_throttle(0.3), 0.3, epsilon = 1e-4);
        assert!((c.apply_throttle(0.35) - 0.3).abs() < 0.01);
    }

    #[test]
    fn throttle_limit() {
        let mut c = RateConfig::default();
        c.throttle.limit_percent = 80.0;
        c.throttle.limit_type = ThrottleLimitType::Scale;
        assert_relative_eq!(c.apply_throttle(1.0), 0.8, epsilon = 1e-4);
        assert_relative_eq!(c.apply_throttle(0.5), 0.4, epsilon = 1e-4);
        c.throttle.limit_type = ThrottleLimitType::Clip;
        assert_relative_eq!(c.apply_throttle(1.0), 0.8, epsilon = 1e-4);
        assert_relative_eq!(c.apply_throttle(0.5), 0.5, epsilon = 1e-4);
    }

    #[test]
    fn throttle_deadband() {
        let mut c = RateConfig::default();
        c.throttle.deadband = 0.05;
        assert_eq!(c.apply_throttle(0.04), 0.0);
        assert!(c.apply_throttle(0.06) > 0.0);
    }

    // ---- Serialization / CLI ---------------------------------------------------------------

    #[test]
    fn toml_round_trip_and_old_files_still_load() {
        let mut c = cfg(RateType::Actual, 7.0, 67.0, 54.0);
        c.throttle.expo = 0.3;
        let parsed = RateConfig::from_toml(&c.to_toml().unwrap()).unwrap();
        assert_eq!(c, parsed);

        // Pre-menu Config/rates.toml format (no rate_limit / limit fields).
        let old = "rate_type = \"Betaflight\"\n[roll]\nrc_rate = 120.0\nrate = 70.0\nexpo = 10.0\n\
                   [throttle]\nmid = 0.5\nexpo = 0.0\ndeadband = 0.0\n";
        let parsed = RateConfig::from_toml(old).unwrap();
        assert_eq!(parsed.roll.rc_rate, 120.0);
        assert_eq!(parsed.roll.rate_limit, SETPOINT_RATE_LIMIT);
        assert_eq!(parsed.pitch, AxisRates::default());
        // Uppercase CLI spelling is accepted too.
        assert_eq!(RateConfig::from_toml("rate_type = \"QUICK\"").unwrap().rate_type, RateType::Quick);
    }

    const BF_DIFF: &str = "\
# diff all
# version
# Betaflight / STM32F7X2 (S7X2) 4.4.2 Jun  9 2023 / 02:47:11 (8dd7ef2a) MSP API: 1.45

# master
set gyro_lpf1_static_hz = 0
set dshot_bidir = ON

profile 0

# profile 0
set p_pitch = 52
set thr_mid = 99

rateprofile 0

# rateprofile 0
set rates_type = ACTUAL
set roll_rc_rate = 12
set pitch_rc_rate = 12
set yaw_rc_rate = 15
set roll_expo = 54
set pitch_expo = 54
set yaw_expo = 30
set roll_srate = 85
set pitch_srate = 85
set yaw_srate = 60
set thr_mid = 35
set thr_expo = 40
set throttle_limit_type = SCALE
set throttle_limit_percent = 90

rateprofile 1

# rateprofile 1
set rates_type = BETAFLIGHT
set roll_rc_rate = 200

# restore original profile selection
profile 0

# restore original rateprofile selection
rateprofile 0

# save configuration
save
";

    #[test]
    fn import_betaflight_diff() {
        let mut c = RateConfig::default();
        let n = c.apply_betaflight_cli(BF_DIFF);
        assert_eq!(n, 14);
        assert_eq!(c.rate_type, RateType::Actual);
        assert_eq!(c.roll, AxisRates { rc_rate: 12.0, rate: 85.0, expo: 54.0, rate_limit: 1998.0 });
        assert_eq!(c.yaw.rc_rate, 15.0);
        assert_eq!(c.yaw.rate, 60.0);
        assert_relative_eq!(c.throttle.mid, 0.35);
        assert_relative_eq!(c.throttle.expo, 0.40);
        assert_eq!(c.throttle.limit_type, ThrottleLimitType::Scale);
        assert_eq!(c.throttle.limit_percent, 90.0);
        // Center 120 / Max 850 in the Configurator.
        assert_relative_eq!(c.max_rate(0), 850.0, epsilon = 1e-2);
    }

    #[test]
    fn import_selected_rateprofile_and_loose_lines() {
        let text = BF_DIFF.replace("# restore original rateprofile selection\nrateprofile 0", "rateprofile 1");
        let mut c = RateConfig::default();
        c.apply_betaflight_cli(&text);
        assert_eq!(c.rate_type, RateType::Betaflight);
        assert_eq!(c.roll.rc_rate, 200.0);

        let mut c = RateConfig::default();
        assert_eq!(c.apply_betaflight_cli("set roll_srate = 75\nset nonsense = 3\nset yaw_expo = 999\n"), 2);
        assert_eq!(c.roll.rate, 75.0);
        assert_eq!(c.yaw.expo, 100.0);
    }

    #[test]
    fn cli_export_round_trip() {
        let mut c = cfg(RateType::Quick, 110.0, 80.0, 20.0);
        c.quick_rates_rc_expo = true;
        c.throttle.mid = 0.42;
        c.throttle.expo = 0.15;
        c.yaw.rate_limit = 1200.0;
        let mut back = RateConfig::default();
        back.apply_betaflight_cli(&c.to_betaflight_cli());
        assert_eq!(c, back);
    }
}
