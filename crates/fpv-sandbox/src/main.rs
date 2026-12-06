use bevy::prelude::*;
use fpv_core::{Quad, QuadConfig, PidConfig, State};
use fpv_input::InputManager;
use fpv_rates::RateConfig;
use nalgebra as na;
use std::sync::{Arc, Mutex};

const CAMERA_UPTILT_DEG: f32 = 30.0;
const CAMERA_FOV_DEG: f32 = 120.0;

#[derive(Resource)]
struct SimQuad {
    quad: Quad,
}

#[derive(Resource)]
struct InputWrapper {
    manager: Arc<Mutex<Option<InputManager>>>,
    use_keyboard: bool,
    keyboard_throttle: f32,
    keyboard_roll: f32,
    keyboard_pitch: f32,
    keyboard_yaw: f32,
    sticks: [f32; 4],
    armed: bool,
    last_arm_button: bool,
}

impl InputWrapper {
    fn new() -> Self {
        let manager = match InputManager::new() {
            Ok(mut mgr) => {
                mgr.detect_controller();
                Some(mgr)
            }
            Err(_) => None,
        };
        
        let use_keyboard = manager.is_none();
        
        Self {
            manager: Arc::new(Mutex::new(manager)),
            use_keyboard,
            keyboard_throttle: 0.0,
            keyboard_roll: 0.0,
            keyboard_pitch: 0.0,
            keyboard_yaw: 0.0,
            sticks: [0.0; 4],
            armed: false,
            last_arm_button: false,
        }
    }
    
    fn update(&mut self) {
        if !self.use_keyboard {
            if let Ok(mut manager_guard) = self.manager.try_lock() {
                if let Some(manager) = manager_guard.as_mut() {
                    let state = manager.update();
                    self.sticks = state.sticks;
                    self.armed = state.armed;
                } else {
                    self.use_keyboard = true;
                }
            }
        }
        
        if self.use_keyboard {
            self.sticks = [
                self.keyboard_throttle,
                self.keyboard_roll,
                self.keyboard_pitch,
                self.keyboard_yaw,
            ];
        }
    }
}

#[derive(Component)]
struct QuadEntity;

#[derive(Component)]
struct FpvCamera;

#[derive(Component)]
struct OsdText;

fn main() {
    App::new()
        .add_plugins(DefaultPlugins.set(WindowPlugin {
            primary_window: Some(Window {
                title: "FPV Sandbox - Press Enter to Arm | R to Reset".to_string(),
                resolution: (1280., 720.).into(),
                ..default()
            }),
            ..default()
        }))
        .insert_resource(InputWrapper::new())
        .add_systems(Startup, setup)
        .add_systems(Update, (
            handle_keyboard_input,
            update_input,
            update_physics,
            update_quad_transform,
            update_camera,
            update_osd,
        ))
        .run();
}

fn setup(
    mut commands: Commands,
    mut meshes: ResMut<Assets<Mesh>>,
    mut materials: ResMut<Assets<StandardMaterial>>,
) {
    let quad_config = QuadConfig::freestyle_5inch();
    let pid_config = PidConfig::default();
    let rate_config = RateConfig::default();
    
    let quad = Quad::new(quad_config, pid_config, rate_config);
    commands.insert_resource(SimQuad { quad });
    
    commands.spawn(PointLightBundle {
        point_light: PointLight {
            intensity: 50000.0,
            shadows_enabled: true,
            ..default()
        },
        transform: Transform::from_xyz(10.0, 20.0, 10.0),
        ..default()
    });
    
    commands.spawn(PbrBundle {
        mesh: meshes.add(Plane3d::default().mesh().size(100.0, 100.0)),
        material: materials.add(Color::rgb(0.3, 0.5, 0.3)),
        ..default()
    });
    
    for i in 0..5 {
        let x = (i as f32) * 10.0 - 20.0;
        commands.spawn(PbrBundle {
            mesh: meshes.add(Cuboid::new(0.5, 5.0, 0.5)),
            material: materials.add(Color::rgb(0.8, 0.2, 0.2)),
            transform: Transform::from_xyz(x, 2.5, 20.0),
            ..default()
        });
    }
    
    for i in 0..3 {
        let z = (i as f32) * 15.0 + 10.0;
        commands.spawn(PbrBundle {
            mesh: meshes.add(Torus::new(2.0, 0.3)),
            material: materials.add(Color::rgb(0.2, 0.2, 0.8)),
            transform: Transform::from_xyz(0.0, 3.0, z)
                .with_rotation(Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
            ..default()
        });
    }
    
    commands.spawn((
        PbrBundle {
            mesh: meshes.add(Cuboid::new(0.4, 0.1, 0.4)),
            material: materials.add(Color::rgb(0.1, 0.1, 0.1)),
            transform: Transform::from_xyz(0.0, 1.0, 0.0),
            ..default()
        },
        QuadEntity,
    ));
    
    commands.spawn((
        Camera3dBundle {
            projection: Projection::Perspective(PerspectiveProjection {
                fov: CAMERA_FOV_DEG.to_radians(),
                ..default()
            }),
            transform: Transform::from_xyz(0.0, 1.0, 0.0),
            ..default()
        },
        FpvCamera,
    ));
    
    commands.spawn((
        TextBundle::from_section(
            "",
            TextStyle {
                font_size: 20.0,
                color: Color::WHITE,
                ..default()
            },
        )
        .with_style(Style {
            position_type: PositionType::Absolute,
            top: Val::Px(10.0),
            left: Val::Px(10.0),
            ..default()
        }),
        OsdText,
    ));
}

fn handle_keyboard_input(
    keyboard: Res<ButtonInput<KeyCode>>,
    mut input_wrapper: ResMut<InputWrapper>,
    mut sim_quad: ResMut<SimQuad>,
) {
    if !input_wrapper.use_keyboard {
        if keyboard.just_pressed(KeyCode::Enter) {
            input_wrapper.armed = !input_wrapper.armed;
        }
        
        if keyboard.just_pressed(KeyCode::KeyR) {
            let mut state = State::default();
            state.position.z = 1.0;
            sim_quad.quad.reset(state);
            input_wrapper.armed = false;
        }
        return;
    }
    
    let throttle_step = 0.02;
    let stick_step = 0.05;
    
    if keyboard.pressed(KeyCode::Space) {
        input_wrapper.keyboard_throttle = (input_wrapper.keyboard_throttle + throttle_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::ShiftLeft) {
        input_wrapper.keyboard_throttle = (input_wrapper.keyboard_throttle - throttle_step).max(0.0);
    }
    
    if keyboard.pressed(KeyCode::KeyA) {
        input_wrapper.keyboard_roll = (input_wrapper.keyboard_roll - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyD) {
        input_wrapper.keyboard_roll = (input_wrapper.keyboard_roll + stick_step).min(1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyW) {
        input_wrapper.keyboard_pitch = (input_wrapper.keyboard_pitch + stick_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::KeyS) {
        input_wrapper.keyboard_pitch = (input_wrapper.keyboard_pitch - stick_step).max(-1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyQ) {
        input_wrapper.keyboard_yaw = (input_wrapper.keyboard_yaw - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyE) {
        input_wrapper.keyboard_yaw = (input_wrapper.keyboard_yaw + stick_step).min(1.0);
    }
    
    if keyboard.just_pressed(KeyCode::Enter) {
        input_wrapper.armed = !input_wrapper.armed;
    }
    
    if keyboard.just_pressed(KeyCode::KeyR) {
        let mut state = State::default();
        state.position.z = 1.0;
        sim_quad.quad.reset(state);
        input_wrapper.armed = false;
    }
    
    if !keyboard.pressed(KeyCode::KeyA) && !keyboard.pressed(KeyCode::KeyD) {
        input_wrapper.keyboard_roll *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyW) && !keyboard.pressed(KeyCode::KeyS) {
        input_wrapper.keyboard_pitch *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyQ) && !keyboard.pressed(KeyCode::KeyE) {
        input_wrapper.keyboard_yaw *= 0.9;
    }
}

fn update_input(mut input_wrapper: ResMut<InputWrapper>) {
    input_wrapper.update();
}

fn update_physics(
    time: Res<Time>,
    input_wrapper: Res<InputWrapper>,
    mut sim_quad: ResMut<SimQuad>,
) {
    let dt = time.delta_seconds().min(0.1);
    
    sim_quad.quad.step(dt, input_wrapper.sticks, input_wrapper.armed);
    
    if sim_quad.quad.state.position.z < 0.0 {
        let mut state = sim_quad.quad.state;
        state.position.z = 0.05;
        state.velocity.z = state.velocity.z.max(0.0) * 0.5;
        state.velocity.x *= 0.8;
        state.velocity.y *= 0.8;
        sim_quad.quad.reset(state);
    }
}

fn update_quad_transform(
    sim_quad: Res<SimQuad>,
    mut query: Query<&mut Transform, With<QuadEntity>>,
) {
    if let Ok(mut transform) = query.get_single_mut() {
        let pos = &sim_quad.quad.state.position;
        let quat = &sim_quad.quad.state.orientation;
        
        transform.translation = Vec3::new(pos.x, pos.z, -pos.y);
        
        transform.rotation = Quat::from_xyzw(
            quat.quaternion().i,
            quat.quaternion().k,
            -quat.quaternion().j,
            quat.quaternion().w,
        );
    }
}

fn update_camera(
    sim_quad: Res<SimQuad>,
    mut query: Query<&mut Transform, With<FpvCamera>>,
) {
    if let Ok(mut transform) = query.get_single_mut() {
        let pos = &sim_quad.quad.state.position;
        let quat = &sim_quad.quad.state.orientation;
        
        transform.translation = Vec3::new(pos.x, pos.z, -pos.y);
        
        let base_rotation = Quat::from_xyzw(
            quat.quaternion().i,
            quat.quaternion().k,
            -quat.quaternion().j,
            quat.quaternion().w,
        );
        
        let uptilt = Quat::from_rotation_x(CAMERA_UPTILT_DEG.to_radians());
        transform.rotation = base_rotation * uptilt;
    }
}

fn update_osd(
    sim_quad: Res<SimQuad>,
    input_wrapper: Res<InputWrapper>,
    mut query: Query<&mut Text, With<OsdText>>,
) {
    if let Ok(mut text) = query.get_single_mut() {
        let motors = sim_quad.quad.get_motor_outputs();
        let velocity = sim_quad.quad.state.velocity;
        let speed = (velocity.x.powi(2) + velocity.y.powi(2) + velocity.z.powi(2)).sqrt();
        
        let roll_setpoint = sim_quad.quad.rate_config.apply_roll(input_wrapper.sticks[1]);
        let pitch_setpoint = sim_quad.quad.rate_config.apply_pitch(input_wrapper.sticks[2]);
        let yaw_setpoint = sim_quad.quad.rate_config.apply_yaw(input_wrapper.sticks[3]);
        
        let input_mode = if input_wrapper.use_keyboard {
            "KEYBOARD"
        } else {
            "CONTROLLER"
        };
        
        text.sections[0].value = format!(
            "FPV SANDBOX | Input: {}\n\
             Armed: {} | Throttle: {:.0}%\n\
             Speed: {:.1} m/s\n\
             Rate Setpoints: R:{:.0} P:{:.0} Y:{:.0} deg/s\n\
             Motors: [{:.0}% {:.0}% {:.0}% {:.0}%]\n\
             Pos: ({:.1}, {:.1}, {:.1}) m\n\
             \n\
             Controls: Enter=Arm | R=Reset\n\
             Space/Shift=Throttle | WASD=Pitch/Roll | QE=Yaw",
            input_mode,
            if input_wrapper.armed { "YES" } else { "NO" },
            input_wrapper.sticks[0] * 100.0,
            speed,
            roll_setpoint,
            pitch_setpoint,
            yaw_setpoint,
            motors[0] * 100.0,
            motors[1] * 100.0,
            motors[2] * 100.0,
            motors[3] * 100.0,
            sim_quad.quad.state.position.x,
            sim_quad.quad.state.position.y,
            sim_quad.quad.state.position.z,
        );
    }
}
