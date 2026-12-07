use fpv_core::{Quad, QuadConfig, PidConfig, State};
use fpv_rates::RateConfig;
use fpv_input::{GamepadProfile, InputManager, InputProfile, InputState};
use nalgebra::{UnitQuaternion, Vector3};
use std::ffi::{CStr, CString};
use std::os::raw::c_char;
use std::ptr;

#[repr(C)]
pub struct FpvQuadHandle {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvVector3 {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

impl From<Vector3<f32>> for FpvVector3 {
    fn from(v: Vector3<f32>) -> Self {
        Self { x: v.x, y: v.y, z: v.z }
    }
}

impl From<FpvVector3> for Vector3<f32> {
    fn from(v: FpvVector3) -> Self {
        Vector3::new(v.x, v.y, v.z)
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvQuaternion {
    pub w: f32,
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

impl From<UnitQuaternion<f32>> for FpvQuaternion {
    fn from(q: UnitQuaternion<f32>) -> Self {
        Self {
            w: q.quaternion().w,
            x: q.quaternion().i,
            y: q.quaternion().j,
            z: q.quaternion().k,
        }
    }
}

impl From<FpvQuaternion> for UnitQuaternion<f32> {
    fn from(q: FpvQuaternion) -> Self {
        UnitQuaternion::from_quaternion(nalgebra::Quaternion::new(q.w, q.x, q.y, q.z))
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvState {
    pub position: FpvVector3,
    pub velocity: FpvVector3,
    pub orientation: FpvQuaternion,
    pub angular_velocity: FpvVector3,
}

impl From<State> for FpvState {
    fn from(s: State) -> Self {
        Self {
            position: s.position.into(),
            velocity: s.velocity.into(),
            orientation: s.orientation.into(),
            angular_velocity: s.angular_velocity.into(),
        }
    }
}

impl From<FpvState> for State {
    fn from(s: FpvState) -> Self {
        Self {
            position: s.position.into(),
            velocity: s.velocity.into(),
            orientation: s.orientation.into(),
            angular_velocity: s.angular_velocity.into(),
        }
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvStepResult {
    pub state: FpvState,
    pub motor_outputs: [f32; 4],
}

#[no_mangle]
pub extern "C" fn fpv_quad_create_from_toml(
    config_toml: *const c_char,
) -> *mut FpvQuadHandle {
    if config_toml.is_null() {
        return ptr::null_mut();
    }
    
    let config_str = unsafe {
        match CStr::from_ptr(config_toml).to_str() {
            Ok(s) => s,
            Err(_) => return ptr::null_mut(),
        }
    };
    
    let quad_config = match toml::from_str::<QuadConfig>(config_str) {
        Ok(c) => c,
        Err(_) => return ptr::null_mut(),
    };
    
    let pid_config = match toml::from_str::<PidConfig>(config_str) {
        Ok(c) => c,
        Err(_) => PidConfig::default(),
    };
    
    let rate_config = match toml::from_str::<RateConfig>(config_str) {
        Ok(c) => c,
        Err(_) => RateConfig::default(),
    };
    
    let quad = Box::new(Quad::new(quad_config, pid_config, rate_config));
    Box::into_raw(quad) as *mut FpvQuadHandle
}

#[no_mangle]
pub extern "C" fn fpv_quad_create_preset(preset: *const c_char) -> *mut FpvQuadHandle {
    if preset.is_null() {
        return ptr::null_mut();
    }
    
    let preset_str = unsafe {
        match CStr::from_ptr(preset).to_str() {
            Ok(s) => s,
            Err(_) => return ptr::null_mut(),
        }
    };
    
    let quad_config = match preset_str {
        "freestyle_5inch" => QuadConfig::freestyle_5inch(),
        "cinewhoop_3inch" => QuadConfig::cinewhoop_3inch(),
        _ => return ptr::null_mut(),
    };
    
    let pid_config = PidConfig::default();
    let rate_config = RateConfig::default();
    
    let quad = Box::new(Quad::new(quad_config, pid_config, rate_config));
    Box::into_raw(quad) as *mut FpvQuadHandle
}

#[no_mangle]
pub extern "C" fn fpv_quad_destroy(handle: *mut FpvQuadHandle) {
    if !handle.is_null() {
        unsafe {
            let _ = Box::from_raw(handle as *mut Quad);
        }
    }
}

#[no_mangle]
pub extern "C" fn fpv_quad_set_rate_config(
    handle: *mut FpvQuadHandle,
    rate_config_toml: *const c_char,
) -> bool {
    if handle.is_null() || rate_config_toml.is_null() {
        return false;
    }
    
    let config_str = unsafe {
        match CStr::from_ptr(rate_config_toml).to_str() {
            Ok(s) => s,
            Err(_) => return false,
        }
    };
    
    let rate_config = match toml::from_str::<RateConfig>(config_str) {
        Ok(c) => c,
        Err(_) => return false,
    };
    
    let quad = unsafe { &mut *(handle as *mut Quad) };
    quad.rate_config = rate_config;
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_step(
    handle: *mut FpvQuadHandle,
    dt: f32,
    sticks: *const f32,
    armed: bool,
    out_result: *mut FpvStepResult,
) -> bool {
    if handle.is_null() || sticks.is_null() || out_result.is_null() {
        return false;
    }
    
    let quad = unsafe { &mut *(handle as *mut Quad) };
    let sticks_array = unsafe {
        [*sticks.offset(0), *sticks.offset(1), *sticks.offset(2), *sticks.offset(3)]
    };
    
    let motor_outputs = quad.step(dt, sticks_array, armed);
    
    unsafe {
        (*out_result).state = quad.state.into();
        (*out_result).motor_outputs = motor_outputs;
    }
    
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_reset(
    handle: *mut FpvQuadHandle,
    state: FpvState,
) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let quad = unsafe { &mut *(handle as *mut Quad) };
    quad.reset(state.into());
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_teleport(
    handle: *mut FpvQuadHandle,
    position: FpvVector3,
    orientation: FpvQuaternion,
) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let quad = unsafe { &mut *(handle as *mut Quad) };
    let mut state = quad.state;
    state.position = position.into();
    state.orientation = orientation.into();
    state.velocity = Vector3::zeros();
    state.angular_velocity = Vector3::zeros();
    quad.reset(state);
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_apply_collision_impulse(
    handle: *mut FpvQuadHandle,
    impulse: FpvVector3,
    contact_point: FpvVector3,
) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let quad = unsafe { &mut *(handle as *mut Quad) };
    quad.apply_collision_impulse(impulse.into(), contact_point.into());
    true
}

/// Overwrite position, velocity and angular velocity (world/body frames as in FpvState)
/// without resetting orientation, motor spool or PID state. For host-side collision response.
#[no_mangle]
pub extern "C" fn fpv_quad_set_kinematics(
    handle: *mut FpvQuadHandle,
    position: FpvVector3,
    velocity: FpvVector3,
    angular_velocity: FpvVector3,
) -> bool {
    if handle.is_null() {
        return false;
    }

    let quad = unsafe { &mut *(handle as *mut Quad) };
    quad.set_kinematics(position.into(), velocity.into(), angular_velocity.into());
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_get_state(
    handle: *const FpvQuadHandle,
    out_state: *mut FpvState,
) -> bool {
    if handle.is_null() || out_state.is_null() {
        return false;
    }
    
    let quad = unsafe { &*(handle as *const Quad) };
    unsafe {
        *out_state = quad.state.into();
    }
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_get_motor_outputs(
    handle: *const FpvQuadHandle,
    out_motors: *mut f32,
) -> bool {
    if handle.is_null() || out_motors.is_null() {
        return false;
    }
    
    let quad = unsafe { &*(handle as *const Quad) };
    let motors = quad.get_motor_outputs();
    
    unsafe {
        for i in 0..4 {
            *out_motors.offset(i as isize) = motors[i];
        }
    }
    true
}

#[no_mangle]
pub extern "C" fn fpv_get_version() -> *const c_char {
    static VERSION: &str = "0.1.0\0";
    VERSION.as_ptr() as *const c_char
}

#[no_mangle]
pub extern "C" fn fpv_free_string(s: *mut c_char) {
    if !s.is_null() {
        unsafe {
            let _ = CString::from_raw(s);
        }
    }
}

#[repr(C)]
pub struct FpvInputHandle {
    _private: [u8; 0],
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvInputState {
    pub throttle: f32,
    pub roll: f32,
    pub pitch: f32,
    pub yaw: f32,
    pub armed: bool,
    pub mode: u32,
}

impl From<InputState> for FpvInputState {
    fn from(s: InputState) -> Self {
        Self {
            throttle: s.sticks[0],
            roll: s.sticks[1],
            pitch: s.sticks[2],
            yaw: s.sticks[3],
            armed: s.armed,
            mode: s.mode as u32,
        }
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_create() -> *mut FpvInputHandle {
    match InputManager::new() {
        Ok(manager) => {
            let boxed = Box::new(manager);
            Box::into_raw(boxed) as *mut FpvInputHandle
        }
        Err(_) => ptr::null_mut(),
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_destroy(handle: *mut FpvInputHandle) {
    if !handle.is_null() {
        unsafe {
            let _ = Box::from_raw(handle as *mut InputManager);
        }
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_detect_controller(handle: *mut FpvInputHandle) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.detect_controller().is_some()
}

#[no_mangle]
pub extern "C" fn fpv_input_has_controller(handle: *const FpvInputHandle) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let manager = unsafe { &*(handle as *const InputManager) };
    manager.has_controller()
}

#[no_mangle]
pub extern "C" fn fpv_input_list_devices(
    handle: *const FpvInputHandle,
    out_count: *mut u32,
) -> *mut c_char {
    if handle.is_null() || out_count.is_null() {
        return ptr::null_mut();
    }
    
    let manager = unsafe { &*(handle as *const InputManager) };
    
    let devices = manager.list_devices();
    
    unsafe {
        *out_count = devices.len() as u32;
    }
    
    if devices.is_empty() {
        return ptr::null_mut();
    }
    
    let joined = devices.join("\n");
    match CString::new(joined) {
        Ok(c_str) => c_str.into_raw(),
        Err(_) => ptr::null_mut(),
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_load_profile_toml(
    handle: *mut FpvInputHandle,
    profile_toml: *const c_char,
) -> bool {
    if handle.is_null() || profile_toml.is_null() {
        return false;
    }
    
    let profile_str = unsafe {
        match CStr::from_ptr(profile_toml).to_str() {
            Ok(s) => s,
            Err(_) => return false,
        }
    };
    
    let profile = match InputProfile::from_toml(profile_str) {
        Ok(p) => p,
        Err(_) => return false,
    };
    
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.add_profile(profile.device_name.clone(), profile.clone());
    match manager.load_profile(&profile.device_name) {
        Ok(_) => true,
        Err(_) => false,
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_load_taranis_profile(handle: *mut FpvInputHandle) -> bool {
    if handle.is_null() {
        return false;
    }
    
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.load_profile("Taranis").is_ok()
}

/// Active input device: 0 = none, 1 = radio / joystick, 2 = gamepad (Xbox / XInput).
#[no_mangle]
pub extern "C" fn fpv_input_device_kind(handle: *const FpvInputHandle) -> u32 {
    if handle.is_null() {
        return 0;
    }

    let manager = unsafe { &*(handle as *const InputManager) };
    manager.device_kind().as_u32()
}

/// Button edges latched since the last call (gamepad only): bit 0 = arm toggle, bit 1 = reset,
/// bit 2 = next map, bit 3 = previous map. Reading clears them.
#[no_mangle]
pub extern "C" fn fpv_input_take_events(handle: *mut FpvInputHandle) -> u32 {
    if handle.is_null() {
        return 0;
    }

    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.take_events()
}

/// Load a gamepad mapping (see Config/gamepad.toml). Missing keys use defaults.
#[no_mangle]
pub extern "C" fn fpv_input_load_gamepad_profile_toml(
    handle: *mut FpvInputHandle,
    profile_toml: *const c_char,
) -> bool {
    if handle.is_null() || profile_toml.is_null() {
        return false;
    }

    let profile_str = unsafe {
        match CStr::from_ptr(profile_toml).to_str() {
            Ok(s) => s,
            Err(_) => return false,
        }
    };

    let profile = match GamepadProfile::from_toml(profile_str) {
        Ok(p) => p,
        Err(_) => return false,
    };

    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.set_gamepad_profile(profile);
    true
}

/// Map raw gamepad axes through the handle's gamepad.toml profile (or defaults if handle is null).
/// `left_y`/`right_y` must already be up-positive, `right`/`left` trigger 0..1. Writes sticks only;
/// armed and mode are left 0.
#[no_mangle]
pub extern "C" fn fpv_input_map_gamepad(
    handle: *const FpvInputHandle,
    left_x: f32,
    left_y: f32,
    right_x: f32,
    right_y: f32,
    left_trigger: f32,
    right_trigger: f32,
    out_state: *mut FpvInputState,
) -> bool {
    if out_state.is_null() {
        return false;
    }

    let raw = fpv_input::GamepadRaw {
        left_x,
        left_y,
        right_x,
        right_y,
        left_trigger,
        right_trigger,
    };
    let sticks = if handle.is_null() {
        GamepadProfile::default().map_sticks(&raw)
    } else {
        let manager = unsafe { &*(handle as *const InputManager) };
        manager.map_gamepad_raw(&raw)
    };

    unsafe {
        *out_state = FpvInputState {
            throttle: sticks[0],
            roll: sticks[1],
            pitch: sticks[2],
            yaw: sticks[3],
            armed: false,
            mode: 0,
        };
    }
    true
}

/// Connected gilrs devices as `"name (radio|gamepad)"` lines, for the host log.
/// Returns null if none are connected; caller must `fpv_free_string`.
#[no_mangle]
pub extern "C" fn fpv_input_describe_devices(
    handle: *const FpvInputHandle,
    out_count: *mut u32,
) -> *mut c_char {
    if handle.is_null() || out_count.is_null() {
        return ptr::null_mut();
    }

    let manager = unsafe { &*(handle as *const InputManager) };
    let devices = manager.describe_devices();

    unsafe {
        *out_count = devices.len() as u32;
    }

    if devices.is_empty() {
        return ptr::null_mut();
    }

    let joined = devices.join("\n");
    match CString::new(joined) {
        Ok(c_str) => c_str.into_raw(),
        Err(_) => ptr::null_mut(),
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_update(
    handle: *mut FpvInputHandle,
    out_state: *mut FpvInputState,
) -> bool {
    if handle.is_null() || out_state.is_null() {
        return false;
    }
    
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    let state = manager.update();
    
    unsafe {
        *out_state = state.into();
    }
    
    true
}

#[no_mangle]
pub extern "C" fn fpv_input_get_state(
    handle: *const FpvInputHandle,
    out_state: *mut FpvInputState,
) -> bool {
    if handle.is_null() || out_state.is_null() {
        return false;
    }
    
    let manager = unsafe { &*(handle as *const InputManager) };
    let state = manager.get_state();
    
    unsafe {
        *out_state = state.into();
    }
    
    true
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;
    
    #[test]
    fn test_ffi_create_destroy() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        
        assert!(!handle.is_null(), "Should create quad handle");
        
        fpv_quad_destroy(handle);
    }
    
    #[test]
    fn test_ffi_step_round_trip() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        assert!(!handle.is_null());
        
        let sticks = [0.5f32, 0.0, 0.0, 0.0];
        let mut result = FpvStepResult {
            state: FpvState {
                position: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
                velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
                orientation: FpvQuaternion { w: 1.0, x: 0.0, y: 0.0, z: 0.0 },
                angular_velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            },
            motor_outputs: [0.0; 4],
        };
        
        for _ in 0..1000 {
            let success = fpv_quad_step(
                handle,
                0.001,
                sticks.as_ptr(),
                true,
                &mut result as *mut FpvStepResult,
            );
            assert!(success, "Step should succeed");
        }
        
        assert!(result.state.position.z > 0.5, "Quad should rise with throttle");
        assert!(result.motor_outputs.iter().all(|&m| m > 0.0), "Motors should spin");
        
        fpv_quad_destroy(handle);
    }
    
    #[test]
    fn test_ffi_teleport() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        assert!(!handle.is_null());
        
        let new_pos = FpvVector3 { x: 10.0, y: 5.0, z: 2.0 };
        let new_rot = FpvQuaternion { w: 1.0, x: 0.0, y: 0.0, z: 0.0 };
        
        let success = fpv_quad_teleport(handle, new_pos, new_rot);
        assert!(success, "Teleport should succeed");
        
        let mut state = FpvState {
            position: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            orientation: FpvQuaternion { w: 1.0, x: 0.0, y: 0.0, z: 0.0 },
            angular_velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
        };
        
        let success = fpv_quad_get_state(handle, &mut state as *mut FpvState);
        assert!(success);
        
        assert!((state.position.x - 10.0).abs() < 0.01, "Position should match teleport");
        assert!((state.position.y - 5.0).abs() < 0.01);
        assert!((state.position.z - 2.0).abs() < 0.01);
        
        fpv_quad_destroy(handle);
    }
    
    #[test]
    fn test_ffi_collision_impulse() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        assert!(!handle.is_null());
        
        let mut state = FpvState {
            position: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            orientation: FpvQuaternion { w: 1.0, x: 0.0, y: 0.0, z: 0.0 },
            angular_velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
        };
        
        fpv_quad_get_state(handle, &mut state as *mut FpvState);
        
        let impulse = FpvVector3 { x: 0.0, y: 0.0, z: 1.0 };
        let contact = FpvVector3 { x: 0.0, y: 0.0, z: 1.0 };
        
        let success = fpv_quad_apply_collision_impulse(handle, impulse, contact);
        assert!(success);
        
        let mut new_state = FpvState {
            position: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
            orientation: FpvQuaternion { w: 1.0, x: 0.0, y: 0.0, z: 0.0 },
            angular_velocity: FpvVector3 { x: 0.0, y: 0.0, z: 0.0 },
        };
        
        fpv_quad_get_state(handle, &mut new_state as *mut FpvState);
        
        assert!(new_state.velocity.z > state.velocity.z, "Impulse should affect velocity");
        
        fpv_quad_destroy(handle);
    }
    
    #[test]
    fn test_ffi_rate_config() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        assert!(!handle.is_null());
        
        let rate_toml = CString::new(r#"
rate_type = "Actual"

[roll]
rc_rate = 25.0
rate = 80.0
expo = 50.0

[pitch]
rc_rate = 25.0
rate = 80.0
expo = 50.0

[yaw]
rc_rate = 20.0
rate = 70.0
expo = 40.0

[throttle]
mid = 0.5
expo = 0.0
deadband = 0.0
        "#).unwrap();
        
        let success = fpv_quad_set_rate_config(handle, rate_toml.as_ptr());
        assert!(success, "Should set rate config from TOML");
        
        fpv_quad_destroy(handle);
    }
    
    #[test]
    fn test_ffi_input_create_destroy() {
        let handle = fpv_input_create();
        assert!(!handle.is_null(), "Should create input handle");
        fpv_input_destroy(handle);
    }
    
    #[test]
    fn test_ffi_input_taranis_profile() {
        let handle = fpv_input_create();
        assert!(!handle.is_null());
        
        let success = fpv_input_load_taranis_profile(handle);
        assert!(success, "Should load Taranis profile");
        
        fpv_input_destroy(handle);
    }
    
    #[test]
    fn test_ffi_input_custom_profile() {
        let handle = fpv_input_create();
        assert!(!handle.is_null());
        
        let profile_toml = CString::new(r#"
device_name = "Test Controller"
arm_button = 4
mode_button = 5

[throttle]
axis = 2
inverted = true
min = -1.0
center = -1.0
max = 1.0
deadband = 0.0

[roll]
axis = 0
inverted = false
min = -1.0
center = 0.0
max = 1.0
deadband = 0.02

[pitch]
axis = 1
inverted = true
min = -1.0
center = 0.0
max = 1.0
deadband = 0.02

[yaw]
axis = 3
inverted = false
min = -1.0
center = 0.0
max = 1.0
deadband = 0.02

        "#).unwrap();
        
        let success = fpv_input_load_profile_toml(handle, profile_toml.as_ptr());
        assert!(success, "Should load custom profile from TOML");
        
        fpv_input_destroy(handle);
    }
    
    #[test]
    fn test_ffi_input_state_polling() {
        let handle = fpv_input_create();
        assert!(!handle.is_null());
        
        fpv_input_load_taranis_profile(handle);
        
        let mut state = FpvInputState {
            throttle: 0.0,
            roll: 0.0,
            pitch: 0.0,
            yaw: 0.0,
            armed: false,
            mode: 0,
        };
        
        let success = fpv_input_update(handle, &mut state as *mut FpvInputState);
        assert!(success, "Should update input state");
        
        assert!(state.throttle >= 0.0 && state.throttle <= 1.0, "Throttle should be normalized");
        assert!(state.roll >= -1.0 && state.roll <= 1.0, "Roll should be normalized");
        assert!(state.pitch >= -1.0 && state.pitch <= 1.0, "Pitch should be normalized");
        assert!(state.yaw >= -1.0 && state.yaw <= 1.0, "Yaw should be normalized");
        
        fpv_input_destroy(handle);
    }

    #[test]
    fn test_ffi_gamepad_profile_and_events() {
        let handle = fpv_input_create();
        assert!(!handle.is_null());

        let good = CString::new("throttle_mode = \"triggers\"\nstick_mode = 1\n").unwrap();
        assert!(fpv_input_load_gamepad_profile_toml(handle, good.as_ptr()));
        let bad = CString::new("throttle_mode = \"banana\"").unwrap();
        assert!(!fpv_input_load_gamepad_profile_toml(handle, bad.as_ptr()));

        // No device attached in CI: kind is valid and events are empty.
        assert!(fpv_input_device_kind(handle) <= 2);
        assert_eq!(fpv_input_take_events(handle), 0);
        assert_eq!(fpv_input_device_kind(std::ptr::null()), 0);
        assert_eq!(fpv_input_take_events(std::ptr::null_mut()), 0);

        fpv_input_destroy(handle);
    }

    #[test]
    fn test_ffi_map_gamepad() {
        let mut state = FpvInputState {
            throttle: 0.0,
            roll: 0.0,
            pitch: 0.0,
            yaw: 0.0,
            armed: true,
            mode: 9,
        };
        assert!(!fpv_input_map_gamepad(
            std::ptr::null(),
            0.0,
            0.0,
            0.0,
            0.0,
            0.0,
            0.0,
            std::ptr::null_mut()
        ));
        assert!(fpv_input_map_gamepad(
            std::ptr::null(),
            0.0,
            0.0,
            0.0,
            0.0,
            0.0,
            0.0,
            &mut state as *mut FpvInputState
        ));
        assert!((state.throttle - 0.5).abs() < 1e-6);
        assert_eq!((state.roll, state.pitch, state.yaw), (0.0, 0.0, 0.0));
        assert!(!state.armed && state.mode == 0);

        // Mode 2: left Y up = full throttle, right X = roll, right Y = pitch, left X = yaw.
        assert!(fpv_input_map_gamepad(
            std::ptr::null(),
            1.0,
            1.0,
            1.0,
            1.0,
            0.0,
            0.0,
            &mut state as *mut FpvInputState
        ));
        assert!((state.throttle - 1.0).abs() < 1e-6);
        assert!((state.roll - 1.0).abs() < 1e-6);
        assert!((state.pitch - 1.0).abs() < 1e-6);
        assert!((state.yaw - 1.0).abs() < 1e-6);

        let handle = fpv_input_create();
        assert!(!handle.is_null());
        let triggers = CString::new("throttle_mode = \"triggers\"\n").unwrap();
        assert!(fpv_input_load_gamepad_profile_toml(handle, triggers.as_ptr()));
        assert!(fpv_input_map_gamepad(
            handle,
            0.0,
            1.0,
            0.0,
            0.0,
            0.0,
            0.0,
            &mut state as *mut FpvInputState
        ));
        assert_eq!(state.throttle, 0.0, "stick Y is ignored in triggers mode");
        assert!(fpv_input_map_gamepad(
            handle,
            0.0,
            0.0,
            0.0,
            0.0,
            0.0,
            1.0,
            &mut state as *mut FpvInputState
        ));
        assert!((state.throttle - 1.0).abs() < 1e-6);

        let mut count = 99u32;
        let listed = fpv_input_describe_devices(handle, &mut count as *mut u32);
        // CI has no pads; a null list is fine, and a non-null list must be freed.
        if listed.is_null() {
            assert_eq!(count, 0);
        } else {
            fpv_free_string(listed);
        }
        fpv_input_destroy(handle);
    }
}
