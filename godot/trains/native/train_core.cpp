// Open World Train Sim: C++ train core (mesh helpers, catalog, physics, cabs).
#include "train_core.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "cab_data.h"

namespace tcore {

static const float PI = 3.14159265358979f;
static float rad(float deg) { return deg * PI / 180.0f; }

Basis rot_x(float deg) {
    float c = std::cos(rad(deg)), s = std::sin(rad(deg));
    Basis b;
    b.y = V3(0, c, s);
    b.z = V3(0, -s, c);
    return b;
}
Basis rot_y(float deg) {
    float c = std::cos(rad(deg)), s = std::sin(rad(deg));
    Basis b;
    b.x = V3(c, 0, -s);
    b.z = V3(s, 0, c);
    return b;
}
Basis rot_z(float deg) {
    float c = std::cos(rad(deg)), s = std::sin(rad(deg));
    Basis b;
    b.x = V3(c, s, 0);
    b.y = V3(-s, c, 0);
    return b;
}

// ------------------------------------------------------------- MeshBuilder --
int MeshBuilder::mat(const char* name, float r, float g, float b, float metallic, float roughness, float emissive,
                     float opacity, bool unlit) {
    for (size_t i = 0; i < data.mats.size(); i++) {
        if (data.mats[i].name == name) return (int)i;
    }
    MatDef m;
    m.name = name;
    m.r = r;
    m.g = g;
    m.b = b;
    m.metallic = metallic;
    m.roughness = roughness;
    m.emissive = emissive;
    m.opacity = opacity;
    m.unlit = unlit;
    data.mats.push_back(m);
    data.surfaces.resize(data.mats.size());
    data.surfaces.back().mat = (int)data.mats.size() - 1;
    return (int)data.mats.size() - 1;
}

int MeshBuilder::mat_tex(const char* name, float metallic, float roughness, float er, float eg, float eb, float energy,
                         bool blend, const Img& img) {
    for (size_t i = 0; i < data.mats.size(); i++) {
        if (data.mats[i].name == name) return (int)i;
    }
    MatDef m;
    m.name = name;
    m.r = m.g = m.b = 1.0f;
    m.metallic = metallic;
    m.roughness = roughness;
    m.emissive = energy;
    m.er = er;
    m.eg = eg;
    m.eb = eb;
    m.blend = blend;
    m.tex_w = img.w;
    m.tex_h = img.h;
    m.rgba = img.rgba;
    data.mats.push_back(m);
    data.surfaces.resize(data.mats.size());
    data.surfaces.back().mat = (int)data.mats.size() - 1;
    return (int)data.mats.size() - 1;
}

int MeshBuilder::mat_index(const char* name) const {
    for (size_t i = 0; i < data.mats.size(); i++) {
        if (data.mats[i].name == name) return (int)i;
    }
    return -1;
}

void MeshBuilder::vertex(int m, V3 p, V3 n, uint32_t& index) {
    if (m < 0 || m >= (int)data.mats.size()) m = 0;
    if ((int)data.surfaces.size() < (int)data.mats.size()) data.surfaces.resize(data.mats.size());
    Surface& s = data.surfaces[m];
    s.mat = m;
    index = (uint32_t)(s.v.size() / 6);
    s.v.push_back(p.x);
    s.v.push_back(p.y);
    s.v.push_back(p.z);
    s.v.push_back(n.x);
    s.v.push_back(n.y);
    s.v.push_back(n.z);
    s.uv.push_back(0.0f);
    s.uv.push_back(0.0f);
}

void MeshBuilder::vertex_uv(int m, V3 p, V3 n, float u, float v, uint32_t& index) {
    if (m < 0 || m >= (int)data.mats.size()) m = 0;
    if ((int)data.surfaces.size() < (int)data.mats.size()) data.surfaces.resize(data.mats.size());
    Surface& s = data.surfaces[m];
    s.mat = m;
    index = (uint32_t)(s.v.size() / 6);
    s.v.push_back(p.x);
    s.v.push_back(p.y);
    s.v.push_back(p.z);
    s.v.push_back(n.x);
    s.v.push_back(n.y);
    s.v.push_back(n.z);
    s.uv.push_back(u);
    s.uv.push_back(v);
}

void MeshBuilder::tri_uv(int m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, float ua, float va, float ub, float vb,
                         float uc, float vc) {
    if (dot(cross(b - a, c - a), na + nb + nc) > 0.0f) {
        std::swap(b, c);
        std::swap(nb, nc);
        std::swap(ub, uc);
        std::swap(vb, vc);
    }
    uint32_t ia, ib, ic;
    vertex_uv(m, a, na, ua, va, ia);
    vertex_uv(m, b, nb, ub, vb, ib);
    vertex_uv(m, c, nc, uc, vc, ic);
    Surface& s = data.surfaces[m];
    s.i.push_back(ia);
    s.i.push_back(ib);
    s.i.push_back(ic);
}

void MeshBuilder::quad_uv(int m, V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, float ua, float va, float ub,
                          float vb, float uc, float vc, float ud, float vd) {
    tri_uv(m, a, b, c, na, nb, nc, ua, va, ub, vb, uc, vc);
    tri_uv(m, a, c, d, na, nc, nd, ua, va, uc, vc, ud, vd);
}

// Godot front faces are clockwise. For a face with outward normal n the vertex
// order must give cross(b-a, c-a) pointing against n.
void MeshBuilder::tri_n(int m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc) {
    if (dot(cross(b - a, c - a), na + nb + nc) > 0.0f) {
        std::swap(b, c);
        std::swap(nb, nc);
    }
    uint32_t ia, ib, ic;
    vertex(m, a, na, ia);
    vertex(m, b, nb, ib);
    vertex(m, c, nc, ic);
    Surface& s = data.surfaces[m];
    s.i.push_back(ia);
    s.i.push_back(ib);
    s.i.push_back(ic);
}

void MeshBuilder::tri_flat(int m, V3 a, V3 b, V3 c, V3 out) { tri_n(m, a, b, c, out, out, out); }

void MeshBuilder::quad_flat(int m, V3 a, V3 b, V3 c, V3 d, V3 out) {
    tri_flat(m, a, b, c, out);
    tri_flat(m, a, c, d, out);
}

void MeshBuilder::quad_flat2(int m, V3 a, V3 b, V3 c, V3 d) {
    V3 out = normalize(cross(b - a, c - a));
    quad_flat(m, a, b, c, d, out);
}

void MeshBuilder::box(V3 c, V3 size, int m, const Basis& B) {
    V3 h = size * 0.5f;
    auto P = [&](float x, float y, float z) { return c + B.apply(V3(x * h.x, y * h.y, z * h.z)); };
    quad_flat(m, P(-1, -1, 1), P(1, -1, 1), P(1, 1, 1), P(-1, 1, 1), B.apply(V3(0, 0, 1)));
    quad_flat(m, P(1, -1, -1), P(-1, -1, -1), P(-1, 1, -1), P(1, 1, -1), B.apply(V3(0, 0, -1)));
    quad_flat(m, P(1, -1, 1), P(1, -1, -1), P(1, 1, -1), P(1, 1, 1), B.apply(V3(1, 0, 0)));
    quad_flat(m, P(-1, -1, -1), P(-1, -1, 1), P(-1, 1, 1), P(-1, 1, -1), B.apply(V3(-1, 0, 0)));
    quad_flat(m, P(-1, 1, 1), P(1, 1, 1), P(1, 1, -1), P(-1, 1, -1), B.apply(V3(0, 1, 0)));
    quad_flat(m, P(-1, -1, -1), P(1, -1, -1), P(1, -1, 1), P(-1, -1, 1), B.apply(V3(0, -1, 0)));
}

void MeshBuilder::box_minmax(V3 lo, V3 hi, int m) { box((lo + hi) * 0.5f, hi - lo, m); }

void MeshBuilder::cyl(V3 c, float r, float h, int m, int axis, int seg, float r2, bool caps) {
    if (r2 < 0.0f) r2 = r;
    auto ring = [&](float along, float rr, float ang) {
        float ca = std::cos(ang) * rr, sa = std::sin(ang) * rr;
        if (axis == 0) return V3(along, ca, sa);
        if (axis == 2) return V3(ca, sa, along);
        return V3(ca, along, sa);
    };
    auto normal_at = [&](float ang) {
        float ca = std::cos(ang), sa = std::sin(ang);
        if (axis == 0) return V3(0, ca, sa);
        if (axis == 2) return V3(ca, sa, 0);
        return V3(ca, 0, sa);
    };
    float lo = -h * 0.5f, hi = h * 0.5f;
    for (int i = 0; i < seg; i++) {
        float a0 = 2 * PI * i / seg, a1 = 2 * PI * (i + 1) / seg;
        V3 n0 = normal_at(a0), n1 = normal_at(a1);
        tri_n(m, c + ring(lo, r, a0), c + ring(lo, r, a1), c + ring(hi, r2, a1), n0, n1, n1);
        tri_n(m, c + ring(lo, r, a0), c + ring(hi, r2, a1), c + ring(hi, r2, a0), n0, n1, n0);
        if (caps) {
            V3 axis_n = axis == 0 ? V3(1, 0, 0) : (axis == 2 ? V3(0, 0, 1) : V3(0, 1, 0));
            tri_flat(m, c + ring(hi, r2, a0), c + ring(hi, r2, a1), c + axis_n * hi, axis_n);
            tri_flat(m, c + ring(lo, r, a0), c + ring(lo, r, a1), c + axis_n * lo, -axis_n);
        }
    }
}

void MeshBuilder::sphere(V3 c, float r, int m, int seg) {
    int rings = std::max(4, seg / 2);
    auto P = [&](int i, int j) {
        float th = PI * i / rings, ph = 2 * PI * j / seg;
        return V3(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph));
    };
    for (int i = 0; i < rings; i++) {
        for (int j = 0; j < seg; j++) {
            V3 a = P(i, j), b = P(i + 1, j), c2 = P(i + 1, j + 1), d = P(i, j + 1);
            tri_n(m, c + a * r, c + b * r, c + c2 * r, a, b, c2);
            tri_n(m, c + a * r, c + c2 * r, c + d * r, a, c2, d);
        }
    }
}

void MeshBuilder::beam(V3 a, V3 b, float radius, int m, int seg) {
    V3 d = b - a;
    float l = length(d);
    if (l < 1e-5f) return;
    V3 w = d * (1.0f / l);
    V3 ref = std::fabs(w.y) > 0.9f ? V3(1, 0, 0) : V3(0, 1, 0);
    V3 u = normalize(cross(w, ref));
    V3 v = cross(w, u);
    for (int i = 0; i < seg; i++) {
        float a0 = 2 * PI * i / seg, a1 = 2 * PI * (i + 1) / seg;
        V3 n0 = u * std::cos(a0) + v * std::sin(a0);
        V3 n1 = u * std::cos(a1) + v * std::sin(a1);
        tri_n(m, a + n0 * radius, a + n1 * radius, b + n1 * radius, n0, n1, n1);
        tri_n(m, a + n0 * radius, b + n1 * radius, b + n0 * radius, n0, n1, n0);
        tri_flat(m, b + n0 * radius, b + n1 * radius, b, w);
        tri_flat(m, a + n0 * radius, a + n1 * radius, a, -w);
    }
}

void MeshBuilder::torus(V3 c, float R, float r, float arc_deg, int m, const Basis& B, int seg, int tube) {
    float arc = rad(arc_deg);
    int nseg = std::max(3, (int)std::ceil(seg * arc_deg / 360.0f));
    auto P = [&](float th, float ph) {
        float rr = R + r * std::cos(ph);
        return c + B.apply(V3(rr * std::cos(th), rr * std::sin(th), r * std::sin(ph)));
    };
    auto N = [&](float th, float ph) {
        return B.apply(V3(std::cos(ph) * std::cos(th), std::cos(ph) * std::sin(th), std::sin(ph)));
    };
    for (int i = 0; i < nseg; i++) {
        float t0 = arc * i / nseg, t1 = arc * (i + 1) / nseg;
        for (int j = 0; j < tube; j++) {
            float p0 = 2 * PI * j / tube, p1 = 2 * PI * (j + 1) / tube;
            tri_n(m, P(t0, p0), P(t1, p0), P(t1, p1), N(t0, p0), N(t1, p0), N(t1, p1));
            tri_n(m, P(t0, p0), P(t1, p1), P(t0, p1), N(t0, p0), N(t1, p1), N(t0, p1));
        }
    }
}

void MeshBuilder::add(const MeshBuilder& o, const Basis& B, V3 t) {
    std::vector<int> remap(o.data.mats.size(), 0);
    for (size_t i = 0; i < o.data.mats.size(); i++) {
        const MatDef& mm = o.data.mats[i];
        remap[i] = mat(mm.name.c_str(), mm.r, mm.g, mm.b, mm.metallic, mm.roughness, mm.emissive, mm.opacity, mm.unlit);
    }
    for (size_t si = 0; si < o.data.surfaces.size(); si++) {
        const Surface& os = o.data.surfaces[si];
        if (os.i.empty()) continue;
        int m = remap[os.mat];
        if (m < 0 || m >= (int)data.mats.size()) m = 0;
        if ((int)data.surfaces.size() < (int)data.mats.size()) data.surfaces.resize(data.mats.size());
        Surface& s = data.surfaces[m];
        s.mat = m;
        uint32_t base = (uint32_t)(s.v.size() / 6);
        for (size_t k = 0; k + 5 < os.v.size(); k += 6) {
            V3 p = B.apply(V3(os.v[k], os.v[k + 1], os.v[k + 2])) + t;
            V3 n = B.apply(V3(os.v[k + 3], os.v[k + 4], os.v[k + 5]));
            s.v.push_back(p.x);
            s.v.push_back(p.y);
            s.v.push_back(p.z);
            s.v.push_back(n.x);
            s.v.push_back(n.y);
            s.v.push_back(n.z);
            float u = k / 3 + 1 < os.uv.size() ? os.uv[k / 3] : 0.0f;
            float v2 = k / 3 + 1 < os.uv.size() ? os.uv[k / 3 + 1] : 0.0f;
            s.uv.push_back(u);
            s.uv.push_back(v2);
        }
        for (uint32_t idx : os.i) s.i.push_back(base + idx);
    }
}

void MeshBuilder::add_override(const MeshBuilder& o, int m, const Basis& B, V3 t) {
    if (m < 0 || m >= (int)data.mats.size()) m = 0;
    if ((int)data.surfaces.size() <= m) data.surfaces.resize(m + 1);
    Surface& s = data.surfaces[m];
    s.mat = m;
    for (size_t si = 0; si < o.data.surfaces.size(); si++) {
        const Surface& os = o.data.surfaces[si];
        if (os.i.empty()) continue;
        uint32_t base = (uint32_t)(s.v.size() / 6);
        for (size_t k = 0; k + 5 < os.v.size(); k += 6) {
            V3 p = B.apply(V3(os.v[k], os.v[k + 1], os.v[k + 2])) + t;
            V3 n = B.apply(V3(os.v[k + 3], os.v[k + 4], os.v[k + 5]));
            s.v.push_back(p.x);
            s.v.push_back(p.y);
            s.v.push_back(p.z);
            s.v.push_back(n.x);
            s.v.push_back(n.y);
            s.v.push_back(n.z);
            float u = k / 3 + 1 < os.uv.size() ? os.uv[k / 3] : 0.0f;
            float v2 = k / 3 + 1 < os.uv.size() ? os.uv[k / 3 + 1] : 0.0f;
            s.uv.push_back(u);
            s.uv.push_back(v2);
        }
        for (uint32_t idx : os.i) s.i.push_back(base + idx);
    }
}

int MeshBuilder::vertex_count() const {
    int c = 0;
    for (const auto& s : data.surfaces) c += (int)(s.v.size() / 6);
    return c;
}

// Body cross-section: vertical side up to the shoulder, then a cambered roof.
void body_section(float w, float y0, float y1, float shoulder, float arch, std::vector<V3>& out) {
    out.clear();
    float mid = y0 + (y1 - y0) * 0.45f;
    float sh = std::min(shoulder, (y1 - y0) * 0.48f);
    const float pts[14][2] = {
        {-w, y0}, {-w, mid}, {-w, y1 - sh}, {-w * 0.985f, y1 - sh * 0.42f}, {-w * 0.88f, y1 - sh * 0.10f},
        {-w * 0.58f, y1 + arch * 0.78f}, {-w * 0.22f, y1 + arch * 1.02f}, {w * 0.22f, y1 + arch * 1.02f},
        {w * 0.58f, y1 + arch * 0.78f}, {w * 0.88f, y1 - sh * 0.10f}, {w * 0.985f, y1 - sh * 0.42f},
        {w, y1 - sh}, {w, mid}, {w, y0},
    };
    for (auto& p : pts) out.push_back(V3(p[0], p[1], 0));
}

void body_section_ex(float w, float y0, float y1, float shoulder, float arch, const float* extra_y, int extra_n,
                     std::vector<V3>& out) {
    out.clear();
    float mid = y0 + (y1 - y0) * 0.45f;
    float sh = std::min(shoulder, (y1 - y0) * 0.48f);
    float side_top = y1 - sh;
    std::vector<float> ys;
    ys.push_back(y0);
    ys.push_back(mid);
    // Keep every extra height so all stations of a shell have the same ring
    // size (add_shell lofts rings of equal length). Heights outside the side
    // range clamp to the nearest end and make zero-area quads there.
    for (int i = 0; i < extra_n; i++) {
        ys.push_back(std::clamp(extra_y[i], y0, side_top));
    }
    ys.push_back(side_top);
    std::sort(ys.begin(), ys.end());
    // left side, bottom to top
    for (float y : ys) out.push_back(V3(-w, y, 0));
    const float roof[8][2] = {
        {-w * 0.985f, y1 - sh * 0.42f}, {-w * 0.88f, y1 - sh * 0.10f}, {-w * 0.58f, y1 + arch * 0.78f},
        {-w * 0.22f, y1 + arch * 1.02f}, {w * 0.22f, y1 + arch * 1.02f}, {w * 0.58f, y1 + arch * 0.78f},
        {w * 0.88f, y1 - sh * 0.10f}, {w * 0.985f, y1 - sh * 0.42f},
    };
    for (auto& p : roof) out.push_back(V3(p[0], p[1], 0));
    // right side, top to bottom
    for (int i = (int)ys.size() - 1; i >= 0; i--) out.push_back(V3(w, ys[i], 0));
}

// --------------------------------------------------------------- catalog ---
static const float BUILTIN_COUPLER_GAP_M = 0.9f;

float TrainDef::coupler_face_length_m(int i) const {
    if (i < 0 || i >= (int)vehicles.size()) return 0.0f;
    return std::max(2.0f, vehicles[i].length_m + BUILTIN_COUPLER_GAP_M);
}
float TrainDef::consist_length_m() const {
    float l = 0;
    for (int i = 0; i < (int)vehicles.size(); i++) l += coupler_face_length_m(i);
    return l;
}
float TrainDef::vehicle_center_offset(int i) const {
    float c = 0;
    for (int k = 0; k < (int)vehicles.size(); k++) {
        float len = coupler_face_length_m(k);
        if (k == i) return c + len * 0.5f;
        c += len;
    }
    return c;
}
float TrainDef::loco_center_offset() const { return vehicles.empty() ? 10.0f : coupler_face_length_m(0) * 0.5f; }
float TrainDef::axle_count() const {
    float n = 0;
    for (const auto& v : vehicles) n += (float)v.axle_offsets_m.size();
    return n;
}
float TrainDef::adhesive_mass_kg() const {
    float m = 0;
    for (const auto& v : vehicles) {
        int n = (int)v.axle_offsets_m.size();
        if (n > 0 && v.powered_axles > 0) m += v.mass_t * 1000.0f * std::min(1.0f, (float)v.powered_axles / n);
    }
    return m;
}
float TrainDef::adhesive_axles() const {
    float n = 0;
    for (const auto& v : vehicles) n += (float)v.powered_axles;
    return n;
}

static void two_bogie_axles(VehicleDef& v) {
    v.axle_offsets_m.clear();
    float bc = v.bogie_centre_length_m * 0.5f;
    float half = v.rigid_wheelbase_m * 0.5f;
    for (int b = -1; b <= 1; b += 2) {
        v.axle_offsets_m.push_back(b * bc - half);
        v.axle_offsets_m.push_back(b * bc + half);
    }
    std::sort(v.axle_offsets_m.begin(), v.axle_offsets_m.end());
}
static void three_axle_bogies(VehicleDef& v) {
    v.axle_offsets_m.clear();
    float bc = v.bogie_centre_length_m * 0.5f;
    float half = v.rigid_wheelbase_m * 0.5f;
    for (int b = -1; b <= 1; b += 2) {
        v.axle_offsets_m.push_back(b * bc - half);
        v.axle_offsets_m.push_back(b * bc);
        v.axle_offsets_m.push_back(b * bc + half);
    }
    std::sort(v.axle_offsets_m.begin(), v.axle_offsets_m.end());
}

static VehicleDef mk_vehicle(int kind, float length, int livery, const char* label, const char* cab, float mass_t,
                             float power_kw, float tractive_kn, float brake_kn, float max_kmh, int bogies, float bcl,
                             float rwb, float wheel_r, int powered, bool electric, bool tilting, const char* wtype) {
    VehicleDef v;
    v.kind = kind;
    v.length_m = length;
    v.livery = livery;
    v.label = label;
    v.cab = cab ? cab : "";
    v.mass_t = mass_t;
    v.power_kw = power_kw;
    v.max_tractive_kn = tractive_kn;
    v.max_brake_kn = brake_kn;
    v.max_speed_kmh = max_kmh;
    v.bogie_count = bogies;
    v.bogie_centre_length_m = bcl;
    v.rigid_wheelbase_m = rwb;
    v.wheel_radius_m = wheel_r;
    v.powered_axles = powered;
    v.electric = electric;
    v.tilting = tilting;
    v.wagon_type = wtype ? wtype : "Passenger";
    if (bogies == 1 && bcl == 0.0f) {
        // single 3-axle frame (Class 08)
        v.axle_offsets_m = {-1.7526f, 0.0f, 1.7526f};
    } else if (bogies == 2 && powered > 2) {
        three_axle_bogies(v);
    } else {
        two_bogie_axles(v);
    }
    return v;
}

static std::vector<TrainDef> build_catalog() {
    std::vector<TrainDef> t;
    // 1. GBRf Class 66 66752 with eight HOA hoppers.
    {
        TrainDef d;
        d.name = "GBRf Class 66";
        d.number = "66752";
        d.description = "Heavy freight diesel. 2,460 kW, 409 kN starting tractive effort, 729.6 t with eight hoppers, 120 km/h.";
        d.kind = 0;
        d.mass_kg = 729600.0f;
        d.power_kw = 2460.0f;
        d.max_tractive_kn = 409.0f;
        d.max_brake_kn = 380.0f;
        d.max_speed_kmh = 120.0f;
        d.vehicles.push_back(mk_vehicle(VK_LOCO, 20.1f, LIV_GBRF, "66752", "class66", 129.9f, 2460.0f, 409.0f, 180.0f, 120.0f,
                                        2, 13.26f, 4.0f, 0.533f, 6, false, false, "Engine"));
        const char* hoppers[] = {"HOA 369012", "HOA 369017", "HOA 369031", "HOA 369044",
                                 "HOA 369052", "HOA 369068", "HOA 369073", "HOA 369085"};
        for (const char* h : hoppers) {
            d.vehicles.push_back(mk_vehicle(VK_WAGON, 12.1f, LIV_COAL, h, nullptr, 74.9625f, 0.0f, 0.0f, 25.0f, 120.0f, 2,
                                            7.8f, 1.6764f, 0.42f, 0, false, false, "Freight"));
        }
        t.push_back(d);
    }
    // 2. InterCity 125 HST 43159 + 43160.
    {
        TrainDef d;
        d.name = "InterCity 125 HST";
        d.number = "43159 + 43160";
        d.description = "Two Class 43 power cars and four Mk3 coaches. 4,500 kW, 201 km/h, 301.5 t. BR InterCity livery.";
        d.kind = 1;
        d.mass_kg = 301500.0f;
        d.power_kw = 4500.0f;
        d.max_tractive_kn = 358.0f;
        d.max_brake_kn = 300.0f;
        d.max_speed_kmh = 201.0f;
        d.vehicles.push_back(mk_vehicle(VK_POWER_CAR, 17.5f, LIV_INTERCITY, "43159", "hst", 70.25f, 2250.0f, 179.0f, 100.0f,
                                        201.0f, 2, 12.9f, 2.59f, 0.508f, 4, false, false, "Passenger"));
        const char* coaches[] = {"Mk3A 41205", "Mk3A 42113", "Mk3B 42231", "Mk3B 42246"};
        for (const char* c : coaches) {
            d.vehicles.push_back(mk_vehicle(VK_COACH, 23.0f, LIV_INTERCITY, c, nullptr, 40.25f, 0.0f, 0.0f, 25.0f, 201.0f,
                                            2, 16.0f, 2.59f, 0.457f, 0, false, false, "Passenger"));
        }
        d.vehicles.push_back(mk_vehicle(VK_POWER_CAR, 17.5f, LIV_INTERCITY, "43160", "hst", 70.25f, 2250.0f, 179.0f, 100.0f,
                                        201.0f, 2, 12.9f, 2.59f, 0.508f, 4, false, false, "Passenger"));
        t.push_back(d);
    }
    // 3. Northern Class 158 (two cars).
    {
        TrainDef d;
        d.name = "Northern Class 158";
        d.number = "158 752";
        d.description = "Two-car Sprinter diesel multiple unit. 426 kW, 60 kN, 76.6 t, 145 km/h. Northern livery.";
        d.kind = 2;
        d.mass_kg = 76600.0f;
        d.power_kw = 426.0f;
        d.max_tractive_kn = 60.0f;
        d.max_brake_kn = 80.0f;
        d.max_speed_kmh = 145.0f;
        d.vehicles.push_back(mk_vehicle(VK_DMU_CAR, 23.2f, LIV_NORTHERN, "158 752", "class158", 38.3f, 213.0f, 30.0f, 40.0f,
                                        145.0f, 2, 16.1f, 2.4384f, 0.43f, 4, false, false, "Passenger"));
        d.vehicles.push_back(mk_vehicle(VK_DMU_CAR, 23.2f, LIV_NORTHERN, "158 851", "class158", 38.3f, 213.0f, 30.0f, 40.0f,
                                        145.0f, 2, 16.1f, 2.4384f, 0.43f, 4, false, false, "Passenger"));
        t.push_back(d);
    }
    // 4. Avanti Class 390 Pendolino (nine cars).
    {
        TrainDef d;
        d.name = "Avanti Class 390 Pendolino";
        d.number = "390 141";
        d.description = "Nine-car tilting electric unit for 140 mph running. 5,600 kW, 230 kN, 469 t, 226 km/h. Silver livery with red doors.";
        d.kind = 3;
        d.mass_kg = 469000.0f;
        d.power_kw = 5600.0f;
        d.max_tractive_kn = 230.0f;
        d.max_brake_kn = 480.0f;
        d.max_speed_kmh = 226.0f;
        d.vehicles.push_back(mk_vehicle(VK_LOCO, 23.9f, LIV_PENDOLINO, "69141", "class390", 52.111111f, 2800.0f, 115.0f,
                                        53.333333f, 226.0f, 2, 17.4f, 2.4384f, 0.46f, 4, true, true, "Passenger"));
        const char* coaches[] = {"Coach A", "Coach B", "Coach C", "Shop", "Coach D", "Coach E", "Coach F"};
        for (const char* c : coaches) {
            d.vehicles.push_back(mk_vehicle(VK_COACH, 23.9f, LIV_PENDOLINO, c, nullptr, 52.111111f, 0.0f, 0.0f, 53.333333f,
                                            226.0f, 2, 17.4f, 2.4384f, 0.46f, 0, true, true, "Passenger"));
        }
        d.vehicles.push_back(mk_vehicle(VK_LOCO, 23.9f, LIV_PENDOLINO, "69142", "class390", 52.111112f, 2800.0f, 115.0f,
                                        53.333336f, 226.0f, 2, 17.4f, 2.4384f, 0.46f, 4, true, true, "Passenger"));
        t.push_back(d);
    }
    // 5. BR Class 08 shunter 08627.
    {
        TrainDef d;
        d.name = "BR Class 08 Shunter";
        d.number = "08 627";
        d.description = "Preserved 0-6-0 diesel shunter. 261 kW, 156 kN starting tractive effort, 49.6 t, 32 km/h. BR green livery with yellow warning panel.";
        d.kind = 4;
        d.mass_kg = 49600.0f;
        d.power_kw = 261.0f;
        d.max_tractive_kn = 156.0f;
        d.max_brake_kn = 90.0f;
        d.max_speed_kmh = 32.0f;
        d.vehicles.push_back(mk_vehicle(VK_LOCO, 8.9f, LIV_BR_GREEN, "08 627", "class08", 49.6f, 261.0f, 156.0f, 90.0f, 32.0f,
                                        1, 0.0f, 3.5052f, 0.686f, 3, false, false, "Engine"));
        t.push_back(d);
    }
    return t;
}

const std::vector<TrainDef>& catalog() {
    static std::vector<TrainDef> c = build_catalog();
    return c;
}
const TrainDef& train_def(int index) {
    const auto& c = catalog();
    if (index < 0 || index >= (int)c.size()) index = 0;
    return c[index];
}
int train_count() { return (int)catalog().size(); }
int cab_index_for(const std::string& cab_id) {
    if (cab_id.empty()) return -1;
    const auto& c = catalog();
    for (int i = 0; i < (int)c.size(); i++) {
        if (!c[i].vehicles.empty() && c[i].vehicles[0].cab == cab_id) return i;
    }
    return -1;
}
const char* reverser_label(int rev) { return rev == 0 ? "FWD" : (rev == 2 ? "REV" : "N"); }

// ------------------------------------------------------------- simulation ---
static const float GRAVITY = 9.80665f;
static const float KPH_PER_MPS = 3.6f;
static const float MPS_PER_MPH = 0.44704f;
static const float KG_PER_US_TON = 907.18474f;
static const float LBF_TO_N = 4.4482216f;
static const float FULL_SERVICE_REDUCTION_PSI = 27.0f;

void Sim::reset(int index) {
    const TrainDef& d = train_def(index);
    train_index = index;
    consist_length = d.consist_length_m();
    loco_center_offset = d.loco_center_offset();
    speed_mps = 0.0f;
    throttle = 0;
    brake = 5;  // start with the brakes applied, like a parked train
    reverser = 0;
    brake_pipe_psi = 90.0f - FULL_SERVICE_REDUCTION_PSI;
    brake_cyl_psi = 64.0f * 0.85f;
    main_res_psi = 100.0f;
    traction_n = resistance_n = brake_force_n = 0;
    wheel_distance_m = 0;
    fuel_pct = 82.0f;
    speeding = false;
    auto_brake = false;
    over_s = 0;
    auto_brake_notch = 0;
    speed_limit_kmh = d.max_speed_kmh;
    if (s_front < consist_length) s_front = consist_length + 30.0f;
}

float Sim::speed_kmh() const { return std::fabs(speed_mps) * 3.6f; }
float Sim::speed_mph() const { return std::fabs(speed_mps) / MPS_PER_MPH; }
float Sim::max_speed_kmh() const { return train_def(train_index).max_speed_kmh; }
float Sim::throttle_frac() const { return std::clamp(throttle, 0, 8) / 8.0f; }
float Sim::brake_frac() const { return std::clamp(brake, 0, 5) / 5.0f; }
float Sim::reverser_sign() const { return reverser == 0 ? 1.0f : (reverser == 2 ? -1.0f : 0.0f); }
float Sim::car_s(int car) const { return s_front - train_def(train_index).vehicle_center_offset(car); }
float Sim::distance_to_stop_m() const {
    float b = brake_frac() * train_def(train_index).max_brake_kn * 1000.0f;
    if (b <= 1.0f) return -1.0f;
    float d = (speed_mps * speed_mps) * train_def(train_index).mass_kg / (2.0f * b);
    return d;
}

float Sim::m_adhesion_limit(float v) const {
    const TrainDef& d = train_def(train_index);
    float kmh = std::fabs(v) * 3.6f;
    float mu = 7.5f / (kmh + 44.0f) + 0.161f;
    mu = std::clamp(mu * 1.3f, 0.05f, 0.8f);
    return d.adhesive_mass_kg() * GRAVITY * mu;
}

float Sim::m_drive_force(float v) const {
    const TrainDef& d = train_def(train_index);
    float t = throttle_frac();
    if (t <= 0.0f || reverser == 1) return 0.0f;
    float av = std::fabs(v);
    float p = d.power_kw * 1000.0f;
    float vmax = d.max_speed_kmh / 3.6f;
    float force;
    if (av > vmax) {
        force = 0.0f;
    } else if (av > vmax - 0.05f) {
        force = 20.0f * (vmax - av) * d.max_tractive_kn * 1000.0f;
    } else {
        force = d.max_tractive_kn * 1000.0f;
    }
    force *= t;
    // Electric traction uses a quadratic throttle/power relation, as in the
    // Rust core (OpenRails behaviour for electric locomotives).
    bool electric = d.kind == 3;
    float power = electric ? p * t * t : p * t;
    if (av > 1e-4f && force * av > power) force = power / av;
    force = std::min(force, m_adhesion_limit(v));
    return force * reverser_sign();
}

float Sim::m_resistance(float v) const {
    const TrainDef& d = train_def(train_index);
    // Davis coefficients summed per vehicle (same formulas as the Rust core).
    float a = 0, b = 0, c = 0, standstill = 0;
    for (const auto& veh : d.vehicles) {
        int axles = std::max(1, (int)veh.axle_offsets_m.size());
        float us_tons = veh.mass_t * 1000.0f / KG_PER_US_TON;
        float ct = 1.5f, cn = 20.0f;
        bool freight = veh.wagon_type == "Freight";
        bool light = us_tons / axles < 5.0f;
        if (light) {
            ct = 9.4f * std::sqrt(us_tons);
            cn = 12.5f;
        } else {
            ct = 1.3f;
            cn = 29.0f;
        }
        a += LBF_TO_N * (ct * us_tons + cn * axles);
        float bct = light ? 0.009f : (freight ? 0.045f : 0.03f);
        b += bct * us_tons * (LBF_TO_N / MPS_PER_MPH);
        float area = 2.9f * 3.4f;
        float ft2 = area / (0.3048f * 0.3048f);
        c += ft2 * 0.0005f * (LBF_TO_N / (MPS_PER_MPH * MPS_PER_MPH));
        standstill += veh.mass_t * 1000.0f * 0.0065f * GRAVITY * 0.0f;  // filled below
    }
    // Starting friction: light rolling friction at a standstill, blending into
    // the Davis curve below the merge speed.
    standstill = d.mass_kg * 0.008f * GRAVITY;
    float merge = 5.0f * MPS_PER_MPH;
    float av = std::fabs(v);
    float merge_f = a + merge * (b + merge * c);
    float f;
    if (av < merge) {
        f = (1.0f - av / merge) * (std::max(standstill, a * 1.2f) - merge_f) + merge_f;
    } else {
        f = a + av * (b + av * c);
    }
    return std::max(0.0f, f) * (v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f));
}

float Sim::m_brake_force(float v) const {
    const TrainDef& d = train_def(train_index);
    float kmh = std::fabs(v) * 3.6f;
    // OpenRails legacy brake-shoe friction, also scaled a little at low speed
    // so brakes still hold a parked train.
    float shoe = std::clamp((7.6f / (kmh + 17.5f) + 0.07f) / 0.2f, 0.01f, 1.0f);
    return brake_frac() * d.max_brake_kn * 1000.0f * shoe;
}

void Sim::step(float dt, float grade_pct, float limit_kmh, bool enforce_limit) {
    if (!(dt > 0.0f)) return;
    dt = std::min(dt, 0.1f);
    const TrainDef& d = train_def(train_index);
    speed_limit_kmh = limit_kmh;
    limit_grade_pct = grade_pct;

    // Speed limit assist (same rule as the Rust drive.rs).
    bool release_assist = false;
    float excess = speed_kmh() - speed_limit_kmh;
    speeding = excess > 0.5f;
    if (auto_brake && excess <= 1.0f) {
        if (brake > 0) brake -= 1;
        auto_brake = false;
        over_s = 0.0f;
        release_assist = true;
    }
    if (enforce_limit && excess > 5.0f && speed_mps != 0.0f) {
        over_s += dt;
        if (over_s > 3.0f && brake < 2 && !release_assist) {
            brake += 1;
            auto_brake = true;
        }
    } else if (!enforce_limit || excess <= 5.0f) {
        over_s = 0.0f;
    }

    float t_force = m_drive_force(speed_mps);
    float res = m_resistance(speed_mps);
    float brk = m_brake_force(speed_mps);
    float grade = -d.mass_kg * GRAVITY * (grade_pct / 100.0f);
    float drive = t_force + grade;
    float mass = std::max(1000.0f, d.mass_kg);
    float v = speed_mps;

    float hold = brk + d.mass_kg * 0.008f * GRAVITY;
    if (std::fabs(v) < 0.03f) {
        // Standing: static friction and the brakes hold until the drive force
        // beats them.
        if (std::fabs(drive) <= hold) {
            v = 0.0f;
        } else {
            float dir = drive > 0 ? 1.0f : -1.0f;
            v += dir * (std::fabs(drive) - hold) / mass * dt;
        }
    } else {
        float sgn = v > 0 ? 1.0f : -1.0f;
        float a = (drive - res - sgn * brk) / mass;
        float nv = v + a * dt;
        if ((v > 0 && nv < 0) || (v < 0 && nv > 0)) {
            // Brakes stopped the train: hold it if the drive cannot pull away.
            nv = 0.0f;
        }
        v = nv;
    }

    float ds = 0.5f * (speed_mps + v) * dt;
    speed_mps = v;
    s_front += ds;
    wheel_distance_m += std::fabs(ds);

    // Keep the whole train between the two ends of the line.
    float lower = std::max(0.0f, consist_length);
    if (s_front < lower) {
        s_front = lower;
        if (speed_mps < 0) speed_mps = 0;
    }

    traction_n = t_force;
    resistance_n = std::fabs(res) + d.mass_kg * 0.0015f * GRAVITY * (speed_mps != 0 ? 1.0f : 0.0f);
    brake_force_n = brk;

    if (!d.vehicles.empty() && d.kind != 3 && d.kind != 4) {
        fuel_pct = std::max(0.0f, fuel_pct - throttle_frac() * dt * 0.02f);
    }

    // Air brake gauge pressures: pipe drops with the brake handle, the brake
    // cylinder follows the reduction, the main reservoir recovers slowly.
    float target_pipe = 90.0f - FULL_SERVICE_REDUCTION_PSI * brake_frac();
    float tau_pipe = target_pipe < brake_pipe_psi ? 0.35f : 0.5f;
    brake_pipe_psi += (target_pipe - brake_pipe_psi) * (1.0f - std::exp(-dt / tau_pipe));
    float reduction = std::clamp((90.0f - brake_pipe_psi) / FULL_SERVICE_REDUCTION_PSI, 0.0f, 1.0f);
    float target_cyl = 64.0f * reduction;
    float tau_cyl = target_cyl > brake_cyl_psi ? 0.45f : 0.55f;
    brake_cyl_psi += (target_cyl - brake_cyl_psi) * (1.0f - std::exp(-dt / tau_cyl));
    float target_main = 100.0f - throttle_frac() * 6.0f;
    main_res_psi += (target_main - main_res_psi) * (1.0f - std::exp(-dt / 2.0f));
}

float Sim::traction_power_kw() const { return traction_n * speed_mps / 1000.0f; }
float Sim::amps() const {
    const TrainDef& d = train_def(train_index);
    float p = std::max(1.0f, d.power_kw);
    float load = std::clamp(traction_power_kw() / p, 0.0f, 1.0f);
    return load * 16.0f + (throttle_frac() > 0.0f ? 1.5f : 0.0f);
}
float Sim::load_pct() const {
    const TrainDef& d = train_def(train_index);
    float avail = d.power_kw * throttle_frac();
    if (avail <= 1.0f) return 0.0f;
    return std::clamp(traction_power_kw() / avail * 100.0f, 0.0f, 100.0f);
}
void Sim::notch_up() {
    if (brake > 0) {
        brake--;
    } else if (throttle < 8) {
        throttle++;
    }
}
void Sim::notch_down() {
    if (throttle > 0) throttle--;
}
void Sim::brake_apply() {
    if (throttle > 0) {
        throttle--;
    } else if (brake < 5) {
        brake++;
    }
}
void Sim::brake_release() {
    if (brake > 0) brake--;
}
void Sim::cycle_reverser() {
    // Only when stopped, as on a real locomotive.
    if (std::fabs(speed_mps) > 0.1f) return;
    reverser = (reverser + 1) % 3;
    if (reverser == 1) {
        throttle = 0;
    }
}
void Sim::emergency_brake() {
    brake = 5;
    throttle = 0;
    auto_brake = false;
}

}  // namespace tcore
