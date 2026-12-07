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
    pub linear_drag: f32,
    pub quadratic_drag: f32,
    pub prop_wash_factor: f32,
    #[serde(default)]
    pub battery_sag_enabled: bool,
}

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
            linear_drag: 0.5,
            quadratic_drag: 0.8,
            prop_wash_factor: 0.3,
            battery_sag_enabled: false,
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
            linear_drag: 0.8,
            quadratic_drag: 1.2,
            prop_wash_factor: 0.2,
            battery_sag_enabled: false,
        }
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
}

impl PidState {
    fn new() -> Self {
        Self {
            integral: 0.0,
            last_measurement: 0.0,
            last_setpoint: 0.0,
            d_filtered: 0.0,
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
    
    pub dt_substep: f32,
}

impl Quad {
    pub fn new(config: QuadConfig, pid_config: PidConfig, rate_config: RateConfig) -> Self {
        Self {
            config,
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
        
        let max_total_thrust = self.config.mass * GRAVITY * self.config.thrust_to_weight;
        let max_thrust_per_motor = max_total_thrust / 4.0;
        
        for i in 0..4 {
            let throttle_with_idle = self.config.throttle_idle 
                + self.motor_outputs[i] * (1.0 - self.config.throttle_idle);
            // Prop thrust ~ rpm^2 and rpm ~ motor command, so thrust is quadratic in command.
            let thrust = max_thrust_per_motor * throttle_with_idle * throttle_with_idle;
            self.motor_velocities[i] = (thrust / self.config.thrust_coefficient).sqrt();
        }
        
        let total_thrust: f32 = self.motor_velocities.iter()
            .map(|&v| self.config.thrust_coefficient * v * v)
            .sum();
        
        let prop_wash_loss = if self.state.velocity.z < -1.0 {
            self.config.prop_wash_factor * (-self.state.velocity.z / 5.0).min(1.0)
        } else {
            0.0
        };
        let effective_thrust = total_thrust * (1.0 - prop_wash_loss);
        
        let thrust_body = Vector3::new(0.0, 0.0, effective_thrust);
        let thrust_world = self.state.orientation * thrust_body;
        let gravity_force = Vector3::new(0.0, 0.0, -self.config.mass * GRAVITY);
        
        let vel_norm = self.state.velocity.norm();
        let drag = if vel_norm > 0.0 {
            -self.state.velocity.normalize() * (
                self.config.linear_drag * vel_norm +
                self.config.quadratic_drag * vel_norm * vel_norm
            )
        } else {
            Vector3::zeros()
        };
        
        let total_force = thrust_world + gravity_force + drag;
        let acceleration = total_force / self.config.mass;
        
        self.state.velocity += acceleration * dt;
        self.state.position += self.state.velocity * dt;
        
        let arm = self.config.arm_length;
        let k = self.config.thrust_coefficient;
        let torque_x = arm * k * (
            self.motor_velocities[0].powi(2) - self.motor_velocities[1].powi(2) -
            self.motor_velocities[2].powi(2) + self.motor_velocities[3].powi(2)
        );
        let torque_y = arm * k * (
            -self.motor_velocities[0].powi(2) - self.motor_velocities[1].powi(2) +
            self.motor_velocities[2].powi(2) + self.motor_velocities[3].powi(2)
        );
        
        let drag_coefficient = k * 0.016;
        let torque_z = drag_coefficient * (
            self.motor_velocities[0].powi(2) - self.motor_velocities[1].powi(2) +
            self.motor_velocities[2].powi(2) - self.motor_velocities[3].powi(2)
        );
        
        let torque = Vector3::new(torque_x, torque_y, torque_z);
        let inertia = Vector3::new(
            self.config.inertia[0],
            self.config.inertia[1],
            self.config.inertia[2],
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
        
        let hover_throttle = 0.30;
        
        for _ in 0..10000 {
            quad.step(0.001, [hover_throttle, 0.0, 0.0, 0.0], true);
        }
        
        assert!(quad.state.position.z > 0.5, "Quad should hover above ground, z={}", quad.state.position.z);
        assert!(quad.state.velocity.z.abs() < 3.0, "Should have reasonable vertical velocity, vz={}", quad.state.velocity.z);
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
