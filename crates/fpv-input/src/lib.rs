use gilrs::{Gilrs, Gamepad, Button, Axis};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;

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
                axis: 2,
                inverted: true,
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
                inverted: true,
                min: -1.0,
                center: 0.0,
                max: 1.0,
                deadband: 0.02,
            },
            yaw: AxisMapping {
                axis: 3,
                inverted: false,
                min: -1.0,
                center: 0.0,
                max: 1.0,
                deadband: 0.02,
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
}

impl InputManager {
    pub fn new() -> Result<Self, String> {
        let gilrs = Gilrs::new().map_err(|e| format!("Failed to initialize gilrs: {}", e))?;
        
        let mut profiles = HashMap::new();
        profiles.insert("Default".to_string(), InputProfile::default());
        profiles.insert("Taranis".to_string(), InputProfile::taranis_usb());
        
        Ok(Self {
            gilrs,
            profiles,
            active_profile: None,
            state: InputState::default(),
            arm_toggle: false,
            mode_toggle: false,
        })
    }
    
    pub fn add_profile(&mut self, name: String, profile: InputProfile) {
        self.profiles.insert(name, profile);
    }
    
    pub fn load_profile(&mut self, name: &str) -> Result<(), String> {
        if self.profiles.contains_key(name) {
            self.active_profile = Some(name.to_string());
            Ok(())
        } else {
            Err(format!("Profile '{}' not found", name))
        }
    }
    
    pub fn detect_controller(&mut self) -> Option<String> {
        for (_id, gamepad) in self.gilrs.gamepads() {
            let name = gamepad.name().to_string();
            
            if name.to_lowercase().contains("taranis") || name.to_lowercase().contains("frsky") {
                self.active_profile = Some("Taranis".to_string());
                return Some("Taranis".to_string());
            }
        }
        
        if self.gilrs.gamepads().count() > 0 {
            self.active_profile = Some("Default".to_string());
            return Some("Default".to_string());
        }
        
        None
    }
    
    pub fn update(&mut self) -> InputState {
        while let Some(_event) = self.gilrs.next_event() {
        }
        
        let profile_name = self.active_profile.clone();
        if let Some(name) = profile_name {
            if let Some(profile) = self.profiles.get(&name).cloned() {
                if let Some((_, gamepad)) = self.gilrs.gamepads().next() {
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
                    
                    self.state = InputState {
                        sticks: [throttle_normalized, roll, pitch, yaw],
                        armed,
                        mode,
                    };
                }
            }
        }
        
        self.state
    }
    
    
    fn read_axis(&self, gamepad: &Gamepad, axis: usize) -> f32 {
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
}
