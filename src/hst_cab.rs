//! Built-in BR InterCity 125 (Class 43) driving cab.
//!
//! The cab definition, materials, model parts, eye point, pan limits, dials,
//! levers, lamps and readouts live in `assets/cabs/hst/cab.ron`. This module
//! loads that asset, builds the 3D cab with Bevy meshes and generated panel,
//! gauge-face and label textures, and drives the needles and readouts from the
//! train state. It is our own model and code; no OpenRails cab assets are
//! copied.

use bevy::{
    asset::RenderAssetUsages,
    image::ImageSampler,
    mesh::{Indices, PrimitiveTopology},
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
/// Other built-in cabs. Each asset uses the same definition format as the
/// HST cab, so one renderer and one set of live gauges serves them all.
const CLASS66_CAB_RON: &str = include_str!("../assets/cabs/class66/cab.ron");
const CLASS158_CAB_RON: &str = include_str!("../assets/cabs/class158/cab.ron");
const CLASS390_CAB_RON: &str = include_str!("../assets/cabs/class390/cab.ron");
const CLASS08_CAB_RON: &str = include_str!("../assets/cabs/class08/cab.ron");

/// Built-in cab ids that have a cab asset in `assets/cabs/<id>/cab.ron`.
pub const BUILTIN_CAB_IDS: &[&str] = &["hst", "class66", "class158", "class390", "class08"];

/// Instrument panel plane: centre point, rake angle and size in metres.
/// Panel-local `x` runs to the driver's right, `y` up the panel and `z`
/// points away from the driver (toward the windscreen).
const PANEL_CENTRE: Vec3 = Vec3::new(0.0, 2.60, 6.47);
const PANEL_TILT_DEG: f32 = 20.0;
const PANEL_W: f32 = 2.30;
const PANEL_H: f32 = 0.46;

fn panel_quat() -> Quat {
    Quat::from_rotation_x(PANEL_TILT_DEG.to_radians())
}

/// World point for a panel-local `(x, y)` and offset `toward` the driver.
fn panel_point(x: f32, y: f32, toward: f32) -> Vec3 {
    PANEL_CENTRE + panel_quat() * Vec3::new(x, y, -toward)
}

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
    pub unlit: bool,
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
            unlit: false,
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
    pub radius2: f32,
    pub height: f32,
    pub rotation_deg: [f32; 3],
    pub material: String,
    pub text: String,
    pub text_color: [f32; 3],
    pub bg_color: [f32; 3],
    pub bg_alpha: f32,
    pub texture: String,
    pub corner: f32,
    pub to: [f32; 3],
    pub arc_deg: f32,
    pub panel: bool,
    pub panel_pos: [f32; 2],
    pub panel_offset: f32,
    pub font_scale: f32,
}

impl Default for HstPartDef {
    fn default() -> Self {
        Self {
            mesh: "box".to_string(),
            pos: [0.0; 3],
            size: [1.0; 3],
            radius: 0.1,
            radius2: 0.0,
            height: 0.1,
            rotation_deg: [0.0; 3],
            material: String::new(),
            text: String::new(),
            text_color: [0.95, 0.95, 0.90],
            bg_color: [0.0; 3],
            bg_alpha: 0.0,
            texture: String::new(),
            corner: 0.0,
            to: [0.0; 3],
            arc_deg: 360.0,
            panel: false,
            panel_pos: [0.0; 2],
            panel_offset: 0.0,
            font_scale: 0.62,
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
            pos: [0.0, 3.0, 5.5],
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
    SpeedMph,
    BrakePipePsi,
    BrakeCylPsi,
    MainResPsi,
    BrakePipeBar,
    BrakeCylBar,
    MainResBar,
    /// Vacuum brake reading in inches of mercury: 21 inHg released, 0 full brake.
    BrakeVacuumInHg,
    Amps,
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
    pub label_left: String,
    pub label_right: String,
    pub value: DialValue,
    pub value2: Option<DialValue>,
    pub pos: [f32; 3],
    pub panel: bool,
    pub panel_pos: [f32; 2],
    pub panel_offset: f32,
    pub radius: f32,
    pub min: f32,
    pub max: f32,
    pub minor_step: f32,
    pub major_step: f32,
    pub from_deg: f32,
    pub to_deg: f32,
    pub unit: String,
    pub decimals: usize,
    pub face_style: String,
}

impl Default for HstDialDef {
    fn default() -> Self {
        Self {
            key: String::new(),
            label: String::new(),
            label_left: String::new(),
            label_right: String::new(),
            value: DialValue::Fuel,
            value2: None,
            pos: [0.0; 3],
            panel: false,
            panel_pos: [0.0; 2],
            panel_offset: 0.0,
            radius: 0.08,
            min: 0.0,
            max: 100.0,
            minor_step: 10.0,
            major_step: 20.0,
            from_deg: 225.0,
            to_deg: 135.0,
            unit: String::new(),
            decimals: 0,
            face_style: String::new(),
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

    fn centre(&self) -> Vec3 {
        if self.panel {
            panel_point(self.panel_pos[0], self.panel_pos[1], self.panel_offset)
        } else {
            Vec3::from_array(self.pos)
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(default)]
pub struct HstLeverDef {
    pub key: String,
    pub pivot: [f32; 3],
    pub panel: bool,
    pub panel_pos: [f32; 2],
    pub panel_offset: f32,
    pub handle_size: [f32; 3],
    pub knob_radius: f32,
    pub base_radius: f32,
    pub base_height: f32,
    pub material: String,
    pub knob_material: String,
    pub sweep_deg: f32,
    /// "x" tilts the lever fore and aft, "z" swings it across the panel.
    pub axis: String,
}

impl Default for HstLeverDef {
    fn default() -> Self {
        Self {
            key: String::new(),
            pivot: [0.0; 3],
            panel: false,
            panel_pos: [0.0; 2],
            panel_offset: 0.0,
            handle_size: [0.06, 0.3, 0.06],
            knob_radius: 0.05,
            base_radius: 0.06,
            base_height: 0.04,
            material: "lever_black".to_string(),
            knob_material: "lever_black".to_string(),
            sweep_deg: 50.0,
            axis: "x".to_string(),
        }
    }
}

impl HstLeverDef {
    fn pivot_point(&self) -> Vec3 {
        if self.panel {
            panel_point(self.panel_pos[0], self.panel_pos[1], self.panel_offset)
        } else {
            Vec3::from_array(self.pivot)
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
    pub panel: bool,
    pub panel_pos: [f32; 2],
    pub panel_offset: f32,
    pub radius: f32,
}

impl Default for HstLampDef {
    fn default() -> Self {
        Self {
            kind: LampKind::Green,
            pos: [0.0; 3],
            panel: false,
            panel_pos: [0.0; 2],
            panel_offset: 0.0,
            radius: 0.015,
        }
    }
}

impl HstLampDef {
    fn point(&self) -> Vec3 {
        if self.panel {
            panel_point(self.panel_pos[0], self.panel_pos[1], self.panel_offset)
        } else {
            Vec3::from_array(self.pos)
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

/// Parse one of the built-in cab assets by id.
pub fn builtin_cab_definition(id: &str) -> Result<HstCabDef, String> {
    let source = match id {
        "hst" => CAB_RON,
        "class66" => CLASS66_CAB_RON,
        "class158" => CLASS158_CAB_RON,
        "class390" => CLASS390_CAB_RON,
        "class08" => CLASS08_CAB_RON,
        other => return Err(format!("unknown built-in cab id {other:?}")),
    };
    let path = format!("assets/cabs/{id}/cab.ron");
    let def: HstCabDef = ron::from_str(source).map_err(|e| format!("{path}: {e}"))?;
    if def.id != id {
        return Err(format!("{path}: id {:?} does not match {id:?}", def.id));
    }
    if def.eye_point.iter().any(|v| !v.is_finite()) {
        return Err(format!("{path}: eye_point is not finite"));
    }
    if def.dials.is_empty() || !def.dials.iter().any(|d| d.key == "speed") {
        return Err(format!("{path}: no speed dial"));
    }
    if def.parts.len() < 30 {
        return Err(format!("{path}: too few cab parts"));
    }
    Ok(def)
}

/// Parse the built-in HST cab asset.
pub fn definition() -> Result<HstCabDef, String> {
    builtin_cab_definition(ASSET_ID)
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
        DialValue::SpeedMph => state.speed_mph(),
        DialValue::BrakePipePsi => 90.0 - 26.0 * state.brake_fraction(),
        DialValue::BrakeCylPsi => 72.0 * state.brake_fraction(),
        DialValue::MainResPsi => 135.0 - 4.0 * state.brake_fraction(),
        DialValue::BrakePipeBar => (90.0 - 26.0 * state.brake_fraction()) / 14.5038,
        DialValue::BrakeCylBar => (72.0 * state.brake_fraction()) / 14.5038,
        DialValue::MainResBar => (135.0 - 4.0 * state.brake_fraction()) / 14.5038,
        DialValue::BrakeVacuumInHg => 21.0 * (1.0 - state.brake_fraction()),
        DialValue::Amps => traction_fraction(state) * 20.0,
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
    base_rotation: Quat,
}

#[derive(Component)]
pub(crate) struct HstLever {
    key: String,
    sweep_deg: f32,
    axis_z: bool,
    base_rotation: Quat,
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
        unlit: def.unlit,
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

// --- 2D canvas for generated panel, gauge and label textures -----------------

struct Canvas {
    w: usize,
    h: usize,
    px: Vec<u8>,
}

impl Canvas {
    fn new(w: usize, h: usize) -> Self {
        Self {
            w,
            h,
            px: vec![0; w * h * 4],
        }
    }

    fn blend(&mut self, x: i32, y: i32, rgb: [u8; 3], a: f32) {
        if x < 0 || y < 0 || x >= self.w as i32 || y >= self.h as i32 || a <= 0.0 {
            return;
        }
        let i = (y as usize * self.w + x as usize) * 4;
        let sa = a.clamp(0.0, 1.0);
        let da = self.px[i + 3] as f32 / 255.0;
        let oa = sa + da * (1.0 - sa);
        if oa <= 1e-5 {
            return;
        }
        for k in 0..3 {
            let s = rgb[k] as f32;
            let d = self.px[i + k] as f32;
            self.px[i + k] = ((s * sa + d * da * (1.0 - sa)) / oa).clamp(0.0, 255.0) as u8;
        }
        self.px[i + 3] = (oa * 255.0).clamp(0.0, 255.0) as u8;
    }

    fn rect(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, rgb: [u8; 3], a: f32) {
        let (xa, xb) = (x0.min(x1), x0.max(x1));
        let (ya, yb) = (y0.min(y1), y0.max(y1));
        let px0 = xa.floor().max(0.0) as i32;
        let px1 = xb.ceil().min(self.w as f32) as i32;
        let py0 = ya.floor().max(0.0) as i32;
        let py1 = yb.ceil().min(self.h as f32) as i32;
        for y in py0..py1 {
            let cy = ((y as f32 + 1.0).min(yb) - (y as f32).max(ya)).clamp(0.0, 1.0);
            if cy <= 0.0 {
                continue;
            }
            for x in px0..px1 {
                let cx = ((x as f32 + 1.0).min(xb) - (x as f32).max(xa)).clamp(0.0, 1.0);
                if cx > 0.0 {
                    self.blend(x, y, rgb, a * cx * cy);
                }
            }
        }
    }

    fn round_rect(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, r: f32, rgb: [u8; 3], a: f32) {
        let (xa, xb) = (x0.min(x1), x0.max(x1));
        let (ya, yb) = (y0.min(y1), y0.max(y1));
        let cx = (xa + xb) * 0.5;
        let cy = (ya + yb) * 0.5;
        let hw = (xb - xa) * 0.5;
        let hh = (yb - ya) * 0.5;
        let r = r.min(hw).min(hh).max(0.0);
        let px0 = xa.floor().max(0.0) as i32;
        let px1 = xb.ceil().min(self.w as f32) as i32;
        let py0 = ya.floor().max(0.0) as i32;
        let py1 = yb.ceil().min(self.h as f32) as i32;
        for y in py0..py1 {
            for x in px0..px1 {
                let dx = (x as f32 + 0.5 - cx).abs() - (hw - r);
                let dy = (y as f32 + 0.5 - cy).abs() - (hh - r);
                let d =
                    (dx.max(0.0).powi(2) + dy.max(0.0).powi(2)).sqrt() + dx.max(dy).min(0.0) - r;
                let cov = (0.5 - d).clamp(0.0, 1.0);
                if cov > 0.0 {
                    self.blend(x, y, rgb, a * cov);
                }
            }
        }
    }

    fn circle(&mut self, cx: f32, cy: f32, r: f32, rgb: [u8; 3], a: f32) {
        let px0 = (cx - r - 1.0).floor().max(0.0) as i32;
        let px1 = (cx + r + 1.0).ceil().min(self.w as f32) as i32;
        let py0 = (cy - r - 1.0).floor().max(0.0) as i32;
        let py1 = (cy + r + 1.0).ceil().min(self.h as f32) as i32;
        for y in py0..py1 {
            for x in px0..px1 {
                let d = ((x as f32 + 0.5 - cx).powi(2) + (y as f32 + 0.5 - cy).powi(2)).sqrt() - r;
                let cov = (0.5 - d).clamp(0.0, 1.0);
                if cov > 0.0 {
                    self.blend(x, y, rgb, a * cov);
                }
            }
        }
    }

    fn ring(&mut self, cx: f32, cy: f32, r: f32, thickness: f32, rgb: [u8; 3], a: f32) {
        let ro = r + thickness * 0.5 + 1.0;
        let px0 = (cx - ro).floor().max(0.0) as i32;
        let px1 = (cx + ro).ceil().min(self.w as f32) as i32;
        let py0 = (cy - ro).floor().max(0.0) as i32;
        let py1 = (cy + ro).ceil().min(self.h as f32) as i32;
        for y in py0..py1 {
            for x in px0..px1 {
                let d = ((x as f32 + 0.5 - cx).powi(2) + (y as f32 + 0.5 - cy).powi(2)).sqrt();
                let cov = (0.5 - (d - r).abs() + thickness * 0.5).clamp(0.0, 1.0);
                if cov > 0.0 {
                    self.blend(x, y, rgb, a * cov);
                }
            }
        }
    }

    fn line(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, thickness: f32, rgb: [u8; 3], a: f32) {
        let half = thickness * 0.5;
        let pad = half + 1.0;
        let px0 = (x0.min(x1) - pad).floor().max(0.0) as i32;
        let px1 = (x0.max(x1) + pad).ceil().min(self.w as f32) as i32;
        let py0 = (y0.min(y1) - pad).floor().max(0.0) as i32;
        let py1 = (y0.max(y1) + pad).ceil().min(self.h as f32) as i32;
        let dx = x1 - x0;
        let dy = y1 - y0;
        let len2 = dx * dx + dy * dy;
        for y in py0..py1 {
            for x in px0..px1 {
                let qx = x as f32 + 0.5 - x0;
                let qy = y as f32 + 0.5 - y0;
                let t = if len2 > 1e-6 {
                    ((qx * dx + qy * dy) / len2).clamp(0.0, 1.0)
                } else {
                    0.0
                };
                let rx = qx - dx * t;
                let ry = qy - dy * t;
                let d = (rx * rx + ry * ry).sqrt() - half;
                let cov = (0.5 - d).clamp(0.0, 1.0);
                if cov > 0.0 {
                    self.blend(x, y, rgb, a * cov);
                }
            }
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn text(
        &mut self,
        text: &str,
        x: f32,
        baseline: f32,
        cap_h: f32,
        thickness: f32,
        rgb: [u8; 3],
        a: f32,
    ) {
        crate::train::hst_livery::draw_text_auto(
            &mut self.px,
            self.w,
            self.h,
            text,
            x,
            baseline,
            cap_h,
            thickness,
            rgb,
            a,
        );
    }

    #[allow(clippy::too_many_arguments)]
    fn text_centered(
        &mut self,
        text: &str,
        cx: f32,
        baseline: f32,
        cap_h: f32,
        thickness: f32,
        rgb: [u8; 3],
        a: f32,
    ) {
        let w = crate::train::hst_livery::stroke_text_width(text, cap_h);
        self.text(text, cx - w * 0.5, baseline, cap_h, thickness, rgb, a);
    }

    fn to_image(self) -> Image {
        rgba_image(self.w as u32, self.h as u32, self.px)
    }
}

fn screw(c: &mut Canvas, x: f32, y: f32) {
    c.circle(x, y, 8.0, [58, 60, 60], 1.0);
    c.circle(x, y, 6.0, [176, 178, 176], 1.0);
    c.line(x - 4.0, y - 2.0, x + 4.0, y + 2.0, 2.0, [70, 72, 72], 1.0);
}

fn draw_lamp(c: &mut Canvas, cx: f32, cy: f32, r: f32, rgb: [u8; 3], lit: bool) {
    c.circle(cx, cy, r + 4.5, [16, 17, 19], 1.0);
    c.ring(cx, cy, r + 2.5, 2.5, [92, 94, 95], 1.0);
    if lit {
        c.circle(cx, cy, r, rgb, 1.0);
        c.circle(
            cx - r * 0.28,
            cy - r * 0.28,
            r * 0.32,
            [255, 255, 255],
            0.45,
        );
    } else {
        c.circle(
            cx,
            cy,
            r,
            [
                (rgb[0] as f32 * 0.22 + 10.0) as u8,
                (rgb[1] as f32 * 0.22 + 10.0) as u8,
                (rgb[2] as f32 * 0.22 + 10.0) as u8,
            ],
            1.0,
        );
    }
}

fn draw_knob(c: &mut Canvas, cx: f32, cy: f32, r: f32) {
    c.circle(cx, cy, r + 3.0, [20, 21, 23], 1.0);
    c.circle(cx, cy, r, [34, 36, 38], 1.0);
    c.line(
        cx,
        cy,
        cx + r * 0.55,
        cy - r * 0.55,
        3.0,
        [220, 220, 214],
        1.0,
    );
}

fn draw_recess(c: &mut Canvas, cx: f32, cy: f32, r_out: f32, r_in: f32) {
    let px0 = (cx - r_out - 2.0).floor().max(0.0) as i32;
    let px1 = (cx + r_out + 2.0).ceil().min(c.w as f32) as i32;
    let py0 = (cy - r_out - 2.0).floor().max(0.0) as i32;
    let py1 = (cy + r_out + 2.0).ceil().min(c.h as f32) as i32;
    for y in py0..py1 {
        for x in px0..px1 {
            let dx = x as f32 + 0.5 - cx;
            let dy = y as f32 + 0.5 - cy;
            let d = (dx * dx + dy * dy).sqrt();
            if d <= r_out {
                let t = ((d - r_in) / (r_out - r_in).max(1.0)).clamp(0.0, 1.0);
                let base = 150.0 * (0.62 + 0.38 * t);
                let dir = (dx * 0.55 + dy * 0.83) / r_out;
                let lift = dir * 26.0 * (1.0 - t * 0.45);
                let v = (base + lift).clamp(0.0, 255.0) as u8;
                let cov = (r_out - d + 0.5).clamp(0.0, 1.0);
                c.blend(x, y, [v, (v as f32 * 1.01).min(255.0) as u8, v], cov);
            }
            if d <= r_in {
                let cov = (r_in - d + 0.5).clamp(0.0, 1.0);
                c.blend(x, y, [15, 16, 18], cov);
            }
        }
    }
    c.ring(cx, cy, r_out, 2.5, [98, 100, 99], 0.85);
    c.ring(cx, cy, r_in, 2.0, [64, 66, 66], 0.85);
}

fn draw_strip(c: &mut Canvas, x0: f32, y0: f32, x1: f32, y1: f32) {
    c.round_rect(x0, y0, x1, y1, 5.0, [36, 38, 40], 1.0);
    c.rect(x0 + 3.0, y0 + 2.0, x1 - 3.0, y0 + 4.0, [92, 94, 96], 0.8);
    c.rect(x0 + 3.0, y1 - 4.0, x1 - 3.0, y1 - 2.0, [16, 17, 19], 0.9);
}

fn panel_image(def: &HstCabDef) -> Image {
    let w = 2300usize;
    let h = 460usize;
    let mut c = Canvas::new(w, h);
    let mx = |x: f32| (x + 1.15) * 1000.0;
    let my = |y: f32| (0.23 - y) * 1000.0;

    // Grey painted metal with a soft vertical gradient and fine grain.
    for y in 0..h {
        for x in 0..w {
            let t = y as f32 / h as f32;
            let base = 154.0 - 14.0 * t;
            let n = (((x as u32).wrapping_mul(73856093) ^ (y as u32).wrapping_mul(19349663)) % 9)
                as f32
                - 4.0;
            let v = (base + n).clamp(0.0, 255.0) as u8;
            let i = (y * w + x) * 4;
            c.px[i] = v;
            c.px[i + 1] = (v as f32 * 1.005).min(255.0) as u8;
            c.px[i + 2] = v;
            c.px[i + 3] = 255;
        }
    }
    // Panel edge shadow and top highlight.
    c.rect(0.0, 0.0, w as f32, 4.0, [196, 198, 196], 0.8);
    c.rect(0.0, h as f32 - 5.0, w as f32, h as f32, [70, 72, 72], 0.9);
    c.rect(0.0, 0.0, 4.0, h as f32, [80, 82, 82], 0.8);
    c.rect(w as f32 - 4.0, 0.0, w as f32, h as f32, [80, 82, 82], 0.8);

    // Section seams.
    for seam in [-0.30_f32, 0.02, 0.62] {
        let x = mx(seam);
        c.rect(x - 2.0, 0.0, x + 1.0, h as f32, [74, 76, 76], 0.9);
        c.rect(x + 1.0, 0.0, x + 3.0, h as f32, [186, 188, 186], 0.7);
    }

    // Screws around the panel sections.
    for &(sx, sy) in &[
        (-1.12_f32, 0.212_f32),
        (-0.72, 0.212),
        (-0.33, 0.212),
        (-0.33, -0.212),
        (-0.72, -0.212),
        (-1.12, -0.212),
        (-0.27, 0.212),
        (-0.27, -0.212),
        (0.0, 0.212),
        (0.0, -0.212),
        (0.05, 0.212),
        (0.32, 0.212),
        (0.59, 0.212),
        (0.05, -0.212),
        (0.32, -0.212),
        (0.59, -0.212),
        (0.65, 0.212),
        (0.88, 0.212),
        (1.12, 0.212),
        (0.65, -0.212),
        (0.88, -0.212),
        (1.12, -0.212),
    ] {
        screw(&mut c, mx(sx), my(sy));
    }

    // --- Left panel ---------------------------------------------------------
    // Black switch plate with two small toggles.
    c.round_rect(
        mx(-1.13),
        my(0.205),
        mx(-1.02),
        my(0.145),
        4.0,
        [30, 32, 34],
        1.0,
    );
    for tx in [-1.095_f32, -1.055] {
        c.circle(mx(tx), my(0.175), 8.0, [14, 15, 16], 1.0);
        c.line(
            mx(tx),
            my(0.175),
            mx(tx) + 3.0,
            my(0.175) - 9.0,
            3.0,
            [170, 172, 170],
            1.0,
        );
    }
    // Orange rotary switch.
    c.circle(mx(-1.075), my(0.092), 30.0, [150, 70, 8], 1.0);
    c.circle(mx(-1.075), my(0.092), 26.0, [232, 118, 18], 1.0);
    c.circle(mx(-1.075), my(0.092), 15.0, [188, 88, 10], 1.0);
    c.line(
        mx(-1.075),
        my(0.092),
        mx(-1.075) + 12.0,
        my(0.092) - 16.0,
        5.0,
        [250, 240, 220],
        1.0,
    );

    // TPWS plate.
    c.round_rect(
        mx(-1.145),
        my(0.02),
        mx(-1.058),
        my(-0.20),
        3.0,
        [206, 206, 198],
        1.0,
    );
    c.rect(
        mx(-1.145),
        my(0.02),
        mx(-1.058),
        my(0.018),
        [90, 92, 92],
        0.9,
    );
    c.rect(
        mx(-1.145),
        my(-0.198),
        mx(-1.058),
        my(-0.20),
        [90, 92, 92],
        0.9,
    );
    let tpx = mx(-1.1015);
    c.text_centered("BRAKE", tpx, my(0.002), 7.0, 1.6, [30, 30, 30], 1.0);
    c.text_centered("DEMAND", tpx, my(-0.010), 7.0, 1.6, [30, 30, 30], 1.0);
    draw_lamp(&mut c, tpx, my(-0.032), 9.0, [215, 35, 28], true);
    c.text_centered("TEMP", tpx, my(-0.055), 6.0, 1.4, [30, 30, 30], 1.0);
    c.text_centered("ISOLATION", tpx, my(-0.066), 6.0, 1.4, [30, 30, 30], 1.0);
    c.text_centered("FAULT", tpx, my(-0.077), 6.0, 1.4, [30, 30, 30], 1.0);
    draw_lamp(&mut c, tpx, my(-0.094), 8.0, [235, 170, 30], true);
    c.text_centered("TRAIN STOP", tpx, my(-0.112), 5.5, 1.3, [30, 30, 30], 1.0);
    c.text_centered("OVERRIDE", tpx, my(-0.122), 5.5, 1.3, [30, 30, 30], 1.0);
    c.rect(
        tpx - 8.0,
        my(-0.132),
        tpx + 8.0,
        my(-0.148),
        [235, 170, 30],
        1.0,
    );
    c.text_centered("TPWS", tpx, my(-0.182), 9.0, 2.0, [30, 30, 30], 1.0);

    // Reverser plate.
    c.round_rect(
        mx(-1.05),
        my(-0.02),
        mx(-0.90),
        my(-0.18),
        3.0,
        [20, 22, 24],
        1.0,
    );
    c.round_rect(
        mx(-1.05),
        my(-0.02),
        mx(-0.90),
        my(-0.18),
        3.0,
        [96, 98, 98],
        0.0,
    );
    c.rect(
        mx(-1.05),
        my(-0.02),
        mx(-0.90),
        my(-0.022),
        [110, 112, 112],
        0.9,
    );
    c.rect(
        mx(-1.05),
        my(-0.178),
        mx(-0.90),
        my(-0.18),
        [110, 112, 112],
        0.9,
    );
    c.text_centered(
        "FWD",
        mx(-0.975),
        my(-0.040),
        8.0,
        1.8,
        [238, 238, 232],
        1.0,
    );
    c.text_centered(
        "REV",
        mx(-0.975),
        my(-0.168),
        8.0,
        1.8,
        [238, 238, 232],
        1.0,
    );
    c.text_centered(
        "OFF",
        mx(-1.030),
        my(-0.108),
        7.0,
        1.6,
        [238, 238, 232],
        1.0,
    );
    c.text_centered(
        "ENG",
        mx(-0.925),
        my(-0.098),
        6.5,
        1.5,
        [238, 238, 232],
        1.0,
    );
    c.text_centered(
        "ONLY",
        mx(-0.925),
        my(-0.110),
        6.5,
        1.5,
        [238, 238, 232],
        1.0,
    );
    c.line(
        mx(-0.975),
        my(-0.055),
        mx(-0.975),
        my(-0.150),
        5.0,
        [64, 66, 68],
        1.0,
    );
    for ty in [-0.055_f32, -0.085, -0.115, -0.150] {
        c.line(
            mx(-0.975) - 7.0,
            my(ty),
            mx(-0.975) + 7.0,
            my(ty),
            2.0,
            [150, 152, 150],
            0.9,
        );
    }

    // Indicator strips.
    draw_strip(&mut c, mx(-0.89), my(-0.065), mx(-0.36), my(-0.125));
    draw_strip(&mut c, mx(-0.89), my(-0.130), mx(-0.36), my(-0.190));
    let strip1: [(f32, [u8; 3], bool, &str); 6] = [
        (-0.845, [215, 35, 28], false, "OFF"),
        (-0.760, [235, 170, 30], false, "TRAIN SUPPLY"),
        (-0.675, [232, 232, 224], true, "ON"),
        (-0.590, [40, 110, 220], true, "LED TEST"),
        (-0.505, [205, 208, 204], true, "GENERAL FAULT"),
        (-0.420, [215, 35, 28], true, "WINDSCREEN WASH"),
    ];
    for (lx, rgb, lit, label) in strip1 {
        let r = if lx == -0.505 { 19.0 } else { 15.0 };
        draw_lamp(&mut c, mx(lx), my(-0.090), r, rgb, lit);
        c.text_centered(
            label,
            mx(lx),
            my(-0.125) + 10.0,
            6.0,
            1.3,
            [228, 228, 220],
            1.0,
        );
    }
    let strip2: [(f32, [u8; 3], bool, &str); 6] = [
        (-0.845, [30, 190, 80], false, "OFF"),
        (-0.760, [232, 232, 224], true, "OFF"),
        (-0.675, [215, 35, 28], true, "ON"),
        (-0.590, [215, 35, 28], true, "FIRE ALARM TEST"),
        (-0.505, [215, 35, 28], false, "AWS"),
        (-0.420, [215, 35, 28], true, "WIPER"),
    ];
    for (lx, rgb, lit, label) in strip2 {
        draw_lamp(&mut c, mx(lx), my(-0.155), 15.0, rgb, lit);
        c.text_centered(
            label,
            mx(lx),
            my(-0.190) + 10.0,
            6.0,
            1.3,
            [228, 228, 220],
            1.0,
        );
    }

    // --- Centre panel -------------------------------------------------------
    c.rect(
        mx(-0.30),
        my(0.23),
        mx(0.02),
        my(-0.23),
        [124, 126, 124],
        1.0,
    );
    c.rect(
        mx(-0.30),
        my(0.23),
        mx(-0.292),
        my(-0.23),
        [86, 88, 88],
        0.9,
    );
    c.rect(mx(0.012), my(0.23), mx(0.02), my(-0.23), [86, 88, 88], 0.9);
    // Clipboard with a printed timetable.
    c.round_rect(
        mx(-0.20),
        my(0.18),
        mx(-0.02),
        my(-0.17),
        5.0,
        [104, 80, 52],
        1.0,
    );
    c.round_rect(
        mx(-0.20),
        my(0.18),
        mx(-0.02),
        my(-0.17),
        5.0,
        [60, 46, 30],
        0.0,
    );
    c.round_rect(
        mx(-0.135),
        my(0.20),
        mx(-0.085),
        my(0.155),
        4.0,
        [186, 188, 184],
        1.0,
    );
    c.rect(
        mx(-0.125),
        my(0.175),
        mx(-0.095),
        my(0.165),
        [120, 122, 120],
        1.0,
    );
    c.rect(
        mx(-0.19),
        my(0.15),
        mx(-0.03),
        my(-0.16),
        [238, 236, 228],
        1.0,
    );
    c.text(
        "DEPARTURES",
        mx(-0.178),
        my(0.128),
        9.0,
        1.8,
        [50, 50, 50],
        1.0,
    );
    c.line(
        mx(-0.18),
        my(0.120),
        mx(-0.04),
        my(0.120),
        1.5,
        [80, 80, 80],
        1.0,
    );
    let rows = [
        ("07:42", "PADDINGTON"),
        ("08:15", "READING"),
        ("08:48", "SWINDON"),
        ("09:12", "BATH SPA"),
        ("09:30", "BRISTOL TM"),
        ("10:05", "NEWPORT"),
        ("10:35", "CARDIFF"),
        ("11:10", "SWANSEA"),
        ("11:55", "BRIDGEND"),
        ("12:20", "PORT TALBOT"),
        ("12:45", "NEATH"),
        ("13:05", "SWANSEA"),
    ];
    for (i, (time, place)) in rows.iter().enumerate() {
        let base = my(0.102 - i as f32 * 0.0215);
        c.text(time, mx(-0.178), base, 6.0, 1.3, [55, 55, 55], 1.0);
        c.text(place, mx(-0.132), base, 6.0, 1.3, [55, 55, 55], 1.0);
    }
    // Speaker grille and vent.
    c.circle(mx(-0.255), my(-0.10), 27.0, [34, 36, 38], 1.0);
    c.ring(mx(-0.255), my(-0.10), 27.0, 2.5, [92, 94, 94], 1.0);
    for gy in -2..=2 {
        for gx in -2..=2 {
            if gx * gx + gy * gy <= 5 {
                c.circle(
                    mx(-0.255) + gx as f32 * 8.0,
                    my(-0.10) + gy as f32 * 8.0,
                    2.2,
                    [120, 122, 122],
                    0.9,
                );
            }
        }
    }
    c.circle(mx(-0.255), my(0.12), 21.0, [44, 46, 48], 1.0);
    c.ring(mx(-0.255), my(0.12), 21.0, 3.0, [110, 112, 112], 1.0);
    for k in -1..=1 {
        c.line(
            mx(-0.255) - 13.0,
            my(0.12) + k as f32 * 8.0,
            mx(-0.255) + 13.0,
            my(0.12) + k as f32 * 8.0,
            2.5,
            [92, 94, 94],
            0.9,
        );
    }

    // --- Right panel --------------------------------------------------------
    // MAX SPEED plate.
    c.round_rect(
        mx(0.05),
        my(0.215),
        mx(0.36),
        my(0.183),
        3.0,
        [22, 24, 26],
        1.0,
    );
    c.round_rect(
        mx(0.05),
        my(0.215),
        mx(0.36),
        my(0.183),
        3.0,
        [110, 112, 112],
        0.0,
    );
    c.rect(
        mx(0.05),
        my(0.215),
        mx(0.36),
        my(0.213),
        [120, 122, 122],
        0.9,
    );
    c.rect(
        mx(0.05),
        my(0.185),
        mx(0.36),
        my(0.183),
        [120, 122, 122],
        0.9,
    );
    c.text_centered(
        "MAX SPEED 125 MPH",
        mx(0.205),
        my(0.192),
        13.0,
        2.6,
        [238, 238, 232],
        1.0,
    );

    // Clock.
    c.round_rect(
        mx(0.50),
        my(0.195),
        mx(0.60),
        my(0.125),
        6.0,
        [8, 10, 14],
        1.0,
    );
    c.round_rect(
        mx(0.50),
        my(0.195),
        mx(0.60),
        my(0.125),
        6.0,
        [70, 72, 74],
        0.0,
    );
    c.rect(mx(0.50), my(0.195), mx(0.60), my(0.193), [70, 72, 74], 0.9);
    c.rect(mx(0.50), my(0.127), mx(0.60), my(0.125), [70, 72, 74], 0.9);
    c.text_centered("11:59", mx(0.55), my(0.147), 23.0, 4.0, [96, 176, 255], 1.0);

    // Engine lamp strips.
    draw_strip(&mut c, mx(0.05), my(-0.065), mx(0.42), my(-0.125));
    draw_strip(&mut c, mx(0.05), my(-0.130), mx(0.42), my(-0.190));
    let eng1: [(f32, [u8; 3], bool, &str); 4] = [
        (0.09, [215, 35, 28], true, "ENGINE STOP/START"),
        (0.17, [235, 170, 30], true, "ENGINE STOP"),
        (0.25, [0, 0, 0], false, "DRIVE"),
        (0.33, [0, 0, 0], false, "GAUGE"),
    ];
    for (lx, rgb, lit, label) in eng1 {
        if label == "DRIVE" || label == "GAUGE" {
            draw_knob(&mut c, mx(lx), my(-0.090), 15.0);
        } else {
            draw_lamp(&mut c, mx(lx), my(-0.090), 15.0, rgb, lit);
        }
        c.text_centered(
            label,
            mx(lx),
            my(-0.125) + 10.0,
            5.5,
            1.2,
            [228, 228, 220],
            1.0,
        );
    }
    let eng2: [(f32, [u8; 3], bool, &str); 4] = [
        (0.09, [215, 35, 28], true, "WHEELSLIP"),
        (0.17, [232, 232, 224], true, "ENGINE START"),
        (0.25, [235, 170, 30], true, "ON-SLOW"),
        (0.33, [215, 35, 28], true, "SPEED-OFF"),
    ];
    for (lx, rgb, lit, label) in eng2 {
        draw_lamp(&mut c, mx(lx), my(-0.155), 15.0, rgb, lit);
        c.text_centered(
            label,
            mx(lx),
            my(-0.190) + 10.0,
            5.5,
            1.2,
            [228, 228, 220],
            1.0,
        );
    }

    // Brake test plate.
    c.round_rect(
        mx(0.43),
        my(-0.04),
        mx(0.50),
        my(-0.17),
        3.0,
        [160, 162, 160],
        1.0,
    );
    c.rect(mx(0.43), my(-0.04), mx(0.50), my(-0.042), [96, 98, 98], 0.9);
    c.rect(mx(0.43), my(-0.168), mx(0.50), my(-0.17), [96, 98, 98], 0.9);
    c.text_centered("BRAKE", mx(0.465), my(-0.058), 7.0, 1.6, [30, 30, 30], 1.0);
    c.text_centered("TEST", mx(0.465), my(-0.070), 7.0, 1.6, [30, 30, 30], 1.0);
    c.text_centered("OFF", mx(0.445), my(-0.150), 6.0, 1.3, [30, 30, 30], 1.0);
    c.text_centered("ON", mx(0.488), my(-0.150), 6.0, 1.3, [30, 30, 30], 1.0);

    // TPWS brake demand warning plate.
    c.round_rect(
        mx(0.47),
        my(0.115),
        mx(0.60),
        my(0.045),
        3.0,
        [238, 236, 228],
        1.0,
    );
    c.round_rect(
        mx(0.47),
        my(0.115),
        mx(0.60),
        my(0.045),
        3.0,
        [190, 30, 28],
        0.0,
    );
    c.rect(mx(0.47), my(0.115), mx(0.60), my(0.112), [190, 30, 28], 1.0);
    c.rect(mx(0.47), my(0.048), mx(0.60), my(0.045), [190, 30, 28], 1.0);
    c.rect(
        mx(0.47),
        my(0.115),
        mx(0.473),
        my(0.045),
        [190, 30, 28],
        1.0,
    );
    c.rect(
        mx(0.597),
        my(0.115),
        mx(0.60),
        my(0.045),
        [190, 30, 28],
        1.0,
    );
    for (i, line) in [
        "CHECK THE TPWS",
        "BRAKE DEMAND",
        "LIGHT",
        "IF BRAKE DEMAND",
        "LIGHT IS",
        "ILLUMINATED",
    ]
    .iter()
    .enumerate()
    {
        c.text_centered(
            line,
            mx(0.535),
            my(0.100 - i as f32 * 0.0105),
            5.5,
            1.2,
            [190, 30, 28],
            1.0,
        );
    }

    // --- Right extension ----------------------------------------------------
    // Number plate.
    c.round_rect(
        mx(0.72),
        my(0.19),
        mx(0.86),
        my(0.14),
        3.0,
        [232, 232, 226],
        1.0,
    );
    c.rect(mx(0.72), my(0.19), mx(0.86), my(0.188), [50, 50, 50], 0.9);
    c.rect(mx(0.72), my(0.142), mx(0.86), my(0.14), [50, 50, 50], 0.9);
    c.rect(mx(0.72), my(0.19), mx(0.722), my(0.14), [50, 50, 50], 0.9);
    c.rect(mx(0.858), my(0.19), mx(0.86), my(0.14), [50, 50, 50], 0.9);
    c.text_centered("43159", mx(0.79), my(0.152), 27.0, 5.0, [18, 18, 18], 1.0);
    // Handset cradle.
    c.round_rect(
        mx(0.895),
        my(0.13),
        mx(0.965),
        my(-0.09),
        6.0,
        [26, 28, 30],
        1.0,
    );
    c.round_rect(
        mx(0.905),
        my(0.12),
        mx(0.955),
        my(-0.08),
        4.0,
        [44, 46, 50],
        1.0,
    );
    // Key switch and white button.
    c.circle(mx(1.06), my(0.14), 18.0, [86, 88, 88], 1.0);
    c.circle(mx(1.06), my(0.14), 14.0, [176, 178, 176], 1.0);
    c.line(
        mx(1.06),
        my(0.14),
        mx(1.06) + 6.0,
        my(0.14) - 8.0,
        3.0,
        [50, 52, 54],
        1.0,
    );
    c.circle(mx(1.06), my(0.06), 16.0, [110, 112, 112], 1.0);
    c.circle(mx(1.06), my(0.06), 12.0, [236, 236, 230], 1.0);

    // Dial recesses sit above the panel paint.
    for d in &def.dials {
        if d.panel {
            let r = d.radius * 1000.0;
            draw_recess(
                &mut c,
                mx(d.panel_pos[0]),
                my(d.panel_pos[1]),
                r * 1.32,
                r * 1.02,
            );
        }
    }

    c.to_image()
}

fn dial_face_image(dial: &HstDialDef) -> Image {
    let size = 512usize;
    let mut c = Canvas::new(size, size);
    let centre = size as f32 * 0.5;
    let amber = dial.face_style == "amber";
    let ink = if amber {
        [250, 196, 96]
    } else {
        [242, 242, 236]
    };
    let ink_dim = if amber {
        [214, 158, 70]
    } else {
        [206, 206, 200]
    };
    for y in 0..size {
        for x in 0..size {
            let dx = x as f32 + 0.5 - centre;
            let dy = y as f32 + 0.5 - centre;
            let r = (dx * dx + dy * dy).sqrt() / centre;
            if r > 0.495 {
                continue;
            }
            let glow = (1.0 - r / 0.495).clamp(0.0, 1.0);
            let lift = (glow * glow * 24.0) as u8;
            let cov = ((0.495 - r) * centre + 0.5).clamp(0.0, 1.0);
            c.blend(x as i32, y as i32, [14 + lift, 15 + lift, 18 + lift], cov);
        }
    }
    c.ring(centre, centre, centre * 0.485, 5.0, [70, 72, 74], 1.0);
    c.ring(centre, centre, centre * 0.465, 2.0, [40, 42, 44], 1.0);
    let radius = centre * 0.90;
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
        let (inner, thickness, colour) = if major {
            (radius * 0.76, 5.0, ink)
        } else {
            (radius * 0.84, 2.6, ink_dim)
        };
        let a = (centre + dir.0 * inner, centre + dir.1 * inner);
        let b = (
            centre + dir.0 * radius * 0.97,
            centre + dir.1 * radius * 0.97,
        );
        c.line(a.0, a.1, b.0, b.1, thickness, colour, 1.0);
        if major {
            let label = format!("{value:.0}");
            let major_count = if dial.major_step > 0.0 {
                (span / dial.major_step).round()
            } else {
                0.0
            };
            let lr = if major_count > 10.0 {
                radius * 0.56
            } else {
                radius * 0.60
            };
            let cap = if major_count > 10.0 {
                0.046 * size as f32
            } else if major_count > 7.0 {
                0.062 * size as f32
            } else {
                0.080 * size as f32
            };
            c.text_centered(
                &label,
                centre + dir.0 * lr,
                centre + dir.1 * lr + cap * 0.5,
                cap,
                if major_count > 10.0 { 3.0 } else { 4.0 },
                ink,
                1.0,
            );
        }
    }
    if !dial.label.is_empty() {
        let cap = 0.036 * size as f32;
        c.text_centered(
            &dial.label,
            centre,
            centre - radius * 0.66,
            cap,
            2.6,
            ink,
            1.0,
        );
    }
    if !dial.unit.is_empty() {
        let cap = if dial.unit.len() > 5 {
            0.044 * size as f32
        } else {
            0.058 * size as f32
        };
        c.text_centered(
            &dial.unit,
            centre,
            centre + radius * 0.80,
            cap,
            3.0,
            ink,
            1.0,
        );
    }
    if !dial.label_left.is_empty() {
        let cap = 0.040 * size as f32;
        let w = crate::train::hst_livery::stroke_text_width(&dial.label_left, cap);
        c.text(
            &dial.label_left,
            centre - radius * 0.30 - w * 0.5,
            centre + radius * 0.10,
            cap,
            2.5,
            ink,
            1.0,
        );
    }
    if !dial.label_right.is_empty() {
        let cap = 0.040 * size as f32;
        let w = crate::train::hst_livery::stroke_text_width(&dial.label_right, cap);
        c.text(
            &dial.label_right,
            centre + radius * 0.30 - w * 0.5,
            centre + radius * 0.10,
            cap,
            2.5,
            ink,
            1.0,
        );
    }
    c.circle(centre, centre, centre * 0.055, [6, 7, 8], 1.0);
    c.to_image()
}

#[allow(clippy::too_many_arguments)]
fn label_image(
    text: &str,
    text_color: [f32; 3],
    bg_color: [f32; 3],
    bg_alpha: f32,
    font_scale: f32,
    width_m: f32,
    height_m: f32,
) -> Image {
    let w = 512usize;
    let h = ((512.0 * height_m / width_m.max(1e-3)).round() as usize).clamp(24, 512);
    let mut c = Canvas::new(w, h);
    let bg = [
        (bg_color[0].clamp(0.0, 1.0) * 255.0) as u8,
        (bg_color[1].clamp(0.0, 1.0) * 255.0) as u8,
        (bg_color[2].clamp(0.0, 1.0) * 255.0) as u8,
    ];
    if bg_alpha > 0.0 {
        c.rect(0.0, 0.0, w as f32, h as f32, bg, bg_alpha);
    }
    let tc = [
        (text_color[0].clamp(0.0, 1.0) * 255.0) as u8,
        (text_color[1].clamp(0.0, 1.0) * 255.0) as u8,
        (text_color[2].clamp(0.0, 1.0) * 255.0) as u8,
    ];
    let mut cap = h as f32 * font_scale.clamp(0.2, 0.95);
    let tw = crate::train::hst_livery::stroke_text_width(text, cap);
    if tw > w as f32 * 0.92 {
        cap *= w as f32 * 0.92 / tw;
    }
    let thickness = (cap * 0.11).max(1.5);
    let baseline = h as f32 * 0.5 + cap * 0.5;
    c.text_centered(text, w as f32 * 0.5, baseline, cap, thickness, tc, 1.0);
    c.to_image()
}

fn radio_image() -> Image {
    let mut c = Canvas::new(512, 384);
    c.round_rect(0.0, 0.0, 512.0, 384.0, 14.0, [36, 38, 42], 1.0);
    c.round_rect(4.0, 4.0, 508.0, 380.0, 12.0, [58, 60, 64], 0.0);
    c.rect(8.0, 8.0, 504.0, 11.0, [86, 88, 92], 0.8);
    // Emergency call button.
    c.circle(68.0, 66.0, 40.0, [120, 16, 14], 1.0);
    c.circle(68.0, 66.0, 35.0, [206, 32, 26], 1.0);
    c.text_centered("SOS", 68.0, 76.0, 22.0, 4.0, [255, 255, 255], 1.0);
    c.text_centered("EMERGENCY", 68.0, 126.0, 9.0, 1.8, [238, 238, 232], 1.0);
    // Signal button.
    c.circle(160.0, 62.0, 28.0, [150, 118, 16], 1.0);
    c.circle(160.0, 62.0, 24.0, [236, 196, 34], 1.0);
    c.text_centered("SIG", 160.0, 70.0, 15.0, 3.0, [24, 24, 24], 1.0);
    // LCD screen.
    c.round_rect(206.0, 26.0, 486.0, 150.0, 6.0, [12, 30, 74], 1.0);
    c.round_rect(210.0, 30.0, 482.0, 146.0, 4.0, [18, 48, 112], 1.0);
    c.text("Network Rail", 224.0, 74.0, 22.0, 3.5, [150, 200, 255], 1.0);
    c.text(
        "GSM-R  READY",
        224.0,
        106.0,
        16.0,
        2.6,
        [190, 220, 255],
        1.0,
    );
    c.text(
        "Cell 4041  -72 dBm",
        224.0,
        132.0,
        12.0,
        2.0,
        [140, 180, 240],
        1.0,
    );
    // Keypad.
    let keys = [
        ["1", "2", "3", "A"],
        ["4", "5", "6", "B"],
        ["7", "8", "9", "C"],
        ["*", "0", "#", "D"],
    ];
    for (row, line) in keys.iter().enumerate() {
        for (col, key) in line.iter().enumerate() {
            let x = 212.0 + col as f32 * 68.0;
            let y = 168.0 + row as f32 * 48.0;
            c.round_rect(x, y, x + 58.0, y + 38.0, 5.0, [176, 178, 174], 1.0);
            c.round_rect(
                x + 2.0,
                y + 2.0,
                x + 56.0,
                y + 36.0,
                4.0,
                [208, 210, 204],
                1.0,
            );
            c.text_centered(key, x + 29.0, y + 28.0, 18.0, 3.0, [26, 26, 26], 1.0);
        }
    }
    // Left side labels and speaker.
    c.text("GSM-R", 30.0, 190.0, 24.0, 4.0, [232, 232, 226], 1.0);
    c.text("CAB RADIO", 30.0, 218.0, 12.0, 2.2, [190, 192, 188], 1.0);
    c.circle(68.0, 292.0, 32.0, [22, 24, 26], 1.0);
    c.ring(68.0, 292.0, 32.0, 3.0, [92, 94, 96], 1.0);
    for gy in -2..=2 {
        for gx in -2..=2 {
            if gx * gx + gy * gy <= 5 {
                c.circle(
                    68.0 + gx as f32 * 10.0,
                    292.0 + gy as f32 * 10.0,
                    2.6,
                    [110, 112, 114],
                    0.9,
                );
            }
        }
    }
    c.to_image()
}

fn cctv_image() -> Image {
    let mut c = Canvas::new(256, 320);
    c.round_rect(0.0, 0.0, 256.0, 320.0, 10.0, [236, 236, 230], 1.0);
    c.round_rect(3.0, 3.0, 253.0, 317.0, 8.0, [150, 152, 150], 0.0);
    c.rect(6.0, 6.0, 250.0, 9.0, [150, 152, 150], 0.9);
    c.rect(6.0, 311.0, 250.0, 314.0, [150, 152, 150], 0.9);
    c.rect(6.0, 6.0, 9.0, 314.0, [150, 152, 150], 0.9);
    c.rect(247.0, 6.0, 250.0, 314.0, [150, 152, 150], 0.9);
    c.text_centered("CCTV", 128.0, 48.0, 26.0, 4.0, [40, 40, 40], 1.0);
    c.text_centered("SURVEY", 128.0, 76.0, 17.0, 2.8, [40, 40, 40], 1.0);
    c.text_centered("MODE", 128.0, 98.0, 17.0, 2.8, [40, 40, 40], 1.0);
    c.ring(128.0, 136.0, 22.0, 3.0, [120, 122, 120], 1.0);
    c.text_centered("CCTV", 128.0, 200.0, 26.0, 4.0, [40, 40, 40], 1.0);
    c.text_centered("EVENT", 128.0, 228.0, 17.0, 2.8, [40, 40, 40], 1.0);
    c.ring(128.0, 268.0, 22.0, 3.0, [120, 122, 120], 1.0);
    c.to_image()
}

fn plate_image(name: &str) -> Image {
    match name {
        "radio" => radio_image(),
        "cctv" => cctv_image(),
        _ => {
            let mut c = Canvas::new(64, 64);
            c.rect(0.0, 0.0, 64.0, 64.0, [40, 42, 44], 1.0);
            c.to_image()
        }
    }
}

// --- Mesh builders -----------------------------------------------------------

fn textured_mat(
    image: Handle<Image>,
    emissive: f32,
    materials: &mut Assets<StandardMaterial>,
) -> Handle<StandardMaterial> {
    materials.add(StandardMaterial {
        base_color: Color::WHITE,
        base_color_texture: Some(image.clone()),
        emissive: LinearRgba::rgb(emissive, emissive, emissive),
        emissive_texture: Some(image),
        alpha_mode: AlphaMode::Blend,
        perceptual_roughness: 0.60,
        metallic: 0.0,
        cull_mode: None,
        ..default()
    })
}

/// Quad in the XY plane facing -Z (toward the driver), +X to the driver's
/// right, +Y up, texture u from left to right and v from top to bottom.
fn quad_mesh(w: f32, h: f32) -> Mesh {
    let hw = w * 0.5;
    let hh = h * 0.5;
    let positions = vec![
        [-hw, -hh, 0.0],
        [hw, -hh, 0.0],
        [hw, hh, 0.0],
        [-hw, hh, 0.0],
    ];
    let uvs = vec![[0.0, 1.0], [1.0, 1.0], [1.0, 0.0], [0.0, 0.0]];
    let normals = vec![[0.0, 0.0, -1.0]; 4];
    let indices = vec![0, 2, 1, 0, 3, 2];
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_attribute(Mesh::ATTRIBUTE_UV_0, uvs);
    mesh.insert_attribute(Mesh::ATTRIBUTE_NORMAL, normals);
    mesh.insert_indices(Indices::U32(indices));
    mesh
}

/// Flat tapered needle in the XY plane, hub at the origin, tip at +Y.
fn needle_mesh(length: f32, width: f32, thickness: f32) -> Mesh {
    let hw = width * 0.5;
    let tail = -length * 0.16;
    let pts = [
        (-hw * 0.45, tail),
        (hw * 0.45, tail),
        (hw, 0.0),
        (hw * 0.16, length),
        (-hw * 0.16, length),
        (-hw, 0.0),
    ];
    extrude_polygon_mesh(&pts, thickness)
}

fn extrude_polygon_mesh(pts: &[(f32, f32)], thickness: f32) -> Mesh {
    let n = pts.len();
    let zf = thickness * 0.5;
    let zb = -thickness * 0.5;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut normals: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    // Front face (+Z) and back face (-Z).
    for &(x, y) in pts {
        positions.push([x, y, zf]);
        normals.push([0.0, 0.0, 1.0]);
    }
    for &(x, y) in pts {
        positions.push([x, y, zb]);
        normals.push([0.0, 0.0, -1.0]);
    }
    for i in 1..n - 1 {
        indices.extend_from_slice(&[0, i as u32, (i + 1) as u32]);
        indices.extend_from_slice(&[n as u32, (n + i + 1) as u32, (n + i) as u32]);
    }
    // Side walls.
    for i in 0..n {
        let j = (i + 1) % n;
        let (x0, y0) = pts[i];
        let (x1, y1) = pts[j];
        let dx = x1 - x0;
        let dy = y1 - y0;
        let len = (dx * dx + dy * dy).sqrt().max(1e-6);
        let nx = dy / len;
        let ny = -dx / len;
        let base = positions.len() as u32;
        positions.push([x0, y0, zf]);
        normals.push([nx, ny, 0.0]);
        positions.push([x1, y1, zf]);
        normals.push([nx, ny, 0.0]);
        positions.push([x1, y1, zb]);
        normals.push([nx, ny, 0.0]);
        positions.push([x0, y0, zb]);
        normals.push([nx, ny, 0.0]);
        indices.extend_from_slice(&[base, base + 1, base + 2, base, base + 2, base + 3]);
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_attribute(Mesh::ATTRIBUTE_NORMAL, normals);
    mesh.insert_indices(Indices::U32(indices));
    mesh
}

/// Torus arc around +Y in the XY plane, centred on the origin.
fn torus_arc_mesh(radius: f32, tube: f32, arc_deg: f32, segments: usize) -> Mesh {
    let arc = arc_deg.to_radians();
    let tube_segs = 10usize;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for i in 0..=segments {
        let theta = -arc * 0.5 + arc * i as f32 / segments as f32;
        let (st, ct) = theta.sin_cos();
        for j in 0..=tube_segs {
            let phi = std::f32::consts::TAU * j as f32 / tube_segs as f32;
            let (sp, cp) = phi.sin_cos();
            let rr = radius + tube * cp;
            positions.push([rr * st, rr * ct, tube * sp]);
        }
    }
    let row = tube_segs + 1;
    for i in 0..segments {
        for j in 0..tube_segs {
            let a = (i * row + j) as u32;
            let b = (i * row + j + 1) as u32;
            let c = ((i + 1) * row + j) as u32;
            let d = ((i + 1) * row + j + 1) as u32;
            indices.extend_from_slice(&[a, c, b, b, c, d]);
        }
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn rounded_polygon(verts: &[(f32, f32)], r: f32, segs: usize) -> Vec<(f32, f32)> {
    let n = verts.len();
    let mut out = Vec::new();
    for i in 0..n {
        let v = verts[i];
        let p = verts[(i + n - 1) % n];
        let q = verts[(i + 1) % n];
        let ul = ((p.0 - v.0).powi(2) + (p.1 - v.1).powi(2)).sqrt().max(1e-6);
        let wl = ((q.0 - v.0).powi(2) + (q.1 - v.1).powi(2)).sqrt().max(1e-6);
        let u = ((p.0 - v.0) / ul, (p.1 - v.1) / ul);
        let w = ((q.0 - v.0) / wl, (q.1 - v.1) / wl);
        let dot = (u.0 * w.0 + u.1 * w.1).clamp(-1.0, 1.0);
        let theta = dot.acos();
        let half = (theta * 0.5).max(1e-3);
        let d = r / half.tan();
        let t1 = (v.0 + u.0 * d, v.1 + u.1 * d);
        let t2 = (v.0 + w.0 * d, v.1 + w.1 * d);
        let bl = ((u.0 + w.0).powi(2) + (u.1 + w.1).powi(2)).sqrt().max(1e-6);
        let bis = ((u.0 + w.0) / bl, (u.1 + w.1) / bl);
        let cdist = r / half.sin();
        let c = (v.0 + bis.0 * cdist, v.1 + bis.1 * cdist);
        let a1 = (t1.1 - c.1).atan2(t1.0 - c.0);
        let a2 = (t2.1 - c.1).atan2(t2.0 - c.0);
        let mut da = a2 - a1;
        while da > std::f32::consts::PI {
            da -= std::f32::consts::TAU;
        }
        while da < -std::f32::consts::PI {
            da += std::f32::consts::TAU;
        }
        for k in 0..=segs {
            let a = a1 + da * k as f32 / segs as f32;
            out.push((c.0 + r * a.cos(), c.1 + r * a.sin()));
        }
    }
    out
}

fn windscreen_boundary() -> Vec<(f32, f32)> {
    rounded_polygon(
        &[(-0.97, 2.79), (0.97, 2.79), (0.87, 3.60), (-0.87, 3.60)],
        0.14,
        6,
    )
}

fn windscreen_frame_boundary() -> Vec<(f32, f32)> {
    rounded_polygon(
        &[(-1.01, 2.76), (1.01, 2.76), (0.91, 3.63), (-0.91, 3.63)],
        0.16,
        6,
    )
}

fn windscreen_mesh() -> Mesh {
    let boundary = windscreen_boundary();
    let n = boundary.len();
    let cy = 3.195f32;
    let offset = -0.035f32;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for &(x, y) in &boundary {
        let z = crate::train::hst_livery::nose_surface_z(x, y).unwrap_or(7.3) + offset;
        positions.push([x, y, z]);
    }
    for &(x, y) in &boundary {
        let ix = x * 0.55;
        let iy = cy + (y - cy) * 0.55;
        let z = crate::train::hst_livery::nose_surface_z(ix, iy).unwrap_or(7.3) + offset;
        positions.push([ix, iy, z]);
    }
    let cz = crate::train::hst_livery::nose_surface_z(0.0, cy).unwrap_or(7.3) + offset;
    let centre = positions.len() as u32;
    positions.push([0.0, cy, cz]);
    for i in 0..n {
        let j = (i + 1) % n;
        let b0 = i as u32;
        let b1 = j as u32;
        let i0 = (n + i) as u32;
        let i1 = (n + j) as u32;
        indices.extend_from_slice(&[b0, b1, i1, b0, i1, i0]);
        indices.extend_from_slice(&[i0, i1, centre]);
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn windscreen_frame_mesh() -> Mesh {
    let outer = windscreen_frame_boundary();
    let inner = windscreen_boundary();
    let n = outer.len().min(inner.len());
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for i in 0..n {
        let (ox, oy) = outer[i];
        let (ix, iy) = inner[i];
        let oz = crate::train::hst_livery::nose_surface_z(ox, oy).unwrap_or(7.3) - 0.018;
        let iz = crate::train::hst_livery::nose_surface_z(ix, iy).unwrap_or(7.3) - 0.032;
        positions.push([ox, oy, oz]);
        positions.push([ix, iy, iz]);
    }
    for i in 0..n {
        let j = (i + 1) % n;
        let o0 = (i * 2) as u32;
        let i0 = (i * 2 + 1) as u32;
        let o1 = (j * 2) as u32;
        let i1 = (j * 2 + 1) as u32;
        indices.extend_from_slice(&[o0, o1, i1, o0, i1, i0]);
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn a_pillar_mesh(side: f32) -> Mesh {
    let c00 = Vec3::new(side * 1.17, 2.73, 6.45);
    let c10 = Vec3::new(side * 1.04, 2.73, 7.83);
    let c11 = Vec3::new(side * 0.94, 3.66, 6.68);
    let c01 = Vec3::new(side * 1.17, 3.45, 6.18);
    let nu = 8usize;
    let nv = 8usize;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for iv in 0..=nv {
        let v = iv as f32 / nv as f32;
        for iu in 0..=nu {
            let u = iu as f32 / nu as f32;
            let a = c00.lerp(c10, u);
            let b = c01.lerp(c11, u);
            let p = a.lerp(b, v);
            positions.push([p.x, p.y, p.z]);
        }
    }
    let row = nu + 1;
    for iv in 0..nv {
        for iu in 0..nu {
            let a = (iv * row + iu) as u32;
            let b = (iv * row + iu + 1) as u32;
            let c = ((iv + 1) * row + iu) as u32;
            let d = ((iv + 1) * row + iu + 1) as u32;
            indices.extend_from_slice(&[a, c, b, b, c, d]);
        }
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn header_mesh() -> Mesh {
    let n = 10usize;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for i in 0..=n {
        let t = i as f32 / n as f32;
        let x = -0.94 + 1.88 * t;
        let fz = crate::train::hst_livery::nose_surface_z(x, 3.66).unwrap_or(6.8) - 0.020;
        positions.push([x, 3.66, fz]);
        positions.push([x * 1.06, 3.52, 6.20]);
    }
    for i in 0..n {
        let a = (i * 2) as u32;
        let b = (i * 2 + 1) as u32;
        let c = ((i + 1) * 2) as u32;
        let d = ((i + 1) * 2 + 1) as u32;
        indices.extend_from_slice(&[a, c, b, b, c, d]);
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn dash_top_mesh() -> Mesh {
    let nu = 10usize;
    let nv = 4usize;
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for iv in 0..=nv {
        let v = iv as f32 / nv as f32;
        for iu in 0..=nu {
            let u = iu as f32 / nu as f32;
            let x = -1.15 + 2.30 * u;
            let xf = x * 0.89;
            let px = x + (xf - x) * v;
            let y = 2.82 + (2.73 - 2.82) * v + 0.018 * (std::f32::consts::PI * v).sin();
            let z = 6.55 + (7.86 - 6.55) * v;
            positions.push([px, y, z]);
        }
    }
    let row = nu + 1;
    for iv in 0..nv {
        for iu in 0..nu {
            let a = (iv * row + iu) as u32;
            let b = (iv * row + iu + 1) as u32;
            let c = ((iv + 1) * row + iu) as u32;
            let d = ((iv + 1) * row + iu + 1) as u32;
            indices.extend_from_slice(&[a, c, b, b, c, d]);
        }
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn side_window_mesh(length: f32, height: f32, slant: f32) -> Mesh {
    let hl = length * 0.5;
    let hh = height * 0.5;
    let positions = vec![
        [0.0, -hh, -hl],
        [0.0, -hh, hl],
        [0.0, hh, hl - slant],
        [0.0, hh, -hl],
    ];
    let indices = vec![0, 1, 2, 0, 2, 3];
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}

fn spawn_seat(
    cab: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    seat: &Handle<StandardMaterial>,
    frame: &Handle<StandardMaterial>,
    pos: Vec3,
) {
    let mut spawn_box =
        |size: [f32; 3], offset: Vec3, rot: Quat, mat: &Handle<StandardMaterial>| {
            cab.spawn((
                Mesh3d(meshes.add(Cuboid::new(size[0], size[1], size[2]))),
                MeshMaterial3d(mat.clone()),
                Transform::from_translation(pos + offset).with_rotation(rot),
            ));
        };
    spawn_box(
        [0.34, 0.34, 0.30],
        Vec3::new(0.0, 0.17, 0.02),
        Quat::IDENTITY,
        frame,
    );
    spawn_box(
        [0.50, 0.12, 0.48],
        Vec3::new(0.0, 0.40, 0.0),
        Quat::IDENTITY,
        seat,
    );
    spawn_box(
        [0.50, 0.72, 0.12],
        Vec3::new(0.0, 0.80, -0.24),
        Quat::from_rotation_x(-0.14),
        seat,
    );
    spawn_box(
        [0.30, 0.20, 0.10],
        Vec3::new(0.0, 1.22, -0.31),
        Quat::from_rotation_x(-0.14),
        seat,
    );
    for sx in [-0.24_f32, 0.24] {
        spawn_box(
            [0.06, 0.10, 0.44],
            Vec3::new(sx, 0.45, 0.0),
            Quat::IDENTITY,
            seat,
        );
        spawn_box(
            [0.05, 0.05, 0.34],
            Vec3::new(sx * 1.12, 0.62, 0.02),
            Quat::IDENTITY,
            frame,
        );
    }
}

// --- Spawn ------------------------------------------------------------------

/// Build the 3D cab for a built-in cab id. The HST keeps its dedicated
/// builder (it has bespoke windscreen and panel meshes); the other built-in
/// trains use the shared generic builder and their own `cab.ron` asset.
#[allow(clippy::too_many_arguments)]
pub fn spawn_builtin_cab(
    id: &str,
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    root_ui: Entity,
    state: &TrainState,
) -> Result<SpawnedHstCab, String> {
    if id == ASSET_ID {
        return spawn_hst_cab(commands, meshes, materials, images, root_ui, state);
    }
    let def = builtin_cab_definition(id)?;
    spawn_generic_cab(&def, commands, meshes, materials, images, root_ui, state)
}

/// Shared builder for built-in cabs that use only the generic part meshes
/// (box, cylinder, sphere, cone, torus, beam, plate, label, side_window,
/// seat). All coordinates are world metres from the leading vehicle centre
/// with +X right, +Y above rail and +Z forward.
#[allow(clippy::too_many_arguments)]
fn spawn_generic_cab(
    def: &HstCabDef,
    commands: &mut Commands,
    meshes: &mut Assets<Mesh>,
    materials: &mut Assets<StandardMaterial>,
    images: &mut Assets<Image>,
    root_ui: Entity,
    state: &TrainState,
) -> Result<SpawnedHstCab, String> {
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
    let mut dial_faces: Vec<(HstDialDef, Handle<StandardMaterial>)> = Vec::new();
    for dial in &def.dials {
        let image = images.add(dial_face_image(dial));
        let face_mat = materials.add(StandardMaterial {
            base_color: Color::WHITE,
            base_color_texture: Some(image.clone()),
            emissive: LinearRgba::rgb(0.55, 0.55, 0.55),
            emissive_texture: Some(image),
            alpha_mode: AlphaMode::Blend,
            perceptual_roughness: 0.52,
            metallic: 0.0,
            cull_mode: None,
            ..default()
        });
        dial_faces.push((dial.clone(), face_mat));
    }
    let rim_mat = mat_for("gauge_rim", materials);
    let needle_mat = mat_for("needle_white", materials);
    let needle2_mat = mat_for("needle_amber", materials);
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
            let xf = Transform::from_translation(Vec3::from_array(part.pos))
                * Transform::from_rotation(rotation_deg(part.rotation_deg));
            match part.mesh.as_str() {
                "cylinder" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cylinder::new(part.radius, part.height))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "sphere" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Sphere::new(part.radius).mesh().uv(16, 10))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "cone" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cone::new(part.radius, part.height))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "torus" => {
                    cab.spawn((
                        Mesh3d(meshes.add(torus_arc_mesh(
                            part.radius,
                            part.radius2,
                            part.arc_deg,
                            28,
                        ))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "beam" => {
                    let a = Vec3::from_array(part.pos);
                    let b = Vec3::from_array(part.to);
                    let d = b - a;
                    let len = d.length().max(1e-4);
                    let rot = Quat::from_rotation_arc(Vec3::Y, d / len);
                    cab.spawn((
                        Mesh3d(meshes.add(Cylinder::new(part.radius, len))),
                        MeshMaterial3d(material.clone()),
                        Transform::from_translation((a + b) * 0.5).with_rotation(rot),
                    ));
                }
                "plate" => {
                    let img = images.add(plate_image(&part.texture));
                    let mat = textured_mat(img, 0.30, materials);
                    cab.spawn((
                        Mesh3d(meshes.add(quad_mesh(part.size[0], part.size[1]))),
                        MeshMaterial3d(mat),
                        xf,
                    ));
                }
                "label" => {
                    let img = images.add(label_image(
                        &part.text,
                        part.text_color,
                        part.bg_color,
                        part.bg_alpha,
                        part.font_scale,
                        part.size[0],
                        part.size[1],
                    ));
                    let mat = textured_mat(img, 0.34, materials);
                    cab.spawn((
                        Mesh3d(meshes.add(quad_mesh(part.size[0], part.size[1]))),
                        MeshMaterial3d(mat),
                        xf,
                    ));
                }
                "side_window" => {
                    cab.spawn((
                        Mesh3d(meshes.add(side_window_mesh(
                            part.size[0],
                            part.size[1],
                            part.size[2],
                        ))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "seat" => {
                    let seat_mat = mat_for("seat", materials);
                    let frame_mat = mat_for("seat_frame", materials);
                    spawn_seat(
                        cab,
                        meshes,
                        &seat_mat,
                        &frame_mat,
                        Vec3::from_array(part.pos),
                    );
                }
                _ => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cuboid::new(part.size[0], part.size[1], part.size[2]))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
            }
        }

        // Dials: bezel, face, needle and hub at the asset position.
        for (dial, face_mat) in &dial_faces {
            let centre = Vec3::from_array(dial.pos);
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(dial.radius * 1.10, 0.020))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_translation(centre + Vec3::new(0.0, 0.0, 0.012))
                    .with_rotation(Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
            ));
            cab.spawn((
                Mesh3d(meshes.add(quad_mesh(dial.radius * 2.0, dial.radius * 2.0))),
                MeshMaterial3d(face_mat.clone()),
                Transform::from_translation(centre + Vec3::new(0.0, 0.0, -0.004)),
            ));
            let mut needles: Vec<(DialValue, f32, Handle<StandardMaterial>, f32)> =
                vec![(dial.value, 1.0, needle_mat.clone(), 0.0)];
            if let Some(v2) = dial.value2 {
                needles.push((v2, 0.86, needle2_mat.clone(), 0.004));
            }
            for (idx, (value, len_scale, mat, z_off)) in needles.into_iter().enumerate() {
                let angle0 = dial.angle_degrees(0.0).to_radians();
                let pivot_pos = centre + Vec3::new(0.0, 0.0, -0.012 - z_off);
                cab.spawn((
                    HstNeedle {
                        value,
                        min: dial.min,
                        max: dial.max,
                        from_deg: dial.from_deg,
                        to_deg: dial.to_deg,
                        base_rotation: Quat::IDENTITY,
                    },
                    Transform::from_translation(pivot_pos)
                        .with_rotation(Quat::from_rotation_z(-angle0)),
                ))
                .with_children(|pivot| {
                    pivot.spawn((
                        Mesh3d(meshes.add(needle_mesh(
                            dial.radius * 0.90 * len_scale,
                            dial.radius * 0.075,
                            0.004,
                        ))),
                        MeshMaterial3d(mat.clone()),
                        Transform::default(),
                    ));
                    pivot.spawn((
                        Mesh3d(meshes.add(Cylinder::new(
                            dial.radius * if idx == 0 { 0.12 } else { 0.09 },
                            0.008,
                        ))),
                        MeshMaterial3d(if idx == 0 {
                            rim_mat.clone()
                        } else {
                            mat.clone()
                        }),
                        Transform::from_rotation(Quat::from_rotation_x(
                            std::f32::consts::FRAC_PI_2,
                        )),
                    ));
                });
            }
        }

        // Levers: fixed base, moving handle and knob.
        for lever in &def.levers {
            let handle_mat = mat_for(&lever.material, materials);
            let knob_mat = mat_for(&lever.knob_material, materials);
            let pivot = Vec3::from_array(lever.pivot);
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(lever.base_radius, lever.base_height))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_translation(pivot - Vec3::new(0.0, 0.02, 0.0)),
            ));
            let axis_z = lever.axis == "z";
            let sweep = lever.sweep_deg.to_radians();
            let init = if axis_z {
                Quat::from_rotation_z(sweep * 0.5)
            } else {
                Quat::from_rotation_x(-sweep * 0.5)
            };
            cab.spawn((
                HstLever {
                    key: lever.key.clone(),
                    sweep_deg: lever.sweep_deg,
                    axis_z,
                    base_rotation: Quat::IDENTITY,
                },
                Transform::from_translation(pivot).with_rotation(init),
            ))
            .with_children(|p| {
                p.spawn((
                    Mesh3d(meshes.add(Cuboid::new(
                        lever.handle_size[0],
                        lever.handle_size[1],
                        lever.handle_size[2],
                    ))),
                    MeshMaterial3d(handle_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] * 0.5, 0.0),
                ));
                p.spawn((
                    Mesh3d(meshes.add(Sphere::new(lever.knob_radius).mesh().uv(16, 10))),
                    MeshMaterial3d(knob_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] + lever.knob_radius * 0.35, 0.0),
                ));
            });
        }

        // Signal and AWS lamps.
        for lamp in &def.lamps {
            cab.spawn((
                HstLamp { kind: lamp.kind },
                Mesh3d(meshes.add(Sphere::new(lamp.radius).mesh().uv(14, 10))),
                MeshMaterial3d(off.clone()),
                Transform::from_translation(Vec3::from_array(lamp.pos)),
            ));
        }
    });

    // Screen readouts on the cab UI root.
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
        eye_local: Vec3::new(
            def.eye_point[0],
            def.eye_point[1] - crate::physics::REFERENCE_HEIGHT_M,
            def.eye_point[2],
        ),
        base_pitch: -start[0].to_radians(),
        base_yaw: start[1].to_radians(),
        pitch_limit: def.rotation_limit[0].to_radians().abs().max(0.30),
        yaw_limit: def.rotation_limit[1].to_radians().abs().max(0.30),
        title: def.title.clone(),
    })
}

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
    let mut dial_faces: Vec<(HstDialDef, Handle<StandardMaterial>)> = Vec::new();
    for dial in &def.dials {
        let image = images.add(dial_face_image(dial));
        let face_mat = materials.add(StandardMaterial {
            base_color: Color::WHITE,
            base_color_texture: Some(image.clone()),
            emissive: LinearRgba::rgb(0.55, 0.55, 0.55),
            emissive_texture: Some(image),
            alpha_mode: AlphaMode::Blend,
            perceptual_roughness: 0.52,
            metallic: 0.0,
            cull_mode: None,
            ..default()
        });
        dial_faces.push((dial.clone(), face_mat));
    }
    let rim_mat = mat_for("gauge_rim", materials);
    let needle_mat = mat_for("needle_white", materials);
    let needle2_mat = mat_for("needle_amber", materials);

    let panel_mat = if def.parts.iter().any(|p| p.mesh == "panel") {
        let img = images.add(panel_image(&def));
        Some(materials.add(StandardMaterial {
            base_color: Color::WHITE,
            base_color_texture: Some(img.clone()),
            emissive: LinearRgba::rgb(0.34, 0.34, 0.34),
            emissive_texture: Some(img),
            perceptual_roughness: 0.62,
            metallic: 0.05,
            cull_mode: None,
            ..default()
        }))
    } else {
        None
    };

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
                HstCabLight {
                    base_intensity: light.intensity,
                    base_color: [light.color[0], light.color[1], light.color[2]],
                    day_fill: 0.22,
                },
                Transform::from_xyz(light.pos[0], light.pos[1], light.pos[2]),
            ));
        }
        for (part, material) in &part_materials {
            let base = if part.panel {
                Transform::from_translation(panel_point(
                    part.panel_pos[0],
                    part.panel_pos[1],
                    part.panel_offset,
                ))
                .with_rotation(panel_quat())
            } else {
                Transform::from_translation(Vec3::from_array(part.pos))
            };
            let xf = base * Transform::from_rotation(rotation_deg(part.rotation_deg));
            match part.mesh.as_str() {
                "box" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cuboid::new(part.size[0], part.size[1], part.size[2]))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "cylinder" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cylinder::new(part.radius, part.height))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "sphere" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Sphere::new(part.radius).mesh().uv(16, 10))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "cone" => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cone::new(part.radius, part.height))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "torus" => {
                    cab.spawn((
                        Mesh3d(meshes.add(torus_arc_mesh(
                            part.radius,
                            part.radius2,
                            part.arc_deg,
                            28,
                        ))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "beam" => {
                    let a = Vec3::from_array(part.pos);
                    let b = Vec3::from_array(part.to);
                    let d = b - a;
                    let len = d.length().max(1e-4);
                    let rot = Quat::from_rotation_arc(Vec3::Y, d / len);
                    cab.spawn((
                        Mesh3d(meshes.add(Cylinder::new(part.radius, len))),
                        MeshMaterial3d(material.clone()),
                        Transform::from_translation((a + b) * 0.5).with_rotation(rot),
                    ));
                }
                "panel" => {
                    let mat = panel_mat
                        .clone()
                        .unwrap_or_else(|| mat_for("panel_grey", materials));
                    cab.spawn((
                        Mesh3d(meshes.add(quad_mesh(part.size[0], part.size[1]))),
                        MeshMaterial3d(mat),
                        xf,
                    ));
                }
                "plate" => {
                    let img = images.add(plate_image(&part.texture));
                    let mat = textured_mat(img, 0.30, materials);
                    cab.spawn((
                        Mesh3d(meshes.add(quad_mesh(part.size[0], part.size[1]))),
                        MeshMaterial3d(mat),
                        xf,
                    ));
                }
                "label" => {
                    let img = images.add(label_image(
                        &part.text,
                        part.text_color,
                        part.bg_color,
                        part.bg_alpha,
                        part.font_scale,
                        part.size[0],
                        part.size[1],
                    ));
                    let mat = textured_mat(img, 0.34, materials);
                    cab.spawn((
                        Mesh3d(meshes.add(quad_mesh(part.size[0], part.size[1]))),
                        MeshMaterial3d(mat),
                        xf,
                    ));
                }
                "side_window" => {
                    cab.spawn((
                        Mesh3d(meshes.add(side_window_mesh(
                            part.size[0],
                            part.size[1],
                            part.size[2],
                        ))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "windscreen" => {
                    cab.spawn((
                        Mesh3d(meshes.add(windscreen_mesh())),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "windscreen_frame" => {
                    cab.spawn((
                        Mesh3d(meshes.add(windscreen_frame_mesh())),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "a_pillar" => {
                    cab.spawn((
                        Mesh3d(meshes.add(a_pillar_mesh(part.pos[0]))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "header" => {
                    cab.spawn((
                        Mesh3d(meshes.add(header_mesh())),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "dash_top" => {
                    cab.spawn((
                        Mesh3d(meshes.add(dash_top_mesh())),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
                "seat" => {
                    let seat_mat = mat_for("seat", materials);
                    let frame_mat = mat_for("seat_frame", materials);
                    spawn_seat(
                        cab,
                        meshes,
                        &seat_mat,
                        &frame_mat,
                        Vec3::from_array(part.pos),
                    );
                }
                _ => {
                    cab.spawn((
                        Mesh3d(meshes.add(Cuboid::new(part.size[0], part.size[1], part.size[2]))),
                        MeshMaterial3d(material.clone()),
                        xf,
                    ));
                }
            }
        }

        // Dials: bezel, face quad, needle pivots and hubs.
        for (dial, face_mat) in &dial_faces {
            let centre = dial.centre();
            let base_rot = if dial.panel {
                panel_quat()
            } else {
                Quat::IDENTITY
            };
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(dial.radius * 1.10, 0.020))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_translation(centre + base_rot * Vec3::new(0.0, 0.0, 0.012))
                    .with_rotation(base_rot * Quat::from_rotation_x(std::f32::consts::FRAC_PI_2)),
            ));
            cab.spawn((
                Mesh3d(meshes.add(quad_mesh(dial.radius * 2.0, dial.radius * 2.0))),
                MeshMaterial3d(face_mat.clone()),
                Transform::from_translation(centre + base_rot * Vec3::new(0.0, 0.0, -0.004))
                    .with_rotation(base_rot),
            ));
            let mut needles: Vec<(DialValue, f32, Handle<StandardMaterial>, f32)> =
                vec![(dial.value, 1.0, needle_mat.clone(), 0.0)];
            if let Some(v2) = dial.value2 {
                needles.push((v2, 0.86, needle2_mat.clone(), 0.004));
            }
            for (idx, (value, len_scale, mat, z_off)) in needles.into_iter().enumerate() {
                let angle0 = dial.angle_degrees(0.0).to_radians();
                let pivot_pos = centre + base_rot * Vec3::new(0.0, 0.0, -0.012 - z_off);
                cab.spawn((
                    HstNeedle {
                        value,
                        min: dial.min,
                        max: dial.max,
                        from_deg: dial.from_deg,
                        to_deg: dial.to_deg,
                        base_rotation: base_rot,
                    },
                    Transform::from_translation(pivot_pos)
                        .with_rotation(base_rot * Quat::from_rotation_z(-angle0)),
                ))
                .with_children(|pivot| {
                    pivot.spawn((
                        Mesh3d(meshes.add(needle_mesh(
                            dial.radius * 0.90 * len_scale,
                            dial.radius * 0.075,
                            0.004,
                        ))),
                        MeshMaterial3d(mat.clone()),
                        Transform::default(),
                    ));
                    pivot.spawn((
                        Mesh3d(meshes.add(Cylinder::new(
                            dial.radius * if idx == 0 { 0.12 } else { 0.09 },
                            0.008,
                        ))),
                        MeshMaterial3d(if idx == 0 {
                            rim_mat.clone()
                        } else {
                            mat.clone()
                        }),
                        Transform::from_rotation(Quat::from_rotation_x(
                            std::f32::consts::FRAC_PI_2,
                        )),
                    ));
                });
            }
        }

        // Levers: fixed base, moving handle and knob.
        for lever in &def.levers {
            let handle_mat = mat_for(&lever.material, materials);
            let knob_mat = mat_for(&lever.knob_material, materials);
            let pivot = lever.pivot_point();
            let base_rot = if lever.panel {
                panel_quat()
            } else {
                Quat::IDENTITY
            };
            cab.spawn((
                Mesh3d(meshes.add(Cylinder::new(lever.base_radius, lever.base_height))),
                MeshMaterial3d(rim_mat.clone()),
                Transform::from_translation(pivot - base_rot * Vec3::new(0.0, 0.02, 0.0))
                    .with_rotation(base_rot),
            ));
            let axis_z = lever.axis == "z";
            let sweep = lever.sweep_deg.to_radians();
            let init = if axis_z {
                Quat::from_rotation_z(sweep * 0.5)
            } else {
                Quat::from_rotation_x(-sweep * 0.5)
            };
            cab.spawn((
                HstLever {
                    key: lever.key.clone(),
                    sweep_deg: lever.sweep_deg,
                    axis_z,
                    base_rotation: base_rot,
                },
                Transform::from_translation(pivot).with_rotation(base_rot * init),
            ))
            .with_children(|p| {
                p.spawn((
                    Mesh3d(meshes.add(Cuboid::new(
                        lever.handle_size[0],
                        lever.handle_size[1],
                        lever.handle_size[2],
                    ))),
                    MeshMaterial3d(handle_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] * 0.5, 0.0),
                ));
                p.spawn((
                    Mesh3d(meshes.add(Sphere::new(lever.knob_radius).mesh().uv(16, 10))),
                    MeshMaterial3d(knob_mat.clone()),
                    Transform::from_xyz(0.0, lever.handle_size[1] + lever.knob_radius * 0.35, 0.0),
                ));
            });
        }

        // Signal and AWS lamps.
        for lamp in &def.lamps {
            cab.spawn((
                HstLamp { kind: lamp.kind },
                Mesh3d(meshes.add(Sphere::new(lamp.radius).mesh().uv(14, 10))),
                MeshMaterial3d(off.clone()),
                Transform::from_translation(lamp.point()),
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

/// A point light defined in the HST cab file. `update_hst_cab_light`
/// raises it at night and inside tunnels, and adds a small neutral fill in
/// open daylight so the cab follows the sun.
#[derive(Component, Clone, Copy)]
pub struct HstCabLight {
    pub base_intensity: f32,
    pub base_color: [f32; 3],
    /// Share of the base intensity used as daylight fill.
    pub day_fill: f32,
}

/// Per-frame cab light response to the sun, night and tunnels.
pub fn update_hst_cab_light(
    visuals: Option<Res<crate::environment::EnvironmentVisuals>>,
    mut lights: Query<(&HstCabLight, &mut PointLight)>,
) {
    let night = visuals
        .as_ref()
        .map(|v| v.night)
        .unwrap_or(0.0)
        .clamp(0.0, 1.0);
    let tunnel = visuals
        .as_ref()
        .map(|v| v.tunnel)
        .unwrap_or(0.0)
        .clamp(0.0, 1.0);
    let daylight = visuals
        .as_ref()
        .map(|v| v.daylight)
        .unwrap_or(1.0 - night)
        .clamp(0.0, 1.0);
    let night_glow = ((night - 0.12) / 0.55).clamp(0.0, 1.0);
    let night_glow = night_glow * night_glow * (3.0 - 2.0 * night_glow);
    let lamp = night_glow.max(tunnel);
    let open_day = daylight * (1.0 - tunnel);
    let neutral = [0.96, 0.97, 1.0];
    let mix = if lamp + open_day > 0.001 {
        open_day / (lamp + open_day)
    } else {
        0.0
    };
    for (def, mut light) in &mut lights {
        light.intensity = def.base_intensity * (lamp + def.day_fill * open_day);
        light.color = Color::srgb(
            def.base_color[0] + (neutral[0] - def.base_color[0]) * mix,
            def.base_color[1] + (neutral[1] - def.base_color[1]) * mix,
            def.base_color[2] + (neutral[2] - def.base_color[2]) * mix,
        );
    }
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
        transform.rotation = needle.base_rotation * Quat::from_rotation_z(-angle);
    }
    for (lever, mut transform) in &mut levers {
        let fraction = match lever.key.as_str() {
            "throttle" => state.throttle_fraction(),
            "brake" => state.brake_fraction(),
            "reverser" => match state.reverser {
                Reverser::Forward => 1.0,
                Reverser::Neutral => 0.5,
                Reverser::Reverse => 0.0,
            },
            _ => 0.5,
        };
        let sweep = lever.sweep_deg.to_radians();
        let local = if lever.axis_z {
            Quat::from_rotation_z(sweep * 0.5 - sweep * fraction)
        } else {
            Quat::from_rotation_x(-sweep * 0.5 + sweep * fraction)
        };
        transform.rotation = lever.base_rotation * local;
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
            if let Ok(v) = std::env::var("OW_CAB_YAW") {
                if let Ok(deg) = v.parse::<f32>() {
                    rig.cab_yaw = deg.to_radians();
                }
            }
            if let Ok(v) = std::env::var("OW_CAB_PITCH") {
                if let Ok(deg) = v.parse::<f32>() {
                    rig.cab_pitch = deg.to_radians();
                }
            }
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

    #[test]
    fn hst_dials_match_real_class_43_layout() {
        let def = definition().expect("HST cab asset");
        let dial = |key: &str| {
            def.dials
                .iter()
                .find(|d| d.key == key)
                .unwrap_or_else(|| panic!("dial {key}"))
        };
        assert_eq!(dial("speed").max, 150.0);
        assert_eq!(dial("speed").unit, "mile/h");
        assert_eq!(dial("mr").max, 14.0);
        assert_eq!(dial("bogie").max, 7.0);
        assert_eq!(dial("brake_pipe").max, 7.0);
        assert!(dial("mr").value2.is_some(), "m.r. gauge has two needles");
        assert!(
            dial("bogie").value2.is_some(),
            "bogie gauge has two needles"
        );
        assert!(dial("brake_pipe").face_style == "amber");
        assert!(def.levers.iter().any(|l| l.key == "reverser"));
        assert!(def.parts.iter().any(|p| p.mesh == "windscreen"));
        assert!(def.parts.iter().any(|p| p.mesh == "panel"));
        assert!(def.parts.iter().any(|p| p.mesh == "seat"));
    }

    #[test]
    fn hst_bar_dials_follow_air_system() {
        let mut state = hst_state();
        state.brake = 0;
        assert!((dial_value(DialValue::BrakePipeBar, &state) - 90.0 / 14.5038).abs() < 0.01);
        assert!((dial_value(DialValue::MainResBar, &state) - 135.0 / 14.5038).abs() < 0.01);
        assert!(dial_value(DialValue::BrakeCylBar, &state).abs() < 0.01);
        state.brake = MAX_BRAKE;
        assert!((dial_value(DialValue::BrakePipeBar, &state) - 64.0 / 14.5038).abs() < 0.01);
        assert!((dial_value(DialValue::BrakeCylBar, &state) - 72.0 / 14.5038).abs() < 0.01);
        state.speed_mps = 25.0;
        assert!((dial_value(DialValue::SpeedMph, &state) - 25.0 * 2.236_936).abs() < 0.01);
    }

    #[test]
    fn hst_cab_textures_have_content() {
        let def = definition().expect("HST cab asset");
        let panel = panel_image(&def);
        let data = panel.data.as_ref().unwrap();
        assert_eq!(panel.texture_descriptor.size.width, 2300);
        let opaque = data.chunks_exact(4).filter(|p| p[3] > 200).count();
        assert!(opaque > 900_000, "panel has {opaque} opaque pixels");
        let bright = data
            .chunks_exact(4)
            .filter(|p| p[0] > 180 && p[1] > 180 && p[2] > 170)
            .count();
        assert!(bright > 2000, "panel has {bright} bright label pixels");
        for dial in &def.dials {
            let face = dial_face_image(dial);
            let data = face.data.as_ref().unwrap();
            let ink = data
                .chunks_exact(4)
                .filter(|p| p[3] > 200 && p[0] > 150 && p[1] > 120)
                .count();
            assert!(ink > 1500, "{} face has {ink} ink pixels", dial.key);
        }
        let label = label_image(
            "DRA EMERGENCY BRAKE",
            [1.0; 3],
            [0.62, 0.06, 0.05],
            1.0,
            0.6,
            0.18,
            0.022,
        );
        let data = label.data.as_ref().unwrap();
        let white = data
            .chunks_exact(4)
            .filter(|p| p[0] > 200 && p[1] > 200 && p[2] > 200)
            .count();
        assert!(white > 200, "label has {white} white pixels");
    }

    #[test]
    fn all_builtin_cab_assets_load_with_complete_instruments() {
        for id in BUILTIN_CAB_IDS {
            let def = builtin_cab_definition(id)
                .unwrap_or_else(|e| panic!("built-in cab {id} must load: {e}"));
            assert_eq!(def.id, *id);
            assert!(def.parts.len() >= 70, "{id} cab needs real detail");
            assert!(
                def.eye_point[1] > 2.9 && def.eye_point[1] < 3.3,
                "{id} eye height"
            );
            assert!(def.eye_point[2] > 1.5, "{id} eye position");
            assert!(
                def.dials.iter().any(|d| d.key == "speed"),
                "{id} speed dial"
            );
            for dial in &def.dials {
                assert!(dial.max > dial.min, "{id} {} range", dial.key);
                assert!(
                    dial.radius > 0.04 && dial.radius < 0.15,
                    "{id} {} radius",
                    dial.key
                );
                assert!(dial.minor_step.abs() > 1e-3, "{id} {} step", dial.key);
            }
            for key in ["throttle", "brake", "reverser"] {
                assert!(def.levers.iter().any(|l| l.key == key), "{id} lever {key}");
            }
            assert!(def.lamps.len() >= 3, "{id} signal lamps");
            assert!(!def.readouts.is_empty(), "{id} readouts");
            // Every material named by a part, dial, lever or lamp must exist.
            for part in &def.parts {
                for m in [&part.material] {
                    if !m.is_empty() {
                        assert!(
                            def.materials.iter().any(|d| &d.name == m),
                            "{id} part uses missing material {m}"
                        );
                    }
                }
            }
            for lever in &def.levers {
                for m in [&lever.material, &lever.knob_material] {
                    assert!(
                        def.materials.iter().any(|d| &d.name == m),
                        "{id} lever uses missing material {m}"
                    );
                }
            }
        }
    }

    #[test]
    fn every_builtin_train_finds_its_own_cab_not_fallback() {
        let catalog = TrainCatalog::builtin();
        let find = |name: &str| {
            catalog
                .trains
                .iter()
                .find(|t| t.spec.name == name)
                .unwrap_or_else(|| panic!("{name} in catalog"))
        };
        let expected = [
            ("GBRf Class 66", "class66"),
            ("InterCity 125 HST", "hst"),
            ("Northern Class 158", "class158"),
            ("Avanti Class 390 Pendolino", "class390"),
            ("BR Class 08 Shunter", "class08"),
        ];
        for (name, id) in expected {
            let train = find(name);
            let cabbed: Vec<_> = train
                .spec
                .vehicles
                .iter()
                .filter(|v| builtin_cab_id(v) == Some(id))
                .collect();
            assert!(!cabbed.is_empty(), "{name} has no built-in cab {id}");
            for v in &cabbed {
                assert!(
                    v.cab.as_ref().and_then(|c| c.cabview.as_ref()).is_none(),
                    "{name} {} must not point at missing .cvf files",
                    v.label
                );
            }
            // Driving vehicles at both ends carry the cab so either direction works.
            let locos = train
                .spec
                .vehicles
                .iter()
                .filter(|v| {
                    matches!(
                        v.kind,
                        VehicleKind::Loco | VehicleKind::DmuCar | VehicleKind::PowerCar
                    )
                })
                .count();
            assert_eq!(
                cabbed.len(),
                locos,
                "{name}: every loco or DMU car needs the cab (got {})",
                cabbed.len()
            );
            assert!(builtin_cab_definition(id).is_ok());
        }
    }

    #[test]
    fn shunter_vacuum_gauge_follows_brake_state() {
        let catalog = TrainCatalog::builtin();
        let spec = catalog
            .trains
            .into_iter()
            .find(|t| t.spec.kind == crate::trains::TrainKind::Shunter)
            .expect("shunter in catalog")
            .spec;
        let mut state = TrainState::new(5000.0, spec);
        state.brake = 0;
        assert!((dial_value(DialValue::BrakeVacuumInHg, &state) - 21.0).abs() < 0.01);
        state.brake = MAX_BRAKE;
        assert!(dial_value(DialValue::BrakeVacuumInHg, &state).abs() < 0.01);
    }
}
