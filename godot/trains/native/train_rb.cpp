// Shared part library for the ported Rust Open World train builders.
// Our own C++ port of the Rust game's train.rs helpers, train_parts.rs parts
// and train_mesh.rs VehicleColors palette (main-rc 110c67de).
#include "train_rb.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "livery_images.h"

namespace tcore {

// ------------------------------------------------------------- primitives --
void Rb::cub(int m, V3 size, V3 pos, const Basis& B) {
    MeshBuilder& D = out ? *out : mb;
    D.box(pos - out_off, size, m, B);
}

void Rb::cyl(int m, float radius, float height, V3 pos, const Basis& B) {
    MeshBuilder& D = out ? *out : mb;
    if (!B.is_identity()) {
        MeshBuilder tmp;
        tmp.cyl(V3(), radius, height, tmp.mat("c", 0.5f, 0.5f, 0.5f, 0, 0.5f), 1, 16);
        D.add_override(tmp, m, B, pos - out_off);
    } else {
        D.cyl(pos - out_off, radius, height, m, 1, 16);
    }
}

void Rb::ring(int m, float inner, float outer, V3 pos, const Basis& B) {
    MeshBuilder& D = out ? *out : mb;
    float R = (inner + outer) * 0.5f, r = std::max(0.0f, (outer - inner) * 0.5f);
    // Bevy's torus lies in the XZ plane (axis +Y); MeshBuilder::torus builds
    // in the local XY plane, so turn it a quarter about X first.
    D.torus(pos - out_off, R, r, 360.0f, m, B.mul(rot_x(90.0f)), 28, 8);
}

void Rb::sphere(int m, float radius, V3 pos) {
    MeshBuilder& D = out ? *out : mb;
    D.sphere(pos - out_off, radius, m, 16);
}

void Rb::beam(int m, float radius, V3 a, V3 b) {
    MeshBuilder& D = out ? *out : mb;
    D.beam(a - out_off, b - out_off, radius, m, 12);
}

void Rb::beam_chain(int m, float radius, const std::vector<V3>& pts) {
    for (size_t i = 0; i + 1 < pts.size(); i++) beam(m, radius, pts[i], pts[i + 1]);
}

void Rb::tri_uv(int m, V3 p0, V3 p1, V3 p2, V3 n0, V3 n1, V3 n2, float u0, float v0, float u1, float v1, float u2,
                float v2) {
    MeshBuilder& D = out ? *out : mb;
    D.tri_uv(m, p0 - out_off, p1 - out_off, p2 - out_off, n0, n1, n2, u0, v0, u1, v1, u2, v2);
}

void Rb::quad_uv(int m, V3 p0, V3 p1, V3 p2, V3 p3, V3 n0, V3 n1, V3 n2, V3 n3, float u0, float v0, float u1,
                 float v1, float u2, float v2, float u3, float v3) {
    MeshBuilder& D = out ? *out : mb;
    D.quad_uv(m, p0 - out_off, p1 - out_off, p2 - out_off, p3 - out_off, n0, n1, n2, n3, u0, v0, u1, v1, u2, v2,
              u3, v3);
}

void Rb::mesh_from(const std::vector<V3>& pos, const std::vector<uint32_t>& idx, int m) {
    MeshBuilder& D = out ? *out : mb;
    std::vector<V3> acc(pos.size(), V3(0, 0, 0));
    for (size_t k = 0; k + 2 < idx.size(); k += 3) {
        uint32_t a = idx[k], b = idx[k + 1], c = idx[k + 2];
        if (a >= pos.size() || b >= pos.size() || c >= pos.size()) continue;
        V3 n = cross(pos[b] - pos[a], pos[c] - pos[a]);
        acc[a] = acc[a] + n;
        acc[b] = acc[b] + n;
        acc[c] = acc[c] + n;
    }
    for (auto& n : acc) {
        float l = length(n);
        n = l > 1e-9f ? n * (1.0f / l) : V3(0, 1, 0);
    }
    for (size_t k = 0; k + 2 < idx.size(); k += 3) {
        uint32_t a = idx[k], b = idx[k + 1], c = idx[k + 2];
        if (a >= pos.size() || b >= pos.size() || c >= pos.size()) continue;
        D.tri_n(m, pos[a] - out_off, pos[b] - out_off, pos[c] - out_off, acc[a], acc[b], acc[c]);
    }
}

void Rb::body_loft(int m, const std::vector<St>& stations) {
    if (stations.size() < 2) return;
    std::vector<V3> pts;
    const int n = 14;
    for (const St& s : stations) {
        std::vector<V3> ringp;
        body_section(s.w, s.y0, s.y1, s.shoulder, s.arch, ringp);
        for (const V3& p : ringp) pts.push_back(V3(p.x, p.y, s.z));
    }
    std::vector<uint32_t> idx;
    for (size_t row = 0; row + 1 < stations.size(); row++) {
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            uint32_t a = (uint32_t)(row * n + i), b = (uint32_t)(row * n + j);
            uint32_t c = (uint32_t)((row + 1) * n + i), d = (uint32_t)((row + 1) * n + j);
            idx.push_back(a);
            idx.push_back(c);
            idx.push_back(b);
            idx.push_back(b);
            idx.push_back(c);
            idx.push_back(d);
        }
    }
    // End caps: front faces +Z, rear faces -Z.
    size_t last = stations.size() - 1;
    uint32_t front_base = (uint32_t)(last * n);
    const St& fs = stations.back();
    uint32_t f_centre = (uint32_t)pts.size();
    pts.push_back(V3(0.0f, (fs.y0 + fs.y1) * 0.5f, fs.z));
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        idx.push_back(f_centre);
        idx.push_back(front_base + j);
        idx.push_back(front_base + i);
    }
    const St& rs = stations.front();
    uint32_t r_centre = (uint32_t)pts.size();
    pts.push_back(V3(0.0f, (rs.y0 + rs.y1) * 0.5f, rs.z));
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        idx.push_back(r_centre);
        idx.push_back((uint32_t)i);
        idx.push_back((uint32_t)j);
    }
    mesh_from(pts, idx, m);
}

void Rb::roof_cap(int m, const std::vector<St>& stations) {
    std::vector<St> raised;
    raised.reserve(stations.size());
    for (const St& s : stations) {
        St r;
        r.z = s.z;
        r.w = s.w + 0.008f;
        r.y0 = s.y1 - s.shoulder * 0.35f;
        r.y1 = s.y1 + 0.012f;
        r.shoulder = s.shoulder;
        r.arch = s.arch + 0.012f;
        raised.push_back(r);
    }
    body_loft(m, raised);
}

void Rb::decal_quad(int m, float width, float height, V3 pos, V3 facing) {
    float hw = width * 0.5f, hh = height * 0.5f;
    V3 p[4], nrm;
    if (facing.x > 0.5f) {
        nrm = V3(1, 0, 0);
        p[0] = V3(0, hh, -hw);
        p[1] = V3(0, hh, hw);
        p[2] = V3(0, -hh, hw);
        p[3] = V3(0, -hh, -hw);
    } else if (facing.x < -0.5f) {
        nrm = V3(-1, 0, 0);
        p[0] = V3(0, hh, hw);
        p[1] = V3(0, hh, -hw);
        p[2] = V3(0, -hh, -hw);
        p[3] = V3(0, -hh, hw);
    } else if (facing.z >= 0.0f) {
        nrm = V3(0, 0, 1);
        p[0] = V3(hw, hh, 0);
        p[1] = V3(-hw, hh, 0);
        p[2] = V3(-hw, -hh, 0);
        p[3] = V3(hw, -hh, 0);
    } else {
        nrm = V3(0, 0, -1);
        p[0] = V3(-hw, hh, 0);
        p[1] = V3(hw, hh, 0);
        p[2] = V3(hw, -hh, 0);
        p[3] = V3(-hw, -hh, 0);
    }
    for (int k = 0; k < 4; k++) p[k] = p[k] + pos;
    // U is flipped against the Rust quad so lettering and numbers read left to
    // right when seen from outside (a real train never shows reversed text).
    quad_uv(m, p[0], p[1], p[2], p[3], nrm, nrm, nrm, nrm, 1, 0, 0, 0, 0, 1, 1, 1);
}

// ------------------------------------------------------------------ colors --
static Img grime_image() {
    const int n = 96;
    Img im;
    im.w = n;
    im.h = n;
    im.rgba.resize((size_t)n * n * 4);
    uint32_t seed = 0x8B3A71C9u;
    auto rnd = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return (float)(seed & 0xffff) / 65535.0f;
    };
    std::vector<float> field((size_t)n * n);
    for (auto& f : field) f = rnd();
    auto at = [&](int x, int y) { return field[(size_t)((y + n * 4) % n) * n + (size_t)((x + n * 4) % n)]; };
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            float soft = (at(x, y) + at(x + n / 3, y + n / 5) + at(x + n / 2, y + n / 2)) / 3.0f;
            float streak = at(x / 3, y / 9);
            float rust = std::clamp((soft - 0.55f) * 2.6f, 0.0f, 1.0f) * (0.55f + 0.45f * streak);
            float base = 0.50f + 0.34f * soft;
            float r = base + rust * 0.22f;
            float g = base * 0.98f + rust * 0.07f;
            float b = base * 0.95f - rust * 0.03f;
            size_t i = ((size_t)y * n + x) * 4;
            im.rgba[i] = (unsigned char)(std::clamp(r, 0.0f, 1.0f) * 255.0f);
            im.rgba[i + 1] = (unsigned char)(std::clamp(g, 0.0f, 1.0f) * 255.0f);
            im.rgba[i + 2] = (unsigned char)(std::clamp(b, 0.0f, 1.0f) * 255.0f);
            im.rgba[i + 3] = 255;
        }
    }
    return im;
}

static int decal_mat(Rb& R, const char* name, const Img& img) {
    // Rust decal_material: white base * texture, 0.10 emission * texture,
    // metallic 0.05, roughness 0.42, alpha blend, cull none.
    return R.mb.mat_tex(name, 0.05f, 0.42f, 1.0f, 1.0f, 1.0f, 0.10f, true, img);
}

VC make_colors(Rb& R, int livery, const std::string& label, int kind) {
    float pr = 0.5f, pg = 0.5f, pb = 0.5f;
    float sr = 0.7f, sg = 0.7f, sb = 0.7f;
    float ar = 0.9f, ag = 0.7f, ab = 0.1f;
    float br2 = 0.9f, bg2 = 0.9f, bb2 = 0.88f;
    switch (livery) {
        case LIV_GBRF:
            pr = 0.92f; pg = 0.34f; pb = 0.035f; sr = 0.035f; sg = 0.115f; sb = 0.30f;
            ar = 0.97f; ag = 0.78f; ab = 0.055f; br2 = 0.90f; bg2 = 0.90f; bb2 = 0.87f; break;
        case LIV_INTERCITY:
            pr = 0.21f; pg = 0.225f; pb = 0.24f; sr = 0.79f; sg = 0.10f; sb = 0.125f;
            ar = 0.94f; ag = 0.67f; ab = 0.086f; br2 = 0.78f; bg2 = 0.78f; bb2 = 0.75f; break;
        case LIV_NORTHERN:
            pr = 0.28f; pg = 0.11f; pb = 0.42f; sr = 0.92f; sg = 0.93f; sb = 0.95f;
            ar = 0.10f; ag = 0.62f; ab = 0.62f; br2 = 0.96f; bg2 = 0.96f; bb2 = 0.96f; break;
        case LIV_PENDOLINO:
            pr = 0.82f; pg = 0.835f; pb = 0.85f; sr = 0.74f; sg = 0.095f; sb = 0.11f;
            ar = 0.035f; ag = 0.04f; ab = 0.05f; br2 = 0.93f; bg2 = 0.35f; bb2 = 0.07f; break;
        case LIV_BR_GREEN:
            pr = 0.06f; pg = 0.22f; pb = 0.12f; sr = 0.88f; sg = 0.66f; sb = 0.08f;
            ar = 0.05f; ag = 0.06f; ab = 0.05f; br2 = 0.90f; bg2 = 0.77f; bb2 = 0.14f; break;
        case LIV_COAL:
        default:
            pr = 0.38f; pg = 0.17f; pb = 0.10f; sr = 0.20f; sg = 0.20f; sb = 0.21f;
            ar = 0.80f; ag = 0.72f; ab = 0.15f; br2 = 0.82f; bg2 = 0.74f; bb2 = 0.20f; break;
    }
    VC c;
    c.body = R.mb.mat("paint", pr, pg, pb, 0.22f, 0.30f);
    c.stripe = R.mb.mat("stripe", sr, sg, sb, 0.18f, 0.34f);
    c.accent = R.mb.mat("accent", ar, ag, ab, 0.10f, 0.40f);
    c.band = R.mb.mat("band", br2, bg2, bb2, 0.20f, 0.32f);
    c.roof = R.mb.mat("roof", 0.135f, 0.145f, 0.155f, 0.32f, 0.58f);
    c.dark = R.mb.mat("dark", 0.035f, 0.038f, 0.042f, 0.25f, 0.68f);
    c.underframe = R.mb.mat("underframe", 0.34f, 0.31f, 0.28f, 0.18f, 0.86f);
    {
        MatDef& uf = R.mb.data.mats[c.underframe];
        Img g = grime_image();
        uf.rgba = g.rgba;
        uf.tex_w = g.w;
        uf.tex_h = g.h;
        uf.triplanar = true;
    }
    c.steel = R.mb.mat("steel", 0.46f, 0.48f, 0.50f, 0.55f, 0.32f);
    c.wheel = R.mb.mat("wheel", 0.095f, 0.098f, 0.105f, 0.62f, 0.40f);
    c.rubber = R.mb.mat("rubber", 0.024f, 0.025f, 0.028f, 0.0f, 0.94f);
    c.glass = R.mb.mat("glass", 0.030f, 0.048f, 0.072f, 0.04f, 0.05f);
    c.coal = R.mb.mat("coal", 0.035f, 0.035f, 0.04f, 0.05f, 0.95f);
    c.lamp = R.mb.mat("lamp", 1.0f, 0.95f, 0.8f, 0.0f, 0.5f, 14.0f);
    c.tail = R.mb.mat("tail", 0.9f, 0.08f, 0.05f, 0.0f, 0.5f, 8.0f);
    c.white = R.mb.mat("white", 0.90f, 0.90f, 0.87f, 0.05f, 0.38f);
    c.cream = R.mb.mat("cream", 0.84f, 0.80f, 0.70f, 0.05f, 0.36f);
    c.lamp_off = R.mb.mat("lamp_off", 0.72f, 0.74f, 0.76f, 0.25f, 0.12f);

    if (livery == LIV_GBRF) {
        c.side_lettering = decal_mat(R, "d_gbrf_letter", lettering_image("GB RAILFREIGHT", 238, 238, 232, 0.16f));
        c.side_number = decal_mat(R, "d_gbrf_number", number_image(label.c_str(), 250, 204, 42));
        c.side_subtitle = decal_mat(R, "d_gbrf_sub", small_text_image("CLASS 66  J T 4 2 C W R", 238, 238, 232));
        c.front_number =
            decal_mat(R, "d_gbrf_front", number_plate_image(label.c_str(), 236, 236, 228, 20, 20, 22));
    } else if (livery == LIV_NORTHERN) {
        c.side_lettering = decal_mat(R, "d_north_letter", lettering_image("NORTHERN", 244, 244, 248, 0.0f));
        c.side_number = decal_mat(R, "d_north_number", number_image(label.c_str(), 244, 244, 248));
        c.side_subtitle = decal_mat(R, "d_north_sub", small_text_image("CLASS 158 SPRINTER", 150, 220, 218));
        c.front_number =
            decal_mat(R, "d_north_front", number_plate_image(label.c_str(), 236, 236, 228, 22, 22, 24));
    } else if (livery == LIV_PENDOLINO) {
        c.side_lettering = decal_mat(R, "d_pend_letter", lettering_image("AVANTI WEST COAST", 22, 24, 28, 0.0f));
        c.side_number = decal_mat(R, "d_pend_number", number_image("390 141", 22, 24, 28));
        c.side_subtitle = decal_mat(R, "d_pend_sub", small_text_image("PENDOLINO", 150, 152, 156));
        c.front_number = decal_mat(R, "d_pend_front", number_plate_image("390141", 28, 30, 34, 238, 238, 234));
    } else if (livery == LIV_BR_GREEN) {
        c.side_lettering = decal_mat(R, "d_br_letter", lettering_image("BRITISH RAILWAYS", 236, 222, 166, 0.0f));
        c.side_number = decal_mat(R, "d_br_number", number_image(label.c_str(), 244, 204, 46));
        c.side_subtitle =
            decal_mat(R, "d_br_sub", small_text_image("CLASS 08  0-6-0 DIESEL SHUNTER", 236, 222, 166));
        c.front_number = decal_mat(R, "d_br_front", number_plate_image(label.c_str(), 244, 204, 46, 18, 18, 20));
    } else if (livery == LIV_COAL) {
        c.side_lettering = decal_mat(R, "d_coal_letter", lettering_image("HOA", 232, 230, 220, 0.0f));
        c.side_number = decal_mat(R, "d_coal_number", number_image(label.c_str(), 232, 230, 220));
        c.data_panel = decal_mat(R, "d_coal_panel", data_panel_image("HOA", label.c_str()));
        c.data_strip = decal_mat(R, "d_coal_strip",
                                 strip_text_image("TARE 24.9t   GROSS 101.0t   HB 30t/m", 28, 28, 28, 226, 226, 218));
    }
    if (livery == LIV_INTERCITY) {
        c.hst_lettering = decal_mat(R, "d_hst_letter_l", hst_lettering_image(false));
        c.hst_lettering_right = decal_mat(R, "d_hst_letter_r", hst_lettering_image(true));
        c.hst_guard = decal_mat(R, "d_hst_guard", hst_text_image("Guard", 226, 226, 220));
        if (kind == VK_POWER_CAR) {
            Img body = hst_livery_image();
            // Rust textured_paint: white base + texture, metallic 0.12,
            // roughness 0.28, clearcoat, opaque, cull none.
            c.hst_body = R.mb.mat_tex("hst_body", 0.12f, 0.28f, 0, 0, 0, 0.0f, false, body);
            c.hst_number = decal_mat(R, "d_hst_number", hst_number_image(label.c_str()));
        } else if (kind == VK_COACH) {
            Img body = mk3_livery_image();
            c.mk3_body = R.mb.mat_tex("mk3_body", 0.12f, 0.28f, 0, 0, 0, 0.0f, false, body);
        }
    }
    return c;
}

// -------------------------------------------------------------- shared parts --
static void wheel_one(Rb& R, const VC& c, float side, float x, float radius, float z) {
    Basis rot = side_rot();
    R.cyl(c.wheel, radius, 0.13f, V3(side * x, radius, z), rot);
    R.cyl(c.steel, radius + 0.045f, 0.035f, V3(side * (x - 0.075f), radius, z), rot);
    R.cyl(c.dark, radius * 0.78f, 0.10f, V3(side * (x + 0.025f), radius, z), rot);
    R.cyl(c.steel, radius * 0.34f, 0.18f, V3(side * (x + 0.10f), radius, z), rot);
    R.cyl(c.steel, radius * 0.14f, 0.05f, V3(side * (x + 0.19f), radius, z), rot);
    // Wheel web ribs and a painted rotation mark sit on the rotating axle
    // mesh, so the player can see the wheels turn (a plain disc looks still
    // even while its pivot turns). The mark breaks the rotational symmetry.
    float face_x = side * (x + 0.085f);
    for (float a : {0.0f, 60.0f, 120.0f}) {
        R.cub(c.steel, V3(0.035f, 2.0f * (radius - 0.04f), 0.075f), V3(face_x, radius, z), rot_x(a));
    }
    // Painted rim marks in the outer annulus, clear of the brake disc and
    // bogie frame. Three marks 120 degrees apart keep one in the visible
    // lower arc of the wheel at every point of the turn.
    float mr = radius * 0.86f;
    for (float ma : {30.0f, 150.0f, 270.0f}) {
        float m_rad = ma * 3.14159265358979f / 180.0f;
        R.cub(c.white, V3(0.05f, 0.13f, 0.13f),
              V3(side * (x + 0.105f), radius + std::cos(m_rad) * mr, z + std::sin(m_rad) * mr), rot_x(ma));
    }
}

void bogie(Rb& R, const VC& c, float z0, std::initializer_list<float> axles_in, float wheel_r, bool motor,
           bool disc_brakes, float dir) {
    (void)dir;
    std::vector<float> axles(axles_in);
    float outer = 0.0f;
    for (float a : axles) outer = std::max(outer, std::fabs(a));
    float frame_len = outer * 2.0f + 1.0f;
    // Main bolster and transverse members.
    R.cub(c.underframe, V3(2.05f, 0.28f, 0.46f), V3(0.0f, wheel_r + 0.24f, z0));
    R.cub(c.dark, V3(1.35f, 0.18f, 0.78f), V3(0.0f, wheel_r + 0.42f, z0));
    R.cyl(c.steel, 0.24f, 0.22f, V3(0.0f, wheel_r + 0.56f, z0));
    for (float side : {-1.0f, 1.0f}) {
        R.cub(c.underframe, V3(0.20f, 0.30f, frame_len), V3(side * 0.94f, wheel_r + 0.18f, z0));
        R.cub(c.underframe, V3(0.27f, 0.16f, frame_len * 0.58f), V3(side * 0.94f, wheel_r + 0.35f, z0));
        for (size_t k = 0; k < axles.size(); k++) {
            float axle = axles[k];
            float z = z0 + axle;
            float sgn = axle >= 0.0f ? 1.0f : -1.0f;  // Rust f32::signum(0.0) = 1.0
            // Axle and wheels turn with the wheelset.
            R.axle_begin(z, wheel_r);
            R.cyl(c.steel, outer > 1.3f ? 0.095f : 0.08f, 1.82f, V3(0.0f, wheel_r, z), side_rot());
            wheel_one(R, c, side, 0.77f, wheel_r, z);
            if (disc_brakes) {
                R.cyl(c.steel, std::max(wheel_r * 0.72f, 0.30f), 0.045f, V3(side * 0.90f, wheel_r, z), side_rot());
                R.cub(c.dark, V3(0.13f, 0.34f, 0.16f), V3(side * 0.92f, wheel_r + 0.32f, z));
                R.cub(c.dark, V3(0.09f, 0.26f, 0.16f), V3(side * 0.88f, wheel_r, z));
            } else {
                R.cub(c.dark, V3(0.10f, 0.44f, 0.18f), V3(side * 0.90f, wheel_r, z + sgn * 0.40f));
                R.beam(c.steel, 0.026f, V3(side * 0.95f, wheel_r + 0.30f, z + sgn * 0.22f),
                       V3(side * 0.91f, wheel_r + 0.04f, z + sgn * 0.40f));
            }
            if (motor) {
                float mx = (k % 2 == 0) ? 0.34f : -0.34f;
                R.cyl(c.dark, 0.25f, 0.86f, V3(mx, wheel_r - 0.02f, z), side_rot());
                R.cyl(c.steel, 0.17f, 0.32f, V3(side * 0.51f, wheel_r - 0.05f, z), side_rot());
            }
            R.axle_end();
            // Axle box, cover, springs and dampers stay with the bogie frame.
            R.cub(c.underframe, V3(0.25f, 0.34f, 0.38f), V3(side * 1.03f, wheel_r, z));
            R.cyl(c.dark, 0.15f, 0.09f, V3(side * 1.16f, wheel_r, z), side_rot());
            R.cyl(c.steel, 0.075f, 0.035f, V3(side * 1.215f, wheel_r, z), side_rot());
            for (float s : {-1.0f, 1.0f}) {
                float sy = wheel_r + 0.37f;
                float sz = z + s * 0.185f;
                R.cyl(c.steel, 0.055f, 0.28f, V3(side * 1.03f, sy, sz));
                for (int ri = 0; ri < 4; ri++) {
                    float y = sy - 0.105f + (float)ri * 0.07f;
                    R.ring(c.dark, 0.048f, 0.092f, V3(side * 1.03f, y, sz));
                }
            }
            R.beam(c.steel, 0.038f, V3(side * 0.94f, wheel_r + 0.05f, z + 0.42f),
                   V3(side * 0.89f, wheel_r + 0.50f, z + 0.34f));
            R.beam(c.dark, 0.055f, V3(side * 0.935f, wheel_r + 0.22f, z + 0.39f),
                   V3(side * 0.91f, wheel_r + 0.38f, z + 0.365f));
            // Sand pipe down to the rail in front of the wheel.
            R.beam(c.dark, 0.022f, V3(side * 0.99f, wheel_r + 0.30f, z - 0.34f),
                   V3(side * 0.80f, wheel_r - 0.12f, z - 0.30f));
        }
    }
    // Brake cylinder and rigging under the bolster.
    R.cyl(c.underframe, 0.14f, 0.62f, V3(0.0f, wheel_r + 0.06f, z0), side_rot());
    R.beam(c.steel, 0.025f, V3(-0.93f, wheel_r + 0.10f, z0), V3(0.93f, wheel_r + 0.45f, z0));
}

void buffer_beam(Rb& R, const VC& c, float l, float sign, bool buffers, bool coupler, bool hoses, bool plough) {
    float z0 = sign * (l * 0.5f - 0.03f);
    R.cub(c.underframe, V3(2.58f, 0.36f, 0.18f), V3(0.0f, 1.22f, z0));
    R.cub(c.dark, V3(2.62f, 0.055f, 0.22f), V3(0.0f, 1.41f, z0));
    for (float side : {-1.0f, 1.0f}) {
        R.cub(c.dark, V3(0.12f, 0.22f, 0.24f), V3(side * 1.24f, 1.22f, z0));
        R.ring(c.steel, 0.035f, 0.075f, V3(side * 1.23f, 1.42f, z0 + sign * 0.02f), rot_z(90.0f));
    }
    if (buffers) {
        for (float x : {-0.86f, 0.86f}) {
            float y = 1.21f;
            R.cyl(c.dark, 0.20f, 0.18f, V3(x, y, z0 + sign * 0.14f), front_rot());
            R.cyl(c.underframe, 0.17f, 0.34f, V3(x, y, z0 + sign * 0.31f), front_rot());
            R.ring(c.steel, 0.165f, 0.215f, V3(x, y, z0 + sign * 0.44f), rot_x(90.0f));
            R.cyl(c.steel, 0.145f, 0.24f, V3(x, y, z0 + sign * 0.54f), front_rot());
            R.cyl(c.steel, 0.235f, 0.065f, V3(x, y, z0 + sign * 0.68f), front_rot());
        }
    }
    if (coupler) {
        R.cub(c.dark, V3(0.38f, 0.42f, 0.34f), V3(0.0f, 1.04f, z0 + sign * 0.16f));
        R.cub(c.underframe, V3(0.24f, 0.26f, 0.56f), V3(0.0f, 1.05f, z0 + sign * 0.39f));
        R.cub(c.steel, V3(0.34f, 0.30f, 0.22f), V3(0.0f, 1.04f, z0 + sign * 0.70f));
        R.cub(c.dark, V3(0.12f, 0.34f, 0.12f), V3(0.0f, 1.21f, z0 + sign * 0.63f));
        R.beam(c.steel, 0.045f, V3(0.0f, 0.94f, z0 + sign * 0.70f), V3(0.0f, 0.74f, z0 + sign * 0.74f));
        for (int k = 0; k < 2; k++) {
            R.ring(c.steel, 0.035f, 0.075f,
                   V3(0.0f, 0.67f - (float)k * 0.10f, z0 + sign * (0.76f + (float)k * 0.03f)), rot_x(90.0f));
        }
    }
    if (hoses) {
        int i = 0;
        for (float x : {-0.34f, 0.34f}) {
            R.beam_chain(c.rubber, 0.038f,
                         {V3(x, 1.20f, z0 + sign * 0.10f), V3(x * 1.15f, 1.02f, z0 + sign * 0.28f),
                          V3(x * 1.25f, 0.73f, z0 + sign * 0.30f)});
            R.ring(i == 0 ? c.tail : c.accent, 0.035f, 0.060f, V3(x * 1.15f, 1.02f, z0 + sign * 0.28f),
                   rx(sign * 0.9f));
            R.cub(c.steel, V3(0.10f, 0.08f, 0.14f), V3(x * 1.25f, 0.72f, z0 + sign * 0.31f));
            i++;
        }
        for (float x : {-0.12f, 0.12f}) {
            R.beam(c.dark, 0.024f, V3(x, 1.20f, z0 + sign * 0.12f), V3(x, 0.93f, z0 + sign * 0.22f));
        }
    }
    if (plough) {
        for (float side : {-1.0f, 1.0f}) {
            R.cub_rot(c.dark, V3(1.10f, 0.075f, 0.62f), V3(side * 0.62f, 0.80f, sign * (l * 0.5f + 0.08f)),
                      rx(sign * 0.58f));
            R.cub_rot(c.steel, V3(1.12f, 0.045f, 0.10f), V3(side * 0.62f, 0.56f, sign * (l * 0.5f + 0.35f)),
                      rx(sign * 0.58f));
        }
    }
}

void gangway(Rb& R, const VC& c, float l, float sign) {
    float face = sign * (l * 0.5f + 0.03f);
    R.cub(c.rubber, V3(1.28f, 1.86f, 0.22f), V3(0.0f, 2.46f, face));
    for (int k = 0; k < 4; k++) {
        R.cub(c.dark, V3(1.34f, 1.92f, 0.035f), V3(0.0f, 2.46f, face + sign * (-0.075f + (float)k * 0.05f)));
    }
    R.cub(c.body, V3(1.46f, 0.17f, 0.36f), V3(0.0f, 3.44f, face - sign * 0.02f));
    R.cub(c.underframe, V3(1.44f, 0.12f, 0.34f), V3(0.0f, 1.46f, face - sign * 0.02f));
}

void roof_fan(Rb& R, const VC& c, float x, float y, float z, float radius) {
    R.cyl(c.dark, radius + 0.07f, 0.09f, V3(x, y + 0.035f, z));
    R.ring(c.steel, radius - 0.025f, radius + 0.07f, V3(x, y + 0.095f, z));
    for (int k = 0; k < 8; k++) {
        float a = (float)k * 6.283185307179586f / 8.0f;
        R.cub_rot(c.dark, V3(radius * 1.82f, 0.028f, 0.045f), V3(x, y + 0.095f, z), ry(a));
    }
    R.cyl(c.steel, 0.10f, 0.10f, V3(x, y + 0.12f, z));
}

void side_grille(Rb& R, const VC& c, float side, float x, float y, float z, float len_z, float height_y,
                 int slats) {
    float px = side * (x + 0.018f);
    R.cub(c.dark, V3(0.045f, height_y, len_z), V3(px, y, z));
    for (float sy : {-0.5f, 0.5f}) {
        R.cub(c.steel, V3(0.055f, 0.035f, len_z + 0.06f), V3(px, y + sy * height_y, z));
    }
    for (float sz : {-0.5f, 0.5f}) {
        R.cub(c.steel, V3(0.055f, height_y + 0.05f, 0.035f), V3(px, y, z + sz * len_z));
    }
    int count = std::max(1, slats);
    for (int k = 0; k < count; k++) {
        float t = ((float)k + 1.0f) / ((float)count + 1.0f);
        float sy = y - height_y * 0.5f + height_y * t;
        R.cub(c.steel, V3(0.065f, count > 6 ? 0.024f : 0.034f, len_z * 0.94f), V3(px + side * 0.006f, sy, z));
    }
}

void side_door(Rb& R, const VC& c, float side, float half_w, float z, float y0, float y1, int door_mat,
               float window_y) {
    float px = side * (half_w + 0.026f);
    float h = y1 - y0;
    float yc = (y0 + y1) * 0.5f;
    R.cub(door_mat, V3(0.055f, h, 0.86f), V3(px, yc, z));
    for (float dz : {-0.44f, 0.44f}) {
        R.cub(c.dark, V3(0.065f, h + 0.01f, 0.025f), V3(px + side * 0.005f, yc, z + dz));
    }
    if (window_y > -900.0f) {
        float wy = window_y;
        R.cub(c.dark, V3(0.070f, 0.61f, 0.46f), V3(px + side * 0.006f, wy, z));
        R.cub(c.glass, V3(0.078f, 0.52f, 0.37f), V3(px + side * 0.011f, wy, z));
        R.cub(c.dark, V3(0.082f, 0.52f, 0.025f), V3(px + side * 0.014f, wy, z + 0.08f));
    }
    R.beam(c.steel, 0.022f, V3(px + side * 0.035f, 2.30f, z - 0.32f), V3(px + side * 0.035f, 2.62f, z - 0.32f));
    for (float hy : {y0 + 0.28f, y1 - 0.28f}) {
        R.cub(c.steel, V3(0.025f, 0.11f, 0.06f), V3(px + side * 0.036f, hy, z + 0.43f));
    }
    R.cub(c.steel, V3(0.34f, 0.055f, 0.92f), V3(side * (half_w - 0.05f), 0.62f, z));
    for (float dz : {-0.35f, 0.35f}) {
        R.cub(c.dark, V3(0.07f, 0.30f, 0.12f), V3(side * (half_w - 0.16f), 0.78f, z + dz));
    }
}

void handrail(Rb& R, const VC& c, float x, float y0, float y1, float z, float standoff) {
    float sx = x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
    R.beam(c.steel, 0.021f, V3(x, y0, z), V3(x, y1, z));
    for (float y : {y0, y1}) {
        R.beam(c.steel, 0.018f, V3(x, y, z), V3(x - sx * standoff, y, z));
    }
}

void pantograph(Rb& R, const VC& c, float z, float roof_y) {
    for (float x : {-0.48f, 0.48f}) {
        for (float dz : {-0.38f, 0.38f}) {
            R.cyl(c.steel, 0.065f, 0.20f, V3(x, roof_y + 0.08f, z + dz));
            for (int k = 0; k < 3; k++) {
                R.ring(c.dark, 0.055f, 0.10f, V3(x, roof_y + 0.03f + (float)k * 0.06f, z + dz));
            }
        }
    }
    float base = roof_y + 0.20f;
    R.cub(c.dark, V3(1.18f, 0.055f, 1.0f), V3(0.0f, base, z));
    R.cub(c.steel, V3(0.90f, 0.05f, 0.10f), V3(0.0f, base + 0.06f, z - 0.40f));
    for (float side : {-1.0f, 1.0f}) {
        V3 elbow(side * 0.27f, base + 0.72f, z + 0.36f);
        R.beam(c.steel, 0.035f, V3(side * 0.43f, base + 0.06f, z - 0.36f), elbow);
        R.beam(c.steel, 0.045f, V3(side * 0.43f, base + 0.14f, z - 0.36f),
               V3(side * 0.29f, base + 0.58f, z + 0.24f));
        R.beam(c.steel, 0.028f, elbow, V3(side * 0.08f, base + 1.02f, z - 0.18f));
        R.beam(c.dark, 0.045f, V3(side * 0.33f, base + 0.05f, z - 0.10f),
               V3(side * 0.40f, base + 0.44f, z + 0.16f));
    }
    float head_y = base + 1.04f;
    for (float dz : {-0.20f, 0.12f}) {
        R.cub(c.steel, V3(1.55f, 0.055f, 0.075f), V3(0.0f, head_y, z + dz));
        R.cub(c.dark, V3(1.42f, 0.075f, 0.045f), V3(0.0f, head_y + 0.045f, z + dz));
        for (float side : {-1.0f, 1.0f}) {
            R.cub_rot(c.steel, V3(0.30f, 0.045f, 0.055f), V3(side * 0.85f, head_y - 0.10f, z + dz),
                      rz(-side * 0.55f));
        }
    }
    R.beam(c.rubber, 0.028f, V3(0.35f, roof_y + 0.05f, z - 0.48f), V3(0.40f, roof_y + 0.04f, z - 2.8f));
}

void roof_unit(Rb& R, int m, float x, float y, float z, V3 size) { R.cub(m, size, V3(x, y, z)); }

}  // namespace tcore
