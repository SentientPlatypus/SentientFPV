use bevy::prelude::*;
use fpv_core::{Quad, QuadConfig, PidConfig};
use fpv_rates::RateConfig;

const CAMERA_UPTILT_DEG: f32 = 30.0;
const CAMERA_FOV_DEG: f32 = 120.0;

#[derive(Resource)]
struct SimQuad {
    quad: Quad,
}

#[derive(Resource)]
struct InputState {
    throttle: f32,
    roll: f32,
    pitch: f32,
    yaw: f32,
    armed: bool,
}

impl Default for InputState {
    fn default() -> Self {
        Self {
            throttle: 0.0,
            roll: 0.0,
            pitch: 0.0,
            yaw: 0.0,
            armed: false,
        }
    }
}

#[derive(Component)]
struct QuadEntity;

#[derive(Component)]
struct FpvCamera;

fn main() {
    App::new()
        .add_plugins(DefaultPlugins.set(WindowPlugin {
            primary_window: Some(Window {
                title: "FPV Sandbox - Keyboard Controls".to_string(),
                resolution: (1280., 720.).into(),
                ..default()
            }),
            ..default()
        }))
        .insert_resource(InputState::default())
        .add_systems(Startup, setup)
        .add_systems(Update, (
            handle_keyboard_input,
            update_physics,
            update_quad_transform,
            update_camera,
            render_osd,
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
}

fn handle_keyboard_input(
    keyboard: Res<ButtonInput<KeyCode>>,
    mut input_state: ResMut<InputState>,
) {
    let throttle_step = 0.02;
    let stick_step = 0.05;
    
    if keyboard.pressed(KeyCode::Space) {
        input_state.throttle = (input_state.throttle + throttle_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::ShiftLeft) {
        input_state.throttle = (input_state.throttle - throttle_step).max(0.0);
    }
    
    if keyboard.pressed(KeyCode::KeyA) {
        input_state.roll = (input_state.roll - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyD) {
        input_state.roll = (input_state.roll + stick_step).min(1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyW) {
        input_state.pitch = (input_state.pitch + stick_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::KeyS) {
        input_state.pitch = (input_state.pitch - stick_step).max(-1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyQ) {
        input_state.yaw = (input_state.yaw - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyE) {
        input_state.yaw = (input_state.yaw + stick_step).min(1.0);
    }
    
    if keyboard.just_pressed(KeyCode::Enter) {
        input_state.armed = !input_state.armed;
    }
    
    if !keyboard.pressed(KeyCode::KeyA) && !keyboard.pressed(KeyCode::KeyD) {
        input_state.roll *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyW) && !keyboard.pressed(KeyCode::KeyS) {
        input_state.pitch *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyQ) && !keyboard.pressed(KeyCode::KeyE) {
        input_state.yaw *= 0.9;
    }
}

fn update_physics(
    time: Res<Time>,
    input_state: Res<InputState>,
    mut sim_quad: ResMut<SimQuad>,
) {
    let dt = time.delta_seconds().min(0.1);
    
    sim_quad.quad.step(
        dt,
        [
            input_state.throttle,
            input_state.roll,
            input_state.pitch,
            input_state.yaw,
        ],
        input_state.armed,
    );
    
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

fn render_osd(
    sim_quad: Res<SimQuad>,
    input_state: Res<InputState>,
) {
    let motors = sim_quad.quad.get_motor_outputs();
    let velocity = sim_quad.quad.state.velocity;
    let speed = (velocity.x.powi(2) + velocity.y.powi(2) + velocity.z.powi(2)).sqrt();
    
    if (speed * 10.0) as i32 % 10 == 0 {
        info!(
            "Armed: {} | Throttle: {:.2} | Speed: {:.1} m/s | Motors: [{:.2}, {:.2}, {:.2}, {:.2}] | Pos: ({:.1}, {:.1}, {:.1})",
            input_state.armed,
            input_state.throttle,
            speed,
            motors[0], motors[1], motors[2], motors[3],
            sim_quad.quad.state.position.x,
            sim_quad.quad.state.position.y,
            sim_quad.quad.state.position.z,
        );
    }
}
