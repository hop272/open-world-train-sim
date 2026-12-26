//! Built-in BR InterCity 125 (Class 43) driving cab.
//!
//! The cab definition, materials, model parts, eye point, pan limits, dials,
//! levers, lamps and readouts live in `assets/cabs/hst/cab.ron`. This module
//! loads that asset, builds the 3D cab with Bevy meshes and small generated
//! gauge-face textures, and drives the needles and readouts from the train
//! state. It is our own model and code; no OpenRails cab assets are copied.

use bevy::{
    asset::RenderAssetUsages,
    image::ImageSampler,
    prelude::*,
    render::{
        render_resource::{Extent3d, Face, TextureDimension, TextureFormat},
        view::window::screenshot::{Screenshot, save_to_disk},
    },
};
use serde::Deserialize;
use std::{collections::HashMap, path::PathBuf};

use crate::{
    cabview::{Cab3DRoot, traction_fraction},
    camera::{CameraMode, CameraRig},
    settings::{AppState, SessionEntity, Settings},
    signals::{Aspect, AwsState, SignalState},
    train::{MAX_THROTTLE, Reverser, TrainState},
};

/// Asset id used by the built-in HST power cars in `assets/trains.ron`.
pub const ASSET_ID: &str = "hst";
/// The cab definition loaded from the repository assets.
const CAB_RON: &str = include_str!("../assets/cabs/hst/cab.ron");

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstCabDef {
    pub id: String,
    pub title: String,
    pub eye_point: [f32; 3],
    /// `[pitch, yaw, roll]` in degrees. Positive pitch looks down, matching
    /// the `.cvf` `Direction` convention used by `cabview`.
    pub start_direction: [f32; 3],
    pub rotation_limit: [f32; 3],
    pub materials: Vec<HstMaterialDef>,
    pub parts: Vec<HstPartDef>,
    pub lights: Vec<HstLightDef>,
    pub dials: Vec<HstDialDef>,
    pub levers: Vec<HstLeverDef>,
    pub lamps: Vec<HstLampDef>,
    pub readouts: Vec<HstReadoutDef>,
}

impl Default for HstCabDef {
    fn default() -> Self {
        Self {
            id: String::new(),
            title: String::new(),
            eye_point: [0.0, 3.0, 5.5],
            start_direction: [0.0; 3],
            rotation_limit: [35.0, 70.0, 0.0],
            materials: Vec::new(),
            parts: Vec::new(),
            lights: Vec::new(),
            dials: Vec::new(),
            levers: Vec::new(),
            lamps: Vec::new(),
            readouts: Vec::new(),
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstMaterialDef {
    pub name: String,
    pub color: [f32; 3],
    pub roughness: f32,
    pub metallic: f32,
    pub emissive: f32,
    pub opacity: f32,
}

impl Default for HstMaterialDef {
    fn default() -> Self {
        Self {
            name: String::new(),
            color: [0.5, 0.5, 0.5],
            roughness: 0.7,
            metallic: 0.0,
            emissive: 0.0,
            opacity: 1.0,
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstPartDef {
    pub mesh: String,
    pub pos: [f32; 3],
    pub size: [f32; 3],
    pub radius: f32,
    pub height: f32,
    pub rotation_deg: [f32; 3],
    pub material: String,
}

impl Default for HstPartDef {
    fn default() -> Self {
        Self {
            mesh: "box".to_string(),
            pos: [0.0; 3],
            size: [1.0; 3],
            radius: 0.1,
            height: 0.1,
            rotation_deg: [0.0; 3],
            material: String::new(),
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstLightDef {
    pub pos: [f32; 3],
    pub color: [f32; 3],
    pub intensity: f32,
    pub range: f32,
    pub radius: f32,
}

impl Default for HstLightDef {
    fn default() -> Self {
        Self {
            pos: [0.0; 3],
            color: [1.0, 0.86, 0.7],
            intensity: 30.0,
            range: 5.0,
            radius: 0.1,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
pub enum DialValue {
    SpeedKmh,
    BrakePipePsi,
    BrakeCylPsi,
    MainResPsi,
    ThrottleNotch,
    LoadPct,
    Reverser,
    /// No fuel state exists in `TrainState`; this gauge stays static.
    Fuel,
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstDialDef {
    pub key: String,
    pub label: String,
    pub value: DialValue,
    pub pos: [f32; 3],
    pub radius: f32,
    pub min: f32,
    pub max: f32,
    pub minor_step: f32,
    pub major_step: f32,
    pub from_deg: f32,
    pub to_deg: f32,
    pub unit: String,
    pub decimals: usize,
}

impl Default for HstDialDef {
    fn default() -> Self {
        Self {
            key: String::new(),
            label: String::new(),
            value: DialValue::Fuel,
            pos: [0.0; 3],
            radius: 0.08,
            min: 0.0,
            max: 100.0,
            minor_step: 10.0,
            major_step: 20.0,
            from_deg: 225.0,
            to_deg: 135.0,
            unit: String::new(),
            decimals: 0,
        }
    }
}

impl HstDialDef {
    /// Needle angle in degrees clockwise from 12 o'clock, the same angle
    /// convention as the OpenRails `.cvf` dial renderer.
    pub fn angle_degrees(&self, fraction: f32) -> f32 {
        let fraction = fraction.clamp(0.0, 1.0);
        let mut sweep = (self.to_deg - self.from_deg).rem_euclid(360.0);
        if sweep <= 0.0 {
            sweep = 360.0;
        }
        self.from_deg + sweep * fraction
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstLeverDef {
    pub key: String,
    pub pivot: [f32; 3],
    pub handle_size: [f32; 3],
    pub knob_radius: f32,
    pub base_radius: f32,
    pub base_height: f32,
    pub material: String,
    pub knob_material: String,
    pub sweep_deg: f32,
}

impl Default for HstLeverDef {
    fn default() -> Self {
        Self {
            key: String::new(),
            pivot: [0.0; 3],
            handle_size: [0.06, 0.3, 0.06],
            knob_radius: 0.05,
            base_radius: 0.06,
            base_height: 0.04,
            material: "lever_black".to_string(),
            knob_material: "lever_black".to_string(),
            sweep_deg: 50.0,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
pub enum LampKind {
    Green,
    Caution,
    Danger,
    Aws,
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstLampDef {
    pub kind: LampKind,
    pub pos: [f32; 3],
    pub radius: f32,
}

impl Default for HstLampDef {
    fn default() -> Self {
        Self {
            kind: LampKind::Green,
            pos: [0.0; 3],
            radius: 0.015,
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstReadoutDef {
    pub label: String,
    pub value: DialValue,
    pub unit: String,
    /// Screen position in percent of the window, from the top left.
    pub x: f32,
    pub y: f32,
    pub width: f32,
    pub font_size: f32,
    pub color: [f32; 3],
}

impl Default for HstReadoutDef {
    fn default() -> Self {
        Self {
            label: String::new(),
            value: DialValue::SpeedKmh,
            unit: String::new(),
            x: 0.0,
            y: 0.0,
            width: 15.0,
            font_size: 15.0,
            color: [0.95, 0.93, 0.86],
        }
    }
}

/// Parse the built-in HST cab asset.
pub fn definition() -> Result<HstCabDef, String> {
    let def: HstCabDef =
        ron::from_str(CAB_RON).map_err(|e| format!("assets/cabs/hst/cab.ron: {e}"))?;
    if def.id != ASSET_ID {
        return Err(format!(
            "assets/cabs/hst/cab.ron: id {:?} does not match {ASSET_ID:?}",
            def.id
        ));
    }
    if def.eye_point.iter().any(|v| !v.is_finite()) {
        return Err("assets/cabs/hst/cab.ron: eye_point is not finite".to_string());
    }
    if def.dials.is_empty() || !def.dials.iter().any(|d| d.key == "speed") {
        return Err("assets/cabs/hst/cab.ron: no speed dial".to_string());
    }
    Ok(def)
}

/// Built-in cab id for a vehicle, or `None` when the vehicle uses OpenRails
/// `CabView` / `ORTS3DCab` content or has no cab.
pub fn builtin_cab_id(vehicle: &crate::trains::VehicleSpec) -> Option<&str> {
    vehicle.cab.as_ref()?.builtin.as_deref()
}

/// Live value for a dial or readout. Values come from `TrainState`; `Fuel`
/// stays at zero because the simulation has no fuel quantity.
pub fn dial_value(kind: DialValue, state: &TrainState) -> f32 {
    match kind {
        DialValue::SpeedKmh => state.speed_kmh(),
        DialValue::BrakePipePsi => 90.0 - 26.0 * state.brake_fraction(),
        DialValue::BrakeCylPsi => 72.0 * state.brake_fraction(),
        DialValue::MainResPsi => 135.0 - 4.0 * state.brake_fraction(),
        DialValue::ThrottleNotch => state.throttle.clamp(0, MAX_THROTTLE) as f32,
        DialValue::LoadPct => traction_fraction(state) * 100.0,
        DialValue::Reverser => match state.reverser {
            Reverser::Forward => 2.0,
            Reverser::Neutral => 1.0,
            Reverser::Reverse => 0.0,
        },
        DialValue::Fuel => 0.0,
    }
}

pub fn readout_text(readout: &HstReadoutDef, state: &TrainState) -> String {
    let value = dial_value(readout.value, state);
    let text = match readout.value {
        DialValue::Reverser => match state.reverser {
            Reverser::Forward => "FWD".to_string(),
            Reverser::Neutral => "N".to_string(),
            Reverser::Reverse => "REV".to_string(),
        },
        DialValue::ThrottleNotch => format!("{:.0}", value.round()),
        _ => format!("{value:.0}"),
    };
    if readout.unit.is_empty() {
        format!("{} {text}", readout.label)
    } else {
        format!("{} {text} {}", readout.label, readout.unit)
    }
}

#[derive(Component)]
pub(crate) struct HstNeedle {
    value: DialValue,
    min: f32,
    max: f32,
    from_deg: f32,
    to_deg: f32,
}

#[derive(Component)]
pub(crate) struct HstLever {
    key: String,
    sweep_deg: f32,
}

#[derive(Component)]
pub(crate) struct HstLamp {
    kind: LampKind,
}

#[derive(Component)]
pub(crate) struct HstReadout {
    value: DialValue,
    label: String,
    unit: String,
}

#[derive(Resource)]
pub(crate) struct HstCabLampMats {
    off: Handle<StandardMaterial>,
    green: Handle<StandardMaterial>,
    caution: Handle<StandardMaterial>,
    danger: Handle<StandardMaterial>,
    aws: Handle<StandardMaterial>,
}

pub struct SpawnedHstCab {
    pub root: Entity,
    pub eye_local: Vec3,
    pub base_yaw: f32,
    pub base_pitch: f32,
    pub yaw_limit: f32,
    pub pitch_limit: f32,
    pub title: String,
}

fn material(
    def: &HstMaterialDef,
    materials: &mut Assets<StandardMaterial>,
) -> Handle<StandardMaterial> {
    let mut base = Color::srgb(def.color[0], def.color[1], def.color[2]);
    let transparent = def.opacity < 0.999;
    if transparent {
        base.set_alpha(def.opacity.clamp(0.0, 1.0));
    }
    let linear = base.to_linear();
    let emissive = if def.emissive > 0.0 {
        LinearRgba::new(
            linear.red * def.emissive,
            linear.green * def.emissive,
            linear.blue * def.emissive,
            1.0,
        )
    } else {
        LinearRgba::BLACK
    };
    materials.add(StandardMaterial {
        base_color: base,
        emissive,
        perceptual_roughness: def.roughness.clamp(0.02, 1.0),
        metallic: def.metallic.clamp(0.0, 1.0),
        alpha_mode: if transparent {
            AlphaMode::Blend
        } else {
            AlphaMode::Opaque
        },
        cull_mode: if transparent { None } else { Some(Face::Back) },
        ..default()
    })
}

fn rotation_deg(deg: [f32; 3]) -> Quat {
    Quat::from_rotation_x(deg[0].to_radians())
        * Quat::from_rotation_y(deg[1].to_radians())
        * Quat::from_rotation_z(deg[2].to_radians())
}

fn rgba_image(width: u32, height: u32, pixels: Vec<u8>) -> Image {
    let mut image = Image::new(
        Extent3d {
            width,
            height,
            depth_or_array_layers: 1,
        },
        TextureDimension::D2,
        pixels,
        TextureFormat::Rgba8UnormSrgb,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    image.sampler = ImageSampler::linear();
    image
}

// --- Gauge face texture -----------------------------------------------------

const FACE_SIZE: u32 = 256;

fn put_pixel(pixels: &mut [u8], size: u32, x: i32, y: i32, rgb: [u8; 3]) {
    if x < 0 || y < 0 || x >= size as i32 || y >= size as i32 {
        return;
    }
    let i = ((y as u32 * size + x as u32) * 4) as usize;
    pixels[i] = rgb[0];
    pixels[i + 1] = rgb[1];
    pixels[i + 2] = rgb[2];
    pixels[i + 3] = 255;
}

fn draw_disc(pixels: &mut [u8], size: u32, cx: f32, cy: f32, r: f32, rgb: [u8; 3]) {
    let x0 = (cx - r).floor() as i32;
    let x1 = (cx + r).ceil() as i32;
    let y0 = (cy - r).floor() as i32;
    let y1 = (cy + r).ceil() as i32;
    for y in y0..=y1 {
        for x in x0..=x1 {
            let dx = x as f32 + 0.5 - cx;
            let dy = y as f32 + 0.5 - cy;
            if dx * dx + dy * dy <= r * r {
                put_pixel(pixels, size, x, y, rgb);
            }
        }
    }
}

fn draw_line(pixels: &mut [u8], size: u32, a: (f32, f32), b: (f32, f32), width: f32, rgb: [u8; 3]) {
    let pad = width + 1.0;
    let x0 = a.0.min(b.0) - pad;
    let x1 = a.0.max(b.0) + pad;
    let y0 = a.1.min(b.1) - pad;
    let y1 = a.1.max(b.1) + pad;
    let dx = b.0 - a.0;
    let dy = b.1 - a.1;
    let len2 = dx * dx + dy * dy;
    for y in y0.floor() as i32..=y1.ceil() as i32 {
        for x in x0.floor() as i32..=x1.ceil() as i32 {
            let px = x as f32 + 0.5 - a.0;
            let py = y as f32 + 0.5 - a.1;
            let t = if len2 > 1e-6 {
                ((px * dx + py * dy) / len2).clamp(0.0, 1.0)
            } else {
                0.0
            };
            let qx = px - dx * t;
            let qy = py - dy * t;
            if qx * qx + qy * qy <= width * width * 0.25 {
                put_pixel(pixels, size, x, y, rgb);
            }
        }
    }
}

fn glyph(c: char) -> [u8; 7] {
    match c.to_ascii_uppercase() {
        '0' => [
            0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110,
        ],
        '1' => [
            0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110,
        ],
        '2' => [
            0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111,
        ],
        '3' => [
            0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110,
        ],
        '4' => [
            0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010,
        ],
        '5' => [
            0b11111, 0b10000, 0b10000, 0b11110, 0b00001, 0b00001, 0b11110,
        ],
        '6' => [
            0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110,
        ],
        '7' => [
            0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000,
        ],
        '8' => [
            0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110,
        ],
        '9' => [
            0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100,
        ],
        'A' => [
            0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001,
        ],
        'B' => [
            0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110,
        ],
        'C' => [
            0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110,
        ],
        'D' => [
            0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110,
        ],
        'E' => [
            0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111,
        ],
        'F' => [
            0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000,
        ],
        'H' => [
            0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001,
        ],
        'I' => [
            0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110,
        ],
        'K' => [
            0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001,
        ],
        'L' => [
            0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111,
        ],
        'M' => [
            0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001,
        ],
        'N' => [
            0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001,
        ],
        'O' => [
            0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110,
        ],
        'P' => [
            0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000,
        ],
        'R' => [
            0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001,
        ],
        'S' => [
            0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110,
        ],
        'T' => [
            0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100,
        ],
        'U' => [
            0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110,
        ],
        'V' => [
            0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100,
        ],
        'W' => [
            0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b10101, 0b01010,
        ],
        'Y' => [
            0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100,
        ],
        '/' => [
            0b00000, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b00000,
        ],
        '%' => [
            0b11001, 0b11010, 0b00100, 0b01000, 0b10110, 0b00110, 0b00000,
        ],
        '-' => [
            0b00000, 0b00000, 0b00000, 0b11111, 0b00000, 0b00000, 0b00000,
        ],
        '.' => [
            0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00110, 0b00110,
        ],
        _ => [0u8; 7],
    }
}

fn draw_text(pixels: &mut [u8], size: u32, text: &str, cx: f32, cy: f32, scale: i32, rgb: [u8; 3]) {
    let advance = 6 * scale;
    let total = text.chars().count() as i32 * advance - scale;
    let start_x = (cx - total as f32 * 0.5).round() as i32;
    let start_y = (cy - (7 * scale) as f32 * 0.5).round() as i32;
    for (index, c) in text.chars().enumerate() {
        let bits = glyph(c);
        let gx = start_x + index as i32 * advance;
        for (row, bits_row) in bits.iter().enumerate() {
            for col in 0..5 {
                if bits_row & (1 << (4 - col)) != 0 {
                    for dy in 0..scale {
                        for dx in 0..scale {
                            put_pixel(
                                pixels,
                                size,
                                gx + col * scale + dx,
                                start_y + row as i32 * scale + dy,
                                rgb,
                            );
                        }
                    }
                }
            }
        }
    }
}

fn dial_face_image(dial: &HstDialDef) -> Image {
    let size = FACE_SIZE;
    let mut pixels = vec![0u8; (size * size * 4) as usize];
    let center = size as f32 * 0.5;
    // Fill the square corners with dark panel colour, then paint the dial face.
    for y in 0..size {
        for x in 0..size {
            let dx = x as f32 + 0.5 - center;
            let dy = y as f32 + 0.5 - center;
            let r = (dx * dx + dy * dy).sqrt() / center;
            if r >= 0.95 {
                continue;
            }
            let rgb = if r < 0.91 {
                let glow = (1.0 - r / 0.91).clamp(0.0, 1.0);
                let lift = (glow * 16.0) as u8;
                [30 + lift, 34 + lift, 40 + lift]
            } else {
                [88, 94, 100]
            };
            put_pixel(&mut pixels, size, x as i32, y as i32, rgb);
        }
    }
    let radius = center * 0.88;
    let font_white = [248, 244, 230];
    let font_dim = [196, 200, 194];
    let span = (dial.max - dial.min).abs().max(1e-6);
    let count = ((dial.max - dial.min).abs() / dial.minor_step.abs().max(1e-3)).round() as i32;
    for index in 0..=count.max(1) {
        let value = dial.min + index as f32 * dial.minor_step;
        if value > dial.max + 0.001 {
            break;
        }
        let fraction = ((value - dial.min) / span).clamp(0.0, 1.0);
        let angle = dial.angle_degrees(fraction).to_radians();
        let dir = (angle.sin(), -angle.cos());
        let major = dial.major_step > 0.0
            && (((value - dial.min) / dial.major_step).round() * dial.major_step
                - (value - dial.min))
                .abs()
                <= (dial.minor_step.abs() * 0.05).max(0.001);
        let (inner, thickness, color) = if major {
            (radius * 0.70, 3.0, font_white)
        } else {
            (radius * 0.80, 1.8, font_dim)
        };
        let a = (center + dir.0 * inner, center + dir.1 * inner);
        let b = (
            center + dir.0 * radius * 0.94,
            center + dir.1 * radius * 0.94,
        );
        draw_line(&mut pixels, size, a, b, thickness, color);
        if major {
            let label = if (dial.max - dial.min).abs() <= 10.0 {
                format!("{value:.0}")
            } else {
                format!("{value:.0}")
            };
            let lr = radius * 0.53;
            draw_text(
                &mut pixels,
                size,
                &label,
                center + dir.0 * lr,
                center + dir.1 * lr,
                2,
                font_white,
            );
        }
    }
    draw_text(
        &mut pixels,
        size,
        &dial.label,
        center,
        size as f32 * 0.24,
        1,
        font_dim,
    );
    if !dial.unit.is_empty() {
        draw_text(
            &mut pixels,
            size,
            &dial.unit.to_ascii_uppercase(),
            center,
            size as f32 * 0.835,
            1,
            font_dim,
        );
    }
    // Hub cover.
    draw_disc(&mut pixels, size, center, center, 10.0, [10, 11, 13]);
    // `Plane3d` maps texture v=0 to local +Z, which points up on screen
    // after our tilt, so flip the rows to make the face read upright.
    let stride = (size * 4) as usize;
    for y in 0..(size as usize / 2) {
        let top = y * stride;
        let bottom = ((size as usize - 1 - y) * stride) as usize;
        for i in 0..stride {
            pixels.swap(top + i, bottom + i);
        }
    }
    rgba_image(size, size, pixels)
}

// --- Spawn ------------------------------------------------------------------

pub fn spawn_hst_cab(
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    root_ui: Entity,
    state: &TrainState,
) -> Result<SpawnedHstCab, String> {
    let def = definition()?;
    let mut material_map: HashMap<String, Handle<StandardMaterial>> = HashMap::new();
    for m in &def.materials {
        material_map.insert(m.name.clone(), material(m, materials));
    }
    let mat_for = |name: &str, materials: &mut Assets<StandardMaterial>| {
        material_map.get(name).cloned().unwrap_or_else(|| {
            material(
                &HstMaterialDef {
                    color: [0.12, 0.13, 0.14],
                    roughness: 0.8,
                    ..default()
                },
                materials,
            )
        })
    };

    // Gauge-face textures and materials, one per dial.
    let mut dial_faces: Vec<(HstDialDef, Handle<Mesh>, Handle<StandardMaterial>)> = Vec::new();
    for dial in &def.dials {
        let image = images.add(dial_face_image(dial));
        let face_mat = materials.add(StandardMaterial {
            base_color: Color::WHITE,
            base_color_texture: Some(image.clone()),
            emissive: LinearRgba::rgb(0.72, 0.72, 0.72),
            emissive_texture: Some(image),
            alpha_mode: AlphaMode::Blend,
            perceptual_roughness: 0.58,
            metallic: 0.0,
            cull_mode: None,
            ..default()
        });
        let d = dial.radius * 2.0;
        let face_mesh = meshes.add(Plane3d::default().mesh().size(d, d));
        dial_faces.push((dial.clone(), face_mesh, face_mat));
    }
    let rim_mat = mat_for("gauge_rim", materials);
    let needle_mat = mat_for("needle_red", materials);

    let off = material(
        &HstMaterialDef {
            color: [0.05, 0.05, 0.05],
            roughness: 0.6,
            ..default()
        },
        materials,
    );
    let lamp_green = material(
        &HstMaterialDef {
            color: [0.16, 0.90, 0.34],
            roughness: 0.45,
            emissive: 4.0,
            ..default()
        },
        materials,
    );
    let lamp_caution = material(
        &HstMaterialDef {
            color: [1.0, 0.62, 0.10],
            roughness: 0.45,
            emissive: 4.0,
            ..default()
        },
        materials,
    );
    let lamp_danger = material(
        &HstMaterialDef {
            color: [1.0, 0.18, 0.14],
            roughness: 0.45,
            emissive: 4.2,
            ..default()
        },
        materials,
    );
    let lamp_aws = material(
        &HstMaterialDef {
            color: [1.0, 0.85, 0.12],
            roughness: 0.4,
            emissive: 4.6,
            ..default()
        },
        materials,
    );
    commands.insert_resource(HstCabLampMats {
        off: off.clone(),
        green: lamp_green,
        caution: lamp_caution,
        danger: lamp_danger,
        aws: lamp_aws,
    });

    let root = commands
        .spawn((
            SessionEntity,
            Cab3DRoot,
            Transform::default(),
            Visibility::Hidden,
        ))
        .id();

    let part_materials: Vec<(HstPartDef, Handle<StandardMaterial>)> = def
        .parts
        .iter()
        .map(|p| {
            (
                p.clone(),
                material_map
                    .get(&p.material)
                    .cloned()
                    .unwrap_or_else(|| material(&HstMaterialDef::default(), materials)),
            )
        })
        .collect();

    commands.entity(root).with_children(|cab| {
        for light in &def.lights {
            cab.spawn((
                PointLight {
                    color: Color::srgb(light.color[0], light.color[1], light.color[2]),
                    intensity: light.intensity,
                    range: light.range,
                    radius: light.radius,
                    shadow_maps_enabled: false,
                    ..default()
                },
                Transform::from_xyz(light.pos[0], light.pos[1], light.pos[2]),
            ));
        }
        for (part, material) in &part_materials {
            let mesh = match part.mesh.as_str() {
                "cylinder" => meshes.add(Cylinder::new(part.radius, part.height)),
                "sphere" => meshes.add(Sphere::new(part.radius).mesh().uv(16, 10)),
                _ => meshes.add(Cuboid::new(part.size[0], part.size[1], part.size[2])),
            };
            cab.spawn((
                Mesh3d(mesh),
                MeshMaterial3d(material.clone()),
                Transform::from_xyz(part.pos[0], part.pos[1], part.pos[2])
                    .with_rotation(rotation_deg(part.rotation_deg)),
            ));
        }

        // Dials: bezel, face plane, needle pivot and hub.
        for (dial, face_mesh, face_mat) in &dial_faces {
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(dial.radius * 1.07, 0.026))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_xyz(dial.pos[0], dial.pos[1], dial.pos[2])
                    .with_rotation(Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
            ));
            cab.spawn((
                Mesh3d(face_mesh.clone()),
                MeshMaterial3d(face_mat.clone()),
                Transform::from_xyz(dial.pos[0], dial.pos[1], dial.pos[2] - 0.014)
                    .with_rotation(rotation_deg([-90.0, 0.0, 0.0])),
            ));
            let angle0 = dial.angle_degrees(0.0).to_radians();
            cab.spawn((
                HstNeedle {
                    value: dial.value,
                    min: dial.min,
                    max: dial.max,
                    from_deg: dial.from_deg,
                    to_deg: dial.to_deg,
                },
                Transform::from_xyz(dial.pos[0], dial.pos[1], dial.pos[2] - 0.026)
                    .with_rotation(Quat::from_rotation_z(-angle0)),
                Visibility::default(),
            ))
            .with_children(|pivot| {
                pivot.spawn((
                    Mesh3d(meshes.add(Cuboid::new(
                        (dial.radius * 0.085).max(0.006),
                        dial.radius * 0.86,
                        0.006,
                    ))),
                    MeshMaterial3d(needle_mat.clone()),
                    Transform::from_xyz(0.0, dial.radius * 0.36, 0.0),
                ));
                pivot.spawn((
                    Mesh3d(meshes.add(Cylinder::new(dial.radius * 0.14, 0.010))),
                    MeshMaterial3d(rim_mat.clone()),
                    Transform::from_xyz(0.0, 0.0, 0.002)
                        .with_rotation(Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
                ));
            });
        }

        // Levers: fixed base, moving handle and knob.
        for lever in &def.levers {
            let handle_mat = material_map
                .get(&lever.material)
                .cloned()
                .unwrap_or_else(|| material(&HstMaterialDef::default(), materials));
            let knob_mat = material_map
                .get(&lever.knob_material)
                .cloned()
                .unwrap_or_else(|| material(&HstMaterialDef::default(), materials));
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(lever.base_radius, lever.base_height))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_xyz(lever.pivot[0], lever.pivot[1] - 0.02, lever.pivot[2]),
            ));
            cab.spawn((
                HstLever {
                    key: lever.key.clone(),
                    sweep_deg: lever.sweep_deg,
                },
                Transform::from_xyz(lever.pivot[0], lever.pivot[1], lever.pivot[2]),
                Visibility::default(),
            ))
            .with_children(|pivot| {
                pivot.spawn((
                    Mesh3d(meshes.add(Cuboid::new(
                        lever.handle_size[0],
                        lever.handle_size[1],
                        lever.handle_size[2],
                    ))),
                    MeshMaterial3d(handle_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] * 0.5, 0.0),
                ));
                pivot.spawn((
                    Mesh3d(meshes.add(Sphere::new(lever.knob_radius).mesh().uv(14, 8))),
                    MeshMaterial3d(knob_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] + lever.knob_radius * 0.35, 0.0),
                ));
            });
        }

        // Signal and AWS lamps.
        for lamp in &def.lamps {
            cab.spawn((
                HstLamp { kind: lamp.kind },
                Mesh3d(meshes.add(Sphere::new(lamp.radius).mesh().uv(12, 8))),
                MeshMaterial3d(off.clone()),
                Transform::from_xyz(lamp.pos[0], lamp.pos[1], lamp.pos[2]),
            ));
        }
    });

    // Screen readouts live on the cab UI root, which is shown only in Cab view.
    for readout in &def.readouts {
        commands.entity(root_ui).with_children(|ui| {
            ui.spawn((
                SessionEntity,
                HstReadout {
                    value: readout.value,
                    label: readout.label.clone(),
                    unit: readout.unit.clone(),
                },
                Node {
                    position_type: PositionType::Absolute,
                    left: Val::Percent(readout.x),
                    top: Val::Percent(readout.y),
                    width: Val::Percent(readout.width),
                    padding: UiRect::axes(Val::Px(6.0), Val::Px(2.0)),
                    ..default()
                },
                BackgroundColor(Color::srgba(0.015, 0.018, 0.022, 0.62)),
                Text::new(readout_text(readout, state)),
                TextFont::from_font_size(readout.font_size),
                TextColor(Color::srgb(
                    readout.color[0],
                    readout.color[1],
                    readout.color[2],
                )),
                TextLayout::justify(Justify::Left),
                ZIndex(5),
            ));
        });
    }

    let start = def.start_direction;
    Ok(SpawnedHstCab {
        root,
        // Camera centres follow the fitted car frame reference point, which
        // sits REFERENCE_HEIGHT_M above the rail top where this cab model's
        // root sits. Convert the asset's rail-top eye height to that space.
        eye_local: Vec3::new(
            def.eye_point[0],
            def.eye_point[1] - crate::physics::REFERENCE_HEIGHT_M,
            def.eye_point[2],
        ),
        base_pitch: -start[0].to_radians(),
        base_yaw: start[1].to_radians(),
        pitch_limit: def.rotation_limit[0].to_radians().abs().max(0.30),
        yaw_limit: def.rotation_limit[1].to_radians().abs().max(0.30),
        title: def.title,
    })
}

/// Per-frame update for HST needles, levers, lamps and readouts.
#[allow(clippy::too_many_arguments)]
pub fn update_hst_cab(
    state: Res<TrainState>,
    signals: Res<SignalState>,
    aws: Res<AwsState>,
    mut needles: Query<(&HstNeedle, &mut Transform), Without<HstLever>>,
    mut levers: Query<(&HstLever, &mut Transform), Without<HstNeedle>>,
    mut readouts: Query<(&HstReadout, &mut Text)>,
    mut lamps: Query<(&HstLamp, &mut MeshMaterial3d<StandardMaterial>)>,
    lamp_mats: Option<Res<HstCabLampMats>>,
) {
    for (needle, mut transform) in &mut needles {
        let value = dial_value(needle.value, &state);
        let span = (needle.max - needle.min).abs().max(1e-6);
        let fraction = ((value - needle.min) / span).clamp(0.0, 1.0);
        let mut sweep = (needle.to_deg - needle.from_deg).rem_euclid(360.0);
        if sweep <= 0.0 {
            sweep = 360.0;
        }
        let angle = (needle.from_deg + sweep * fraction).to_radians();
        transform.rotation = Quat::from_rotation_z(-angle);
    }
    for (lever, mut transform) in &mut levers {
        let fraction = if lever.key == "throttle" {
            state.throttle_fraction()
        } else {
            state.brake_fraction()
        };
        let sweep = lever.sweep_deg.to_radians();
        transform.rotation = Quat::from_rotation_x(-sweep * 0.5 + sweep * fraction);
    }
    for (readout, mut text) in &mut readouts {
        let def = HstReadoutDef {
            label: readout.label.clone(),
            value: readout.value,
            unit: readout.unit.clone(),
            ..default()
        };
        let value = readout_text(&def, &state);
        if text.0 != value {
            text.0 = value;
        }
    }
    if let Some(mats) = lamp_mats {
        let aspect = signals.next_aspect;
        for (lamp, mut slot) in &mut lamps {
            let active = match lamp.kind {
                LampKind::Green => aspect == Some(Aspect::Green),
                LampKind::Caution => aspect == Some(Aspect::Caution),
                LampKind::Danger => aspect == Some(Aspect::Danger),
                LampKind::Aws => aws.active,
            };
            slot.0 = if !active {
                mats.off.clone()
            } else {
                match lamp.kind {
                    LampKind::Green => mats.green.clone(),
                    LampKind::Caution => mats.caution.clone(),
                    LampKind::Danger => mats.danger.clone(),
                    LampKind::Aws => mats.aws.clone(),
                }
            };
        }
    }
}

// --- Proof capture ----------------------------------------------------------

#[derive(Default)]
pub(crate) struct CabProof {
    started: bool,
    frames: u32,
    shot: bool,
    exit_frames: u32,
}

/// Optional proof capture behind `OW_CAB_SHOT=<folder>`: start the built-in
/// HST on the first built-in route, switch to Cab view, drive the state to
/// mid-range values, save `hst_cab.png` in that folder, then exit.
pub fn hst_cab_proof(
    app_state: Res<State<AppState>>,
    mut next: ResMut<NextState<AppState>>,
    mut settings: ResMut<Settings>,
    mut rig: ResMut<CameraRig>,
    mut train: ResMut<TrainState>,
    mut exit: MessageWriter<AppExit>,
    mut commands: Commands,
    mut proof: Local<CabProof>,
) {
    let Ok(dir) = std::env::var("OW_CAB_SHOT") else {
        return;
    };
    if dir.trim().is_empty() {
        return;
    }
    match app_state.get() {
        AppState::Menu => {
            if !proof.started {
                proof.started = true;
                settings.selected_route = 0;
                settings.selected_train = 1;
                next.set(AppState::Loading);
            }
        }
        AppState::Playing => {
            proof.frames += 1;
            rig.mode = CameraMode::Cab;
            if proof.frames > 6 {
                train.throttle = 6;
                train.brake = 2;
                train.reverser = Reverser::Forward;
                train.speed_mps = 25.0;
            }
            if proof.frames == 18 && !proof.shot {
                let path = PathBuf::from(&dir).join("hst_cab.png");
                if let Some(parent) = path.parent() {
                    let _ = std::fs::create_dir_all(parent);
                }
                commands
                    .spawn(Screenshot::primary_window())
                    .observe(save_to_disk(path));
                proof.shot = true;
            }
            if proof.shot {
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
    use crate::train::MAX_BRAKE;
    use crate::trains::{TrainCatalog, VehicleKind};

    fn hst_state() -> TrainState {
        let catalog = TrainCatalog::builtin();
        let spec = catalog
            .trains
            .into_iter()
            .find(|t| t.spec.kind == crate::trains::TrainKind::Hst)
            .expect("HST in catalog")
            .spec;
        TrainState::new(5000.0, spec)
    }

    #[test]
    fn builtin_cab_asset_loads_and_has_key_parts() {
        let def = definition().expect("HST cab asset");
        assert_eq!(def.id, ASSET_ID);
        assert!(def.eye_point[1] > 2.9 && def.eye_point[1] < 3.3);
        assert!(def.eye_point[2] > 5.0 && def.eye_point[2] < 6.5);
        assert!(def.rotation_limit[0] >= 20.0 && def.rotation_limit[1] >= 40.0);
        assert!(def.materials.iter().any(|m| m.name == "dash_top"));
        assert!(def.parts.len() >= 30, "cab model should have real detail");
        for dial in &def.dials {
            assert!(
                dial.radius > 0.04 && dial.radius < 0.2,
                "{} radius",
                dial.key
            );
            assert!(dial.max > dial.min, "{} range", dial.key);
        }
        assert_eq!(
            def.dials
                .iter()
                .filter(|d| d.value == DialValue::Fuel)
                .count(),
            1,
            "fuel gauge is static"
        );
        assert!(def.readouts.iter().any(|r| r.value == DialValue::SpeedKmh));
        assert!(def.levers.iter().any(|l| l.key == "throttle"));
        assert!(def.levers.iter().any(|l| l.key == "brake"));
    }

    #[test]
    fn hst_43159_finds_its_own_builtin_cab_not_fallback() {
        let catalog = TrainCatalog::builtin();
        let hst = catalog
            .trains
            .iter()
            .find(|t| t.spec.kind == crate::trains::TrainKind::Hst)
            .expect("HST in catalog");
        let lead = hst
            .spec
            .vehicles
            .iter()
            .find(|v| v.label == "43159")
            .expect("43159 power car");
        assert_eq!(lead.kind, VehicleKind::PowerCar);
        assert_eq!(builtin_cab_id(lead), Some(ASSET_ID));
        assert!(
            lead.cab.as_ref().and_then(|c| c.cabview.as_ref()).is_none(),
            "built-in HST must not point at missing .cvf files"
        );
        // The lookup loads the asset and never falls back to the warning path.
        let def = definition().expect("built-in HST cab asset");
        assert_eq!(def.id, ASSET_ID);
        assert!(
            !crate::content::lines()
                .iter()
                .any(|line| line.contains("43159 cab") && line.contains("MISSING")),
            "no missing cab warning"
        );
        // The trailing power car also has the cab definition for reverse running.
        let tail = hst
            .spec
            .vehicles
            .iter()
            .find(|v| v.label == "43160")
            .expect("43160 power car");
        assert_eq!(builtin_cab_id(tail), Some(ASSET_ID));
    }

    #[test]
    fn dial_values_follow_train_state() {
        let mut state = hst_state();
        state.speed_mps = 25.0; // 90 km/h
        state.throttle = 6;
        state.brake = 2; // 40 percent brake
        assert!((dial_value(DialValue::SpeedKmh, &state) - 90.0).abs() < 0.01);
        assert!((dial_value(DialValue::ThrottleNotch, &state) - 6.0).abs() < 0.01);
        assert!((dial_value(DialValue::BrakePipePsi, &state) - (90.0 - 26.0 * 0.4)).abs() < 0.01);
        assert!((dial_value(DialValue::BrakeCylPsi, &state) - 72.0 * 0.4).abs() < 0.01);
        assert!((dial_value(DialValue::MainResPsi, &state) - (135.0 - 4.0 * 0.4)).abs() < 0.01);
        // Fuel has no simulation state; it must stay static.
        assert_eq!(dial_value(DialValue::Fuel, &state), 0.0);
        state.brake = MAX_BRAKE;
        assert!((dial_value(DialValue::BrakePipePsi, &state) - 64.0).abs() < 0.01);
        assert!((dial_value(DialValue::BrakeCylPsi, &state) - 72.0).abs() < 0.01);
    }

    #[test]
    fn dial_angles_clamp_and_sweep_clockwise() {
        let dial = HstDialDef {
            from_deg: 225.0,
            to_deg: 135.0,
            ..default()
        };
        assert!((dial.angle_degrees(0.0) - 225.0).abs() < 0.01);
        assert!((dial.angle_degrees(0.5) - 360.0).abs() < 0.01);
        assert!((dial.angle_degrees(1.0) - 495.0).abs() < 0.01);
        assert!((dial.angle_degrees(-2.0) - 225.0).abs() < 0.01);
        assert!((dial.angle_degrees(3.0) - 495.0).abs() < 0.01);
    }

    #[test]
    fn readouts_format_live_and_static_values() {
        let mut state = hst_state();
        state.speed_mps = 25.0;
        state.throttle = 4;
        state.brake = 0;
        state.reverser = Reverser::Reverse;
        let speed = HstReadoutDef {
            label: "SPEED".into(),
            value: DialValue::SpeedKmh,
            unit: "km/h".into(),
            ..default()
        };
        assert_eq!(readout_text(&speed, &state), "SPEED 90 km/h");
        let power = HstReadoutDef {
            label: "POWER".into(),
            value: DialValue::ThrottleNotch,
            unit: "notch".into(),
            ..default()
        };
        assert_eq!(readout_text(&power, &state), "POWER 4 notch");
        let rev = HstReadoutDef {
            label: "REVERSER".into(),
            value: DialValue::Reverser,
            ..default()
        };
        assert_eq!(readout_text(&rev, &state), "REVERSER REV");
        let fuel = HstReadoutDef {
            label: "FUEL".into(),
            value: DialValue::Fuel,
            unit: "%".into(),
            ..default()
        };
        assert_eq!(readout_text(&fuel, &state), "FUEL 0 %");
    }
}
