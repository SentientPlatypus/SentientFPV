use fpv_core::{Quad, QuadConfig, PidConfig, State};
use fpv_rates::RateConfig;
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
        
        let sticks = [0.15f32, 0.0, 0.0, 0.0];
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
}
