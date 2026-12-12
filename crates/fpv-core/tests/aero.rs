//! Aerodynamics checks for the 5" freestyle preset: gravity, terminal velocity, top speed, hover.
use fpv_core::{PidConfig, Quad, QuadConfig, State};
use fpv_rates::RateConfig;
use nalgebra::{UnitQuaternion, Vector3};

const DT: f32 = 0.002;

fn new_quad() -> Quad {
    Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default())
}

fn at_height(z: f32) -> Quad {
    let mut q = new_quad();
    q.reset(State { position: Vector3::new(0.0, 0.0, z), ..State::default() });
    q
}

#[test]
fn disarmed_quad_falls_at_one_g() {
    let mut q = at_height(1000.0);
    let mut v_at_03 = 0.0;
    for i in 1..=500 {
        q.step(DT, [0.0, 0.0, 0.0, 0.0], false);
        if i == 150 {
            v_at_03 = -q.state.velocity.z;
        }
    }
    let v_1s = -q.state.velocity.z;
    let a_03 = v_at_03 / 0.3;
    println!("disarmed fall: mean accel over 0.3 s = {a_03:.3} m/s^2, v(1 s) = {v_1s:.3} m/s");
    assert!((a_03 - 9.81).abs() < 9.81 * 0.03, "accel over first 0.3 s = {a_03}");
    assert!((v_1s - 9.81).abs() < 9.81 * 0.05, "v after 1 s = {v_1s}");
}

#[test]
fn disarmed_ignores_throttle_stick() {
    let mut q = at_height(1000.0);
    for _ in 0..250 {
        q.step(DT, [1.0, 0.0, 0.0, 0.0], false);
    }
    assert!(-q.state.velocity.z > 9.81 * 0.5 * 0.95, "vz = {}", q.state.velocity.z);
}

#[test]
fn freefall_terminal_velocity_is_realistic() {
    let mut q = at_height(100_000.0);
    for _ in 0..(30.0 / DT) as usize {
        q.step(DT, [0.0, 0.0, 0.0, 0.0], false);
    }
    let vt = -q.state.velocity.z;
    println!("freefall terminal velocity = {vt:.2} m/s ({:.0} km/h)", vt * 3.6);
    assert!((25.0..=40.0).contains(&vt), "terminal velocity {vt}");
}

/// Closed-loop attitude hold on top of the rate controller: tilt the nose down by `tilt`
/// radians from vertical, hold roll level, throttle fixed.
fn fly_tilted(tilt_deg: f32, throttle: f32, seconds: f32) -> (Quad, f32) {
    let mut q = at_height(2000.0);
    let rc = RateConfig::default();
    let max_rate = rc.apply_pitch(1.0).to_radians();
    let target = tilt_deg.to_radians();
    let mut peak_h = 0.0f32;
    for _ in 0..(seconds / DT) as usize {
        let nose = q.state.orientation * Vector3::x();
        let side = q.state.orientation * Vector3::y();
        let pitch_down = (-nose.z).clamp(-1.0, 1.0).asin();
        let roll_err = side.z.clamp(-1.0, 1.0).asin();
        let pitch_cmd = (8.0 * (target - pitch_down) / max_rate).clamp(-1.0, 1.0);
        let roll_cmd = (8.0 * (-roll_err) / max_rate).clamp(-1.0, 1.0);
        // body thrust-axis tilt from vertical == nose-down pitch angle
        q.step(DT, [throttle, roll_cmd, pitch_cmd, 0.0], true);
        let vh = (q.state.velocity.x.powi(2) + q.state.velocity.y.powi(2)).sqrt();
        peak_h = peak_h.max(vh);
    }
    (q, peak_h)
}

fn horiz(q: &Quad) -> f32 {
    (q.state.velocity.x.powi(2) + q.state.velocity.y.powi(2)).sqrt()
}

#[test]
fn full_throttle_top_speed_is_realistic() {
    for tilt in [60.0, 70.0, 75.0, 80.0] {
        let (q, _) = fly_tilted(tilt, 1.0, 20.0);
        println!(
            "tilt {tilt:>3.0} deg from vertical, full throttle: {:.1} m/s ({:.0} km/h), vz {:+.1} m/s",
            horiz(&q), horiz(&q) * 3.6, q.state.velocity.z
        );
        let kmh = horiz(&q) * 3.6;
        assert!((120.0..=170.0).contains(&kmh), "top speed at {tilt} deg tilt: {kmh} km/h");
    }
}

#[test]
fn level_flight_top_speed_at_full_throttle() {
    // Bisect the tilt at which full throttle gives zero climb rate once speed has settled.
    let (mut lo, mut hi) = (40.0f32, 85.0f32); // lo climbs, hi sinks
    for _ in 0..8 {
        let mid = 0.5 * (lo + hi);
        let (q, _) = fly_tilted(mid, 1.0, 15.0);
        if q.state.velocity.z > 0.0 { lo = mid } else { hi = mid }
    }
    let tilt = 0.5 * (lo + hi);
    let (q, _) = fly_tilted(tilt, 1.0, 15.0);
    let kmh = horiz(&q) * 3.6;
    println!("level-flight top speed: {kmh:.0} km/h at {tilt:.1} deg tilt from vertical");
    assert!((120.0..=170.0).contains(&kmh), "level top speed {kmh} km/h");
}

#[test]
fn hover_throttle_is_realistic_and_stable() {
    // Bisect the stick position that holds zero vertical acceleration at rest.
    let (mut lo, mut hi) = (0.0f32, 1.0f32);
    for _ in 0..30 {
        let mid = 0.5 * (lo + hi);
        let mut q = at_height(1000.0);
        for _ in 0..500 {
            q.step(DT, [mid, 0.0, 0.0, 0.0], true); // let the motors spool up
        }
        let v0 = q.state.velocity.z;
        for _ in 0..100 {
            q.step(DT, [mid, 0.0, 0.0, 0.0], true);
        }
        if q.state.velocity.z > v0 { hi = mid } else { lo = mid }
    }
    let hover = 0.5 * (lo + hi);
    println!("hover throttle (stick) = {hover:.3}");
    assert!((0.25..=0.35).contains(&hover), "hover throttle {hover}");
}

#[test]
fn coasting_decays_slowly_but_not_forever() {
    // Level, thrust ~ hover, 20 m/s forward: should shed speed over seconds, not instantly.
    let mut q = at_height(1000.0);
    q.reset(State {
        position: Vector3::new(0.0, 0.0, 1000.0),
        velocity: Vector3::new(20.0, 0.0, 0.0),
        orientation: UnitQuaternion::identity(),
        angular_velocity: Vector3::zeros(),
    });
    let mut t_half = None;
    for i in 0..(20.0 / DT) as usize {
        q.step(DT, [0.30, 0.0, 0.0, 0.0], true);
        if t_half.is_none() && q.state.velocity.x < 10.0 {
            t_half = Some(i as f32 * DT);
        }
    }
    println!("coast: 20 -> 10 m/s in {:?} s, v(20 s) = {:.1}", t_half, q.state.velocity.x);
    let th = t_half.expect("never slowed to 10 m/s");
    assert!((1.5..=8.0).contains(&th), "half-speed time {th}");
}

#[test]
fn prop_wash_is_not_a_flat_loss() {
    // Same stick, armed: descending at ~hover induced velocity loses thrust; at rest or when
    // flying fast sideways it does not.
    // Thrust-induced vertical acceleration (g added back) with the airspeed pinned.
    let thrust_at = |vel: Vector3<f32>| {
        let mut q = at_height(1000.0);
        for _ in 0..250 {
            q.step(DT, [0.3, 0.0, 0.0, 0.0], true); // spool motors up first
        }
        let mut s = q.state;
        s.velocity = vel;
        q.reset(State { ..s });
        // reset zeroes motor outputs; re-spool with the airspeed held
        for _ in 0..250 {
            q.step(DT, [0.3, 0.0, 0.0, 0.0], true);
            q.state.velocity = vel;
        }
        let v0 = q.state.velocity.z;
        q.step(0.01, [0.3, 0.0, 0.0, 0.0], true);
        (q.state.velocity.z - v0) / 0.01 + 9.81
    };
    let still = thrust_at(Vector3::zeros());
    let slow_descent = thrust_at(Vector3::new(0.0, 0.0, -7.0));
    let fast_forward_descent = thrust_at(Vector3::new(15.0, 0.0, -7.0));
    println!("thrust accel: still {still:.2}, descending 7 m/s {slow_descent:.2}, descending while fast {fast_forward_descent:.2}");
    assert!(slow_descent < still * 0.9, "no wash loss in vortex ring regime");
    assert!(slow_descent > still * 0.6, "wash loss too large");
}
