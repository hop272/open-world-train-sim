//! Spawns OpenBVE `.b3d` body, bogie and cab models into Bevy.
//!
//! Body meshes keep their authored coordinates (origin car centre on the rail
//! top). Bogies become `RollingPart`s so they follow their own bogie frame on
//! the rails; the wheels modelled inside the bogie/body therefore sit on the
//! rail top at `y = 0`.

use super::b3d::{self, B3dPart};
use super::load::resolve_file_ci;
use crate::cabview::Cab3DRoot;
use crate::content;
use crate::physics::REFERENCE_HEIGHT_M;
use crate::physics::VehiclePhysics;
use crate::settings::SessionEntity;
use crate::texture_util::mip_image;
use crate::train::{RollingPart, TrainState};
use crate::trains::VehicleSpec;
use bevy::{
    asset::RenderAssetUsages,
    mesh::{Indices, PrimitiveTopology},
    prelude::*,
};
use std::collections::HashMap;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default)]
pub struct SpawnStats {
    pub parts_spawned: usize,
    pub textures_loaded: usize,
    pub textures_missing: usize,
}

/// A wheel mesh inside an OpenBVE body or bogie object. Its local transform
/// is re-centred on the wheel and spun from the vehicle's own travel distance.
#[derive(Component, Debug, Clone)]
pub struct BveWheelSpin {
    pub car_index: usize,
    pub radius_m: f32,
    /// +1 for normal orientation, -1 when a parent is rotated 180 degrees.
    pub sign: f32,
}

/// Rotate OpenBVE wheel meshes about their axle from each car's travel.
pub fn update_bve_wheel_spins(
    state: Res<TrainState>,
    mut wheels: Query<(&BveWheelSpin, &mut Transform)>,
) {
    for (wheel, mut transform) in &mut wheels {
        let Some(car) = state.runtime.cars.get(wheel.car_index) else {
            continue;
        };
        let angle =
            crate::physics::sim::wheel_spin_rad(car.wheel_distance_m, wheel.radius_m) * wheel.sign;
        transform.rotation = Quat::from_rotation_x(angle);
    }
}

/// Find a wheel-like cylinder in one B3D section: thin across the car (X),
/// round in the vertical/longitudinal plane, sitting near the rail.
fn detect_wheel(part: &B3dPart) -> Option<(Vec3, f32)> {
    if part.positions.is_empty() {
        return None;
    }
    let mut min = Vec3::splat(f32::INFINITY);
    let mut max = Vec3::splat(f32::NEG_INFINITY);
    for p in &part.positions {
        let v = Vec3::from_array(*p);
        min = min.min(v);
        max = max.max(v);
    }
    let ext = max - min;
    let centre = (min + max) * 0.5;
    if !(ext.is_finite() && centre.is_finite()) {
        return None;
    }
    // Wheel axis is the car's lateral X axis. The rim is round in Y/Z.
    if ext.x > 0.40 || ext.y < 0.50 || ext.z < 0.50 {
        return None;
    }
    let ry = ext.y * 0.5;
    let rz = ext.z * 0.5;
    if (ry - rz).abs() > ry.max(rz) * 0.18 {
        return None;
    }
    let radius = (ry + rz) * 0.5;
    if !(0.25..=0.90).contains(&radius) {
        return None;
    }
    if (centre.y - radius).abs() > 0.20 || centre.y < 0.10 || centre.y > 1.0 {
        return None;
    }
    // Reject boxes that merely have wheel-like bounds: rim vertices must sit
    // on one circle in the Y/Z plane (cap centre vertices are allowed).
    for p in &part.positions {
        let dy = p[1] - centre.y;
        let dz = p[2] - centre.z;
        let rho = (dy * dy + dz * dz).sqrt();
        if rho > radius * 0.2 && (rho - radius).abs() > radius * 0.22 {
            return None;
        }
    }
    Some((centre, radius))
}

fn keyed_texture(
    roots: &[PathBuf],
    texture: &str,
    transparent: Option<[u8; 3]>,
    images: &mut Assets<Image>,
    cache: &mut HashMap<String, Option<Handle<Image>>>,
) -> Option<Handle<Image>> {
    let key = format!("{}|{:?}", texture.to_ascii_lowercase(), transparent);
    if let Some(hit) = cache.get(&key) {
        return hit.clone();
    }
    let loaded = match crate::openrails::shapes::load_route_texture_in(roots, texture) {
        Ok(Some((w, h, mut pixels))) => {
            if let Some(key_color) = transparent {
                for p in pixels.chunks_exact_mut(4) {
                    if (p[0] as i32 - key_color[0] as i32).abs() <= 6
                        && (p[1] as i32 - key_color[1] as i32).abs() <= 6
                        && (p[2] as i32 - key_color[2] as i32).abs() <= 6
                    {
                        p[3] = 0;
                    }
                }
            }
            let handle = images.add(mip_image(w, h, pixels, true, 4, false));
            Some(handle)
        }
        _ => {
            content::problem(
                "Textures",
                format!(
                    "OpenBVE texture {texture} not found or could not be decoded in {}; using a flat material for that part",
                    roots
                        .first()
                        .map(|r| r.display().to_string())
                        .unwrap_or_default()
                ),
            );
            None
        }
    };
    cache.insert(key, loaded.clone());
    loaded
}

fn material_for(
    part: &B3dPart,
    roots: &[PathBuf],
    images: &mut Assets<Image>,
    materials: &mut Assets<StandardMaterial>,
    cache: &mut HashMap<String, Option<Handle<Image>>>,
    stats: &mut SpawnStats,
) -> Handle<StandardMaterial> {
    let color = part.color;
    let mut material = StandardMaterial {
        base_color: Color::srgb_u8(color[0], color[1], color[2])
            .with_alpha(color[3] as f32 / 255.0),
        perceptual_roughness: 0.68,
        metallic: 0.0,
        // B3D Face culling is not needed for our scenes; double-sided avoids
        // invisible single-sided panels on content authored on Windows.
        cull_mode: None,
        ..default()
    };
    if part.texture.is_some() {
        material.base_color =
            Color::srgb_u8(color[0], color[1], color[2]).with_alpha(color[3] as f32 / 255.0);
    }
    if let Some(texture) = &part.texture {
        if let Some(handle) = keyed_texture(roots, texture, part.transparent, images, cache) {
            stats.textures_loaded += 1;
            material.base_color_texture = Some(handle);
        } else {
            stats.textures_missing += 1;
            // A missing texture uses a neutral body colour instead of white.
            material.base_color = Color::srgb(0.42, 0.45, 0.48);
        }
    }
    if part.additive {
        material.alpha_mode = AlphaMode::Add;
    } else if part.transparent.is_some() || color[3] < 250 {
        material.alpha_mode = AlphaMode::Mask(0.35);
    }
    if part.emissive != [0, 0, 0] {
        material.emissive = LinearRgba::rgb(
            part.emissive[0] as f32 / 255.0,
            part.emissive[1] as f32 / 255.0,
            part.emissive[2] as f32 / 255.0,
        );
    }
    materials.add(material)
}

fn build_part_mesh(part: &B3dPart, centre: Vec3) -> Mesh {
    let positions: Vec<[f32; 3]> = part
        .positions
        .iter()
        .map(|p| [p[0] - centre.x, p[1] - centre.y, p[2] - centre.z])
        .collect();
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_attribute(Mesh::ATTRIBUTE_NORMAL, part.normals.clone());
    mesh.insert_attribute(Mesh::ATTRIBUTE_UV_0, part.uvs.clone());
    mesh.insert_indices(Indices::U32(part.indices.clone()));
    mesh
}

/// Load a `.b3d` file and spawn it under `parent` (or top-level when None).
#[allow(clippy::too_many_arguments)]
pub fn spawn_b3d_model(
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    folder: &Path,
    rel: &str,
    parent: Option<Entity>,
    transform: Transform,
    rolling: Option<RollingPart>,
    wheel_context: Option<(usize, f32)>,
    stats: &mut SpawnStats,
) -> Result<Entity, String> {
    let path = resolve_file_ci(folder, rel)
        .ok_or_else(|| format!("object {rel} not found in {}", folder.display()))?;
    let text = super::xml::read_text(&path)?;
    let model = b3d::parse(&text);
    if model.parts.is_empty() {
        return Err(format!("{rel}: no faces in B3D object"));
    }
    let object_dir = path
        .parent()
        .map(Path::to_path_buf)
        .unwrap_or_else(|| folder.to_path_buf());
    let roots = vec![object_dir, folder.to_path_buf()];
    let mut cache: HashMap<String, Option<Handle<Image>>> = HashMap::new();

    let root = if let Some(rp) = rolling {
        commands.spawn((rp, transform, Visibility::default())).id()
    } else {
        commands.spawn((transform, Visibility::default())).id()
    };
    struct Child {
        mesh: Handle<Mesh>,
        material: Handle<StandardMaterial>,
        wheel: Option<(Vec3, f32)>,
    }
    let mut children: Vec<Child> = Vec::new();
    for part in &model.parts {
        let material = material_for(part, &roots, images, materials, &mut cache, stats);
        let wheel = wheel_context.and_then(|_| detect_wheel(part));
        let centre = wheel.map(|(c, _)| c).unwrap_or(Vec3::ZERO);
        let mesh = meshes.add(build_part_mesh(part, centre));
        children.push(Child {
            mesh,
            material,
            wheel,
        });
        stats.parts_spawned += 1;
    }
    commands.entity(root).with_children(|parent| {
        for child in children {
            if let (Some((centre, radius)), Some((car_index, sign))) = (child.wheel, wheel_context)
            {
                parent.spawn((
                    Mesh3d(child.mesh),
                    MeshMaterial3d(child.material),
                    Transform::from_translation(centre),
                    BveWheelSpin {
                        car_index,
                        radius_m: radius,
                        sign,
                    },
                ));
            } else {
                parent.spawn((
                    Mesh3d(child.mesh),
                    MeshMaterial3d(child.material),
                    Transform::default(),
                ));
            }
        }
    });
    if let Some(parent) = parent {
        commands.entity(parent).add_child(root);
    }
    Ok(root)
}

/// Spawn the OpenBVE body and bogie objects for one vehicle.
#[allow(clippy::too_many_arguments)]
pub fn spawn_openbve_vehicle(
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    parent: Entity,
    vehicle: &VehicleSpec,
    physics: &VehiclePhysics,
    car_index: usize,
) -> SpawnStats {
    let mut stats = SpawnStats::default();
    let Some(openbve) = vehicle.openbve.as_ref() else {
        return stats;
    };
    let folder = openbve.folder.as_path();
    let reversed_rot = Quat::from_rotation_y(std::f32::consts::PI);
    if let Some(body) = openbve.body.as_deref() {
        let transform = if openbve.reversed {
            Transform::default().with_rotation(reversed_rot)
        } else {
            Transform::default()
        };
        let wheel_sign = if openbve.reversed { -1.0 } else { 1.0 };
        if let Err(e) = spawn_b3d_model(
            commands,
            meshes,
            materials,
            images,
            folder,
            body,
            Some(parent),
            transform,
            None,
            Some((car_index, wheel_sign)),
            &mut stats,
        ) {
            content::problem(
                "Trains",
                format!("OpenBVE car {car_index} body {body} could not be spawned: {e}"),
            );
        }
    }
    // OpenBVE bogie index 0 is the front bogie and 1 the rear bogie. The
    // physics frame keeps bogies from rear (-Z) to front (+Z), so map the
    // front object to frame bogie 1 and the rear object to bogie 0.
    let frame_bogies = physics.bogie_count.max(1);
    for (local, bogie) in openbve.bogies.iter().enumerate() {
        if !bogie.has_object {
            continue;
        }
        let Some(obj) = bogie.object.as_deref() else {
            continue;
        };
        let frame_bogie = if frame_bogies <= 1 {
            0
        } else if local == 0 {
            frame_bogies - 1
        } else {
            0
        };
        let base_rot = if openbve.reversed ^ bogie.reversed {
            reversed_rot
        } else {
            Quat::IDENTITY
        };
        let rolling = RollingPart {
            car_index,
            bogie: frame_bogie,
            axle: None,
            // Bogie object origin is its centre on the rail top; the frame
            // anchor is at rail top + REFERENCE_HEIGHT_M.
            local_offset: Vec3::new(0.0, -REFERENCE_HEIGHT_M, 0.0),
            base_rot,
            root_pivot: None,
            rest_rot: Quat::IDENTITY,
            group_rot: Quat::IDENTITY,
            wheel_radius_m: None,
        };
        let wheel_sign = if base_rot == reversed_rot { -1.0 } else { 1.0 };
        if let Err(e) = spawn_b3d_model(
            commands,
            meshes,
            materials,
            images,
            folder,
            obj,
            Some(parent),
            Transform::default(),
            Some(rolling),
            Some((car_index, wheel_sign)),
            &mut stats,
        ) {
            content::problem(
                "Trains",
                format!("OpenBVE car {car_index} bogie {local} ({obj}) could not be spawned: {e}"),
            );
        }
    }
    stats
}

// --- Cab ------------------------------------------------------------------

#[derive(Debug, Clone)]
pub struct CabObject {
    pub path: PathBuf,
    pub rel: String,
    pub offset: Vec3,
}

#[derive(Debug, Clone, Default)]
pub struct CabSpawnInfo {
    pub title: String,
    pub parts: usize,
    pub missing_textures: usize,
}

fn parse_position(val: &str) -> Vec3 {
    let v: Vec<f32> = val
        .trim()
        .trim_start_matches('=')
        .split(|c: char| c == ',' || c.is_whitespace())
        .filter(|s| !s.is_empty())
        .filter_map(|s| s.parse::<f32>().ok())
        .collect();
    if v.len() >= 3 {
        Vec3::new(v[0], v[1], v[2])
    } else {
        Vec3::ZERO
    }
}

/// Collect the B3D objects referenced by a `panel.animated` or a direct B3D
/// cab file. Returns an error when nothing usable is found.
pub fn collect_cab_objects(folder: &Path, panel_rel: &str) -> Result<Vec<CabObject>, String> {
    let panel_path = resolve_file_ci(folder, panel_rel)
        .ok_or_else(|| format!("cab file {panel_rel} not found"))?;
    let ext = panel_path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    let rel_of = |p: &Path| {
        p.strip_prefix(folder)
            .unwrap_or(p)
            .to_string_lossy()
            .replace('\\', "/")
    };
    if ext == "b3d" {
        return Ok(vec![CabObject {
            rel: rel_of(&panel_path),
            path: panel_path,
            offset: Vec3::ZERO,
        }]);
    }
    if ext != "animated" {
        return Err(format!(
            "cab file {panel_rel} uses .{ext}, which is not a B3D/panel.animated 3D cab"
        ));
    }
    let text = super::xml::read_text(&panel_path)?;
    let panel_dir = panel_path
        .parent()
        .map(Path::to_path_buf)
        .unwrap_or_else(|| folder.to_path_buf());
    let mut objects = Vec::new();
    let mut section = String::new();
    let mut position = Vec3::ZERO;
    let mut found_animated = false;
    let add_file = |name: &str, pos: Vec3, objects: &mut Vec<CabObject>| {
        let cleaned = name.trim().trim_matches('"').replace('\\', "/");
        if cleaned.is_empty() {
            return;
        }
        let lower = cleaned.to_ascii_lowercase();
        let is_obj = lower.ends_with(".b3d")
            || lower.ends_with(".csv")
            || lower.ends_with(".x")
            || lower.ends_with(".animated");
        if !is_obj {
            return;
        }
        let resolved =
            resolve_file_ci(&panel_dir, &cleaned).or_else(|| resolve_file_ci(folder, &cleaned));
        let Some(path) = resolved else {
            content::problem(
                "Trains",
                format!(
                    "OpenBVE cab object {cleaned} not found in {}",
                    folder.display()
                ),
            );
            return;
        };
        let obj_ext = path
            .extension()
            .and_then(|e| e.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if obj_ext != "b3d" {
            content::problem(
                "Trains",
                format!(
                    "OpenBVE cab object {cleaned} uses .{obj_ext}; only B3D cab objects are supported"
                ),
            );
            return;
        }
        objects.push(CabObject {
            rel: rel_of(&path),
            path,
            offset: pos,
        });
    };
    for raw in text.lines() {
        let line = raw.split(';').next().unwrap_or("").trim();
        if line.is_empty() {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            section = line[1..line.len() - 1].trim().to_ascii_lowercase();
            found_animated = true;
            position = Vec3::ZERO;
            continue;
        }
        let (key, val) = match line.split_once('=') {
            Some((k, v)) => (k.trim().to_ascii_lowercase(), v.trim()),
            None => (String::new(), line),
        };
        match section.as_str() {
            "include" => {
                if key == "position" {
                    position = parse_position(val);
                } else if key == "filename" || key.is_empty() {
                    add_file(val, position, &mut objects);
                }
            }
            "object" => {
                if key == "position" {
                    position = parse_position(val);
                } else if key == "filename" {
                    add_file(val, position, &mut objects);
                }
            }
            _ => {}
        }
    }
    if objects.is_empty() {
        return Err(if found_animated {
            format!("{panel_rel} has no usable B3D cab objects")
        } else {
            format!("{panel_rel} is not a valid animated object file")
        });
    }
    Ok(objects)
}

/// Spawn an OpenBVE 3D cab (`panel.animated` or `.b3d`) as a `Cab3DRoot`.
#[allow(clippy::too_many_arguments)]
pub fn spawn_openbve_cab(
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    folder: &Path,
    panel_rel: &str,
    car_offset_m: f32,
) -> Result<(Entity, CabSpawnInfo), String> {
    let objects = collect_cab_objects(folder, panel_rel)?;
    let root = commands
        .spawn((
            SessionEntity,
            Cab3DRoot,
            Transform::default(),
            Visibility::Hidden,
        ))
        .id();
    let mut stats = SpawnStats::default();
    let mut spawned_any = false;
    for object in &objects {
        let transform =
            Transform::from_translation(Vec3::new(car_offset_m, 0.0, 0.0) + object.offset);
        match spawn_b3d_model(
            commands,
            meshes,
            materials,
            images,
            folder,
            &object.rel,
            Some(root),
            transform,
            None,
            None,
            &mut stats,
        ) {
            Ok(_) => spawned_any = true,
            Err(e) => content::problem(
                "Trains",
                format!(
                    "OpenBVE cab object {} could not be spawned: {e}",
                    object.rel
                ),
            ),
        }
    }
    if !spawned_any {
        commands.entity(root).despawn();
        return Err(format!("{panel_rel} produced no usable cab mesh"));
    }
    Ok((
        root,
        CabSpawnInfo {
            title: panel_rel.to_string(),
            parts: stats.parts_spawned,
            missing_textures: stats.textures_missing,
        },
    ))
}
