//! Procedural BR InterCity Swallow livery and lettering for the built-in
//! Class 43 HST power car and Mk3 coaches.
//!
//! Every texture here is generated in code from the real livery layout:
//! falcon grey upper body, silver white lower body, white and red waist
//! bands, warning panel yellow nose and cab roof, the guard's cream lower
//! body behind the radiator grille, the INTERCITY lettering with the
//! swallow emblem and the power car number. No third-party artwork is used.

use super::parts::body_section;
use bevy::{
    asset::RenderAssetUsages,
    prelude::*,
    render::render_resource::{Extent3d, TextureDimension, TextureFormat},
};

/// Body stations of the Class 43 power car: `(z, half_width, bottom_y,
/// top_y, shoulder_height, roof_arch)`, ordered from the rear end to the
/// nose tip. The body is 17.5 m long, 2.74 m wide and 3.90 m high.
pub(crate) const HST_STATIONS: &[(f32, f32, f32, f32, f32, f32)] = &[
    (-8.65, 1.37, 1.10, 3.68, 0.30, 0.22),
    (-6.00, 1.37, 1.10, 3.68, 0.30, 0.22),
    (-3.00, 1.37, 1.10, 3.68, 0.30, 0.22),
    (0.00, 1.37, 1.10, 3.68, 0.30, 0.22),
    (3.00, 1.37, 1.10, 3.68, 0.30, 0.22),
    (4.80, 1.37, 1.10, 3.68, 0.30, 0.22),
    (5.60, 1.37, 1.10, 3.68, 0.30, 0.22),
    (6.00, 1.36, 1.10, 3.68, 0.30, 0.22),
    (6.40, 1.35, 1.10, 3.64, 0.30, 0.21),
    (6.80, 1.33, 1.10, 3.56, 0.29, 0.19),
    (7.10, 1.30, 1.10, 3.44, 0.28, 0.16),
    (7.40, 1.26, 1.10, 3.22, 0.26, 0.13),
    (7.70, 1.21, 1.10, 2.92, 0.24, 0.10),
    (8.00, 1.15, 1.10, 2.62, 0.21, 0.08),
    (8.25, 1.08, 1.10, 2.46, 0.18, 0.06),
    (8.45, 1.01, 1.10, 2.36, 0.15, 0.04),
    (8.60, 0.95, 1.10, 2.26, 0.12, 0.03),
    (8.70, 0.89, 1.11, 2.14, 0.09, 0.02),
    (8.75, 0.82, 1.14, 2.04, 0.06, 0.01),
];

/// Livery band heights above rail level (metres).
pub(super) const RED_BOTTOM: f32 = 2.29;
pub(super) const RED_TOP: f32 = 2.45;
pub(super) const WHITE_TOP: f32 = 2.57;
/// Front headlight band height on the nose.
pub(super) const LAMP_BAND_BOTTOM: f32 = 1.88;
pub(super) const LAMP_BAND_TOP: f32 = 2.16;
/// Rear edge of the yellow nose sweep on the lower body side.
pub(super) const YELLOW_TOP_Z: f32 = 4.55;
pub(super) const YELLOW_BOTTOM_Z: f32 = 3.75;
/// Guard's compartment behind the radiator grille (cream lower body).
pub(super) const CREAM_START_Z: f32 = -2.55;
/// Yellow cab roof from the cab back edge to the windscreen top.
pub(super) const CAB_ROOF_BACK_Z: f32 = 5.00;
pub(super) const WINDSCREEN_TOP_Z: f32 = 6.95;

/// Half width of the body section at height `y` (right half), or `None`
/// when `y` is outside the section.
pub(super) fn section_half_width_at_y(
    station: (f32, f32, f32, f32, f32, f32),
    y: f32,
) -> Option<f32> {
    let (_z, w, y0, y1, shoulder, arch) = station;
    let pts = body_section(w, y0, y1, shoulder, arch);
    let mut best: Option<f32> = None;
    for pair in pts.windows(2) {
        let (x0, ya) = pair[0];
        let (x1, yb) = pair[1];
        if x0 < -1e-4 || x1 < -1e-4 {
            continue;
        }
        let (lo, hi) = if ya <= yb { (ya, yb) } else { (yb, ya) };
        if y >= lo - 1e-4 && y <= hi + 1e-4 {
            let t = if (yb - ya).abs() > 1e-6 {
                ((y - ya) / (yb - ya)).clamp(0.0, 1.0)
            } else {
                0.0
            };
            let x = x0 + (x1 - x0) * t;
            best = Some(best.map_or(x, |b: f32| b.max(x)));
        }
    }
    best
}

/// Station parameters interpolated along the loft at `z`.
fn loft_station_at_z(z: f32) -> (f32, f32, f32, f32, f32, f32) {
    let first = HST_STATIONS[0];
    let last = HST_STATIONS[HST_STATIONS.len() - 1];
    if z <= first.0 {
        return first;
    }
    if z >= last.0 {
        return last;
    }
    for pair in HST_STATIONS.windows(2) {
        let a = pair[0];
        let b = pair[1];
        if z >= a.0 && z <= b.0 {
            let t = (z - a.0) / (b.0 - a.0);
            return (
                z,
                a.1 + (b.1 - a.1) * t,
                a.2 + (b.2 - a.2) * t,
                a.3 + (b.3 - a.3) * t,
                a.4 + (b.4 - a.4) * t,
                a.5 + (b.5 - a.5) * t,
            );
        }
    }
    last
}

/// Z of the lofted nose surface at `(x, y)`: the most forward point where
/// the body section at height `y` is at least `|x|` wide.
pub(crate) fn nose_surface_z(x: f32, y: f32) -> Option<f32> {
    let ax = x.abs();
    let z0 = HST_STATIONS[0].0;
    let z1 = HST_STATIONS[HST_STATIONS.len() - 1].0;
    let steps = 320;
    let mut best: Option<f32> = None;
    let mut prev: Option<(f32, f32)> = None;
    for i in 0..=steps {
        let z = z0 + (z1 - z0) * i as f32 / steps as f32;
        let hw = section_half_width_at_y(loft_station_at_z(z), y);
        if let Some(hw) = hw {
            if hw >= ax {
                if let Some((pz, phw)) = prev {
                    if (hw - phw).abs() > 1e-6 && (ax - phw) * (ax - hw) <= 0.0 {
                        let t = ((ax - phw) / (hw - phw)).clamp(0.0, 1.0);
                        let zc = pz + (z - pz) * t;
                        best = Some(best.map_or(zc, |b: f32| b.max(zc)));
                    }
                }
                best = Some(best.map_or(z, |b: f32| b.max(z)));
            }
        }
        prev = hw.map(|h| (z, h));
    }
    best
}

fn livery_colour(z: f32, y: f32, on_roof: bool) -> [u8; 3] {
    const FALCON: [u8; 3] = [54, 58, 62];
    const ROOF: [u8; 3] = [32, 35, 38];
    const SILVER: [u8; 3] = [198, 198, 192];
    const WHITE: [u8; 3] = [230, 230, 224];
    const RED: [u8; 3] = [202, 26, 32];
    const YELLOW: [u8; 3] = [240, 172, 22];
    const CREAM: [u8; 3] = [214, 204, 180];
    if on_roof && y > WHITE_TOP {
        if z >= CAB_ROOF_BACK_Z && z <= WINDSCREEN_TOP_Z {
            return YELLOW;
        }
        if z > WINDSCREEN_TOP_Z {
            return FALCON;
        }
        return ROOF;
    }
    if y > WHITE_TOP {
        return FALCON;
    }
    if y > RED_TOP {
        return WHITE;
    }
    if y > RED_BOTTOM {
        return RED;
    }
    if z > 7.95 && y > LAMP_BAND_TOP {
        return WHITE;
    }
    if z > 7.95 && y > LAMP_BAND_BOTTOM {
        return FALCON;
    }
    let boundary =
        YELLOW_BOTTOM_Z + (y - 1.10) * (YELLOW_TOP_Z - YELLOW_BOTTOM_Z) / (RED_BOTTOM - 1.10);
    if z > boundary {
        return YELLOW;
    }
    if z < CREAM_START_Z {
        return CREAM;
    }
    SILVER
}

/// Body livery texture for the HST power car shell. UV u runs along the
/// body from the rear (0) to the nose tip (1); v runs around the section
/// from the left bottom corner (0) over the roof to the right bottom
/// corner (1).
pub(super) fn hst_livery_image() -> Image {
    let width = 2048usize;
    let height = 1024usize;
    let z_min = HST_STATIONS[0].0;
    let z_max = HST_STATIONS[HST_STATIONS.len() - 1].0;
    let mut pixels = vec![0u8; width * height * 4];
    // Precompute the section at each column.
    let mut columns: Vec<(Vec<(f32, f32)>, Vec<f32>, f32)> = Vec::with_capacity(width);
    for px in 0..width {
        let u = px as f32 / (width - 1) as f32;
        let z = z_min + u * (z_max - z_min);
        // Find the station interval.
        let mut idx = 0usize;
        while idx + 2 < HST_STATIONS.len() && HST_STATIONS[idx + 1].0 < z {
            idx += 1;
        }
        let a = HST_STATIONS[idx];
        let b = HST_STATIONS[(idx + 1).min(HST_STATIONS.len() - 1)];
        let t = if (b.0 - a.0).abs() > 1e-6 {
            ((z - a.0) / (b.0 - a.0)).clamp(0.0, 1.0)
        } else {
            0.0
        };
        let lerp = |x: f32, y: f32| x + (y - x) * t;
        let pts = body_section(
            lerp(a.1, b.1),
            lerp(a.2, b.2),
            lerp(a.3, b.3),
            lerp(a.4, b.4),
            lerp(a.5, b.5),
        );
        let mut cum = Vec::with_capacity(pts.len());
        let mut total = 0.0f32;
        cum.push(0.0);
        for pair in pts.windows(2) {
            total += ((pair[1].0 - pair[0].0).powi(2) + (pair[1].1 - pair[0].1).powi(2)).sqrt();
            cum.push(total);
        }
        columns.push((pts, cum, total));
    }
    for py in 0..height {
        let v = py as f32 / (height - 1) as f32;
        for px in 0..width {
            let (pts, cum, total) = &columns[px];
            let target = v * *total;
            let mut seg = 0usize;
            while seg + 2 < cum.len() && cum[seg + 1] < target {
                seg += 1;
            }
            let seg_len = (cum[seg + 1] - cum[seg]).max(1e-6);
            let t = ((target - cum[seg]) / seg_len).clamp(0.0, 1.0);
            let (x0, y0) = pts[seg];
            let (x1, y1) = pts[seg + 1];
            let y = y0 + (y1 - y0) * t;
            let _x = x0 + (x1 - x0) * t;
            let on_roof = (2..=10).contains(&seg);
            let u = px as f32 / (width - 1) as f32;
            let z = z_min + u * (z_max - z_min);
            let rgb = livery_colour(z, y, on_roof);
            let i = (py * width + px) * 4;
            pixels[i] = rgb[0];
            pixels[i + 1] = rgb[1];
            pixels[i + 2] = rgb[2];
            pixels[i + 3] = 255;
        }
    }
    rgba_image(width as u32, height as u32, pixels)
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
    image.sampler = bevy::image::ImageSampler::linear();
    image
}

// --- Stroke font ------------------------------------------------------------

/// Glyph strokes in a box of width 0.55 and height 1.0, y up.
fn glyph_strokes(c: char) -> Vec<Vec<(f32, f32)>> {
    let s = |pts: &[(f32, f32)]| pts.to_vec();
    match c {
        'I' => vec![
            s(&[(0.275, 0.0), (0.275, 1.0)]),
            s(&[(0.12, 1.0), (0.43, 1.0)]),
            s(&[(0.12, 0.0), (0.43, 0.0)]),
        ],
        'N' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0)]),
            s(&[(0.05, 1.0), (0.50, 0.0)]),
            s(&[(0.50, 0.0), (0.50, 1.0)]),
            s(&[(0.0, 1.0), (0.14, 1.0)]),
            s(&[(0.0, 0.0), (0.14, 0.0)]),
            s(&[(0.41, 1.0), (0.55, 1.0)]),
            s(&[(0.41, 0.0), (0.55, 0.0)]),
        ],
        'T' => vec![
            s(&[(0.0, 1.0), (0.55, 1.0)]),
            s(&[(0.275, 1.0), (0.275, 0.0)]),
            s(&[(0.15, 0.0), (0.40, 0.0)]),
        ],
        'E' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0)]),
            s(&[(0.05, 1.0), (0.50, 1.0)]),
            s(&[(0.05, 0.52), (0.42, 0.52)]),
            s(&[(0.05, 0.0), (0.50, 0.0)]),
            s(&[(0.05, 1.0), (0.05, 0.88)]),
            s(&[(0.05, 0.0), (0.05, 0.12)]),
        ],
        'R' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0)]),
            s(&[(0.05, 1.0), (0.40, 1.0)]),
            s(&[(0.40, 1.0), (0.52, 0.88)]),
            s(&[(0.52, 0.88), (0.52, 0.64)]),
            s(&[(0.52, 0.64), (0.40, 0.52)]),
            s(&[(0.40, 0.52), (0.05, 0.52)]),
            s(&[(0.28, 0.52), (0.52, 0.0)]),
            s(&[(0.0, 1.0), (0.14, 1.0)]),
            s(&[(0.0, 0.0), (0.14, 0.0)]),
        ],
        'C' => vec![
            s(&[
                (0.50, 0.86),
                (0.38, 0.98),
                (0.20, 1.0),
                (0.08, 0.86),
                (0.04, 0.65),
                (0.04, 0.35),
                (0.08, 0.14),
                (0.20, 0.0),
                (0.38, 0.02),
                (0.50, 0.14),
            ]),
            s(&[(0.50, 0.86), (0.38, 0.86)]),
            s(&[(0.50, 0.14), (0.38, 0.14)]),
        ],
        'Y' => vec![
            s(&[(0.0, 1.0), (0.275, 0.50)]),
            s(&[(0.55, 1.0), (0.275, 0.50)]),
            s(&[(0.275, 0.50), (0.275, 0.0)]),
            s(&[(0.15, 0.0), (0.40, 0.0)]),
        ],
        'G' => vec![s(&[
            (0.50, 0.86),
            (0.38, 0.98),
            (0.20, 1.0),
            (0.08, 0.86),
            (0.04, 0.65),
            (0.04, 0.35),
            (0.08, 0.14),
            (0.20, 0.0),
            (0.38, 0.02),
            (0.50, 0.16),
            (0.50, 0.48),
            (0.30, 0.48),
        ])],
        'u' => vec![
            s(&[(0.06, 0.65), (0.06, 0.16)]),
            s(&[(0.06, 0.16), (0.18, 0.02), (0.34, 0.02), (0.46, 0.16)]),
            s(&[(0.46, 0.0), (0.46, 0.65)]),
        ],
        'a' => vec![
            s(&[(0.46, 0.65), (0.46, 0.0)]),
            s(&[
                (0.46, 0.55),
                (0.34, 0.65),
                (0.16, 0.65),
                (0.06, 0.52),
                (0.06, 0.34),
                (0.16, 0.22),
                (0.34, 0.22),
                (0.46, 0.34),
            ]),
        ],
        'r' => vec![
            s(&[(0.08, 0.0), (0.08, 0.65)]),
            s(&[(0.08, 0.50), (0.22, 0.64), (0.44, 0.62)]),
        ],
        'd' => vec![
            s(&[(0.46, 0.0), (0.46, 1.0)]),
            s(&[
                (0.46, 0.55),
                (0.34, 0.65),
                (0.16, 0.65),
                (0.06, 0.52),
                (0.06, 0.34),
                (0.16, 0.22),
                (0.34, 0.22),
                (0.46, 0.34),
            ]),
        ],
        '0' => vec![s(&[
            (0.275, 1.0),
            (0.10, 0.90),
            (0.04, 0.70),
            (0.04, 0.30),
            (0.10, 0.10),
            (0.275, 0.0),
            (0.45, 0.10),
            (0.51, 0.30),
            (0.51, 0.70),
            (0.45, 0.90),
            (0.275, 1.0),
        ])],
        '1' => vec![
            s(&[(0.12, 0.80), (0.30, 1.0), (0.30, 0.0)]),
            s(&[(0.10, 0.0), (0.50, 0.0)]),
        ],
        '2' => vec![s(&[
            (0.05, 0.82),
            (0.14, 0.96),
            (0.30, 1.0),
            (0.45, 0.92),
            (0.50, 0.76),
            (0.44, 0.56),
            (0.05, 0.0),
            (0.52, 0.0),
        ])],
        '3' => vec![
            s(&[
                (0.05, 0.86),
                (0.18, 0.98),
                (0.38, 1.0),
                (0.50, 0.86),
                (0.50, 0.66),
                (0.36, 0.53),
                (0.20, 0.53),
            ]),
            s(&[
                (0.36, 0.53),
                (0.50, 0.40),
                (0.50, 0.16),
                (0.38, 0.02),
                (0.18, 0.0),
                (0.05, 0.14),
            ]),
        ],
        '4' => vec![s(&[(0.40, 0.0), (0.40, 1.0), (0.04, 0.34), (0.54, 0.34)])],
        '5' => vec![s(&[
            (0.50, 1.0),
            (0.10, 1.0),
            (0.08, 0.56),
            (0.24, 0.63),
            (0.42, 0.58),
            (0.50, 0.40),
            (0.50, 0.20),
            (0.40, 0.05),
            (0.20, 0.0),
            (0.05, 0.10),
        ])],
        '6' => vec![s(&[
            (0.46, 0.90),
            (0.32, 1.0),
            (0.16, 0.92),
            (0.06, 0.68),
            (0.06, 0.26),
            (0.16, 0.06),
            (0.30, 0.0),
            (0.44, 0.10),
            (0.50, 0.30),
            (0.44, 0.50),
            (0.30, 0.58),
            (0.16, 0.50),
            (0.06, 0.36),
        ])],
        '7' => vec![s(&[(0.05, 1.0), (0.50, 1.0), (0.24, 0.0)])],
        '8' => vec![
            s(&[
                (0.275, 0.53),
                (0.12, 0.63),
                (0.09, 0.82),
                (0.275, 1.0),
                (0.46, 0.82),
                (0.43, 0.63),
                (0.275, 0.53),
            ]),
            s(&[
                (0.275, 0.53),
                (0.10, 0.41),
                (0.05, 0.20),
                (0.15, 0.02),
                (0.275, 0.0),
                (0.40, 0.02),
                (0.50, 0.20),
                (0.45, 0.41),
                (0.275, 0.53),
            ]),
        ],
        '9' => vec![s(&[
            (0.06, 0.10),
            (0.20, 0.0),
            (0.36, 0.08),
            (0.46, 0.32),
            (0.46, 0.74),
            (0.36, 0.94),
            (0.22, 1.0),
            (0.08, 0.90),
            (0.02, 0.70),
            (0.08, 0.50),
            (0.22, 0.42),
            (0.36, 0.50),
            (0.46, 0.64),
        ])],
        'D' => vec![s(&[
            (0.05, 0.0),
            (0.05, 1.0),
            (0.34, 1.0),
            (0.50, 0.84),
            (0.50, 0.16),
            (0.34, 0.0),
            (0.05, 0.0),
        ])],
        'M' => vec![s(&[
            (0.05, 0.0),
            (0.05, 1.0),
            (0.275, 0.42),
            (0.50, 1.0),
            (0.50, 0.0),
        ])],
        'P' => vec![s(&[
            (0.05, 0.0),
            (0.05, 1.0),
            (0.40, 1.0),
            (0.50, 0.86),
            (0.50, 0.64),
            (0.40, 0.50),
            (0.05, 0.50),
        ])],
        'H' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0)]),
            s(&[(0.50, 0.0), (0.50, 1.0)]),
            s(&[(0.05, 0.52), (0.50, 0.52)]),
        ],
        'S' => vec![s(&[
            (0.50, 0.86),
            (0.36, 1.0),
            (0.16, 1.0),
            (0.05, 0.86),
            (0.05, 0.66),
            (0.16, 0.53),
            (0.36, 0.48),
            (0.48, 0.35),
            (0.50, 0.15),
            (0.36, 0.0),
            (0.16, 0.0),
            (0.05, 0.14),
        ])],
        'A' => vec![
            s(&[(0.04, 0.0), (0.275, 1.0), (0.51, 0.0)]),
            s(&[(0.13, 0.34), (0.42, 0.34)]),
        ],
        'X' => vec![
            s(&[(0.05, 0.0), (0.50, 1.0)]),
            s(&[(0.50, 0.0), (0.05, 1.0)]),
        ],
        'L' => vec![s(&[(0.05, 0.0), (0.05, 1.0), (0.50, 0.0)])],
        'O' => vec![s(&[
            (0.275, 1.0),
            (0.10, 0.90),
            (0.04, 0.70),
            (0.04, 0.30),
            (0.10, 0.10),
            (0.275, 0.0),
            (0.45, 0.10),
            (0.51, 0.30),
            (0.51, 0.70),
            (0.45, 0.90),
            (0.275, 1.0),
        ])],
        'F' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0), (0.50, 1.0)]),
            s(&[(0.05, 0.52), (0.40, 0.52)]),
        ],
        'W' => vec![s(&[
            (0.0, 1.0),
            (0.14, 0.0),
            (0.275, 0.58),
            (0.41, 0.0),
            (0.55, 1.0),
        ])],
        'K' => vec![
            s(&[(0.05, 0.0), (0.05, 1.0)]),
            s(&[(0.50, 1.0), (0.05, 0.44)]),
            s(&[(0.20, 0.60), (0.50, 0.0)]),
        ],
        'V' => vec![s(&[(0.04, 1.0), (0.275, 0.0), (0.51, 1.0)])],
        'B' => vec![
            s(&[
                (0.05, 0.0),
                (0.05, 1.0),
                (0.38, 1.0),
                (0.48, 0.88),
                (0.48, 0.66),
                (0.38, 0.53),
                (0.05, 0.53),
            ]),
            s(&[
                (0.38, 0.53),
                (0.50, 0.40),
                (0.50, 0.15),
                (0.38, 0.0),
                (0.05, 0.0),
            ]),
        ],
        'U' => vec![s(&[
            (0.05, 1.0),
            (0.05, 0.22),
            (0.15, 0.03),
            (0.35, 0.0),
            (0.45, 0.10),
            (0.50, 0.25),
            (0.50, 1.0),
        ])],
        'J' => vec![s(&[
            (0.40, 1.0),
            (0.40, 0.16),
            (0.30, 0.0),
            (0.15, 0.0),
            (0.05, 0.16),
        ])],
        'Z' => vec![s(&[(0.05, 1.0), (0.50, 1.0), (0.05, 0.0), (0.50, 0.0)])],
        '/' => vec![s(&[(0.08, 0.0), (0.46, 1.0)])],
        '-' => vec![s(&[(0.10, 0.5), (0.45, 0.5)])],
        '.' => vec![s(&[(0.25, 0.02), (0.30, 0.02)])],
        ':' => vec![
            s(&[(0.25, 0.72), (0.25, 0.68)]),
            s(&[(0.25, 0.28), (0.25, 0.24)]),
        ],
        '!' => vec![
            s(&[(0.25, 1.0), (0.25, 0.32)]),
            s(&[(0.25, 0.08), (0.25, 0.04)]),
        ],
        '(' => vec![s(&[
            (0.40, 1.0),
            (0.27, 0.84),
            (0.20, 0.62),
            (0.20, 0.38),
            (0.27, 0.16),
            (0.40, 0.0),
        ])],
        ')' => vec![s(&[
            (0.12, 1.0),
            (0.25, 0.84),
            (0.32, 0.62),
            (0.32, 0.38),
            (0.25, 0.16),
            (0.12, 0.0),
        ])],
        '+' => vec![
            s(&[(0.10, 0.5), (0.46, 0.5)]),
            s(&[(0.28, 0.68), (0.28, 0.32)]),
        ],
        '=' => vec![
            s(&[(0.10, 0.62), (0.46, 0.62)]),
            s(&[(0.10, 0.38), (0.46, 0.38)]),
        ],
        ',' => vec![s(&[(0.26, 0.10), (0.20, -0.08)])],
        '>' => vec![s(&[(0.10, 0.86), (0.45, 0.5), (0.10, 0.14)])],
        '<' => vec![s(&[(0.45, 0.86), (0.10, 0.5), (0.45, 0.14)])],
        '_' => vec![s(&[(0.04, 0.0), (0.50, 0.0)])],
        '&' => vec![s(&[
            (0.48, 0.0),
            (0.12, 0.56),
            (0.12, 0.82),
            (0.28, 0.98),
            (0.42, 0.82),
            (0.42, 0.66),
            (0.10, 0.30),
            (0.10, 0.12),
            (0.26, 0.0),
            (0.48, 0.28),
        ])],
        'Q' => vec![
            s(&[
                (0.28, 1.0),
                (0.10, 0.86),
                (0.04, 0.62),
                (0.04, 0.38),
                (0.10, 0.14),
                (0.28, 0.0),
                (0.46, 0.14),
                (0.52, 0.38),
                (0.52, 0.62),
                (0.46, 0.86),
                (0.28, 1.0),
            ]),
            s(&[(0.32, 0.26), (0.54, 0.0)]),
        ],
        _ => Vec::new(),
    }
}

pub(crate) fn glyph_advance(c: char) -> f32 {
    match c {
        'I' => 0.62,
        '1' => 0.66,
        ' ' => 0.45,
        '.' => 0.35,
        '/' => 0.55,
        _ => 0.78,
    }
}

/// Draw stroke text into an RGBA buffer. `x0`, `baseline`, `height` give the
/// text box in pixels (y down in the buffer); `shear` leans the glyphs to
/// the right; `thickness` is the stroke width in pixels.
#[allow(clippy::too_many_arguments)]
pub(crate) fn draw_stroke_text(
    pixels: &mut [u8],
    width: usize,
    height: usize,
    text: &str,
    x0: f32,
    baseline: f32,
    cap_height: f32,
    thickness: f32,
    shear: f32,
    rgb: [u8; 3],
    alpha: f32,
) {
    let mut pen = 0.0f32;
    let mut segments: Vec<((f32, f32), (f32, f32))> = Vec::new();
    for c in text.chars() {
        let strokes = glyph_strokes(c);
        for stroke in strokes {
            for pair in stroke.windows(2) {
                let map = |p: (f32, f32)| -> (f32, f32) {
                    let gx = x0 + pen + (p.0 + p.1 * shear) * cap_height;
                    let gy = baseline - p.1 * cap_height;
                    (gx, gy)
                };
                segments.push((map(pair[0]), map(pair[1])));
            }
        }
        pen += glyph_advance(c) * cap_height;
    }
    let half = thickness * 0.5;
    let pad = half + 1.5;
    for (a, b) in segments {
        let min_x = (a.0.min(b.0) - pad).floor().max(0.0) as i32;
        let max_x = (a.0.max(b.0) + pad).ceil().min(width as f32 - 1.0) as i32;
        let min_y = (a.1.min(b.1) - pad).floor().max(0.0) as i32;
        let max_y = (a.1.max(b.1) + pad).ceil().min(height as f32 - 1.0) as i32;
        let dx = b.0 - a.0;
        let dy = b.1 - a.1;
        let len2 = dx * dx + dy * dy;
        for py in min_y..=max_y {
            for px in min_x..=max_x {
                let qx = px as f32 + 0.5 - a.0;
                let qy = py as f32 + 0.5 - a.1;
                let t = if len2 > 1e-6 {
                    ((qx * dx + qy * dy) / len2).clamp(0.0, 1.0)
                } else {
                    0.0
                };
                let rx = qx - dx * t;
                let ry = qy - dy * t;
                let dist = (rx * rx + ry * ry).sqrt();
                let cov = ((half + 0.7 - dist) / 1.4).clamp(0.0, 1.0) * alpha;
                if cov <= 0.0 {
                    continue;
                }
                let i = (py as usize * width + px as usize) * 4;
                let src_a = cov;
                let dst_a = pixels[i + 3] as f32 / 255.0;
                let out_a = src_a + dst_a * (1.0 - src_a);
                if out_a <= 1e-5 {
                    continue;
                }
                for k in 0..3 {
                    let src = rgb[k] as f32;
                    let dst = pixels[i + k] as f32;
                    let out = (src * src_a + dst * dst_a * (1.0 - src_a)) / out_a;
                    pixels[i + k] = out.clamp(0.0, 255.0) as u8;
                }
                pixels[i + 3] = (out_a * 255.0).clamp(0.0, 255.0) as u8;
            }
        }
    }
}

/// Width in pixels of stroke text at the given cap height.
pub(crate) fn stroke_text_width(text: &str, cap_height: f32) -> f32 {
    text.chars()
        .map(|c| {
            if c.is_ascii_lowercase() && glyph_strokes(c).is_empty() {
                glyph_advance(c.to_ascii_uppercase()) * cap_height * 0.72
            } else {
                glyph_advance(c) * cap_height
            }
        })
        .sum()
}

/// Draw stroke text with small-cap fallback for lowercase letters that have
/// no dedicated glyph. Returns the pen x after the last character.
#[allow(clippy::too_many_arguments)]
pub(crate) fn draw_text_auto(
    pixels: &mut [u8],
    width: usize,
    height: usize,
    text: &str,
    x0: f32,
    baseline: f32,
    cap_height: f32,
    thickness: f32,
    rgb: [u8; 3],
    alpha: f32,
) -> f32 {
    let mut pen = x0;
    for c in text.chars() {
        if c.is_ascii_lowercase() && glyph_strokes(c).is_empty() {
            let up = c.to_ascii_uppercase().to_string();
            let ch = cap_height * 0.72;
            draw_stroke_text(
                pixels,
                width,
                height,
                &up,
                pen,
                baseline,
                ch,
                thickness * 0.9,
                0.0,
                rgb,
                alpha,
            );
            pen += glyph_advance(c.to_ascii_uppercase()) * ch;
        } else {
            let one = c.to_string();
            draw_stroke_text(
                pixels, width, height, &one, pen, baseline, cap_height, thickness, 0.0, rgb, alpha,
            );
            pen += glyph_advance(c) * cap_height;
        }
    }
    pen
}

fn fill_polygon(
    pixels: &mut [u8],
    width: usize,
    height: usize,
    poly: &[(f32, f32)],
    rgb: [u8; 3],
    alpha: f32,
) {
    if poly.len() < 3 {
        return;
    }
    let min_y = poly
        .iter()
        .map(|p| p.1)
        .fold(f32::INFINITY, f32::min)
        .floor()
        .max(0.0) as i32;
    let max_y = poly
        .iter()
        .map(|p| p.1)
        .fold(f32::NEG_INFINITY, f32::max)
        .ceil()
        .min(height as f32 - 1.0) as i32;
    for py in min_y..=max_y {
        let y = py as f32 + 0.5;
        let mut xs: Vec<f32> = Vec::new();
        for i in 0..poly.len() {
            let (x0, y0) = poly[i];
            let (x1, y1) = poly[(i + 1) % poly.len()];
            if (y0 <= y && y1 > y) || (y1 <= y && y0 > y) {
                let t = (y - y0) / (y1 - y0);
                xs.push(x0 + (x1 - x0) * t);
            }
        }
        xs.sort_by(|a, b| a.partial_cmp(b).unwrap_or(std::cmp::Ordering::Equal));
        for chunk in xs.chunks_exact(2) {
            let x0 = chunk[0].floor().max(0.0) as i32;
            let x1 = chunk[1].ceil().min(width as f32 - 1.0) as i32;
            for px in x0..=x1 {
                let cov = ((chunk[1] - px as f32).min(px as f32 + 1.0 - chunk[0])).clamp(0.0, 1.0)
                    * alpha;
                if cov <= 0.0 {
                    continue;
                }
                let i = (py as usize * width + px as usize) * 4;
                let src_a = cov;
                let dst_a = pixels[i + 3] as f32 / 255.0;
                let out_a = src_a + dst_a * (1.0 - src_a);
                if out_a <= 1e-5 {
                    continue;
                }
                for k in 0..3 {
                    let src = rgb[k] as f32;
                    let dst = pixels[i + k] as f32;
                    let out = (src * src_a + dst * dst_a * (1.0 - src_a)) / out_a;
                    pixels[i + k] = out.clamp(0.0, 255.0) as u8;
                }
                pixels[i + 3] = (out_a * 255.0).clamp(0.0, 255.0) as u8;
            }
        }
    }
}

fn draw_swallow(pixels: &mut [u8], width: usize, height: usize, cx: f32, cy: f32, h: f32) {
    // Stylised InterCity swallow: long vertical wing, small head and beak,
    // horizontal wing/tail streaks and a forked tail. Coordinates are in a
    // unit box with y up, mapped to pixels with y down.
    let map = |x: f32, y: f32| -> (f32, f32) { (cx + (x - 0.5) * h * 0.72, cy - (y - 0.5) * h) };
    let white = [232, 232, 226];
    let body = [
        (0.50, 0.95),
        (0.56, 0.84),
        (0.55, 0.60),
        (0.50, 0.06),
        (0.45, 0.60),
        (0.44, 0.84),
    ];
    let body_px: Vec<(f32, f32)> = body.iter().map(|&(x, y)| map(x, y)).collect();
    fill_polygon(pixels, width, height, &body_px, white, 1.0);
    let head = [(0.50, 0.95), (0.66, 0.89), (0.54, 0.83)];
    let head_px: Vec<(f32, f32)> = head.iter().map(|&(x, y)| map(x, y)).collect();
    fill_polygon(pixels, width, height, &head_px, white, 1.0);
    // Horizontal streaks to the right and left.
    for (y, len, thick) in [
        (0.76f32, 0.42f32, 0.028f32),
        (0.66, 0.34, 0.026),
        (0.56, 0.26, 0.024),
        (0.46, 0.18, 0.022),
    ] {
        let x0 = 0.54;
        let x1 = x0 + len;
        let rect = [
            (x0, y - thick),
            (x1, y - thick * 0.4),
            (x1, y + thick * 0.4),
            (x0, y + thick),
        ];
        let px: Vec<(f32, f32)> = rect.iter().map(|&(x, yy)| map(x, yy)).collect();
        fill_polygon(pixels, width, height, &px, white, 1.0);
    }
    for (y, len, thick) in [
        (0.72f32, 0.32f32, 0.026f32),
        (0.62, 0.24, 0.024),
        (0.52, 0.16, 0.022),
    ] {
        let x0 = 0.46;
        let x1 = x0 - len;
        let rect = [
            (x1, y - thick * 0.4),
            (x0, y - thick),
            (x0, y + thick),
            (x1, y + thick * 0.4),
        ];
        let px: Vec<(f32, f32)> = rect.iter().map(|&(x, yy)| map(x, yy)).collect();
        fill_polygon(pixels, width, height, &px, white, 1.0);
    }
    // Forked tail.
    for (x1, y1) in [(0.36f32, 0.06f32), (0.64, 0.06)] {
        let tail = [(0.50, 0.30), (0.50, 0.16), (x1, y1)];
        let px: Vec<(f32, f32)> = tail.iter().map(|&(x, y)| map(x, y)).collect();
        fill_polygon(pixels, width, height, &px, white, 1.0);
    }
}

/// INTERCITY lettering with the swallow emblem, white on transparent.
/// The image is 1024 x 256. `mirror` puts the swallow on the right and the
/// text on the left, for the right-hand side of the power car.
pub(super) fn hst_lettering_image(mirror: bool) -> Image {
    let width = 1024usize;
    let height = 256usize;
    let mut pixels = vec![0u8; width * height * 4];
    let white = [234, 234, 228];
    let swallow_cx = if mirror { width as f32 - 92.0 } else { 92.0 };
    // Swallow emblem on the cab side.
    draw_swallow(&mut pixels, width, height, swallow_cx, 128.0, 190.0);
    // INTERCITY in italic serif capitals, fitted to the text area.
    let text = "INTERCITY";
    let shear = 0.22f32;
    let mut total = 0.0f32;
    for c in text.chars() {
        total += glyph_advance(c);
    }
    let (area_left, area_right) = if mirror {
        (24.0, width as f32 - 190.0)
    } else {
        (190.0, width as f32 - 24.0)
    };
    let cap = ((area_right - area_left) / (total + shear)).min(150.0);
    let thickness = (cap * 0.078).max(6.0);
    let text_w = (total + shear) * cap;
    let x0 = area_left + (area_right - area_left - text_w) * 0.5;
    let baseline = 128.0 + cap * 0.5;
    // Soft dark shadow for depth, then the white lettering.
    draw_stroke_text(
        &mut pixels,
        width,
        height,
        text,
        x0 + 4.0,
        baseline + 4.0,
        cap,
        thickness,
        shear,
        [20, 22, 24],
        0.55,
    );
    draw_stroke_text(
        &mut pixels,
        width,
        height,
        text,
        x0,
        baseline,
        cap,
        thickness,
        shear,
        white,
        1.0,
    );
    rgba_image(width as u32, height as u32, pixels)
}

/// Power car number in black digits on transparent, 256 x 128.
pub(super) fn hst_number_image(number: &str) -> Image {
    let width = 256usize;
    let height = 128usize;
    let mut pixels = vec![0u8; width * height * 4];
    let mut total = 0.0f32;
    for c in number.chars() {
        total += glyph_advance(c);
    }
    let cap = ((width as f32 - 28.0) / total.max(0.1)).min(86.0);
    let text_w = total * cap;
    let x0 = (width as f32 - text_w) * 0.5;
    let baseline = 64.0 + cap * 0.5;
    draw_stroke_text(
        &mut pixels,
        width,
        height,
        number,
        x0,
        baseline,
        cap,
        (cap * 0.115).max(5.0),
        0.0,
        [18, 18, 20],
        1.0,
    );
    rgba_image(width as u32, height as u32, pixels)
}

/// Small white text decal (for example "Guard"), 256 x 96.
pub(super) fn hst_text_image(text: &str, rgb: [u8; 3]) -> Image {
    let width = 256usize;
    let height = 96usize;
    let mut pixels = vec![0u8; width * height * 4];
    let mut total = 0.0f32;
    for c in text.chars() {
        total += glyph_advance(c);
    }
    let cap = ((width as f32 - 24.0) / total.max(0.1)).min(44.0);
    let text_w = total * cap;
    let x0 = (width as f32 - text_w) * 0.5;
    let baseline = 48.0 + cap * 0.5;
    draw_stroke_text(
        &mut pixels,
        width,
        height,
        text,
        x0,
        baseline,
        cap,
        (cap * 0.115).max(3.0),
        0.0,
        rgb,
        1.0,
    );
    rgba_image(width as u32, height as u32, pixels)
}

/// Mk3 coach side livery texture: falcon grey upper body, white and red
/// waist bands, silver white lower body and dark roof. `width` pixels run
/// along the coach, `height` pixels run from the bottom of the body (row 0)
/// to the roof (last row).
pub(super) fn mk3_livery_image() -> Image {
    let width = 512usize;
    let height = 256usize;
    let mut pixels = vec![0u8; width * height * 4];
    for py in 0..height {
        let v = py as f32 / (height - 1) as f32;
        // Body from y = 1.12 to 3.78 m.
        let y = 1.12 + v * (3.78 - 1.12);
        let rgb = if y > 3.42 {
            [32, 35, 38]
        } else if y > WHITE_TOP {
            [54, 58, 62]
        } else if y > RED_TOP {
            [230, 230, 224]
        } else if y > RED_BOTTOM {
            [202, 26, 32]
        } else {
            [198, 198, 192]
        };
        for px in 0..width {
            let i = (py * width + px) * 4;
            pixels[i] = rgb[0];
            pixels[i + 1] = rgb[1];
            pixels[i + 2] = rgb[2];
            pixels[i + 3] = 255;
        }
    }
    rgba_image(width as u32, height as u32, pixels)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn livery_textures_have_content() {
        let lettering = hst_lettering_image(false);
        let data = lettering.data.as_ref().unwrap();
        let opaque = data.chunks_exact(4).filter(|p| p[3] > 40).count();
        assert!(opaque > 5000, "lettering has {opaque} opaque pixels");
        let number = hst_number_image("43159");
        let data = number.data.as_ref().unwrap();
        let opaque = data.chunks_exact(4).filter(|p| p[3] > 40).count();
        assert!(opaque > 1000, "number has {opaque} opaque pixels");
        let body = hst_livery_image();
        assert_eq!(body.texture_descriptor.size.width, 2048);
        let data = body.data.as_ref().unwrap();
        let coloured = data.chunks_exact(4).filter(|p| p[3] > 200).count();
        assert!(coloured > 1_500_000, "body livery has {coloured} pixels");
        let mk3 = mk3_livery_image();
        let data = mk3.data.as_ref().unwrap();
        let coloured = data.chunks_exact(4).filter(|p| p[3] > 200).count();
        assert!(coloured > 100_000, "Mk3 livery has {coloured} pixels");
    }
}
