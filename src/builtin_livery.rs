//! Procedural livery lettering and number plates for the rebuilt built-in
//! trains (Class 66, Class 158, Class 390, Class 08 and the HOA hopper).
//!
//! All textures are generated in code with our own stroke font from
//! `hst_livery`. No third-party artwork is used. Transparent decals keep the
//! painted body material underneath, so the lettering sits flush on the shell
//! like a real painted or vinyl logo.

use bevy::{
    asset::RenderAssetUsages,
    prelude::*,
    render::render_resource::{Extent3d, TextureDimension, TextureFormat},
};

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

fn fill_rect(
    pixels: &mut [u8],
    width: usize,
    height: usize,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    rgb: [u8; 3],
    alpha: f32,
) {
    let xa = x0.floor().max(0.0) as usize;
    let xb = (x1.ceil().min(width as f32)) as usize;
    let ya = y0.floor().max(0.0) as usize;
    let yb = (y1.ceil().min(height as f32)) as usize;
    for y in ya..yb {
        for x in xa..xb {
            let i = (y * width + x) * 4;
            let a = alpha.clamp(0.0, 1.0);
            let dst_a = pixels[i + 3] as f32 / 255.0;
            let out_a = a + dst_a * (1.0 - a);
            if out_a <= 1e-5 {
                continue;
            }
            for k in 0..3 {
                let out = (rgb[k] as f32 * a + pixels[i + k] as f32 * dst_a * (1.0 - a)) / out_a;
                pixels[i + k] = out.clamp(0.0, 255.0) as u8;
            }
            pixels[i + 3] = (out_a * 255.0) as u8;
        }
    }
}

fn rounded_plate(pixels: &mut [u8], width: usize, height: usize, rgb: [u8; 3]) {
    let margin = (height as f32 * 0.05).max(2.0);
    fill_rect(
        pixels,
        width,
        height,
        margin,
        margin,
        width as f32 - margin,
        height as f32 - margin,
        rgb,
        1.0,
    );
}

fn fit_text(
    pixels: &mut [u8],
    width: usize,
    height: usize,
    text: &str,
    rgb: [u8; 3],
    shear: f32,
    pad_x: f32,
    pad_y: f32,
) {
    let mut total = 0.0f32;
    for c in text.chars() {
        total += super::hst_livery::glyph_advance(c);
    }
    let avail_w = (width as f32 - pad_x * 2.0).max(10.0);
    let avail_h = (height as f32 - pad_y * 2.0).max(8.0);
    let cap =
        (avail_w / (total + shear * text.chars().count() as f32).max(0.1)).min(avail_h * 0.86);
    let text_w = (total + shear * text.chars().count() as f32) * cap;
    let x0 = (width as f32 - text_w) * 0.5;
    let baseline = height as f32 * 0.5 + cap * 0.5;
    let thickness = (cap * 0.11).clamp(3.0, 14.0);
    // Soft drop shadow for readability on both light and dark body colours.
    if shear.abs() > 0.01 {
        super::hst_livery::draw_stroke_text(
            pixels,
            width,
            height,
            text,
            x0 + 2.0,
            baseline + 2.0,
            cap,
            thickness,
            shear,
            [8, 10, 12],
            0.45,
        );
        super::hst_livery::draw_stroke_text(
            pixels, width, height, text, x0, baseline, cap, thickness, shear, rgb, 1.0,
        );
    } else {
        // Sheared text keeps the italic transport look; unsheared uses auto.
        super::hst_livery::draw_text_auto(
            pixels, width, height, text, x0, baseline, cap, thickness, rgb, 1.0,
        );
    }
}

/// Main side lettering in the livery colour, transparent background.
pub(super) fn lettering_image(text: &str, rgb: [u8; 3], shear: f32) -> Image {
    let width = 1024usize;
    let height = 256usize;
    let mut pixels = vec![0u8; width * height * 4];
    fit_text(&mut pixels, width, height, text, rgb, shear, 28.0, 26.0);
    rgba_image(width as u32, height as u32, pixels)
}

/// Running number / unit number in large figures, transparent background.
pub(super) fn number_image(text: &str, rgb: [u8; 3]) -> Image {
    let width = 512usize;
    let height = 192usize;
    let mut pixels = vec![0u8; width * height * 4];
    fit_text(&mut pixels, width, height, text, rgb, 0.0, 30.0, 24.0);
    rgba_image(width as u32, height as u32, pixels)
}

/// Small lettering such as a class name or depot allocation.
pub(super) fn small_text_image(text: &str, rgb: [u8; 3]) -> Image {
    let width = 512usize;
    let height = 96usize;
    let mut pixels = vec![0u8; width * height * 4];
    fit_text(&mut pixels, width, height, text, rgb, 0.0, 18.0, 14.0);
    rgba_image(width as u32, height as u32, pixels)
}

/// Number plate with a coloured background and contrasting digits.
pub(super) fn number_plate_image(text: &str, bg: [u8; 3], fg: [u8; 3]) -> Image {
    let width = 384usize;
    let height = 128usize;
    let mut pixels = vec![0u8; width * height * 4];
    rounded_plate(&mut pixels, width, height, bg);
    fit_text(&mut pixels, width, height, text, fg, 0.0, 34.0, 24.0);
    rgba_image(width as u32, height as u32, pixels)
}

/// Wagon data panel: white on black, with a heading and two data lines.
pub(super) fn data_panel_image(heading: &str, number: &str) -> Image {
    let width = 512usize;
    let height = 320usize;
    let mut pixels = vec![0u8; width * height * 4];
    rounded_plate(&mut pixels, width, height, [22, 22, 22]);
    fill_rect(
        &mut pixels,
        width,
        height,
        26.0,
        26.0,
        width as f32 - 26.0,
        30.0,
        [220, 220, 212],
        1.0,
    );
    fit_text(
        &mut pixels,
        width,
        height,
        heading,
        [232, 232, 224],
        0.0,
        32.0,
        160.0,
    );
    // Cover only the lower half with the number line.
    let mut lower = vec![0u8; width * 110 * 4];
    fit_text(
        &mut lower,
        width,
        110,
        number,
        [232, 232, 224],
        0.0,
        26.0,
        18.0,
    );
    for y in 0..110 {
        for x in 0..width {
            let s = (y * width + x) * 4;
            let d = ((150 + y) * width + x) * 4;
            let a = lower[s + 3] as f32 / 255.0;
            if a > 0.0 {
                for k in 0..3 {
                    pixels[d + k] =
                        (lower[s + k] as f32 * a + pixels[d + k] as f32 * (1.0 - a)) as u8;
                }
                pixels[d + 3] = 255;
            }
        }
    }
    rgba_image(width as u32, height as u32, pixels)
}

/// Coloured band with small cream lettering, used for data and warning strips.
pub(super) fn strip_text_image(text: &str, bg: [u8; 3], fg: [u8; 3]) -> Image {
    let width = 768usize;
    let height = 112usize;
    let mut pixels = vec![0u8; width * height * 4];
    rounded_plate(&mut pixels, width, height, bg);
    fit_text(&mut pixels, width, height, text, fg, 0.0, 26.0, 18.0);
    rgba_image(width as u32, height as u32, pixels)
}
