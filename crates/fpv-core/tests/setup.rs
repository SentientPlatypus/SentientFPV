//! QUAD menu setup: weight / thrust -> physics config, PID rescaling, profile TOML.
use fpv_core::{pid_scale_for, PidConfig, Profile, Quad, QuadConfig, QuadPreset, QuadSetup, State};
use fpv_rates::{RateConfig, RateType};
use nalgebra::Vector3;

#[test]
fn reference_airframe_keeps_reference_tune() {
    let s = pid_scale_for(&QuadConfig::freestyle_5inch());
    for k in s {
        assert!((k - 1.0).abs() < 1e-6);
    }
}

#[test]
fn weight_and_thrust_set_thrust_to_weight_and_inertia() {
    let s = QuadSetup { auw_g: 560.0, motor_thrust_g: 1650.0, ..QuadSetup::default() };
    let c = s.to_config();
    assert!((c.mass - 0.56).abs() < 1e-6);
    assert!((c.thrust_to_weight - 4.0 * 1650.0 / 560.0).abs() < 1e-4);
    // Same frame, lighter: inertia scales with mass.
    let base = QuadConfig::freestyle_5inch();
    assert!((c.inertia[0] - base.inertia[0] * 0.56 / 0.65).abs() < 1e-7);

    // Heavier quad on the same motors: lower T/W, higher hover throttle.
    let heavy = QuadSetup { auw_g: 900.0, ..s };
    assert!(heavy.thrust_to_weight() < s.thrust_to_weight());
    assert!(heavy.hover_motor_command() > s.hover_motor_command());
}

fn hover_throttle(setup: &QuadSetup) -> f32 {
    // Bisection on a held throttle that keeps altitude for 2 s.
    let (mut lo, mut hi) = (0.05f32, 0.9f32);
    for _ in 0..18 {
        let mid = 0.5 * (lo + hi);
        let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
        q.apply_setup(setup);
        q.reset(State { position: Vector3::new(0.0, 0.0, 100.0), ..State::default() });
        for _ in 0..1000 {
            q.step(0.002, [mid, 0.0, 0.0, 0.0], true);
        }
        if q.state.position.z > 100.0 {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    0.5 * (lo + hi)
}

#[test]
fn lighter_quad_hovers_lower_and_climbs_harder() {
    let light = QuadSetup::default(); // 560 g
    let heavy = QuadSetup { auw_g: 800.0, ..light };
    let h_light = hover_throttle(&light);
    let h_heavy = hover_throttle(&heavy);
    println!("hover throttle 560 g = {h_light:.3}, 800 g = {h_heavy:.3}");
    assert!(h_light < h_heavy);
    assert!(h_light > 0.15 && h_light < 0.35, "{h_light}");
}

#[test]
fn rescaled_pid_keeps_rate_response_across_presets() {
    // Step roll to full stick and compare the rate reached after 60 ms.
    let rate_after = |setup: &QuadSetup| {
        let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
        q.apply_setup(setup);
        q.reset(State { position: Vector3::new(0.0, 0.0, 100.0), ..State::default() });
        for _ in 0..100 {
            q.step(0.002, [0.4, 0.0, 0.0, 0.0], true);
        }
        for _ in 0..30 {
            q.step(0.002, [0.4, 0.5, 0.0, 0.0], true);
        }
        q.state.angular_velocity.x.to_degrees()
    };
    let reference = rate_after(&QuadSetup { auw_g: 650.0, motor_thrust_g: 650.0 * 10.0 / 4.0, ..QuadSetup::default() });
    for p in QuadPreset::ALL {
        let r = rate_after(&QuadSetup::for_preset(p));
        println!("{:?}: roll rate after 60 ms = {r:.1} deg/s (reference {reference:.1})", p);
        assert!((r - reference).abs() < 0.15 * reference.abs(), "{p:?}: {r} vs {reference}");
    }
}

#[test]
fn apply_setup_keeps_state() {
    let mut q = Quad::new(QuadConfig::freestyle_5inch(), PidConfig::default(), RateConfig::default());
    q.reset(State { position: Vector3::new(1.0, 2.0, 30.0), velocity: Vector3::new(5.0, 0.0, 0.0), ..State::default() });
    q.apply_setup(&QuadSetup::for_preset(QuadPreset::Cinewhoop3inch));
    assert_eq!(q.state.position, Vector3::new(1.0, 2.0, 30.0));
    assert_eq!(q.state.velocity, Vector3::new(5.0, 0.0, 0.0));
    assert!((q.config.mass - 0.33).abs() < 1e-6);
}

#[test]
fn profile_toml_round_trip_and_partial_files() {
    let mut p = Profile::default();
    p.quad = QuadSetup::for_preset(QuadPreset::Race5inch);
    p.quad.auw_g = 445.0;
    p.rates.rate_type = RateType::Actual;
    p.rates.roll.rc_rate = 12.0;
    let text = p.to_toml().unwrap();
    assert_eq!(Profile::from_toml(&text).unwrap(), p);

    let partial = Profile::from_toml("[quad]\nauw_g = 600.0\n").unwrap();
    assert_eq!(partial.quad.auw_g, 600.0);
    assert_eq!(partial.quad.motor_thrust_g, QuadSetup::default().motor_thrust_g);
    assert_eq!(partial.rates, RateConfig::default());
    assert_eq!(Profile::from_toml("").unwrap(), Profile::default());
}
