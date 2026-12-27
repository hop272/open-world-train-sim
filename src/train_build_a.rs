//! Detailed builders for the GB Railfreight Class 66, the preserved BR
//! Class 08 shunter and the wrapper for the HST power car builder.

use super::mesh::VehicleColors;
use super::parts::*;
use super::*;

/// GB Railfreight Class 66 (EMD JT42CWR), number 66752.
///
/// Real dimensions: 20.1 m over buffers, 2.65 m wide, 3.90 m high. Co-Co
/// HTCR bogies on 1,435 mm gauge, 1,066 mm wheels, 4.0 m bogie wheelbase and
/// 13.26 m bogie centres. Twin cabs, low short hoods, orange upper body with
/// a deep blue lower band, yellow warning panels and white GBRf lettering.
pub(super) fn build_class66(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.325;
    let end = half - 0.03;
    let bogie_z = 6.63;
    let wheel_r = 0.533;
    let axles = [-2.0, 0.0, 2.0];

    // --- Bogies and underframe ---------------------------------------------
    bogie(
        p, meshes, c, bogie_z, &axles, wheel_r, true, false, car_index, 1, dir,
    );
    bogie(
        p, meshes, c, -bogie_z, &axles, wheel_r, true, false, car_index, 0, dir,
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [2.52, 0.34, l - 0.7],
        [0.0, 1.15, 0.0],
    );
    // Central fuel tank with straps, filler and gauge.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.74, 0.86, 4.3],
        [0.0, 0.78, 0.0],
    );
    for z in [-1.55_f32, 1.55] {
        cub(p, meshes, &c.dark, [1.80, 0.075, 0.13], [0.0, 0.82, z]);
    }
    cyl(
        p,
        meshes,
        &c.steel,
        0.06,
        0.10,
        [0.58, 1.24, 1.20],
        Quat::IDENTITY,
    );
    // Air reservoirs, battery boxes and electrical equipment cases.
    for side in [-1.0_f32, 1.0] {
        cyl(
            p,
            meshes,
            &c.steel,
            0.255,
            1.85,
            [side * 0.94, 0.72, -2.95],
            front_rot(),
        );
        for z in [-3.80_f32, -2.10] {
            cyl(
                p,
                meshes,
                &c.dark,
                0.245,
                0.09,
                [side * 0.94, 0.72, z],
                front_rot(),
            );
        }
        cub(
            p,
            meshes,
            &c.underframe,
            [0.56, 0.64, 1.05],
            [side * 0.95, 0.82, 4.35],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [0.60, 0.055, 1.09],
            [side * 0.95, 1.15, 4.35],
        );
        // Lifting jack pads and pipe runs along the solebar.
        beam(
            p,
            meshes,
            &c.steel,
            0.035,
            Vec3::new(side * 1.20, 0.98, -6.1),
            Vec3::new(side * 1.20, 0.98, 6.1),
        );
        beam(
            p,
            meshes,
            &c.dark,
            0.028,
            Vec3::new(side * 1.15, 0.88, -6.0),
            Vec3::new(side * 1.15, 0.88, 6.0),
        );
        for z in [-4.9_f32, -4.35, 4.35, 4.9] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.30, 0.06, 0.30],
                [side * 1.16, 1.22, z],
            );
        }
        // Sand boxes above each bogie, with sand pipes to the rail.
        for z in [-8.0_f32, -6.65, -5.30, 5.30, 6.65, 8.0] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.36, 0.48, 0.42],
                [side * 1.24, 1.18, z],
            );
            beam(
                p,
                meshes,
                &c.dark,
                0.022,
                Vec3::new(side * 1.18, 0.94, z),
                Vec3::new(side * 0.84, 0.32, z),
            );
        }
    }
    // Main frame cross members and coupler pockets at both ends.
    for z in [-4.2_f32, 4.2] {
        cub(p, meshes, &c.dark, [2.40, 0.20, 0.16], [0.0, 1.05, z]);
    }

    // --- Body shell: lower blue band and orange upper body ---------------
    body_loft(
        p,
        meshes,
        &c.stripe,
        &[
            (-end, 1.19, 1.05, 1.88, 0.05, 0.0),
            (-9.82, 1.27, 1.05, 1.88, 0.05, 0.0),
            (-8.70, half_w, 1.05, 1.88, 0.05, 0.0),
            (8.70, half_w, 1.05, 1.88, 0.05, 0.0),
            (9.82, 1.27, 1.05, 1.88, 0.05, 0.0),
            (end, 1.19, 1.05, 1.88, 0.05, 0.0),
        ],
    );
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (-end, 1.19, 1.86, 2.42, 0.12, 0.03),
            (-9.72, 1.25, 1.86, 2.57, 0.16, 0.05),
            (-8.94, 1.28, 1.86, 2.64, 0.18, 0.06),
            (-8.78, half_w, 1.86, 2.66, 0.18, 0.06),
            (-8.70, half_w, 1.86, 3.56, 0.30, 0.12),
            (-8.56, half_w, 1.86, 3.72, 0.32, 0.14),
            (-6.78, half_w, 1.86, 3.72, 0.32, 0.14),
            (-6.64, half_w, 1.86, 3.58, 0.30, 0.13),
            (-6.48, half_w, 1.86, 3.56, 0.30, 0.13),
            (6.48, half_w, 1.86, 3.56, 0.30, 0.13),
            (6.64, half_w, 1.86, 3.58, 0.30, 0.13),
            (6.78, half_w, 1.86, 3.72, 0.32, 0.14),
            (8.56, half_w, 1.86, 3.72, 0.32, 0.14),
            (8.70, half_w, 1.86, 3.56, 0.30, 0.12),
            (8.78, half_w, 1.86, 2.66, 0.18, 0.06),
            (8.94, 1.28, 1.86, 2.64, 0.18, 0.06),
            (9.72, 1.25, 1.86, 2.57, 0.16, 0.05),
            (end, 1.19, 1.86, 2.42, 0.12, 0.03),
        ],
    );
    // Roof caps over the long hood and over each cab.
    roof_cap(
        p,
        meshes,
        &c.roof,
        &[
            (-6.55, half_w, 3.44, 3.56, 0.30, 0.13),
            (6.55, half_w, 3.44, 3.56, 0.30, 0.13),
        ],
    );
    for e in [-1.0_f32, 1.0] {
        let (a, b) = if e < 0.0 {
            (-8.56, -6.74)
        } else {
            (6.74, 8.56)
        };
        roof_cap(
            p,
            meshes,
            &c.roof,
            &[
                (a, half_w, 3.60, 3.72, 0.32, 0.14),
                (b, half_w, 3.60, 3.72, 0.32, 0.14),
            ],
        );
    }
    // Thin white and yellow lining between the blue and orange.
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.010);
        cub(p, meshes, &c.band, [0.022, 0.070, 19.1], [x, 1.905, 0.0]);
        cub(
            p,
            meshes,
            &c.accent,
            [0.024, 0.040, 19.1],
            [x + side * 0.001, 1.970, 0.0],
        );
    }

    // --- Sides: grilles, doors, glazing, handrails and lettering ----------
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.012);
        // Dynamic-brake and radiator grilles along the long hood.
        for (z, w, h) in [
            (-5.25_f32, 1.15, 1.24),
            (-2.95, 1.25, 1.24),
            (-0.55, 1.25, 1.24),
            (1.75, 1.25, 1.24),
            (4.25, 1.15, 1.24),
        ] {
            side_grille(p, meshes, c, side, half_w, 2.93, z, w, h, 9);
        }
        // Access doors and panel seams on the hood side.
        for z in [-6.25_f32, -3.95, -1.65, 0.65, 3.05, 5.25] {
            cub(p, meshes, &c.dark, [0.028, 1.38, 0.042], [x, 2.78, z]);
        }
        for z in [-6.1_f32, -4.8, -2.2, 0.8, 3.2, 4.7, 5.9] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.036, 0.10, 0.03],
                [x + side * 0.010, 2.25, z],
            );
        }
        // Cab door near the back of each cab, with handrails and step.
        for e in [-1.0_f32, 1.0] {
            let dz = e * 7.02;
            side_door(
                p,
                meshes,
                c,
                side,
                half_w,
                dz,
                1.20,
                3.46,
                &c.body,
                Some(3.10),
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.036, 0.18, 0.05],
                [x + side * 0.014, 2.42, dz - e * 0.31],
            );
            handrail(
                p,
                meshes,
                c,
                side * (half_w + 0.055),
                1.55,
                3.36,
                dz - 0.54,
                0.043,
            );
            handrail(
                p,
                meshes,
                c,
                side * (half_w + 0.055),
                1.55,
                3.36,
                dz + 0.54,
                0.043,
            );
            // Footstep under the cab door.
            cub(
                p,
                meshes,
                &c.steel,
                [0.34, 0.05, 0.80],
                [side * 1.20, 0.64, dz],
            );
            for zz in [dz - 0.32, dz + 0.32] {
                cub(
                    p,
                    meshes,
                    &c.dark,
                    [0.06, 0.36, 0.08],
                    [side * 1.10, 0.84, zz],
                );
            }
            // Cab side glazing, two panes with a central divider.
            let zc = e * 7.86;
            cub(
                p,
                meshes,
                &c.dark,
                [0.045, 0.78, 1.05],
                [side * (half_w + 0.016), 3.16, zc],
            );
            for pane in [-0.24_f32, 0.24] {
                cub(
                    p,
                    meshes,
                    &c.glass,
                    [0.054, 0.68, 0.42],
                    [side * (half_w + 0.026), 3.16, zc + pane],
                );
            }
            cub(
                p,
                meshes,
                &c.dark,
                [0.060, 0.70, 0.050],
                [side * (half_w + 0.032), 3.16, zc],
            );
            // Interior kick plate and grab rail at the cab front corner.
            handrail(
                p,
                meshes,
                c,
                side * (half_w - 0.02),
                2.10,
                3.42,
                e * 8.62,
                0.045,
            );
        }
        // White GBRf lettering on the blue lower band and yellow number.
        if let Some(lettering) = c.side_lettering.as_ref() {
            decal_quad(
                p,
                meshes,
                lettering,
                5.7,
                0.60,
                [side * (half_w + 0.019), 1.44, -1.95],
                [side, 0.0, 0.0],
            );
        }
        if let Some(sub) = c.side_subtitle.as_ref() {
            decal_quad(
                p,
                meshes,
                sub,
                2.5,
                0.22,
                [side * (half_w + 0.020), 1.44, 2.30],
                [side, 0.0, 0.0],
            );
        }
        if let Some(number) = c.side_number.as_ref() {
            for e in [-1.0_f32, 1.0] {
                decal_quad(
                    p,
                    meshes,
                    number,
                    1.20,
                    0.40,
                    [side * (half_w + 0.022), 2.45, e * 7.84],
                    [side, 0.0, 0.0],
                );
            }
        }
    }

    // --- Ends: warning panels, windscreens, lights, rails, buffers --------
    for e in [-1.0_f32, 1.0] {
        let zf = e * (half - 0.015);
        let zcab = e * 8.74;
        // Yellow warning panel on the low nose and below the cab screen.
        cub(p, meshes, &c.accent, [2.34, 1.06, 0.075], [0.0, 1.96, zf]);
        cub(p, meshes, &c.accent, [2.34, 0.58, 0.07], [0.0, 2.61, zcab]);
        // Black windscreen surround with two glass panes and a centre pillar.
        cub(
            p,
            meshes,
            &c.dark,
            [2.16, 0.80, 0.07],
            [0.0, 3.24, zcab + e * 0.004],
        );
        for sx in [-0.53_f32, 0.53] {
            cub(
                p,
                meshes,
                &c.glass,
                [0.94, 0.67, 0.055],
                [sx, 3.24, zcab + e * 0.045],
            );
        }
        cub(
            p,
            meshes,
            &c.body,
            [0.11, 0.80, 0.10],
            [0.0, 3.24, zcab + e * 0.03],
        );
        // Sun visor above the screen.
        cub(
            p,
            meshes,
            &c.dark,
            [2.26, 0.055, 0.26],
            [0.0, 3.69, zcab + e * 0.11],
        );
        // Wipers.
        for sx in [-0.53_f32, 0.53] {
            beam(
                p,
                meshes,
                &c.dark,
                0.014,
                Vec3::new(sx - 0.28, 2.94, zcab + e * 0.085),
                Vec3::new(sx + 0.18, 2.81, zcab + e * 0.075),
            );
        }
        // Upper headlight cluster on the cab roof edge, plus centre marker.
        for sx in [-0.72_f32, 0.72] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.34, 0.16, 0.14],
                [sx, 3.735, zcab + e * 0.05],
            );
            for dx in [-0.075_f32, 0.075] {
                cub(
                    p,
                    meshes,
                    &c.lamp,
                    [0.12, 0.09, 0.04],
                    [sx + dx, 3.735, zcab + e * 0.125],
                );
            }
        }
        cub(
            p,
            meshes,
            &c.dark,
            [0.22, 0.13, 0.13],
            [0.0, 3.735, zcab + e * 0.04],
        );
        cub(
            p,
            meshes,
            &c.lamp,
            [0.13, 0.075, 0.04],
            [0.0, 3.735, zcab + e * 0.11],
        );
        // Lower marker and tail lights in the yellow nose.
        for sx in [-0.92_f32, 0.92] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.30, 0.22, 0.10],
                [sx, 2.12, e * (half + 0.03)],
            );
            cub(
                p,
                meshes,
                &c.lamp,
                [0.15, 0.105, 0.04],
                [sx - 0.055, 2.12, e * (half + 0.086)],
            );
            cub(
                p,
                meshes,
                &c.tail,
                [0.085, 0.105, 0.04],
                [sx + 0.075, 2.12, e * (half + 0.086)],
            );
        }
        // Number plate on the nose.
        cub(
            p,
            meshes,
            &c.white,
            [0.74, 0.23, 0.035],
            [0.0, 2.38, e * (half + 0.032)],
        );
        if let Some(number) = c.front_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                0.70,
                0.20,
                [0.0, 2.38, e * (half + 0.052)],
                [0.0, 0.0, e],
            );
        }
        // Front handrails, two pairs each side.
        for sx in [-1.19_f32, -1.00, 1.00, 1.19] {
            beam(
                p,
                meshes,
                &c.steel,
                0.021,
                Vec3::new(sx, 1.44, e * (half - 0.03)),
                Vec3::new(sx, 3.46, e * (half - 0.03)),
            );
            for y in [1.44_f32, 2.42, 3.46] {
                beam(
                    p,
                    meshes,
                    &c.steel,
                    0.018,
                    Vec3::new(sx, y, e * (half - 0.03)),
                    Vec3::new(sx, y, e * (half - 0.12)),
                );
            }
        }
        // Step edges below the buffer beam and the buffers, coupling and hoses.
        cub(
            p,
            meshes,
            &c.steel,
            [1.60, 0.055, 0.34],
            [0.0, 1.22, e * (half - 0.10)],
        );
        buffer_beam(p, meshes, c, l, e, true, true, true, true);
        // Horns and antennas on the cab roof.
        for sx in [-0.34_f32, 0.34] {
            cyl(
                p,
                meshes,
                &c.steel,
                0.052,
                0.58,
                [sx, 3.93, e * (half - 1.62)],
                Quat::from_rotation_x(e * 0.20),
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.16, 0.09, 0.26],
                [sx, 3.80, e * (half - 1.62)],
            );
        }
        cyl(
            p,
            meshes,
            &c.steel,
            0.015,
            0.62,
            [0.44, 4.12, e * (half - 1.25)],
            Quat::IDENTITY,
        );
    }

    // --- Roof equipment ----------------------------------------------------
    // Exhaust silencer and twin ports.
    roof_unit(
        p,
        meshes,
        &c.underframe,
        0.0,
        3.74,
        -3.30,
        [0.74, 0.20, 1.14],
    );
    for sx in [-0.19_f32, 0.19] {
        cyl(
            p,
            meshes,
            &c.dark,
            0.134,
            0.20,
            [sx, 3.90, -3.30],
            Quat::IDENTITY,
        );
        ring(
            p,
            meshes,
            &c.dark,
            0.100,
            0.180,
            Vec3::new(sx, 3.98, -3.30),
            Quat::IDENTITY,
        );
    }
    // Cooling group: three fans in a raised roof panel.
    cub(p, meshes, &c.roof, [1.94, 0.06, 4.4], [0.0, 3.745, 0.75]);
    for (z, r) in [(2.35_f32, 0.54), (0.95, 0.54), (-0.55, 0.46)] {
        roof_fan(p, meshes, c, 0.0, 3.76, z, r);
    }
    // Dynamic brake hatch, lifting points and roof seams.
    for z in [-5.3_f32, 3.55, 5.35] {
        cub(p, meshes, &c.steel, [1.34, 0.05, 1.10], [0.0, 3.74, z]);
        cub(
            p,
            meshes,
            &c.dark,
            [1.42, 0.040, 0.055],
            [0.0, 3.755, z + 0.55],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.42, 0.040, 0.055],
            [0.0, 3.755, z - 0.55],
        );
    }
    for sx in [-0.70_f32, 0.70] {
        for z in [-5.8_f32, -4.2, 3.2, 4.6, 5.9] {
            cub(p, meshes, &c.steel, [0.10, 0.06, 0.18], [sx, 3.745, z]);
        }
    }
}

/// Class 43 HST power car, BR InterCity Swallow livery. The detailed
/// builder lives in `hst_power_car.rs`.
pub(super) fn build_power_car(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    super::hst_power_car::build_power_car(p, meshes, c, l, dir, car_index);
}

/// Preserved BR Class 08 shunter (08 627): compact 0-6-0 diesel with outside
/// frames, three coupled axles, a long low bonnet and a single cab.
///
/// Real dimensions: 8.9 m long, 2.59 m wide, 3.87 m high, 1.372 m driving
/// wheels on a 3.505 m wheelbase and 1,435 mm gauge. BR green body with
/// yellow warning panels and cream "British Railways" lettering.
pub(super) fn build_shunter(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.295;
    let wheel_r = 0.686;
    let axles = [-1.7526, 0.0, 1.7526];
    // Single three-axle bogie (outside frames on the real shunter).
    bogie(
        p, meshes, c, 0.0, &axles, wheel_r, false, false, car_index, 0, dir,
    );

    // Running plate with valance and buffer beams.
    cub(
        p,
        meshes,
        &c.underframe,
        [2.54, 0.13, l - 0.36],
        [0.0, 1.42, 0.0],
    );
    cub(p, meshes, &c.dark, [2.56, 0.10, l - 0.50], [0.0, 1.34, 0.0]);
    for side in [-1.0_f32, 1.0] {
        // Outside frames, horn guides and leaf springs around the wheels.
        for z in axles {
            cub(
                p,
                meshes,
                &c.dark,
                [0.10, 0.74, 0.52],
                [side * 1.11, wheel_r, z],
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.12, 0.30, 0.18],
                [side * 1.11, wheel_r + 0.04, z],
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.12, 0.28, 0.16],
                [side * 1.11, wheel_r - 0.34, z],
            );
            // Axle box and spring hanger outside the wheel.
            cub(
                p,
                meshes,
                &c.underframe,
                [0.20, 0.26, 0.34],
                [side * 1.23, wheel_r, z],
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.16, 0.08, 0.20],
                [side * 1.30, wheel_r, z],
            );
        }
        // Coupling rods linking the three crank pins on each side.
        for z0 in [-1.7526_f32, 0.0] {
            let z1 = if z0 < 0.0 { 0.0 } else { 1.7526 };
            let y = wheel_r - 0.16;
            let x = side * 1.315;
            cub(
                p,
                meshes,
                &c.steel,
                [0.055, 0.10, (z1 - z0) + 0.22],
                [x, y, (z0 + z1) * 0.5],
            );
            for z in [z0, z1] {
                cyl(
                    p,
                    meshes,
                    &c.steel,
                    0.070,
                    0.075,
                    [x + side * 0.015, y, z],
                    side_rot(),
                );
                cyl(
                    p,
                    meshes,
                    &c.dark,
                    0.040,
                    0.085,
                    [x + side * 0.055, y, z],
                    side_rot(),
                );
            }
        }
        // Leaf springs and damper links along the outside frame.
        for z0 in [-1.7526_f32, 0.0] {
            let zc = z0 + 0.8763;
            cub(
                p,
                meshes,
                &c.steel,
                [0.085, 0.055, 1.55],
                [side * 1.22, wheel_r + 0.42, zc],
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.070, 0.045, 1.35],
                [side * 1.23, wheel_r + 0.46, zc],
            );
            for z in [zc - 0.72, zc + 0.72] {
                cub(
                    p,
                    meshes,
                    &c.dark,
                    [0.08, 0.42, 0.06],
                    [side * 1.21, wheel_r + 0.24, z],
                );
            }
        }
        // Footplate step boards and handrails beside the bonnet.
        for z in [-3.35_f32, -2.25, -1.15, -0.05, 1.05] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.28, 0.045, 0.72],
                [side * 1.24, 0.94, z],
            );
            for zz in [z - 0.28, z + 0.28] {
                cub(
                    p,
                    meshes,
                    &c.dark,
                    [0.055, 0.40, 0.06],
                    [side * 1.14, 1.14, zz],
                );
            }
            handrail(p, meshes, c, side * 1.13, 1.60, 2.92, z, 0.037);
        }
    }

    // --- Bonnet: long low engine hood ahead of the cab --------------------
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (-4.30, 0.88, 1.48, 2.54, 0.28, 0.12),
            (-4.10, 0.95, 1.48, 2.68, 0.30, 0.13),
            (-3.20, 0.98, 1.48, 2.74, 0.32, 0.14),
            (1.58, 0.98, 1.48, 2.74, 0.32, 0.14),
            (1.74, 0.98, 1.48, 2.68, 0.30, 0.12),
        ],
    );
    roof_cap(
        p,
        meshes,
        &c.roof,
        &[
            (-4.05, 0.95, 2.60, 2.68, 0.30, 0.13),
            (-3.15, 0.98, 2.62, 2.74, 0.32, 0.14),
            (1.55, 0.98, 2.62, 2.74, 0.32, 0.14),
        ],
    );
    // Bonnet side louvres, access panels, hinges and catches.
    for side in [-1.0_f32, 1.0] {
        let x = side * 0.985;
        for z in [-3.42_f32, -2.22, -1.02, 0.18, 1.08] {
            side_grille(p, meshes, c, side, 0.975, 2.10, z, 0.86, 0.58, 6);
            cub(
                p,
                meshes,
                &c.dark,
                [0.035, 0.70, 0.035],
                [x + side * 0.004, 2.12, z + 0.56],
            );
            for yy in [1.90_f32, 2.30] {
                cub(
                    p,
                    meshes,
                    &c.steel,
                    [0.05, 0.05, 0.10],
                    [x + side * 0.020, yy, z - 0.42],
                );
            }
        }
        // Bonnet top edge seam and lifting handles.
        cub(
            p,
            meshes,
            &c.dark,
            [0.030, 0.04, 5.45],
            [side * 0.80, 2.76, -1.15],
        );
        // Cream "British Railways" lettering on the bonnet side.
        if let Some(lettering) = c.side_lettering.as_ref() {
            decal_quad(
                p,
                meshes,
                lettering,
                3.3,
                0.30,
                [side * 1.006, 2.45, -1.55],
                [side, 0.0, 0.0],
            );
        }
        if let Some(sub) = c.side_subtitle.as_ref() {
            decal_quad(
                p,
                meshes,
                sub,
                2.0,
                0.15,
                [side * 1.006, 2.25, -0.15],
                [side, 0.0, 0.0],
            );
        }
    }
    // Bonnet front: radiator grille, lamp irons and yellow warning panel.
    cub(p, meshes, &c.accent, [1.76, 1.03, 0.07], [0.0, 2.02, -4.31]);
    cub(p, meshes, &c.dark, [1.48, 0.86, 0.055], [0.0, 2.03, -4.35]);
    for i in 0..11 {
        let x = -0.66 + i as f32 * 0.132;
        cub(p, meshes, &c.steel, [0.030, 0.80, 0.045], [x, 2.03, -4.385]);
    }
    cub(p, meshes, &c.accent, [1.52, 0.10, 0.10], [0.0, 2.53, -4.36]);
    for sx in [-0.78_f32, 0.78] {
        cub(p, meshes, &c.dark, [0.17, 0.12, 0.08], [sx, 2.20, -4.36]);
        cub(p, meshes, &c.lamp, [0.105, 0.08, 0.035], [sx, 2.20, -4.405]);
    }
    // Number plate high on the bonnet front.
    cub(p, meshes, &c.white, [0.62, 0.19, 0.035], [0.0, 2.56, -4.33]);
    if let Some(number) = c.front_number.as_ref() {
        decal_quad(
            p,
            meshes,
            number,
            0.58,
            0.16,
            [0.0, 2.56, -4.352],
            [0.0, 0.0, -1.0],
        );
    }
    // Exhaust stub, filler cap and roof hatches on the bonnet top.
    cyl(
        p,
        meshes,
        &c.dark,
        0.115,
        0.34,
        [0.0, 2.92, 0.55],
        Quat::IDENTITY,
    );
    ring(
        p,
        meshes,
        &c.dark,
        0.085,
        0.14,
        Vec3::new(0.0, 3.08, 0.55),
        Quat::IDENTITY,
    );
    cyl(
        p,
        meshes,
        &c.steel,
        0.14,
        0.05,
        [0.0, 2.82, -1.40],
        Quat::IDENTITY,
    );
    cub(p, meshes, &c.steel, [0.86, 0.045, 0.78], [0.0, 2.80, -2.55]);
    cub(p, meshes, &c.steel, [0.86, 0.045, 0.78], [0.0, 2.80, -0.45]);
    for sx in [-0.32_f32, 0.32] {
        beam(
            p,
            meshes,
            &c.steel,
            0.020,
            Vec3::new(sx, 2.88, -2.2),
            Vec3::new(sx, 2.88, -2.9),
        );
        beam(
            p,
            meshes,
            &c.steel,
            0.020,
            Vec3::new(sx, 2.88, -0.1),
            Vec3::new(sx, 2.88, -0.8),
        );
    }

    // --- Cab at the rear (+Z canonical end) -------------------------------
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (1.68, half_w, 1.48, 3.50, 0.24, 0.12),
            (1.84, half_w, 1.48, 3.56, 0.26, 0.13),
            (4.05, half_w, 1.48, 3.56, 0.26, 0.13),
            (4.15, half_w - 0.03, 1.48, 3.48, 0.24, 0.11),
        ],
    );
    roof_cap(
        p,
        meshes,
        &c.roof,
        &[
            (1.80, half_w, 3.40, 3.56, 0.26, 0.13),
            (4.08, half_w, 3.40, 3.56, 0.26, 0.13),
        ],
    );
    // Cab roof ventilator and horn.
    cub(p, meshes, &c.steel, [0.62, 0.11, 0.72], [0.0, 3.73, 2.95]);
    for sx in [-0.23_f32, 0.23] {
        cub(p, meshes, &c.dark, [0.18, 0.035, 0.56], [sx, 3.79, 2.95]);
    }
    cyl(
        p,
        meshes,
        &c.steel,
        0.045,
        0.44,
        [0.45, 3.86, 2.20],
        Quat::from_rotation_x(-0.25),
    );
    cub(p, meshes, &c.dark, [0.14, 0.08, 0.22], [0.45, 3.72, 2.20]);
    cyl(
        p,
        meshes,
        &c.steel,
        0.014,
        0.55,
        [-0.48, 3.95, 2.40],
        Quat::IDENTITY,
    );
    // Yellow warning panel on the cab end below the windows.
    cub(p, meshes, &c.accent, [2.50, 1.02, 0.075], [0.0, 2.02, 4.16]);
    cub(p, meshes, &c.accent, [2.50, 0.24, 0.075], [0.0, 2.64, 4.16]);
    // Drop-light and number plate on the cab end.
    cub(p, meshes, &c.white, [0.64, 0.20, 0.035], [0.0, 2.62, 4.20]);
    if let Some(number) = c.side_number.as_ref() {
        decal_quad(
            p,
            meshes,
            number,
            0.58,
            0.16,
            [0.0, 2.62, 4.222],
            [0.0, 0.0, 1.0],
        );
    }
    // Cab front windows on the canopy end.
    cub(p, meshes, &c.dark, [1.94, 0.70, 0.07], [0.0, 3.14, 4.10]);
    for sx in [-0.46_f32, 0.46] {
        cub(p, meshes, &c.glass, [0.80, 0.57, 0.05], [sx, 3.14, 4.145]);
    }
    cub(p, meshes, &c.body, [0.10, 0.68, 0.09], [0.0, 3.14, 4.13]);
    // Cab rear and side windows with BR green frames.
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.012);
        // Cab side window and sliding vent.
        cub(
            p,
            meshes,
            &c.dark,
            [0.045, 0.74, 1.14],
            [side * (half_w + 0.016), 3.10, 2.66],
        );
        for pane in [-0.26_f32, 0.26] {
            cub(
                p,
                meshes,
                &c.glass,
                [0.054, 0.64, 0.46],
                [side * (half_w + 0.026), 3.10, 2.66 + pane],
            );
        }
        cub(
            p,
            meshes,
            &c.dark,
            [0.060, 0.66, 0.050],
            [side * (half_w + 0.032), 3.10, 2.66],
        );
        // Cab door toward the front of the cab.
        side_door(
            p,
            meshes,
            c,
            side,
            half_w,
            3.62,
            1.22,
            3.46,
            &c.body,
            Some(3.11),
        );
        cub(
            p,
            meshes,
            &c.steel,
            [0.04, 0.18, 0.05],
            [x + side * 0.012, 2.48, 3.30],
        );
        handrail(
            p,
            meshes,
            c,
            side * (half_w + 0.055),
            1.55,
            3.36,
            4.02,
            0.042,
        );
        // Yellow running number on the cab side below the window.
        if let Some(number) = c.side_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                1.04,
                0.34,
                [side * (half_w + 0.020), 2.55, 2.62],
                [side, 0.0, 0.0],
            );
        }
    }
    // Lamps on the cab end, handrails, buffers and three-link coupling.
    for sx in [-0.86_f32, 0.86] {
        cub(p, meshes, &c.dark, [0.20, 0.16, 0.08], [sx, 2.16, 4.19]);
        cub(p, meshes, &c.lamp, [0.12, 0.10, 0.035], [sx, 2.16, 4.225]);
        cub(
            p,
            meshes,
            &c.tail,
            [0.07, 0.10, 0.035],
            [sx + 0.10, 2.16, 4.225],
        );
    }
    for sx in [-1.15_f32, -0.92, 0.92, 1.15] {
        beam(
            p,
            meshes,
            &c.steel,
            0.020,
            Vec3::new(sx, 1.46, 4.02),
            Vec3::new(sx, 3.40, 4.02),
        );
        for y in [1.46_f32, 2.42, 3.40] {
            beam(
                p,
                meshes,
                &c.steel,
                0.017,
                Vec3::new(sx, y, 4.02),
                Vec3::new(sx, y, 4.12),
            );
        }
    }
    // Bonnet end buffers and coupling at the -Z end.
    buffer_beam(p, meshes, c, l, -1.0, true, true, true, false);
    // Cab end buffers and coupling at the +Z end.
    buffer_beam(p, meshes, c, l, 1.0, true, true, true, false);
    // Shunter warning horn and air tanks below the running plate.
    cyl(
        p,
        meshes,
        &c.underframe,
        0.22,
        1.20,
        [0.0, 0.86, 1.30],
        front_rot(),
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [1.20, 0.46, 1.55],
        [0.0, 0.92, -1.65],
    );
}
