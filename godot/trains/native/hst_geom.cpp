#include "hst_geom.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tcore {

const HstSt HST_STATIONS[19] = {
    {-8.65f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f}, {-6.00f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f},
    {-3.00f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f}, {0.00f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f},
    {3.00f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f},  {4.80f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f},
    {5.60f, 1.37f, 1.10f, 3.68f, 0.30f, 0.22f},  {6.00f, 1.36f, 1.10f, 3.68f, 0.30f, 0.22f},
    {6.40f, 1.35f, 1.10f, 3.64f, 0.30f, 0.21f},  {6.80f, 1.33f, 1.10f, 3.56f, 0.29f, 0.19f},
    {7.10f, 1.30f, 1.10f, 3.44f, 0.28f, 0.16f},  {7.40f, 1.26f, 1.10f, 3.22f, 0.26f, 0.13f},
    {7.70f, 1.21f, 1.10f, 2.92f, 0.24f, 0.10f},  {8.00f, 1.15f, 1.10f, 2.62f, 0.21f, 0.08f},
    {8.25f, 1.08f, 1.10f, 2.46f, 0.18f, 0.06f},  {8.45f, 1.01f, 1.10f, 2.36f, 0.15f, 0.04f},
    {8.60f, 0.95f, 1.10f, 2.26f, 0.12f, 0.03f},  {8.70f, 0.89f, 1.11f, 2.14f, 0.09f, 0.02f},
    {8.75f, 0.82f, 1.14f, 2.04f, 0.06f, 0.01f},
};
const int HST_STATION_COUNT = 19;

float hst_section_half_width_at_y(const HstSt& st, float y) {
    std::vector<V3> pts;
    body_section(st.w, st.y0, st.y1, st.shoulder, st.arch, pts);
    float best = -1.0f;
    for (size_t i = 0; i + 1 < pts.size(); i++) {
        V3 a = pts[i], b = pts[i + 1];
        if (a.x < -1e-4f || b.x < -1e-4f) continue;
        float lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
        if (y >= lo - 1e-4f && y <= hi + 1e-4f) {
            float t = std::fabs(b.y - a.y) > 1e-6f ? std::clamp((y - a.y) / (b.y - a.y), 0.0f, 1.0f) : 0.0f;
            float x = a.x + (b.x - a.x) * t;
            best = std::max(best, x);
        }
    }
    return best;
}

HstSt hst_loft_station_at_z(float z) {
    const HstSt& first = HST_STATIONS[0];
    const HstSt& last = HST_STATIONS[HST_STATION_COUNT - 1];
    if (z <= first.z) return first;
    if (z >= last.z) return last;
    for (int i = 0; i + 1 < HST_STATION_COUNT; i++) {
        const HstSt& a = HST_STATIONS[i];
        const HstSt& b = HST_STATIONS[i + 1];
        if (z >= a.z && z <= b.z) {
            float t = (b.z - a.z) > 1e-6f ? (z - a.z) / (b.z - a.z) : 0.0f;
            HstSt s;
            s.z = z;
            s.w = a.w + (b.w - a.w) * t;
            s.y0 = a.y0 + (b.y0 - a.y0) * t;
            s.y1 = a.y1 + (b.y1 - a.y1) * t;
            s.shoulder = a.shoulder + (b.shoulder - a.shoulder) * t;
            s.arch = a.arch + (b.arch - a.arch) * t;
            return s;
        }
    }
    return last;
}

float hst_nose_surface_z(float x, float y) {
    float ax = std::fabs(x);
    float z0 = HST_STATIONS[0].z;
    float z1 = HST_STATIONS[HST_STATION_COUNT - 1].z;
    const int steps = 320;
    float best = -1.0f;
    bool has_prev = false;
    float pz = 0.0f, phw = 0.0f;
    for (int i = 0; i <= steps; i++) {
        float z = z0 + (z1 - z0) * (float)i / (float)steps;
        float hw = hst_section_half_width_at_y(hst_loft_station_at_z(z), y);
        if (hw >= 0.0f) {
            if (hw >= ax) {
                if (has_prev && std::fabs(hw - phw) > 1e-6f && (ax - phw) * (ax - hw) <= 0.0f) {
                    float t = std::clamp((ax - phw) / (hw - phw), 0.0f, 1.0f);
                    float zc = pz + (z - pz) * t;
                    best = std::max(best, zc);
                }
                best = std::max(best, z);
            }
            has_prev = true;
            pz = z;
            phw = hw;
        } else {
            has_prev = false;
        }
    }
    return best;
}

}  // namespace tcore
