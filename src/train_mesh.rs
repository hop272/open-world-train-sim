use super::build_a::{build_class66, build_power_car, build_shunter};
use super::build_b::build_mk3;
use super::rebuilt_b::{build_dmu_car, build_pendolino, build_wagon};
use super::*;
use crate::texture_util::mip_image;
use bevy::math::Affine2;

/// Material handles shared by all parts of one code-built vehicle.
#[derive(Clone)]
pub(super) struct VehicleColors {
    pub body: Handle<StandardMaterial>,
    pub stripe: Handle<StandardMaterial>,
    pub accent: Handle<StandardMaterial>,
    pub band: Handle<StandardMaterial>,
    pub roof: Handle<StandardMaterial>,
    pub dark: Handle<StandardMaterial>,
    pub underframe: Handle<StandardMaterial>,
    pub steel: Handle<StandardMaterial>,
    pub wheel: Handle<StandardMaterial>,
    pub rubber: Handle<StandardMaterial>,
    pub glass: Handle<StandardMaterial>,
    pub coal: Handle<StandardMaterial>,
    pub lamp: Handle<StandardMaterial>,
    pub tail: Handle<StandardMaterial>,
    pub white: Handle<StandardMaterial>,
    /// Warm cream paint for the HST guard's compartment lower body.
    pub cream: Handle<StandardMaterial>,
    /// Unlit lamp lens for the trailing power car headlights.
    pub lamp_off: Handle<StandardMaterial>,
    /// Textured BR InterCity Swallow body shell for the Class 43 power car.
    pub hst_body: Option<Handle<StandardMaterial>>,
    /// Textured BR InterCity Swallow body shell for the Mk3 coach.
    pub mk3_body: Option<Handle<StandardMaterial>>,
    /// INTERCITY lettering and swallow emblem decal (left side).
    pub hst_lettering: Option<Handle<StandardMaterial>>,
    /// INTERCITY lettering and swallow emblem decal (right side).
    pub hst_lettering_right: Option<Handle<StandardMaterial>>,
    /// Power car number decal (43159 or 43160).
    pub hst_number: Option<Handle<StandardMaterial>>,
    /// Small "Guard" text decal for the rear compartment.
    pub hst_guard: Option<Handle<StandardMaterial>>,
    /// Main built-in livery wordmark or side title (transparent decal).
    pub side_lettering: Option<Handle<StandardMaterial>>,
    /// Running or unit number in large side figures.
    pub side_number: Option<Handle<StandardMaterial>>,
    /// Small class or depot lettering under the main logo.
    pub side_subtitle: Option<Handle<StandardMaterial>>,
    /// Contrasting number plate for nose and cab fronts.
    pub front_number: Option<Handle<StandardMaterial>>,
    /// Freight or coaching stock data panel.
    pub data_panel: Option<Handle<StandardMaterial>>,
    /// White/coloured data strip with small lettering.
    pub data_strip: Option<Handle<StandardMaterial>>,
}

fn paint(
    materials: &mut Assets<StandardMaterial>,
    color: Color,
    metallic: f32,
    roughness: f32,
) -> Handle<StandardMaterial> {
    materials.add(StandardMaterial {
        base_color: color,
        metallic,
        perceptual_roughness: roughness,
        reflectance: 0.55,
        clearcoat: 1.0,
        clearcoat_perceptual_roughness: 0.055,
        cull_mode: None,
        ..default()
    })
}

fn plain(
    materials: &mut Assets<StandardMaterial>,
    color: Color,
    metallic: f32,
    roughness: f32,
) -> Handle<StandardMaterial> {
    materials.add(StandardMaterial {
        base_color: color,
        metallic,
        perceptual_roughness: roughness,
        reflectance: 0.45,
        cull_mode: None,
        ..default()
    })
}

/// Small procedural dirt and rust map for frames, fuel tanks and equipment.
fn grime_image() -> Image {
    let n = 96usize;
    let mut pixels = Vec::with_capacity(n * n * 4);
    let mut seed = 0x8B3A_71C9_u32;
    let mut rnd = || {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        (seed & 0xffff) as f32 / 65535.0
    };
    let mut field = vec![0.0_f32; n * n];
    for cell in field.iter_mut() {
        *cell = rnd();
    }
    let at = |x: usize, y: usize| field[(y % n) * n + (x % n)];
    for y in 0..n {
        for x in 0..n {
            let soft = (at(x, y) + at(x + n / 3, y + n / 5) + at(x + n / 2, y + n / 2)) / 3.0;
            let streak = at(x / 3, y / 9);
            let rust = ((soft - 0.55) * 2.6).clamp(0.0, 1.0) * (0.55 + 0.45 * streak);
            let base = 0.50 + 0.34 * soft;
            let r = base + rust * 0.22;
            let g = base * 0.98 + rust * 0.07;
            let b = base * 0.95 - rust * 0.03;
            pixels.extend_from_slice(&[
                (r.clamp(0.0, 1.0) * 255.0) as u8,
                (g.clamp(0.0, 1.0) * 255.0) as u8,
                (b.clamp(0.0, 1.0) * 255.0) as u8,
                255,
            ]);
        }
    }
    mip_image(n as u32, n as u32, pixels, true, 8, true)
}

fn decal_material(
    materials: &mut Assets<StandardMaterial>,
    image: Handle<Image>,
) -> Handle<StandardMaterial> {
    materials.add(StandardMaterial {
        base_color: Color::WHITE,
        base_color_texture: Some(image.clone()),
        emissive: LinearRgba::rgb(0.10, 0.10, 0.10),
        emissive_texture: Some(image),
        metallic: 0.05,
        perceptual_roughness: 0.42,
        alpha_mode: AlphaMode::Blend,
        cull_mode: None,
        ..default()
    })
}

fn textured_paint(
    materials: &mut Assets<StandardMaterial>,
    image: Handle<Image>,
) -> Handle<StandardMaterial> {
    materials.add(StandardMaterial {
        base_color: Color::WHITE,
        base_color_texture: Some(image),
        metallic: 0.12,
        perceptual_roughness: 0.28,
        reflectance: 0.55,
        clearcoat: 1.0,
        clearcoat_perceptual_roughness: 0.06,
        cull_mode: None,
        ..default()
    })
}

impl VehicleColors {
    pub(super) fn new(
        materials: &mut Assets<StandardMaterial>,
        images: &mut Assets<Image>,
        livery: Livery,
        label: &str,
        kind: VehicleKind,
    ) -> Self {
        let (body_c, stripe_c, accent_c, band_c) = livery_colors(livery);
        // Painted metal with a glossy clear coat.
        let body = paint(materials, body_c, 0.22, 0.30);
        let stripe = paint(materials, stripe_c, 0.18, 0.34);
        let accent = paint(materials, accent_c, 0.10, 0.40);
        let band = paint(materials, band_c, 0.20, 0.32);
        let roof = plain(materials, Color::srgb(0.135, 0.145, 0.155), 0.32, 0.58);
        let dark = plain(materials, Color::srgb(0.035, 0.038, 0.042), 0.25, 0.68);
        let grime = images.add(grime_image());
        let underframe = materials.add(StandardMaterial {
            base_color: Color::srgb(0.34, 0.31, 0.28),
            base_color_texture: Some(grime),
            uv_transform: Affine2::from_scale(Vec2::splat(2.5)),
            metallic: 0.18,
            perceptual_roughness: 0.86,
            reflectance: 0.28,
            ..default()
        });
        // Steel is kept lightly metallic so it reads bright in daylight.
        let steel = plain(materials, Color::srgb(0.46, 0.48, 0.50), 0.55, 0.32);
        // Wheel tread: dark steel with a little shine on the running surface.
        let wheel = plain(materials, Color::srgb(0.095, 0.098, 0.105), 0.62, 0.40);
        let rubber = plain(materials, Color::srgb(0.024, 0.025, 0.028), 0.0, 0.94);
        // Glazing: dark blue-grey glass with a smooth reflective coat.
        let glass = materials.add(StandardMaterial {
            base_color: Color::srgb(0.030, 0.048, 0.072),
            // Glazing is a dielectric with a clear coat: Fresnel reflection,
            // almost no metallic base, and a very smooth surface.
            metallic: 0.04,
            perceptual_roughness: 0.05,
            reflectance: 0.90,
            clearcoat: 1.0,
            clearcoat_perceptual_roughness: 0.03,
            cull_mode: None,
            ..default()
        });
        let coal = plain(materials, Color::srgb(0.035, 0.035, 0.04), 0.05, 0.95);
        let lamp = materials.add(StandardMaterial {
            base_color: Color::srgb(1.0, 0.95, 0.8),
            emissive: LinearRgba::new(14.0, 12.0, 7.5, 1.0),
            ..default()
        });
        let tail = materials.add(StandardMaterial {
            base_color: Color::srgb(0.9, 0.08, 0.05),
            emissive: LinearRgba::new(8.0, 0.4, 0.25, 1.0),
            ..default()
        });
        let white = paint(materials, Color::srgb(0.90, 0.90, 0.87), 0.05, 0.38);
        let cream = paint(materials, Color::srgb(0.84, 0.80, 0.70), 0.05, 0.36);
        let lamp_off = materials.add(StandardMaterial {
            base_color: Color::srgb(0.72, 0.74, 0.76),
            metallic: 0.25,
            perceptual_roughness: 0.12,
            reflectance: 0.7,
            cull_mode: None,
            ..default()
        });
        let mut hst_body = None;
        let mut mk3_body = None;
        let mut hst_lettering = None;
        let mut hst_lettering_right = None;
        let mut hst_number = None;
        let mut hst_guard = None;
        let mut side_lettering = None;
        let mut side_number = None;
        let mut side_subtitle = None;
        let mut front_number = None;
        let mut data_panel = None;
        let mut data_strip = None;
        let mut decal =
            |images: &mut Assets<Image>, materials: &mut Assets<StandardMaterial>, img: Image| {
                decal_material(materials, images.add(img))
            };
        match livery {
            Livery::Gbrf => {
                // GB Railfreight: white wordmark on the blue lower band and
                // yellow running numbers on the orange cab side.
                side_lettering = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::lettering_image("GB RAILFREIGHT", [238, 238, 232], 0.16),
                ));
                side_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_image(label, [250, 204, 42]),
                ));
                side_subtitle = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::small_text_image(
                        "CLASS 66  J T 4 2 C W R",
                        [238, 238, 232],
                    ),
                ));
                front_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_plate_image(label, [236, 236, 228], [20, 20, 22]),
                ));
            }
            Livery::Northern => {
                // Northern: white wordmark and unit number on the purple body.
                side_lettering = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::lettering_image("NORTHERN", [244, 244, 248], 0.0),
                ));
                side_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_image(label, [244, 244, 248]),
                ));
                side_subtitle = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::small_text_image("CLASS 158 SPRINTER", [150, 220, 218]),
                ));
                front_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_plate_image(label, [236, 236, 228], [22, 22, 24]),
                ));
            }
            Livery::Pendolino => {
                // Avanti West Coast: black wordmark on silver, with the unit
                // number and a black-on-white nose plate.
                side_lettering = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::lettering_image("AVANTI WEST COAST", [22, 24, 28], 0.0),
                ));
                side_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_image("390 141", [22, 24, 28]),
                ));
                side_subtitle = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::small_text_image("PENDOLINO", [150, 152, 156]),
                ));
                front_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_plate_image(
                        "390141",
                        [28, 30, 34],
                        [238, 238, 234],
                    ),
                ));
            }
            Livery::BrGreen => {
                // BR green: cream "British Railways" on the bonnet and yellow
                // running numbers on the cab side.
                side_lettering = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::lettering_image(
                        "BRITISH RAILWAYS",
                        [236, 222, 166],
                        0.0,
                    ),
                ));
                side_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_image(label, [244, 204, 46]),
                ));
                side_subtitle = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::small_text_image(
                        "CLASS 08  0-6-0 DIESEL SHUNTER",
                        [236, 222, 166],
                    ),
                ));
                front_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_plate_image(label, [244, 204, 46], [18, 18, 20]),
                ));
            }
            Livery::Coal => {
                // HOA aggregate hopper: crisp white data panel and running number.
                side_lettering = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::lettering_image("HOA", [232, 230, 220], 0.0),
                ));
                side_number = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::number_image(label, [232, 230, 220]),
                ));
                data_panel = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::data_panel_image("HOA", label),
                ));
                data_strip = Some(decal(
                    images,
                    materials,
                    super::builtin_livery::strip_text_image(
                        "TARE 24.9t   GROSS 101.0t   HB 30t/m",
                        [28, 28, 28],
                        [226, 226, 218],
                    ),
                ));
            }
            _ => {}
        }
        if livery == Livery::Intercity {
            let lettering = images.add(super::hst_livery::hst_lettering_image(false));
            hst_lettering = Some(decal_material(materials, lettering));
            let lettering_right = images.add(super::hst_livery::hst_lettering_image(true));
            hst_lettering_right = Some(decal_material(materials, lettering_right));
            let guard = images.add(super::hst_livery::hst_text_image("Guard", [226, 226, 220]));
            hst_guard = Some(decal_material(materials, guard));
            match kind {
                VehicleKind::PowerCar => {
                    let body = images.add(super::hst_livery::hst_livery_image());
                    hst_body = Some(textured_paint(materials, body));
                    let number = images.add(super::hst_livery::hst_number_image(label));
                    hst_number = Some(decal_material(materials, number));
                }
                VehicleKind::Coach => {
                    let body = images.add(super::hst_livery::mk3_livery_image());
                    mk3_body = Some(textured_paint(materials, body));
                }
                _ => {}
            }
        }
        Self {
            body,
            stripe,
            accent,
            band,
            roof,
            dark,
            underframe,
            steel,
            wheel,
            rubber,
            glass,
            coal,
            lamp,
            tail,
            white,
            cream,
            lamp_off,
            hst_body,
            mk3_body,
            hst_lettering,
            hst_lettering_right,
            hst_number,
            hst_guard,
            side_lettering,
            side_number,
            side_subtitle,
            front_number,
            data_panel,
            data_strip,
        }
    }
}

fn build_canonical(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    colors: &VehicleColors,
    vehicle: &crate::trains::VehicleSpec,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    match (vehicle.livery, vehicle.kind) {
        (Livery::Gbrf, VehicleKind::Loco) => build_class66(p, meshes, colors, l, dir, car_index),
        (Livery::BrGreen, VehicleKind::Loco) => build_shunter(p, meshes, colors, l, dir, car_index),
        (Livery::Intercity, VehicleKind::PowerCar) => {
            build_power_car(p, meshes, colors, l, dir, car_index)
        }
        (Livery::Intercity, VehicleKind::Coach) => build_mk3(p, meshes, colors, l, dir, car_index),
        (Livery::Pendolino, VehicleKind::Loco | VehicleKind::Coach | VehicleKind::DmuCar) => {
            build_pendolino(
                p,
                meshes,
                colors,
                l,
                &vehicle.label,
                vehicle.kind,
                dir,
                car_index,
            )
        }
        (_, VehicleKind::DmuCar) => build_dmu_car(p, meshes, colors, l, dir, car_index),
        (_, VehicleKind::Wagon) => build_wagon(p, meshes, colors, l, dir, car_index),
        (_, VehicleKind::PowerCar) => build_power_car(p, meshes, colors, l, dir, car_index),
        (_, VehicleKind::Coach) => build_mk3(p, meshes, colors, l, dir, car_index),
        (_, VehicleKind::Loco) => build_shunter(p, meshes, colors, l, dir, car_index),
    }
}

/// Build the code parts of one vehicle. A vehicle whose cab faces the rear
/// is built in the same forward frame and then turned around, so every
/// builder has one canonical orientation with the cab at +Z.
pub(super) fn build_vehicle_body(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    colors: &VehicleColors,
    vehicle: &crate::trains::VehicleSpec,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    if dir < 0.0 {
        parts::rotated_group(p, Quat::from_rotation_y(std::f32::consts::PI), |c| {
            build_canonical(c, meshes, colors, vehicle, l, dir, car_index);
        });
    } else {
        build_canonical(p, meshes, colors, vehicle, l, dir, car_index);
    }
}
