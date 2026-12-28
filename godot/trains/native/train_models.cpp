// Open World Train Sim: procedural models for the five built-in trains.
//
// Vehicle local frame: origin at rail top under the vehicle centre, +Y up,
// +Z toward the front of the train (the nose), +X to the train's side. Each
// vehicle is built from lofted body shells with liveries painted face by
// face (same colours and band heights as the Rust game's livery code),
// windows, doors, lights, roof equipment, bogies, buffers and couplers.
// Wheelsets are separate meshes so Godot can spin them with the distance run.
#include <algorithm>
#include <cmath>
#include <functional>

#include "train_core.h"

namespace tcore {

static const float MPI = 3.14159265358979f;
static float mrad(float d) { return d * MPI / 180.0f; }

// ------------------------------------------------------------- HST nose ----
// Body stations of the Class 43 power car from the Rust hst_livery.rs:
// (z, half_width, bottom_y, top_y, shoulder, roof_arch).
static const float HST_ST[19][6] = {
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

static float hst_half_width_at_y(const float st[6], float y) {
    std::vector<V3> pts;
    body_section(st[1], st[2], st[3], st[4], st[5], pts);
    float best = -1.0f;
    for (size_t i = 0; i + 1 < pts.size(); i++) {
        V3 a = pts[i], b = pts[i + 1];
        if (a.x < -1e-4f || b.x < -1e-4f) continue;
        float lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
        if (y >= lo - 1e-4f && y <= hi + 1e-4f) {
            float t = std::fabs(b.y - a.y) > 1e-6f ? std::clamp((y - a.y) / (b.y - a.y), 0.0f, 1.0f) : 0.0f;
            best = std::max(best, a.x + (b.x - a.x) * t);
        }
    }
    return best;
}

static void hst_station_at_z(float z, float out[6]) {
    if (z <= HST_ST[0][0]) {
        for (int k = 0; k < 6; k++) out[k] = HST_ST[0][k];
        return;
    }
    if (z >= HST_ST[18][0]) {
        for (int k = 0; k < 6; k++) out[k] = HST_ST[18][k];
        return;
    }
    for (int i = 0; i < 18; i++) {
        if (z >= HST_ST[i][0] && z <= HST_ST[i + 1][0]) {
            float t = (z - HST_ST[i][0]) / (HST_ST[i + 1][0] - HST_ST[i][0]);
            for (int k = 0; k < 6; k++) out[k] = HST_ST[i][k] + (HST_ST[i + 1][k] - HST_ST[i][k]) * t;
            return;
        }
    }
    for (int k = 0; k < 6; k++) out[k] = HST_ST[18][k];
}

// Z of the lofted HST nose surface at (x, y), or -1 when outside the body.
float hst_nose_surface_z(float x, float y) {
    float ax = std::fabs(x);
    float z0 = HST_ST[0][0], z1 = HST_ST[18][0];
    const int steps = 240;
    float best = -1.0f;
    bool has_prev = false;
    float pz = 0, phw = 0;
    for (int i = 0; i <= steps; i++) {
        float z = z0 + (z1 - z0) * (float)i / steps;
        float st[6];
        hst_station_at_z(z, st);
        float hw = hst_half_width_at_y(st, y);
        if (hw >= 0.0f) {
            if (hw >= ax) {
                if (has_prev && std::fabs(hw - phw) > 1e-6f && (ax - phw) * (ax - hw) <= 0.0f) {
                    float t = std::clamp((ax - phw) / (hw - phw), 0.0f, 1.0f);
                    best = std::max(best, pz + (z - pz) * t);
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

// ------------------------------------------------------------- materials ---
enum MatRole {
    MR_PAINT, MR_BAND, MR_ACCENT, MR_BAND2, MR_ROOF, MR_GLASS, MR_BLACK, MR_UNDER, MR_WHEEL, MR_STEEL, MR_BUFFER,
    MR_YELLOW, MR_WHITE, MR_RED, MR_HEAD, MR_TAIL, MR_GRILLE, MR_COAL, MR_CREAM, MR_DOOR, MR_COUNT
};

struct Kit {
    MeshBuilder& mb;
    int m[MR_COUNT];

    Kit(MeshBuilder& b, int livery) : mb(b) {
        float pr = 0.5f, pg = 0.5f, pb = 0.5f;  // paint
        float br = 0.7f, bg = 0.7f, bb = 0.7f;  // band
        float ar = 0.9f, ag = 0.7f, ab = 0.1f;  // accent
        float dr = 0.9f, dg = 0.9f, db = 0.88f; // band2
        switch (livery) {
            case LIV_GBRF: pr = 0.92f; pg = 0.34f; pb = 0.035f; br = 0.035f; bg = 0.115f; bb = 0.30f; ar = 0.97f; ag = 0.78f; ab = 0.055f; dr = 0.90f; dg = 0.90f; db = 0.87f; break;
            case LIV_INTERCITY: pr = 0.21f; pg = 0.225f; pb = 0.24f; br = 0.79f; bg = 0.10f; bb = 0.125f; ar = 0.94f; ag = 0.67f; ab = 0.086f; dr = 0.78f; dg = 0.78f; db = 0.75f; break;
            case LIV_NORTHERN: pr = 0.28f; pg = 0.11f; pb = 0.42f; br = 0.92f; bg = 0.93f; bb = 0.95f; ar = 0.10f; ag = 0.62f; ab = 0.62f; dr = 0.96f; dg = 0.96f; db = 0.96f; break;
            case LIV_COAL: pr = 0.38f; pg = 0.17f; pb = 0.10f; br = 0.20f; bg = 0.20f; bb = 0.21f; ar = 0.80f; ag = 0.72f; ab = 0.15f; dr = 0.82f; dg = 0.74f; db = 0.20f; break;
            case LIV_PENDOLINO: pr = 0.82f; pg = 0.835f; pb = 0.85f; br = 0.74f; bg = 0.095f; bb = 0.11f; ar = 0.035f; ag = 0.04f; ab = 0.05f; dr = 0.93f; dg = 0.35f; db = 0.07f; break;
            case LIV_BR_GREEN: pr = 0.06f; pg = 0.22f; pb = 0.12f; br = 0.88f; bg = 0.66f; bb = 0.08f; ar = 0.05f; ag = 0.06f; ab = 0.05f; dr = 0.90f; dg = 0.77f; db = 0.14f; break;
        }
        m[MR_PAINT] = mb.mat("paint", pr, pg, pb, 0.30f, 0.32f);
        m[MR_BAND] = mb.mat("band", br, bg, bb, 0.25f, 0.35f);
        m[MR_ACCENT] = mb.mat("accent", ar, ag, ab, 0.10f, 0.40f);
        m[MR_BAND2] = mb.mat("band2", dr, dg, db, 0.25f, 0.38f);
        m[MR_ROOF] = mb.mat("roof", 0.20f, 0.21f, 0.225f, 0.25f, 0.62f);
        m[MR_GLASS] = mb.mat("glass", 0.05f, 0.08f, 0.11f, 0.5f, 0.04f, 0.0f, 0.86f);
        m[MR_BLACK] = mb.mat("black", 0.022f, 0.024f, 0.027f, 0.15f, 0.5f);
        m[MR_UNDER] = mb.mat("underframe", 0.095f, 0.10f, 0.11f, 0.35f, 0.7f);
        m[MR_WHEEL] = mb.mat("wheel", 0.16f, 0.16f, 0.17f, 0.75f, 0.38f);
        m[MR_STEEL] = mb.mat("steel", 0.55f, 0.56f, 0.58f, 0.9f, 0.24f);
        m[MR_BUFFER] = mb.mat("buffer", 0.30f, 0.31f, 0.33f, 0.85f, 0.33f);
        m[MR_YELLOW] = mb.mat("yellow", 0.94f, 0.70f, 0.06f, 0.10f, 0.40f);
        m[MR_WHITE] = mb.mat("white", 0.93f, 0.93f, 0.90f, 0.10f, 0.40f);
        m[MR_RED] = mb.mat("red", 0.62f, 0.06f, 0.05f, 0.10f, 0.45f);
        m[MR_HEAD] = mb.mat("headlight", 1.0f, 0.96f, 0.85f, 0.0f, 0.25f, 2.2f);
        m[MR_TAIL] = mb.mat("taillight", 1.0f, 0.07f, 0.04f, 0.0f, 0.3f, 1.6f);
        m[MR_GRILLE] = mb.mat("grille", 0.055f, 0.06f, 0.065f, 0.45f, 0.5f);
        m[MR_COAL] = mb.mat("coal", 0.045f, 0.045f, 0.05f, 0.0f, 0.95f);
        m[MR_CREAM] = mb.mat("cream", 0.80f, 0.76f, 0.62f, 0.1f, 0.45f);
        m[MR_DOOR] = mb.mat("door", 0.74f, 0.095f, 0.11f, 0.3f, 0.35f);
    }
};

// --------------------------------------------------------------- helpers ---
struct Station {
    float z, w, y0, y1, shoulder, arch;
};

using ColourFn = std::function<int(float z, float y, bool on_roof)>;

// Loft a body shell along the stations, choosing the material of each face
// from the paint function. Normals are smooth around the section.
static void add_shell(MeshBuilder& mb, const std::vector<Station>& st, const std::vector<float>& extra_y, const ColourFn& colour, int end_mat = -1) {
    int ns = (int)st.size();
    if (ns < 2) return;
    std::vector<std::vector<V3>> rings(ns);
    std::vector<std::vector<V3>> norms(ns);
    for (int s = 0; s < ns; s++) {
        body_section_ex(st[s].w, st[s].y0, st[s].y1, st[s].shoulder, st[s].arch, extra_y.empty() ? nullptr : extra_y.data(), (int)extra_y.size(), rings[s]);
        int n = (int)rings[s].size();
        norms[s].resize(n);
        for (int i = 0; i < n; i++) {
            V3 p = rings[s][(i + n - 1) % n], q = rings[s][i], r = rings[s][(i + 1) % n];
            V3 t0 = q - p, t1 = r - q;
            V3 n0(-t0.y, t0.x, 0), n1(-t1.y, t1.x, 0);
            norms[s][i] = normalize(n0 + n1);
        }
    }
    int n = (int)rings[0].size();
    for (int s = 0; s + 1 < ns; s++) {
        float zm = (st[s].z + st[s + 1].z) * 0.5f;
        float side_top = st[s].y1 - std::min(st[s].shoulder, (st[s].y1 - st[s].y0) * 0.48f);
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            V3 a = rings[s][i], b = rings[s][j], c = rings[s + 1][j], d = rings[s + 1][i];
            float ym = (a.y + b.y) * 0.5f;
            bool on_roof = ym > side_top - 0.01f;
            int mat = colour(zm, ym, on_roof);
            V3 na = norms[s][i], nb = norms[s][j], nc = norms[s + 1][j], nd = norms[s + 1][i];
            mb.tri_n(mat, V3(a.x, a.y, st[s].z), V3(b.x, b.y, st[s].z), V3(c.x, c.y, st[s + 1].z), na, nb, nc);
            mb.tri_n(mat, V3(a.x, a.y, st[s].z), V3(c.x, c.y, st[s + 1].z), V3(d.x, d.y, st[s + 1].z), na, nc, nd);
        }
    }
    // End caps.
    auto cap = [&](int s, float dir) {
        float z = st[s].z;
        V3 centre(0.0f, (st[s].y0 + st[s].y1) * 0.5f, z);
        int mat = end_mat >= 0 ? end_mat : colour(z, centre.y, false);
        for (int i = 0; i < n; i++) {
            V3 a = rings[s][i], b = rings[s][(i + 1) % n];
            mb.tri_flat(mat, V3(a.x, a.y, z), V3(b.x, b.y, z), centre, V3(0, 0, dir));
        }
    };
    cap(0, -1.0f);
    cap(ns - 1, 1.0f);
}

static void add_buffers(Kit& k, float zhalf, bool buffers, bool coupler, int beam_mat, float y_beam = 1.02f) {
    for (int side = -1; side <= 1; side += 2) {
        float z = side * (zhalf + 0.06f);
        k.mb.box(V3(0, y_beam, z), V3(2.62f, 0.42f, 0.12f), beam_mat);
        if (buffers) {
            for (int sx = -1; sx <= 1; sx += 2) {
                float x = sx * 0.86f;
                k.mb.cyl(V3(x, 1.05f, side * (zhalf + 0.20f)), 0.15f, 0.18f, k.m[MR_BUFFER], 2, 14);
                k.mb.cyl(V3(x, 1.05f, side * (zhalf + 0.34f)), 0.075f, 0.16f, k.m[MR_STEEL], 2, 10);
                k.mb.cyl(V3(x, 1.05f, side * (zhalf + 0.41f)), 0.20f, 0.045f, k.m[MR_BUFFER], 2, 18);
            }
        }
        if (coupler) {
            k.mb.box(V3(0, 1.00f, side * (zhalf + 0.22f)), V3(0.16f, 0.24f, 0.30f), k.m[MR_BLACK]);
            k.mb.box(V3(0, 0.94f, side * (zhalf + 0.40f)), V3(0.10f, 0.14f, 0.10f), k.m[MR_STEEL]);
        }
    }
}

// Bogie frame with axle boxes, springs and bolster (axles themselves are
// separate spinning meshes).
static void add_bogie(Kit& k, float zc, float r, int axles, float wheelbase, bool heavy) {
    float len = (axles == 3 ? wheelbase + 1.0f : wheelbase + 0.86f);
    for (int sx = -1; sx <= 1; sx += 2) {
        k.mb.box(V3(sx * 0.98f, 0.44f, zc), V3(0.12f, heavy ? 0.26f : 0.20f, len), k.m[MR_UNDER]);
        for (int a = 0; a < axles; a++) {
            float az = axles == 2 ? zc + (a == 0 ? -wheelbase * 0.5f : wheelbase * 0.5f)
                                  : zc + (-wheelbase * 0.5f + wheelbase * a / (axles - 1));
            k.mb.box(V3(sx * 0.93f, r + 0.04f, az), V3(0.24f, 0.26f, 0.24f), k.m[MR_STEEL]);
            k.mb.cyl(V3(sx * 0.98f, r + 0.34f, az), 0.085f, 0.26f, k.m[MR_STEEL], 1, 10);
        }
    }
    k.mb.box(V3(0, 0.52f, zc), V3(1.86f, 0.18f, 0.34f), k.m[MR_UNDER]);
    k.mb.box(V3(0, 0.72f, zc), V3(1.30f, 0.22f, 0.52f), k.m[MR_UNDER]);
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            k.mb.cyl(V3(sx * 0.98f, 0.70f, zc + sz * 0.42f), 0.095f, 0.26f, k.m[MR_BUFFER], 1, 10);
        }
    }
}

static MeshData make_wheelset(float r, bool disc) {
    MeshBuilder wb;
    int wm = wb.mat("wheel", 0.16f, 0.16f, 0.17f, 0.75f, 0.38f);
    int sm = wb.mat("wheel_tread", 0.42f, 0.43f, 0.45f, 0.95f, 0.22f);
    int dm = wb.mat("brake_disc", 0.30f, 0.30f, 0.32f, 0.85f, 0.35f);
    for (int sx = -1; sx <= 1; sx += 2) {
        float x = sx * 0.7175f;
        wb.cyl(V3(x, 0, 0), r, 0.13f, wm, 0, 22);
        wb.cyl(V3(x - sx * 0.075f, 0, 0), r + 0.028f, 0.028f, sm, 0, 22);  // flange on rail side
        wb.cyl(V3(x + sx * 0.075f, 0, 0), r * 0.62f, 0.05f, wm, 0, 18);   // wheel boss
        if (disc) {
            wb.cyl(V3(sx * 0.34f, 0, 0), r * 0.80f, 0.035f, dm, 0, 20);
        }
    }
    wb.cyl(V3(0, 0, 0), 0.075f, 1.92f, sm, 0, 12);
    (void)dm;
    return wb.data;
}

static void add_axle_meshes(VehicleModel& vm, const VehicleDef& v) {
    MeshData ws = make_wheelset(v.wheel_radius_m, v.bogie_count == 2 && v.kind == VK_COACH);
    for (float z : v.axle_offsets_m) {
        AxleMesh am;
        am.z = z;
        am.mesh = ws;
        vm.axles.push_back(am);
    }
}

static LabelDef mk_label(const std::string& text, V3 pos, int side, float height, float r, float g, float b) {
    LabelDef l;
    l.text = text;
    l.pos = pos;
    l.height = height;
    l.r = r;
    l.g = g;
    l.b = b;
    if (side > 0) {
        l.basis.x = V3(0, 0, -1);
        l.basis.y = V3(0, 1, 0);
        l.basis.z = V3(1, 0, 0);
    } else {
        l.basis.x = V3(0, 0, 1);
        l.basis.y = V3(0, 1, 0);
        l.basis.z = V3(-1, 0, 0);
    }
    return l;
}

static LabelDef mk_front_label(const std::string& text, V3 pos, float height, float r, float g, float b) {
    LabelDef l;
    l.text = text;
    l.pos = pos;
    l.height = height;
    l.r = r;
    l.g = g;
    l.b = b;
    l.basis.x = V3(-1, 0, 0);
    l.basis.y = V3(0, 1, 0);
    l.basis.z = V3(0, 0, -1);
    return l;
}

// Glass window on a side, half_width is the body side x.
static void side_window(Kit& k, float x, float y, float z, float hw, float hh, float hl, bool frame = true) {
    for (int sx = -1; sx <= 1; sx += 2) {
        if (frame) k.mb.box(V3(sx * (x + 0.004f), y, z), V3(0.012f, hh + 0.10f, hl + 0.10f), k.m[MR_BLACK]);
        k.mb.box(V3(sx * (x + 0.012f), y, z), V3(0.012f, hh, hl), k.m[MR_GLASS]);
    }
}

// ------------------------------------------------------------------ HST ----
static VehicleModel build_hst_power_car(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_INTERCITY);
    const int FALCON = k.m[MR_PAINT], ROOF = k.m[MR_ROOF], SILVER = k.m[MR_BAND2], WHITE = k.m[MR_WHITE], RED = k.m[MR_BAND],
              YELLOW = k.m[MR_ACCENT], CREAM = k.m[MR_CREAM];
    // Livery of the Class 43 power car, ported from the Rust hst_livery.rs.
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof && y > 2.57f) {
            if (z >= 5.0f && z <= 6.95f) return YELLOW;
            if (z > 6.95f) return FALCON;
            return ROOF;
        }
        if (y > 2.57f) return FALCON;
        if (y > 2.45f) return WHITE;
        if (y > 2.29f) return RED;
        if (z > 7.95f && y > 2.16f) return WHITE;
        if (z > 7.95f && y > 1.88f) return FALCON;
        float boundary = 3.75f + (y - 1.10f) * (4.55f - 3.75f) / (2.29f - 1.10f);
        if (z > boundary) return YELLOW;
        if (z < -2.55f) return CREAM;
        return SILVER;
    };
    std::vector<Station> st;
    for (auto& s : HST_ST) st.push_back({s[0], s[1], s[2], s[3], s[4], s[5]});
    add_shell(mb, st, {1.88f, 2.16f, 2.29f, 2.45f, 2.57f}, colour, ROOF);

    // Windscreen on the raked nose.
    {
        std::vector<V3> b = {{-0.93f, 2.86f, 0}, {0.93f, 2.86f, 0}, {0.84f, 3.55f, 0}, {-0.84f, 3.55f, 0}};
        std::vector<V3> pts;
        for (auto& p : b) {
            float z = hst_nose_surface_z(p.x, p.y);
            if (z < 0) z = 7.3f;
            pts.push_back(V3(p.x, p.y, z + 0.012f));
        }
        int gm = mb.mat("windscreen", 0.02f, 0.035f, 0.05f, 0.4f, 0.04f, 0.0f, 0.88f);
        V3 n = normalize(V3(0, 0.45f, 1.0f));
        // frame
        for (int i = 0; i < 4; i++) {
            int j = (i + 1) % 4;
            mb.beam(pts[i] + V3(0, 0, -0.01f), pts[j] + V3(0, 0, -0.01f), 0.035f, k.m[MR_BLACK], 6);
        }
        mb.quad_flat(gm, pts[0], pts[1], pts[2], pts[3], n);
        // central sun visor / divider
        mb.box(V3(0, 3.21f, hst_nose_surface_z(0, 3.21f) + 0.03f), V3(0.07f, 0.72f, 0.05f), k.m[MR_BLACK], rot_x(24.0f));
    }
    // Cab side windows and doors.
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 1.345f, 3.03f, 6.15f), V3(0.02f, 0.72f, 0.92f), k.m[MR_BLACK]);
        mb.box(V3(sx * 1.355f, 3.03f, 6.15f), V3(0.02f, 0.60f, 0.80f), k.m[MR_GLASS]);
        // cab door at z = 5.5
        mb.box(V3(sx * 1.36f, 2.36f, 5.45f), V3(0.02f, 1.92f, 0.56f), k.m[MR_GLASS]);
        mb.box(V3(sx * 1.365f, 2.36f, 5.45f), V3(0.02f, 0.70f, 0.44f), k.m[MR_GLASS]);
    }
    // Lights: marker + headlight + tail lamps on the nose.
    {
        float zl = hst_nose_surface_z(0.62f, 2.02f);
        if (zl < 0) zl = 8.70f;
        for (int sx = -1; sx <= 1; sx += 2) {
            mb.cyl(V3(sx * 0.62f, 2.02f, zl + 0.02f), 0.105f, 0.05f, k.m[MR_HEAD], 2, 16);
            mb.cyl(V3(sx * 0.62f, 1.84f, zl - 0.02f), 0.06f, 0.04f, k.m[MR_TAIL], 2, 12);
            mb.cyl(V3(sx * 0.44f, 2.02f, zl + 0.03f), 0.06f, 0.04f, k.m[MR_HEAD], 2, 12);
        }
    }
    // Roof equipment: fan grille, radiator grille, exhaust and horns.
    mb.box(V3(0, 3.905f, 0.6f), V3(1.3f, 0.06f, 2.0f), k.m[MR_GRILLE]);
    for (int i = 0; i < 5; i++) mb.box(V3(0, 3.94f, -0.2f + i * 0.4f), V3(1.35f, 0.03f, 0.08f), k.m[MR_STEEL]);
    mb.cyl(V3(0, 3.95f, 3.3f), 0.17f, 0.16f, k.m[MR_BLACK], 1, 14);
    mb.box(V3(0, 3.92f, -4.4f), V3(1.5f, 0.05f, 2.6f), k.m[MR_GRILLE]);
    for (int i = 0; i < 8; i++) mb.box(V3(0, 3.945f, -5.5f + i * 0.31f), V3(1.4f, 0.025f, 0.07f), k.m[MR_ROOF]);
    mb.box(V3(0.95f, 3.93f, 4.6f), V3(0.30f, 0.12f, 0.42f), k.m[MR_BLACK]);
    // Nose lamp bezel and nose skirt.
    mb.box(V3(0, 1.42f, 8.72f), V3(1.50f, 0.18f, 0.14f), k.m[MR_BLACK]);
    // Underframe and bogies.
    mb.box(V3(0, 0.90f, 0), V3(2.30f, 0.34f, 15.4f), k.m[MR_UNDER]);
    mb.box(V3(0, 0.62f, 0), V3(1.7f, 0.42f, 3.2f), k.m[MR_UNDER]);
    add_bogie(k, 6.45f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_bogie(k, -6.45f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_buffers(k, 8.75f, true, true, k.m[MR_ROOF]);
    add_axle_meshes(vm, v);
    // Lettering.
    vm.labels.push_back(mk_label("INTERCITY", V3(1.385f, 2.72f, -1.0f), 1, 0.20f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label("INTERCITY", V3(-1.385f, 2.72f, -1.0f), -1, 0.20f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label(v.label, V3(1.385f, 2.74f, 6.3f), 1, 0.16f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label(v.label, V3(-1.385f, 2.74f, 6.3f), -1, 0.16f, 0.93f, 0.93f, 0.90f));
    vm.body = mb.data;
    vm.cab_id = v.cab;
    return vm;
}

static VehicleModel build_hst_coach(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_INTERCITY);
    const int FALCON = k.m[MR_PAINT], ROOF = k.m[MR_ROOF], SILVER = k.m[MR_BAND2], WHITE = k.m[MR_WHITE], RED = k.m[MR_BAND];
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof) return ROOF;
        if (y > 2.57f) return FALCON;
        if (y > 2.45f) return WHITE;
        if (y > 2.29f) return RED;
        return SILVER;
    };
    float hl = 11.5f;
    std::vector<Station> st = {
        {-hl, 1.36f, 1.02f, 3.62f, 0.28f, 0.14f}, {-hl + 0.35f, 1.41f, 1.02f, 3.80f, 0.32f, 0.20f},
        {-6.0f, 1.41f, 1.02f, 3.80f, 0.32f, 0.20f}, {0.0f, 1.41f, 1.02f, 3.80f, 0.32f, 0.20f},
        {6.0f, 1.41f, 1.02f, 3.80f, 0.32f, 0.20f}, {hl - 0.35f, 1.41f, 1.02f, 3.80f, 0.32f, 0.20f},
        {hl, 1.36f, 1.02f, 3.62f, 0.28f, 0.14f},
    };
    add_shell(mb, st, {2.29f, 2.45f, 2.57f}, colour, ROOF);
    // Windows: eight per side, dark glass in black frames.
    for (int i = 0; i < 8; i++) {
        float z = -7.9f + i * 2.14f;
        side_window(k, 1.41f, 3.08f, z, 0.0f, 0.68f, 1.02f);
    }
    // Doors at both ends with droplight windows.
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            float z = sz * 10.25f;
            mb.box(V3(sx * 1.412f, 2.36f, z), V3(0.018f, 1.92f, 0.58f), k.m[MR_BAND2]);
            mb.box(V3(sx * 1.420f, 3.06f, z), V3(0.014f, 0.60f, 0.40f), k.m[MR_GLASS]);
            mb.box(V3(sx * 1.414f, 2.36f, z + sz * 0.29f), V3(0.02f, 1.94f, 0.03f), k.m[MR_BLACK]);
        }
    }
    // Toilet windows (small) near the doors.
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            mb.box(V3(sx * 1.415f, 3.10f, sz * 9.35f), V3(0.014f, 0.42f, 0.26f), k.m[MR_BLACK]);
            mb.box(V3(sx * 1.42f, 3.10f, sz * 9.35f), V3(0.014f, 0.34f, 0.18f), k.m[MR_GLASS]);
        }
    }
    // Roof vents.
    for (int sz = -1; sz <= 1; sz += 2) mb.box(V3(0, 3.98f, sz * 4.2f), V3(0.7f, 0.10f, 0.9f), k.m[MR_ROOF]);
    mb.box(V3(0, 3.99f, 0), V3(0.5f, 0.08f, 2.6f), k.m[MR_GRILLE]);
    // Underframe, equipment and bogies.
    mb.box(V3(0, 0.92f, 0), V3(2.60f, 0.30f, 21.4f), k.m[MR_UNDER]);
    for (int sz = -1; sz <= 1; sz += 2) {
        mb.box(V3(0, 0.62f, sz * 4.6f), V3(2.1f, 0.50f, 3.2f), k.m[MR_UNDER]);
        mb.cyl(V3(0, 0.70f, sz * 2.2f), 0.26f, 1.7f, k.m[MR_UNDER], 2, 12);
    }
    add_bogie(k, 8.0f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_bogie(k, -8.0f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_buffers(k, hl, true, false, k.m[MR_ROOF]);
    for (int sz = -1; sz <= 1; sz += 2) {
        mb.box(V3(0, 2.45f, sz * (hl + 0.05f)), V3(1.10f, 2.20f, 0.20f), k.m[MR_BLACK]);  // gangway
        mb.box(V3(0, 1.25f, sz * (hl + 0.02f)), V3(2.70f, 0.24f, 0.06f), k.m[MR_ROOF]);
    }
    add_axle_meshes(vm, v);
    vm.labels.push_back(mk_label("INTERCITY", V3(1.425f, 2.70f, 8.3f), 1, 0.17f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label("INTERCITY", V3(-1.425f, 2.70f, 8.3f), -1, 0.17f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label("Mk3", V3(1.425f, 2.70f, -8.3f), 1, 0.16f, 0.93f, 0.93f, 0.90f));
    vm.labels.push_back(mk_label("Mk3", V3(-1.425f, 2.70f, -8.3f), -1, 0.16f, 0.93f, 0.93f, 0.90f));
    vm.body = mb.data;
    return vm;
}

// -------------------------------------------------------------- Class 66 ---
static VehicleModel build_class66(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_GBRF);
    const int ORANGE = k.m[MR_PAINT], BLUE = k.m[MR_BAND], YELLOW = k.m[MR_ACCENT], ROOF = k.m[MR_ROOF], GRILLE = k.m[MR_GRILLE];
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof) return ROOF;
        if (z > 9.45f && y < 3.62f) return YELLOW;
        if (y < 1.42f) return k.m[MR_UNDER];
        if (y < 1.80f) return BLUE;
        if (y < 1.92f) return YELLOW;
        return ORANGE;
    };
    // Rear short hood (radiator end), engine hood and cab at the front.
    std::vector<Station> st = {
        {-10.05f, 1.20f, 1.24f, 2.86f, 0.14f, 0.06f}, {-9.80f, 1.30f, 1.24f, 3.00f, 0.16f, 0.08f},
        {-8.20f, 1.34f, 1.24f, 3.05f, 0.16f, 0.08f},  {-8.05f, 1.38f, 1.24f, 3.78f, 0.26f, 0.14f},
        {-6.00f, 1.38f, 1.24f, 3.78f, 0.26f, 0.14f},  {0.0f, 1.38f, 1.24f, 3.78f, 0.26f, 0.14f},
        {2.20f, 1.38f, 1.24f, 3.78f, 0.26f, 0.14f},   {2.30f, 1.42f, 1.24f, 3.94f, 0.32f, 0.16f},
        {7.50f, 1.42f, 1.24f, 3.94f, 0.32f, 0.16f},   {9.55f, 1.42f, 1.24f, 3.92f, 0.32f, 0.16f},
        {9.90f, 1.40f, 1.24f, 3.84f, 0.30f, 0.14f},   {10.05f, 1.36f, 1.24f, 3.74f, 0.28f, 0.12f},
    };
    add_shell(mb, st, {1.42f, 1.80f, 1.92f}, colour);
    // Front end: warning panel edge, lamp cluster, windscreens.
    mb.box(V3(0, 1.02f, 10.04f), V3(2.66f, 0.44f, 0.12f), BLUE);
    mb.box(V3(0, 3.58f, 10.055f), V3(1.24f, 0.36f, 0.05f), k.m[MR_BLACK]);
    mb.cyl(V3(0, 3.58f, 10.085f), 0.105f, 0.05f, k.m[MR_HEAD], 2, 16);
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 0.44f, 3.58f, 10.085f), V3(0.16f, 0.11f, 0.04f), k.m[MR_HEAD]);
        mb.box(V3(sx * 0.92f, 1.62f, 10.06f), V3(0.16f, 0.11f, 0.04f), k.m[MR_TAIL]);
    }
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 0.60f, 3.06f, 9.94f), V3(0.84f, 0.80f, 0.07f), k.m[MR_BLACK], rot_x(-12.0f));
        mb.box(V3(sx * 0.60f, 3.06f, 9.975f), V3(0.74f, 0.70f, 0.07f), k.m[MR_GLASS], rot_x(-12.0f));
    }
    // Cab side windows and doors.
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 1.43f, 3.12f, 8.30f), V3(0.02f, 0.74f, 1.00f), k.m[MR_BLACK]);
        mb.box(V3(sx * 1.44f, 3.12f, 8.30f), V3(0.02f, 0.64f, 0.90f), k.m[MR_GLASS]);
        mb.box(V3(sx * 1.43f, 2.38f, 6.70f), V3(0.02f, 1.94f, 0.60f), BLUE);
        mb.box(V3(sx * 1.44f, 3.10f, 6.70f), V3(0.02f, 0.66f, 0.42f), k.m[MR_GLASS]);
        mb.box(V3(sx * 1.435f, 2.38f, 7.02f), V3(0.02f, 1.96f, 0.03f), k.m[MR_BLACK]);
    }
    // Engine hood side grilles and doors.
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int i = 0; i < 6; i++) {
            float z = -7.0f + i * 1.45f;
            mb.box(V3(sx * 1.388f, 2.86f, z), V3(0.02f, 0.86f, 1.06f), GRILLE);
            for (int s = 0; s < 5; s++) mb.box(V3(sx * 1.40f, 2.56f + s * 0.15f, z), V3(0.02f, 0.05f, 1.02f), k.m[MR_ROOF]);
        }
        mb.box(V3(sx * 1.388f, 2.0f, -1.2f), V3(0.02f, 0.30f, 1.1f), k.m[MR_BLACK]);  // fuel filler
    }
    // Rear radiator face and grille.
    mb.box(V3(0, 2.15f, -10.07f), V3(1.70f, 1.05f, 0.05f), GRILLE);
    for (int i = 0; i < 6; i++) mb.box(V3(0, 1.72f + i * 0.17f, -10.10f), V3(1.64f, 0.05f, 0.03f), k.m[MR_ROOF]);
    mb.box(V3(0, 2.62f, -10.09f), V3(0.9f, 0.12f, 0.05f), k.m[MR_TAIL]);
    // Roof: exhaust, radiator fan, roof panels.
    mb.cyl(V3(0, 3.90f, 1.4f), 0.17f, 0.18f, k.m[MR_BLACK], 1, 14);
    mb.cyl(V3(0, 3.93f, -3.4f), 0.66f, 0.14f, GRILLE, 1, 22);
    for (int i = 0; i < 4; i++) mb.box(V3(0, 3.96f, -3.4f - 0.42f + i * 0.28f), V3(1.20f, 0.02f, 0.06f), k.m[MR_ROOF]);
    mb.box(V3(0, 3.97f, -6.6f), V3(1.5f, 0.06f, 1.9f), k.m[MR_ROOF]);
    mb.box(V3(0.0f, 4.04f, -3.4f), V3(0.3f, 0.1f, 0.3f), k.m[MR_BLACK]);
    // Handrails along the hood.
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.beam(V3(sx * 1.44f, 2.58f, -8.0f), V3(sx * 1.44f, 2.58f, 2.0f), 0.020f, k.m[MR_STEEL], 6);
        for (int i = 0; i < 5; i++) mb.beam(V3(sx * 1.44f, 2.58f, -8.0f + i * 2.5f), V3(sx * 1.42f, 3.3f, -8.0f + i * 2.5f), 0.014f, k.m[MR_STEEL], 6);
    }
    // Frame, fuel tank, air reservoirs, bogies.
    mb.box(V3(0, 1.02f, 0), V3(2.56f, 0.40f, 19.4f), k.m[MR_UNDER]);
    mb.box(V3(0, 0.60f, 0.0f), V3(2.0f, 0.74f, 3.8f), k.m[MR_BLACK]);
    mb.box(V3(0, 1.06f, 0.0f), V3(2.08f, 0.08f, 3.9f), k.m[MR_STEEL]);
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            mb.cyl(V3(sx * 1.02f, 0.74f, sz * 3.3f), 0.26f, 1.7f, k.m[MR_UNDER], 2, 12);
        }
    }
    add_bogie(k, 6.63f, v.wheel_radius_m, 3, v.rigid_wheelbase_m, true);
    add_bogie(k, -6.63f, v.wheel_radius_m, 3, v.rigid_wheelbase_m, true);
    add_buffers(k, 10.05f, true, true, BLUE);
    add_axle_meshes(vm, v);
    vm.labels.push_back(mk_label("GBRf", V3(1.392f, 3.10f, -2.6f), 1, 0.46f, 0.97f, 0.78f, 0.055f));
    vm.labels.push_back(mk_label("GBRf", V3(-1.392f, 3.10f, -2.6f), -1, 0.46f, 0.97f, 0.78f, 0.055f));
    vm.labels.push_back(mk_label(v.label, V3(1.442f, 2.50f, 8.3f), 1, 0.20f, 0.93f, 0.93f, 0.88f));
    vm.labels.push_back(mk_label(v.label, V3(-1.442f, 2.50f, 8.3f), -1, 0.20f, 0.93f, 0.93f, 0.88f));
    vm.body = mb.data;
    vm.cab_id = v.cab;
    return vm;
}

static VehicleModel build_hoa_hopper(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_COAL);
    const int RUST = k.m[MR_PAINT], DARK = k.m[MR_BAND], YEL = k.m[MR_ACCENT];
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof && y > 3.55f) return k.m[MR_COAL];
        if (y > 3.50f) return DARK;
        return RUST;
    };
    std::vector<Station> st = {
        {-6.05f, 1.28f, 1.72f, 3.42f, 0.14f, 0.03f}, {-5.20f, 1.36f, 1.55f, 3.72f, 0.18f, 0.05f},
        {-2.5f, 1.36f, 1.55f, 3.75f, 0.18f, 0.05f},  {0.0f, 1.36f, 1.55f, 3.75f, 0.18f, 0.05f},
        {2.5f, 1.36f, 1.55f, 3.75f, 0.18f, 0.05f},   {5.20f, 1.36f, 1.55f, 3.72f, 0.18f, 0.05f},
        {6.05f, 1.28f, 1.72f, 3.42f, 0.14f, 0.03f},
    };
    add_shell(mb, st, {3.50f}, colour);
    // Coal load heaped above the rim.
    mb.box(V3(0, 3.74f, 0), V3(2.40f, 0.22f, 10.3f), k.m[MR_COAL]);
    // Side ribs and data panels.
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int i = 0; i < 9; i++) {
            float z = -4.9f + i * 1.22f;
            mb.box(V3(sx * 1.372f, 2.70f, z), V3(0.03f, 2.10f, 0.09f), k.m[MR_BAND]);
        }
        mb.box(V3(sx * 1.372f, 3.30f, 4.6f), V3(0.02f, 0.42f, 0.70f), YEL);
        mb.box(V3(sx * 1.372f, 3.30f, -4.6f), V3(0.02f, 0.42f, 0.70f), YEL);
    }
    // Hopper discharge chutes under the body.
    for (int i = 0; i < 4; i++) {
        float z = -4.2f + i * 2.8f;
        mb.box(V3(0, 1.20f, z), V3(1.5f, 0.62f, 1.4f), k.m[MR_UNDER]);
        mb.box(V3(0, 0.92f, z), V3(0.9f, 0.22f, 0.9f), k.m[MR_BLACK]);
    }
    // Solebars, buffers and bogies.
    mb.box(V3(0, 1.05f, 0), V3(2.50f, 0.28f, 11.6f), k.m[MR_UNDER]);
    add_bogie(k, 3.9f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_bogie(k, -3.9f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_buffers(k, 6.05f, true, true, k.m[MR_UNDER], 1.00f);
    add_axle_meshes(vm, v);
    vm.labels.push_back(mk_label("HOA", V3(1.376f, 2.30f, 3.0f), 1, 0.30f, 0.82f, 0.74f, 0.20f));
    vm.labels.push_back(mk_label("HOA", V3(-1.376f, 2.30f, 3.0f), -1, 0.30f, 0.82f, 0.74f, 0.20f));
    vm.labels.push_back(mk_label(v.label.substr(4), V3(1.376f, 2.30f, -3.0f), 1, 0.22f, 0.90f, 0.86f, 0.72f));
    vm.labels.push_back(mk_label(v.label.substr(4), V3(-1.376f, 2.30f, -3.0f), -1, 0.22f, 0.90f, 0.86f, 0.72f));
    vm.body = mb.data;
    return vm;
}

// -------------------------------------------------------------- Class 158 --
static VehicleModel build_class158_car(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_NORTHERN);
    const int PURPLE = k.m[MR_PAINT], WHITE = k.m[MR_BAND], TEAL = k.m[MR_ACCENT], YELLOW = k.m[MR_YELLOW], ROOF = k.m[MR_ROOF];
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof) return ROOF;
        if (z > 11.45f && y < 3.30f) return YELLOW;
        if (z < -11.42f && y < 3.30f) return YELLOW;
        if (y < 2.20f) return PURPLE;
        if (y < 2.52f) return TEAL;
        return WHITE;
    };
    std::vector<Station> st = {
        {-11.60f, 1.24f, 1.02f, 3.10f, 0.18f, 0.06f}, {-11.42f, 1.36f, 1.02f, 3.46f, 0.24f, 0.12f},
        {-11.10f, 1.41f, 1.02f, 3.74f, 0.30f, 0.18f}, {-8.0f, 1.41f, 1.02f, 3.76f, 0.30f, 0.18f},
        {0.0f, 1.41f, 1.02f, 3.76f, 0.30f, 0.18f},    {8.0f, 1.41f, 1.02f, 3.76f, 0.30f, 0.18f},
        {10.60f, 1.41f, 1.02f, 3.74f, 0.30f, 0.18f},  {11.10f, 1.40f, 1.02f, 3.62f, 0.28f, 0.16f},
        {11.42f, 1.37f, 1.02f, 3.38f, 0.24f, 0.12f},  {11.60f, 1.28f, 1.04f, 3.00f, 0.18f, 0.06f},
    };
    add_shell(mb, st, {2.20f, 2.52f}, colour);
    // Large side windows between the two doors, and the doors themselves.
    float wz[] = {-6.7f, -4.0f, -1.3f, 1.4f, 4.2f, 6.7f};
    for (float z : wz) side_window(k, 1.41f, 3.08f, z, 0.0f, 0.72f, 1.08f);
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            float z = sz * 9.35f;
            mb.box(V3(sx * 1.405f, 2.34f, z), V3(0.02f, 1.94f, 0.84f), TEAL);
            mb.box(V3(sx * 1.418f, 3.06f, z), V3(0.012f, 0.66f, 0.56f), k.m[MR_GLASS]);
            mb.box(V3(sx * 1.41f, 2.34f, z - sz * 0.42f), V3(0.022f, 1.96f, 0.03f), k.m[MR_BLACK]);
        }
    }
    // Cab front: gangway, raked windscreens, lights.
    mb.box(V3(0, 2.10f, 11.62f), V3(0.64f, 1.86f, 0.12f), k.m[MR_BLACK]);
    mb.box(V3(0, 3.06f, 11.62f), V3(0.46f, 0.62f, 0.06f), k.m[MR_GLASS]);
    mb.box(V3(0, 1.10f, 11.64f), V3(2.62f, 0.36f, 0.10f), k.m[MR_UNDER]);
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 0.72f, 3.06f, 11.44f), V3(0.66f, 0.84f, 0.07f), k.m[MR_BLACK], rot_x(-16.0f));
        mb.box(V3(sx * 0.72f, 3.06f, 11.475f), V3(0.58f, 0.74f, 0.07f), k.m[MR_GLASS], rot_x(-16.0f));
        mb.box(V3(sx * 0.86f, 2.06f, 11.58f), V3(0.22f, 0.16f, 0.05f), k.m[MR_HEAD]);
        mb.box(V3(sx * 0.86f, 1.72f, 11.58f), V3(0.16f, 0.12f, 0.05f), k.m[MR_TAIL]);
    }
    // Rear end (other cab end): gangway and window.
    mb.box(V3(0, 2.10f, -11.62f), V3(0.64f, 1.86f, 0.12f), k.m[MR_BLACK]);
    mb.box(V3(0, 3.05f, -11.60f), V3(0.98f, 0.62f, 0.06f), k.m[MR_GLASS]);
    // Roof pods (air conditioning / exhaust) and underfloor engines.
    for (int sz = -1; sz <= 1; sz += 2) {
        mb.box(V3(0, 3.95f, sz * 5.6f), V3(1.46f, 0.20f, 3.4f), ROOF);
        mb.cyl(V3(sz * 0.42f, 4.06f, sz * 6.9f), 0.14f, 0.12f, k.m[MR_BLACK], 1, 12);
    }
    mb.box(V3(0, 0.94f, 0), V3(2.58f, 0.28f, 22.4f), k.m[MR_UNDER]);
    mb.box(V3(0, 0.62f, 0), V3(2.0f, 0.52f, 5.4f), k.m[MR_UNDER]);
    for (int sz = -1; sz <= 1; sz += 2) mb.cyl(V3(0, 0.66f, sz * 4.6f), 0.24f, 1.6f, k.m[MR_UNDER], 2, 12);
    add_bogie(k, 8.05f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_bogie(k, -8.05f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_buffers(k, 11.6f, false, true, k.m[MR_UNDER]);
    // Couplers at the inner ends.
    add_axle_meshes(vm, v);
    vm.labels.push_back(mk_label("Northern", V3(1.418f, 3.44f, -5.4f), 1, 0.20f, 0.28f, 0.11f, 0.42f));
    vm.labels.push_back(mk_label("Northern", V3(-1.418f, 3.44f, -5.4f), -1, 0.20f, 0.28f, 0.11f, 0.42f));
    vm.labels.push_back(mk_label(v.label, V3(1.418f, 2.36f, 5.6f), 1, 0.16f, 0.92f, 0.93f, 0.95f));
    vm.labels.push_back(mk_label(v.label, V3(-1.418f, 2.36f, 5.6f), -1, 0.16f, 0.92f, 0.93f, 0.95f));
    vm.body = mb.data;
    vm.cab_id = v.cab;
    return vm;
}

// -------------------------------------------------------------- Class 390 --
static VehicleModel build_class390_car(const VehicleDef& v, bool cab_car, bool pantograph) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_PENDOLINO);
    const int SILVER = k.m[MR_PAINT], BLACK = k.m[MR_ACCENT], RED = k.m[MR_BAND], ROOF = k.m[MR_ROOF];
    ColourFn colour = [=](float z, float y, bool on_roof) -> int {
        if (on_roof) {
            if (z > 10.5f && y < 3.5f) return SILVER;
            return ROOF;
        }
        if (z > 10.9f && y < 3.25f) return BLACK;  // windscreen surround on the nose
        if (y > 2.66f && y < 3.42f && z < 10.7f && z > -11.7f) return BLACK;  // window band
        if (y > 1.50f && y < 1.70f && z < 11.2f && z > -11.5f) return RED;    // lower red stripe
        if (y < 1.16f) return k.m[MR_UNDER];
        return SILVER;
    };
    float hl = 11.95f;
    std::vector<Station> st;
    if (cab_car) {
        st = {
            {-hl, 1.30f, 1.02f, 3.42f, 0.26f, 0.14f}, {-hl + 0.45f, 1.40f, 1.00f, 3.72f, 0.34f, 0.22f},
            {-10.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f}, {-4.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f},
            {4.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f},   {8.2f, 1.40f, 1.00f, 3.70f, 0.34f, 0.22f},
            {9.6f, 1.39f, 1.00f, 3.60f, 0.34f, 0.22f},   {10.6f, 1.36f, 1.00f, 3.36f, 0.32f, 0.20f},
            {11.25f, 1.28f, 1.02f, 3.00f, 0.28f, 0.16f}, {11.70f, 1.12f, 1.06f, 2.62f, 0.20f, 0.10f},
            {11.95f, 0.86f, 1.12f, 2.25f, 0.12f, 0.05f},
        };
    } else {
        st = {
            {-hl, 1.32f, 1.02f, 3.45f, 0.26f, 0.14f}, {-hl + 0.45f, 1.40f, 1.00f, 3.72f, 0.34f, 0.22f},
            {-8.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f}, {0.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f},
            {8.0f, 1.40f, 1.00f, 3.74f, 0.34f, 0.22f},   {hl - 0.45f, 1.40f, 1.00f, 3.72f, 0.34f, 0.22f},
            {hl, 1.32f, 1.02f, 3.45f, 0.26f, 0.14f},
        };
    }
    add_shell(mb, st, {1.16f, 1.50f, 1.70f, 2.66f, 3.42f}, colour, ROOF);
    // Side windows inside the dark band.
    float z0 = cab_car ? -10.6f : -10.8f, z1 = cab_car ? 8.6f : 10.8f;
    for (float z = z0; z <= z1 + 0.01f; z += 1.92f) {
        if (std::fabs(std::fabs(z) - 9.2f) < 0.75f) continue;  // leave room for the doors
        side_window(k, 1.40f, 3.04f, z, 0.0f, 0.58f, 1.36f);
    }
    // Doors (red) near both ends.
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            float z = sz * 9.2f;
            mb.box(V3(sx * 1.405f, 2.28f, z), V3(0.02f, 1.92f, 0.76f), RED);
            mb.box(V3(sx * 1.418f, 3.04f, z), V3(0.012f, 0.62f, 0.50f), k.m[MR_GLASS]);
            mb.box(V3(sx * 1.41f, 2.28f, z - sz * 0.38f), V3(0.022f, 1.96f, 0.03f), BLACK);
            mb.box(V3(sx * 1.41f, 1.36f, z), V3(0.022f, 0.06f, 0.70f), k.m[MR_STEEL]);
        }
    }
    if (cab_car) {
        // Streamlined cab: raked windscreen, side cab windows, headlights, coupler cover.
        mb.box(V3(0, 2.98f, 10.86f), V3(1.92f, 0.70f, 0.07f), k.m[MR_GLASS], rot_x(-40.0f));
        mb.box(V3(0, 2.98f, 10.82f), V3(2.04f, 0.78f, 0.07f), BLACK, rot_x(-40.0f));
        for (int sx = -1; sx <= 1; sx += 2) {
            mb.box(V3(sx * 1.29f, 2.98f, 9.60f), V3(0.02f, 0.62f, 0.92f), k.m[MR_GLASS]);
            mb.box(V3(sx * 1.30f, 2.98f, 9.60f), V3(0.02f, 0.70f, 1.00f), BLACK);
            mb.box(V3(sx * 0.52f, 1.86f, 11.80f), V3(0.34f, 0.14f, 0.07f), k.m[MR_HEAD], rot_x(28.0f));
            mb.box(V3(sx * 0.66f, 1.52f, 11.76f), V3(0.20f, 0.10f, 0.06f), k.m[MR_TAIL], rot_x(28.0f));
        }
        mb.box(V3(0, 1.50f, 11.94f), V3(1.10f, 0.36f, 0.10f), k.m[MR_UNDER]);
        mb.box(V3(0, 1.24f, 11.98f), V3(0.60f, 0.22f, 0.08f), k.m[MR_BLACK]);
    } else {
        for (int sz = -1; sz <= 1; sz += 2) {
            mb.box(V3(0, 1.20f, sz * (hl + 0.04f)), V3(2.60f, 0.36f, 0.10f), k.m[MR_UNDER]);
        }
    }
    // Roof equipment.
    for (int sz = -1; sz <= 1; sz += 2) mb.box(V3(0, 3.98f, sz * 3.6f), V3(1.55f, 0.18f, 3.2f), ROOF);
    if (pantograph) {
        mb.box(V3(0, 3.98f, -6.6f), V3(1.6f, 0.14f, 2.4f), ROOF);
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sz = -1; sz <= 1; sz += 2) mb.cyl(V3(sx * 0.62f, 4.12f, -6.6f + sz * 0.85f), 0.09f, 0.22f, k.m[MR_WHITE], 1, 10);
        }
        mb.beam(V3(0, 4.22f, -7.5f), V3(0, 5.30f, -6.2f), 0.035f, k.m[MR_STEEL], 8);
        mb.beam(V3(0, 4.22f, -5.7f), V3(0, 5.30f, -6.1f), 0.030f, k.m[MR_STEEL], 8);
        mb.beam(V3(0, 5.30f, -6.2f), V3(0, 5.62f, -4.9f), 0.028f, k.m[MR_STEEL], 8);
        mb.box(V3(0, 5.66f, -4.85f), V3(1.70f, 0.05f, 0.16f), k.m[MR_STEEL]);
        mb.box(V3(0, 5.68f, -4.85f), V3(1.50f, 0.03f, 0.06f), k.m[MR_BLACK]);
        for (int sx = -1; sx <= 1; sx += 2) mb.box(V3(sx * 0.82f, 5.55f, -4.85f), V3(0.05f, 0.22f, 0.10f), k.m[MR_STEEL]);
    }
    // Underframe, equipment and bogies.
    mb.box(V3(0, 0.92f, 0), V3(2.56f, 0.28f, 22.2f), k.m[MR_UNDER]);
    for (int sz = -1; sz <= 1; sz += 2) mb.box(V3(0, 0.62f, sz * 4.4f), V3(2.1f, 0.50f, 4.4f), k.m[MR_UNDER]);
    add_bogie(k, 8.7f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_bogie(k, -8.7f, v.wheel_radius_m, 2, v.rigid_wheelbase_m, false);
    add_axle_meshes(vm, v);
    if (!cab_car) {
        for (int sz = -1; sz <= 1; sz += 2) mb.box(V3(0, 2.30f, sz * (hl + 0.04f)), V3(1.20f, 2.10f, 0.14f), k.m[MR_BLACK]);
    }
    vm.labels.push_back(mk_label("Avanti West Coast", V3(1.422f, 2.28f, -4.2f), 1, 0.19f, 0.74f, 0.095f, 0.11f));
    vm.labels.push_back(mk_label("Avanti West Coast", V3(-1.422f, 2.28f, -4.2f), -1, 0.19f, 0.74f, 0.095f, 0.11f));
    if (cab_car) {
        vm.labels.push_back(mk_label(v.label, V3(1.412f, 2.32f, 7.6f), 1, 0.18f, 0.10f, 0.10f, 0.12f));
        vm.labels.push_back(mk_label(v.label, V3(-1.412f, 2.32f, 7.6f), -1, 0.18f, 0.10f, 0.10f, 0.12f));
        vm.cab_id = v.cab;
    }
    vm.body = mb.data;
    return vm;
}

// -------------------------------------------------------------- Class 08 ---
static VehicleModel build_class08(const VehicleDef& v) {
    VehicleModel vm;
    MeshBuilder mb;
    Kit k(mb, LIV_BR_GREEN);
    const int GREEN = k.m[MR_PAINT], YELLOW = k.m[MR_BAND], BLACK = k.m[MR_ACCENT], GRILLE = k.m[MR_GRILLE], ROOF = k.m[MR_ROOF];
    add_axle_meshes(vm, v);
    // Long bonnet (front) from z = 0.55 to 4.2.
    {
        ColourFn colour = [=](float z, float y, bool on_roof) -> int {
            if (on_roof) return z > 3.9f ? GREEN : k.m[MR_ROOF];
            if (z > 4.28f) return GREEN;
            return GREEN;
        };
        std::vector<Station> st = {
            {0.55f, 0.72f, 1.25f, 2.52f, 0.14f, 0.08f}, {3.6f, 0.72f, 1.25f, 2.52f, 0.14f, 0.08f},
            {4.20f, 0.70f, 1.25f, 2.48f, 0.12f, 0.06f}, {4.36f, 0.64f, 1.26f, 2.40f, 0.10f, 0.05f},
        };
        add_shell(mb, st, {}, colour);
        // Radiator grille and lamp on the bonnet front.
        mb.box(V3(0, 1.95f, 4.38f), V3(1.06f, 0.72f, 0.05f), GRILLE);
        for (int i = 0; i < 6; i++) mb.box(V3(0, 1.66f + i * 0.12f, 4.40f), V3(1.02f, 0.035f, 0.03f), k.m[MR_ROOF]);
        mb.cyl(V3(0, 2.28f, 4.39f), 0.085f, 0.05f, k.m[MR_HEAD], 2, 14);
        // Side louvres, handrails and the exhaust port.
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int i = 0; i < 3; i++) {
                mb.box(V3(sx * 0.725f, 2.16f, 1.5f + i * 0.9f), V3(0.02f, 0.46f, 0.62f), GRILLE);
                mb.box(V3(sx * 0.735f, 1.62f, 1.5f + i * 0.9f), V3(0.02f, 0.36f, 0.52f), k.m[MR_ROOF]);
            }
            mb.beam(V3(sx * 0.78f, 2.05f, 0.75f), V3(sx * 0.78f, 2.05f, 4.15f), 0.020f, k.m[MR_STEEL], 6);
            for (int i = 0; i < 4; i++) mb.beam(V3(sx * 0.78f, 2.05f, 0.85f + i * 1.08f), V3(sx * 0.71f, 2.50f, 0.85f + i * 1.08f), 0.014f, k.m[MR_STEEL], 6);
        }
        mb.cyl(V3(0, 2.62f, 1.25f), 0.11f, 0.20f, k.m[MR_BLACK], 1, 14);
    }
    // Short bonnet (rear) from z = -4.25 to -2.05.
    {
        ColourFn colour = [=](float z, float y, bool on_roof) -> int { return on_roof ? k.m[MR_ROOF] : GREEN; };
        std::vector<Station> st = {
            {-4.25f, 0.66f, 1.25f, 2.32f, 0.10f, 0.05f}, {-4.05f, 0.72f, 1.25f, 2.38f, 0.12f, 0.06f},
            {-2.05f, 0.72f, 1.25f, 2.38f, 0.12f, 0.06f},
        };
        add_shell(mb, st, {}, colour);
    }
    // Cab (z = -2.05 .. 0.55) with yellow warning panels on both cab ends.
    {
        ColourFn colour = [=](float z, float y, bool on_roof) -> int {
            if (on_roof) return ROOF;
            if ((z > 0.50f || z < -2.00f) && y < 3.10f) return YELLOW;
            return GREEN;
        };
        std::vector<Station> st = {
            {-2.05f, 1.22f, 1.25f, 3.42f, 0.22f, 0.10f}, {-1.88f, 1.24f, 1.25f, 3.46f, 0.24f, 0.12f},
            {-0.6f, 1.24f, 1.25f, 3.46f, 0.24f, 0.12f},  {0.35f, 1.24f, 1.25f, 3.46f, 0.24f, 0.12f},
            {0.55f, 1.22f, 1.25f, 3.42f, 0.22f, 0.10f},
        };
        add_shell(mb, st, {}, colour);
        // Cab windows: front above the bonnet, rear, and sliding side shutters.
        mb.box(V3(0, 3.00f, 0.565f), V3(1.02f, 0.58f, 0.05f), k.m[MR_BLACK]);
        mb.box(V3(0, 3.00f, 0.585f), V3(0.92f, 0.48f, 0.05f), k.m[MR_GLASS]);
        mb.box(V3(0, 3.00f, -2.065f), V3(0.92f, 0.54f, 0.05f), k.m[MR_BLACK]);
        mb.box(V3(0, 3.00f, -2.085f), V3(0.82f, 0.44f, 0.05f), k.m[MR_GLASS]);
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int i = 0; i < 2; i++) {
                float z = -1.42f + i * 1.05f;
                mb.box(V3(sx * 1.245f, 2.96f, z), V3(0.02f, 0.68f, 0.90f), k.m[MR_BLACK]);
                mb.box(V3(sx * 1.255f, 2.96f, z), V3(0.02f, 0.58f, 0.80f), k.m[MR_GLASS]);
            }
            // Cab handrails and steps.
            mb.beam(V3(sx * 1.26f, 1.30f, -2.0f), V3(sx * 1.26f, 1.30f, 0.5f), 0.02f, k.m[MR_STEEL], 6);
            mb.beam(V3(sx * 1.27f, 1.95f, -1.98f), V3(sx * 1.27f, 1.95f, -1.55f), 0.018f, k.m[MR_STEEL], 6);
            mb.beam(V3(sx * 1.27f, 1.95f, 0.05f), V3(sx * 1.27f, 1.95f, 0.50f), 0.018f, k.m[MR_STEEL], 6);
        }
    }
    // Frame, running plate, buffer beams and buffers.
    for (int sx = -1; sx <= 1; sx += 2) {
        mb.box(V3(sx * 0.86f, 0.64f, 0), V3(0.10f, 0.56f, 8.5f), BLACK);
        // leaf springs beside each axle
        for (float z : v.axle_offsets_m) mb.box(V3(sx * 0.93f, 0.95f, z), V3(0.08f, 0.10f, 0.90f), k.m[MR_STEEL]);
    }
    mb.box(V3(0, 1.20f, 0), V3(2.58f, 0.10f, 8.80f), k.m[MR_UNDER]);
    for (int sz = -1; sz <= 1; sz += 2) {
        float z = sz * 4.42f;
        mb.box(V3(0, 1.02f, z), V3(2.58f, 0.44f, 0.14f), k.m[MR_RED]);
        for (int sx = -1; sx <= 1; sx += 2) {
            mb.cyl(V3(sx * 0.86f, 1.05f, z + sz * 0.14f), 0.14f, 0.16f, k.m[MR_BUFFER], 2, 14);
            mb.cyl(V3(sx * 0.86f, 1.05f, z + sz * 0.27f), 0.07f, 0.14f, k.m[MR_STEEL], 2, 10);
            mb.cyl(V3(sx * 0.86f, 1.05f, z + sz * 0.34f), 0.20f, 0.045f, k.m[MR_BUFFER], 2, 18);
        }
        mb.box(V3(0, 0.98f, z + sz * 0.18f), V3(0.16f, 0.22f, 0.24f), k.m[MR_BLACK]);
        mb.box(V3(0, 0.90f, z + sz * 0.34f), V3(0.10f, 0.14f, 0.10f), k.m[MR_STEEL]);
    }
    vm.labels.push_back(mk_label(v.label, V3(1.255f, 2.42f, -0.85f), 1, 0.20f, 0.90f, 0.77f, 0.14f));
    vm.labels.push_back(mk_label(v.label, V3(-1.255f, 2.42f, -0.85f), -1, 0.20f, 0.90f, 0.77f, 0.14f));
    vm.labels.push_back(mk_label("BR", V3(1.255f, 2.02f, -0.85f), 1, 0.26f, 0.90f, 0.77f, 0.14f));
    vm.labels.push_back(mk_label("BR", V3(-1.255f, 2.02f, -0.85f), -1, 0.26f, 0.90f, 0.77f, 0.14f));
    vm.body = mb.data;
    vm.cab_id = v.cab;
    return vm;
}

// ------------------------------------------------------------ transforms ---
static void transform_mesh(MeshData& md, const Basis& B, V3 t) {
    for (auto& s : md.surfaces) {
        for (size_t k = 0; k + 5 < s.v.size(); k += 6) {
            V3 p = B.apply(V3(s.v[k], s.v[k + 1], s.v[k + 2])) + t;
            V3 n = B.apply(V3(s.v[k + 3], s.v[k + 4], s.v[k + 5]));
            s.v[k] = p.x; s.v[k + 1] = p.y; s.v[k + 2] = p.z;
            s.v[k + 3] = n.x; s.v[k + 4] = n.y; s.v[k + 5] = n.z;
        }
    }
}

// Turn a vehicle end-for-end (last car of a multiple unit has its cab at the
// back of the train).
static void flip_vehicle(VehicleModel& vm) {
    Basis B = rot_y(180.0f);
    transform_mesh(vm.body, B, V3());
    for (auto& a : vm.axles) {
        a.z = -a.z;
        transform_mesh(a.mesh, B, V3());
    }
    for (auto& l : vm.labels) {
        l.pos = B.apply(l.pos);
        l.basis = B.mul(l.basis);
    }
}

TrainModelData build_train(int index) {
    const TrainDef& d = train_def(index);
    TrainModelData out;
    out.consist_length = d.consist_length_m();
    int n = (int)d.vehicles.size();
    for (int i = 0; i < n; i++) {
        const VehicleDef& v = d.vehicles[i];
        VehicleModel vm;
        switch (index) {
            case 0:
                vm = (i == 0) ? build_class66(v) : build_hoa_hopper(v);
                break;
            case 1:
                vm = (v.kind == VK_POWER_CAR) ? build_hst_power_car(v) : build_hst_coach(v);
                break;
            case 2:
                vm = build_class158_car(v);
                break;
            case 3:
                vm = build_class390_car(v, v.cab == "class390", i == 3);
                break;
            case 4:
            default:
                vm = build_class08(v);
                break;
        }
        // The trailing vehicle of a unit faces the other way, so the cab is at
        // the outer end of the train. (The Class 08 and hoppers are symmetric.)
        if ((index == 1 && i == n - 1) || (index == 2 && i == n - 1) || (index == 3 && i == n - 1)) {
            flip_vehicle(vm);
        }
        out.vehicles.push_back(vm);
    }
    return out;
}

}  // namespace tcore
