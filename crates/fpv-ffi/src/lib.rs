use fpv_core::{Profile, Quad, QuadConfig, QuadPreset, QuadSetup, PidConfig, State};
use fpv_rates::{AxisRates, RateConfig, RateType, ThrottleConfig, ThrottleLimitType};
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

// ---- Radio AUX modes (arm / reset / map switching), raw channels ---------------------------

/// One AUX mode. kind: 0 = off, 1 = channel (axis, 1-based index), 2 = button (1-based index).
/// Active while the channel (-1..1 -> 1000..2000 us) or button (1000 / 2000 us) is within [min_us, max_us].
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvAuxSwitch {
    pub kind: u32,
    pub index: u32,
    pub min_us: f32,
    pub max_us: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvRadioConfig {
    pub arm_throttle_max_us: f32,
    pub arm: FpvAuxSwitch,
    pub reset: FpvAuxSwitch,
    pub map_next: FpvAuxSwitch,
    pub map_prev: FpvAuxSwitch,
}

fn aux_to_ffi(sw: &fpv_input::AuxSwitch) -> FpvAuxSwitch {
    let (kind, index) = if let Some(c) = sw.channel {
        (1, c)
    } else if let Some(b) = sw.button {
        (2, b)
    } else {
        (0, 0)
    };
    FpvAuxSwitch { kind, index, min_us: sw.min, max_us: sw.max }
}

fn aux_from_ffi(sw: &FpvAuxSwitch) -> fpv_input::AuxSwitch {
    fpv_input::AuxSwitch {
        channel: if sw.kind == 1 { Some(sw.index) } else { None },
        button: if sw.kind == 2 { Some(sw.index) } else { None },
        min: sw.min_us,
        max: sw.max_us,
    }
}

impl From<&fpv_input::RadioConfig> for FpvRadioConfig {
    fn from(c: &fpv_input::RadioConfig) -> Self {
        Self {
            arm_throttle_max_us: c.arm_throttle_max,
            arm: aux_to_ffi(&c.arm),
            reset: aux_to_ffi(&c.reset),
            map_next: aux_to_ffi(&c.map_next),
            map_prev: aux_to_ffi(&c.map_prev),
        }
    }
}

impl From<&FpvRadioConfig> for fpv_input::RadioConfig {
    fn from(c: &FpvRadioConfig) -> Self {
        Self {
            arm_throttle_max: c.arm_throttle_max_us,
            arm: aux_from_ffi(&c.arm),
            reset: aux_from_ffi(&c.reset),
            map_next: aux_from_ffi(&c.map_next),
            map_prev: aux_from_ffi(&c.map_prev),
        }
    }
}

/// Max axes / buttons in an FpvRadioSnapshot.
pub const FPV_RADIO_MAX_AXES: usize = 16;
pub const FPV_RADIO_MAX_BUTTONS: usize = 32;

/// Live view of the active device. Axes by 0-based index (CH1 = 0) in microseconds (unseen axes read
/// 1500); buttons as a bit mask (bit 0 = BTN1). arm_block: 0 = none, 1 = throttle too high,
/// 2 = arm switch must be cycled low first. sticks = the mapped throttle (0..1), roll, pitch, yaw.
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvRadioSnapshot {
    pub device_kind: u32,
    pub axis_count: u32,
    pub axis_seen_mask: u32,
    pub axis_us: [f32; 16],
    pub button_count: u32,
    pub buttons_mask: u32,
    pub buttons_seen_mask: u32,
    pub throttle_us: f32,
    pub arm_switch_on: bool,
    pub arm_block: u32,
    pub reset_active: bool,
    pub map_next_active: bool,
    pub map_prev_active: bool,
    pub sticks: [f32; 4],
}

/// Defaults: arm = CH5 1700..2100, reset = CH6 1700..2100, throttle guard 1050 us.
#[no_mangle]
pub extern "C" fn fpv_radio_config_default(out: *mut FpvRadioConfig) -> bool {
    if out.is_null() {
        return false;
    }
    unsafe { *out = (&fpv_input::RadioConfig::default()).into() };
    true
}

#[no_mangle]
pub extern "C" fn fpv_input_get_radio_config(handle: *const FpvInputHandle, out: *mut FpvRadioConfig) -> bool {
    if handle.is_null() || out.is_null() {
        return false;
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    unsafe { *out = manager.radio_config().into() };
    true
}

#[no_mangle]
pub extern "C" fn fpv_input_set_radio_config(handle: *mut FpvInputHandle, cfg: *const FpvRadioConfig) -> bool {
    if handle.is_null() || cfg.is_null() {
        return false;
    }
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.set_radio_config(unsafe { &*cfg }.into());
    true
}

/// Load Config/radio.toml text (see that file). Missing keys use defaults; false if invalid.
#[no_mangle]
pub extern "C" fn fpv_input_load_radio_config_toml(handle: *mut FpvInputHandle, toml_text: *const c_char) -> bool {
    if handle.is_null() || toml_text.is_null() {
        return false;
    }
    let text = match unsafe { CStr::from_ptr(toml_text) }.to_str() {
        Ok(s) => s,
        Err(_) => return false,
    };
    match fpv_input::RadioConfig::from_toml(text) {
        Ok(cfg) => {
            let manager = unsafe { &mut *(handle as *mut InputManager) };
            manager.set_radio_config(cfg);
            true
        }
        Err(_) => false,
    }
}

/// Current radio config as TOML (caller frees with fpv_free_string).
#[no_mangle]
pub extern "C" fn fpv_input_radio_config_to_toml(handle: *const FpvInputHandle) -> *mut c_char {
    if handle.is_null() {
        return ptr::null_mut();
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    match manager.radio_config().to_toml() {
        Ok(text) => CString::new(text).map(|c| c.into_raw()).unwrap_or(ptr::null_mut()),
        Err(_) => ptr::null_mut(),
    }
}

#[no_mangle]
pub extern "C" fn fpv_input_radio_snapshot(handle: *const FpvInputHandle, out: *mut FpvRadioSnapshot) -> bool {
    if handle.is_null() || out.is_null() {
        return false;
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    let s = manager.radio_snapshot();
    let mut snap = FpvRadioSnapshot {
        device_kind: s.device_kind.as_u32(),
        axis_count: s.raw.axis_count(),
        axis_seen_mask: s.raw.axis_seen,
        axis_us: [1500.0; 16],
        button_count: s.raw.button_count(),
        buttons_mask: s.raw.buttons,
        buttons_seen_mask: s.raw.button_seen,
        throttle_us: s.status.throttle_us,
        arm_switch_on: s.status.arm_switch_on,
        arm_block: s.status.arm_block as u32,
        reset_active: s.status.reset_active,
        map_next_active: s.status.map_next_active,
        map_prev_active: s.status.map_prev_active,
        sticks: s.sticks,
    };
    for (i, us) in snap.axis_us.iter_mut().enumerate() {
        *us = s.raw.axis_us(i);
    }
    unsafe { *out = snap };
    true
}

/// Tell the arm switch logic the game's real armed state (call every frame).
#[no_mangle]
pub extern "C" fn fpv_input_notify_armed(handle: *mut FpvInputHandle, armed: bool) {
    if handle.is_null() {
        return;
    }
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.notify_armed(armed);
}

/// Menu open: observe only (no arm / reset / map events, arm state machine frozen).
#[no_mangle]
pub extern "C" fn fpv_input_set_ui_mode(handle: *mut FpvInputHandle, ui: bool) {
    if handle.is_null() {
        return;
    }
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    manager.set_ui_mode(ui);
}

/// Name of the device currently driving the sticks, or null. Caller frees with fpv_free_string.
#[no_mangle]
pub extern "C" fn fpv_input_active_device_name(handle: *const FpvInputHandle) -> *mut c_char {
    if handle.is_null() {
        return ptr::null_mut();
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    let name = manager.active_device_name();
    if name.is_empty() {
        return ptr::null_mut();
    }
    CString::new(name).map(|c| c.into_raw()).unwrap_or(ptr::null_mut())
}

/// What the active radio's USB HID report declares ("WGI HID 0483:5710: 8 axes / 24 buttons / 0 hats"),
/// or null. Caller frees with fpv_free_string.
#[no_mangle]
pub extern "C" fn fpv_input_hid_summary(handle: *const FpvInputHandle) -> *mut c_char {
    if handle.is_null() {
        return ptr::null_mut();
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    let s = manager.hid_summary();
    if s.is_empty() {
        return ptr::null_mut();
    }
    CString::new(s).map(|c| c.into_raw()).unwrap_or(ptr::null_mut())
}

/// Radio stick mapping of the active profile (profile axis index, inversion, deadband), in the order
/// throttle, roll, pitch, yaw. Read-only: shown in SETTINGS > CONTROLS.
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvStickMap {
    pub axis: [u32; 4],
    pub inverted: [bool; 4],
    pub deadband: [f32; 4],
}

#[no_mangle]
pub extern "C" fn fpv_input_get_stick_map(handle: *const FpvInputHandle, out: *mut FpvStickMap) -> bool {
    if handle.is_null() || out.is_null() {
        return false;
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    let profile = manager.radio_profile();
    let m = [profile.throttle, profile.roll, profile.pitch, profile.yaw];
    let mut map = FpvStickMap { axis: [0; 4], inverted: [false; 4], deadband: [0.0; 4] };
    for i in 0..4 {
        map.axis[i] = m[i].axis as u32;
        map.inverted[i] = m[i].inverted;
        map.deadband[i] = m[i].deadband;
    }
    unsafe { *out = map };
    true
}

/// Gamepad mapping (Config/gamepad.toml) as plain numbers. throttle_mode: 0 = stick, 1 = triggers.
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FpvGamepadConfig {
    pub throttle_mode: u32,
    pub stick_mode: u32,
    pub deadzone: f32,
    pub trigger_deadzone: f32,
    pub throttle_stick_cross_deadzone: f32,
    pub invert_throttle: bool,
    pub invert_roll: bool,
    pub invert_pitch: bool,
    pub invert_yaw: bool,
}

#[no_mangle]
pub extern "C" fn fpv_input_get_gamepad_config(handle: *const FpvInputHandle, out: *mut FpvGamepadConfig) -> bool {
    if handle.is_null() || out.is_null() {
        return false;
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    let p = manager.gamepad_profile();
    unsafe {
        *out = FpvGamepadConfig {
            throttle_mode: if p.throttle_mode == fpv_input::ThrottleMode::Triggers { 1 } else { 0 },
            stick_mode: if p.stick_mode == 1 { 1 } else { 2 },
            deadzone: p.deadzone,
            trigger_deadzone: p.trigger_deadzone,
            throttle_stick_cross_deadzone: p.throttle_stick_cross_deadzone,
            invert_throttle: p.invert_throttle,
            invert_roll: p.invert_roll,
            invert_pitch: p.invert_pitch,
            invert_yaw: p.invert_yaw,
        };
    }
    true
}

#[no_mangle]
pub extern "C" fn fpv_input_set_gamepad_config(handle: *mut FpvInputHandle, cfg: *const FpvGamepadConfig) -> bool {
    if handle.is_null() || cfg.is_null() {
        return false;
    }
    let c = unsafe { &*cfg };
    let manager = unsafe { &mut *(handle as *mut InputManager) };
    let mut p = manager.gamepad_profile().clone();
    p.throttle_mode = if c.throttle_mode == 1 { fpv_input::ThrottleMode::Triggers } else { fpv_input::ThrottleMode::Stick };
    p.stick_mode = if c.stick_mode == 1 { 1 } else { 2 };
    p.deadzone = c.deadzone.clamp(0.0, 0.5);
    p.trigger_deadzone = c.trigger_deadzone.clamp(0.0, 0.5);
    p.throttle_stick_cross_deadzone = c.throttle_stick_cross_deadzone.clamp(0.0, 0.6);
    p.invert_throttle = c.invert_throttle;
    p.invert_roll = c.invert_roll;
    p.invert_pitch = c.invert_pitch;
    p.invert_yaw = c.invert_yaw;
    manager.set_gamepad_profile(p);
    true
}

/// Current gamepad mapping as TOML (caller frees with fpv_free_string).
#[no_mangle]
pub extern "C" fn fpv_input_gamepad_config_to_toml(handle: *const FpvInputHandle) -> *mut c_char {
    if handle.is_null() {
        return ptr::null_mut();
    }
    let manager = unsafe { &*(handle as *const InputManager) };
    match manager.gamepad_profile().to_toml() {
        Ok(text) => CString::new(text).map(|c| c.into_raw()).unwrap_or(ptr::null_mut()),
        Err(_) => ptr::null_mut(),
    }
}

// ---- Rates / quad setup (in-game config menu) -------------------------------------------

/// One axis in Betaflight CLI units: rc_rate = `roll_rc_rate` (1..255), srate = `roll_srate`
/// (0..255), expo = `roll_expo` (0..100), rate_limit = `roll_rate_limit` (200..1998).
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FpvAxisRates {
    pub rc_rate: f32,
    pub srate: f32,
    pub expo: f32,
    pub rate_limit: f32,
}

/// A Betaflight rate profile. rates_type: 0 BETAFLIGHT, 1 RACEFLIGHT, 2 KISS, 3 ACTUAL, 4 QUICK.
/// thr_mid / thr_expo are 0..1 (Configurator values). throttle_limit_type: 0 OFF, 1 SCALE, 2 CLIP.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FpvRates {
    pub rates_type: u32,
    pub roll: FpvAxisRates,
    pub pitch: FpvAxisRates,
    pub yaw: FpvAxisRates,
    pub thr_mid: f32,
    pub thr_expo: f32,
    pub throttle_limit_type: u32,
    pub throttle_limit_percent: f32,
    pub quick_rates_rc_expo: bool,
}

/// Airframe: preset 0 = 5" freestyle 6S, 1 = 5" freestyle + GoPro, 2 = 5" race, 3 = 3" cinewhoop.
/// auw_g = all-up weight incl. battery; motor_thrust_g = max static thrust of one motor.
/// camera_tilt_deg / fov_deg are used by the host only.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FpvQuadSetup {
    pub preset: u32,
    pub auw_g: f32,
    pub motor_thrust_g: f32,
    pub camera_tilt_deg: f32,
    pub fov_deg: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FpvProfile {
    pub quad: FpvQuadSetup,
    pub rates: FpvRates,
}

/// Derived numbers shown in the QUAD tab.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FpvQuadStats {
    pub thrust_to_weight: f32,
    /// Motor command that hovers (0..1), ignoring inflow / prop wash.
    pub hover_motor: f32,
    pub mass_kg: f32,
    pub max_thrust_n: f32,
}

impl From<AxisRates> for FpvAxisRates {
    fn from(a: AxisRates) -> Self {
        Self { rc_rate: a.rc_rate, srate: a.rate, expo: a.expo, rate_limit: a.rate_limit }
    }
}

impl From<FpvAxisRates> for AxisRates {
    fn from(a: FpvAxisRates) -> Self {
        Self { rc_rate: a.rc_rate, rate: a.srate, expo: a.expo, rate_limit: a.rate_limit }
    }
}

impl From<&RateConfig> for FpvRates {
    fn from(r: &RateConfig) -> Self {
        Self {
            rates_type: r.rate_type.index(),
            roll: r.roll.into(),
            pitch: r.pitch.into(),
            yaw: r.yaw.into(),
            thr_mid: r.throttle.mid,
            thr_expo: r.throttle.expo,
            throttle_limit_type: r.throttle.limit_type as u32,
            throttle_limit_percent: r.throttle.limit_percent,
            quick_rates_rc_expo: r.quick_rates_rc_expo,
        }
    }
}

impl FpvRates {
    fn to_config(&self, deadband: f32) -> RateConfig {
        RateConfig {
            rate_type: RateType::from_index(self.rates_type).unwrap_or(RateType::Betaflight),
            roll: self.roll.into(),
            pitch: self.pitch.into(),
            yaw: self.yaw.into(),
            throttle: ThrottleConfig {
                mid: self.thr_mid.clamp(0.0, 1.0),
                expo: self.thr_expo.clamp(0.0, 1.0),
                deadband,
                limit_type: ThrottleLimitType::from_index(self.throttle_limit_type),
                limit_percent: self.throttle_limit_percent.clamp(25.0, 100.0),
            },
            quick_rates_rc_expo: self.quick_rates_rc_expo,
        }
    }
}

impl From<QuadSetup> for FpvQuadSetup {
    fn from(q: QuadSetup) -> Self {
        Self {
            preset: q.preset.index(),
            auw_g: q.auw_g,
            motor_thrust_g: q.motor_thrust_g,
            camera_tilt_deg: q.camera_tilt_deg,
            fov_deg: q.fov_deg,
        }
    }
}

impl From<FpvQuadSetup> for QuadSetup {
    fn from(q: FpvQuadSetup) -> Self {
        Self {
            preset: QuadPreset::from_index(q.preset).unwrap_or_default(),
            auw_g: q.auw_g,
            motor_thrust_g: q.motor_thrust_g,
            camera_tilt_deg: q.camera_tilt_deg,
            fov_deg: q.fov_deg,
        }
    }
}

impl From<&Profile> for FpvProfile {
    fn from(p: &Profile) -> Self {
        Self { quad: p.quad.into(), rates: (&p.rates).into() }
    }
}

impl FpvProfile {
    fn to_profile(&self) -> Profile {
        Profile { quad: self.quad.into(), rates: self.rates.to_config(0.0) }
    }
}

unsafe fn c_str<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    CStr::from_ptr(p).to_str().ok()
}

fn to_c_string(s: String) -> *mut c_char {
    match CString::new(s) {
        Ok(c) => c.into_raw(),
        Err(_) => ptr::null_mut(),
    }
}

/// Default rate profile (Betaflight type, RC Rate 1.00, Super Rate 0.70, Expo 0).
#[no_mangle]
pub extern "C" fn fpv_rates_default(out_rates: *mut FpvRates) -> bool {
    if out_rates.is_null() {
        return false;
    }
    unsafe { *out_rates = (&RateConfig::default()).into() };
    true
}

/// Configurator defaults for one rates type (all ~670 deg/s at full stick).
#[no_mangle]
pub extern "C" fn fpv_rates_type_default_axis(rates_type: u32, out_axis: *mut FpvAxisRates) -> bool {
    let Some(t) = RateType::from_index(rates_type) else { return false };
    if out_axis.is_null() {
        return false;
    }
    unsafe { *out_axis = t.default_axis().into() };
    true
}

/// Setpoint in deg/s for axis 0 = roll, 1 = pitch, 2 = yaw at stick -1..1.
#[no_mangle]
pub extern "C" fn fpv_rates_eval(rates: *const FpvRates, axis: u32, stick: f32) -> f32 {
    if rates.is_null() {
        return 0.0;
    }
    let cfg = unsafe { &*rates }.to_config(0.0);
    cfg.apply_axis_index(axis.min(2) as usize, stick)
}

/// Configurator "Max Vel [deg/s]" for an axis.
#[no_mangle]
pub extern "C" fn fpv_rates_max(rates: *const FpvRates, axis: u32) -> f32 {
    fpv_rates_eval(rates, axis, 1.0)
}

/// Throttle stick 0..1 -> throttle 0..1 (thr_mid / thr_expo curve + throttle limit).
#[no_mangle]
pub extern "C" fn fpv_rates_eval_throttle(rates: *const FpvRates, stick: f32) -> f32 {
    if rates.is_null() {
        return stick;
    }
    unsafe { &*rates }.to_config(0.0).apply_throttle(stick)
}

/// Apply the rate settings in a Betaflight CLI `diff` / `dump` (or pasted `set` lines) to
/// `inout_rates`. Returns the number of settings applied (0 = nothing recognised).
#[no_mangle]
pub extern "C" fn fpv_rates_import_betaflight_cli(text: *const c_char, inout_rates: *mut FpvRates) -> u32 {
    if inout_rates.is_null() {
        return 0;
    }
    let Some(text) = (unsafe { c_str(text) }) else { return 0 };
    let mut cfg = unsafe { &*inout_rates }.to_config(0.0);
    let n = cfg.apply_betaflight_cli(text);
    unsafe { *inout_rates = (&cfg).into() };
    n as u32
}

/// The rates as Betaflight CLI `set` lines. Caller must `fpv_free_string`.
#[no_mangle]
pub extern "C" fn fpv_rates_to_betaflight_cli(rates: *const FpvRates) -> *mut c_char {
    if rates.is_null() {
        return ptr::null_mut();
    }
    to_c_string(unsafe { &*rates }.to_config(0.0).to_betaflight_cli())
}

/// Replace the quad's rate profile (takes effect on the next step; motors/PID state kept).
#[no_mangle]
pub extern "C" fn fpv_quad_set_rates(handle: *mut FpvQuadHandle, rates: *const FpvRates) -> bool {
    if handle.is_null() || rates.is_null() {
        return false;
    }
    let quad = unsafe { &mut *(handle as *mut Quad) };
    let deadband = quad.rate_config.throttle.deadband;
    quad.set_rate_config(unsafe { &*rates }.to_config(deadband));
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_get_rates(handle: *const FpvQuadHandle, out_rates: *mut FpvRates) -> bool {
    if handle.is_null() || out_rates.is_null() {
        return false;
    }
    let quad = unsafe { &*(handle as *const Quad) };
    unsafe { *out_rates = (&quad.rate_config).into() };
    true
}

/// Number of airframe presets.
#[no_mangle]
pub extern "C" fn fpv_quad_preset_count() -> u32 {
    QuadPreset::ALL.len() as u32
}

/// Static, NUL-terminated preset name ("5\" Freestyle 6S", ...). Do not free.
#[no_mangle]
pub extern "C" fn fpv_quad_preset_name(preset: u32) -> *const c_char {
    match QuadPreset::from_index(preset) {
        Some(p) => p.display_name_c().as_ptr() as *const c_char,
        None => ptr::null(),
    }
}

/// Default weight / thrust / camera for a preset.
#[no_mangle]
pub extern "C" fn fpv_quad_setup_default(preset: u32, out_setup: *mut FpvQuadSetup) -> bool {
    let Some(p) = QuadPreset::from_index(preset) else { return false };
    if out_setup.is_null() {
        return false;
    }
    unsafe { *out_setup = QuadSetup::for_preset(p).into() };
    true
}

#[no_mangle]
pub extern "C" fn fpv_quad_setup_stats(setup: *const FpvQuadSetup, out_stats: *mut FpvQuadStats) -> bool {
    if setup.is_null() || out_stats.is_null() {
        return false;
    }
    let s: QuadSetup = unsafe { *setup }.into();
    let c = s.to_config();
    unsafe {
        *out_stats = FpvQuadStats {
            thrust_to_weight: c.thrust_to_weight,
            hover_motor: s.hover_motor_command(),
            mass_kg: c.mass,
            max_thrust_n: c.mass * 9.81 * c.thrust_to_weight,
        };
    }
    true
}

/// Swap the airframe (weight, thrust, preset aero/geometry; inertia scales with weight, PID
/// gains are rescaled to keep the reference rate response). Position/attitude/motors kept.
#[no_mangle]
pub extern "C" fn fpv_quad_set_config(handle: *mut FpvQuadHandle, setup: *const FpvQuadSetup) -> bool {
    if handle.is_null() || setup.is_null() {
        return false;
    }
    let quad = unsafe { &mut *(handle as *mut Quad) };
    quad.apply_setup(&unsafe { *setup }.into());
    true
}

/// Current physics mass (kg) and thrust-to-weight, for checking a set_config round trip.
#[no_mangle]
pub extern "C" fn fpv_quad_get_mass_twr(handle: *const FpvQuadHandle, out_mass_kg: *mut f32, out_twr: *mut f32) -> bool {
    if handle.is_null() || out_mass_kg.is_null() || out_twr.is_null() {
        return false;
    }
    let quad = unsafe { &*(handle as *const Quad) };
    unsafe {
        *out_mass_kg = quad.config.mass;
        *out_twr = quad.config.thrust_to_weight;
    }
    true
}

#[no_mangle]
pub extern "C" fn fpv_profile_default(out_profile: *mut FpvProfile) -> bool {
    if out_profile.is_null() {
        return false;
    }
    unsafe { *out_profile = (&Profile::default()).into() };
    true
}

/// Parse quad_profile.toml. Missing keys take defaults. On a parse error `out_profile` is
/// left untouched and false is returned.
#[no_mangle]
pub extern "C" fn fpv_profile_from_toml(toml_text: *const c_char, out_profile: *mut FpvProfile) -> bool {
    if out_profile.is_null() {
        return false;
    }
    let Some(text) = (unsafe { c_str(toml_text) }) else { return false };
    match Profile::from_toml(text) {
        Ok(p) => {
            unsafe { *out_profile = (&p).into() };
            true
        }
        Err(_) => false,
    }
}

/// Serialize a profile as TOML. Caller must `fpv_free_string`.
#[no_mangle]
pub extern "C" fn fpv_profile_to_toml(profile: *const FpvProfile) -> *mut c_char {
    if profile.is_null() {
        return ptr::null_mut();
    }
    let p = unsafe { &*profile }.to_profile();
    match p.to_toml() {
        Ok(s) => to_c_string(format!(
            "# SentientFPV quad profile (written by the in-game menu: Esc / P / gamepad D-pad Up).\n\
             # Rates are Betaflight CLI units; see the RATES tab.\n{s}"
        )),
        Err(_) => ptr::null_mut(),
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
    #[test]
    fn test_ffi_rates_round_trip_and_eval() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        assert!(!handle.is_null());

        let mut rates: FpvRates = unsafe { std::mem::zeroed() };
        assert!(fpv_rates_default(&mut rates));
        assert!((fpv_rates_max(&rates, 0) - 666.667).abs() < 0.1);

        rates.rates_type = 3; // ACTUAL
        assert!(fpv_rates_type_default_axis(3, &mut rates.roll));
        rates.pitch = rates.roll;
        rates.yaw = FpvAxisRates { rc_rate: 10.0, srate: 50.0, expo: 20.0, rate_limit: 1998.0 };
        rates.thr_mid = 0.4;
        rates.thr_expo = 0.3;
        rates.throttle_limit_type = 1;
        rates.throttle_limit_percent = 90.0;
        assert!((fpv_rates_max(&rates, 0) - 670.0).abs() < 0.01);
        assert!((fpv_rates_max(&rates, 2) - 500.0).abs() < 0.01);
        assert!((fpv_rates_eval_throttle(&rates, 1.0) - 0.9).abs() < 1e-4);

        assert!(fpv_quad_set_rates(handle, &rates));
        let mut back: FpvRates = unsafe { std::mem::zeroed() };
        assert!(fpv_quad_get_rates(handle, &mut back));
        assert_eq!(rates, back);

        // The sim uses them: full right roll converges near 670 deg/s.
        let mut result: FpvStepResult = unsafe { std::mem::zeroed() };
        let sticks = [0.4f32, 1.0, 0.0, 0.0];
        for _ in 0..400 {
            fpv_quad_step(handle, 0.002, sticks.as_ptr(), true, &mut result);
        }
        let roll_dps = result.state.angular_velocity.x.to_degrees();
        assert!((roll_dps - 670.0).abs() < 40.0, "roll rate {roll_dps}");
        fpv_quad_destroy(handle);
    }

    #[test]
    fn test_ffi_set_config() {
        let preset = CString::new("freestyle_5inch").unwrap();
        let handle = fpv_quad_create_preset(preset.as_ptr());
        let mut setup: FpvQuadSetup = unsafe { std::mem::zeroed() };
        assert!(fpv_quad_setup_default(0, &mut setup));
        assert_eq!(setup.auw_g, 560.0);
        setup.auw_g = 600.0;
        setup.motor_thrust_g = 1500.0;
        assert!(fpv_quad_set_config(handle, &setup));
        let (mut m, mut twr) = (0.0f32, 0.0f32);
        assert!(fpv_quad_get_mass_twr(handle, &mut m, &mut twr));
        assert!((m - 0.6).abs() < 1e-6);
        assert!((twr - 10.0).abs() < 1e-4);

        let mut stats: FpvQuadStats = unsafe { std::mem::zeroed() };
        assert!(fpv_quad_setup_stats(&setup, &mut stats));
        assert!((stats.thrust_to_weight - 10.0).abs() < 1e-4);
        assert!(stats.hover_motor > 0.2 && stats.hover_motor < 0.35);

        assert_eq!(fpv_quad_preset_count(), 4);
        for i in 0..4 {
            let name = unsafe { CStr::from_ptr(fpv_quad_preset_name(i)) }.to_str().unwrap();
            assert!(!name.is_empty());
        }
        // Index 4 is the War Mode strike airframe: addressable, but not one of the QUAD menu presets.
        let war = unsafe { CStr::from_ptr(fpv_quad_preset_name(4)) }.to_str().unwrap();
        assert!(war.contains("Strike"));
        assert!(fpv_quad_setup_default(4, &mut setup));
        assert_eq!(setup.preset, 4);
        assert!(fpv_quad_set_config(handle, &setup));
        assert!(fpv_quad_get_mass_twr(handle, &mut m, &mut twr));
        assert!((m - 0.38).abs() < 1e-6);
        assert!(fpv_quad_preset_name(5).is_null());
        assert!(!fpv_quad_setup_default(9, &mut setup));
        fpv_quad_destroy(handle);
    }

    #[test]
    fn test_ffi_struct_layout_matches_header() {
        // Sizes the committed C header produces (checked with a C++ compiler on the header).
        assert_eq!(std::mem::size_of::<FpvAxisRates>(), 16);
        assert_eq!(std::mem::size_of::<FpvRates>(), 72);
        assert_eq!(std::mem::size_of::<FpvQuadSetup>(), 20);
        assert_eq!(std::mem::size_of::<FpvProfile>(), 92);
    }

    #[test]
    fn test_ffi_profile_toml_and_cli() {
        let mut p: FpvProfile = unsafe { std::mem::zeroed() };
        assert!(fpv_profile_default(&mut p));
        p.quad.auw_g = 615.0;
        p.quad.camera_tilt_deg = 38.0;
        p.rates.rates_type = 4;
        p.rates.roll.rc_rate = 120.0;
        let text = fpv_profile_to_toml(&p);
        assert!(!text.is_null());
        let mut back: FpvProfile = unsafe { std::mem::zeroed() };
        assert!(fpv_profile_from_toml(text, &mut back));
        fpv_free_string(text);
        assert_eq!(p, back);

        let bad = CString::new("quad = 3 = 4").unwrap();
        let before = back;
        assert!(!fpv_profile_from_toml(bad.as_ptr(), &mut back));
        assert_eq!(before, back);

        let cli = CString::new("rateprofile 0\nset rates_type = ACTUAL\nset roll_rc_rate = 12\nset roll_srate = 85\nset thr_mid = 30\n").unwrap();
        let n = fpv_rates_import_betaflight_cli(cli.as_ptr(), &mut p.rates);
        assert_eq!(n, 4);
        assert_eq!(p.rates.rates_type, 3);
        assert!((p.rates.thr_mid - 0.3).abs() < 1e-6);
        assert!((fpv_rates_max(&p.rates, 0) - 850.0).abs() < 0.01);

        let out = fpv_rates_to_betaflight_cli(&p.rates);
        let out_str = unsafe { CStr::from_ptr(out) }.to_str().unwrap().to_string();
        fpv_free_string(out);
        assert!(out_str.contains("set rates_type = ACTUAL"));
        assert!(out_str.contains("set roll_rc_rate = 12"));
    }
    #[test]
    fn radio_config_ffi_round_trip() {
        let handle = fpv_input_create();
        assert!(!handle.is_null());

        let mut cfg = unsafe { std::mem::zeroed::<FpvRadioConfig>() };
        assert!(fpv_input_get_radio_config(handle, &mut cfg));
        assert_eq!((cfg.arm.kind, cfg.arm.index), (1, 5), "arm defaults to CH5");
        assert_eq!((cfg.reset.kind, cfg.reset.index), (1, 6), "reset defaults to CH6");
        assert_eq!(cfg.map_next.kind, 0);
        assert_eq!((cfg.arm.min_us, cfg.arm.max_us), (1700.0, 2100.0));
        assert_eq!(cfg.arm_throttle_max_us, 1050.0);

        // Switch arm to a button and change the range via the struct.
        cfg.arm = FpvAuxSwitch { kind: 2, index: 3, min_us: 1700.0, max_us: 2100.0 };
        assert!(fpv_input_set_radio_config(handle, &cfg));
        let mut back = unsafe { std::mem::zeroed::<FpvRadioConfig>() };
        assert!(fpv_input_get_radio_config(handle, &mut back));
        assert_eq!((back.arm.kind, back.arm.index), (2, 3));

        // TOML out and back in.
        let toml = fpv_input_radio_config_to_toml(handle);
        assert!(!toml.is_null());
        let text = unsafe { CStr::from_ptr(toml) }.to_str().unwrap().to_string();
        fpv_free_string(toml);
        assert!(text.contains("button = 3"), "{}", text);
        let src = CString::new("arm = { channel = 8 }\n").unwrap();
        assert!(fpv_input_load_radio_config_toml(handle, src.as_ptr()));
        assert!(fpv_input_get_radio_config(handle, &mut back));
        assert_eq!((back.arm.kind, back.arm.index), (1, 8));
        let bad = CString::new("arm = nonsense").unwrap();
        assert!(!fpv_input_load_radio_config_toml(handle, bad.as_ptr()));

        let mut snap = unsafe { std::mem::zeroed::<FpvRadioSnapshot>() };
        assert!(fpv_input_radio_snapshot(handle, &mut snap));
        assert_eq!(snap.axis_us[4], 1500.0);
        assert_eq!(snap.arm_block, 0);
        fpv_input_notify_armed(handle, true);
        fpv_input_set_ui_mode(handle, true);
        fpv_input_set_ui_mode(handle, false);

        let mut sticks = unsafe { std::mem::zeroed::<FpvStickMap>() };
        assert!(fpv_input_get_stick_map(handle, &mut sticks));
        let mut pad = unsafe { std::mem::zeroed::<FpvGamepadConfig>() };
        assert!(fpv_input_get_gamepad_config(handle, &mut pad));
        assert_eq!((pad.throttle_mode, pad.stick_mode), (0, 2));
        pad.invert_pitch = true;
        pad.deadzone = 0.1;
        assert!(fpv_input_set_gamepad_config(handle, &pad));
        let toml = fpv_input_gamepad_config_to_toml(handle);
        let text = unsafe { CStr::from_ptr(toml) }.to_str().unwrap().to_string();
        fpv_free_string(toml);
        assert!(text.contains("invert_pitch = true"), "{}", text);

        fpv_input_destroy(handle);
        assert!(!fpv_input_get_radio_config(std::ptr::null(), &mut back));
    }

}
