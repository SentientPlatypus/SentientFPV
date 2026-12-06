use serde::{Deserialize, Serialize};

const RC_RATE_INCREMENTAL: f32 = 14.54;
const SETPOINT_RATE_LIMIT_MIN: f32 = -1998.0;
const SETPOINT_RATE_LIMIT_MAX: f32 = 1998.0;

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

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
pub enum RateType {
    Betaflight,
    Actual,
    Quick,
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub struct AxisRates {
    pub rc_rate: f32,
    pub rate: f32,
    pub expo: f32,
}

impl Default for AxisRates {
    fn default() -> Self {
        Self {
            rc_rate: 1.0,
            rate: 0.7,
            expo: 0.0,
        }
    }
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub struct ThrottleConfig {
    pub mid: f32,
    pub expo: f32,
    pub deadband: f32,
}

impl Default for ThrottleConfig {
    fn default() -> Self {
        Self {
            mid: 0.5,
            expo: 0.0,
            deadband: 0.0,
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct RateConfig {
    pub rate_type: RateType,
    pub roll: AxisRates,
    pub pitch: AxisRates,
    pub yaw: AxisRates,
    pub throttle: ThrottleConfig,
    #[serde(default)]
    pub quick_rates_rc_expo: bool,
}

impl Default for RateConfig {
    fn default() -> Self {
        Self {
            rate_type: RateType::Betaflight,
            roll: AxisRates::default(),
            pitch: AxisRates::default(),
            yaw: AxisRates {
                rc_rate: 1.0,
                rate: 0.7,
                expo: 0.0,
            },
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

    pub fn apply_roll(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.roll)
    }

    pub fn apply_pitch(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.pitch)
    }

    pub fn apply_yaw(&self, stick: f32) -> f32 {
        self.apply_axis(stick, &self.yaw)
    }

    pub fn apply_throttle(&self, stick: f32) -> f32 {
        let stick = constrain(stick, 0.0, 1.0);
        
        if stick < self.throttle.deadband {
            return 0.0;
        }
        
        let normalized = (stick - self.throttle.deadband) / (1.0 - self.throttle.deadband);
        
        if self.throttle.expo == 0.0 && self.throttle.mid == 0.5 {
            return normalized;
        }
        
        let mid = self.throttle.mid;
        let expo = self.throttle.expo;
        
        if normalized < 0.5 {
            let x = normalized * 2.0;
            let curved = x * x * x * expo + x * (1.0 - expo);
            curved * mid
        } else {
            let x = (normalized - 0.5) * 2.0;
            let curved = x * x * x * expo + x * (1.0 - expo);
            mid + curved * (1.0 - mid)
        }
    }

    fn apply_axis(&self, stick: f32, rates: &AxisRates) -> f32 {
        let stick = constrain(stick, -1.0, 1.0);
        let stick_abs = stick.abs();
        
        match self.rate_type {
            RateType::Betaflight => apply_betaflight_rates(stick, stick_abs, rates),
            RateType::Actual => apply_actual_rates(stick, stick_abs, rates),
            RateType::Quick => apply_quick_rates(stick, stick_abs, rates, self.quick_rates_rc_expo),
        }
    }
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
        let rc_superfactor = 1.0 / constrain(
            1.0 - (stick_abs * (rates.rate / 100.0)),
            0.01,
            1.0
        );
        angle_rate *= rc_superfactor;
    }
    
    constrain(angle_rate, SETPOINT_RATE_LIMIT_MIN, SETPOINT_RATE_LIMIT_MAX)
}

fn apply_actual_rates(stick: f32, stick_abs: f32, rates: &AxisRates) -> f32 {
    let expof = rates.expo / 100.0;
    let expof_applied = stick_abs * (power5(stick) * expof + stick * (1.0 - expof));
    
    let center_sensitivity = rates.rc_rate * 10.0;
    let stick_movement = (rates.rate * 10.0 - center_sensitivity).max(0.0);
    let angle_rate = stick * center_sensitivity + stick_movement * expof_applied;
    
    constrain(angle_rate, SETPOINT_RATE_LIMIT_MIN, SETPOINT_RATE_LIMIT_MAX)
}

fn apply_quick_rates(stick: f32, stick_abs: f32, rates: &AxisRates, rc_expo_enabled: bool) -> f32 {
    let rc_rate = (rates.rc_rate * 2.0) as u16 as f32;
    let max_dps = (rates.rate * 10.0).max(rc_rate);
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
    
    #[test]
    fn test_betaflight_config_1() {
        let config = RateConfig {
            rate_type: RateType::Betaflight,
            roll: AxisRates {
                rc_rate: 100.0,
                rate: 70.0,
                expo: 0.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.5), 153.85, epsilon = 5.0);
        assert_relative_eq!(config.apply_roll(1.0), 666.67, epsilon = 5.0);
    }
    
    #[test]
    fn test_betaflight_config_2() {
        let config = RateConfig {
            rate_type: RateType::Betaflight,
            roll: AxisRates {
                rc_rate: 180.0,
                rate: 85.0,
                expo: 40.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.25), 69.3, epsilon = 5.0);
        assert_relative_eq!(config.apply_roll(1.0), 1998.0, epsilon = 1.0);
    }
    
    #[test]
    fn test_betaflight_config_3() {
        let config = RateConfig {
            rate_type: RateType::Betaflight,
            roll: AxisRates {
                rc_rate: 70.0,
                rate: 55.0,
                expo: 25.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.5), 75.43, epsilon = 5.0);
        assert_relative_eq!(config.apply_roll(1.0), 311.0, epsilon = 10.0);
    }
    
    #[test]
    fn test_betaflight_rc_rate_boost() {
        let config = RateConfig {
            rate_type: RateType::Betaflight,
            roll: AxisRates {
                rc_rate: 300.0,
                rate: 0.0,
                expo: 0.0,
            },
            ..Default::default()
        };
        
        let rc_rate_adjusted = 3.0 + RC_RATE_INCREMENTAL * (3.0 - 2.0);
        let expected = (200.0 * rc_rate_adjusted).min(SETPOINT_RATE_LIMIT_MAX);
        
        let result = config.apply_roll(1.0);
        assert_relative_eq!(result, expected, epsilon = 1.0);
    }
    
    #[test]
    fn test_actual_config_1() {
        let config = RateConfig {
            rate_type: RateType::Actual,
            roll: AxisRates {
                rc_rate: 20.0,
                rate: 80.0,
                expo: 50.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.1), 23.0, epsilon = 2.0);
        assert_relative_eq!(config.apply_roll(1.0), 800.0, epsilon = 10.0);
    }
    
    #[test]
    fn test_actual_config_2() {
        let config = RateConfig {
            rate_type: RateType::Actual,
            roll: AxisRates {
                rc_rate: 15.0,
                rate: 70.0,
                expo: 70.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.5), 125.0, epsilon = 15.0);
        assert_relative_eq!(config.apply_roll(1.0), 700.0, epsilon = 10.0);
    }
    
    #[test]
    fn test_actual_config_3() {
        let config = RateConfig {
            rate_type: RateType::Actual,
            roll: AxisRates {
                rc_rate: 25.0,
                rate: 90.0,
                expo: 30.0,
            },
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        assert_relative_eq!(config.apply_roll(0.25), 91.0, epsilon = 5.0);
        assert_relative_eq!(config.apply_roll(1.0), 900.0, epsilon = 10.0);
    }
    
    #[test]
    fn test_quick_config_1() {
        let config = RateConfig {
            rate_type: RateType::Quick,
            roll: AxisRates {
                rc_rate: 100.0,
                rate: 80.0,
                expo: 0.0,
            },
            quick_rates_rc_expo: false,
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        let max_rate = config.apply_roll(1.0);
        assert!(max_rate >= 200.0 && max_rate <= 800.0);
    }
    
    #[test]
    fn test_quick_config_2() {
        let config = RateConfig {
            rate_type: RateType::Quick,
            roll: AxisRates {
                rc_rate: 150.0,
                rate: 100.0,
                expo: 50.0,
            },
            quick_rates_rc_expo: true,
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        let max_rate = config.apply_roll(1.0);
        assert!(max_rate >= 300.0);
    }
    
    #[test]
    fn test_quick_config_3() {
        let config = RateConfig {
            rate_type: RateType::Quick,
            roll: AxisRates {
                rc_rate: 80.0,
                rate: 60.0,
                expo: 25.0,
            },
            quick_rates_rc_expo: false,
            ..Default::default()
        };
        
        assert_relative_eq!(config.apply_roll(0.0), 0.0, epsilon = 0.1);
        let mid = config.apply_roll(0.5);
        assert!(mid > 50.0 && mid < 200.0);
    }
    
    #[test]
    fn test_throttle_mid() {
        let config = RateConfig {
            throttle: ThrottleConfig {
                mid: 0.3,
                expo: 0.0,
                deadband: 0.0,
            },
            ..Default::default()
        };
        
        let mid = config.apply_throttle(0.5);
        assert_relative_eq!(mid, 0.3, epsilon = 0.01);
    }
    
    #[test]
    fn test_throttle_deadband() {
        let config = RateConfig {
            throttle: ThrottleConfig {
                mid: 0.5,
                expo: 0.0,
                deadband: 0.05,
            },
            ..Default::default()
        };
        
        assert_eq!(config.apply_throttle(0.04), 0.0);
        assert!(config.apply_throttle(0.06) > 0.0);
    }
    
    #[test]
    fn test_toml_serialization() {
        let config = RateConfig::default();
        let toml_str = config.to_toml().unwrap();
        let parsed = RateConfig::from_toml(&toml_str).unwrap();
        
        assert_eq!(config.rate_type, parsed.rate_type);
        assert_eq!(config.roll.rc_rate, parsed.roll.rc_rate);
    }
}
