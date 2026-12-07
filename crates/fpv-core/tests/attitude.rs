//! Stick-direction and rate-tracking checks in the Z-up, X-forward, Y-left body frame.
use fpv_core::{PidConfig, Quad, QuadConfig};
use fpv_rates::RateConfig;
use nalgebra::Vector3;

const HOVERISH: f32 = 0.28;

fn spun_up() -> Quad {
    let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
    for _ in 0..250 {
        q.step(0.002, [HOVERISH, 0.0, 0.0, 0.0], true);
    }
    q
}

fn hold(q: &mut Quad, sticks: [f32; 4], seconds: f32) {
    for _ in 0..(seconds / 0.002) as usize {
        q.step(0.002, sticks, true);
    }
}

#[test]
fn full_stick_rate_matches_betaflight_defaults() {
    let r = RateConfig::default();
    assert!((r.apply_roll(1.0) - 666.67).abs() < 1.0);
    assert!((r.apply_yaw(1.0) - 666.67).abs() < 1.0);
}

#[test]
fn pitch_forward_tilts_nose_down_and_flies_forward() {
    let mut q = spun_up();
    hold(&mut q, [HOVERISH, 0.0, 0.3, 0.0], 0.12);
    let nose = q.state.orientation * Vector3::x();
    assert!(nose.z < -0.1, "nose should point down, nose={nose:?}");
    hold(&mut q, [0.6, 0.0, 0.0, 0.0], 0.5);
    assert!(q.state.velocity.x > 0.5, "should accelerate forward, v={:?}", q.state.velocity);
}

#[test]
fn roll_right_banks_and_moves_right() {
    let mut q = spun_up();
    hold(&mut q, [HOVERISH, 0.3, 0.0, 0.0], 0.12);
    let left_arm = q.state.orientation * Vector3::y();
    assert!(left_arm.z > 0.1, "left side should rise, y_axis={left_arm:?}");
    hold(&mut q, [0.6, 0.0, 0.0, 0.0], 0.5);
    assert!(q.state.velocity.y < -0.5, "should drift right (-Y), v={:?}", q.state.velocity);
}

#[test]
fn yaw_right_turns_clockwise_from_above() {
    let mut q = spun_up();
    hold(&mut q, [HOVERISH, 0.0, 0.0, 0.5], 0.3);
    let wz = q.state.angular_velocity.z.to_degrees();
    assert!(wz < -100.0, "wz={wz}");
}

#[test]
fn rate_tracking_is_tight_and_stable() {
    let target = RateConfig::default().apply_roll(1.0);
    let mut q = spun_up();
    let mut peak = 0.0f32;
    for _ in 0..200 {
        q.step(0.002, [HOVERISH, 1.0, 0.0, 0.0], true);
        peak = peak.max(q.state.angular_velocity.x.to_degrees());
    }
    let settled = q.state.angular_velocity.x.to_degrees();
    assert!(peak < target * 1.2, "overshoot too large: peak={peak}, target={target}");
    assert!((settled - target).abs() < target * 0.06, "settled={settled}, target={target}");

    hold(&mut q, [HOVERISH, 0.0, 0.0, 0.0], 0.3);
    assert!(q.state.angular_velocity.x.to_degrees().abs() < 30.0);
}

#[test]
fn hovers_around_thirty_percent_throttle() {
    let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
    hold(&mut q, [0.25, 0.0, 0.0, 0.0], 1.0);
    assert!(q.state.velocity.z < 0.0, "25% should sink, vz={}", q.state.velocity.z);
    let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
    hold(&mut q, [0.35, 0.0, 0.0, 0.0], 1.0);
    assert!(q.state.velocity.z > 0.0, "35% should climb, vz={}", q.state.velocity.z);
}

#[test]
fn throttle_punch_does_not_yaw() {
    let mut q = spun_up();
    let mut max_wz: f32 = 0.0;
    for i in 0..1500 {
        let thr = if (i / 250) % 2 == 0 { 1.0 } else { 0.05 };
        q.step(0.002, [thr, 0.0, 0.0, 0.0], true);
        max_wz = max_wz.max(q.state.angular_velocity.z.abs().to_degrees());
    }
    assert!(max_wz < 15.0, "throttle punches yawed the quad at {max_wz} deg/s");
}
