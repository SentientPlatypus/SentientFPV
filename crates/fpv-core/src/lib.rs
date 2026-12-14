use nalgebra::{Matrix3, Quaternion, UnitQuaternion, Vector3};
use serde::{Deserialize, Serialize};
use fpv_rates::RateConfig;

const GRAVITY: f32 = 9.81;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct QuadConfig {
    pub mass: f32,
    pub arm_length: f32,
    pub inertia: [f32; 3],
    pub thrust_coefficient: f32,
    pub thrust_to_weight: f32,
    pub motor_time_constant: f32,
    pub throttle_idle: f32,
    /// Legacy isotropic drag (N per m/s). Kept so old TOML configs still load; presets use 0.
    #[serde(default)]
    pub linear_drag: f32,
    /// Legacy isotropic drag (N per (m/s)^2). Kept for old TOML configs; presets use 0.
    #[serde(default)]
    pub quadratic_drag: f32,
    /// Peak fraction of thrust lost in vortex-ring-state / prop wash (0..1).
    pub prop_wash_factor: f32,
    #[serde(default)]
    pub battery_sag_enabled: bool,
    /// Air density, kg/m^3 (ISA sea level).
    #[serde(default = "default_air_density")]
    pub air_density: f32,
    /// Parasitic drag area Cd*A (m^2) along body X (nose), Y (left) and Z (up, i.e. the
    /// top-down plan area that faces the wind when the quad is pitched far forward).
    #[serde(default = "default_cda")]
    pub drag_area: [f32; 3],
    /// Rotor H-force / induced drag: F = -k * T_total * v_xy_body, k in s/m.
    #[serde(default = "default_rotor_drag")]
    pub rotor_drag_coeff: f32,
    /// Propeller pitch speed (m/s): axial airspeed at which a prop makes zero thrust.
    #[serde(default = "default_pitch_speed")]
    pub prop_pitch_speed: f32,
    /// Total rotor disc area (m^2), used for the hover induced velocity (vortex ring onset).
    #[serde(default = "default_disc_area")]
    pub rotor_disc_area: f32,
}

fn default_air_density() -> f32 { 1.225 }
fn default_cda() -> [f32; 3] { [0.007, 0.010, 0.0125] }
fn default_rotor_drag() -> f32 { 0.014 }
fn default_pitch_speed() -> f32 { 50.0 }
fn default_disc_area() -> f32 { 0.0507 }

impl QuadConfig {
    pub fn freestyle_5inch() -> Self {
        Self {
            mass: 0.65,
            arm_length: 0.11,
            inertia: [0.0025, 0.0025, 0.005],
            thrust_coefficient: 1.0e-5,
            thrust_to_weight: 10.0,
            motor_time_constant: 0.02,
            throttle_idle: 0.05,
            // Aero (see model notes on `Quad::substep`). 5" props: 4 * pi * (0.127/2)^2 = 0.0507 m^2.
            // CdA: nose-on 0.007 m^2 (~0.0065 m^2 frontal area, Cd ~1.1), side 0.010, top/plan 0.0125
            // (~0.03 m^2 plan area, Cd ~0.4: open frame, flow passes between arms and through the
            // prop discs). Level freefall terminal ~29 m/s (105 km/h).
            // Pitch speed 50 m/s ~ 4.3" pitch (0.109 m) x ~27.5k rpm loaded (6S, 2306 motor).
            // Rotor H-force k = 0.014 s/m: at hover thrust and 10 m/s in-plane airspeed that is
            // ~14% of weight. Together these give ~155 km/h level top speed at full throttle.
            linear_drag: 0.0,
            quadratic_drag: 0.0,
            prop_wash_factor: 0.3,
            battery_sag_enabled: false,
            air_density: 1.225,
            drag_area: [0.007, 0.010, 0.0125],
            rotor_drag_coeff: 0.014,
            prop_pitch_speed: 50.0,
            rotor_disc_area: 0.0507,
        }
    }
    
    pub fn cinewhoop_3inch() -> Self {
        Self {
            mass: 0.35,
            arm_length: 0.065,
            inertia: [0.0012, 0.0012, 0.0024],
            thrust_coefficient: 5.0e-6,
            thrust_to_weight: 6.0,
            motor_time_constant: 0.015,
            throttle_idle: 0.08,
            // 3" props (0.076 m): 4 * pi * 0.038^2 = 0.0181 m^2; ducts add a bit of frontal/side area.
            linear_drag: 0.0,
            quadratic_drag: 0.0,
            prop_wash_factor: 0.2,
            battery_sag_enabled: false,
            air_density: 1.225,
            drag_area: [0.0045, 0.0060, 0.0060],
            rotor_drag_coeff: 0.016,
            prop_pitch_speed: 40.0,
            rotor_disc_area: 0.0181,
        }
    }
}


impl QuadConfig {
    /// Light 5" race quad (~430 g on 6S): slimmer frame, higher-pitch props.
    pub fn race_5inch() -> Self {
        Self {
            mass: 0.43,
            inertia: [0.0016, 0.0016, 0.0031],
            drag_area: [0.0055, 0.0085, 0.0110],
            prop_pitch_speed: 56.0,
            motor_time_constant: 0.018,
            ..Self::freestyle_5inch()
        }
    }
}

impl QuadConfig {
    /// War Mode strike quad: 3.5" props on a ~150 mm X frame, 4S, blade arms. Lower-KV motors and
    /// low-pitch props (3" pitch x ~22k rpm loaded = 28 m/s pitch speed) put the full-throttle level
    /// top speed near 100 km/h instead of the 5" freestyle quad's ~165 km/h.
    pub fn strike_3p5inch() -> Self {
        Self {
            mass: 0.38,
            arm_length: 0.075,
            inertia: [0.0014, 0.0014, 0.0027],
            thrust_coefficient: 5.0e-6,
            thrust_to_weight: 4.7,
            motor_time_constant: 0.018,
            throttle_idle: 0.06,
            linear_drag: 0.0,
            quadratic_drag: 0.0,
            prop_wash_factor: 0.25,
            battery_sag_enabled: false,
            air_density: 1.225,
            // 3.5" props (0.089 m): 4 * pi * 0.0445^2 = 0.0249 m^2. Open frame plus six blade arms:
            // a little more frontal / side area than the ducted 3".
            drag_area: [0.0055, 0.0075, 0.0090],
            rotor_drag_coeff: 0.016,
            prop_pitch_speed: 28.0,
            rotor_disc_area: 0.0249,
        }
    }
}

/// Airframe presets selectable in the in-game QUAD menu.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
#[serde(rename_all = "snake_case")]
pub enum QuadPreset {
    /// 5" freestyle on 6S, no action cam.
    #[default]
    Freestyle5inch6s = 0,
    /// 5" freestyle on 6S carrying a full-size GoPro.
    Freestyle5inchGopro = 1,
    /// 5" race build.
    Race5inch = 2,
    /// 3" ducted cinewhoop on 4S.
    Cinewhoop3inch = 3,
    /// 3.5" War Mode strike quad on 4S. Used by War Mode only; not listed in the QUAD menu.
    Strike3p5inch = 4,
}

impl QuadPreset {
    pub const ALL: [QuadPreset; 4] = [
        QuadPreset::Freestyle5inch6s,
        QuadPreset::Freestyle5inchGopro,
        QuadPreset::Race5inch,
        QuadPreset::Cinewhoop3inch,
    ];

    pub fn from_index(i: u32) -> Option<Self> {
        if i == QuadPreset::Strike3p5inch as u32 {
            return Some(QuadPreset::Strike3p5inch);
        }
        Self::ALL.get(i as usize).copied()
    }

    pub fn index(self) -> u32 {
        self as u32
    }

    /// NUL-terminated display name (for the FFI).
    pub fn display_name_c(self) -> &'static str {
        match self {
            QuadPreset::Freestyle5inch6s => "5\" Freestyle 6S\0",
            QuadPreset::Freestyle5inchGopro => "5\" Freestyle 6S + GoPro\0",
            QuadPreset::Race5inch => "5\" Race 6S\0",
            QuadPreset::Cinewhoop3inch => "3\" Cinewhoop 4S\0",
            QuadPreset::Strike3p5inch => "3.5\" Strike 4S\0",
        }
    }

    pub fn display_name(self) -> &'static str {
        let s = self.display_name_c();
        &s[..s.len() - 1]
    }

    /// Airframe geometry and aero (at the preset's own reference mass).
    pub fn base_config(self) -> QuadConfig {
        match self {
            QuadPreset::Freestyle5inch6s | QuadPreset::Freestyle5inchGopro => QuadConfig::freestyle_5inch(),
            QuadPreset::Race5inch => QuadConfig::race_5inch(),
            QuadPreset::Cinewhoop3inch => QuadConfig::cinewhoop_3inch(),
            QuadPreset::Strike3p5inch => QuadConfig::strike_3p5inch(),
        }
    }
}

/// What the pilot sets in the QUAD menu. Turned into a [`QuadConfig`] by [`QuadSetup::to_config`].
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct QuadSetup {
    pub preset: QuadPreset,
    /// All-up weight in grams, battery included.
    pub auw_g: f32,
    /// Max static thrust of ONE motor+prop in grams (from the motor's thrust table at full
    /// battery). Total thrust is 4x this, so T/W = 4 * motor_thrust_g / auw_g.
    pub motor_thrust_g: f32,
    /// FPV camera uptilt in degrees (host side).
    pub camera_tilt_deg: f32,
    /// Camera field of view in degrees (host side, horizontal).
    pub fov_deg: f32,
}

impl Default for QuadSetup {
    fn default() -> Self {
        Self::for_preset(QuadPreset::Freestyle5inch6s)
    }
}

pub const AUW_MIN_G: f32 = 50.0;
pub const AUW_MAX_G: f32 = 3000.0;
pub const MOTOR_THRUST_MIN_G: f32 = 50.0;
pub const MOTOR_THRUST_MAX_G: f32 = 5000.0;

impl QuadSetup {
    pub fn for_preset(preset: QuadPreset) -> Self {
        // (AUW g, per-motor static thrust g, uptilt deg, FOV deg)
        let (auw_g, motor_thrust_g, camera_tilt_deg, fov_deg) = match preset {
            // ~370 g dry (frame, 2306 1750KV motors, stack, O3/Walksnail, 5.1" props) + 6S 1100 (~190 g).
            QuadPreset::Freestyle5inch6s => (560.0, 1650.0, 30.0, 120.0),
            // Same quad + GoPro Hero and mount (~130 g).
            QuadPreset::Freestyle5inchGopro => (690.0, 1650.0, 30.0, 120.0),
            // Race frame, analog cam, 6S 850.
            QuadPreset::Race5inch => (430.0, 1750.0, 45.0, 120.0),
            // 3" ducted on 1404-class motors + 4S 650.
            QuadPreset::Cinewhoop3inch => (330.0, 480.0, 15.0, 120.0),
            // ~240 g dry (150 mm frame, 1804-class motors, blade arms) + 4S 850 (~95 g) + blades: T/W ~4.7.
            QuadPreset::Strike3p5inch => (380.0, 450.0, 30.0, 120.0),
        };
        Self { preset, auw_g, motor_thrust_g, camera_tilt_deg, fov_deg }
    }

    pub fn mass_kg(&self) -> f32 {
        self.auw_g.clamp(AUW_MIN_G, AUW_MAX_G) / 1000.0
    }

    pub fn thrust_to_weight(&self) -> f32 {
        4.0 * self.motor_thrust_g.clamp(MOTOR_THRUST_MIN_G, MOTOR_THRUST_MAX_G) / (self.mass_kg() * 1000.0)
    }

    /// Physics config: the preset airframe with this mass and thrust. Inertia scales with mass
    /// (same frame, mass distributed the same way), drag areas and geometry are unchanged.
    pub fn to_config(&self) -> QuadConfig {
        let mut c = self.preset.base_config();
        let m = self.mass_kg();
        let k = m / c.mass;
        for i in c.inertia.iter_mut() {
            *i *= k;
        }
        c.mass = m;
        c.thrust_to_weight = self.thrust_to_weight();
        c
    }

    /// Motor command (0..1, after idle) that hovers, ignoring inflow and prop wash.
    pub fn hover_motor_command(&self) -> f32 {
        let c = self.to_config();
        let x = (1.0 / c.thrust_to_weight).sqrt();
        ((x - c.throttle_idle) / (1.0 - c.throttle_idle)).clamp(0.0, 1.0)
    }
}

/// Roll/pitch/yaw torque authority per unit inertia, per motor-command unit.
fn control_authority(c: &QuadConfig) -> [f32; 3] {
    let t_motor = c.mass * GRAVITY * c.thrust_to_weight / 4.0;
    [
        c.arm_length * t_motor / c.inertia[0],
        c.arm_length * t_motor / c.inertia[1],
        0.016 * t_motor / c.inertia[2],
    ]
}

/// Gain multipliers that give `c` the same closed-loop rate response as the reference tune
/// (PidConfig::default() on `QuadConfig::freestyle_5inch()`): like a quad that has been tuned.
pub fn pid_scale_for(c: &QuadConfig) -> [f32; 3] {
    let r = control_authority(&QuadConfig::freestyle_5inch());
    let a = control_authority(c);
    [r[0] / a[0], r[1] / a[1], r[2] / a[2]]
}

/// Everything the in-game menu edits; saved as quad_profile.toml.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize, Default)]
#[serde(default)]
pub struct Profile {
    pub quad: QuadSetup,
    pub rates: RateConfig,
}

impl Profile {
    pub fn from_toml(s: &str) -> Result<Self, toml::de::Error> {
        toml::from_str(s)
    }

    pub fn to_toml(&self) -> Result<String, toml::ser::Error> {
        toml::to_string_pretty(self)
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PidConfig {
    pub roll: PidAxis,
    pub pitch: PidAxis,
    pub yaw: PidAxis,
}

impl Default for PidConfig {
    fn default() -> Self {
        Self {
            // Units: motor command (0..1) per deg/s of rate error. D acts on measured rate.
            // ff is applied to the setpoint rate of change (Betaflight-style feedforward).
            // iterm_limit caps the I contribution in motor-command units.
            roll: PidAxis {
                p: 0.00038,
                i: 0.0009,
                d: 0.0000022,
                ff: 0.000004,
                iterm_limit: 0.25,
            },
            pitch: PidAxis {
                p: 0.00041,
                i: 0.0009,
                d: 0.0000025,
                ff: 0.000004,
                iterm_limit: 0.25,
            },
            yaw: PidAxis {
                p: 0.0018,
                i: 0.003,
                d: 0.0,
                ff: 0.0,
                iterm_limit: 0.25,
            },
        }
    }
}

impl PidConfig {
    /// Multiply P/I/D/FF per axis (roll, pitch, yaw). I-term limits stay in motor units.
    pub fn scaled(&self, k: [f32; 3]) -> Self {
        let s = |a: &PidAxis, k: f32| PidAxis { p: a.p * k, i: a.i * k, d: a.d * k, ff: a.ff * k, iterm_limit: a.iterm_limit };
        Self { roll: s(&self.roll, k[0]), pitch: s(&self.pitch, k[1]), yaw: s(&self.yaw, k[2]) }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PidAxis {
    pub p: f32,
    pub i: f32,
    pub d: f32,
    pub ff: f32,
    pub iterm_limit: f32,
}

#[derive(Debug, Clone)]
struct PidState {
    integral: f32,
    last_measurement: f32,
    last_setpoint: f32,
    d_filtered: f32,
    /// Next update takes the setpoint as-is (no feedforward kick), e.g. after a rates change.
    resync_setpoint: bool,
}

impl PidState {
    fn new() -> Self {
        Self {
            integral: 0.0,
            last_measurement: 0.0,
            last_setpoint: 0.0,
            d_filtered: 0.0,
            resync_setpoint: false,
        }
    }
    
    fn reset(&mut self) {
        self.integral = 0.0;
        self.last_measurement = 0.0;
        self.last_setpoint = 0.0;
        self.d_filtered = 0.0;
    }
    
    fn update(&mut self, setpoint: f32, measurement: f32, dt: f32, config: &PidAxis) -> f32 {
        let error = setpoint - measurement;
        if self.resync_setpoint {
            self.last_setpoint = setpoint;
            self.resync_setpoint = false;
        }

        let (d_measurement, d_setpoint) = if dt > 0.0 {
            (
                (measurement - self.last_measurement) / dt,
                (setpoint - self.last_setpoint) / dt,
            )
        } else {
            (0.0, 0.0)
        };
        self.last_measurement = measurement;
        self.last_setpoint = setpoint;

        // ~100 Hz low-pass on the D term, like a gyro D filter.
        let alpha = (dt / (dt + 1.0 / (2.0 * std::f32::consts::PI * 100.0))).clamp(0.0, 1.0);
        self.d_filtered += alpha * (d_measurement - self.d_filtered);

        let p_term = config.p * error;
        let d_term = -config.d * self.d_filtered;
        let ff_term = config.ff * d_setpoint;

        if config.i > 0.0 {
            self.integral += error * dt;
            let limit = config.iterm_limit / config.i;
            self.integral = self.integral.clamp(-limit, limit);
        }
        let i_term = config.i * self.integral;

        p_term + i_term + d_term + ff_term
    }
}

#[derive(Debug, Clone, Copy)]
pub struct State {
    pub position: Vector3<f32>,
    pub velocity: Vector3<f32>,
    pub orientation: UnitQuaternion<f32>,
    pub angular_velocity: Vector3<f32>,
}

impl Default for State {
    fn default() -> Self {
        Self {
            position: Vector3::new(0.0, 0.0, 1.0),
            velocity: Vector3::zeros(),
            orientation: UnitQuaternion::identity(),
            angular_velocity: Vector3::zeros(),
        }
    }
}

pub struct Quad {
    pub config: QuadConfig,
    pub pid_config: PidConfig,
    pub rate_config: RateConfig,
    pub state: State,
    
    motor_outputs: [f32; 4],
    motor_velocities: [f32; 4],
    
    pid_roll: PidState,
    pid_pitch: PidState,
    pid_yaw: PidState,

    /// Gains as tuned for the reference airframe; `apply_setup` rescales from these.
    base_pid_config: PidConfig,
    
    pub dt_substep: f32,
}

impl Quad {
    pub fn new(config: QuadConfig, pid_config: PidConfig, rate_config: RateConfig) -> Self {
        Self {
            config,
            base_pid_config: pid_config.clone(),
            pid_config,
            rate_config,
            state: State::default(),
            motor_outputs: [0.0; 4],
            motor_velocities: [0.0; 4],
            pid_roll: PidState::new(),
            pid_pitch: PidState::new(),
            pid_yaw: PidState::new(),
            dt_substep: 0.0005,
        }
    }
    
    pub fn reset(&mut self, state: State) {
        self.state = state;
        self.motor_outputs = [0.0; 4];
        self.motor_velocities = [0.0; 4];
        self.pid_roll.reset();
        self.pid_pitch.reset();
        self.pid_yaw.reset();
    }
    
    pub fn apply_collision_impulse(&mut self, impulse: Vector3<f32>, contact_point: Vector3<f32>) {
        self.state.velocity += impulse / self.config.mass;
        
        let r = contact_point - self.state.position;
        let angular_impulse = r.cross(&impulse);
        let inertia = Matrix3::from_diagonal(&Vector3::new(
            self.config.inertia[0],
            self.config.inertia[1],
            self.config.inertia[2],
        ));
        
        let angular_velocity_change = inertia.try_inverse().unwrap() * angular_impulse;
        self.state.angular_velocity += angular_velocity_change;
    }
    
    pub fn step(&mut self, dt: f32, sticks: [f32; 4], armed: bool) -> [f32; 4] {
        let num_substeps = (dt / self.dt_substep).ceil() as usize;
        let substep_dt = dt / num_substeps as f32;
        
        for _ in 0..num_substeps {
            self.substep(substep_dt, sticks, armed);
        }
        
        self.motor_outputs
    }
    
    fn substep(&mut self, dt: f32, sticks: [f32; 4], armed: bool) {
        let throttle = self.rate_config.apply_throttle(sticks[0]);
        let roll_setpoint = self.rate_config.apply_roll(sticks[1]);
        let pitch_setpoint = self.rate_config.apply_pitch(sticks[2]);
        // Stick right = yaw clockwise from above = negative rate about +Z (Z-up body frame).
        let yaw_setpoint = -self.rate_config.apply_yaw(sticks[3]);
        
        let body_rates = self.state.angular_velocity * 180.0 / std::f32::consts::PI;
        
        let roll_output = self.pid_roll.update(
            roll_setpoint,
            body_rates.x,
            dt,
            &self.pid_config.roll,
        );
        let pitch_output = self.pid_pitch.update(
            pitch_setpoint,
            body_rates.y,
            dt,
            &self.pid_config.pitch,
        );
        let yaw_output = self.pid_yaw.update(
            yaw_setpoint,
            body_rates.z,
            dt,
            &self.pid_config.yaw,
        );
        
        let mut motor_mix = [
            throttle + roll_output - pitch_output + yaw_output,
            throttle - roll_output - pitch_output - yaw_output,
            throttle - roll_output + pitch_output + yaw_output,
            throttle + roll_output + pitch_output - yaw_output,
        ];
        
        if armed {
            self.apply_airmode(&mut motor_mix, throttle);
        } else {
            motor_mix = [0.0; 4];
        }
        
        for i in 0..4 {
            motor_mix[i] = motor_mix[i].clamp(0.0, 1.0);
        }
        
        for i in 0..4 {
            let target = motor_mix[i];
            let alpha = 1.0 - (-dt / self.config.motor_time_constant).exp();
            self.motor_outputs[i] += alpha * (target - self.motor_outputs[i]);
        }
        if !armed {
            // Disarmed: motors are off, no idle spin and no residual spool-down thrust.
            self.motor_outputs = [0.0; 4];
        }

        // ---- Aerodynamics -------------------------------------------------------------
        // Everything below uses body-frame air-relative velocity (no wind). Body frame is
        // X forward, Y left, Z up (the rotor thrust axis).
        let cfg = &self.config;
        let v_body = self.state.orientation.inverse() * self.state.velocity;
        let v_axial = v_body.z; // airspeed along the thrust axis; > 0 = climbing through the discs
        let v_lat = (v_body.x * v_body.x + v_body.y * v_body.y).sqrt(); // in-plane airspeed

        // Per-motor static thrust: T ~ rpm^2 ~ (command)^2.
        let max_total_thrust = cfg.mass * GRAVITY * cfg.thrust_to_weight;
        let max_thrust_per_motor = max_total_thrust / 4.0;

        // Axial inflow: a prop's thrust falls linearly to zero at its pitch speed
        // (T ~ T0 * (1 - Va / Vpitch)), so top speed is set by the aerodynamics. Descending
        // (Va < 0) adds some thrust, capped. This is the dominant limit on top speed.
        let inflow = (1.0 - v_axial / cfg.prop_pitch_speed).clamp(0.0, 1.25);

        // Prop wash / vortex ring state: thrust is lost when descending through your own
        // downwash at low in-plane airspeed. Hover induced velocity v_h = sqrt(mg / (2 rho A));
        // the loss peaks around a descent rate of ~1.1 v_h (x = descent / v_h in [0.2, 2.0],
        // sin^2 bump) and washes out once in-plane airspeed exceeds ~0.8 v_h (you fly out of
        // your own wake).
        let v_h = (cfg.mass * GRAVITY / (2.0 * cfg.air_density * cfg.rotor_disc_area)).sqrt();
        let descent = (-v_axial).max(0.0) / v_h;
        let ring = if descent > 0.2 && descent < 2.0 {
            (std::f32::consts::PI * (descent - 0.2) / 1.8).sin().powi(2)
        } else {
            0.0
        };
        let wake_exit = (1.0 - v_lat / (0.8 * v_h)).clamp(0.0, 1.0);
        let prop_wash_loss = cfg.prop_wash_factor * ring * wake_exit;

        let mut thrust = [0.0f32; 4];
        for i in 0..4 {
            let static_thrust = if armed {
                let throttle_with_idle = cfg.throttle_idle + self.motor_outputs[i] * (1.0 - cfg.throttle_idle);
                max_thrust_per_motor * throttle_with_idle * throttle_with_idle
            } else {
                0.0
            };
            thrust[i] = static_thrust * inflow * (1.0 - prop_wash_loss);
            self.motor_velocities[i] = (thrust[i] / cfg.thrust_coefficient).sqrt();
        }
        let total_thrust: f32 = thrust.iter().sum();

        // Parasitic drag per body axis: F = -0.5 rho CdA v |v|.
        let half_rho = 0.5 * cfg.air_density;
        let mut drag_body = Vector3::new(
            -half_rho * cfg.drag_area[0] * v_body.x * v_body.x.abs(),
            -half_rho * cfg.drag_area[1] * v_body.y * v_body.y.abs(),
            -half_rho * cfg.drag_area[2] * v_body.z * v_body.z.abs(),
        );
        // Rotor H-force (induced/blade-flapping drag): in-plane, linear in airspeed and thrust.
        drag_body.x -= cfg.rotor_drag_coeff * total_thrust * v_body.x;
        drag_body.y -= cfg.rotor_drag_coeff * total_thrust * v_body.y;

        let thrust_world = self.state.orientation * Vector3::new(0.0, 0.0, total_thrust);
        let drag_world = self.state.orientation * drag_body;
        let gravity_force = Vector3::new(0.0, 0.0, -cfg.mass * GRAVITY);

        // Legacy isotropic drag (zero in presets).
        let speed = self.state.velocity.norm();
        let legacy = if speed > 0.0 && (cfg.linear_drag != 0.0 || cfg.quadratic_drag != 0.0) {
            -self.state.velocity / speed * (cfg.linear_drag * speed + cfg.quadratic_drag * speed * speed)
        } else {
            Vector3::zeros()
        };

        let total_force = thrust_world + gravity_force + drag_world + legacy;
        let acceleration = total_force / cfg.mass;

        self.state.velocity += acceleration * dt;
        self.state.position += self.state.velocity * dt;

        // Torques from the (inflow-scaled) per-motor thrusts.
        let arm = cfg.arm_length;
        let torque_x = arm * (thrust[0] - thrust[1] - thrust[2] + thrust[3]);
        let torque_y = arm * (-thrust[0] - thrust[1] + thrust[2] + thrust[3]);
        // Reaction torque ~ 0.016 m * thrust per prop (alternating spin directions).
        let torque_z = 0.016 * (thrust[0] - thrust[1] + thrust[2] - thrust[3]);

        let torque = Vector3::new(torque_x, torque_y, torque_z);
        let inertia = Vector3::new(
            cfg.inertia[0],
            cfg.inertia[1],
            cfg.inertia[2],
        );

        let angular_acceleration = Vector3::new(
            torque.x / inertia.x,
            torque.y / inertia.y,
            torque.z / inertia.z,
        );
        
        self.state.angular_velocity += angular_acceleration * dt;
        
        let omega_quat = Quaternion::new(
            0.0,
            self.state.angular_velocity.x,
            self.state.angular_velocity.y,
            self.state.angular_velocity.z,
        );
        let q_dot = self.state.orientation.quaternion() * omega_quat * 0.5;
        let new_quat = Quaternion::new(
            self.state.orientation.quaternion().w + q_dot.w * dt,
            self.state.orientation.quaternion().i + q_dot.i * dt,
            self.state.orientation.quaternion().j + q_dot.j * dt,
            self.state.orientation.quaternion().k + q_dot.k * dt,
        );
        self.state.orientation = UnitQuaternion::from_quaternion(new_quat);
    }
    
    fn apply_airmode(&self, motor_mix: &mut [f32; 4], _throttle: f32) {
        let min = motor_mix.iter().copied().fold(f32::INFINITY, f32::min);
        let max = motor_mix.iter().copied().fold(f32::NEG_INFINITY, f32::max);
        
        let range = max - min;
        if range <= 0.0 {
            return;
        }
        
        let scale = if max > 1.0 && min < 0.0 {
            1.0 / range
        } else if max > 1.0 {
            1.0 / (max - min.min(0.0))
        } else if min < 0.0 {
            1.0 / (max.max(1.0) - min)
        } else {
            1.0
        };
        
        if scale < 1.0 {
            let offset = if min < 0.0 {
                -min * scale
            } else if max > 1.0 {
                1.0 - max * scale
            } else {
                0.0
            };
            
            for m in motor_mix.iter_mut() {
                *m = *m * scale + offset;
            }
        }
    }
    
    /// Overwrite position/velocity/angular velocity without touching orientation,
    /// motor spool or PID state. Used by the host engine to resolve collisions.
    pub fn set_kinematics(
        &mut self,
        position: Vector3<f32>,
        velocity: Vector3<f32>,
        angular_velocity: Vector3<f32>,
    ) {
        self.state.position = position;
        self.state.velocity = velocity;
        self.state.angular_velocity = angular_velocity;
    }

    /// Swap in a new airframe (weight, thrust, preset) without touching position, attitude,
    /// motor spool or PID state. PID gains are rescaled so the rate loop responds like the
    /// reference tune (see [`pid_scale_for`]).
    pub fn apply_setup(&mut self, setup: &QuadSetup) {
        self.config = setup.to_config();
        self.pid_config = self.base_pid_config.scaled(pid_scale_for(&self.config));
    }

    /// Replace the rate profile. Resets the feedforward setpoint history so a changed curve
    /// doesn't produce a one-step FF spike.
    pub fn set_rate_config(&mut self, rates: RateConfig) {
        self.rate_config = rates;
        self.pid_roll.resync_setpoint = true;
        self.pid_pitch.resync_setpoint = true;
        self.pid_yaw.resync_setpoint = true;
    }

    pub fn get_motor_outputs(&self) -> [f32; 4] {
        self.motor_outputs
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    
    #[test]
    fn test_hover_throttle() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let mut quad = Quad::new(config, pid_config, rate_config);
        
        let hover_throttle = 0.28; // sqrt(1/TWR)=0.316 = idle + 0.95*x  =>  x ~= 0.280
        quad.state.position.z = 100.0;
        
        for _ in 0..10000 {
            quad.step(0.001, [hover_throttle, 0.0, 0.0, 0.0], true);
        }
        
        assert!((quad.state.position.z - 100.0).abs() < 20.0, "Quad should hover near start altitude, z={}", quad.state.position.z);
        assert!(quad.state.velocity.z.abs() < 1.0, "Should have reasonable vertical velocity, vz={}", quad.state.velocity.z);
    }
    
    #[test]
    fn test_pid_response() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let mut quad = Quad::new(config, pid_config, rate_config);
        
        // Check while the rate is still building; at steady rate no torque is needed.
        for _ in 0..20 {
            quad.step(0.001, [0.3, 0.5, 0.0, 0.0], true);
        }
        
        let motor_outputs = quad.get_motor_outputs();
        let motor_diff = (motor_outputs[0] + motor_outputs[3]) - (motor_outputs[1] + motor_outputs[2]);
        assert!(motor_diff.abs() > 0.01);
    }
    
    #[test]
    fn test_step_response_settling() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let roll_setpoint = rate_config.apply_roll(0.3);
        let mut quad = Quad::new(config, pid_config, rate_config);
        
        for _ in 0..5000 {
            quad.step(0.001, [0.2, 0.3, 0.0, 0.0], true);
        }
        
        let body_rates = quad.state.angular_velocity * 180.0 / std::f32::consts::PI;
        
        let error = (body_rates.x - roll_setpoint).abs();
        assert!(error < 50.0, "Step response should settle within 50 deg/s, error={}", error);
        
        let motors = quad.get_motor_outputs();
        assert!(motors.iter().all(|&m| m >= 0.0 && m <= 1.0), "Motors within range");
    }
    
    #[test]
    fn test_mixer_saturation() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let quad = Quad::new(config, pid_config, rate_config);
        
        let mut motor_mix = [1.5, -0.3, 0.8, 1.2];
        quad.apply_airmode(&mut motor_mix, 0.5);
        
        assert!(motor_mix.iter().all(|&m| m >= 0.0 && m <= 1.0), 
                "All motors should be clamped to [0, 1]: {:?}", motor_mix);
    }
    
    #[test]
    fn test_airmode_zero_throttle() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let quad = Quad::new(config, pid_config, rate_config);
        
        let mut motor_mix = [-0.5, 0.5, 0.3, -0.3];
        
        quad.apply_airmode(&mut motor_mix, 0.0);
        
        assert!(motor_mix.iter().all(|&m| m >= 0.0 && m <= 1.0), 
                "Airmode should preserve control at zero throttle: {:?}", motor_mix);
        
        let range_after = motor_mix.iter().copied().fold(f32::NEG_INFINITY, f32::max)
            - motor_mix.iter().copied().fold(f32::INFINITY, f32::min);
        
        assert!(range_after > 0.3, "Should preserve reasonable control authority");
    }
    
    #[test]
    fn test_airmode_preserves_differential() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let quad = Quad::new(config, pid_config, rate_config);
        
        let mut motor_mix = [-0.2, 0.3, 0.5, 1.2];
        let range_before = 1.2 - (-0.2);
        
        quad.apply_airmode(&mut motor_mix, 0.0);
        
        assert!(motor_mix.iter().all(|&m| m >= 0.0 && m <= 1.0));
        
        let range_after = motor_mix.iter().copied().fold(f32::NEG_INFINITY, f32::max)
            - motor_mix.iter().copied().fold(f32::INFINITY, f32::min);
        
        assert!(range_after > 0.5);
        assert!(range_after <= range_before);
    }
    
    #[test]
    fn test_motor_outputs_valid_range() {
        let config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let mut quad = Quad::new(config, pid_config, rate_config);
        
        for _ in 0..5000 {
            quad.step(0.001, [0.4, 0.8, 0.5, 0.3], true);
        }
        
        let motors = quad.get_motor_outputs();
        
        assert!(motors.iter().all(|&m| m >= 0.0 && m <= 1.0), 
                "All motors should be in valid range [0, 1]: {:?}", motors);
        
        assert!(motors.iter().any(|&m| m > 0.1), "At least one motor should be spinning");
    }
}
