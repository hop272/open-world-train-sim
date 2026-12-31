// Open World Train Sim: C++ port of the Rust Open World Class 43 HST power
// car builder (src/hst_power_car.rs, main-rc 110c67de). Same stations,
// dimensions, panel shapes, normals, UVs, livery material roles and parts.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "hst_geom.h"
#include "train_rb.h"

namespace tcore {
namespace {

const float FRAC_PI_2 = 1.5707963267948966f;

struct NosePanel {
    float x_centre, y0, y1, hw_bottom, hw_top, corner, offset;
};
struct SidePanel {
    float side, x, z_rear, z_front_bottom, z_front_top, y0, y1, corner;
};
struct P2 {
    float x, y;
};

V3 normalize_or_zero(V3 v) {
    float l = length(v);
    return l > 1e-9f ? v * (1.0f / l) : V3(0.0f, 0.0f, 0.0f);
}

bool nose_point(float x, float y, float offset, V3& out) {
    float z = hst_nose_surface_z(x, y);
    if (z < 0.0f) return false;
    out = V3(x, y, z + offset);
    return true;
}

// Rounded convex quad outline in 2D (corners counter-clockwise, each corner
// replaced by a quadratic curve).
std::vector<P2> rounded_quad_outline(const P2 corners[4], float radius, int steps) {
    std::vector<P2> out;
    const int n = 4;
    for (int i = 0; i < n; i++) {
        P2 prev = corners[(i + n - 1) % n];
        P2 cur = corners[i];
        P2 next = corners[(i + 1) % n];
        float d1x = prev.x - cur.x, d1y = prev.y - cur.y;
        float l1 = std::max(std::sqrt(d1x * d1x + d1y * d1y), 1e-6f);
        float d2x = next.x - cur.x, d2y = next.y - cur.y;
        float l2 = std::max(std::sqrt(d2x * d2x + d2y * d2y), 1e-6f);
        float r = std::min(radius, std::min(l1 * 0.45f, l2 * 0.45f));
        P2 p0{cur.x + d1x / l1 * r, cur.y + d1y / l1 * r};
        P2 p1{cur.x + d2x / l2 * r, cur.y + d2y / l2 * r};
        for (int k = 0; k <= steps; k++) {
            float t = (float)k / (float)steps;
            float mt = 1.0f - t;
            float x = mt * mt * p0.x + 2.0f * mt * t * cur.x + t * t * p1.x;
            float y = mt * mt * p0.y + 2.0f * mt * t * cur.y + t * t * p1.y;
            out.push_back(P2{x, y});
        }
    }
    return out;
}

// Nose panel: rounded outline projected onto the lofted nose surface, fan of
// triangles around the centre, normals from the nose surface gradient.
void nose_panel_mesh(Rb& R, int m, const NosePanel& panel) {
    P2 corners[4] = {
        {panel.x_centre - panel.hw_bottom, panel.y0},
        {panel.x_centre + panel.hw_bottom, panel.y0},
        {panel.x_centre + panel.hw_top, panel.y1},
        {panel.x_centre - panel.hw_top, panel.y1},
    };
    std::vector<P2> outline = rounded_quad_outline(corners, panel.corner, 5);
    float centre_x = panel.x_centre;
    float centre_y = (panel.y0 + panel.y1) * 0.5f;
    std::vector<V3> positions;
    std::vector<V3> normals;
    auto add = [&](float x, float y) -> uint32_t {
        float z0 = hst_nose_surface_z(x, y);
        float z = (z0 < 0.0f ? 8.75f : z0) + panel.offset;
        float eps = 0.02f;
        float zx0 = hst_nose_surface_z(x - eps, y);
        if (zx0 < 0.0f) zx0 = z;
        float zx1 = hst_nose_surface_z(x + eps, y);
        if (zx1 < 0.0f) zx1 = z;
        float zy0 = hst_nose_surface_z(x, y - eps);
        if (zy0 < 0.0f) zy0 = z;
        float zy1 = hst_nose_surface_z(x, y + eps);
        if (zy1 < 0.0f) zy1 = z;
        float dzdx = (zx1 - zx0) / (2.0f * eps);
        float dzdy = (zy1 - zy0) / (2.0f * eps);
        V3 n = normalize_or_zero(V3(-dzdx, -dzdy, 1.0f));
        positions.push_back(V3(x, y, z));
        normals.push_back(n);
        return (uint32_t)(positions.size() - 1);
    };
    uint32_t c_idx = add(centre_x, centre_y);
    const uint32_t rim_start = 1;
    for (const P2& p : outline) add(p.x, p.y);
    uint32_t cnt = (uint32_t)outline.size();
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t a = rim_start + i;
        uint32_t b = rim_start + (i + 1) % cnt;
        R.mb.tri_n(m, positions[c_idx], positions[a], positions[b], normals[c_idx], normals[a], normals[b]);
    }
}

// Side panel: rounded outline in the (z, y) plane on the body side, fan of
// triangles around the centre, side-facing normals.
void side_panel_mesh(Rb& R, int m, const SidePanel& panel) {
    P2 corners[4] = {
        {panel.z_rear, panel.y0},
        {panel.z_front_bottom, panel.y0},
        {panel.z_front_top, panel.y1},
        {panel.z_rear, panel.y1},
    };
    std::vector<P2> outline = rounded_quad_outline(corners, panel.corner, 5);
    float centre_z = (panel.z_rear + std::min(panel.z_front_bottom, panel.z_front_top)) * 0.5f;
    float centre_y = (panel.y0 + panel.y1) * 0.5f;
    std::vector<V3> positions;
    V3 n(panel.side, 0.0f, 0.0f);
    auto add = [&](float z, float y) -> uint32_t {
        positions.push_back(V3(panel.x, y, z));
        return (uint32_t)(positions.size() - 1);
    };
    uint32_t c_idx = add(centre_z, centre_y);
    const uint32_t rim_start = 1;
    for (const P2& p : outline) add(p.x, p.y);
    uint32_t cnt = (uint32_t)outline.size();
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t a = rim_start + i;
        uint32_t b = rim_start + (i + 1) % cnt;
        R.mb.tri_n(m, positions[c_idx], positions[a], positions[b], n, n, n);
    }
}

void spawn_nose_panel(Rb& R, int material, const NosePanel& panel) { nose_panel_mesh(R, material, panel); }

void spawn_side_panel(Rb& R, int material, const SidePanel& panel) { side_panel_mesh(R, material, panel); }

// Textured quad that reads left to right from the viewer's side (same corner
// order, normals and UVs as hst_power_car.rs decal_quad).
void decal_quad(Rb& R, int material, float width, float height, V3 pos, V3 facing) {
    R.decal_quad(material, width, height, pos, facing);
}

// Lofted body shell with UVs for the livery texture: u runs from the rear
// to the nose tip, v runs around the section from the left bottom corner
// over the roof to the right bottom corner.
void hst_body_mesh(Rb& R, int m) {
    const int rows = HST_STATION_COUNT;
    const HstSt* stations = HST_STATIONS;
    float z_min = stations[0].z;
    float z_max = stations[rows - 1].z;
    std::vector<V3> ring0;
    body_section(1.0f, 0.0f, 1.0f, 0.1f, 0.0f, ring0);
    const int n = (int)ring0.size();
    std::vector<V3> positions;
    std::vector<float> uvs;
    std::vector<uint32_t> indices;
    for (int row = 0; row < rows; row++) {
        const HstSt& s = stations[row];
        std::vector<V3> pts;
        body_section(s.w, s.y0, s.y1, s.shoulder, s.arch, pts);
        std::vector<float> cum;
        cum.push_back(0.0f);
        float total = 0.0f;
        for (size_t i = 0; i + 1 < pts.size(); i++) {
            float dx = pts[i + 1].x - pts[i].x;
            float dy = pts[i + 1].y - pts[i].y;
            total += std::sqrt(dx * dx + dy * dy);
            cum.push_back(total);
        }
        float u = (s.z - z_min) / (z_max - z_min);
        float tmax = std::max(total, 1e-6f);
        for (size_t i = 0; i < pts.size(); i++) {
            positions.push_back(V3(pts[i].x, pts[i].y, s.z));
            uvs.push_back(u);
            uvs.push_back(cum[i] / tmax);
        }
    }
    for (int row = 0; row + 1 < rows; row++) {
        for (int i = 0; i + 1 < n; i++) {
            uint32_t a = (uint32_t)(row * n + i);
            uint32_t b = (uint32_t)(row * n + i + 1);
            uint32_t c = (uint32_t)((row + 1) * n + i);
            uint32_t d = (uint32_t)((row + 1) * n + i + 1);
            indices.push_back(a);
            indices.push_back(c);
            indices.push_back(b);
            indices.push_back(b);
            indices.push_back(c);
            indices.push_back(d);
        }
        // Bottom strip between the left and right bottom corners.
        uint32_t a = (uint32_t)(row * n);
        uint32_t b = (uint32_t)(row * n + n - 1);
        uint32_t c = (uint32_t)((row + 1) * n);
        uint32_t d = (uint32_t)((row + 1) * n + n - 1);
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
        indices.push_back(b);
        indices.push_back(d);
        indices.push_back(c);
    }
    // Front cap (yellow lower nose).
    uint32_t last = (uint32_t)((rows - 1) * n);
    const HstSt& fs = stations[rows - 1];
    uint32_t f_centre = (uint32_t)positions.size();
    positions.push_back(V3(0.0f, (fs.y0 + fs.y1) * 0.5f, fs.z));
    uvs.push_back(1.0f);
    uvs.push_back(0.04f);
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        indices.push_back(f_centre);
        indices.push_back(last + (uint32_t)j);
        indices.push_back(last + (uint32_t)i);
    }
    // Rear cap.
    const HstSt& rs = stations[0];
    uint32_t r_centre = (uint32_t)positions.size();
    positions.push_back(V3(0.0f, (rs.y0 + rs.y1) * 0.5f, rs.z));
    uvs.push_back(0.0f);
    uvs.push_back(0.5f);
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        indices.push_back(r_centre);
        indices.push_back((uint32_t)i);
        indices.push_back((uint32_t)j);
    }
    // Smooth vertex normals: area-weighted face normal accumulation, the
    // same as Bevy's compute_normals.
    std::vector<V3> acc(positions.size(), V3(0.0f, 0.0f, 0.0f));
    for (size_t k = 0; k + 2 < indices.size(); k += 3) {
        uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
        V3 fn = cross(positions[b] - positions[a], positions[c] - positions[a]);
        acc[a] = acc[a] + fn;
        acc[b] = acc[b] + fn;
        acc[c] = acc[c] + fn;
    }
    for (V3& nn : acc) {
        float l = length(nn);
        nn = l > 1e-9f ? nn * (1.0f / l) : V3(0.0f, 1.0f, 0.0f);
    }
    for (size_t k = 0; k + 2 < indices.size(); k += 3) {
        uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
        R.tri_uv(m, positions[a], positions[b], positions[c], acc[a], acc[b], acc[c], uvs[a * 2], uvs[a * 2 + 1],
                 uvs[b * 2], uvs[b * 2 + 1], uvs[c * 2], uvs[c * 2 + 1]);
    }
}

}  // namespace

void build_hst_power_car(Rb& R, const VC& c, float l, bool leading) {
    float half = l * 0.5f;
    float half_w = 1.37f;
    float wheel_r = 0.508f;
    float bogie_z = 6.45f;

    // --- Bogies and underframe ---------------------------------------------
    bogie(R, c, bogie_z, {-1.295f, 1.295f}, wheel_r, true, true);
    bogie(R, c, -bogie_z, {-1.295f, 1.295f}, wheel_r, true, true);
    for (float end : {-1.0f, 1.0f}) {
        float bz = end * bogie_z;
        for (float side : {-1.0f, 1.0f}) {
            // Sandboxes above each bogie and yaw dampers beside the frame.
            R.cub(c.underframe, V3(0.34f, 0.42f, 0.46f), V3(side * 1.08f, 0.86f, bz + end * 0.95f));
            R.cub(c.dark, V3(0.38f, 0.05f, 0.50f), V3(side * 1.08f, 1.08f, bz + end * 0.95f));
            R.beam(c.dark, 0.035f, V3(side * 1.02f, 0.92f, bz + end * 0.55f),
                   V3(side * 1.02f, 1.12f, bz + end * 1.25f));
            R.beam(c.steel, 0.028f, V3(side * 1.02f, 0.86f, bz + end * 0.55f),
                   V3(side * 1.02f, 1.06f, bz + end * 1.25f));
        }
    }
    // Main solebar and underframe equipment.
    R.cub(c.underframe, V3(2.52f, 0.16f, 16.4f), V3(0.0f, 1.05f, 0.0f));
    // Centre fuel tank with straps, filler and sight gauge.
    R.cub(c.underframe, V3(1.72f, 0.72f, 4.6f), V3(0.0f, 0.68f, 0.0f));
    R.cub(c.dark, V3(1.78f, 0.08f, 4.66f), V3(0.0f, 0.36f, 0.0f));
    for (float z : {-1.6f, -0.55f, 0.55f, 1.6f}) {
        R.cub(c.dark, V3(1.78f, 0.74f, 0.10f), V3(0.0f, 0.68f, z));
    }
    R.cyl(c.steel, 0.07f, 0.12f, V3(0.62f, 1.06f, 1.35f), Basis());
    R.cub(c.steel, V3(0.05f, 0.30f, 0.10f), V3(0.88f, 0.68f, 0.0f));
    // Cooler group under the radiator grilles.
    R.cub(c.underframe, V3(1.92f, 0.56f, 1.55f), V3(0.0f, 0.74f, -1.65f));
    for (float side : {-1.0f, 1.0f}) {
        for (int k = 0; k < 5; k++) {
            float y = 0.52f + (float)k * 0.10f;
            R.cub(c.dark, V3(0.04f, 0.045f, 1.45f), V3(side * 0.975f, y, -1.65f));
        }
    }
    // Air reservoirs, battery boxes and equipment cases along both sides.
    for (float side : {-1.0f, 1.0f}) {
        for (float z : {-2.75f, -3.85f}) {
            R.cyl(c.steel, 0.22f, 1.02f, V3(side * 0.94f, 0.74f, z), front_rot());
            R.ring(c.dark, 0.215f, 0.245f, V3(side * 0.94f, 0.74f, z - 0.30f), rx(FRAC_PI_2));
            R.ring(c.dark, 0.215f, 0.245f, V3(side * 0.94f, 0.74f, z + 0.30f), rx(FRAC_PI_2));
        }
        // Battery box behind the fuel tank.
        R.cub(c.underframe, V3(0.62f, 0.50f, 1.10f), V3(side * 0.95f, 0.80f, 3.25f));
        R.cub(c.dark, V3(0.66f, 0.05f, 1.14f), V3(side * 0.95f, 1.06f, 3.25f));
        for (float z : {2.85f, 3.65f}) {
            R.cub(c.steel, V3(0.04f, 0.12f, 0.08f), V3(side * 1.27f, 0.86f, z));
        }
        // Equipment case ahead of the rear bogie.
        R.cub(c.underframe, V3(0.58f, 0.46f, 1.10f), V3(side * 0.95f, 0.82f, -4.75f));
        R.cub(c.dark, V3(0.62f, 0.05f, 1.14f), V3(side * 0.95f, 1.06f, -4.75f));
        // Equipment trunking and pipes along the solebar.
        R.beam(c.dark, 0.045f, V3(side * 1.18f, 0.96f, -7.4f), V3(side * 1.18f, 0.96f, 7.4f));
        R.beam(c.steel, 0.028f, V3(side * 1.12f, 0.86f, -7.2f), V3(side * 1.12f, 0.86f, 7.2f));
        // Step below the cab door.
        R.cub(c.steel, V3(0.34f, 0.05f, 0.86f), V3(side * 1.18f, 0.62f, 4.30f));
        for (float z : {3.95f, 4.65f}) {
            R.cub(c.dark, V3(0.06f, 0.34f, 0.10f), V3(side * 1.08f, 0.80f, z));
        }
    }
    // Exhaust silencer under the rear of the engine room.
    R.cub(c.underframe, V3(1.10f, 0.48f, 1.25f), V3(0.0f, 0.80f, -5.55f));
    for (float z : {-6.05f, -5.05f}) {
        R.cub(c.dark, V3(1.16f, 0.52f, 0.08f), V3(0.0f, 0.80f, z));
    }
    R.beam(c.steel, 0.09f, V3(0.0f, 1.02f, -5.55f), V3(0.0f, 3.70f, -5.55f));

    // --- Body shell with the InterCity Swallow livery ----------------------
    int body_mat = c.hst_body >= 0 ? c.hst_body : c.body;
    hst_body_mesh(R, body_mat);

    // --- Nose: windscreen, wipers, headlight band, lamps and grille --------
    // Black rubber windscreen surround and the raked glass.
    spawn_nose_panel(R, c.dark, NosePanel{0.0f, 2.73f, 3.66f, 1.04f, 0.94f, 0.18f, 0.008f});
    spawn_nose_panel(R, c.glass, NosePanel{0.0f, 2.79f, 3.60f, 0.97f, 0.87f, 0.14f, 0.016f});
    // Black vent strip below the windscreen.
    spawn_nose_panel(R, c.dark, NosePanel{0.0f, 2.66f, 2.73f, 0.86f, 0.86f, 0.02f, 0.012f});
    // Two wipers parked on the secondman's (right) side of the glass.
    {
        const float wipers[2][4] = {{0.60f, 2.84f, 0.16f, 3.38f}, {0.80f, 2.84f, 0.50f, 3.22f}};
        for (int wi = 0; wi < 2; wi++) {
            float ax = wipers[wi][0], ay = wipers[wi][1];
            float bx = wipers[wi][2], by = wipers[wi][3];
            V3 pa, pb;
            if (nose_point(ax, ay, 0.040f, pa) && nose_point(bx, by, 0.040f, pb)) {
                R.beam(c.dark, 0.016f, pa, pb);
                // Pivot boss at the base of the arm.
                V3 pv;
                if (nose_point(ax, ay, 0.030f, pv)) {
                    R.cyl(c.dark, 0.030f, 0.04f, V3(pv.x, pv.y, pv.z), front_rot());
                }
            }
        }
    }
    // Headlight band across the nose front.
    spawn_nose_panel(R, c.body, NosePanel{0.0f, 1.88f, 2.16f, 1.02f, 1.02f, 0.06f, 0.014f});
    // Centre grille with vertical slats and a horizontal divider.
    spawn_nose_panel(R, c.dark, NosePanel{0.0f, 1.90f, 2.14f, 0.42f, 0.42f, 0.02f, 0.020f});
    for (int k = 0; k < 17; k++) {
        float x = -0.38f + (float)k * 0.0475f;
        float z = hst_nose_surface_z(x, 2.02f);
        if (z >= 0.0f) {
            R.cub(c.steel, V3(0.016f, 0.22f, 0.030f), V3(x, 2.02f, z + 0.030f));
        }
    }
    {
        float z = hst_nose_surface_z(0.0f, 2.02f);
        if (z >= 0.0f) {
            R.cub(c.dark, V3(0.84f, 0.022f, 0.036f), V3(0.0f, 2.02f, z + 0.034f));
        }
    }
    // Lamp pods and twin round lamps on each side.
    for (float side : {-1.0f, 1.0f}) {
        spawn_nose_panel(R, c.dark, NosePanel{side * 0.72f, 1.90f, 2.14f, 0.30f, 0.30f, 0.10f, 0.018f});
        struct LampDef {
            float x, y, r;
            bool is_head;
        };
        LampDef lamps[2] = {
            {side * 0.62f, 2.02f, 0.092f, leading},
            {side * 0.86f, 2.02f, 0.072f, leading},
        };
        for (const LampDef& lamp : lamps) {
            float z = hst_nose_surface_z(lamp.x, lamp.y);
            if (z < 0.0f) continue;
            float r = lamp.r;
            // Chrome bezel, dark recess and lens.
            R.cyl(c.steel, r + 0.016f, 0.030f, V3(lamp.x, lamp.y, z + 0.036f), front_rot());
            R.cyl(c.dark, r + 0.004f, 0.034f, V3(lamp.x, lamp.y, z + 0.042f), front_rot());
            int lens = leading ? c.lamp : (lamp.is_head ? c.lamp_off : c.tail);
            R.cyl(lens, r, 0.036f, V3(lamp.x, lamp.y, z + 0.048f), front_rot());
        }
    }
    // Coupler cover panel in the yellow lower nose.
    spawn_nose_panel(R, c.dark, NosePanel{0.0f, 1.23f, 1.77f, 0.38f, 0.38f, 0.03f, 0.010f});
    spawn_nose_panel(R, c.accent, NosePanel{0.0f, 1.26f, 1.74f, 0.35f, 0.35f, 0.025f, 0.016f});
    // Front number plate: the power car number in black on the yellow nose plate.
    if (c.hst_number >= 0) {
        float nz = hst_nose_surface_z(0.0f, 1.50f);
        decal_quad(R, c.hst_number, 0.56f, 0.28f, V3(0.0f, 1.50f, (nz >= 0.0f ? nz : 8.75f) + 0.020f), V3(0.0f, 0.0f, 1.0f));
    }
    {
        float z = hst_nose_surface_z(0.0f, 1.30f);
        if (z >= 0.0f) {
            R.cub(c.dark, V3(0.16f, 0.035f, 0.03f), V3(0.0f, 1.30f, z + 0.03f));
        }
    }
    // Lower valance, coupling box and air hoses under the nose.
    R.cub(c.dark, V3(1.78f, 0.14f, 0.52f), V3(0.0f, 1.08f, 8.42f));
    R.cub(c.underframe, V3(0.44f, 0.22f, 0.36f), V3(0.0f, 0.94f, 8.56f));
    R.beam(c.steel, 0.045f, V3(0.0f, 0.94f, 8.72f), V3(0.0f, 0.72f, 8.78f));
    for (float sx : {-0.24f, 0.24f}) {
        R.beam_chain(c.rubber, 0.030f, {V3(sx, 0.98f, 8.50f), V3(sx * 1.1f, 0.82f, 8.66f), V3(sx * 1.2f, 0.58f, 8.70f)});
    }
    // Horn pair on the cab roof and a whip antenna.
    R.cub(c.dark, V3(0.42f, 0.06f, 0.20f), V3(0.0f, 3.80f, 6.55f));
    for (float sx : {-0.15f, 0.15f}) {
        R.beam(c.steel, 0.030f, V3(sx, 3.83f, 6.55f), V3(sx, 3.88f, 6.92f));
        R.cyl(c.steel, 0.055f, 0.10f, V3(sx, 3.88f, 6.95f), front_rot());
    }
    R.cyl(c.dark, 0.010f, 0.85f, V3(0.0f, 4.28f, 5.55f), Basis());
    R.cub(c.dark, V3(0.10f, 0.05f, 0.10f), V3(0.0f, 3.86f, 5.55f));

    // --- Sides: windows, doors, louvres, grilles and lettering -------------
    for (float side : {-1.0f, 1.0f}) {
        float sx = side * (half_w + 0.008f);
        (void)sx;
        // Cab side window: slanted front edge, rounded corners.
        spawn_side_panel(R, c.dark, SidePanel{side, side * (half_w + 0.010f), 5.02f, 5.98f, 5.74f, 2.68f, 3.46f, 0.12f});
        spawn_side_panel(R, c.glass, SidePanel{side, side * (half_w + 0.016f), 5.07f, 5.93f, 5.70f, 2.73f, 3.41f, 0.09f});
        // Cab door with its window, seams, handle, hinges and handrails.
        float dz = 4.30f;
        float dx = side * (half_w + 0.012f);
        R.cub(c.body, V3(0.030f, 0.88f, 0.90f), V3(dx, 3.01f, dz));
        R.cub(c.white, V3(0.032f, 0.12f, 0.90f), V3(dx + side * 0.001f, 2.51f, dz));
        R.cub(c.stripe, V3(0.032f, 0.16f, 0.90f), V3(dx + side * 0.001f, 2.37f, dz));
        R.cub(c.band, V3(0.030f, 1.12f, 0.90f), V3(dx, 1.73f, dz));
        for (float z : {dz - 0.46f, dz + 0.46f}) {
            R.cub(c.dark, V3(0.038f, 2.30f, 0.022f), V3(dx + side * 0.002f, 2.31f, z));
        }
        R.cub(c.dark, V3(0.038f, 0.022f, 0.94f), V3(dx + side * 0.002f, 3.46f, dz));
        spawn_side_panel(R, c.dark, SidePanel{side, side * (half_w + 0.024f), 4.06f, 4.54f, 4.54f, 2.84f, 3.38f, 0.07f});
        spawn_side_panel(R, c.glass, SidePanel{side, side * (half_w + 0.030f), 4.10f, 4.50f, 4.50f, 2.88f, 3.34f, 0.05f});
        R.cub(c.steel, V3(0.04f, 0.035f, 0.16f), V3(side * (half_w + 0.045f), 2.34f, 4.66f));
        for (float hy : {1.65f, 3.05f}) {
            R.cub(c.steel, V3(0.03f, 0.12f, 0.05f), V3(side * (half_w + 0.040f), hy, 3.86f));
        }
        handrail(R, c, side * (half_w + 0.060f), 1.62f, 3.32f, 4.84f, 0.045f);
        handrail(R, c, side * (half_w + 0.060f), 1.62f, 3.32f, 4.72f, 0.045f);
        // Number decal behind the cab door and the small red plate below.
        if (c.hst_number >= 0) {
            decal_quad(R, c.hst_number, 0.62f, 0.31f, V3(side * (half_w + 0.020f), 1.88f, 3.55f), V3(side, 0.0f, 0.0f));
        }
        R.cub(c.stripe, V3(0.018f, 0.15f, 0.13f), V3(side * (half_w + 0.014f), 1.55f, 3.55f));
        R.cub(c.white, V3(0.020f, 0.08f, 0.06f), V3(side * (half_w + 0.018f), 1.55f, 3.55f));
        // Cantrail louvre strip along the top of the body side.
        R.cub(c.dark, V3(0.022f, 0.28f, 12.9f), V3(side * (half_w + 0.006f), 3.56f, -1.72f));
        for (int k = 0; k < 7; k++) {
            float y = 3.44f + (float)k * 0.040f;
            R.cub(c.steel, V3(0.032f, 0.016f, 12.86f), V3(side * (half_w + 0.020f), y, -1.72f));
        }
        for (float z : {4.70f, 3.20f, 1.70f, 0.20f, -1.30f, -2.80f, -4.30f, -5.80f, -7.30f}) {
            R.cub(c.dark, V3(0.036f, 0.30f, 0.030f), V3(side * (half_w + 0.024f), 3.56f, z));
        }
        // Engine room panel seams.
        for (float z : {3.00f, 1.80f, 0.60f, -0.60f, -2.50f, -3.40f, -5.20f, -6.40f, -7.60f}) {
            R.cub(c.dark, V3(0.016f, 2.20f, 0.018f), V3(side * (half_w + 0.006f), 2.30f, z));
        }
        // Radiator grille with horizontal slats and a steel frame.
        float gz = -1.65f;
        R.cub(c.dark, V3(0.030f, 1.60f, 1.40f), V3(side * (half_w + 0.010f), 2.75f, gz));
        for (int k = 0; k < 18; k++) {
            float y = 2.00f + (float)k * 0.088f;
            R.cub(c.steel, V3(0.046f, 0.026f, 1.34f), V3(side * (half_w + 0.026f), y, gz));
        }
        for (float y : {1.95f, 3.55f}) {
            R.cub(c.steel, V3(0.052f, 0.05f, 1.48f), V3(side * (half_w + 0.024f), y, gz));
        }
        for (float z : {-0.95f, -2.35f}) {
            R.cub(c.steel, V3(0.052f, 1.65f, 0.05f), V3(side * (half_w + 0.024f), 2.75f, z));
        }
        // INTERCITY lettering and swallow emblem on the dark grey upper body.
        if (c.hst_lettering >= 0) {
            int mat = c.hst_lettering;
            // With the readable (U-flipped) decal the right-hand image goes on
            // the -X side so the swallow emblem stays at the cab end.
            if (side < 0.0f && c.hst_lettering_right >= 0) mat = c.hst_lettering_right;
            decal_quad(R, mat, 2.64f, 0.66f, V3(side * (half_w + 0.018f), 3.06f, 1.55f), V3(side, 0.0f, 0.0f));
        }
        // Guard's door behind the radiator grille.
        float gdz = -4.55f;
        float gdx = side * (half_w + 0.012f);
        R.cub(c.body, V3(0.030f, 0.88f, 0.84f), V3(gdx, 3.01f, gdz));
        R.cub(c.white, V3(0.032f, 0.12f, 0.84f), V3(gdx + side * 0.001f, 2.51f, gdz));
        R.cub(c.stripe, V3(0.032f, 0.16f, 0.84f), V3(gdx + side * 0.001f, 2.37f, gdz));
        R.cub(c.cream, V3(0.030f, 1.12f, 0.84f), V3(gdx, 1.73f, gdz));
        for (float z : {gdz - 0.43f, gdz + 0.43f}) {
            R.cub(c.dark, V3(0.038f, 2.30f, 0.022f), V3(gdx + side * 0.002f, 2.31f, z));
        }
        spawn_side_panel(R, c.dark,
                         SidePanel{side, side * (half_w + 0.024f), gdz - 0.24f, gdz + 0.24f, gdz + 0.24f, 2.84f, 3.38f, 0.08f});
        spawn_side_panel(R, c.glass,
                         SidePanel{side, side * (half_w + 0.030f), gdz - 0.20f, gdz + 0.20f, gdz + 0.20f, 2.88f, 3.34f, 0.06f});
        handrail(R, c, side * (half_w + 0.060f), 1.62f, 3.32f, gdz + 0.52f, 0.045f);
        R.cub(c.steel, V3(0.04f, 0.035f, 0.14f), V3(side * (half_w + 0.045f), 2.30f, gdz - 0.30f));
        if (c.hst_guard >= 0) {
            decal_quad(R, c.hst_guard, 0.42f, 0.16f, V3(side * (half_w + 0.020f), 1.72f, -5.65f), V3(side, 0.0f, 0.0f));
        }
        // Small louvre panel on the rear engine room side.
        for (int k = 0; k < 5; k++) {
            float y = 2.55f + (float)k * 0.09f;
            R.cub(c.dark, V3(0.028f, 0.030f, 0.80f), V3(side * (half_w + 0.014f), y, -6.55f));
        }
    }

    // --- Rear end: gangway to the Mk3 coach, no buffers --------------------
    R.cub(c.dark, V3(2.50f, 2.30f, 0.06f), V3(0.0f, 2.35f, -half + 0.02f));
    // Rubber gangway bellows reaching across the gap to the coach.
    float rear_face = -8.65f;
    R.cub(c.rubber, V3(1.28f, 1.86f, 0.65f), V3(0.0f, 2.46f, rear_face - 0.325f));
    for (int k = 0; k < 7; k++) {
        R.cub(c.dark, V3(1.34f, 1.92f, 0.035f), V3(0.0f, 2.46f, rear_face - 0.05f - (float)k * 0.09f));
    }
    R.cub(c.body, V3(1.46f, 0.17f, 0.62f), V3(0.0f, 3.44f, rear_face - 0.31f));
    R.cub(c.underframe, V3(1.44f, 0.12f, 0.60f), V3(0.0f, 1.46f, rear_face - 0.30f));
    // Drawbar and air hoses under the gangway.
    R.cub(c.dark, V3(0.34f, 0.26f, 0.46f), V3(0.0f, 1.05f, rear_face - 0.28f));
    for (float sx : {-0.28f, 0.28f}) {
        R.beam_chain(c.rubber, 0.030f,
                     {V3(sx, 1.02f, -half - 0.04f), V3(sx * 1.1f, 0.86f, -half - 0.22f), V3(sx * 1.2f, 0.62f, -half - 0.26f)});
    }

    // --- Roof: cooling fans, exhaust, hatches, vents and antennas ----------
    roof_fan(R, c, 0.0f, 3.86f, -1.35f, 0.50f);
    roof_fan(R, c, 0.0f, 3.86f, -2.45f, 0.50f);
    roof_fan(R, c, 0.0f, 3.86f, 0.85f, 0.38f);
    // Exhaust silencer housing with two dark outlets.
    R.cub(c.underframe, V3(0.92f, 0.16f, 1.10f), V3(0.0f, 3.92f, -5.00f));
    R.cub(c.dark, V3(1.00f, 0.06f, 1.18f), V3(0.0f, 3.84f, -5.00f));
    for (float sx : {-0.22f, 0.22f}) {
        R.cub(c.dark, V3(0.30f, 0.10f, 0.62f), V3(sx, 4.02f, -5.00f));
        R.cub(c.underframe, V3(0.24f, 0.04f, 0.54f), V3(sx, 4.08f, -5.00f));
    }
    // Roof hatches and panel seams.
    for (float z : {-7.35f, -6.25f, -3.55f, -0.15f, 1.25f, 2.55f, 3.75f}) {
        R.cub(c.steel, V3(1.18f, 0.035f, 0.92f), V3(0.0f, 3.885f, z));
        R.cub(c.dark, V3(1.24f, 0.030f, 0.045f), V3(0.0f, 3.895f, z + 0.46f));
        R.cub(c.dark, V3(1.24f, 0.030f, 0.045f), V3(0.0f, 3.895f, z - 0.46f));
    }
    for (float sx : {-0.68f, 0.68f}) {
        for (float z : {-7.9f, -5.6f, -3.0f, 0.4f, 2.0f, 4.4f}) {
            R.cub(c.dark, V3(0.09f, 0.06f, 0.16f), V3(sx, 3.86f, z));
        }
    }
    // Small vent and antennas near the rear and cab.
    R.cub(c.dark, V3(0.42f, 0.08f, 0.56f), V3(-0.34f, 3.88f, 4.35f));
    R.cyl(c.steel, 0.012f, 0.62f, V3(-0.42f, 4.18f, -7.75f), Basis());
    R.cyl(c.steel, 0.055f, 0.10f, V3(0.46f, 3.93f, 4.20f), Basis());
}

}  // namespace tcore
