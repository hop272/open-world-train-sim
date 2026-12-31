// Port of the Rust Open World InterCity Mk3 coach builder
// (src/train_build_b.rs build_mk3 + mk3_body_mesh, main-rc 110c67de).
// Our own C++ that follows the Rust shapes, dimensions, colours and UVs.
#include <algorithm>
#include <cmath>
#include <vector>

#include "train_rb.h"

namespace tcore {

namespace {

// Mk3 coach body shell with UVs for the livery texture: u runs along the
// coach, v runs from the bottom of the body to the roof. Ported from
// mk3_body_mesh: the Bevy mesh (positions, UVs, indices, computed normals)
// is emitted as textured triangles.
void mk3_body_mesh(Rb& R, int mat, float body_end, float half_w) {
    const float y0 = 1.12f;
    const float y1 = 3.55f;
    const float shoulder = 0.30f;
    const float arch = 0.20f;
    const float stations[2] = {-body_end, body_end};

    std::vector<V3> pts0;
    body_section(1.0f, 0.0f, 1.0f, 0.1f, 0.0f, pts0);
    const int n = (int)pts0.size();

    std::vector<V3> positions;
    std::vector<float> uv_u, uv_v;
    std::vector<uint32_t> indices;
    for (int row = 0; row < 2; row++) {
        float z = stations[row];
        std::vector<V3> pts;
        body_section(half_w, y0, y1, shoulder, arch, pts);
        float u = (float)row;
        for (const V3& p : pts) {
            positions.push_back(V3(p.x, p.y, z));
            uv_u.push_back(u);
            uv_v.push_back(std::clamp((p.y - y0) / (3.78f - y0), 0.0f, 1.0f));
        }
    }
    for (int i = 0; i < n - 1; i++) {
        uint32_t a = (uint32_t)i;
        uint32_t b = (uint32_t)(i + 1);
        uint32_t c = (uint32_t)(n + i);
        uint32_t d = (uint32_t)(n + i + 1);
        indices.push_back(a);
        indices.push_back(c);
        indices.push_back(b);
        indices.push_back(b);
        indices.push_back(c);
        indices.push_back(d);
    }
    // Bottom strip.
    {
        uint32_t a = 0u;
        uint32_t b = (uint32_t)(n - 1);
        uint32_t c = (uint32_t)n;
        uint32_t d = (uint32_t)(2 * n - 1);
        indices.push_back(a);
        indices.push_back(b);
        indices.push_back(c);
        indices.push_back(b);
        indices.push_back(d);
        indices.push_back(c);
    }
    // End caps.
    {
        float fz = body_end, fy0 = y0, fy1 = y1;
        uint32_t f_centre = (uint32_t)positions.size();
        positions.push_back(V3(0.0f, (fy0 + fy1) * 0.5f, fz));
        uv_u.push_back(1.0f);
        uv_v.push_back(0.5f);
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            indices.push_back(f_centre);
            indices.push_back((uint32_t)(n + j));
            indices.push_back((uint32_t)(n + i));
        }
        uint32_t r_centre = (uint32_t)positions.size();
        positions.push_back(V3(0.0f, (fy0 + fy1) * 0.5f, -body_end));
        uv_u.push_back(0.0f);
        uv_v.push_back(0.5f);
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            indices.push_back(r_centre);
            indices.push_back((uint32_t)i);
            indices.push_back((uint32_t)j);
        }
    }

    // Bevy compute_normals: area-weighted face normal accumulation, then
    // normalise.
    std::vector<V3> acc(positions.size(), V3(0, 0, 0));
    for (size_t k = 0; k + 2 < indices.size(); k += 3) {
        uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
        V3 fn = cross(positions[b] - positions[a], positions[c] - positions[a]);
        acc[a] = acc[a] + fn;
        acc[b] = acc[b] + fn;
        acc[c] = acc[c] + fn;
    }
    for (V3& nrm : acc) {
        float len = length(nrm);
        nrm = len > 1e-9f ? nrm * (1.0f / len) : V3(0, 1, 0);
    }
    // Emit the textured shell with exact positions, normals and UVs.
    for (size_t k = 0; k + 2 < indices.size(); k += 3) {
        uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
        R.tri_uv(mat, positions[a], positions[b], positions[c], acc[a], acc[b], acc[c], uv_u[a], uv_v[a], uv_u[b],
                 uv_v[b], uv_u[c], uv_v[c]);
    }
}

}  // namespace

// InterCity Mk3A/B coach: dark graphite body, light grey window band,
// red stripe, end doors, windows per side, roof vents and gangways.
// Port of build_mk3 (the Rust `dir` only fed the rolling bogie parts and is
// not geometry here: trailing vehicles are turned round by build_train).
void build_mk3(Rb& R, const VC& c, float l) {
    const float half = l * 0.5f;
    const float half_w = 1.36f;
    const float wheel_r = 0.457f;
    const float bogie_z = 8.0f;
    const float body_end = half - 0.30f;
    const float axles[2] = {-1.295f, 1.295f};

    bogie(R, c, bogie_z, {axles[0], axles[1]}, wheel_r, false, true);
    bogie(R, c, -bogie_z, {axles[0], axles[1]}, wheel_r, false, true);
    // Underframe equipment: battery boxes, air reservoirs and equipment cases.
    R.cub(c.underframe, V3(2.50f, 0.30f, l - 1.1f), V3(0.0f, 1.10f, 0.0f));
    R.cub(c.underframe, V3(1.95f, 0.58f, 2.5f), V3(0.0f, 0.82f, 0.0f));
    for (float z : {-4.4f, 4.2f}) {
        R.cub(c.underframe, V3(1.80f, 0.52f, 1.65f), V3(0.0f, 0.84f, z));
        R.cub(c.dark, V3(1.86f, 0.055f, 0.10f), V3(0.0f, 1.04f, z + 0.56f));
    }
    for (float side : {-1.0f, 1.0f}) {
        R.cyl(c.steel, 0.23f, 1.6f, V3(side * 0.92f, 0.74f, -2.7f), front_rot());
        R.cub(c.underframe, V3(0.58f, 0.46f, 1.10f), V3(side * 0.95f, 0.82f, 2.9f));
        R.cub(c.underframe, V3(0.58f, 0.46f, 1.10f), V3(side * 0.95f, 0.82f, -5.6f));
    }

    // Body shell with the InterCity Swallow livery texture.
    int body_mat = c.mk3_body >= 0 ? c.mk3_body : c.body;
    mk3_body_mesh(R, body_mat, body_end, half_w);
    R.roof_cap(c.roof, {{-body_end, half_w, 3.25f, 3.55f, 0.30f, 0.20f}, {body_end, half_w, 3.25f, 3.55f, 0.30f, 0.20f}});

    for (float side : {-1.0f, 1.0f}) {
        // Large Mk3 windows in the dark grey upper body.
        for (int i = 0; i < 8; i++) {
            float z = -7.35f + (float)i * 2.10f;
            R.cub(c.dark, V3(0.045f, 0.68f, 1.56f), V3(side * (half_w + 0.012f), 3.03f, z));
            R.cub(c.glass, V3(0.052f, 0.58f, 1.44f), V3(side * (half_w + 0.018f), 3.03f, z));
            // Sliding vent bar near the top of each window.
            R.cub(c.dark, V3(0.056f, 0.035f, 1.40f), V3(side * (half_w + 0.022f), 3.25f, z));
        }
        // End doors with the livery bands, drop light and steps.
        for (float end : {-1.0f, 1.0f}) {
            float z = end * (half - 1.85f);
            float dx = side * (half_w + 0.012f);
            R.cub(c.body, V3(0.030f, 0.86f, 0.86f), V3(dx, 3.01f, z));
            R.cub(c.white, V3(0.032f, 0.12f, 0.86f), V3(dx + side * 0.001f, 2.51f, z));
            R.cub(c.stripe, V3(0.032f, 0.16f, 0.86f), V3(dx + side * 0.001f, 2.37f, z));
            R.cub(c.band, V3(0.030f, 1.10f, 0.86f), V3(dx, 1.72f, z));
            for (float dz : {-0.44f, 0.44f}) {
                R.cub(c.dark, V3(0.038f, 2.24f, 0.022f), V3(dx + side * 0.002f, 2.30f, z + dz));
            }
            R.cub(c.dark, V3(0.045f, 0.62f, 0.46f), V3(side * (half_w + 0.024f), 3.02f, z));
            R.cub(c.glass, V3(0.052f, 0.52f, 0.37f), V3(side * (half_w + 0.030f), 3.02f, z));
            R.cub(c.steel, V3(0.04f, 0.035f, 0.14f), V3(side * (half_w + 0.045f), 2.30f, z - 0.32f));
            handrail(R, c, side * (half_w + 0.06f), 1.60f, 3.25f, z - 0.56f, 0.045f);
            handrail(R, c, side * (half_w + 0.06f), 1.60f, 3.25f, z + 0.56f, 0.045f);
            R.cub(c.steel, V3(0.34f, 0.05f, 0.86f), V3(side * 1.18f, 0.62f, z));
        }
        // Bottom skirt line.
        R.cub(c.dark, V3(0.05f, 0.10f, l - 1.6f), V3(side * (half_w - 0.005f), 1.23f, 0.0f));
    }

    // Coach ends: deep gangways to meet the next vehicle, no buffers.
    for (float end : {-1.0f, 1.0f}) {
        float face = end * body_end;
        R.cub(c.dark, V3(2.50f, 2.30f, 0.06f), V3(0.0f, 2.35f, face - end * 0.02f));
        R.cub(c.rubber, V3(1.28f, 1.86f, 0.62f), V3(0.0f, 2.46f, face + end * 0.33f));
        for (int k = 0; k < 7; k++) {
            R.cub(c.dark, V3(1.34f, 1.92f, 0.035f), V3(0.0f, 2.46f, face + end * (0.06f + (float)k * 0.085f)));
        }
        R.cub(c.body, V3(1.46f, 0.17f, 0.58f), V3(0.0f, 3.44f, face + end * 0.30f));
        R.cub(c.underframe, V3(1.44f, 0.12f, 0.56f), V3(0.0f, 1.46f, face + end * 0.30f));
        // Jumper cable box under the gangway.
        R.cub(c.dark, V3(0.36f, 0.30f, 0.24f), V3(0.0f, 1.05f, face + end * 0.16f));
    }

    // Roof vents and air-conditioning banks.
    for (float z : {-8.2f, -4.9f, -1.5f, 1.9f, 5.1f, 8.2f}) {
        R.cub(c.roof, V3(1.20f, 0.13f, 1.05f), V3(0.0f, 3.77f, z));
        R.cub(c.steel, V3(1.28f, 0.035f, 0.10f), V3(0.0f, 3.83f, z + 0.46f));
    }
    for (float sx : {-0.58f, 0.58f}) {
        for (float z : {-6.7f, -3.2f, 0.2f, 3.6f, 6.9f}) {
            R.cub(c.dark, V3(0.30f, 0.045f, 0.72f), V3(sx, 3.765f, z));
        }
    }
    for (float z : {-8.7f, -6.2f, 6.2f, 8.7f}) {
        R.ring(c.steel, 0.045f, 0.090f, V3(0.0f, 3.76f, z), Basis());
    }
}

}  // namespace tcore
