// Open World ground: five photo PBR layers (grass, meadow, soil/forest floor,
// rock, gravel) blended by the land-cover weights stored in vertex colour.
// Each layer is sampled at two scales and blended with low-frequency noise so
// the repeat does not show from the cab. Normals are blended in the same
// weights. Lighting, shadows and fog stay with the Bevy PBR pipeline.
import bevy_pbr::render::{
    forward_io::{FragmentOutput, VertexOutput},
    mesh_view_bindings::view,
    pbr_fragment::pbr_input_from_standard_material,
    pbr_functions::{
        alpha_discard, apply_pbr_lighting, main_pass_post_lighting_processing,
        visibility_range_dither,
    },
};

struct GroundParams {
    tile_m: f32,
    normal_strength: f32,
    macro_amt: f32,
    rough_scale: f32,
}

@group(3) @binding(100) var<uniform> params: GroundParams;

@group(3) @binding(101) var t_grass_a: texture_2d<f32>;
@group(3) @binding(102) var s_grass_a: sampler;
@group(3) @binding(103) var t_grass_n: texture_2d<f32>;
@group(3) @binding(104) var s_grass_n: sampler;

@group(3) @binding(105) var t_meadow_a: texture_2d<f32>;
@group(3) @binding(106) var s_meadow_a: sampler;
@group(3) @binding(107) var t_meadow_n: texture_2d<f32>;
@group(3) @binding(108) var s_meadow_n: sampler;

@group(3) @binding(109) var t_soil_a: texture_2d<f32>;
@group(3) @binding(110) var s_soil_a: sampler;
@group(3) @binding(111) var t_soil_n: texture_2d<f32>;
@group(3) @binding(112) var s_soil_n: sampler;

@group(3) @binding(113) var t_rock_a: texture_2d<f32>;
@group(3) @binding(114) var s_rock_a: sampler;
@group(3) @binding(115) var t_rock_n: texture_2d<f32>;
@group(3) @binding(116) var s_rock_n: sampler;

@group(3) @binding(117) var t_gravel_a: texture_2d<f32>;
@group(3) @binding(118) var s_gravel_a: sampler;
@group(3) @binding(119) var t_gravel_n: texture_2d<f32>;
@group(3) @binding(120) var s_gravel_n: sampler;

// Live weather: x = settled snow cover, y = rain wetness, z = fog, w = falling snow.
@group(3) @binding(121) var<uniform> ow_weather: vec4<f32>;

fn hash21(p: vec2<f32>) -> f32 {
    var q = fract(p * vec2<f32>(123.34, 456.21));
    q += dot(q, q + 45.32);
    return fract(q.x * q.y);
}

fn vnoise(p: vec2<f32>) -> f32 {
    let i = floor(p);
    let f = fract(p);
    let u = f * f * (3.0 - 2.0 * f);
    let a = hash21(i);
    let b = hash21(i + vec2<f32>(1.0, 0.0));
    let c = hash21(i + vec2<f32>(0.0, 1.0));
    let d = hash21(i + vec2<f32>(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Height field for the rounded grass tufts sampled near the camera.
fn grass_tuft_height(q: vec2<f32>) -> f32 {
    return vnoise(q * vec2<f32>(18.0, 16.0) + vec2<f32>(2.0, 9.0)) * 0.6
        + vnoise(q * vec2<f32>(46.0, 41.0) + vec2<f32>(8.0, 3.0)) * 0.4;
}

fn grade(alb: vec3<f32>) -> vec3<f32> {
    let l = dot(alb, vec3<f32>(0.299, 0.587, 0.114));
    let c = mix(vec3<f32>(l), alb, 1.05);
    return max(c * (0.95 + (l - 0.25) * 0.7), vec3<f32>(0.0));
}

fn macro_noise(uv: vec2<f32>) -> f32 {
    return vnoise(uv * 0.011) * 0.55 + vnoise(uv * 0.031 + 7.1) * 0.30 + vnoise(uv * 0.11 + 3.7) * 0.15;
}

// Nearest two cells of a jittered field grid, with a soft edge factor.
// Returns (seed1, seed2, edge, 0), where edge is 1 away from the boundary and
// 0 on it, so the shader can blend neighbouring fields instead of drawing a
// hard stripe.
fn field_cells(p: vec2<f32>) -> vec4<f32> {
    let i = floor(p);
    let f = fract(p);
    var best = 8.0;
    var second = 8.0;
    var id1 = vec2<f32>(0.0);
    var id2 = vec2<f32>(0.0);
    for (var y = -1; y <= 1; y++) {
        for (var x = -1; x <= 1; x++) {
            let g = vec2<f32>(f32(x), f32(y));
            let o = vec2<f32>(hash21(i + g), hash21(i + g + vec2<f32>(17.3, 5.1)));
            let d = length(g + o - f);
            if (d < best) {
                second = best;
                id2 = id1;
                best = d;
                id1 = i + g;
            } else if (d < second) {
                second = d;
                id2 = i + g;
            }
        }
    }
    let edge = smoothstep(0.0, 0.16, second - best);
    return vec4<f32>(
        hash21(id1 + vec2<f32>(3.1, 7.7)),
        hash21(id2 + vec2<f32>(3.1, 7.7)),
        edge,
        0.0,
    );
}

// Multiplier on the green ground layers for a seeded field class: 0 none,
// 1 pasture, 2 arable or orchard rows, 3 rough scrub/heath, 4 garden/lawn,
// 5 woodland floor, 6 orchard. Colours stay natural, never neon.
fn field_tint(seed: f32, cls: f32) -> vec3<f32> {
    let a = vnoise(vec2<f32>(seed * 41.0, 1.7));
    let b = vnoise(vec2<f32>(seed * 67.0, 9.2));
    if (cls < 0.5) {
        return vec3<f32>(1.0);
    }
    if (cls < 1.5) {
        // Pasture: deep rich green to warm yellow-green.
        let g0 = vec3<f32>(0.72, 0.92, 0.66);
        let g1 = vec3<f32>(0.93, 0.98, 0.78);
        let g2 = vec3<f32>(1.15, 0.94, 0.60);
        return mix(mix(g0, g1, b), g2, smoothstep(0.30, 0.85, a) * 0.80);
    }
    if (cls < 2.5) {
        // Arable: green crop, pale barley or golden stubble.
        if (a < 0.26) {
            return vec3<f32>(1.0, 1.02, 0.76);
        }
        if (a < 0.56) {
            return vec3<f32>(1.45, 0.92, 1.05);
        }
        return vec3<f32>(1.90, 0.72, 1.90);
    }
    if (cls < 3.5) {
        // Rough scrub, bracken and heather: olive to warm brown-green.
        return mix(vec3<f32>(0.95, 0.82, 0.65), vec3<f32>(1.20, 0.78, 0.64), smoothstep(0.35, 0.8, b));
    }
    if (cls < 4.5) {
        // Gardens and lawns: fresh, slightly varied green.
        return mix(vec3<f32>(0.95, 1.04, 0.78), vec3<f32>(1.25, 1.08, 0.74), b);
    }
    if (cls < 5.5) {
        return vec3<f32>(0.92, 0.88, 0.74);
    }
    // Orchard rows: mid green with a sunny edge.
    return vec3<f32>(1.15, 1.0, 0.72);
}

// Tramlines and fine crop rows, turned per field and faded out with distance
// so they do not alias.
fn crop_rows(world: vec2<f32>, seed: f32, cam_dist: f32) -> f32 {
    let ang = seed * 6.2831853;
    let dir = vec2<f32>(cos(ang), sin(ang));
    let across = dot(world, dir);
    let tram = sin(across * 0.32 + seed * 31.0);
    let fine = sin(across * 5.6 + seed * 19.0);
    let near = 1.0 - smoothstep(16.0, 62.0, cam_dist);
    return 1.0 + tram * 0.055 + fine * 0.10 * near;
}

// Deterministic world-space field patchwork for ground with no mapped field
// class: nearest two soft-edged cells, each pasture or arable. Returns
// (tint rgb, row multiplier).
fn patchwork(world: vec2<f32>, cam_dist: f32) -> vec4<f32> {
    let warp = vec2<f32>(
        vnoise(world * 0.035 + vec2<f32>(3.1, 8.7)),
        vnoise(world * 0.035 + vec2<f32>(11.7, 2.3)),
    ) - 0.5;
    let ce = field_cells(world / 46.0 + warp * 0.34);
    let c1 = select(1.0, 2.0, ce.x > 0.62);
    let c2 = select(1.0, 2.0, ce.y > 0.62);
    let t1 = field_tint(ce.x, c1);
    let t2 = field_tint(ce.y, c2);
    let rgb = mix(mix(t2, t1, 0.5), t1, ce.z);
    var rows = 1.0;
    if (ce.z > 0.25 && c1 > 1.5) {
        rows = crop_rows(world, ce.x, cam_dist);
    }
    return vec4<f32>(rgb, rows);
}

// Mip level from the screen-space UV footprint. Ground photos are 512 px.
// Each layer clamps this to the number of mip levels its texture really has,
// so a texture without a mip chain still samples its base level.
fn uv_lod(uv: vec2<f32>) -> f32 {
    let dx = dpdx(uv) * 512.0;
    let dy = dpdy(uv) * 512.0;
    return log2(max(max(length(dx), length(dy)), 1.0));
}

@fragment
fn fragment(in: VertexOutput, @builtin(front_facing) is_front: bool) -> FragmentOutput {
    var pbr_input = pbr_input_from_standard_material(in, is_front);
    pbr_input.material.base_color = alpha_discard(
        pbr_input.material.flags,
        pbr_input.material.alpha_cutoff,
        pbr_input.material.base_color,
    );
    visibility_range_dither(in.position, in.visibility_range_dither);

    let world = pbr_input.world_position.xz;
    let uv = world / max(params.tile_m, 0.5);

    // Land-cover weights from vertex colour, with gravel as the remainder.
    let c = clamp(in.color, vec4<f32>(0.0), vec4<f32>(1.0));
    var w_grass = c.r;
    var w_meadow = c.g;
    var w_soil = c.b;
    var w_rock = c.a;
    var w_gravel = clamp(1.0 - (w_grass + w_meadow + w_soil + w_rock), 0.0, 1.0);
    // Soil and gravel are the forest-floor and bare-earth layers. Where
    // grass or meadow is clearly the land cover, keep bare earth to a small
    // blend so fields, verges and gardens read as green, not grey earth.
    if (w_grass + w_meadow > 0.45) {
        w_soil *= 0.06;
        w_gravel *= 0.06;
    } else {
        w_soil *= 0.35;
    }
    let w_sum = max(w_grass + w_meadow + w_soil + w_rock + w_gravel, 0.0001);
    w_grass /= w_sum;
    w_meadow /= w_sum;
    w_soil /= w_sum;
    w_rock /= w_sum;
    w_gravel /= w_sum;

    // Break up the straight polygon edges of the land cover with noise.
    let m = macro_noise(world);
    w_grass *= 0.75 + m * 0.5;
    w_meadow *= 0.75 + (1.0 - m) * 0.5;
    w_soil *= 0.8 + vnoise(world * 0.05) * 0.4;
    w_rock *= 0.8 + vnoise(world * 0.07 + 2.0) * 0.4;
    let n_sum = max(w_grass + w_meadow + w_soil + w_rock + w_gravel, 0.0001);
    w_grass /= n_sum;
    w_meadow /= n_sum;
    w_soil /= n_sum;
    w_rock /= n_sum;
    w_gravel /= n_sum;

    var albedo = vec3<f32>(0.0);
    var nrm = vec3<f32>(0.0);
    var rough = 0.0;
    let far_off = vec2<f32>(0.37, 0.19);
    let rot_off = vec2<f32>(0.61, 0.43);

    // Per-layer colour grade: the photo tiles are pale on their own; grass
    // and meadow are pushed toward real greens, soil toward brown earth.
    if (w_grass > 0.002) {
        let luv = uv * 0.90;
        let max_lod = max(f32(textureNumLevels(t_grass_a)) - 1.0, 0.0);
        let lod = clamp(uv_lod(luv), 0.0, max_lod);
        let lod2 = max(lod - 2.0, 0.0);
        let alb = textureSampleLevel(t_grass_a, s_grass_a, luv, 0.0).rgb * 0.62
            + textureSampleLevel(t_grass_a, s_grass_a, luv * 0.237 + far_off, 0.0).rgb * 0.22
            + textureSampleLevel(t_grass_a, s_grass_a, luv * 0.271 + rot_off, 0.0).rgb * 0.16;
        let na = textureSampleLevel(t_grass_n, s_grass_n, luv, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        let nb = textureSampleLevel(t_grass_n, s_grass_n, luv * 0.237 + far_off, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        albedo += alb * vec3<f32>(0.19, 0.45, 0.085) * w_grass;
        nrm += normalize(vec3<f32>((na.xy + nb.xy * 0.6) * params.normal_strength, max(na.z, 0.25))) * w_grass;
        rough += 0.86 * w_grass;
    }
    if (w_meadow > 0.002) {
        let luv = uv * 0.80 + vec2<f32>(0.13, 0.71);
        let max_lod = max(f32(textureNumLevels(t_meadow_a)) - 1.0, 0.0);
        let lod = clamp(uv_lod(luv), 0.0, max_lod);
        let lod2 = max(lod - 2.0, 0.0);
        let alb = textureSampleLevel(t_meadow_a, s_meadow_a, luv, 0.0).rgb * 0.62
            + textureSampleLevel(t_meadow_a, s_meadow_a, luv * 0.237 + far_off, 0.0).rgb * 0.22
            + textureSampleLevel(t_meadow_a, s_meadow_a, luv * 0.271 + rot_off, 0.0).rgb * 0.16;
        let na = textureSampleLevel(t_meadow_n, s_meadow_n, luv, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        let nb = textureSampleLevel(t_meadow_n, s_meadow_n, luv * 0.237 + far_off, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        albedo += alb * vec3<f32>(0.18, 0.43, 0.095) * w_meadow;
        nrm += normalize(vec3<f32>((na.xy + nb.xy * 0.6) * params.normal_strength, max(na.z, 0.25))) * w_meadow;
        rough += 0.88 * w_meadow;
    }
    if (w_soil > 0.002) {
        let luv = uv * 1.15 + vec2<f32>(0.53, 0.27);
        let max_lod = max(f32(textureNumLevels(t_soil_a)) - 1.0, 0.0);
        let lod = clamp(uv_lod(luv), 0.0, max_lod);
        let lod2 = max(lod - 2.0, 0.0);
        let alb = textureSampleLevel(t_soil_a, s_soil_a, luv, 0.0).rgb * 0.62
            + textureSampleLevel(t_soil_a, s_soil_a, luv * 0.237 + far_off, 0.0).rgb * 0.22
            + textureSampleLevel(t_soil_a, s_soil_a, luv * 0.271 + rot_off, 0.0).rgb * 0.16;
        let na = textureSampleLevel(t_soil_n, s_soil_n, luv, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        let nb = textureSampleLevel(t_soil_n, s_soil_n, luv * 0.237 + far_off, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        albedo += alb * vec3<f32>(0.48, 0.37, 0.24) * w_soil;
        nrm += normalize(vec3<f32>((na.xy + nb.xy * 0.6) * params.normal_strength, max(na.z, 0.25))) * w_soil;
        rough += 0.92 * w_soil;
    }
    if (w_rock > 0.002) {
        let luv = uv * 0.72 + vec2<f32>(0.31, 0.83);
        let max_lod = max(f32(textureNumLevels(t_rock_a)) - 1.0, 0.0);
        let lod = clamp(uv_lod(luv), 0.0, max_lod);
        let lod2 = max(lod - 2.0, 0.0);
        let alb = textureSampleLevel(t_rock_a, s_rock_a, luv, 0.0).rgb * 0.62
            + textureSampleLevel(t_rock_a, s_rock_a, luv * 0.237 + far_off, 0.0).rgb * 0.22
            + textureSampleLevel(t_rock_a, s_rock_a, luv * 0.271 + rot_off, 0.0).rgb * 0.16;
        let na = textureSampleLevel(t_rock_n, s_rock_n, luv, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        let nb = textureSampleLevel(t_rock_n, s_rock_n, luv * 0.237 + far_off, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        albedo += alb * vec3<f32>(0.78, 0.77, 0.73) * w_rock;
        nrm += normalize(vec3<f32>((na.xy + nb.xy * 0.6) * params.normal_strength, max(na.z, 0.25))) * w_rock;
        rough += 0.74 * w_rock;
    }
    if (w_gravel > 0.002) {
        let luv = uv * 1.45 + vec2<f32>(0.77, 0.11);
        let max_lod = max(f32(textureNumLevels(t_gravel_a)) - 1.0, 0.0);
        let lod = clamp(uv_lod(luv), 0.0, max_lod);
        let lod2 = max(lod - 2.0, 0.0);
        let alb = textureSampleLevel(t_gravel_a, s_gravel_a, luv, 0.0).rgb * 0.62
            + textureSampleLevel(t_gravel_a, s_gravel_a, luv * 0.237 + far_off, 0.0).rgb * 0.22
            + textureSampleLevel(t_gravel_a, s_gravel_a, luv * 0.271 + rot_off, 0.0).rgb * 0.16;
        let na = textureSampleLevel(t_gravel_n, s_gravel_n, luv, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        let nb = textureSampleLevel(t_gravel_n, s_gravel_n, luv * 0.237 + far_off, 0.0).xyz * 2.0 - vec3<f32>(1.0);
        albedo += alb * vec3<f32>(0.78, 0.75, 0.66) * w_gravel;
        nrm += normalize(vec3<f32>((na.xy + nb.xy * 0.6) * params.normal_strength, max(na.z, 0.25))) * w_gravel;
        rough += 0.82 * w_gravel;
    }

    let cam_dist = length(world - view.world_position.xz);
    let green_frac = clamp(w_grass + w_meadow, 0.0, 1.0);

    // Field patches. Mapped land-use polygons carry a seeded field class in
    // UV0; ground without mapping gets deterministic world-space field cells
    // with soft blended edges, so no place is one flat green carpet.
    var field_rgb = vec3<f32>(1.0);
    var row_mul = 1.0;
    var scrub_amt = 0.0;
    let mapped_field = in.uv.x >= -0.02 && in.uv.x <= 1.02 && in.uv.y > 0.5;
    let mapped_cls = floor(in.uv.y + 0.5);
    if (green_frac > 0.01) {
        if (mapped_field) {
            field_rgb = field_tint(clamp(in.uv.x, 0.0, 1.0), mapped_cls);
            if (mapped_cls > 1.5 && mapped_cls < 2.5) {
                row_mul = crop_rows(world, in.uv.x, cam_dist);
            }
            if (mapped_cls > 2.5 && mapped_cls < 3.5) {
                let sn = vnoise(world * 0.07 + vec2<f32>(23.0, 5.0)) * 0.55
                    + vnoise(world * 0.21 + vec2<f32>(7.0, 13.0)) * 0.45;
                scrub_amt = smoothstep(0.48, 0.78, sn) * 0.62;
            }
            // Even a mapped pasture or garden is never one flat green: mix in
            // a share of the seeded world-space field patchwork.
            if (mapped_cls > 0.5 && mapped_cls < 1.5) {
                let pw = patchwork(world, cam_dist);
                field_rgb = mix(field_rgb, pw.rgb, 0.65);
            } else if (mapped_cls > 3.5 && mapped_cls < 4.5) {
                let pw = patchwork(world, cam_dist);
                field_rgb = mix(field_rgb, pw.rgb, 0.40);
            }
        } else {
            let pw = patchwork(world, cam_dist);
            field_rgb = pw.rgb;
            row_mul = pw.a;
            // Unmapped rough scrub patches, broken up by noise.
            let sn = vnoise(world * 0.05 + vec2<f32>(17.0, 4.0)) * 0.6
                + vnoise(world * 0.14 + vec2<f32>(5.0, 19.0)) * 0.4;
            scrub_amt = smoothstep(0.58, 0.80, sn) * 0.42;
        }
        albedo *= mix(vec3<f32>(1.0), field_rgb, green_frac);
        albedo *= row_mul;
        if (scrub_amt > 0.001) {
            let scrub_col = vec3<f32>(0.25, 0.23, 0.085) * (0.80 + m * 0.55);
            albedo = mix(albedo, scrub_col, scrub_amt * clamp(green_frac * 1.2, 0.0, 1.0));
        }
    }

    albedo = grade(albedo);
    // Large-scale colour variation: fields and verges are never one flat tone.
    let macro2 = vnoise(world * 0.018 + vec2<f32>(31.0, 17.0));
    let tint = 0.66 + m * 0.50 + (macro2 - 0.5) * 0.35;
    albedo *= vec3<f32>(tint * 1.0, tint * 1.03, tint * 0.88);
    // Fine grass-clump variation (centimetre to decimetre patches) so the
    // ground has visible texture near the camera, not one smooth tone.
    let blades = vnoise(world * vec2<f32>(7.3, 6.1)) * 0.6
        + vnoise(world * vec2<f32>(21.0, 18.0) + vec2<f32>(4.0, 9.0)) * 0.4;
    albedo *= 0.78 + blades * 0.44;
    rough += (macro2 - 0.5) * 0.08 + scrub_amt * 0.05;
    // Near-camera grass clumps: tuft-sized colour patches fade out well
    // before they could shimmer on distant fields.
    let clump_n = 1.0 - smoothstep(9.0, 40.0, cam_dist);
    let clump_d = vnoise(world * vec2<f32>(13.0, 11.5) + vec2<f32>(5.0, 2.0)) * 0.6
        + vnoise(world * vec2<f32>(34.0, 29.0) + vec2<f32>(1.0, 7.0)) * 0.4;
    albedo *= 1.0 + (clump_d - 0.5) * 0.55 * green_frac * clump_n;
    rough += (clump_d - 0.5) * 0.10 * clump_n;

    // Close-range detail: worn earth patches, small stones and pebbles, and
    // micro height variation so the verge and ballast shoulder are not smooth
    // plastic. All of it fades out before it can shimmer.
    let near = 1.0 - smoothstep(18.0, 68.0, cam_dist);
    let very_near = 1.0 - smoothstep(5.0, 25.0, cam_dist);
    var bump_n = vec2<f32>(0.0);
    if (near > 0.01) {
        let worn_n = vnoise(world * 0.21 + vec2<f32>(7.0, 3.0)) * 0.6
            + vnoise(world * 0.57 + vec2<f32>(1.0, 9.0)) * 0.4;
        let worn = smoothstep(0.60, 0.82, worn_n) * near
            * clamp(green_frac * 0.8 + w_soil * 2.2, 0.0, 1.0);
        let worn_col = vec3<f32>(0.31, 0.26, 0.17) * (0.8 + worn_n * 0.4);
        albedo = mix(albedo, worn_col, worn * 0.50);
    }
    if (very_near > 0.01) {
        let loose = clamp(0.22 + 0.78 * (w_gravel + w_soil), 0.0, 1.0);
        // Larger pale stones in a 0.62 m scatter grid.
        let sp = world / 0.62;
        let ci = floor(sp);
        let cf = fract(sp);
        let rnd = hash21(ci);
        if (rnd > 0.72) {
            let centre = vec2<f32>(0.2 + 0.6 * hash21(ci + vec2<f32>(5.1, 2.3)), 0.2 + 0.6 * hash21(ci + vec2<f32>(9.7, 4.1)));
            let rad = 0.10 + 0.16 * hash21(ci + vec2<f32>(13.0, 3.0));
            let dv = cf - centre;
            let stone = smoothstep(rad, rad * 0.55, length(dv));
            let sc = vec3<f32>(0.43, 0.41, 0.37) * (0.72 + 0.5 * hash21(ci + vec2<f32>(1.0, 8.0)));
            albedo = mix(albedo, sc, stone * very_near * loose * 0.72);
            bump_n += dv * stone * 0.7;
        }
        // Fine pebbles on the ballast shoulder and bare earth.
        let sp2 = world / 0.31 + vec2<f32>(4.7, 1.9);
        let cj = floor(sp2);
        let fj = fract(sp2);
        let rj = hash21(cj + vec2<f32>(8.0, 3.0));
        let bare = smoothstep(0.30, 0.65, w_gravel + w_soil);
        if (rj > 0.78 && bare > 0.01) {
            let rad2 = 0.08 + 0.12 * hash21(cj + vec2<f32>(2.0, 6.0));
            let dv2 = fj - vec2<f32>(0.5);
            let peb = smoothstep(rad2, rad2 * 0.4, length(dv2));
            let pc = vec3<f32>(0.41, 0.39, 0.35) * (0.78 + 0.5 * rj);
            albedo = mix(albedo, pc, peb * very_near * bare * 0.68);
            bump_n += dv2 * peb * 0.9;
        }
        // Small lumps and hollows on the surface, strongest on loose ground.
        let e = 0.07;
        let h0 = vnoise(world * vec2<f32>(2.6, 2.3));
        let hx = vnoise((world + vec2<f32>(e, 0.0)) * vec2<f32>(2.6, 2.3));
        let hz = vnoise((world + vec2<f32>(0.0, e)) * vec2<f32>(2.6, 2.3));
        let micro = vec2<f32>(hx - h0, hz - h0) / e;
        let lump = very_near * (0.12 + 0.55 * w_gravel + 0.35 * w_soil + 0.10 * green_frac);
        bump_n += micro * 0.035 * lump;
        // Rounded grass tufts catch the light up close.
        let ge = 0.045;
        let gh0 = grass_tuft_height(world);
        let gtx = (grass_tuft_height(world + vec2<f32>(ge, 0.0)) - gh0) / ge;
        let gtz = (grass_tuft_height(world + vec2<f32>(0.0, ge)) - gh0) / ge;
        bump_n += vec2<f32>(gtx, gtz) * 0.030 * very_near * green_frac;
    }

    // Settled snow: patchy at first, full cover when snow_cover is high.
    let snow = clamp(ow_weather.x, 0.0, 1.0);
    if (snow > 0.002) {
        let patchy = (m - 0.5) * 0.55 + vnoise(world * 0.045 + 9.3) * 0.35 - 0.12;
        let sn = clamp(snow * 1.35 + patchy, 0.0, 1.0);
        let snow_col = vec3<f32>(0.88, 0.91, 0.96) * (0.86 + m * 0.22);
        albedo = mix(albedo, snow_col, sn);
        rough = mix(rough, 0.92, sn);
    }
    // Rain wetness darkens the ground and makes it glossier.
    let wet = clamp(ow_weather.y, 0.0, 1.0) * (1.0 - snow);
    if (wet > 0.002) {
        albedo *= mix(1.0, 0.66, wet);
        rough = mix(rough, 0.78, wet * 0.45);
    }

    pbr_input.material.base_color = vec4<f32>(albedo, 1.0);
    pbr_input.material.perceptual_roughness = clamp(rough * params.rough_scale, 0.35, 1.0);

    // Perturb the shading normal with the blended tangent-space normal.
    let n_world = normalize(pbr_input.world_normal);
    let t1 = normalize(cross(n_world, vec3<f32>(0.0, 0.0, 1.0)));
    let t2 = cross(n_world, t1);
    let n_tan = normalize(nrm + vec3<f32>(clamp(bump_n.x, -0.9, 0.9), clamp(bump_n.y, -0.9, 0.9), 0.0001));
    let perturbed = normalize(t1 * n_tan.x + t2 * n_tan.y + n_world * max(n_tan.z, 0.2));
    pbr_input.N = normalize(mix(n_world, perturbed, 0.75));

    var out: FragmentOutput;
    out.color = apply_pbr_lighting(pbr_input);
    out.color = main_pass_post_lighting_processing(pbr_input, out.color);
    return out;
}
