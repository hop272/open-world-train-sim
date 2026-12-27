//! Rebuilt 1:1 models for the Northern Class 158, the Avanti West Coast
//! Class 390 Pendolino and the HOA aggregate hopper.
//!
//! These builders replace the earlier stand-in shapes with the real body
//! profiles, true dimensions, detailed bogies, underframe equipment, roof
//! gear, cab ends and generated livery lettering.

use super::mesh::VehicleColors;
use super::parts::*;
use super::*;

/// Northern Class 158 two-car Sprinter.
///
/// Real dimensions: 23.2 m long, 2.69 m wide, 3.77 m high. Each car has its
/// own cab at the outer end and a gangway at the inner end. BSI couplers, no
/// buffers. Bogie centres 16.1 m, 860 mm wheels on a 2.438 m wheelbase.
pub(super) fn build_dmu_car(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.345;
    let wheel_r = 0.43;
    let bogie_z = 8.05;
    let end = half - 0.02;
    let cab_z = 11.10;

    // --- Bogies and underframe ---------------------------------------------
    bogie(
        p,
        meshes,
        c,
        bogie_z,
        &[-1.2192, 1.2192],
        wheel_r,
        true,
        true,
        car_index,
        1,
        dir,
    );
    bogie(
        p,
        meshes,
        c,
        -bogie_z,
        &[-1.2192, 1.2192],
        wheel_r,
        true,
        true,
        car_index,
        0,
        dir,
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [2.44, 0.34, l - 0.9],
        [0.0, 1.05, 0.0],
    );
    // Diesel engine and transmission package under the centre of the car.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.78, 0.70, 4.10],
        [0.0, 0.74, -2.05],
    );
    cub(p, meshes, &c.dark, [1.86, 0.06, 3.70], [0.0, 1.09, -2.05]);
    for z in [-3.75_f32, -0.35] {
        cub(p, meshes, &c.steel, [1.86, 0.08, 0.12], [0.0, 0.58, z]);
    }
    // Fuel tank, battery box and air reservoirs.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.25, 0.52, 1.55],
        [0.0, 0.76, 1.35],
    );
    cub(p, meshes, &c.dark, [1.31, 0.06, 1.61], [0.0, 1.02, 1.35]);
    cub(
        p,
        meshes,
        &c.underframe,
        [1.52, 0.54, 1.55],
        [0.0, 0.78, 3.60],
    );
    for side in [-1.0_f32, 1.0] {
        cyl(
            p,
            meshes,
            &c.steel,
            0.21,
            1.55,
            [side * 0.92, 0.68, 0.25],
            front_rot(),
        );
        cyl(
            p,
            meshes,
            &c.dark,
            0.20,
            0.08,
            [side * 0.92, 0.68, 0.95],
            front_rot(),
        );
        cub(
            p,
            meshes,
            &c.underframe,
            [0.50, 0.46, 1.05],
            [side * 0.97, 0.80, -5.10],
        );
        beam(
            p,
            meshes,
            &c.steel,
            0.032,
            Vec3::new(side * 1.20, 0.96, -6.1),
            Vec3::new(side * 1.20, 0.96, 6.1),
        );
        beam(
            p,
            meshes,
            &c.dark,
            0.025,
            Vec3::new(side * 1.14, 0.86, -6.0),
            Vec3::new(side * 1.14, 0.86, 6.0),
        );
        // Equipment and sand boxes above each bogie.
        for z in [-9.0_f32, -7.1, 7.1, 9.0] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.34, 0.42, 0.48],
                [side * 1.22, 0.88, z],
            );
            beam(
                p,
                meshes,
                &c.dark,
                0.022,
                Vec3::new(side * 1.14, 0.70, z),
                Vec3::new(side * 0.84, 0.30, z),
            );
        }
    }
    // Exhaust silencer and pipe under the floor.
    cub(
        p,
        meshes,
        &c.underframe,
        [0.85, 0.36, 1.35],
        [0.35, 0.70, -5.15],
    );
    beam(
        p,
        meshes,
        &c.steel,
        0.045,
        Vec3::new(0.35, 0.86, -5.85),
        Vec3::new(0.35, 0.86, -6.85),
    );

    // --- Body shell --------------------------------------------------------
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (-11.32, 1.30, 1.06, 3.54, 0.46, 0.19),
            (-10.0, half_w, 1.06, 3.58, 0.48, 0.20),
            (8.60, half_w, 1.06, 3.58, 0.48, 0.20),
            (10.30, half_w, 1.06, 3.56, 0.46, 0.19),
            (10.95, 1.335, 1.08, 3.50, 0.42, 0.18),
            (11.32, 1.30, 1.11, 3.32, 0.36, 0.15),
            (11.50, 1.24, 1.17, 2.96, 0.26, 0.10),
        ],
    );
    roof_cap(
        p,
        meshes,
        &c.roof,
        &[
            (-11.32, 1.30, 3.38, 3.54, 0.46, 0.19),
            (-10.0, half_w, 3.42, 3.58, 0.48, 0.20),
            (8.60, half_w, 3.42, 3.58, 0.48, 0.20),
            (10.30, half_w, 3.41, 3.56, 0.46, 0.19),
            (10.95, 1.33, 3.38, 3.50, 0.42, 0.18),
        ],
    );
    // Northern livery: purple upper body, white sill band, teal waist stripe
    // and a thin white cant line.
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.012);
        let len = 21.7;
        cub(p, meshes, &c.stripe, [0.030, 0.24, len], [x, 1.28, -0.15]);
        cub(
            p,
            meshes,
            &c.accent,
            [0.032, 0.085, len],
            [x + side * 0.002, 1.46, -0.15],
        );
        cub(
            p,
            meshes,
            &c.band,
            [0.026, 0.040, len],
            [x + side * 0.002, 2.66, -0.15],
        );
    }

    // --- Sides: windows, doors, cab glazing, livery lettering ---------------
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.014);
        // Passenger saloon windows.
        for z in [-7.65_f32, -5.45, -3.25, -1.05, 1.15, 3.35, 4.75] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.045, 0.80, 1.42],
                [side * (half_w + 0.012), 3.06, z],
            );
            cub(
                p,
                meshes,
                &c.glass,
                [0.054, 0.70, 1.30],
                [side * (half_w + 0.022), 3.06, z],
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.060, 0.040, 1.30],
                [side * (half_w + 0.030), 3.36, z],
            );
            // Window top vent frame and bottom sill.
            cub(
                p,
                meshes,
                &c.steel,
                [0.052, 0.035, 1.48],
                [side * (half_w + 0.020), 2.64, z],
            );
        }
        // Double doors: inner end and behind the cab, both in grey with glass.
        for z in [-9.45_f32, 6.35] {
            side_door(
                p,
                meshes,
                c,
                side,
                half_w,
                z,
                1.22,
                3.32,
                &c.roof,
                Some(3.02),
            );
            cub(
                p,
                meshes,
                &c.body,
                [0.058, 1.32, 0.88],
                [side * (half_w + 0.032), 2.07, z],
            );
            cub(
                p,
                meshes,
                &c.stripe,
                [0.060, 0.14, 0.88],
                [side * (half_w + 0.034), 1.44, z],
            );
            // Door hazard and close button.
            cub(
                p,
                meshes,
                &c.accent,
                [0.065, 0.06, 0.22],
                [side * (half_w + 0.038), 2.66, z],
            );
            // Grab rails either side of the doorway.
            handrail(
                p,
                meshes,
                c,
                side * (half_w + 0.06),
                1.60,
                3.10,
                z - 0.53,
                0.038,
            );
            handrail(
                p,
                meshes,
                c,
                side * (half_w + 0.06),
                1.60,
                3.10,
                z + 0.53,
                0.038,
            );
        }
        // Cab side window and front corner handrail.
        let zc = 9.02;
        cub(
            p,
            meshes,
            &c.dark,
            [0.045, 0.76, 1.28],
            [side * (half_w + 0.014), 3.04, zc],
        );
        for pane in [-0.30_f32, 0.30] {
            cub(
                p,
                meshes,
                &c.glass,
                [0.054, 0.66, 0.54],
                [side * (half_w + 0.024), 3.04, zc + pane],
            );
        }
        cub(
            p,
            meshes,
            &c.dark,
            [0.060, 0.68, 0.050],
            [side * (half_w + 0.030), 3.04, zc],
        );
        handrail(
            p,
            meshes,
            c,
            side * (half_w - 0.02),
            1.60,
            3.22,
            11.35,
            0.042,
        );
        // Teal and white Northern swooshes sweeping up toward the cab.
        for (mat, i) in [(&c.accent, 0), (&c.band, 1), (&c.accent, 2)] {
            let y = 1.78 + i as f32 * 0.18;
            let z = 8.62 + i as f32 * 0.28;
            cub_rot(
                p,
                meshes,
                mat,
                [0.032, 0.105, 2.25],
                [side * (half_w + 0.016), y, z],
                Quat::from_rotation_x(side * 0.26),
            );
        }
        // White NORTHERN wordmark, running number and class subtitle.
        if let Some(lettering) = c.side_lettering.as_ref() {
            decal_quad(
                p,
                meshes,
                lettering,
                3.25,
                0.52,
                [side * (half_w + 0.022), 2.22, -2.45],
                [side, 0.0, 0.0],
            );
        }
        if let Some(number) = c.side_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                1.48,
                0.38,
                [side * (half_w + 0.022), 2.22, 4.72],
                [side, 0.0, 0.0],
            );
        }
        if let Some(sub) = c.side_subtitle.as_ref() {
            decal_quad(
                p,
                meshes,
                sub,
                2.0,
                0.18,
                [side * (half_w + 0.022), 2.20, -6.55],
                [side, 0.0, 0.0],
            );
        }
    }

    // --- Cab front (+Z): windscreen, warning panel, lights, coupler --------
    let zf = end;
    // Yellow warning panel wrapping the cab front below the windscreen.
    cub(
        p,
        meshes,
        &c.accent,
        [2.44, 1.18, 0.075],
        [0.0, 1.96, zf - 0.02],
    );
    cub(
        p,
        meshes,
        &c.accent,
        [0.95, 0.72, 0.075],
        [0.0, 2.87, zf - 0.01],
    );
    // Black windscreen surround and two curved panes.
    cub(
        p,
        meshes,
        &c.dark,
        [2.22, 0.84, 0.07],
        [0.0, 3.08, zf - 0.10],
    );
    for sx in [-0.54_f32, 0.54] {
        cub(
            p,
            meshes,
            &c.glass,
            [0.96, 0.68, 0.055],
            [sx, 3.08, zf - 0.06],
        );
    }
    cub(
        p,
        meshes,
        &c.body,
        [0.12, 0.82, 0.10],
        [0.0, 3.08, zf - 0.08],
    );
    // Sun visor and wipers.
    cub(
        p,
        meshes,
        &c.dark,
        [2.26, 0.06, 0.26],
        [0.0, 3.52, zf - 0.20],
    );
    for sx in [-0.54_f32, 0.54] {
        beam(
            p,
            meshes,
            &c.dark,
            0.014,
            Vec3::new(sx - 0.28, 2.77, zf - 0.02),
            Vec3::new(sx + 0.18, 2.66, zf - 0.03),
        );
    }
    // Lower marker, head and tail lamps in the warning panel.
    for sx in [-0.92_f32, 0.92] {
        cub(
            p,
            meshes,
            &c.dark,
            [0.30, 0.24, 0.10],
            [sx, 2.26, zf + 0.01],
        );
        cub(
            p,
            meshes,
            &c.lamp,
            [0.18, 0.15, 0.04],
            [sx - 0.01, 2.26, zf + 0.07],
        );
        cub(
            p,
            meshes,
            &c.tail,
            [0.085, 0.10, 0.04],
            [sx + 0.10, 2.08, zf + 0.07],
        );
    }
    // White number plate under the windscreen.
    cub(
        p,
        meshes,
        &c.white,
        [0.68, 0.21, 0.035],
        [0.0, 2.53, zf + 0.025],
    );
    if let Some(number) = c.front_number.as_ref() {
        decal_quad(
            p,
            meshes,
            number,
            0.64,
            0.18,
            [0.0, 2.53, zf + 0.045],
            [0.0, 0.0, 1.0],
        );
    }
    // Front handrails.
    for sx in [-1.19_f32, -0.98, 0.98, 1.19] {
        beam(
            p,
            meshes,
            &c.steel,
            0.020,
            Vec3::new(sx, 1.40, zf - 0.06),
            Vec3::new(sx, 3.34, zf - 0.15),
        );
        for y in [1.40_f32, 2.35, 3.30] {
            beam(
                p,
                meshes,
                &c.steel,
                0.017,
                Vec3::new(sx, y, zf - 0.07),
                Vec3::new(sx, y, zf - 0.16),
            );
        }
    }
    // Coupler pocket and BSI coupler head, no buffers.
    cub(
        p,
        meshes,
        &c.dark,
        [1.30, 0.36, 0.30],
        [0.0, 1.03, zf - 0.10],
    );
    cub(
        p,
        meshes,
        &c.steel,
        [0.42, 0.34, 0.46],
        [0.0, 1.05, zf + 0.16],
    );
    cub(
        p,
        meshes,
        &c.dark,
        [0.50, 0.10, 0.12],
        [0.0, 1.05, zf + 0.38],
    );

    // --- Inner end (-Z): gangway, jumper cables and coupler ----------------
    gangway(p, meshes, c, l, -1.0);
    cub(
        p,
        meshes,
        &c.dark,
        [0.40, 0.34, 0.28],
        [0.0, 1.05, -(half - 0.02)],
    );
    cub(
        p,
        meshes,
        &c.steel,
        [0.36, 0.30, 0.42],
        [0.0, 1.05, -(half + 0.17)],
    );
    for (sx, sy) in [
        (-0.72_f32, 2.65_f32),
        (0.72, 2.65),
        (-0.95, 1.55),
        (0.95, 1.55),
    ] {
        cub(
            p,
            meshes,
            &c.rubber,
            [0.18, 0.24, 0.18],
            [sx, sy, -(half - 0.03)],
        );
    }

    // --- Roof equipment ----------------------------------------------------
    // Air-conditioning banks, exhaust, vents and antenna.
    for z in [-6.9_f32, -3.4, 1.9, 5.1] {
        cub(p, meshes, &c.roof, [1.42, 0.18, 2.35], [0.0, 3.80, z]);
        for sx in [-0.52_f32, 0.52] {
            cub(p, meshes, &c.steel, [0.42, 0.04, 1.10], [sx, 3.905, z]);
        }
        cub(
            p,
            meshes,
            &c.dark,
            [1.48, 0.04, 0.08],
            [0.0, 3.88, z + 1.19],
        );
    }
    // Exhaust stack and silencer grille.
    cyl(
        p,
        meshes,
        &c.dark,
        0.16,
        0.30,
        [0.42, 3.80, 2.95],
        Quat::IDENTITY,
    );
    ring(
        p,
        meshes,
        &c.steel,
        0.13,
        0.20,
        Vec3::new(0.42, 3.95, 2.95),
        Quat::IDENTITY,
    );
    cub(p, meshes, &c.steel, [1.10, 0.06, 1.20], [0.0, 3.76, 3.25]);
    // Roof seams and lifting eyes.
    for z in [-8.4_f32, -5.2, -1.7, 0.2, 7.1, 8.8] {
        cub(p, meshes, &c.dark, [1.25, 0.05, 0.08], [0.0, 3.75, z]);
        for sx in [-0.64_f32, 0.64] {
            ring(
                p,
                meshes,
                &c.steel,
                0.035,
                0.075,
                Vec3::new(sx, 3.75, z),
                Quat::IDENTITY,
            );
        }
    }
    // Cab roof antenna and horn.
    cyl(
        p,
        meshes,
        &c.steel,
        0.015,
        0.62,
        [-0.40, 4.05, 9.45],
        Quat::IDENTITY,
    );
    for sx in [-0.30_f32, 0.30] {
        cyl(
            p,
            meshes,
            &c.steel,
            0.048,
            0.44,
            [sx, 3.76, 10.20],
            Quat::from_rotation_x(-0.28),
        );
    }
    cub(p, meshes, &c.dark, [0.22, 0.07, 0.30], [0.0, 3.68, 10.20]);
}

/// Avanti West Coast Class 390 Pendolino driving car and trailer.
///
/// Real dimensions: 23.9 m long, 2.67 m wide, 3.78 m high. Driving cars have
/// a 3.5 m streamlined nose; trailers have gangways at both ends. Bogie
/// centres 17.4 m, 920 mm wheels on a 2.438 m wheelbase. Tilt profile and
/// close-coupled gangways.
pub(super) fn build_pendolino(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    label: &str,
    kind: VehicleKind,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.335;
    let wheel_r = 0.46;
    let bogie_z = 8.70;
    let driving = kind == VehicleKind::Loco;
    let body_rear = -(half - 0.30);
    let body_front = if driving { 8.45 } else { half - 0.30 };

    // --- Bogies and underframe ---------------------------------------------
    bogie(
        p,
        meshes,
        c,
        bogie_z,
        &[-1.2192, 1.2192],
        wheel_r,
        driving,
        true,
        car_index,
        1,
        dir,
    );
    bogie(
        p,
        meshes,
        c,
        -bogie_z,
        &[-1.2192, 1.2192],
        wheel_r,
        driving,
        true,
        car_index,
        0,
        dir,
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [2.42, 0.34, l - 0.9],
        [0.0, 1.02, 0.0],
    );
    // Underfloor traction and auxiliary equipment between the bogies.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.86, 0.62, 5.10],
        [0.0, 0.72, 0.0],
    );
    for z in [-5.40_f32, -2.10, 1.30, 4.70] {
        cub(p, meshes, &c.dark, [1.90, 0.055, 0.10], [0.0, 1.04, z]);
    }
    for z in [-4.9_f32, 4.5] {
        cub(p, meshes, &c.underframe, [1.74, 0.56, 1.35], [0.0, 0.74, z]);
        cub(p, meshes, &c.dark, [1.80, 0.05, 1.39], [0.0, 1.02, z]);
    }
    for side in [-1.0_f32, 1.0] {
        cyl(
            p,
            meshes,
            &c.steel,
            0.23,
            1.75,
            [side * 0.92, 0.68, -3.05],
            front_rot(),
        );
        for z in [-3.85_f32, -2.25] {
            cyl(
                p,
                meshes,
                &c.dark,
                0.22,
                0.08,
                [side * 0.92, 0.68, z],
                front_rot(),
            );
        }
        cub(
            p,
            meshes,
            &c.underframe,
            [0.52, 0.44, 1.05],
            [side * 0.96, 0.78, 3.35],
        );
        beam(
            p,
            meshes,
            &c.steel,
            0.032,
            Vec3::new(side * 1.20, 0.94, -7.4),
            Vec3::new(side * 1.20, 0.94, 7.4),
        );
        beam(
            p,
            meshes,
            &c.dark,
            0.025,
            Vec3::new(side * 1.14, 0.84, -7.2),
            Vec3::new(side * 1.14, 0.84, 7.2),
        );
        for z in [-7.9_f32, 7.9] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.34, 0.40, 0.46],
                [side * 1.22, 0.86, z],
            );
        }
    }

    // --- Body shell and streamlined nose -----------------------------------
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (body_rear, half_w, 1.02, 3.52, 0.50, 0.22),
            (body_front, half_w, 1.02, 3.52, 0.50, 0.22),
        ],
    );
    // Black roof and upper cant band.
    roof_cap(
        p,
        meshes,
        &c.accent,
        &[
            (body_rear - 0.01, half_w, 3.28, 3.52, 0.50, 0.22),
            (body_front + 0.01, half_w, 3.28, 3.52, 0.50, 0.22),
        ],
    );
    if driving {
        body_loft(
            p,
            meshes,
            &c.body,
            &[
                (body_front, half_w + 0.006, 1.02, 3.52, 0.50, 0.22),
                (9.15, 1.325, 1.02, 3.42, 0.46, 0.20),
                (9.80, 1.285, 1.05, 3.18, 0.40, 0.16),
                (10.45, 1.20, 1.09, 2.78, 0.34, 0.12),
                (11.05, 1.06, 1.14, 2.30, 0.26, 0.08),
                (11.55, 0.85, 1.20, 1.86, 0.18, 0.05),
                (11.85, 0.62, 1.27, 1.54, 0.10, 0.02),
                (half - 0.02, 0.40, 1.32, 1.38, 0.04, 0.0),
            ],
        );
        // Black upper nose that wraps the cab glazing forward.
        body_loft(
            p,
            meshes,
            &c.accent,
            &[
                (body_front - 0.01, half_w + 0.014, 2.90, 3.53, 0.48, 0.225),
                (9.15, 1.335, 2.84, 3.43, 0.44, 0.205),
                (9.80, 1.295, 2.62, 3.19, 0.38, 0.165),
                (10.45, 1.21, 2.30, 2.79, 0.32, 0.125),
                (11.05, 1.07, 1.92, 2.31, 0.24, 0.085),
            ],
        );
    }

    // --- Sides: window band, windows, doors, stripes, lettering ------------
    let band_z0 = body_rear + 0.25;
    let band_z1 = if driving {
        body_front - 0.25
    } else {
        body_front - 0.25
    };
    let band_len = band_z1 - band_z0;
    let band_zc = (band_z0 + band_z1) * 0.5;
    for side in [-1.0_f32, 1.0] {
        let x = side * (half_w + 0.008);
        // Continuous black window band and dark cant strip.
        cub(
            p,
            meshes,
            &c.accent,
            [0.035, 0.62, band_len],
            [side * (half_w + 0.018), 3.02, band_zc],
        );
        // Red lower stripe and orange accent above it.
        cub(
            p,
            meshes,
            &c.stripe,
            [0.032, 0.115, l - 1.0],
            [x, 1.40, 0.0],
        );
        cub(
            p,
            meshes,
            &c.band,
            [0.030, 0.042, l - 1.0],
            [side * (half_w + 0.016), 1.52, 0.0],
        );
        // Passenger windows in the black band.
        let (wz0, wz1, n) = if driving {
            (-7.15_f32, 4.65_f32, 8)
        } else {
            (-7.0_f32, 7.0_f32, 10)
        };
        for i in 0..n {
            let t = i as f32 / (n - 1) as f32;
            let z = wz0 + t * (wz1 - wz0);
            cub(
                p,
                meshes,
                &c.dark,
                [0.045, 0.52, 1.27],
                [side * (half_w + 0.038), 3.02, z],
            );
            cub(
                p,
                meshes,
                &c.glass,
                [0.052, 0.43, 1.14],
                [side * (half_w + 0.045), 3.02, z],
            );
        }
        // Red doors: Avanti's red door leaves with glazing and grab rails.
        let door_z = if driving {
            vec![-7.95_f32, 6.80]
        } else {
            vec![-7.95_f32, 7.95]
        };
        for z in door_z {
            side_door(
                p,
                meshes,
                c,
                side,
                half_w,
                z,
                1.14,
                3.22,
                &c.stripe,
                Some(2.94),
            );
            // Door glass is half-height in the black window band.
            cub(
                p,
                meshes,
                &c.dark,
                [0.066, 0.68, 1.02],
                [side * (half_w + 0.030), 3.02, z],
            );
            cub(
                p,
                meshes,
                &c.stripe,
                [0.070, 0.22, 1.00],
                [side * (half_w + 0.034), 2.78, z],
            );
            cub(
                p,
                meshes,
                &c.band,
                [0.060, 0.050, 0.86],
                [side * (half_w + 0.036), 2.34, z],
            );
            handrail(
                p,
                meshes,
                c,
                side * (half_w + 0.06),
                1.58,
                2.64,
                z - 0.49,
                0.040,
            );
        }
        // Flush lower body skirts between the bogie bays.
        cub(
            p,
            meshes,
            &c.body,
            [0.055, 0.58, 11.9],
            [side * (half_w - 0.018), 0.80, 0.0],
        );
        cub(
            p,
            meshes,
            &c.accent,
            [0.060, 0.055, 11.9],
            [side * (half_w - 0.018), 0.53, 0.0],
        );
        cub(
            p,
            meshes,
            &c.stripe,
            [0.060, 0.08, 11.9],
            [side * (half_w - 0.015), 0.63, 0.0],
        );
        for e in [-1.0_f32, 1.0] {
            let zc = e * (bogie_z + 2.0);
            cub(
                p,
                meshes,
                &c.body,
                [0.050, 0.48, 1.3],
                [side * (half_w - 0.018), 0.85, zc],
            );
            cub(
                p,
                meshes,
                &c.accent,
                [0.054, 0.05, 1.3],
                [side * (half_w - 0.018), 0.62, zc],
            );
        }
        // Avanti West Coast wordmark, unit number and class subtitle.
        if let Some(lettering) = c.side_lettering.as_ref() {
            decal_quad(
                p,
                meshes,
                lettering,
                5.2,
                0.50,
                [side * (half_w + 0.020), 2.16, -1.5],
                [side, 0.0, 0.0],
            );
        }
        if driving {
            if let Some(number) = c.side_number.as_ref() {
                decal_quad(
                    p,
                    meshes,
                    number,
                    1.62,
                    0.42,
                    [side * (half_w + 0.020), 2.12, 5.15],
                    [side, 0.0, 0.0],
                );
            }
        }
        if let Some(sub) = c.side_subtitle.as_ref() {
            decal_quad(
                p,
                meshes,
                sub,
                1.9,
                0.17,
                [side * (half_w + 0.020), 2.15, 3.55],
                [side, 0.0, 0.0],
            );
        }
    }

    if driving {
        // Cab side window in the black band, and the windscreen panes.
        for side in [-1.0_f32, 1.0] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.050, 0.50, 1.32],
                [side * (half_w + 0.024), 3.02, 8.32],
            );
            cub(
                p,
                meshes,
                &c.glass,
                [0.056, 0.42, 1.20],
                [side * (half_w + 0.032), 3.02, 8.32],
            );
            cub(
                p,
                meshes,
                &c.accent,
                [0.060, 0.48, 0.06],
                [side * (half_w + 0.034), 3.02, 8.32],
            );
            // Orange and red swoosh that sweeps up the leading cab side.
            cub(
                p,
                meshes,
                &c.band,
                [0.036, 0.20, 1.65],
                [side * (half_w + 0.018), 1.86, 8.85],
            );
            cub_rot(
                p,
                meshes,
                &c.band,
                [0.036, 0.20, 1.65],
                [side * 1.265, 1.68, 10.05],
                Quat::from_rotation_x(side * -0.22),
            );
            cub(
                p,
                meshes,
                &c.stripe,
                [0.038, 0.11, 1.95],
                [side * (half_w + 0.016), 1.33, 8.75],
            );
            cub_rot(
                p,
                meshes,
                &c.stripe,
                [0.038, 0.11, 1.40],
                [side * 1.22, 1.23, 10.15],
                Quat::from_rotation_x(side * -0.22),
            );
            // Front corner handrail.
            handrail(
                p,
                meshes,
                c,
                side * (half_w - 0.06),
                2.05,
                2.98,
                body_front + 0.35,
                0.046,
            );
        }
        // Raked windscreen set into the black upper nose, with a black
        // surround and two curved panes.
        let screen_rot = Quat::from_rotation_x(-0.85);
        cub_rot(
            p,
            meshes,
            &c.dark,
            [2.12, 0.68, 0.07],
            [0.0, 3.07, 9.69],
            screen_rot,
        );
        for sx in [-0.52_f32, 0.52] {
            cub_rot(
                p,
                meshes,
                &c.dark,
                [0.96, 0.54, 0.045],
                [sx, 3.07, 9.665],
                screen_rot,
            );
            cub_rot(
                p,
                meshes,
                &c.glass,
                [0.90, 0.48, 0.055],
                [sx, 3.07, 9.655],
                screen_rot,
            );
        }
        cub_rot(
            p,
            meshes,
            &c.body,
            [0.10, 0.64, 0.10],
            [0.0, 3.07, 9.635],
            screen_rot,
        );
        cub_rot(
            p,
            meshes,
            &c.dark,
            [2.20, 0.055, 0.24],
            [0.0, 3.34, 9.54],
            screen_rot,
        );
        // Wipers on the screen.
        for sx in [-0.54_f32, 0.54] {
            beam(
                p,
                meshes,
                &c.dark,
                0.015,
                Vec3::new(sx - 0.27, 2.83, 9.82),
                Vec3::new(sx + 0.15, 3.00, 9.60),
            );
        }
        // Lower nose headlight clusters, red tail lamps and centre cover.
        for side in [-1.0_f32, 1.0] {
            let rot = Quat::from_euler(bevy::math::EulerRot::YXZ, side * 0.25, -0.56, 0.0);
            let centre = Vec3::new(side * 0.70, 1.72, 10.74);
            let normal = rot * Vec3::Z;
            cub_rot(
                p,
                meshes,
                &c.dark,
                [0.44, 0.27, 0.10],
                [centre.x, centre.y, centre.z],
                rot,
            );
            for (k, xoff) in [-0.14_f32, 0.0, 0.14].iter().enumerate() {
                let lamp = centre + normal * 0.065 + rot * Vec3::new(*xoff, 0.0, 0.0);
                cub_rot(
                    p,
                    meshes,
                    if k == 2 { &c.lamp } else { &c.lamp },
                    if k == 2 {
                        [0.075, 0.085, 0.04]
                    } else {
                        [0.10, 0.10, 0.04]
                    },
                    [lamp.x, lamp.y, lamp.z],
                    rot,
                );
            }
            let tail = centre + normal * 0.065 + rot * Vec3::new(0.24, 0.0, 0.0);
            cub_rot(
                p,
                meshes,
                &c.tail,
                [0.075, 0.085, 0.04],
                [tail.x, tail.y, tail.z],
                rot,
            );
            // Orange accent flash above each lamp cluster.
            let flash = centre + normal * 0.058 - rot * Vec3::new(0.0, 0.20, 0.0);
            cub_rot(
                p,
                meshes,
                &c.band,
                [0.46, 0.055, 0.035],
                [flash.x, flash.y, flash.z],
                rot,
            );
        }
        // Nose centre panel for the retracted coupler and lower valance.
        cub(
            p,
            meshes,
            &c.dark,
            [0.92, 0.30, 0.14],
            [0.0, 1.42, half - 0.08],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.44, 0.16, 0.58],
            [0.0, 1.12, half - 0.32],
        );
        cub(
            p,
            meshes,
            &c.accent,
            [0.52, 0.07, 0.08],
            [0.0, 1.40, half - 0.005],
        );
        // Unit number on the nose front.
        if let Some(number) = c.front_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                0.76,
                0.20,
                [0.0, 1.58, half - 0.11],
                [0.0, 0.0, 1.0],
            );
        }
        // Small roof antenna on the cab.
        cyl(
            p,
            meshes,
            &c.steel,
            0.015,
            0.62,
            [0.42, 3.93, 7.25],
            Quat::IDENTITY,
        );
    }

    // --- Roof equipment: air-conditioning banks, vents and pantograph ------
    let roof_y = 3.77;
    for z in [-6.8_f32, -3.4, 2.0, 5.6] {
        cub(
            p,
            meshes,
            &c.roof,
            [1.68, 0.16, 2.15],
            [0.0, roof_y + 0.04, z],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.78, 0.05, 0.08],
            [0.0, roof_y + 0.07, z + 1.08],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.78, 0.05, 0.08],
            [0.0, roof_y + 0.07, z - 1.08],
        );
        for sx in [-0.55_f32, 0.55] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.34, 0.045, 0.95],
                [sx, roof_y + 0.13, z],
            );
        }
    }
    for z in [-9.0_f32, -0.9, 3.9] {
        cub(
            p,
            meshes,
            &c.roof,
            [1.06, 0.10, 0.70],
            [0.0, roof_y + 0.01, z],
        );
    }
    if label == "Coach C" {
        pantograph(p, meshes, c, 0.0, roof_y + 0.02);
    } else if !driving {
        beam(
            p,
            meshes,
            &c.rubber,
            0.025,
            Vec3::new(0.42, roof_y + 0.02, -half + 0.8),
            Vec3::new(0.42, roof_y + 0.02, half - 0.8),
        );
    }

    // --- Gangways and close couplings, no buffers --------------------------
    if driving {
        gangway(p, meshes, c, l, -1.0);
        cub(
            p,
            meshes,
            &c.dark,
            [0.36, 0.34, 0.42],
            [0.0, 1.04, -(half + 0.10)],
        );
        cub(
            p,
            meshes,
            &c.steel,
            [0.24, 0.26, 0.44],
            [0.0, 1.04, -(half + 0.30)],
        );
    } else {
        for e in [-1.0_f32, 1.0] {
            gangway(p, meshes, c, l, e);
            cub(
                p,
                meshes,
                &c.dark,
                [0.36, 0.34, 0.42],
                [0.0, 1.04, e * (half + 0.10)],
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.24, 0.26, 0.44],
                [0.0, 1.04, e * (half + 0.30)],
            );
        }
    }
    // Bodyside steps below the doors.
    for side in [-1.0_f32, 1.0] {
        let door_z = if driving {
            vec![-7.95_f32, 6.80]
        } else {
            vec![-7.95_f32, 7.95]
        };
        for z in door_z {
            cub(
                p,
                meshes,
                &c.steel,
                [0.10, 0.045, 0.78],
                [side * (half_w + 0.04), 0.72, z],
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.08, 0.10, 0.68],
                [side * (half_w - 0.03), 0.78, z],
            );
        }
    }
}

/// HOA aggregate hopper: 12.1 m long, 2.5 m wide, braked bogies, ribbed tub,
/// sloped ends, top rail, discharge doors, buffers, handbrake and data panel.
pub(super) fn build_wagon(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.25;
    let wheel_r = 0.42;
    let bogie_z = half - 2.15;
    bogie(
        p,
        meshes,
        c,
        bogie_z,
        &[-0.8382, 0.8382],
        wheel_r,
        false,
        false,
        car_index,
        1,
        dir,
    );
    bogie(
        p,
        meshes,
        c,
        -bogie_z,
        &[-0.8382, 0.8382],
        wheel_r,
        false,
        false,
        car_index,
        0,
        dir,
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [2.44, 0.30, l - 0.85],
        [0.0, 1.12, 0.0],
    );
    for side in [-1.0_f32, 1.0] {
        beam(
            p,
            meshes,
            &c.steel,
            0.032,
            Vec3::new(side * 1.18, 1.04, -half + 0.6),
            Vec3::new(side * 1.18, 1.04, half - 0.6),
        );
    }
    // Ribbed hopper tub with sloped end sheets and a top rail.
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (-half + 0.55, 1.22, 1.38, 2.86, 0.12, 0.02),
            (-half + 1.40, 1.30, 1.36, 2.88, 0.12, 0.02),
            (half - 1.40, 1.30, 1.36, 2.88, 0.12, 0.02),
            (half - 0.55, 1.22, 1.38, 2.86, 0.12, 0.02),
        ],
    );
    body_loft(
        p,
        meshes,
        &c.body,
        &[
            (-half + 0.75, 1.04, 1.12, 1.46, 0.05, 0.0),
            (half - 0.75, 1.04, 1.12, 1.46, 0.05, 0.0),
        ],
    );
    for side in [-1.0_f32, 1.0] {
        let x = side * 1.325;
        for i in 0..8 {
            let z = -half + 0.95 + i as f32 * (l - 1.9) / 7.0;
            cub(
                p,
                meshes,
                &c.body,
                [0.115, 1.42, 0.15],
                [side * 1.315, 2.14, z],
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.12, 0.08, 0.18],
                [side * 1.322, 2.87, z],
            );
        }
        cub(
            p,
            meshes,
            &c.stripe,
            [0.075, 0.18, l - 0.9],
            [side * 1.352, 1.78, 0.0],
        );
        cub(
            p,
            meshes,
            &c.band,
            [0.060, 0.075, l - 0.8],
            [side * 1.352, 2.91, 0.0],
        );
        // Top rail and sloping end capping.
        cub(
            p,
            meshes,
            &c.steel,
            [0.09, 0.10, l - 1.0],
            [side * 1.30, 2.90, 0.0],
        );
        // Brake gear, hopper door linkage and discharge chutes.
        for z in [-2.55_f32, 0.0, 2.55] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.10, 0.42, 1.15],
                [side * 1.17, 1.28, z],
            );
            cub(
                p,
                meshes,
                &c.steel,
                [0.13, 0.10, 0.46],
                [side * 1.20, 1.10, z],
            );
            beam(
                p,
                meshes,
                &c.steel,
                0.028,
                Vec3::new(side * 1.24, 1.36, z),
                Vec3::new(side * 1.05, 0.86, z),
            );
        }
        // White TOPS data panel and running number on the hopper side.
        if let Some(lettering) = c.side_lettering.as_ref() {
            decal_quad(
                p,
                meshes,
                lettering,
                1.60,
                0.62,
                [side * 1.360, 2.25, -3.70],
                [side, 0.0, 0.0],
            );
        }
        if let Some(panel) = c.data_panel.as_ref() {
            decal_quad(
                p,
                meshes,
                panel,
                1.35,
                0.82,
                [side * 1.360, 2.18, 2.55],
                [side, 0.0, 0.0],
            );
        }
        if let Some(strip) = c.data_strip.as_ref() {
            decal_quad(
                p,
                meshes,
                strip,
                1.70,
                0.22,
                [side * 1.360, 1.44, 0.9],
                [side, 0.0, 0.0],
            );
        }
        if let Some(number) = c.side_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                1.72,
                0.26,
                [side * 1.360, 2.73, 0.1],
                [side, 0.0, 0.0],
            );
        }
    }
    // Coal load heaped above the tub.
    cub(p, meshes, &c.coal, [2.22, 0.22, l - 1.45], [0.0, 2.95, 0.0]);
    for z in [-3.8_f32, -1.25, 1.3, 3.8] {
        cub(p, meshes, &c.coal, [1.70, 0.24, 1.15], [0.0, 3.10, z]);
        cub(
            p,
            meshes,
            &c.coal,
            [1.05, 0.20, 0.80],
            [0.35, 3.26, z + 0.08],
        );
        cub(
            p,
            meshes,
            &c.coal,
            [0.70, 0.16, 0.55],
            [-0.55, 3.20, z - 0.10],
        );
    }
    // Ends, buffers, coupling, hoses and end platforms.
    for e in [-1.0_f32, 1.0] {
        buffer_beam(p, meshes, c, l, e, true, true, true, false);
        cub(
            p,
            meshes,
            &c.body,
            [2.36, 1.36, 0.20],
            [0.0, 2.20, e * (half - 0.34)],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.24, 0.07, 0.36],
            [0.0, 3.00, e * (half - 0.16)],
        );
        for sx in [-0.52_f32, 0.52] {
            handrail(p, meshes, c, sx, 1.52, 3.12, e * (half - 0.08), 0.046);
        }
    }
    // Handbrake wheel at one end.
    ring(
        p,
        meshes,
        &c.steel,
        0.16,
        0.24,
        Vec3::new(-0.45, 2.58, half - 0.17),
        Quat::from_rotation_z(0.6),
    );
    beam(
        p,
        meshes,
        &c.steel,
        0.025,
        Vec3::new(-0.45, 2.58, half - 0.17),
        Vec3::new(-0.82, 2.58, half - 0.17),
    );
    beam(
        p,
        meshes,
        &c.steel,
        0.022,
        Vec3::new(-0.82, 2.58, half - 0.17),
        Vec3::new(-0.82, 2.05, half - 0.17),
    );
}
