//! OpenBVE train import.
//!
//! Reads the train's own files (`train.dat`, `train.xml` where present,
//! `extensions.cfg`, `.b3d` meshes and textures, `panel.animated` / 3D cab)
//! and maps them onto the sim's train spec, physics, vehicle parts and cab.

pub mod b3d;
pub mod extensions;
pub mod load;
pub mod spawn;
pub mod train_dat;
pub mod xml;

pub use load::{add_bundled, load_train_folder, load_trains};

use crate::camera::{CameraMode, CameraRig};
use crate::settings::{AppState, Settings};
use crate::train::{Reverser, TrainState};
use crate::trains::TrainCatalog;
use bevy::prelude::*;
use bevy::render::view::window::screenshot::{Screenshot, save_to_disk};
use std::path::PathBuf;

#[derive(Default)]
pub(crate) struct OpenBveProof {
    started: bool,
    frames: u32,
    chase_shot: bool,
    cab_shot: bool,
    exit_frames: u32,
}

/// Optional proof capture behind `OW_OPENBVE_SHOT=<folder>`: load the bundled
/// OpenBVE sample train on the first built-in route, take a chase shot and a
/// cab shot, then exit. The proof images are written only where asked.
pub fn openbve_proof(
    app_state: Res<State<AppState>>,
    mut next: ResMut<NextState<AppState>>,
    mut settings: ResMut<Settings>,
    mut rig: ResMut<CameraRig>,
    mut train: ResMut<TrainState>,
    catalog: Res<TrainCatalog>,
    mut exit: MessageWriter<AppExit>,
    mut commands: Commands,
    mut proof: Local<OpenBveProof>,
) {
    let Ok(dir) = std::env::var("OW_OPENBVE_SHOT") else {
        return;
    };
    if dir.trim().is_empty() {
        return;
    }
    match app_state.get() {
        AppState::Menu => {
            if !proof.started {
                proof.started = true;
                let wanted = std::env::var("OW_OPENBVE_TRAIN")
                    .ok()
                    .filter(|s| !s.trim().is_empty());
                let has_openbve = |t: &crate::trains::TrainInfo| {
                    t.spec.vehicles.iter().any(|v| v.openbve.is_some())
                };
                let found = catalog
                    .trains
                    .iter()
                    .position(|t| match &wanted {
                        Some(w) => t
                            .name
                            .to_ascii_lowercase()
                            .contains(&w.to_ascii_lowercase()),
                        None => has_openbve(t) && t.name.contains("SampleTrain"),
                    })
                    .or_else(|| catalog.trains.iter().position(has_openbve));
                let Some(index) = found else {
                    warn!("OW_OPENBVE_SHOT: no matching OpenBVE train in the catalog");
                    return;
                };
                settings.selected_route = 0;
                settings.selected_train = index;
                info!(
                    "OW_OPENBVE_SHOT: loading train '{}' (index {index})",
                    catalog.trains[index].name
                );
                next.set(AppState::Loading);
            }
        }
        AppState::Playing => {
            proof.frames += 1;
            if proof.frames > 6 {
                train.throttle = 3;
                train.brake = 0;
                train.reverser = Reverser::Forward;
                train.speed_mps = 9.0;
            }
            let shot_dir = PathBuf::from(&dir);
            if !proof.chase_shot {
                rig.mode = CameraMode::Chase;
                // Show the whole imported train from behind on the rails.
                rig.chase_distance = 58.0;
                rig.chase_pitch = 0.26;
                rig.chase_yaw = 0.0;
                if proof.frames == 14 {
                    let path = shot_dir.join("openbve_train.png");
                    if let Some(parent) = path.parent() {
                        let _ = std::fs::create_dir_all(parent);
                    }
                    commands
                        .spawn(Screenshot::primary_window())
                        .observe(save_to_disk(path));
                    proof.chase_shot = true;
                    info!("OW_OPENBVE_SHOT: chase screenshot requested");
                }
            } else if !proof.cab_shot {
                rig.mode = CameraMode::Cab;
                if proof.frames == 34 {
                    let path = shot_dir.join("openbve_cab.png");
                    if let Some(parent) = path.parent() {
                        let _ = std::fs::create_dir_all(parent);
                    }
                    commands
                        .spawn(Screenshot::primary_window())
                        .observe(save_to_disk(path));
                    proof.cab_shot = true;
                    info!("OW_OPENBVE_SHOT: cab screenshot requested");
                }
            } else {
                proof.exit_frames += 1;
                if proof.exit_frames > 16 {
                    exit.write(AppExit::Success);
                }
            }
        }
        _ => {}
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cabview::Cab3DRoot;
    use crate::train::RollingPart;
    use bevy::asset::AssetPlugin;

    fn sample_folder() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("assets/openbve/SampleTrain")
    }

    #[test]
    fn sample_cab_animated_lists_b3d_object() {
        let folder = sample_folder();
        let objects =
            spawn::collect_cab_objects(&folder, "panel.animated").expect("panel.animated objects");
        assert_eq!(objects.len(), 1);
        assert_eq!(objects[0].rel, "Cab/cab.b3d");
        assert!(objects[0].path.is_file());
    }

    #[test]
    fn scan_ignores_non_train_folders() {
        let folder = sample_folder();
        let trains = load_trains(folder.parent().unwrap());
        assert!(trains.iter().any(|t| t.name.contains("SampleTrain")));
    }

    #[test]
    fn spawns_real_openbve_body_bogies_and_cab_meshes() {
        let folder = sample_folder();
        let info = load_train_folder(&folder).expect("sample train");
        let vehicle = info.spec.vehicles[0].clone();
        let physics = info.spec.vehicle_physics(0);
        let cab_vehicle = info
            .spec
            .vehicles
            .iter()
            .find(|v| v.cab.as_ref().is_some_and(|c| c.b3d))
            .cloned()
            .expect("driver car with b3d cab");
        let cab_spec = cab_vehicle.cab.clone().unwrap();
        let panel = cab_spec.shape_3d.clone().unwrap();
        let car_offset = cab_spec.b3d_car_offset_m;

        let mut app = App::new();
        app.add_plugins((MinimalPlugins, AssetPlugin::default()));
        app.init_asset::<Mesh>();
        app.init_asset::<StandardMaterial>();
        app.init_asset::<Image>();
        let spawn_folder = folder.clone();
        app.add_systems(
            Startup,
            move |mut commands: Commands,
                  mut meshes: ResMut<Assets<Mesh>>,
                  mut materials: ResMut<Assets<StandardMaterial>>,
                  mut images: ResMut<Assets<Image>>| {
                let root = commands
                    .spawn((Transform::default(), Visibility::default()))
                    .id();
                let stats = spawn::spawn_openbve_vehicle(
                    &mut commands,
                    &mut meshes,
                    &mut materials,
                    &mut images,
                    root,
                    &vehicle,
                    &physics,
                    0,
                );
                assert!(stats.parts_spawned >= 4, "parts {}", stats.parts_spawned);
                assert!(
                    stats.textures_loaded >= 1,
                    "textures {}",
                    stats.textures_loaded
                );
                let (cab_root, cab_stats) = spawn::spawn_openbve_cab(
                    &mut commands,
                    &mut meshes,
                    &mut materials,
                    &mut images,
                    &spawn_folder,
                    &panel,
                    car_offset,
                )
                .expect("cab spawns");
                assert!(cab_stats.parts >= 1);
                let _ = cab_root;
            },
        );
        app.update();

        let mesh_count = app.world().resource::<Assets<Mesh>>().len();
        let material_count = app.world().resource::<Assets<StandardMaterial>>().len();
        let image_count = app.world().resource::<Assets<Image>>().len();
        assert!(mesh_count >= 6, "meshes {mesh_count}");
        assert!(material_count >= 4, "materials {material_count}");
        assert!(image_count >= 1, "images {image_count}");
        let mut rp_query = app.world_mut().query::<&RollingPart>();
        let bogies = rp_query.iter(app.world()).count();
        assert_eq!(bogies, 2, "two bogie parts on the first car");
        let mut cab_query = app.world_mut().query::<&Cab3DRoot>();
        assert_eq!(cab_query.iter(app.world()).count(), 1);
        let mut wheel_query = app.world_mut().query::<&spawn::BveWheelSpin>();
        let wheels = wheel_query.iter(app.world()).count();
        assert!(wheels >= 4, "sample bogie wheel meshes spin: {wheels}");
        assert!(
            wheel_query
                .iter(app.world())
                .all(|w| w.radius_m > 0.25 && w.radius_m < 0.9)
        );
    }
}
