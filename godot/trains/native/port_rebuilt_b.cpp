// Port of the Rust Open World mode's rebuilt Class 158, Class 390 Pendolino
// and HOA hopper builders (src/train_rebuilt_b.rs, main-rc 110c67de).
// Same shapes, dimensions, colours, decals and call order.
#include <algorithm>
#include <cmath>
#include <string>

#include "train_rb.h"

namespace tcore {

// Northern Class 158 two-car Sprinter (Rust build_dmu_car).
void build_dmu_car(Rb& R, const VC& c, float l) {
    float half = l * 0.5f;
    float half_w = 1.345f;
    float wheel_r = 0.43f;
    float bogie_z = 8.05f;
    float end = half - 0.02f;
    float cab_z = 11.10f;
    (void)cab_z;

    // --- Bogies and underframe ---------------------------------------------
    bogie(R, c, bogie_z, {-1.2192f, 1.2192f}, wheel_r, true, true);
    bogie(R, c, -bogie_z, {-1.2192f, 1.2192f}, wheel_r, true, true);
    R.cub(c.underframe, V3(2.44f, 0.34f, l - 0.9f), V3(0.0f, 1.05f, 0.0f));
    // Diesel engine and transmission package under the centre of the car.
    R.cub(c.underframe, V3(1.78f, 0.70f, 4.10f), V3(0.0f, 0.74f, -2.05f));
    R.cub(c.dark, V3(1.86f, 0.06f, 3.70f), V3(0.0f, 1.09f, -2.05f));
    for (float z : {-3.75f, -0.35f}) {
        R.cub(c.steel, V3(1.86f, 0.08f, 0.12f), V3(0.0f, 0.58f, z));
    }
    // Fuel tank, battery box and air reservoirs.
    R.cub(c.underframe, V3(1.25f, 0.52f, 1.55f), V3(0.0f, 0.76f, 1.35f));
    R.cub(c.dark, V3(1.31f, 0.06f, 1.61f), V3(0.0f, 1.02f, 1.35f));
    R.cub(c.underframe, V3(1.52f, 0.54f, 1.55f), V3(0.0f, 0.78f, 3.60f));
    for (float side : {-1.0f, 1.0f}) {
        R.cyl(c.steel, 0.21f, 1.55f, V3(side * 0.92f, 0.68f, 0.25f), front_rot());
        R.cyl(c.dark, 0.20f, 0.08f, V3(side * 0.92f, 0.68f, 0.95f), front_rot());
        R.cub(c.underframe, V3(0.50f, 0.46f, 1.05f), V3(side * 0.97f, 0.80f, -5.10f));
        R.beam(c.steel, 0.032f, V3(side * 1.20f, 0.96f, -6.1f), V3(side * 1.20f, 0.96f, 6.1f));
        R.beam(c.dark, 0.025f, V3(side * 1.14f, 0.86f, -6.0f), V3(side * 1.14f, 0.86f, 6.0f));
        // Equipment and sand boxes above each bogie.
        for (float z : {-9.0f, -7.1f, 7.1f, 9.0f}) {
            R.cub(c.dark, V3(0.34f, 0.42f, 0.48f), V3(side * 1.22f, 0.88f, z));
            R.beam(c.dark, 0.022f, V3(side * 1.14f, 0.70f, z), V3(side * 0.84f, 0.30f, z));
        }
    }
    // Exhaust silencer and pipe under the floor.
    R.cub(c.underframe, V3(0.85f, 0.36f, 1.35f), V3(0.35f, 0.70f, -5.15f));
    R.beam(c.steel, 0.045f, V3(0.35f, 0.86f, -5.85f), V3(0.35f, 0.86f, -6.85f));

    // --- Body shell --------------------------------------------------------
    R.body_loft(c.body, {
        {-11.32f, 1.30f, 1.06f, 3.54f, 0.46f, 0.19f},
        {-10.0f, half_w, 1.06f, 3.58f, 0.48f, 0.20f},
        {8.60f, half_w, 1.06f, 3.58f, 0.48f, 0.20f},
        {10.30f, half_w, 1.06f, 3.56f, 0.46f, 0.19f},
        {10.95f, 1.335f, 1.08f, 3.50f, 0.42f, 0.18f},
        {11.32f, 1.30f, 1.11f, 3.32f, 0.36f, 0.15f},
        {11.50f, 1.24f, 1.17f, 2.96f, 0.26f, 0.10f},
    });
    R.roof_cap(c.roof, {
        {-11.32f, 1.30f, 3.38f, 3.54f, 0.46f, 0.19f},
        {-10.0f, half_w, 3.42f, 3.58f, 0.48f, 0.20f},
        {8.60f, half_w, 3.42f, 3.58f, 0.48f, 0.20f},
        {10.30f, half_w, 3.41f, 3.56f, 0.46f, 0.19f},
        {10.95f, 1.33f, 3.38f, 3.50f, 0.42f, 0.18f},
    });
    // Northern livery: purple upper body, white sill band, teal waist stripe
    // and a thin white cant line.
    for (float side : {-1.0f, 1.0f}) {
        float x = side * (half_w + 0.012f);
        float len = 21.7f;
        R.cub(c.stripe, V3(0.030f, 0.24f, len), V3(x, 1.28f, -0.15f));
        R.cub(c.accent, V3(0.032f, 0.085f, len), V3(x + side * 0.002f, 1.46f, -0.15f));
        R.cub(c.band, V3(0.026f, 0.040f, len), V3(x + side * 0.002f, 2.66f, -0.15f));
    }

    // --- Sides: windows, doors, cab glazing, livery lettering ---------------
    for (float side : {-1.0f, 1.0f}) {
        // Passenger saloon windows.
        for (float z : {-7.65f, -5.45f, -3.25f, -1.05f, 1.15f, 3.35f, 4.75f}) {
            R.cub(c.dark, V3(0.045f, 0.80f, 1.42f), V3(side * (half_w + 0.012f), 3.06f, z));
            R.cub(c.glass, V3(0.054f, 0.70f, 1.30f), V3(side * (half_w + 0.022f), 3.06f, z));
            R.cub(c.dark, V3(0.060f, 0.040f, 1.30f), V3(side * (half_w + 0.030f), 3.36f, z));
            // Window top vent frame and bottom sill.
            R.cub(c.steel, V3(0.052f, 0.035f, 1.48f), V3(side * (half_w + 0.020f), 2.64f, z));
        }
        // Double doors: inner end and behind the cab, both in grey with glass.
        for (float z : {-9.45f, 6.35f}) {
            side_door(R, c, side, half_w, z, 1.22f, 3.32f, c.roof, 3.02f);
            R.cub(c.body, V3(0.058f, 1.32f, 0.88f), V3(side * (half_w + 0.032f), 2.07f, z));
            R.cub(c.stripe, V3(0.060f, 0.14f, 0.88f), V3(side * (half_w + 0.034f), 1.44f, z));
            // Door hazard and close button.
            R.cub(c.accent, V3(0.065f, 0.06f, 0.22f), V3(side * (half_w + 0.038f), 2.66f, z));
            // Grab rails either side of the doorway.
            handrail(R, c, side * (half_w + 0.06f), 1.60f, 3.10f, z - 0.53f, 0.038f);
            handrail(R, c, side * (half_w + 0.06f), 1.60f, 3.10f, z + 0.53f, 0.038f);
        }
        // Cab side window and front corner handrail.
        float zc = 9.02f;
        R.cub(c.dark, V3(0.045f, 0.76f, 1.28f), V3(side * (half_w + 0.014f), 3.04f, zc));
        for (float pane : {-0.30f, 0.30f}) {
            R.cub(c.glass, V3(0.054f, 0.66f, 0.54f), V3(side * (half_w + 0.024f), 3.04f, zc + pane));
        }
        R.cub(c.dark, V3(0.060f, 0.68f, 0.050f), V3(side * (half_w + 0.030f), 3.04f, zc));
        handrail(R, c, side * (half_w - 0.02f), 1.60f, 3.22f, 11.35f, 0.042f);
        // Teal and white Northern swooshes sweeping up toward the cab.
        {
            int mats[3] = {c.accent, c.band, c.accent};
            for (int i = 0; i < 3; i++) {
                float y = 1.78f + (float)i * 0.18f;
                float z = 8.62f + (float)i * 0.28f;
                R.cub_rot(mats[i], V3(0.032f, 0.105f, 2.25f), V3(side * (half_w + 0.016f), y, z),
                          rx(side * 0.26f));
            }
        }
        // White NORTHERN wordmark, running number and class subtitle.
        if (c.side_lettering >= 0) {
            R.decal_quad(c.side_lettering, 3.25f, 0.52f, V3(side * (half_w + 0.022f), 2.22f, -2.45f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_number >= 0) {
            R.decal_quad(c.side_number, 1.48f, 0.38f, V3(side * (half_w + 0.022f), 2.22f, 4.72f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_subtitle >= 0) {
            R.decal_quad(c.side_subtitle, 2.0f, 0.18f, V3(side * (half_w + 0.022f), 2.20f, -6.55f),
                         V3(side, 0.0f, 0.0f));
        }
    }

    // --- Cab front (+Z): windscreen, warning panel, lights, coupler --------
    float zf = end;
    // Yellow warning panel wrapping the cab front below the windscreen.
    R.cub(c.accent, V3(2.44f, 1.18f, 0.075f), V3(0.0f, 1.96f, zf - 0.02f));
    R.cub(c.accent, V3(0.95f, 0.72f, 0.075f), V3(0.0f, 2.87f, zf - 0.01f));
    // Black windscreen surround and two curved panes.
    R.cub(c.dark, V3(2.22f, 0.84f, 0.07f), V3(0.0f, 3.08f, zf - 0.10f));
    for (float sx : {-0.54f, 0.54f}) {
        R.cub(c.glass, V3(0.96f, 0.68f, 0.055f), V3(sx, 3.08f, zf - 0.06f));
    }
    R.cub(c.body, V3(0.12f, 0.82f, 0.10f), V3(0.0f, 3.08f, zf - 0.08f));
    // Sun visor and wipers.
    R.cub(c.dark, V3(2.26f, 0.06f, 0.26f), V3(0.0f, 3.52f, zf - 0.20f));
    for (float sx : {-0.54f, 0.54f}) {
        R.beam(c.dark, 0.014f, V3(sx - 0.28f, 2.77f, zf - 0.02f), V3(sx + 0.18f, 2.66f, zf - 0.03f));
    }
    // Lower marker, head and tail lamps in the warning panel.
    for (float sx : {-0.92f, 0.92f}) {
        R.cub(c.dark, V3(0.30f, 0.24f, 0.10f), V3(sx, 2.26f, zf + 0.01f));
        R.cub(c.lamp, V3(0.18f, 0.15f, 0.04f), V3(sx - 0.01f, 2.26f, zf + 0.07f));
        R.cub(c.tail, V3(0.085f, 0.10f, 0.04f), V3(sx + 0.10f, 2.08f, zf + 0.07f));
    }
    // White number plate under the windscreen.
    R.cub(c.white, V3(0.68f, 0.21f, 0.035f), V3(0.0f, 2.53f, zf + 0.025f));
    if (c.front_number >= 0) {
        R.decal_quad(c.front_number, 0.64f, 0.18f, V3(0.0f, 2.53f, zf + 0.045f), V3(0.0f, 0.0f, 1.0f));
    }
    // Front handrails.
    for (float sx : {-1.19f, -0.98f, 0.98f, 1.19f}) {
        R.beam(c.steel, 0.020f, V3(sx, 1.40f, zf - 0.06f), V3(sx, 3.34f, zf - 0.15f));
        for (float y : {1.40f, 2.35f, 3.30f}) {
            R.beam(c.steel, 0.017f, V3(sx, y, zf - 0.07f), V3(sx, y, zf - 0.16f));
        }
    }
    // Coupler pocket and BSI coupler head, no buffers.
    R.cub(c.dark, V3(1.30f, 0.36f, 0.30f), V3(0.0f, 1.03f, zf - 0.10f));
    R.cub(c.steel, V3(0.42f, 0.34f, 0.46f), V3(0.0f, 1.05f, zf + 0.16f));
    R.cub(c.dark, V3(0.50f, 0.10f, 0.12f), V3(0.0f, 1.05f, zf + 0.38f));

    // --- Inner end (-Z): gangway, jumper cables and coupler ----------------
    gangway(R, c, l, -1.0f);
    R.cub(c.dark, V3(0.40f, 0.34f, 0.28f), V3(0.0f, 1.05f, -(half - 0.02f)));
    R.cub(c.steel, V3(0.36f, 0.30f, 0.42f), V3(0.0f, 1.05f, -(half + 0.17f)));
    {
        const float jumpers[4][2] = {{-0.72f, 2.65f}, {0.72f, 2.65f}, {-0.95f, 1.55f}, {0.95f, 1.55f}};
        for (const auto& j : jumpers) {
            R.cub(c.rubber, V3(0.18f, 0.24f, 0.18f), V3(j[0], j[1], -(half - 0.03f)));
        }
    }

    // --- Roof equipment ----------------------------------------------------
    // Air-conditioning banks, exhaust, vents and antenna.
    for (float z : {-6.9f, -3.4f, 1.9f, 5.1f}) {
        R.cub(c.roof, V3(1.42f, 0.18f, 2.35f), V3(0.0f, 3.80f, z));
        for (float sx : {-0.52f, 0.52f}) {
            R.cub(c.steel, V3(0.42f, 0.04f, 1.10f), V3(sx, 3.905f, z));
        }
        R.cub(c.dark, V3(1.48f, 0.04f, 0.08f), V3(0.0f, 3.88f, z + 1.19f));
    }
    // Exhaust stack and silencer grille.
    R.cyl(c.dark, 0.16f, 0.30f, V3(0.42f, 3.80f, 2.95f));
    R.ring(c.steel, 0.13f, 0.20f, V3(0.42f, 3.95f, 2.95f));
    R.cub(c.steel, V3(1.10f, 0.06f, 1.20f), V3(0.0f, 3.76f, 3.25f));
    // Roof seams and lifting eyes.
    for (float z : {-8.4f, -5.2f, -1.7f, 0.2f, 7.1f, 8.8f}) {
        R.cub(c.dark, V3(1.25f, 0.05f, 0.08f), V3(0.0f, 3.75f, z));
        for (float sx : {-0.64f, 0.64f}) {
            R.ring(c.steel, 0.035f, 0.075f, V3(sx, 3.75f, z));
        }
    }
    // Cab roof antenna and horn.
    R.cyl(c.steel, 0.015f, 0.62f, V3(-0.40f, 4.05f, 9.45f));
    for (float sx : {-0.30f, 0.30f}) {
        R.cyl(c.steel, 0.048f, 0.44f, V3(sx, 3.76f, 10.20f), rx(-0.28f));
    }
    R.cub(c.dark, V3(0.22f, 0.07f, 0.30f), V3(0.0f, 3.68f, 10.20f));
}

// Avanti West Coast Class 390 Pendolino driving car and trailer
// (Rust build_pendolino).
void build_pendolino(Rb& R, const VC& c, float l, const std::string& label, int kind) {
    float half = l * 0.5f;
    float half_w = 1.335f;
    float wheel_r = 0.46f;
    float bogie_z = 8.70f;
    bool driving = kind == VK_LOCO;
    float body_rear = -(half - 0.30f);
    float body_front = driving ? 8.45f : half - 0.30f;

    // --- Bogies and underframe ---------------------------------------------
    bogie(R, c, bogie_z, {-1.2192f, 1.2192f}, wheel_r, driving, true);
    bogie(R, c, -bogie_z, {-1.2192f, 1.2192f}, wheel_r, driving, true);
    R.cub(c.underframe, V3(2.42f, 0.34f, l - 0.9f), V3(0.0f, 1.02f, 0.0f));
    // Underfloor traction and auxiliary equipment between the bogies.
    R.cub(c.underframe, V3(1.86f, 0.62f, 5.10f), V3(0.0f, 0.72f, 0.0f));
    for (float z : {-5.40f, -2.10f, 1.30f, 4.70f}) {
        R.cub(c.dark, V3(1.90f, 0.055f, 0.10f), V3(0.0f, 1.04f, z));
    }
    for (float z : {-4.9f, 4.5f}) {
        R.cub(c.underframe, V3(1.74f, 0.56f, 1.35f), V3(0.0f, 0.74f, z));
        R.cub(c.dark, V3(1.80f, 0.05f, 1.39f), V3(0.0f, 1.02f, z));
    }
    for (float side : {-1.0f, 1.0f}) {
        R.cyl(c.steel, 0.23f, 1.75f, V3(side * 0.92f, 0.68f, -3.05f), front_rot());
        for (float z : {-3.85f, -2.25f}) {
            R.cyl(c.dark, 0.22f, 0.08f, V3(side * 0.92f, 0.68f, z), front_rot());
        }
        R.cub(c.underframe, V3(0.52f, 0.44f, 1.05f), V3(side * 0.96f, 0.78f, 3.35f));
        R.beam(c.steel, 0.032f, V3(side * 1.20f, 0.94f, -7.4f), V3(side * 1.20f, 0.94f, 7.4f));
        R.beam(c.dark, 0.025f, V3(side * 1.14f, 0.84f, -7.2f), V3(side * 1.14f, 0.84f, 7.2f));
        for (float z : {-7.9f, 7.9f}) {
            R.cub(c.dark, V3(0.34f, 0.40f, 0.46f), V3(side * 1.22f, 0.86f, z));
        }
    }

    // --- Body shell and streamlined nose -----------------------------------
    R.body_loft(c.body, {
        {body_rear, half_w, 1.02f, 3.52f, 0.50f, 0.22f},
        {body_front, half_w, 1.02f, 3.52f, 0.50f, 0.22f},
    });
    // Black roof and upper cant band.
    R.roof_cap(c.accent, {
        {body_rear - 0.01f, half_w, 3.28f, 3.52f, 0.50f, 0.22f},
        {body_front + 0.01f, half_w, 3.28f, 3.52f, 0.50f, 0.22f},
    });
    if (driving) {
        R.body_loft(c.body, {
            {body_front, half_w + 0.006f, 1.02f, 3.52f, 0.50f, 0.22f},
            {9.15f, 1.325f, 1.02f, 3.42f, 0.46f, 0.20f},
            {9.80f, 1.285f, 1.05f, 3.18f, 0.40f, 0.16f},
            {10.45f, 1.20f, 1.09f, 2.78f, 0.34f, 0.12f},
            {11.05f, 1.06f, 1.14f, 2.30f, 0.26f, 0.08f},
            {11.55f, 0.85f, 1.20f, 1.86f, 0.18f, 0.05f},
            {11.85f, 0.62f, 1.27f, 1.54f, 0.10f, 0.02f},
            {half - 0.02f, 0.40f, 1.32f, 1.38f, 0.04f, 0.0f},
        });
        // Black upper nose that wraps the cab glazing forward.
        R.body_loft(c.accent, {
            {body_front - 0.01f, half_w + 0.014f, 2.90f, 3.53f, 0.48f, 0.225f},
            {9.15f, 1.335f, 2.84f, 3.43f, 0.44f, 0.205f},
            {9.80f, 1.295f, 2.62f, 3.19f, 0.38f, 0.165f},
            {10.45f, 1.21f, 2.30f, 2.79f, 0.32f, 0.125f},
            {11.05f, 1.07f, 1.92f, 2.31f, 0.24f, 0.085f},
        });
    }

    // --- Sides: window band, windows, doors, stripes, lettering ------------
    float band_z0 = body_rear + 0.25f;
    float band_z1 = body_front - 0.25f;
    float band_len = band_z1 - band_z0;
    float band_zc = (band_z0 + band_z1) * 0.5f;
    const float door_z_drive[2] = {-7.95f, 6.80f};
    const float door_z_trail[2] = {-7.95f, 7.95f};
    const float* door_z = driving ? door_z_drive : door_z_trail;
    for (float side : {-1.0f, 1.0f}) {
        float x = side * (half_w + 0.008f);
        // Continuous black window band and dark cant strip.
        R.cub(c.accent, V3(0.035f, 0.62f, band_len), V3(side * (half_w + 0.018f), 3.02f, band_zc));
        // Red lower stripe and orange accent above it.
        R.cub(c.stripe, V3(0.032f, 0.115f, l - 1.0f), V3(x, 1.40f, 0.0f));
        R.cub(c.band, V3(0.030f, 0.042f, l - 1.0f), V3(side * (half_w + 0.016f), 1.52f, 0.0f));
        // Passenger windows in the black band.
        float wz0 = driving ? -7.15f : -7.0f;
        float wz1 = driving ? 4.65f : 7.0f;
        int n = driving ? 8 : 10;
        for (int i = 0; i < n; i++) {
            float t = (float)i / (float)(n - 1);
            float z = wz0 + t * (wz1 - wz0);
            R.cub(c.dark, V3(0.045f, 0.52f, 1.27f), V3(side * (half_w + 0.038f), 3.02f, z));
            R.cub(c.glass, V3(0.052f, 0.43f, 1.14f), V3(side * (half_w + 0.045f), 3.02f, z));
        }
        // Red doors: Avanti's red door leaves with glazing and grab rails.
        for (int di = 0; di < 2; di++) {
            float z = door_z[di];
            side_door(R, c, side, half_w, z, 1.14f, 3.22f, c.stripe, 2.94f);
            // Door glass is half-height in the black window band.
            R.cub(c.dark, V3(0.066f, 0.68f, 1.02f), V3(side * (half_w + 0.030f), 3.02f, z));
            R.cub(c.stripe, V3(0.070f, 0.22f, 1.00f), V3(side * (half_w + 0.034f), 2.78f, z));
            R.cub(c.band, V3(0.060f, 0.050f, 0.86f), V3(side * (half_w + 0.036f), 2.34f, z));
            handrail(R, c, side * (half_w + 0.06f), 1.58f, 2.64f, z - 0.49f, 0.040f);
        }
        // Flush lower body skirts between the bogie bays.
        R.cub(c.body, V3(0.055f, 0.58f, 11.9f), V3(side * (half_w - 0.018f), 0.80f, 0.0f));
        R.cub(c.accent, V3(0.060f, 0.055f, 11.9f), V3(side * (half_w - 0.018f), 0.53f, 0.0f));
        R.cub(c.stripe, V3(0.060f, 0.08f, 11.9f), V3(side * (half_w - 0.015f), 0.63f, 0.0f));
        for (float e : {-1.0f, 1.0f}) {
            float zc = e * (bogie_z + 2.0f);
            R.cub(c.body, V3(0.050f, 0.48f, 1.3f), V3(side * (half_w - 0.018f), 0.85f, zc));
            R.cub(c.accent, V3(0.054f, 0.05f, 1.3f), V3(side * (half_w - 0.018f), 0.62f, zc));
        }
        // Avanti West Coast wordmark, unit number and class subtitle.
        if (c.side_lettering >= 0) {
            R.decal_quad(c.side_lettering, 5.2f, 0.50f, V3(side * (half_w + 0.020f), 2.16f, -1.5f),
                         V3(side, 0.0f, 0.0f));
        }
        if (driving) {
            if (c.side_number >= 0) {
                R.decal_quad(c.side_number, 1.62f, 0.42f, V3(side * (half_w + 0.020f), 2.12f, 5.15f),
                             V3(side, 0.0f, 0.0f));
            }
        }
        if (c.side_subtitle >= 0) {
            R.decal_quad(c.side_subtitle, 1.9f, 0.17f, V3(side * (half_w + 0.020f), 2.15f, 3.55f),
                         V3(side, 0.0f, 0.0f));
        }
    }

    if (driving) {
        // Cab side window in the black band, and the windscreen panes.
        for (float side : {-1.0f, 1.0f}) {
            R.cub(c.dark, V3(0.050f, 0.50f, 1.32f), V3(side * (half_w + 0.024f), 3.02f, 8.32f));
            R.cub(c.glass, V3(0.056f, 0.42f, 1.20f), V3(side * (half_w + 0.032f), 3.02f, 8.32f));
            R.cub(c.accent, V3(0.060f, 0.48f, 0.06f), V3(side * (half_w + 0.034f), 3.02f, 8.32f));
            // Orange and red swoosh that sweeps up the leading cab side.
            R.cub(c.band, V3(0.036f, 0.20f, 1.65f), V3(side * (half_w + 0.018f), 1.86f, 8.85f));
            R.cub_rot(c.band, V3(0.036f, 0.20f, 1.65f), V3(side * 1.265f, 1.68f, 10.05f),
                      rx(side * -0.22f));
            R.cub(c.stripe, V3(0.038f, 0.11f, 1.95f), V3(side * (half_w + 0.016f), 1.33f, 8.75f));
            R.cub_rot(c.stripe, V3(0.038f, 0.11f, 1.40f), V3(side * 1.22f, 1.23f, 10.15f),
                      rx(side * -0.22f));
            // Front corner handrail.
            handrail(R, c, side * (half_w - 0.06f), 2.05f, 2.98f, body_front + 0.35f, 0.046f);
        }
        // Raked windscreen set into the black upper nose, with a black
        // surround and two curved panes.
        Basis screen_rot = rx(-0.85f);
        R.cub_rot(c.dark, V3(2.12f, 0.68f, 0.07f), V3(0.0f, 3.07f, 9.69f), screen_rot);
        for (float sx : {-0.52f, 0.52f}) {
            R.cub_rot(c.dark, V3(0.96f, 0.54f, 0.045f), V3(sx, 3.07f, 9.665f), screen_rot);
            R.cub_rot(c.glass, V3(0.90f, 0.48f, 0.055f), V3(sx, 3.07f, 9.655f), screen_rot);
        }
        R.cub_rot(c.body, V3(0.10f, 0.64f, 0.10f), V3(0.0f, 3.07f, 9.635f), screen_rot);
        R.cub_rot(c.dark, V3(2.20f, 0.055f, 0.24f), V3(0.0f, 3.34f, 9.54f), screen_rot);
        // Wipers on the screen.
        for (float sx : {-0.54f, 0.54f}) {
            R.beam(c.dark, 0.015f, V3(sx - 0.27f, 2.83f, 9.82f), V3(sx + 0.15f, 3.00f, 9.60f));
        }
        // Lower nose headlight clusters, red tail lamps and centre cover.
        for (float side : {-1.0f, 1.0f}) {
            Basis rot = ry(side * 0.25f).mul(rx(-0.56f)).mul(rz(0.0f));
            V3 centre(side * 0.70f, 1.72f, 10.74f);
            V3 normal = rot.apply(V3(0.0f, 0.0f, 1.0f));
            R.cub_rot(c.dark, V3(0.44f, 0.27f, 0.10f), centre, rot);
            const float xoffs[3] = {-0.14f, 0.0f, 0.14f};
            for (int k = 0; k < 3; k++) {
                V3 lamp = centre + normal * 0.065f + rot.apply(V3(xoffs[k], 0.0f, 0.0f));
                R.cub_rot(c.lamp, k == 2 ? V3(0.075f, 0.085f, 0.04f) : V3(0.10f, 0.10f, 0.04f), lamp, rot);
            }
            V3 tail = centre + normal * 0.065f + rot.apply(V3(0.24f, 0.0f, 0.0f));
            R.cub_rot(c.tail, V3(0.075f, 0.085f, 0.04f), tail, rot);
            // Orange accent flash above each lamp cluster.
            V3 flash = centre + normal * 0.058f - rot.apply(V3(0.0f, 0.20f, 0.0f));
            R.cub_rot(c.band, V3(0.46f, 0.055f, 0.035f), flash, rot);
        }
        // Nose centre panel for the retracted coupler and lower valance.
        R.cub(c.dark, V3(0.92f, 0.30f, 0.14f), V3(0.0f, 1.42f, half - 0.08f));
        R.cub(c.dark, V3(1.44f, 0.16f, 0.58f), V3(0.0f, 1.12f, half - 0.32f));
        R.cub(c.accent, V3(0.52f, 0.07f, 0.08f), V3(0.0f, 1.40f, half - 0.005f));
        // Unit number on the nose front.
        if (c.front_number >= 0) {
            R.decal_quad(c.front_number, 0.76f, 0.20f, V3(0.0f, 1.72f, half - 0.105f), V3(0.0f, 0.0f, 1.0f));
        }
        // Small roof antenna on the cab.
        R.cyl(c.steel, 0.015f, 0.62f, V3(0.42f, 3.93f, 7.25f));
    }

    // --- Roof equipment: air-conditioning banks, vents and pantograph ------
    float roof_y = 3.77f;
    for (float z : {-6.8f, -3.4f, 2.0f, 5.6f}) {
        R.cub(c.roof, V3(1.68f, 0.16f, 2.15f), V3(0.0f, roof_y + 0.04f, z));
        R.cub(c.dark, V3(1.78f, 0.05f, 0.08f), V3(0.0f, roof_y + 0.07f, z + 1.08f));
        R.cub(c.dark, V3(1.78f, 0.05f, 0.08f), V3(0.0f, roof_y + 0.07f, z - 1.08f));
        for (float sx : {-0.55f, 0.55f}) {
            R.cub(c.steel, V3(0.34f, 0.045f, 0.95f), V3(sx, roof_y + 0.13f, z));
        }
    }
    for (float z : {-9.0f, -0.9f, 3.9f}) {
        R.cub(c.roof, V3(1.06f, 0.10f, 0.70f), V3(0.0f, roof_y + 0.01f, z));
    }
    if (label == "Coach C") {
        pantograph(R, c, 0.0f, roof_y + 0.02f);
    } else if (!driving) {
        R.beam(c.rubber, 0.025f, V3(0.42f, roof_y + 0.02f, -half + 0.8f),
               V3(0.42f, roof_y + 0.02f, half - 0.8f));
    }

    // --- Gangways and close couplings, no buffers --------------------------
    if (driving) {
        gangway(R, c, l, -1.0f);
        R.cub(c.dark, V3(0.36f, 0.34f, 0.42f), V3(0.0f, 1.04f, -(half + 0.10f)));
        R.cub(c.steel, V3(0.24f, 0.26f, 0.44f), V3(0.0f, 1.04f, -(half + 0.30f)));
    } else {
        for (float e : {-1.0f, 1.0f}) {
            gangway(R, c, l, e);
            R.cub(c.dark, V3(0.36f, 0.34f, 0.42f), V3(0.0f, 1.04f, e * (half + 0.10f)));
            R.cub(c.steel, V3(0.24f, 0.26f, 0.44f), V3(0.0f, 1.04f, e * (half + 0.30f)));
        }
    }
    // Bodyside steps below the doors.
    for (float side : {-1.0f, 1.0f}) {
        for (int di = 0; di < 2; di++) {
            float z = door_z[di];
            R.cub(c.steel, V3(0.10f, 0.045f, 0.78f), V3(side * (half_w + 0.04f), 0.72f, z));
            R.cub(c.dark, V3(0.08f, 0.10f, 0.68f), V3(side * (half_w - 0.03f), 0.78f, z));
        }
    }
}

// HOA aggregate hopper (Rust build_wagon).
void build_wagon(Rb& R, const VC& c, float l) {
    float half = l * 0.5f;
    float half_w = 1.25f;
    float wheel_r = 0.42f;
    float bogie_z = half - 2.15f;
    (void)half_w;
    bogie(R, c, bogie_z, {-0.8382f, 0.8382f}, wheel_r, false, false);
    bogie(R, c, -bogie_z, {-0.8382f, 0.8382f}, wheel_r, false, false);
    R.cub(c.underframe, V3(2.44f, 0.30f, l - 0.85f), V3(0.0f, 1.12f, 0.0f));
    for (float side : {-1.0f, 1.0f}) {
        R.beam(c.steel, 0.032f, V3(side * 1.18f, 1.04f, -half + 0.6f), V3(side * 1.18f, 1.04f, half - 0.6f));
    }
    // Ribbed hopper tub with sloped end sheets and a top rail.
    R.body_loft(c.body, {
        {-half + 0.55f, 1.22f, 1.38f, 2.86f, 0.12f, 0.02f},
        {-half + 1.40f, 1.30f, 1.36f, 2.88f, 0.12f, 0.02f},
        {half - 1.40f, 1.30f, 1.36f, 2.88f, 0.12f, 0.02f},
        {half - 0.55f, 1.22f, 1.38f, 2.86f, 0.12f, 0.02f},
    });
    R.body_loft(c.body, {
        {-half + 0.75f, 1.04f, 1.12f, 1.46f, 0.05f, 0.0f},
        {half - 0.75f, 1.04f, 1.12f, 1.46f, 0.05f, 0.0f},
    });
    for (float side : {-1.0f, 1.0f}) {
        for (int i = 0; i < 8; i++) {
            float z = -half + 0.95f + (float)i * (l - 1.9f) / 7.0f;
            R.cub(c.body, V3(0.115f, 1.42f, 0.15f), V3(side * 1.315f, 2.14f, z));
            R.cub(c.dark, V3(0.12f, 0.08f, 0.18f), V3(side * 1.322f, 2.87f, z));
        }
        R.cub(c.stripe, V3(0.075f, 0.18f, l - 0.9f), V3(side * 1.352f, 1.78f, 0.0f));
        R.cub(c.band, V3(0.060f, 0.075f, l - 0.8f), V3(side * 1.352f, 2.91f, 0.0f));
        // Top rail and sloping end capping.
        R.cub(c.steel, V3(0.09f, 0.10f, l - 1.0f), V3(side * 1.30f, 2.90f, 0.0f));
        // Brake gear, hopper door linkage and discharge chutes.
        for (float z : {-2.55f, 0.0f, 2.55f}) {
            R.cub(c.dark, V3(0.10f, 0.42f, 1.15f), V3(side * 1.17f, 1.28f, z));
            R.cub(c.steel, V3(0.13f, 0.10f, 0.46f), V3(side * 1.20f, 1.10f, z));
            R.beam(c.steel, 0.028f, V3(side * 1.24f, 1.36f, z), V3(side * 1.05f, 0.86f, z));
        }
        // White TOPS data panel and running number on the hopper side. The
        // decals sit just in front of the side ribs (front face 1.3725) so the
        // ribs do not cut the lettering.
        if (c.side_lettering >= 0) {
            R.decal_quad(c.side_lettering, 1.60f, 0.62f, V3(side * 1.388f, 2.25f, -3.70f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.data_panel >= 0) {
            R.decal_quad(c.data_panel, 1.35f, 0.82f, V3(side * 1.388f, 2.18f, 2.55f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.data_strip >= 0) {
            R.decal_quad(c.data_strip, 1.70f, 0.22f, V3(side * 1.388f, 1.44f, 0.9f),
                         V3(side, 0.0f, 0.0f));
        }
        if (c.side_number >= 0) {
            R.decal_quad(c.side_number, 1.72f, 0.26f, V3(side * 1.388f, 2.73f, 0.1f),
                         V3(side, 0.0f, 0.0f));
        }
    }
    // Coal load heaped above the tub.
    R.cub(c.coal, V3(2.22f, 0.22f, l - 1.45f), V3(0.0f, 2.95f, 0.0f));
    for (float z : {-3.8f, -1.25f, 1.3f, 3.8f}) {
        R.cub(c.coal, V3(1.70f, 0.24f, 1.15f), V3(0.0f, 3.10f, z));
        R.cub(c.coal, V3(1.05f, 0.20f, 0.80f), V3(0.35f, 3.26f, z + 0.08f));
        R.cub(c.coal, V3(0.70f, 0.16f, 0.55f), V3(-0.55f, 3.20f, z - 0.10f));
    }
    // Ends, buffers, coupling, hoses and end platforms.
    for (float e : {-1.0f, 1.0f}) {
        buffer_beam(R, c, l, e, true, true, true, false);
        R.cub(c.body, V3(2.36f, 1.36f, 0.20f), V3(0.0f, 2.20f, e * (half - 0.34f)));
        R.cub(c.dark, V3(1.24f, 0.07f, 0.36f), V3(0.0f, 3.00f, e * (half - 0.16f)));
        for (float sx : {-0.52f, 0.52f}) {
            handrail(R, c, sx, 1.52f, 3.12f, e * (half - 0.08f), 0.046f);
        }
    }
    // Handbrake wheel at one end.
    R.ring(c.steel, 0.16f, 0.24f, V3(-0.45f, 2.58f, half - 0.17f), rz(0.6f));
    R.beam(c.steel, 0.025f, V3(-0.45f, 2.58f, half - 0.17f), V3(-0.82f, 2.58f, half - 0.17f));
    R.beam(c.steel, 0.022f, V3(-0.82f, 2.58f, half - 0.17f), V3(-0.82f, 2.05f, half - 0.17f));
}

}  // namespace tcore
