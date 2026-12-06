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
