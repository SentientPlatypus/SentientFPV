use bevy::prelude::*;
use fpv_core::{Quad, QuadConfig, PidConfig, State};
use fpv_input::{InputManager, InputState};
use fpv_rates::RateConfig;
use nalgebra as na;

const CAMERA_UPTILT_DEG: f32 = 30.0;
const CAMERA_FOV_DEG: f32 = 120.0;

#[derive(Resource)]
struct SimQuad {
    quad: Quad,
}

#[derive(Resource)]
struct SimInput {
    manager: Option<InputManager>,
    input_state: InputState,
    use_keyboard: bool,
    keyboard_throttle: f32,
    keyboard_roll: f32,
    keyboard_pitch: f32,
    keyboard_yaw: f32,
}

#[derive(Component)]
struct QuadEntity;

#[derive(Component)]
struct FpvCamera;

#[derive(Resource)]
struct OsdConfig {
    camera_uptilt: f32,
    camera_fov: f32,
}

fn main() {
    App::new()
        .add_plugins(DefaultPlugins.set(WindowPlugin {
            primary_window: Some(Window {
                title: "FPV Sandbox".to_string(),
                resolution: (1280., 720.).into(),
                ..default()
            }),
            ..default()
        }))
        .insert_resource(OsdConfig {
            camera_uptilt: CAMERA_UPTILT_DEG,
            camera_fov: CAMERA_FOV_DEG,
        })
        .add_systems(Startup, setup)
        .add_systems(Update, (
            handle_keyboard_input,
            update_input,
            update_physics,
            update_quad_transform,
            update_camera,
            render_osd,
        ).chain())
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
    
    let input_manager = InputManager::new().ok();
    let use_keyboard = input_manager.is_none() || !input_manager.as_ref().unwrap().has_controller();
    
    if let Some(mut manager) = input_manager.as_ref().map(|_| input_manager.clone().unwrap()) {
        manager.detect_controller();
    }
    
    commands.insert_resource(SimInput {
        manager: input_manager,
        input_state: InputState::default(),
        use_keyboard,
        keyboard_throttle: 0.0,
        keyboard_roll: 0.0,
        keyboard_pitch: 0.0,
        keyboard_yaw: 0.0,
    });
    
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
        material: materials.add(Color::srgb(0.3, 0.5, 0.3)),
        ..default()
    });
    
    for i in 0..5 {
        let x = (i as f32) * 10.0 - 20.0;
        commands.spawn(PbrBundle {
            mesh: meshes.add(Cuboid::new(0.5, 5.0, 0.5)),
            material: materials.add(Color::srgb(0.8, 0.2, 0.2)),
            transform: Transform::from_xyz(x, 2.5, 20.0),
            ..default()
        });
    }
    
    for i in 0..3 {
        let z = (i as f32) * 15.0 + 10.0;
        commands.spawn(PbrBundle {
            mesh: meshes.add(Torus::new(2.0, 0.3)),
            material: materials.add(Color::srgb(0.2, 0.2, 0.8)),
            transform: Transform::from_xyz(0.0, 3.0, z)
                .with_rotation(Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
            ..default()
        });
    }
    
    commands.spawn((
        PbrBundle {
            mesh: meshes.add(Cuboid::new(0.4, 0.1, 0.4)),
            material: materials.add(Color::srgb(0.1, 0.1, 0.1)),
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
    mut sim_input: ResMut<SimInput>,
) {
    if !sim_input.use_keyboard {
        return;
    }
    
    let throttle_step = 0.02;
    let stick_step = 0.05;
    
    if keyboard.pressed(KeyCode::Space) {
        sim_input.keyboard_throttle = (sim_input.keyboard_throttle + throttle_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::ShiftLeft) {
        sim_input.keyboard_throttle = (sim_input.keyboard_throttle - throttle_step).max(0.0);
    }
    
    if keyboard.pressed(KeyCode::KeyA) {
        sim_input.keyboard_roll = (sim_input.keyboard_roll - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyD) {
        sim_input.keyboard_roll = (sim_input.keyboard_roll + stick_step).min(1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyW) {
        sim_input.keyboard_pitch = (sim_input.keyboard_pitch + stick_step).min(1.0);
    }
    if keyboard.pressed(KeyCode::KeyS) {
        sim_input.keyboard_pitch = (sim_input.keyboard_pitch - stick_step).max(-1.0);
    }
    
    if keyboard.pressed(KeyCode::KeyQ) {
        sim_input.keyboard_yaw = (sim_input.keyboard_yaw - stick_step).max(-1.0);
    }
    if keyboard.pressed(KeyCode::KeyE) {
        sim_input.keyboard_yaw = (sim_input.keyboard_yaw + stick_step).min(1.0);
    }
    
    if keyboard.just_pressed(KeyCode::Enter) {
        sim_input.input_state.armed = !sim_input.input_state.armed;
    }
    
    if !keyboard.pressed(KeyCode::KeyA) && !keyboard.pressed(KeyCode::KeyD) {
        sim_input.keyboard_roll *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyW) && !keyboard.pressed(KeyCode::KeyS) {
        sim_input.keyboard_pitch *= 0.9;
    }
    if !keyboard.pressed(KeyCode::KeyQ) && !keyboard.pressed(KeyCode::KeyE) {
        sim_input.keyboard_yaw *= 0.9;
    }
}

fn update_input(mut sim_input: ResMut<SimInput>) {
    if let Some(manager) = &mut sim_input.manager {
        sim_input.input_state = manager.update();
    }
    
    if sim_input.use_keyboard {
        sim_input.input_state.sticks = [
            sim_input.keyboard_throttle,
            sim_input.keyboard_roll,
            sim_input.keyboard_pitch,
            sim_input.keyboard_yaw,
        ];
    }
}

fn update_physics(
    time: Res<Time>,
    sim_input: Res<SimInput>,
    mut sim_quad: ResMut<SimQuad>,
) {
    let dt = time.delta_seconds().min(0.1);
    
    sim_quad.quad.step(
        dt,
        sim_input.input_state.sticks,
        sim_input.input_state.armed,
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
    osd_config: Res<OsdConfig>,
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
        
        let uptilt = Quat::from_rotation_x(osd_config.camera_uptilt.to_radians());
        transform.rotation = base_rotation * uptilt;
    }
}

fn render_osd(
    mut gizmos: Gizmos,
    sim_quad: Res<SimQuad>,
    sim_input: Res<SimInput>,
) {
    let throttle = sim_input.input_state.sticks[0];
    let armed = sim_input.input_state.armed;
    let motors = sim_quad.quad.get_motor_outputs();
    
    let velocity = sim_quad.quad.state.velocity;
    let speed = (velocity.x.powi(2) + velocity.y.powi(2) + velocity.z.powi(2)).sqrt();
    
    info!(
        "Armed: {} | Throttle: {:.2} | Speed: {:.1} m/s | Motors: [{:.2}, {:.2}, {:.2}, {:.2}]",
        armed, throttle, speed, motors[0], motors[1], motors[2], motors[3]
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    
    #[test]
    fn test_app_builds() {
        let quad_config = QuadConfig::freestyle_5inch();
        let pid_config = PidConfig::default();
        let rate_config = RateConfig::default();
        
        let _quad = Quad::new(quad_config, pid_config, rate_config);
    }
}
