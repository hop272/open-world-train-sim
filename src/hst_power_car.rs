//! Built-in BR InterCity 125 Class 43 power car (43159 and 43160) in BR
//! InterCity Swallow livery.
//!
//! The body shell is lofted from the real Class 43 stations (17.5 m long,
//! 2.74 m wide, 3.90 m high) and painted with a generated livery texture:
//! falcon grey upper body, silver white lower body, white and red waist
//! bands, warning panel yellow nose and cab roof, and the cream guard's
//! compartment behind the radiator grille. The nose carries the raked
//! windscreen, wipers, headlight band, twin lamps, centre grille, coupler
//! cover and valance. The sides carry the cab windows, doors, handrails,
//! cantrail louvres, radiator grilles, INTERCITY lettering with the
//! swallow emblem, numbers and the guard's door. The roof carries the
//! cooling fans, exhaust, hatches, horn and antennas. The underframe
//! carries the fuel tank, battery boxes, air reservoirs, cooler group and
//! BP10 bogies with 1.016 m wheels.

use super::hst_livery::{self, HST_STATIONS};
use super::mesh::VehicleColors;
use super::parts::*;
use super::*;

/// Build the Class 43 power car. `dir` is +1 when the cab faces the front
/// of the train (leading power car) and -1 when it faces the rear.
pub(super) fn build_power_car(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    c: &VehicleColors,
    l: f32,
    dir: f32,
    car_index: usize,
) {
    let half = l * 0.5;
    let half_w = 1.37;
    let wheel_r = 0.508;
    let bogie_z = 6.45;
    let axles = [-1.295, 1.295];
    let leading = dir > 0.0;

    // --- Bogies and underframe ---------------------------------------------
    bogie(
        p, meshes, c, bogie_z, &axles, wheel_r, true, true, car_index, 1, dir,
    );
    bogie(
        p, meshes, c, -bogie_z, &axles, wheel_r, true, true, car_index, 0, dir,
    );
    for end in [-1.0_f32, 1.0] {
        let bz = end * bogie_z;
        for side in [-1.0_f32, 1.0] {
            // Sandboxes above each bogie and yaw dampers beside the frame.
            cub(
                p,
                meshes,
                &c.underframe,
                [0.34, 0.42, 0.46],
                [side * 1.08, 0.86, bz + end * 0.95],
            );
            cub(
                p,
                meshes,
                &c.dark,
                [0.38, 0.05, 0.50],
                [side * 1.08, 1.08, bz + end * 0.95],
            );
            beam(
                p,
                meshes,
                &c.dark,
                0.035,
                Vec3::new(side * 1.02, 0.92, bz + end * 0.55),
                Vec3::new(side * 1.02, 1.12, bz + end * 1.25),
            );
            beam(
                p,
                meshes,
                &c.steel,
                0.028,
                Vec3::new(side * 1.02, 0.86, bz + end * 0.55),
                Vec3::new(side * 1.02, 1.06, bz + end * 1.25),
            );
        }
    }
    // Main solebar and underframe equipment.
    cub(
        p,
        meshes,
        &c.underframe,
        [2.52, 0.16, 16.4],
        [0.0, 1.05, 0.0],
    );
    // Centre fuel tank with straps, filler and sight gauge.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.72, 0.72, 4.6],
        [0.0, 0.68, 0.0],
    );
    cub(p, meshes, &c.dark, [1.78, 0.08, 4.66], [0.0, 0.36, 0.0]);
    for z in [-1.6_f32, -0.55, 0.55, 1.6] {
        cub(p, meshes, &c.dark, [1.78, 0.74, 0.10], [0.0, 0.68, z]);
    }
    cyl(
        p,
        meshes,
        &c.steel,
        0.07,
        0.12,
        [0.62, 1.06, 1.35],
        Quat::IDENTITY,
    );
    cub(p, meshes, &c.steel, [0.05, 0.30, 0.10], [0.88, 0.68, 0.0]);
    // Cooler group under the radiator grilles.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.92, 0.56, 1.55],
        [0.0, 0.74, -1.65],
    );
    for side in [-1.0_f32, 1.0] {
        for k in 0..5 {
            let y = 0.52 + k as f32 * 0.10;
            cub(
                p,
                meshes,
                &c.dark,
                [0.04, 0.045, 1.45],
                [side * 0.975, y, -1.65],
            );
        }
    }
    // Air reservoirs, battery boxes and equipment cases along both sides.
    for side in [-1.0_f32, 1.0] {
        for z in [-2.75_f32, -3.85] {
            cyl(
                p,
                meshes,
                &c.steel,
                0.22,
                1.02,
                [side * 0.94, 0.74, z],
                front_rot(),
            );
            ring(
                p,
                meshes,
                &c.dark,
                0.215,
                0.245,
                Vec3::new(side * 0.94, 0.74, z - 0.30),
                Quat::from_rotation_x(std::f32::consts::FRAC_PI_2),
            );
            ring(
                p,
                meshes,
                &c.dark,
                0.215,
                0.245,
                Vec3::new(side * 0.94, 0.74, z + 0.30),
                Quat::from_rotation_x(std::f32::consts::FRAC_PI_2),
            );
        }
        // Battery box behind the fuel tank.
        cub(
            p,
            meshes,
            &c.underframe,
            [0.62, 0.50, 1.10],
            [side * 0.95, 0.80, 3.25],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [0.66, 0.05, 1.14],
            [side * 0.95, 1.06, 3.25],
        );
        for z in [2.85_f32, 3.65] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.04, 0.12, 0.08],
                [side * 1.27, 0.86, z],
            );
        }
        // Equipment case ahead of the rear bogie.
        cub(
            p,
            meshes,
            &c.underframe,
            [0.58, 0.46, 1.10],
            [side * 0.95, 0.82, -4.75],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [0.62, 0.05, 1.14],
            [side * 0.95, 1.06, -4.75],
        );
        // Equipment trunking and pipes along the solebar.
        beam(
            p,
            meshes,
            &c.dark,
            0.045,
            Vec3::new(side * 1.18, 0.96, -7.4),
            Vec3::new(side * 1.18, 0.96, 7.4),
        );
        beam(
            p,
            meshes,
            &c.steel,
            0.028,
            Vec3::new(side * 1.12, 0.86, -7.2),
            Vec3::new(side * 1.12, 0.86, 7.2),
        );
        // Step below the cab door.
        cub(
            p,
            meshes,
            &c.steel,
            [0.34, 0.05, 0.86],
            [side * 1.18, 0.62, 4.30],
        );
        for z in [3.95_f32, 4.65] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.06, 0.34, 0.10],
                [side * 1.08, 0.80, z],
            );
        }
    }
    // Exhaust silencer under the rear of the engine room.
    cub(
        p,
        meshes,
        &c.underframe,
        [1.10, 0.48, 1.25],
        [0.0, 0.80, -5.55],
    );
    for z in [-6.05_f32, -5.05] {
        cub(p, meshes, &c.dark, [1.16, 0.52, 0.08], [0.0, 0.80, z]);
    }
    beam(
        p,
        meshes,
        &c.steel,
        0.09,
        Vec3::new(0.0, 1.02, -5.55),
        Vec3::new(0.0, 3.70, -5.55),
    );

    // --- Body shell with the InterCity Swallow livery ----------------------
    let body_mat = c.hst_body.as_ref().unwrap_or(&c.body);
    p.spawn((
        Mesh3d(meshes.add(hst_body_mesh())),
        MeshMaterial3d(body_mat.clone()),
        Transform::default(),
    ));

    // --- Nose: windscreen, wipers, headlight band, lamps and grille --------
    // Black rubber windscreen surround and the raked glass.
    spawn_nose_panel(
        p,
        meshes,
        &c.dark,
        NosePanel {
            x_centre: 0.0,
            y0: 2.73,
            y1: 3.66,
            hw_bottom: 1.04,
            hw_top: 0.94,
            corner: 0.18,
            offset: 0.008,
        },
    );
    spawn_nose_panel(
        p,
        meshes,
        &c.glass,
        NosePanel {
            x_centre: 0.0,
            y0: 2.79,
            y1: 3.60,
            hw_bottom: 0.97,
            hw_top: 0.87,
            corner: 0.14,
            offset: 0.016,
        },
    );
    // Black vent strip below the windscreen.
    spawn_nose_panel(
        p,
        meshes,
        &c.dark,
        NosePanel {
            x_centre: 0.0,
            y0: 2.66,
            y1: 2.73,
            hw_bottom: 0.86,
            hw_top: 0.86,
            corner: 0.02,
            offset: 0.012,
        },
    );
    // Two wipers parked on the secondman's (right) side of the glass.
    for (a, b) in [
        ((0.60_f32, 2.84_f32), (0.16_f32, 3.38_f32)),
        ((0.80, 2.84), (0.50, 3.22)),
    ] {
        if let (Some(pa), Some(pb)) = (nose_point(a.0, a.1, 0.040), nose_point(b.0, b.1, 0.040)) {
            beam(p, meshes, &c.dark, 0.016, pa, pb);
            // Pivot boss at the base of the arm.
            if let Some(pv) = nose_point(a.0, a.1, 0.030) {
                cyl(
                    p,
                    meshes,
                    &c.dark,
                    0.030,
                    0.04,
                    [pv.x, pv.y, pv.z],
                    front_rot(),
                );
            }
        }
    }
    // Headlight band across the nose front.
    spawn_nose_panel(
        p,
        meshes,
        &c.body,
        NosePanel {
            x_centre: 0.0,
            y0: 1.88,
            y1: 2.16,
            hw_bottom: 1.02,
            hw_top: 1.02,
            corner: 0.06,
            offset: 0.014,
        },
    );
    // Centre grille with vertical slats and a horizontal divider.
    spawn_nose_panel(
        p,
        meshes,
        &c.dark,
        NosePanel {
            x_centre: 0.0,
            y0: 1.90,
            y1: 2.14,
            hw_bottom: 0.42,
            hw_top: 0.42,
            corner: 0.02,
            offset: 0.020,
        },
    );
    for k in 0..17 {
        let x = -0.38 + k as f32 * 0.0475;
        if let Some(z) = hst_livery::nose_surface_z(x, 2.02) {
            cub(
                p,
                meshes,
                &c.steel,
                [0.016, 0.22, 0.030],
                [x, 2.02, z + 0.030],
            );
        }
    }
    if let Some(z) = hst_livery::nose_surface_z(0.0, 2.02) {
        cub(
            p,
            meshes,
            &c.dark,
            [0.84, 0.022, 0.036],
            [0.0, 2.02, z + 0.034],
        );
    }
    // Lamp pods and twin round lamps on each side.
    for side in [-1.0_f32, 1.0] {
        spawn_nose_panel(
            p,
            meshes,
            &c.dark,
            NosePanel {
                x_centre: side * 0.72,
                y0: 1.90,
                y1: 2.14,
                hw_bottom: 0.30,
                hw_top: 0.30,
                corner: 0.10,
                offset: 0.018,
            },
        );
        let lamps = [
            (side * 0.62, 2.02, 0.092, leading),
            (side * 0.86, 2.02, 0.072, leading),
        ];
        for (x, y, r, is_head) in lamps {
            let Some(z) = hst_livery::nose_surface_z(x, y) else {
                continue;
            };
            // Chrome bezel, dark recess and lens.
            cyl(
                p,
                meshes,
                &c.steel,
                r + 0.016,
                0.030,
                [x, y, z + 0.036],
                front_rot(),
            );
            cyl(
                p,
                meshes,
                &c.dark,
                r + 0.004,
                0.034,
                [x, y, z + 0.042],
                front_rot(),
            );
            let lens = if leading {
                &c.lamp
            } else if is_head {
                &c.lamp_off
            } else {
                &c.tail
            };
            cyl(p, meshes, lens, r, 0.036, [x, y, z + 0.048], front_rot());
        }
    }
    // Coupler cover panel in the yellow lower nose.
    spawn_nose_panel(
        p,
        meshes,
        &c.dark,
        NosePanel {
            x_centre: 0.0,
            y0: 1.23,
            y1: 1.77,
            hw_bottom: 0.38,
            hw_top: 0.38,
            corner: 0.03,
            offset: 0.010,
        },
    );
    spawn_nose_panel(
        p,
        meshes,
        &c.accent,
        NosePanel {
            x_centre: 0.0,
            y0: 1.26,
            y1: 1.74,
            hw_bottom: 0.35,
            hw_top: 0.35,
            corner: 0.025,
            offset: 0.016,
        },
    );
    if let Some(z) = hst_livery::nose_surface_z(0.0, 1.30) {
        cub(
            p,
            meshes,
            &c.dark,
            [0.16, 0.035, 0.03],
            [0.0, 1.30, z + 0.03],
        );
    }
    // Lower valance, coupling box and air hoses under the nose.
    cub(p, meshes, &c.dark, [1.78, 0.14, 0.52], [0.0, 1.08, 8.42]);
    cub(
        p,
        meshes,
        &c.underframe,
        [0.44, 0.22, 0.36],
        [0.0, 0.94, 8.56],
    );
    beam(
        p,
        meshes,
        &c.steel,
        0.045,
        Vec3::new(0.0, 0.94, 8.72),
        Vec3::new(0.0, 0.72, 8.78),
    );
    for sx in [-0.24_f32, 0.24] {
        beam_chain(
            p,
            meshes,
            &c.rubber,
            0.030,
            &[
                Vec3::new(sx, 0.98, 8.50),
                Vec3::new(sx * 1.1, 0.82, 8.66),
                Vec3::new(sx * 1.2, 0.58, 8.70),
            ],
        );
    }
    // Horn pair on the cab roof and a whip antenna.
    cub(p, meshes, &c.dark, [0.42, 0.06, 0.20], [0.0, 3.80, 6.55]);
    for sx in [-0.15_f32, 0.15] {
        beam(
            p,
            meshes,
            &c.steel,
            0.030,
            Vec3::new(sx, 3.83, 6.55),
            Vec3::new(sx, 3.88, 6.92),
        );
        cyl(
            p,
            meshes,
            &c.steel,
            0.055,
            0.10,
            [sx, 3.88, 6.95],
            front_rot(),
        );
    }
    cyl(
        p,
        meshes,
        &c.dark,
        0.010,
        0.85,
        [0.0, 4.28, 5.55],
        Quat::IDENTITY,
    );
    cub(p, meshes, &c.dark, [0.10, 0.05, 0.10], [0.0, 3.86, 5.55]);

    // --- Sides: windows, doors, louvres, grilles and lettering -------------
    for side in [-1.0_f32, 1.0] {
        let sx = side * (half_w + 0.008);
        // Cab side window: slanted front edge, rounded corners.
        spawn_side_panel(
            p,
            meshes,
            &c.dark,
            SidePanel {
                side,
                x: side * (half_w + 0.010),
                z_rear: 5.02,
                z_front_bottom: 5.98,
                z_front_top: 5.74,
                y0: 2.68,
                y1: 3.46,
                corner: 0.12,
            },
        );
        spawn_side_panel(
            p,
            meshes,
            &c.glass,
            SidePanel {
                side,
                x: side * (half_w + 0.016),
                z_rear: 5.07,
                z_front_bottom: 5.93,
                z_front_top: 5.70,
                y0: 2.73,
                y1: 3.41,
                corner: 0.09,
            },
        );
        // Cab door with its window, seams, handle, hinges and handrails.
        let dz = 4.30;
        let dx = side * (half_w + 0.012);
        cub(p, meshes, &c.body, [0.030, 0.88, 0.90], [dx, 3.01, dz]);
        cub(
            p,
            meshes,
            &c.white,
            [0.032, 0.12, 0.90],
            [dx + side * 0.001, 2.51, dz],
        );
        cub(
            p,
            meshes,
            &c.stripe,
            [0.032, 0.16, 0.90],
            [dx + side * 0.001, 2.37, dz],
        );
        cub(p, meshes, &c.band, [0.030, 1.12, 0.90], [dx, 1.73, dz]);
        for z in [dz - 0.46, dz + 0.46] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.038, 2.30, 0.022],
                [dx + side * 0.002, 2.31, z],
            );
        }
        cub(
            p,
            meshes,
            &c.dark,
            [0.038, 0.022, 0.94],
            [dx + side * 0.002, 3.46, dz],
        );
        spawn_side_panel(
            p,
            meshes,
            &c.dark,
            SidePanel {
                side,
                x: side * (half_w + 0.024),
                z_rear: 4.06,
                z_front_bottom: 4.54,
                z_front_top: 4.54,
                y0: 2.84,
                y1: 3.38,
                corner: 0.07,
            },
        );
        spawn_side_panel(
            p,
            meshes,
            &c.glass,
            SidePanel {
                side,
                x: side * (half_w + 0.030),
                z_rear: 4.10,
                z_front_bottom: 4.50,
                z_front_top: 4.50,
                y0: 2.88,
                y1: 3.34,
                corner: 0.05,
            },
        );
        cub(
            p,
            meshes,
            &c.steel,
            [0.04, 0.035, 0.16],
            [side * (half_w + 0.045), 2.34, 4.66],
        );
        for hy in [1.65_f32, 3.05] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.03, 0.12, 0.05],
                [side * (half_w + 0.040), hy, 3.86],
            );
        }
        handrail(
            p,
            meshes,
            c,
            side * (half_w + 0.060),
            1.62,
            3.32,
            4.84,
            0.045,
        );
        handrail(
            p,
            meshes,
            c,
            side * (half_w + 0.060),
            1.62,
            3.32,
            4.72,
            0.045,
        );
        // Number decal behind the cab door and the small red plate below.
        if let Some(number) = c.hst_number.as_ref() {
            decal_quad(
                p,
                meshes,
                number,
                0.62,
                0.31,
                [side * (half_w + 0.020), 1.88, 3.55],
                [side, 0.0, 0.0],
            );
        }
        cub(
            p,
            meshes,
            &c.stripe,
            [0.018, 0.15, 0.13],
            [side * (half_w + 0.014), 1.55, 3.55],
        );
        cub(
            p,
            meshes,
            &c.white,
            [0.020, 0.08, 0.06],
            [side * (half_w + 0.018), 1.55, 3.55],
        );
        // Cantrail louvre strip along the top of the body side.
        cub(
            p,
            meshes,
            &c.dark,
            [0.022, 0.28, 12.9],
            [side * (half_w + 0.006), 3.56, -1.72],
        );
        for k in 0..7 {
            let y = 3.44 + k as f32 * 0.040;
            cub(
                p,
                meshes,
                &c.steel,
                [0.032, 0.016, 12.86],
                [side * (half_w + 0.020), y, -1.72],
            );
        }
        for z in [
            4.70_f32, 3.20, 1.70, 0.20, -1.30, -2.80, -4.30, -5.80, -7.30,
        ] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.036, 0.30, 0.030],
                [side * (half_w + 0.024), 3.56, z],
            );
        }
        // Engine room panel seams.
        for z in [
            3.00_f32, 1.80, 0.60, -0.60, -2.50, -3.40, -5.20, -6.40, -7.60,
        ] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.016, 2.20, 0.018],
                [side * (half_w + 0.006), 2.30, z],
            );
        }
        // Radiator grille with horizontal slats and a steel frame.
        let gz = -1.65;
        cub(
            p,
            meshes,
            &c.dark,
            [0.030, 1.60, 1.40],
            [side * (half_w + 0.010), 2.75, gz],
        );
        for k in 0..18 {
            let y = 2.00 + k as f32 * 0.088;
            cub(
                p,
                meshes,
                &c.steel,
                [0.046, 0.026, 1.34],
                [side * (half_w + 0.026), y, gz],
            );
        }
        for y in [1.95_f32, 3.55] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.052, 0.05, 1.48],
                [side * (half_w + 0.024), y, gz],
            );
        }
        for z in [-0.95_f32, -2.35] {
            cub(
                p,
                meshes,
                &c.steel,
                [0.052, 1.65, 0.05],
                [side * (half_w + 0.024), 2.75, z],
            );
        }
        // INTERCITY lettering and swallow emblem on the dark grey upper body.
        if let Some(lettering) = c.hst_lettering.as_ref() {
            let mat = if side > 0.0 {
                c.hst_lettering_right.as_ref().unwrap_or(lettering)
            } else {
                lettering
            };
            decal_quad(
                p,
                meshes,
                mat,
                2.64,
                0.66,
                [side * (half_w + 0.018), 3.06, 1.55],
                [side, 0.0, 0.0],
            );
        }
        // Guard's door behind the radiator grille.
        let gdz = -4.55;
        let gdx = side * (half_w + 0.012);
        cub(p, meshes, &c.body, [0.030, 0.88, 0.84], [gdx, 3.01, gdz]);
        cub(
            p,
            meshes,
            &c.white,
            [0.032, 0.12, 0.84],
            [gdx + side * 0.001, 2.51, gdz],
        );
        cub(
            p,
            meshes,
            &c.stripe,
            [0.032, 0.16, 0.84],
            [gdx + side * 0.001, 2.37, gdz],
        );
        cub(p, meshes, &c.cream, [0.030, 1.12, 0.84], [gdx, 1.73, gdz]);
        for z in [gdz - 0.43, gdz + 0.43] {
            cub(
                p,
                meshes,
                &c.dark,
                [0.038, 2.30, 0.022],
                [gdx + side * 0.002, 2.31, z],
            );
        }
        spawn_side_panel(
            p,
            meshes,
            &c.dark,
            SidePanel {
                side,
                x: side * (half_w + 0.024),
                z_rear: gdz - 0.24,
                z_front_bottom: gdz + 0.24,
                z_front_top: gdz + 0.24,
                y0: 2.84,
                y1: 3.38,
                corner: 0.08,
            },
        );
        spawn_side_panel(
            p,
            meshes,
            &c.glass,
            SidePanel {
                side,
                x: side * (half_w + 0.030),
                z_rear: gdz - 0.20,
                z_front_bottom: gdz + 0.20,
                z_front_top: gdz + 0.20,
                y0: 2.88,
                y1: 3.34,
                corner: 0.06,
            },
        );
        handrail(
            p,
            meshes,
            c,
            side * (half_w + 0.060),
            1.62,
            3.32,
            gdz + 0.52,
            0.045,
        );
        cub(
            p,
            meshes,
            &c.steel,
            [0.04, 0.035, 0.14],
            [side * (half_w + 0.045), 2.30, gdz - 0.30],
        );
        if let Some(guard) = c.hst_guard.as_ref() {
            decal_quad(
                p,
                meshes,
                guard,
                0.42,
                0.16,
                [side * (half_w + 0.020), 1.72, -5.65],
                [side, 0.0, 0.0],
            );
        }
        // Small louvre panel on the rear engine room side.
        for k in 0..5 {
            let y = 2.55 + k as f32 * 0.09;
            cub(
                p,
                meshes,
                &c.dark,
                [0.028, 0.030, 0.80],
                [side * (half_w + 0.014), y, -6.55],
            );
        }
        let _ = sx;
    }

    // --- Rear end: gangway to the Mk3 coach, no buffers --------------------
    cub(
        p,
        meshes,
        &c.dark,
        [2.50, 2.30, 0.06],
        [0.0, 2.35, -half + 0.02],
    );
    // Rubber gangway bellows reaching across the gap to the coach.
    let rear_face = -8.65f32;
    cub(
        p,
        meshes,
        &c.rubber,
        [1.28, 1.86, 0.65],
        [0.0, 2.46, rear_face - 0.325],
    );
    for k in 0..7 {
        cub(
            p,
            meshes,
            &c.dark,
            [1.34, 1.92, 0.035],
            [0.0, 2.46, rear_face - 0.05 - k as f32 * 0.09],
        );
    }
    cub(
        p,
        meshes,
        &c.body,
        [1.46, 0.17, 0.62],
        [0.0, 3.44, rear_face - 0.31],
    );
    cub(
        p,
        meshes,
        &c.underframe,
        [1.44, 0.12, 0.60],
        [0.0, 1.46, rear_face - 0.30],
    );
    // Drawbar and air hoses under the gangway.
    cub(
        p,
        meshes,
        &c.dark,
        [0.34, 0.26, 0.46],
        [0.0, 1.05, rear_face - 0.28],
    );
    for sx in [-0.28_f32, 0.28] {
        beam_chain(
            p,
            meshes,
            &c.rubber,
            0.030,
            &[
                Vec3::new(sx, 1.02, -half - 0.04),
                Vec3::new(sx * 1.1, 0.86, -half - 0.22),
                Vec3::new(sx * 1.2, 0.62, -half - 0.26),
            ],
        );
    }

    // --- Roof: cooling fans, exhaust, hatches, vents and antennas ----------
    roof_fan(p, meshes, c, 0.0, 3.86, -1.35, 0.50);
    roof_fan(p, meshes, c, 0.0, 3.86, -2.45, 0.50);
    roof_fan(p, meshes, c, 0.0, 3.86, 0.85, 0.38);
    // Exhaust silencer housing with two dark outlets.
    cub(
        p,
        meshes,
        &c.underframe,
        [0.92, 0.16, 1.10],
        [0.0, 3.92, -5.00],
    );
    cub(p, meshes, &c.dark, [1.00, 0.06, 1.18], [0.0, 3.84, -5.00]);
    for sx in [-0.22_f32, 0.22] {
        cub(p, meshes, &c.dark, [0.30, 0.10, 0.62], [sx, 4.02, -5.00]);
        cub(
            p,
            meshes,
            &c.underframe,
            [0.24, 0.04, 0.54],
            [sx, 4.08, -5.00],
        );
    }
    // Roof hatches and panel seams.
    for z in [-7.35_f32, -6.25, -3.55, -0.15, 1.25, 2.55, 3.75] {
        cub(p, meshes, &c.steel, [1.18, 0.035, 0.92], [0.0, 3.885, z]);
        cub(
            p,
            meshes,
            &c.dark,
            [1.24, 0.030, 0.045],
            [0.0, 3.895, z + 0.46],
        );
        cub(
            p,
            meshes,
            &c.dark,
            [1.24, 0.030, 0.045],
            [0.0, 3.895, z - 0.46],
        );
    }
    for sx in [-0.68_f32, 0.68] {
        for z in [-7.9_f32, -5.6, -3.0, 0.4, 2.0, 4.4] {
            cub(p, meshes, &c.dark, [0.09, 0.06, 0.16], [sx, 3.86, z]);
        }
    }
    // Small vent and antennas near the rear and cab.
    cub(p, meshes, &c.dark, [0.42, 0.08, 0.56], [-0.34, 3.88, 4.35]);
    cyl(
        p,
        meshes,
        &c.steel,
        0.012,
        0.62,
        [-0.42, 4.18, -7.75],
        Quat::IDENTITY,
    );
    cyl(
        p,
        meshes,
        &c.steel,
        0.055,
        0.10,
        [0.46, 3.93, 4.20],
        Quat::IDENTITY,
    );
}

// --- Geometry helpers -------------------------------------------------------

struct NosePanel {
    x_centre: f32,
    y0: f32,
    y1: f32,
    hw_bottom: f32,
    hw_top: f32,
    corner: f32,
    offset: f32,
}

struct SidePanel {
    side: f32,
    x: f32,
    z_rear: f32,
    z_front_bottom: f32,
    z_front_top: f32,
    y0: f32,
    y1: f32,
    corner: f32,
}

fn nose_point(x: f32, y: f32, offset: f32) -> Option<Vec3> {
    hst_livery::nose_surface_z(x, y).map(|z| Vec3::new(x, y, z + offset))
}

/// Rounded convex quad outline in 2D. Corners are in counter-clockwise
/// order; each corner is replaced by a quadratic curve.
fn rounded_quad_outline(corners: [(f32, f32); 4], radius: f32, steps: usize) -> Vec<(f32, f32)> {
    let mut out = Vec::new();
    let n = corners.len();
    for i in 0..n {
        let prev = corners[(i + n - 1) % n];
        let cur = corners[i];
        let next = corners[(i + 1) % n];
        let d1 = (prev.0 - cur.0, prev.1 - cur.1);
        let l1 = (d1.0 * d1.0 + d1.1 * d1.1).sqrt().max(1e-6);
        let d2 = (next.0 - cur.0, next.1 - cur.1);
        let l2 = (d2.0 * d2.0 + d2.1 * d2.1).sqrt().max(1e-6);
        let r = radius.min(l1 * 0.45).min(l2 * 0.45);
        let p0 = (cur.0 + d1.0 / l1 * r, cur.1 + d1.1 / l1 * r);
        let p1 = (cur.0 + d2.0 / l2 * r, cur.1 + d2.1 / l2 * r);
        for k in 0..=steps {
            let t = k as f32 / steps as f32;
            let mt = 1.0 - t;
            let x = mt * mt * p0.0 + 2.0 * mt * t * cur.0 + t * t * p1.0;
            let y = mt * mt * p0.1 + 2.0 * mt * t * cur.1 + t * t * p1.1;
            out.push((x, y));
        }
    }
    out
}

fn nose_panel_mesh(panel: &NosePanel) -> Mesh {
    let corners = [
        (panel.x_centre - panel.hw_bottom, panel.y0),
        (panel.x_centre + panel.hw_bottom, panel.y0),
        (panel.x_centre + panel.hw_top, panel.y1),
        (panel.x_centre - panel.hw_top, panel.y1),
    ];
    let outline = rounded_quad_outline(corners, panel.corner, 5);
    let centre = (panel.x_centre, (panel.y0 + panel.y1) * 0.5);
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut normals: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    let mut add = |x: f32, y: f32| -> u32 {
        let z = hst_livery::nose_surface_z(x, y).unwrap_or(8.75) + panel.offset;
        let eps = 0.02;
        let zx0 = hst_livery::nose_surface_z(x - eps, y).unwrap_or(z);
        let zx1 = hst_livery::nose_surface_z(x + eps, y).unwrap_or(z);
        let zy0 = hst_livery::nose_surface_z(x, y - eps).unwrap_or(z);
        let zy1 = hst_livery::nose_surface_z(x, y + eps).unwrap_or(z);
        let dzdx = (zx1 - zx0) / (2.0 * eps);
        let dzdy = (zy1 - zy0) / (2.0 * eps);
        let n = Vec3::new(-dzdx, -dzdy, 1.0).normalize_or_zero();
        positions.push([x, y, z]);
        normals.push([n.x, n.y, n.z]);
        (positions.len() - 1) as u32
    };
    let c_idx = add(centre.0, centre.1);
    let rim_start = 1u32;
    for &(x, y) in &outline {
        add(x, y);
    }
    let m = outline.len() as u32;
    for i in 0..m {
        let a = rim_start + i;
        let b = rim_start + (i + 1) % m;
        indices.extend_from_slice(&[c_idx, a, b]);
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

fn spawn_nose_panel(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    material: &Handle<StandardMaterial>,
    panel: NosePanel,
) {
    p.spawn((
        Mesh3d(meshes.add(nose_panel_mesh(&panel))),
        MeshMaterial3d(material.clone()),
        Transform::default(),
    ));
}

fn side_panel_mesh(panel: &SidePanel) -> Mesh {
    let corners = [
        (panel.z_rear, panel.y0),
        (panel.z_front_bottom, panel.y0),
        (panel.z_front_top, panel.y1),
        (panel.z_rear, panel.y1),
    ];
    let outline = rounded_quad_outline(corners, panel.corner, 5);
    let centre = (
        (panel.z_rear + panel.z_front_bottom.min(panel.z_front_top)) * 0.5,
        (panel.y0 + panel.y1) * 0.5,
    );
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut normals: Vec<[f32; 3]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    let mut add = |z: f32, y: f32| -> u32 {
        positions.push([panel.x, y, z]);
        normals.push([panel.side, 0.0, 0.0]);
        (positions.len() - 1) as u32
    };
    let c_idx = add(centre.0, centre.1);
    let rim_start = 1u32;
    for &(z, y) in &outline {
        add(z, y);
    }
    let m = outline.len() as u32;
    for i in 0..m {
        let a = rim_start + i;
        let b = rim_start + (i + 1) % m;
        indices.extend_from_slice(&[c_idx, a, b]);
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

fn spawn_side_panel(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    material: &Handle<StandardMaterial>,
    panel: SidePanel,
) {
    p.spawn((
        Mesh3d(meshes.add(side_panel_mesh(&panel))),
        MeshMaterial3d(material.clone()),
        Transform::default(),
    ));
}

/// A textured quad that reads left to right from the viewer's side in the
/// game's mirrored view. `facing` is the outward normal: `[±1, 0, 0]` for
/// the body sides or `[0, 0, ±1]` for the ends.
fn decal_quad(
    p: &mut ChildSpawnerCommands,
    meshes: &mut Assets<Mesh>,
    material: &Handle<StandardMaterial>,
    width: f32,
    height: f32,
    pos: [f32; 3],
    facing: [f32; 3],
) {
    let hw = width * 0.5;
    let hh = height * 0.5;
    let (positions, normals) = if facing[0] > 0.5 {
        // Right side (+X): image left at the rear (-Z), right at the front.
        (
            vec![
                [0.0, hh, -hw],
                [0.0, hh, hw],
                [0.0, -hh, hw],
                [0.0, -hh, -hw],
            ],
            vec![[1.0, 0.0, 0.0]; 4],
        )
    } else if facing[0] < -0.5 {
        // Left side (-X): image left at the front (+Z), right at the rear.
        (
            vec![
                [0.0, hh, hw],
                [0.0, hh, -hw],
                [0.0, -hh, -hw],
                [0.0, -hh, hw],
            ],
            vec![[-1.0, 0.0, 0.0]; 4],
        )
    } else if facing[2] >= 0.0 {
        // Front (+Z): image left at +X, right at -X.
        (
            vec![
                [hw, hh, 0.0],
                [-hw, hh, 0.0],
                [-hw, -hh, 0.0],
                [hw, -hh, 0.0],
            ],
            vec![[0.0, 0.0, 1.0]; 4],
        )
    } else {
        // Rear (-Z): image left at -X, right at +X.
        (
            vec![
                [-hw, hh, 0.0],
                [hw, hh, 0.0],
                [hw, -hh, 0.0],
                [-hw, -hh, 0.0],
            ],
            vec![[0.0, 0.0, -1.0]; 4],
        )
    };
    let uvs = vec![[0.0, 0.0], [1.0, 0.0], [1.0, 1.0], [0.0, 1.0]];
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_attribute(Mesh::ATTRIBUTE_NORMAL, normals);
    mesh.insert_attribute(Mesh::ATTRIBUTE_UV_0, uvs);
    mesh.insert_indices(Indices::U32(vec![0, 1, 2, 0, 2, 3]));
    p.spawn((
        Mesh3d(meshes.add(mesh)),
        MeshMaterial3d(material.clone()),
        Transform::from_xyz(pos[0], pos[1], pos[2]),
    ));
}

/// Lofted body shell with UVs for the livery texture: u runs from the rear
/// to the nose tip, v runs around the section from the left bottom corner
/// over the roof to the right bottom corner.
fn hst_body_mesh() -> Mesh {
    let stations = HST_STATIONS;
    let z_min = stations[0].0;
    let z_max = stations[stations.len() - 1].0;
    let n = body_section(1.0, 0.0, 1.0, 0.1, 0.0).len();
    let mut positions: Vec<[f32; 3]> = Vec::new();
    let mut uvs: Vec<[f32; 2]> = Vec::new();
    let mut indices: Vec<u32> = Vec::new();
    for &(z, w, y0, y1, sh, arch) in stations {
        let pts = body_section(w, y0, y1, sh, arch);
        let mut cum = vec![0.0f32];
        let mut total = 0.0f32;
        for pair in pts.windows(2) {
            total += ((pair[1].0 - pair[0].0).powi(2) + (pair[1].1 - pair[0].1).powi(2)).sqrt();
            cum.push(total);
        }
        let u = (z - z_min) / (z_max - z_min);
        for (i, &(x, y)) in pts.iter().enumerate() {
            positions.push([x, y, z]);
            uvs.push([u, cum[i] / total.max(1e-6)]);
        }
    }
    let rows = stations.len();
    for row in 0..rows - 1 {
        for i in 0..n - 1 {
            let a = (row * n + i) as u32;
            let b = (row * n + i + 1) as u32;
            let c = ((row + 1) * n + i) as u32;
            let d = ((row + 1) * n + i + 1) as u32;
            indices.extend_from_slice(&[a, c, b, b, c, d]);
        }
        // Bottom strip between the left and right bottom corners.
        let a = (row * n) as u32;
        let b = (row * n + n - 1) as u32;
        let c = ((row + 1) * n) as u32;
        let d = ((row + 1) * n + n - 1) as u32;
        indices.extend_from_slice(&[a, b, c, b, d, c]);
    }
    // Front cap (yellow lower nose).
    let last = (rows - 1) * n;
    let (fz, _fw, fy0, fy1, _, _) = stations[rows - 1];
    let f_centre = positions.len() as u32;
    positions.push([0.0, (fy0 + fy1) * 0.5, fz]);
    uvs.push([1.0, 0.04]);
    for i in 0..n {
        let j = (i + 1) % n;
        indices.extend_from_slice(&[f_centre, (last + j) as u32, (last + i) as u32]);
    }
    // Rear cap.
    let (rz, _rw, ry0, ry1, _, _) = stations[0];
    let r_centre = positions.len() as u32;
    positions.push([0.0, (ry0 + ry1) * 0.5, rz]);
    uvs.push([0.0, 0.5]);
    for i in 0..n {
        let j = (i + 1) % n;
        indices.extend_from_slice(&[r_centre, i as u32, j as u32]);
    }
    let mut mesh = Mesh::new(
        PrimitiveTopology::TriangleList,
        RenderAssetUsages::RENDER_WORLD | RenderAssetUsages::MAIN_WORLD,
    );
    mesh.insert_attribute(Mesh::ATTRIBUTE_POSITION, positions);
    mesh.insert_attribute(Mesh::ATTRIBUTE_UV_0, uvs);
    mesh.insert_indices(Indices::U32(indices));
    mesh.compute_normals();
    mesh
}
