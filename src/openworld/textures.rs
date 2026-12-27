//! Self-made PBR texture sets for the Open World renderer.
//!
//! No texture image files ship in the repository. Every set (albedo, normal
//! and roughness) is generated at load time by `super::procedural` from our
//! own periodic noise and pattern code, so it tiles and takes little space.
//! A full mip chain is built once in `finish_ow_texture_mips`, and the sampler
//! uses anisotropy so surfaces stay sharp at a grazing angle from the cab.

use bevy::asset::RenderAssetUsages;
use bevy::image::{ImageAddressMode, ImageFilterMode, ImageSampler, ImageSamplerDescriptor};
use bevy::prelude::*;
use bevy::render::render_resource::{Extent3d, TextureDimension, TextureFormat};
use std::collections::HashMap;

/// Every generated PBR set (name = lookup key).
pub const OW_TEXTURE_SETS: [&str; 23] = [
    "grass",
    "meadow",
    "forest",
    "soil",
    "dirt",
    "ballast",
    "ballast_edge",
    "gravel",
    "rock",
    "asphalt",
    "concrete",
    "slate",
    "rooftile",
    "brick",
    "stone",
    "render",
    "metal",
    "steel",
    "rust",
    "wood",
    "bark",
    "sleeper",
    "rail",
];

/// Pixel size of the foliage and grass alpha cards.
pub const CARD_SIZE: u32 = 256;

/// Albedo, normal and roughness handles of one texture set.
#[derive(Clone, Debug)]
pub struct TexSet {
    pub albedo: Handle<Image>,
    pub normal: Handle<Image>,
    pub rough: Handle<Image>,
}

/// All Open World texture handles. Generated once per app run.
#[derive(Resource, Default, Clone)]
pub struct OwTextures {
    pub sets: HashMap<&'static str, TexSet>,
    /// Our own alpha cards for broadleaf, conifer, grass tufts, wildflowers
    /// and waterside reeds.
    pub foliage_broad: Handle<Image>,
    pub foliage_conifer: Handle<Image>,
    pub grass_card: Handle<Image>,
    pub flower_card: Handle<Image>,
    pub reed_card: Handle<Image>,
    /// Our own tileable ripple normal map for water and glass.
    pub water_normal: Handle<Image>,
    /// Every texture that needs a mip chain and anisotropic sampling.
    pub all: Vec<Handle<Image>>,
}

fn add_image(
    images: &mut Assets<Image>,
    data: Vec<u8>,
    size: u32,
    format: TextureFormat,
    repeat: bool,
) -> Handle<Image> {
    let mut image = Image::new(
        Extent3d {
            width: size,
            height: size,
            depth_or_array_layers: 1,
        },
        TextureDimension::D2,
        data,
        format,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    image.sampler = ImageSampler::Descriptor(ow_sampler(repeat));
    images.add(image)
}

impl OwTextures {
    /// Generate every set, card and the water normal map in memory.
    pub fn generate(images: &mut Assets<Image>, water_normal: Handle<Image>) -> Self {
        let mut out = OwTextures::default();
        let mut all = Vec::new();
        for name in OW_TEXTURE_SETS {
            let Some(maps) = super::procedural::generate_set(name) else {
                continue;
            };
            let albedo = add_image(
                images,
                maps.albedo,
                maps.size,
                TextureFormat::Rgba8UnormSrgb,
                true,
            );
            let normal = add_image(
                images,
                maps.normal,
                maps.size,
                TextureFormat::Rgba8Unorm,
                true,
            );
            let rough = add_image(
                images,
                maps.rough,
                maps.size,
                TextureFormat::Rgba8Unorm,
                true,
            );
            all.extend([albedo.clone(), normal.clone(), rough.clone()]);
            out.sets.insert(
                name,
                TexSet {
                    albedo,
                    normal,
                    rough,
                },
            );
        }
        let mut add_card = |images: &mut Assets<Image>, kind: &str| -> Handle<Image> {
            let data = super::procedural::generate_card(kind, CARD_SIZE);
            let h = add_image(
                images,
                data,
                CARD_SIZE,
                TextureFormat::Rgba8UnormSrgb,
                false,
            );
            all.push(h.clone());
            h
        };
        out.foliage_broad = add_card(images, "foliage_broad");
        out.foliage_conifer = add_card(images, "foliage_conifer");
        out.grass_card = add_card(images, "grass_card");
        out.flower_card = add_card(images, "flower_card");
        out.reed_card = add_card(images, "reed_card");
        out.all = all;
        out.water_normal = water_normal;
        out
    }

    pub fn set(&self, name: &str) -> Option<&TexSet> {
        self.sets.get(name)
    }
}

/// Anisotropic, repeat-wrapped linear sampler for world textures.
pub fn ow_sampler(repeat: bool) -> ImageSamplerDescriptor {
    let mut sampler = ImageSamplerDescriptor::linear();
    sampler.address_mode_u = if repeat {
        ImageAddressMode::Repeat
    } else {
        ImageAddressMode::ClampToEdge
    };
    sampler.address_mode_v = sampler.address_mode_u;
    sampler.address_mode_w = sampler.address_mode_u;
    sampler.mag_filter = ImageFilterMode::Linear;
    sampler.min_filter = ImageFilterMode::Linear;
    sampler.mipmap_filter = ImageFilterMode::Linear;
    sampler.anisotropy_clamp = std::env::var("OW_ANISO")
        .ok()
        .and_then(|v| v.parse::<u16>().ok())
        .unwrap_or(16)
        .clamp(1, 16);
    sampler
}

/// Number of mip levels for a square power-of-two texture.
pub fn mip_levels_for(size: u32) -> u32 {
    let mut levels = 1;
    let mut s = size;
    while s > 1 {
        s /= 2;
        levels += 1;
    }
    levels
}

/// Box-filter downsample of one RGBA8 level. Rows are tightly packed.
pub fn downsample_rgba(src: &[u8], w: u32, h: u32) -> (Vec<u8>, u32, u32) {
    let nw = (w / 2).max(1);
    let nh = (h / 2).max(1);
    let mut out = vec![0u8; (nw * nh * 4) as usize];
    let at = |x: u32, y: u32, c: usize| -> u32 {
        let x = x.min(w - 1);
        let y = y.min(h - 1);
        src[((y * w + x) * 4) as usize + c] as u32
    };
    for y in 0..nh {
        for x in 0..nw {
            let (x0, y0) = (x * 2, y * 2);
            for c in 0..4 {
                let sum =
                    at(x0, y0, c) + at(x0 + 1, y0, c) + at(x0, y0 + 1, c) + at(x0 + 1, y0 + 1, c);
                out[((y * nw + x) * 4) as usize + c] = ((sum + 2) / 4) as u8;
            }
        }
    }
    (out, nw, nh)
}

/// Append a full mip chain to RGBA8 pixel data.
pub fn build_mip_chain(top: &[u8], w: u32, h: u32) -> (Vec<u8>, u32) {
    let mut data = top.to_vec();
    let (mut cw, mut ch) = (w, h);
    let mut levels = 1;
    let mut level = top.to_vec();
    while cw > 1 || ch > 1 {
        let (next, nw, nh) = downsample_rgba(&level, cw, ch);
        data.extend_from_slice(&next);
        level = next;
        cw = nw;
        ch = nh;
        levels += 1;
    }
    (data, levels)
}

/// Spread the colour of opaque pixels into the transparent pixels beside
/// them so bilinear filtering does not pull background colour into a leaf edge.
pub fn bleed_transparent_rgb(data: &mut [u8], w: u32, h: u32, passes: usize) {
    let n = (w * h) as usize;
    if data.len() != n * 4 {
        return;
    }
    let mut filled: Vec<bool> = (0..n).map(|i| data[i * 4 + 3] >= 32).collect();
    let mut sum = [0u64; 3];
    let mut count = 0u64;
    for i in 0..n {
        if filled[i] {
            for c in 0..3 {
                sum[c] += data[i * 4 + c] as u64;
            }
            count += 1;
        }
    }
    let mean = [
        (sum[0] / count.max(1)) as u8,
        (sum[1] / count.max(1)) as u8,
        (sum[2] / count.max(1)) as u8,
    ];
    for _ in 0..passes {
        let prev = data.to_vec();
        let prev_filled = filled.clone();
        let mut next = prev_filled.clone();
        for y in 0..h {
            for x in 0..w {
                let i = (y * w + x) as usize;
                if prev_filled[i] {
                    continue;
                }
                let (mut r, mut g, mut b, mut c) = (0u32, 0u32, 0u32, 0u32);
                for (dx, dy) in [(-1i32, 0i32), (1, 0), (0, -1), (0, 1)] {
                    let nx = x as i32 + dx;
                    let ny = y as i32 + dy;
                    if nx < 0 || ny < 0 || nx >= w as i32 || ny >= h as i32 {
                        continue;
                    }
                    let j = (ny as u32 * w + nx as u32) as usize;
                    if prev_filled[j] {
                        r += prev[j * 4] as u32;
                        g += prev[j * 4 + 1] as u32;
                        b += prev[j * 4 + 2] as u32;
                        c += 1;
                    }
                }
                if c > 0 {
                    data[i * 4] = (r / c) as u8;
                    data[i * 4 + 1] = (g / c) as u8;
                    data[i * 4 + 2] = (b / c) as u8;
                    next[i] = true;
                }
            }
        }
        filled = next;
    }
    for i in 0..n {
        if data[i * 4 + 3] < 32 && !filled[i] {
            data[i * 4] = mean[0];
            data[i * 4 + 1] = mean[1];
            data[i * 4 + 2] = mean[2];
        }
    }
}

/// Close tiny gaps between leaf pixels on a foliage card so the crown stays
/// dense at a distance.
pub fn thicken_alpha_card(data: &mut [u8], w: u32, h: u32, passes: usize) {
    let n = (w * h) as usize;
    if data.len() != n * 4 {
        return;
    }
    let mut filled: Vec<bool> = (0..n).map(|i| data[i * 4 + 3] >= 96).collect();
    for _ in 0..passes {
        let prev = data.to_vec();
        let prev_filled = filled.clone();
        let mut added = Vec::new();
        for y in 0..h {
            for x in 0..w {
                let i = (y * w + x) as usize;
                if prev_filled[i] {
                    continue;
                }
                let (mut r, mut g, mut b, mut c) = (0u32, 0u32, 0u32, 0u32);
                for (dx, dy) in [(-1i32, 0i32), (1, 0), (0, -1), (0, 1)] {
                    let nx = x as i32 + dx;
                    let ny = y as i32 + dy;
                    if nx < 0 || ny < 0 || nx >= w as i32 || ny >= h as i32 {
                        continue;
                    }
                    let j = (ny as u32 * w + nx as u32) as usize;
                    if prev_filled[j] {
                        r += prev[j * 4] as u32;
                        g += prev[j * 4 + 1] as u32;
                        b += prev[j * 4 + 2] as u32;
                        c += 1;
                    }
                }
                if c >= 3 {
                    data[i * 4] = (r / c) as u8;
                    data[i * 4 + 1] = (g / c) as u8;
                    data[i * 4 + 2] = (b / c) as u8;
                    data[i * 4 + 3] = 255;
                    added.push(i);
                }
            }
        }
        for i in added {
            filled[i] = true;
        }
    }
}

/// Build the mip chain in place for every generated texture. Bevy re-uploads
/// the asset when it changes.
pub fn finish_ow_texture_mips(
    textures: Res<OwTextures>,
    mut images: ResMut<Assets<Image>>,
    state: Option<Res<State<crate::settings::AppState>>>,
    mut bled: Local<bool>,
    mut trim_next: Local<bool>,
) {
    if *trim_next {
        *trim_next = false;
        super::memory::trim_heap();
    }
    let playing = state.is_some_and(|s| *s.get() == crate::settings::AppState::Playing);
    if !*bled {
        let cards = [
            &textures.foliage_broad,
            &textures.foliage_conifer,
            &textures.grass_card,
            &textures.flower_card,
            &textures.reed_card,
        ];
        let mut ready = 0;
        for (idx, handle) in cards.iter().enumerate() {
            if let Some(mut image) = images.get_mut(*handle) {
                let (w, h) = (image.width(), image.height());
                if let Some(data) = image.data.as_deref_mut() {
                    if data.len() == (w * h * 4) as usize {
                        bleed_transparent_rgb(data, w, h, 4);
                        if idx < 2 {
                            thicken_alpha_card(data, w, h, 2);
                        }
                        ready += 1;
                    }
                }
            }
        }
        if ready == 5 {
            *bled = true;
        }
    }
    if std::env::var_os("OW_NO_MIPS").is_some() {
        return;
    }
    if !*bled {
        return;
    }
    for handle in &textures.all {
        let Some(mut image) = images.get_mut(handle) else {
            continue;
        };
        if image.texture_descriptor.mip_level_count != 1 {
            continue;
        }
        let (w, h) = (image.width(), image.height());
        if w < 2 || h < 2 {
            continue;
        }
        let Some(data) = image.data.as_deref() else {
            continue;
        };
        if data.len() != (w * h * 4) as usize {
            continue;
        }
        let (chain, levels) = build_mip_chain(data, w, h);
        image.data = Some(chain);
        image.texture_descriptor.mip_level_count = levels;
        if let ImageSampler::Descriptor(d) = &mut image.sampler {
            d.mipmap_filter = ImageFilterMode::Linear;
            d.anisotropy_clamp = 16;
        }
    }
    if playing {
        let mut released = false;
        for handle in &textures.all {
            let Some(mut image) = images.get_mut(handle) else {
                continue;
            };
            if image.data.is_some()
                && image.texture_descriptor.mip_level_count > 1
                && image.asset_usage != RenderAssetUsages::RENDER_WORLD
            {
                image.asset_usage = RenderAssetUsages::RENDER_WORLD;
                released = true;
            }
        }
        if released {
            *trim_next = true;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mip_chain_halves_to_one_pixel() {
        for size in [2u32, 8, 64, 512] {
            let top = vec![200u8; (size * size * 4) as usize];
            let (data, levels) = build_mip_chain(&top, size, size);
            assert_eq!(levels, mip_levels_for(size));
            let expected: u32 = (1..=levels)
                .map(|l| {
                    let s = (size >> (l - 1)).max(1);
                    s * s * 4
                })
                .sum();
            assert_eq!(data.len() as u32, expected);
            assert!(
                data.iter().all(|&b| b == 200),
                "box filter keeps flat colour"
            );
        }
    }

    #[test]
    fn all_texture_sets_are_procedural_and_small() {
        assert_eq!(OW_TEXTURE_SETS.len(), 23);
        for name in OW_TEXTURE_SETS {
            assert!(
                super::super::procedural::generate_set(name).is_some(),
                "{name} has a generator"
            );
            let size = super::super::procedural::set_size(name);
            assert!(size == 256 || size == 512, "{name} size {size}");
        }
        // No texture image files are shipped in assets.
        let dir = crate::openworld::asset_file("openworld/textures");
        assert!(
            dir.is_none_or(|d| !d.exists()),
            "third-party texture files must not be shipped"
        );
    }

    #[test]
    fn bleed_fills_transparent_pixels_and_keeps_alpha() {
        let mut data = vec![
            40, 160, 40, 255, 40, 160, 40, 255, 255, 255, 255, 0, 255, 255, 255, 0,
        ];
        bleed_transparent_rgb(&mut data, 4, 1, 4);
        for i in 0..4 {
            assert!(data[i * 4 + 1] > data[i * 4], "pixel {i} is green");
            assert_eq!(data[i * 4 + 3], if i < 2 { 255 } else { 0 });
        }
    }

    #[test]
    fn thicken_alpha_card_closes_a_one_pixel_gap() {
        let mut data = vec![0u8; 3 * 3 * 4];
        for i in [1usize, 3, 5, 7] {
            data[i * 4..i * 4 + 4].copy_from_slice(&[40, 150, 40, 255]);
        }
        thicken_alpha_card(&mut data, 3, 3, 1);
        assert_eq!(data[4 * 4 + 3], 255, "centre gap becomes leaf");
        assert!(data[4 * 4 + 1] > data[4 * 4], "centre takes leaf green");
        assert_eq!(data[0 * 4 + 3], 0, "corner stays open");
    }

    #[test]
    fn sampler_is_anisotropic_and_linear() {
        let s = ow_sampler(true);
        assert_eq!(s.anisotropy_clamp, 16);
        assert_eq!(s.address_mode_u, ImageAddressMode::Repeat);
        let c = ow_sampler(false);
        assert_eq!(c.address_mode_u, ImageAddressMode::ClampToEdge);
    }
}
