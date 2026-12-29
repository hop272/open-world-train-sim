// Port of the Rust Open World mode's builders for the GB Railfreight Class 66
// and the preserved BR Class 08 shunter (src/train_build_a.rs, main-rc
// 110c67de). Same parts, dimensions, colours and decal placements.
#include "train_rb.h"

#include <algorithm>
#include <cmath>

namespace tcore {

void build_class66(Rb& R, const VC& c, float l) {
    const float half = l * 0.5f;
    const float half_w = 1.325f;
    const float end = half - 0.03f;
    const float bogie_z = 6.63f;
    const float wheel_r = 0.533f;

    // --- Bogies and underframe ---------------------------------------------
    bogie(R, c, bogie_z, {-2.0f, 0.0f, 2.0f}, wheel_r, true, false);
    bogie(R, c, -bogie_z, {-2.0f, 0.0f, 2.0f}, wheel_r, true, false);
    R.cub(c.underframe, V3(2.52f, 0.34f, l - 0.7f), V3(0.0f, 1.15f, 0.0f));
    // Central fuel tank with straps, filler and gauge.
    R.cub(c.underframe, V3(1.74f, 0.86f, 4.3f), V3(0.0f, 0.78f, 0.0f));
    for (float z : {-1.55f, 1.55f}) {
        R.cub(c.dark, V3(1.80f, 0.075f, 0.13f), V3(0.0f, 0.82f, z));
    }
    R.cyl(c.steel, 0.06f, 0.10f, V3(0.58f, 1.24f, 1.20f), Basis());
    // Air reservoirs, battery boxes and electrical equipment cases.
    for (float side : {-1.0f, 1.0f}) {
        R.cyl(c.steel, 0.255f, 1.85f, V3(side * 0.94f, 0.72f, -2.95f), front_rot());
        for (float z : {-3.80f, -2.10f}) {
            R.cyl(c.dark, 0.245f, 0.09f, V3(side * 0.94f, 0.72f, z), front_rot());
        }
        R.cub(c.underframe, V3(0.56f, 0.64f, 1.05f), V3(side * 0.95f, 0.82f, 4.35f));
        R.cub(c.dark, V3(0.60f, 0.055f, 1.09f), V3(side * 0.95f, 1.15f, 4.35f));
        // Lifting jack pads and pipe runs along the solebar.
        R.beam(c.steel, 0.035f, V3(side * 1.20f, 0.98f, -6.1f), V3(side * 1.20f, 0.98f, 6.1f));
        R.beam(c.dark, 0.028f, V3(side * 1.15f, 0.88f, -6.0f), V3(side * 1.15f, 0.88f, 6.0f));
        for (float z : {-4.9f, -4.35f, 4.35f, 4.9f}) {
            R.cub(c.steel, V3(0.30f, 0.06f, 0.30f), V3(side * 1.16f, 1.22f, z));
        }
        // Sand boxes above each bogie, with sand pipes to the rail.
        for (float z : {-8.0f, -6.65f, -5.30f, 5.30f, 6.65f, 8.0f}) {
            R.cub(c.dark, V3(0.36f, 0.48f, 0.42f), V3(side * 1.24f, 1.18f, z));
            R.beam(c.dark, 0.022f, V3(side * 1.18f, 0.94f, z), V3(side * 0.84f, 0.32f, z));
        }
    }
    // Main frame cross members and coupler pockets at both ends.
    for (float z : {-4.2f, 4.2f}) {
        R.cub(c.dark, V3(2.40f, 0.20f, 0.16f), V3(0.0f, 1.05f, z));
    }

    // --- Body shell: lower blue band and orange upper body ---------------
    R.body_loft(c.stripe, {{-end, 1.19f, 1.05f, 1.88f, 0.05f, 0.0f},
                           {-9.82f, 1.27f, 1.05f, 1.88f, 0.05f, 0.0f},
                           {-8.70f, half_w, 1.05f, 1.88f, 0.05f, 0.0f},
                           {8.70f, half_w, 1.05f, 1.88f, 0.05f, 0.0f},
                           {9.82f, 1.27f, 1.05f, 1.88f, 0.05f, 0.0f},
                           {end, 1.19f, 1.05f, 1.88f, 0.05f, 0.0f}});
    R.body_loft(c.body, {{-end, 1.19f, 1.86f, 2.42f, 0.12f, 0.03f},
                         {-9.72f, 1.25f, 1.86f, 2.57f, 0.16f, 0.05f},
                         {-8.94f, 1.28f, 1.86f, 2.64f, 0.18f, 0.06f},
                         {-8.78f, half_w, 1.86f, 2.66f, 0.18f, 0.06f},
                         {-8.70f, half_w, 1.86f, 3.56f, 0.30f, 0.12f},
                         {-8.56f, half_w, 1.86f, 3.72f, 0.32f, 0.14f},
                         {-6.78f, half_w, 1.86f, 3.72f, 0.32f, 0.14f},
                         {-6.64f, half_w, 1.86f, 3.58f, 0.30f, 0.13f},
                         {-6.48f, half_w, 1.86f, 3.56f, 0.30f, 0.13f},
                         {6.48f, half_w, 1.86f, 3.56f, 0.30f, 0.13f},
                         {6.64f, half_w, 1.86f, 3.58f, 0.30f, 0.13f},
                         {6.78f, half_w, 1.86f, 3.72f, 0.32f, 0.14f},
                         {8.56f, half_w, 1.86f, 3.72f, 0.32f, 0.14f},
                         {8.70f, half_w, 1.86f, 3.56f, 0.30f, 0.12f},
                         {8.78f, half_w, 1.86f, 2.66f, 0.18f, 0.06f},
                         {8.94f, 1.28f, 1.86f, 2.64f, 0.18f, 0.06f},
                         {9.72f, 1.25f, 1.86f, 2.57f, 0.16f, 0.05f},
                         {end, 1.19f, 1.86f, 2.42f, 0.12f, 0.03f}});
    // Roof caps over the long hood and over each cab.
    R.roof_cap(c.roof, {{-6.55f, half_w, 3.44f, 3.56f, 0.30f, 0.13f}, {6.55f, half_w, 3.44f, 3.56f, 0.30f, 0.13f}});
    for (float e : {-1.0f, 1.0f}) {
        float a, b;
        if (e < 0.0f) {
            a = -8.56f;
            b = -6.74f;
        } else {
            a = 6.74f;
            b = 8.56f;
        }
        R.roof_cap(c.roof, {{a, half_w, 3.60f, 3.72f, 0.32f, 0.14f}, {b, half_w, 3.60f, 3.72f, 0.32f, 0.14f}});
    }
    // Thin white and yellow lining between the blue and orange.
    for (float side : {-1.0f, 1.0f}) {
        float x = side * (half_w + 0.010f);
        R.cub(c.band, V3(0.022f, 0.070f, 19.1f), V3(x, 1.905f, 0.0f));
        R.cub(c.accent, V3(0.024f, 0.040f, 19.1f), V3(x + side * 0.001f, 1.970f, 0.0f));
    }

    // --- Sides: grilles, doors, glazing, handrails and lettering ----------
    for (float side : {-1.0f, 1.0f}) {
        float x = side * (half_w + 0.012f);
        // Dynamic-brake and radiator grilles along the long hood.
        const float grilles[5][3] = {
            {-5.25f, 1.15f, 1.24f}, {-2.95f, 1.25f, 1.24f}, {-0.55f, 1.25f, 1.24f},
            {1.75f, 1.25f, 1.24f},  {4.25f, 1.15f, 1.24f},
        };
        for (const auto& g : grilles) {
            side_grille(R, c, side, half_w, 2.93f, g[0], g[1], g[2], 9);
        }
        // Access doors and panel seams on the hood side.
        for (float z : {-6.25f, -3.95f, -1.65f, 0.65f, 3.05f, 5.25f}) {
            R.cub(c.dark, V3(0.028f, 1.38f, 0.042f), V3(x, 2.78f, z));
        }
        for (float z : {-6.1f, -4.8f, -2.2f, 0.8f, 3.2f, 4.7f, 5.9f}) {
            R.cub(c.steel, V3(0.036f, 0.10f, 0.03f), V3(x + side * 0.010f, 2.25f, z));
        }
        // Cab door near the back of each cab, with handrails and step.
        for (float e : {-1.0f, 1.0f}) {
            float dz = e * 7.02f;
            side_door(R, c, side, half_w, dz, 1.20f, 3.46f, c.body, 3.10f);
            R.cub(c.steel, V3(0.036f, 0.18f, 0.05f), V3(x + side * 0.014f, 2.42f, dz - e * 0.31f));
            handrail(R, c, side * (half_w + 0.055f), 1.55f, 3.36f, dz - 0.54f, 0.043f);
            handrail(R, c, side * (half_w + 0.055f), 1.55f, 3.36f, dz + 0.54f, 0.043f);
            // Footstep under the cab door.
            R.cub(c.steel, V3(0.34f, 0.05f, 0.80f), V3(side * 1.20f, 0.64f, dz));
            for (float zz : {dz - 0.32f, dz + 0.32f}) {
                R.cub(c.dark, V3(0.06f, 0.36f, 0.08f), V3(side * 1.10f, 0.84f, zz));
            }
            // Cab side glazing, two panes with a central divider.
            float zc = e * 7.86f;
            R.cub(c.dark, V3(0.045f, 0.78f, 1.05f), V3(side * (half_w + 0.016f), 3.16f, zc));
            for (float pane : {-0.24f, 0.24f}) {
                R.cub(c.glass, V3(0.054f, 0.68f, 0.42f), V3(side * (half_w + 0.026f), 3.16f, zc + pane));
            }
            R.cub(c.dark, V3(0.060f, 0.70f, 0.050f), V3(side * (half_w + 0.032f), 3.16f, zc));
            // Interior kick plate and grab rail at the cab front corner.
            handrail(R, c, side * (half_w - 0.02f), 2.10f, 3.42f, e * 8.62f, 0.045f);
        }
        // White GBRf lettering on the blue lower band and yellow number.
        if (c.side_lettering >= 0) {
            R.decal_quad(c.side_lettering, 5.7f, 0.60f, V3(side * (half_w + 0.019f), 1.44f, -1.95f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_subtitle >= 0) {
            R.decal_quad(c.side_subtitle, 2.5f, 0.22f, V3(side * (half_w + 0.020f), 1.44f, 2.30f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_number >= 0) {
            for (float e : {-1.0f, 1.0f}) {
                R.decal_quad(c.side_number, 1.20f, 0.40f, V3(side * (half_w + 0.022f), 2.45f, e * 7.84f),
                             V3(side, 0.0f, 0.0f));
            }
        }
    }

    // --- Ends: warning panels, windscreens, lights, rails, buffers --------
    for (float e : {-1.0f, 1.0f}) {
        float zf = e * (half - 0.015f);
        float zcab = e * 8.74f;
        // Yellow warning panel on the low nose and below the cab screen.
        R.cub(c.accent, V3(2.34f, 1.06f, 0.075f), V3(0.0f, 1.96f, zf));
        R.cub(c.accent, V3(2.34f, 0.58f, 0.07f), V3(0.0f, 2.61f, zcab));
        // Black windscreen surround with two glass panes and a centre pillar.
        R.cub(c.dark, V3(2.16f, 0.80f, 0.07f), V3(0.0f, 3.24f, zcab + e * 0.004f));
        for (float sx : {-0.53f, 0.53f}) {
            R.cub(c.glass, V3(0.94f, 0.67f, 0.055f), V3(sx, 3.24f, zcab + e * 0.045f));
        }
        R.cub(c.body, V3(0.11f, 0.80f, 0.10f), V3(0.0f, 3.24f, zcab + e * 0.03f));
        // Sun visor above the screen.
        R.cub(c.dark, V3(2.26f, 0.055f, 0.26f), V3(0.0f, 3.69f, zcab + e * 0.11f));
        // Wipers.
        for (float sx : {-0.53f, 0.53f}) {
            R.beam(c.dark, 0.014f, V3(sx - 0.28f, 2.94f, zcab + e * 0.085f),
                   V3(sx + 0.18f, 2.81f, zcab + e * 0.075f));
        }
        // Upper headlight cluster on the cab roof edge, plus centre marker.
        for (float sx : {-0.72f, 0.72f}) {
            R.cub(c.dark, V3(0.34f, 0.16f, 0.14f), V3(sx, 3.735f, zcab + e * 0.05f));
            for (float dx : {-0.075f, 0.075f}) {
                R.cub(c.lamp, V3(0.12f, 0.09f, 0.04f), V3(sx + dx, 3.735f, zcab + e * 0.125f));
            }
        }
        R.cub(c.dark, V3(0.22f, 0.13f, 0.13f), V3(0.0f, 3.735f, zcab + e * 0.04f));
        R.cub(c.lamp, V3(0.13f, 0.075f, 0.04f), V3(0.0f, 3.735f, zcab + e * 0.11f));
        // Lower marker and tail lights in the yellow nose.
        for (float sx : {-0.92f, 0.92f}) {
            R.cub(c.dark, V3(0.30f, 0.22f, 0.10f), V3(sx, 2.12f, e * (half + 0.03f)));
            R.cub(c.lamp, V3(0.15f, 0.105f, 0.04f), V3(sx - 0.055f, 2.12f, e * (half + 0.086f)));
            R.cub(c.tail, V3(0.085f, 0.105f, 0.04f), V3(sx + 0.075f, 2.12f, e * (half + 0.086f)));
        }
        // Number plate on the nose.
        R.cub(c.white, V3(0.74f, 0.23f, 0.035f), V3(0.0f, 2.38f, e * (half + 0.032f)));
        if (c.front_number >= 0) {
            R.decal_quad(c.front_number, 0.70f, 0.20f, V3(0.0f, 2.38f, e * (half + 0.052f)),
                         V3(0.0f, 0.0f, e));
        }
        // Front handrails, two pairs each side.
        for (float sx : {-1.19f, -1.00f, 1.00f, 1.19f}) {
            R.beam(c.steel, 0.021f, V3(sx, 1.44f, e * (half - 0.03f)), V3(sx, 3.46f, e * (half - 0.03f)));
            for (float y : {1.44f, 2.42f, 3.46f}) {
                R.beam(c.steel, 0.018f, V3(sx, y, e * (half - 0.03f)), V3(sx, y, e * (half - 0.12f)));
            }
        }
        // Step edges below the buffer beam and the buffers, coupling and hoses.
        R.cub(c.steel, V3(1.60f, 0.055f, 0.34f), V3(0.0f, 1.22f, e * (half - 0.10f)));
        buffer_beam(R, c, l, e, true, true, true, true);
        // Horns and antennas on the cab roof.
        for (float sx : {-0.34f, 0.34f}) {
            R.cyl(c.steel, 0.052f, 0.58f, V3(sx, 3.93f, e * (half - 1.62f)), rx(e * 0.20f));
            R.cub(c.dark, V3(0.16f, 0.09f, 0.26f), V3(sx, 3.80f, e * (half - 1.62f)));
        }
        R.cyl(c.steel, 0.015f, 0.62f, V3(0.44f, 4.12f, e * (half - 1.25f)), Basis());
    }

    // --- Roof equipment ----------------------------------------------------
    // Exhaust silencer and twin ports.
    roof_unit(R, c.underframe, 0.0f, 3.74f, -3.30f, V3(0.74f, 0.20f, 1.14f));
    for (float sx : {-0.19f, 0.19f}) {
        R.cyl(c.dark, 0.134f, 0.20f, V3(sx, 3.90f, -3.30f), Basis());
        R.ring(c.dark, 0.100f, 0.180f, V3(sx, 3.98f, -3.30f), Basis());
    }
    // Cooling group: three fans in a raised roof panel.
    R.cub(c.roof, V3(1.94f, 0.06f, 4.4f), V3(0.0f, 3.745f, 0.75f));
    {
        const float fans[3][2] = {{2.35f, 0.54f}, {0.95f, 0.54f}, {-0.55f, 0.46f}};
        for (const auto& f : fans) {
            roof_fan(R, c, 0.0f, 3.76f, f[0], f[1]);
        }
    }
    // Dynamic brake hatch, lifting points and roof seams.
    for (float z : {-5.3f, 3.55f, 5.35f}) {
        R.cub(c.steel, V3(1.34f, 0.05f, 1.10f), V3(0.0f, 3.74f, z));
        R.cub(c.dark, V3(1.42f, 0.040f, 0.055f), V3(0.0f, 3.755f, z + 0.55f));
        R.cub(c.dark, V3(1.42f, 0.040f, 0.055f), V3(0.0f, 3.755f, z - 0.55f));
    }
    for (float sx : {-0.70f, 0.70f}) {
        for (float z : {-5.8f, -4.2f, 3.2f, 4.6f, 5.9f}) {
            R.cub(c.steel, V3(0.10f, 0.06f, 0.18f), V3(sx, 3.745f, z));
        }
    }
}

void build_shunter(Rb& R, const VC& c, float l) {
    const float half_w = 1.295f;
    const float wheel_r = 0.686f;
    const float axles[3] = {-1.7526f, 0.0f, 1.7526f};
    // Single three-axle bogie (outside frames on the real shunter).
    bogie(R, c, 0.0f, {-1.7526f, 0.0f, 1.7526f}, wheel_r, false, false);

    // Running plate with valance and buffer beams.
    R.cub(c.underframe, V3(2.54f, 0.13f, l - 0.36f), V3(0.0f, 1.42f, 0.0f));
    R.cub(c.dark, V3(2.56f, 0.10f, l - 0.50f), V3(0.0f, 1.34f, 0.0f));
    for (float side : {-1.0f, 1.0f}) {
        // Outside frames, horn guides and leaf springs around the wheels.
        for (float z : axles) {
            R.cub(c.dark, V3(0.10f, 0.74f, 0.52f), V3(side * 1.11f, wheel_r, z));
            R.cub(c.steel, V3(0.12f, 0.30f, 0.18f), V3(side * 1.11f, wheel_r + 0.04f, z));
            R.cub(c.steel, V3(0.12f, 0.28f, 0.16f), V3(side * 1.11f, wheel_r - 0.34f, z));
            // Axle box and spring hanger outside the wheel.
            R.cub(c.underframe, V3(0.20f, 0.26f, 0.34f), V3(side * 1.23f, wheel_r, z));
            R.cub(c.steel, V3(0.16f, 0.08f, 0.20f), V3(side * 1.30f, wheel_r, z));
        }
        // Coupling rods linking the three crank pins on each side.
        for (float z0 : {-1.7526f, 0.0f}) {
            float z1 = z0 < 0.0f ? 0.0f : 1.7526f;
            float y = wheel_r - 0.16f;
            float x = side * 1.315f;
            R.cub(c.steel, V3(0.055f, 0.10f, (z1 - z0) + 0.22f), V3(x, y, (z0 + z1) * 0.5f));
            for (float z : {z0, z1}) {
                R.cyl(c.steel, 0.070f, 0.075f, V3(x + side * 0.015f, y, z), side_rot());
                R.cyl(c.dark, 0.040f, 0.085f, V3(x + side * 0.055f, y, z), side_rot());
            }
        }
        // Leaf springs and damper links along the outside frame.
        for (float z0 : {-1.7526f, 0.0f}) {
            float zc = z0 + 0.8763f;
            R.cub(c.steel, V3(0.085f, 0.055f, 1.55f), V3(side * 1.22f, wheel_r + 0.42f, zc));
            R.cub(c.dark, V3(0.070f, 0.045f, 1.35f), V3(side * 1.23f, wheel_r + 0.46f, zc));
            for (float z : {zc - 0.72f, zc + 0.72f}) {
                R.cub(c.dark, V3(0.08f, 0.42f, 0.06f), V3(side * 1.21f, wheel_r + 0.24f, z));
            }
        }
        // Footplate step boards and handrails beside the bonnet.
        for (float z : {-3.35f, -2.25f, -1.15f, -0.05f, 1.05f}) {
            R.cub(c.steel, V3(0.28f, 0.045f, 0.72f), V3(side * 1.24f, 0.94f, z));
            for (float zz : {z - 0.28f, z + 0.28f}) {
                R.cub(c.dark, V3(0.055f, 0.40f, 0.06f), V3(side * 1.14f, 1.14f, zz));
            }
            handrail(R, c, side * 1.13f, 1.60f, 2.92f, z, 0.037f);
        }
    }

    // --- Bonnet: long low engine hood ahead of the cab --------------------
    R.body_loft(c.body, {{-4.30f, 0.88f, 1.48f, 2.54f, 0.28f, 0.12f},
                         {-4.10f, 0.95f, 1.48f, 2.68f, 0.30f, 0.13f},
                         {-3.20f, 0.98f, 1.48f, 2.74f, 0.32f, 0.14f},
                         {1.58f, 0.98f, 1.48f, 2.74f, 0.32f, 0.14f},
                         {1.74f, 0.98f, 1.48f, 2.68f, 0.30f, 0.12f}});
    R.roof_cap(c.roof, {{-4.05f, 0.95f, 2.60f, 2.68f, 0.30f, 0.13f},
                        {-3.15f, 0.98f, 2.62f, 2.74f, 0.32f, 0.14f},
                        {1.55f, 0.98f, 2.62f, 2.74f, 0.32f, 0.14f}});
    // Bonnet side louvres, access panels, hinges and catches.
    for (float side : {-1.0f, 1.0f}) {
        float x = side * 0.985f;
        for (float z : {-3.42f, -2.22f, -1.02f, 0.18f, 1.08f}) {
            // The louvre row sits in the lower half of the bonnet side so the
            // lettering reads cleanly on the panel above it.
            side_grille(R, c, side, 0.975f, 2.02f, z, 0.86f, 0.46f, 6);
            R.cub(c.dark, V3(0.035f, 0.50f, 0.035f), V3(x + side * 0.004f, 2.02f, z + 0.56f));
            for (float yy : {1.86f, 2.18f}) {
                R.cub(c.steel, V3(0.05f, 0.05f, 0.10f), V3(x + side * 0.020f, yy, z - 0.42f));
            }
        }
        // Bonnet top edge seam and lifting handles.
        R.cub(c.dark, V3(0.030f, 0.04f, 5.45f), V3(side * 0.80f, 2.76f, -1.15f));
        // Cream "British Railways" lettering on the bonnet side.
        if (c.side_lettering >= 0) {
            R.decal_quad(c.side_lettering, 3.3f, 0.30f, V3(side * 1.006f, 2.60f, -1.55f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_subtitle >= 0) {
            R.decal_quad(c.side_subtitle, 2.0f, 0.15f, V3(side * 1.006f, 2.365f, -0.15f),
                         V3(side, 0.0f, 0.0f));
        }
    }
    // Bonnet front: radiator grille, lamp irons and yellow warning panel.
    R.cub(c.accent, V3(1.76f, 1.03f, 0.07f), V3(0.0f, 2.02f, -4.31f));
    R.cub(c.dark, V3(1.48f, 0.86f, 0.055f), V3(0.0f, 2.03f, -4.35f));
    for (int i = 0; i < 11; i++) {
        float x = -0.66f + (float)i * 0.132f;
        R.cub(c.steel, V3(0.030f, 0.80f, 0.045f), V3(x, 2.03f, -4.385f));
    }
    R.cub(c.accent, V3(1.52f, 0.10f, 0.10f), V3(0.0f, 2.53f, -4.36f));
    for (float sx : {-0.78f, 0.78f}) {
        R.cub(c.dark, V3(0.17f, 0.12f, 0.08f), V3(sx, 2.20f, -4.36f));
        R.cub(c.lamp, V3(0.105f, 0.08f, 0.035f), V3(sx, 2.20f, -4.405f));
    }
    // Number plate high on the bonnet front.
    R.cub(c.white, V3(0.62f, 0.19f, 0.035f), V3(0.0f, 2.56f, -4.33f));
    if (c.front_number >= 0) {
        R.decal_quad(c.front_number, 0.58f, 0.16f, V3(0.0f, 2.56f, -4.352f), V3(0.0f, 0.0f, -1.0f));
    }
    // Exhaust stub, filler cap and roof hatches on the bonnet top.
    R.cyl(c.dark, 0.115f, 0.34f, V3(0.0f, 2.92f, 0.55f), Basis());
    R.ring(c.dark, 0.085f, 0.14f, V3(0.0f, 3.08f, 0.55f), Basis());
    R.cyl(c.steel, 0.14f, 0.05f, V3(0.0f, 2.82f, -1.40f), Basis());
    R.cub(c.steel, V3(0.86f, 0.045f, 0.78f), V3(0.0f, 2.80f, -2.55f));
    R.cub(c.steel, V3(0.86f, 0.045f, 0.78f), V3(0.0f, 2.80f, -0.45f));
    for (float sx : {-0.32f, 0.32f}) {
        R.beam(c.steel, 0.020f, V3(sx, 2.88f, -2.2f), V3(sx, 2.88f, -2.9f));
        R.beam(c.steel, 0.020f, V3(sx, 2.88f, -0.1f), V3(sx, 2.88f, -0.8f));
    }

    // --- Cab at the rear (+Z canonical end) -------------------------------
    R.body_loft(c.body, {{1.68f, half_w, 1.48f, 3.50f, 0.24f, 0.12f},
                         {1.84f, half_w, 1.48f, 3.56f, 0.26f, 0.13f},
                         {4.05f, half_w, 1.48f, 3.56f, 0.26f, 0.13f},
                         {4.15f, half_w - 0.03f, 1.48f, 3.48f, 0.24f, 0.11f}});
    R.roof_cap(c.roof, {{1.80f, half_w, 3.40f, 3.56f, 0.26f, 0.13f}, {4.08f, half_w, 3.40f, 3.56f, 0.26f, 0.13f}});
    // Cab roof ventilator and horn.
    R.cub(c.steel, V3(0.62f, 0.11f, 0.72f), V3(0.0f, 3.73f, 2.95f));
    for (float sx : {-0.23f, 0.23f}) {
        R.cub(c.dark, V3(0.18f, 0.035f, 0.56f), V3(sx, 3.79f, 2.95f));
    }
    R.cyl(c.steel, 0.045f, 0.44f, V3(0.45f, 3.86f, 2.20f), rx(-0.25f));
    R.cub(c.dark, V3(0.14f, 0.08f, 0.22f), V3(0.45f, 3.72f, 2.20f));
    R.cyl(c.steel, 0.014f, 0.55f, V3(-0.48f, 3.95f, 2.40f), Basis());
    // Yellow warning panel on the cab end below the windows.
    R.cub(c.accent, V3(2.50f, 1.02f, 0.075f), V3(0.0f, 2.02f, 4.16f));
    R.cub(c.accent, V3(2.50f, 0.24f, 0.075f), V3(0.0f, 2.64f, 4.16f));
    // Drop-light and number plate on the cab end.
    R.cub(c.white, V3(0.64f, 0.20f, 0.035f), V3(0.0f, 2.62f, 4.20f));
    if (c.side_number >= 0) {
        R.decal_quad(c.side_number, 0.58f, 0.16f, V3(0.0f, 2.62f, 4.222f), V3(0.0f, 0.0f, 1.0f));
    }
    // Cab front windows on the canopy end.
    R.cub(c.dark, V3(1.94f, 0.70f, 0.07f), V3(0.0f, 3.14f, 4.10f));
    for (float sx : {-0.46f, 0.46f}) {
        R.cub(c.glass, V3(0.80f, 0.57f, 0.05f), V3(sx, 3.14f, 4.145f));
    }
    R.cub(c.body, V3(0.10f, 0.68f, 0.09f), V3(0.0f, 3.14f, 4.13f));
    // Cab rear and side windows with BR green frames.
    for (float side : {-1.0f, 1.0f}) {
        float x = side * (half_w + 0.012f);
        // Cab side window and sliding vent.
        R.cub(c.dark, V3(0.045f, 0.74f, 1.14f), V3(side * (half_w + 0.016f), 3.10f, 2.66f));
        for (float pane : {-0.26f, 0.26f}) {
            R.cub(c.glass, V3(0.054f, 0.64f, 0.46f), V3(side * (half_w + 0.026f), 3.10f, 2.66f + pane));
        }
        R.cub(c.dark, V3(0.060f, 0.66f, 0.050f), V3(side * (half_w + 0.032f), 3.10f, 2.66f));
        // Cab door toward the front of the cab.
        side_door(R, c, side, half_w, 3.62f, 1.22f, 3.46f, c.body, 3.11f);
        R.cub(c.steel, V3(0.04f, 0.18f, 0.05f), V3(x + side * 0.012f, 2.48f, 3.30f));
        handrail(R, c, side * (half_w + 0.055f), 1.55f, 3.36f, 4.02f, 0.042f);
        // Yellow running number on the cab side below the window.
        if (c.side_number >= 0) {
            R.decal_quad(c.side_number, 1.04f, 0.34f, V3(side * (half_w + 0.020f), 2.55f, 2.62f),
                         V3(side, 0.0f, 0.0f));
        }
    }
    // Lamps on the cab end, handrails, buffers and three-link coupling.
    for (float sx : {-0.86f, 0.86f}) {
        R.cub(c.dark, V3(0.20f, 0.16f, 0.08f), V3(sx, 2.16f, 4.19f));
        R.cub(c.lamp, V3(0.12f, 0.10f, 0.035f), V3(sx, 2.16f, 4.225f));
        R.cub(c.tail, V3(0.07f, 0.10f, 0.035f), V3(sx + 0.10f, 2.16f, 4.225f));
    }
    for (float sx : {-1.15f, -0.92f, 0.92f, 1.15f}) {
        R.beam(c.steel, 0.020f, V3(sx, 1.46f, 4.02f), V3(sx, 3.40f, 4.02f));
        for (float y : {1.46f, 2.42f, 3.40f}) {
            R.beam(c.steel, 0.017f, V3(sx, y, 4.02f), V3(sx, y, 4.12f));
        }
    }
    // Bonnet end buffers and coupling at the -Z end.
    buffer_beam(R, c, l, -1.0f, true, true, true, false);
    // Cab end buffers and coupling at the +Z end.
    buffer_beam(R, c, l, 1.0f, true, true, true, false);
    // Shunter warning horn and air tanks below the running plate.
    R.cyl(c.underframe, 0.22f, 1.20f, V3(0.0f, 0.86f, 1.30f), front_rot());
    R.cub(c.underframe, V3(1.20f, 0.46f, 1.55f), V3(0.0f, 0.92f, -1.65f));
}

}  // namespace tcore
