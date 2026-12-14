//! War Mode strike airframe: a real smaller quad (3.5" on 4S) that is slower and gentler than the
//! 5" freestyle quad, with the same closed-loop rate response (rates are the pilot's, untouched).
use fpv_core::{pid_scale_for, PidConfig, Quad, QuadConfig, QuadPreset, QuadSetup, State};
use fpv_rates::RateConfig;
use nalgebra::{UnitQuaternion, Vector3};

/// Full-throttle level-flight top speed (m/s): hold a fixed nose-down attitude, let the real force
/// model (thrust with inflow, parasitic + rotor drag) settle, keep the fastest attitude that does
/// not lose height.
fn level_top_speed(setup: &QuadSetup) -> f32 {
    let mut best = 0.0f32;
    for deg in (20..=75).step_by(5) {
        let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
        q.apply_setup(setup);
        let att = UnitQuaternion::from_axis_angle(&Vector3::y_axis(), (deg as f32).to_radians());
        q.reset(State { position: Vector3::new(0.0, 0.0, 500.0), orientation: att, ..State::default() });
        for _ in 0..15000 {
            q.step(0.002, [1.0, 0.0, 0.0, 0.0], true);
            q.state.orientation = att;
            q.state.angular_velocity = Vector3::zeros();
        }
        let v = q.state.velocity;
        if v.z > -0.5 {
            best = best.max((v.x * v.x + v.y * v.y).sqrt());
        }
    }
    best
}

#[test]
fn strike_preset_is_war_only() {
    assert_eq!(QuadPreset::from_index(4), Some(QuadPreset::Strike3p5inch));
    assert!(!QuadPreset::ALL.contains(&QuadPreset::Strike3p5inch));
    assert_eq!(QuadPreset::ALL.len(), 4);
}

#[test]
fn strike_quad_is_smaller_slower_and_tuned_like_the_reference() {
    let war = QuadSetup::for_preset(QuadPreset::Strike3p5inch);
    let fs = QuadSetup::for_preset(QuadPreset::Freestyle5inch6s);
    assert!((war.thrust_to_weight() - 4.0 * 450.0 / 380.0).abs() < 1e-4);
    assert!(war.thrust_to_weight() < 0.5 * fs.thrust_to_weight());
    assert!(war.hover_motor_command() > fs.hover_motor_command() + 0.1);
    let c = war.to_config();
    assert!(c.arm_length < QuadConfig::freestyle_5inch().arm_length);
    // PID rescaled to the reference control authority: same stick-to-rotation response.
    let k = pid_scale_for(&c);
    assert!(k.iter().all(|x| x.is_finite() && *x > 0.0));

    let v_war = level_top_speed(&war);
    let v_fs = level_top_speed(&fs);
    println!("level top speed: strike {:.1} m/s ({:.0} km/h), 5in freestyle {:.1} m/s ({:.0} km/h)", v_war, v_war * 3.6, v_fs, v_fs * 3.6);
    assert!(v_war > 22.0 && v_war < 33.0, "strike top speed {v_war}");
    assert!(v_fs > 38.0, "freestyle top speed {v_fs}");
}
