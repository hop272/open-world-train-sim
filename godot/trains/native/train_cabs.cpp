// Open World Train Sim: cab interior builder.
//
// Builds the 3D cab interior from the cab descriptions converted out of
// assets/cabs/<id>/cab.ron (see tools/gen_cabs.py and cab_data.h). The layout
// of parts, materials, instruments, levers and lamps is the same as the Rust
// game's 3D cab; a few bespoke HST parts (windscreen, A pillar, header, dash
// top) follow the Rust hst_cab.rs geometry.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "cab_data.h"
#include "train_core.h"

namespace tcore {

float hst_nose_surface_z(float x, float y);  // train_models.cpp

static const float C_PI = 3.14159265358979f;
static float crad(float d) { return d * C_PI / 180.0f; }

struct PanelFrame {
    static V3 point(float x, float y, float toward) {
        // Instrument panel plane: centre, 20 degree rake, z away from driver.
        return V3(0.0f, 2.60f, 6.47f) + rot_x(20.0f).apply(V3(x, y, -toward));
    }
    static Basis basis() { return rot_x(20.0f); }
};

static Basis euler_deg(float rx, float ry, float rz) { return rot_x(rx).mul(rot_y(ry)).mul(rot_z(rz)); }

static std::vector<V3> rounded_polygon(const std::vector<V3>& verts, float r, int segs) {
    // verts are (x, y) pairs in z=0; round the corners with radius r.
    std::vector<V3> out;
    int n = (int)verts.size();
    for (int i = 0; i < n; i++) {
        V3 p0 = verts[(i + n - 1) % n], p1 = verts[i], p2 = verts[(i + 1) % n];
        V3 d0 = normalize(V3(p0.x - p1.x, p0.y - p1.y, 0));
        V3 d1 = normalize(V3(p2.x - p1.x, p2.y - p1.y, 0));
        float rr = std::min(r, 0.49f * std::min(length(V3(p0.x - p1.x, p0.y - p1.y, 0)), length(V3(p2.x - p1.x, p2.y - p1.y, 0))));
        V3 a = p1 + d0 * rr, b = p1 + d1 * rr;
        for (int s = 0; s <= segs; s++) {
            float t = (float)s / segs;
            // quadratic Bezier corner
            V3 q = a * ((1 - t) * (1 - t)) + p1 * (2 * (1 - t) * t) + b * (t * t);
            out.push_back(V3(q.x, q.y, 0));
        }
    }
    return out;
}

static void add_label(std::vector<LabelDef>& labels, const std::string& text, V3 pos, const Basis& B, float cap_h, float r,
                      float g, float b, float bg_r, float bg_g, float bg_b, float bg_alpha, float outline) {
    if (text.empty()) return;
    LabelDef l;
    l.text = text;
    l.pos = pos;
    l.basis = B;
    l.height = cap_h;
    l.r = r;
    l.g = g;
    l.b = b;
    l.bg_r = bg_r;
    l.bg_g = bg_g;
    l.bg_b = bg_b;
    l.bg_alpha = bg_alpha;
    l.outline = outline;
    labels.push_back(l);
}

CabData build_cab(const std::string& id) {
    CabData out;
    out.id = id;
    const cabdata::Def* def = cabdata::find(id.c_str());
    if (!def) return out;
    out.title = def->title;
    out.eye_point = V3(def->eye_point[0], def->eye_point[1], def->eye_point[2]);
    out.start_pitch = def->start_direction[0];
    out.start_yaw = def->start_direction[1];
    out.limit_pitch = def->rotation_limit[0];
    out.limit_yaw = def->rotation_limit[1];

    MeshBuilder mb;
    std::vector<int> matmap(def->mat_count, 0);
    for (int i = 0; i < def->mat_count; i++) {
        const cabdata::Mat& m = def->mats[i];
        float metallic = m.metallic;
        float roughness = m.roughness;
        float emissive = m.emissive;
        float opacity = m.opacity;
        float cr = m.r, cg = m.g, cb = m.b;
        if (m.unlit) emissive = std::max(emissive, 0.25f);
        if (opacity < 0.99f) {
            // Glass: clear, glossy, alpha blended.
            metallic = 0.0f;
            roughness = std::min(roughness, 0.08f);
            opacity = std::min(opacity, 0.10f);
            cr = std::min(cr, 0.35f) * 0.8f;
            cg = std::min(cg, 0.45f) * 0.8f;
            cb = std::min(cb, 0.50f) * 0.8f;
        }
        matmap[i] = mb.mat(m.name, cr, cg, cb, metallic, roughness, emissive, opacity, m.unlit);
    }
    auto mat_for = [&](const char* name) -> int {
        for (int i = 0; i < def->mat_count; i++) {
            if (std::strcmp(def->mats[i].name, name) == 0) return matmap[i];
        }
        return mb.mat(name, 0.15f, 0.16f, 0.17f, 0.1f, 0.7f);
    };

    // ---- static parts ----
    for (int pi = 0; pi < def->part_count; pi++) {
        const cabdata::Part& p = def->parts[pi];
        int m = mat_for(p.material);
        Basis B = euler_deg(p.rot[0], p.rot[1], p.rot[2]);
        V3 pos(p.pos[0], p.pos[1], p.pos[2]);
        if (p.panel) {
            pos = PanelFrame::point(p.panel_pos[0], p.panel_pos[1], p.panel_offset);
            B = PanelFrame::basis().mul(B);
        }
        V3 size(p.size[0], p.size[1], p.size[2]);
        const char* mesh = p.mesh;
        bool glass_box = false;
        for (int mi = 0; mi < def->mat_count; mi++) {
            if (std::strcmp(def->mats[mi].name, p.material) == 0 && def->mats[mi].opacity < 0.5f) glass_box = true;
        }
        if (std::strcmp(mesh, "box") == 0 && glass_box) {
            // Thin glass: one flat pane instead of a solid box, so it reads as
            // a single clear sheet from inside the cab.
            V3 h = size * 0.5f;
            if (size.x <= size.y && size.x <= size.z) {
                mb.quad_flat(m, pos + B.apply(V3(0, -h.y, -h.z)), pos + B.apply(V3(0, -h.y, h.z)), pos + B.apply(V3(0, h.y, h.z)), pos + B.apply(V3(0, h.y, -h.z)), B.apply(V3(1, 0, 0)));
            } else if (size.z <= size.x && size.z <= size.y) {
                mb.quad_flat(m, pos + B.apply(V3(-h.x, -h.y, 0)), pos + B.apply(V3(h.x, -h.y, 0)), pos + B.apply(V3(h.x, h.y, 0)), pos + B.apply(V3(-h.x, h.y, 0)), B.apply(V3(0, 0, 1)));
            } else {
                mb.quad_flat(m, pos + B.apply(V3(-h.x, 0, -h.z)), pos + B.apply(V3(h.x, 0, -h.z)), pos + B.apply(V3(h.x, 0, h.z)), pos + B.apply(V3(-h.x, 0, h.z)), B.apply(V3(0, 1, 0)));
            }
        } else if (std::strcmp(mesh, "box") == 0) {
            mb.box(pos, size, m, B);
        } else if (std::strcmp(mesh, "beam") == 0) {
            V3 to(p.to[0], p.to[1], p.to[2]);
            float r = p.radius > 0.0f ? p.radius : (size.x > 0 ? size.x * 0.5f : 0.03f);
            mb.beam(pos, to, r, m, 10);
        } else if (std::strcmp(mesh, "cylinder") == 0) {
            float r = p.radius > 0 ? p.radius : 0.02f;
            float h = p.height > 0 ? p.height : 0.02f;
            MeshBuilder tmp;
            tmp.cyl(V3(0, 0, 0), r, h, tmp.mat("c", 0.5f, 0.5f, 0.5f, 0, 0.5f), 1, 16);
            mb.add_override(tmp, m, B, pos);
        } else if (std::strcmp(mesh, "sphere") == 0) {
            mb.sphere(pos, p.radius > 0 ? p.radius : 0.02f, m, 14);
        } else if (std::strcmp(mesh, "torus") == 0) {
            float R = p.radius > 0 ? p.radius : 0.1f;
            float r2 = p.radius2 > 0 ? p.radius2 : 0.01f;
            // Torus lies in the local XZ plane of the part; build in XY then
            // rotate -90 about X so the ring stands like a wheel rim.
            Basis ring = B.mul(rot_x(90.0f));
            mb.torus(pos, R, r2, p.arc_deg > 0 ? p.arc_deg : 360.0f, m, ring, 24, 8);
        } else if (std::strcmp(mesh, "seat") == 0) {
            // Driver's seat: pedestal, cushion, backrest and headrest.
            mb.box(pos + V3(0, 0.06f, 0), V3(0.46f, 0.10f, 0.46f), m, Basis());
            mb.box(pos + V3(0, 0.42f, -0.22f), V3(0.46f, 0.66f, 0.10f), m, rot_x(-8.0f));
            mb.box(pos + V3(0, 0.80f, -0.26f), V3(0.28f, 0.20f, 0.09f), m, rot_x(-8.0f));
            mb.box(pos + V3(0, -0.02f, 0), V3(0.16f, 0.30f, 0.16f), mat_for("seat_frame"), Basis());
        } else if (std::strcmp(mesh, "plate") == 0) {
            // Flat textured plate (radio head, CCTV screen): quad with a slightly
            // inset lit face so it reads at night.
            V3 h = size * 0.5f;
            auto P = [&](float x, float y, float z) { return pos + B.apply(V3(x * h.x, y * h.y, z)); };
            mb.quad_flat(m, P(-1, -1, 0.002f), P(1, -1, 0.002f), P(1, 1, 0.002f), P(-1, 1, 0.002f), B.apply(V3(0, 0, 1)));
            int tex_m;
            if (std::strcmp(p.texture, "radio") == 0) tex_m = mb.mat("radio_face", 0.10f, 0.32f, 0.20f, 0.0f, 0.35f, 0.45f);
            else if (std::strcmp(p.texture, "cctv") == 0) tex_m = mb.mat("cctv_face", 0.08f, 0.12f, 0.16f, 0.0f, 0.2f, 0.35f);
            else tex_m = mb.mat("plate_face", 0.55f, 0.55f, 0.5f, 0.3f, 0.45f);
            mb.quad_flat(tex_m, P(-0.82f, -0.78f, 0.003f), P(0.82f, -0.78f, 0.003f), P(0.82f, 0.78f, 0.003f), P(-0.82f, 0.78f, 0.003f),
                         B.apply(V3(0, 0, 1)));
        } else if (std::strcmp(mesh, "label") == 0) {
            // Background plate plus a text label.
            V3 h = size * 0.5f;
            int bgm = mb.mat("label_bg", p.bg_color[0], p.bg_color[1], p.bg_color[2], 0.0f, 0.6f);
            auto P = [&](float x, float y, float z) { return pos + B.apply(V3(x * h.x, y * h.y, z)); };
            if (p.bg_alpha > 0.15f) {
                mb.quad_flat(bgm, P(-1, -1, 0.001f), P(1, -1, 0.001f), P(1, 1, 0.001f), P(-1, 1, 0.001f), B.apply(V3(0, 0, 1)));
            }
            Basis LB = B.mul(rot_y(180.0f));
            add_label(out.labels, p.text, pos + B.apply(V3(0, 0, -0.0015f)), LB, std::max(0.012f, size.y * 0.62f), p.text_color[0],
                      p.text_color[1], p.text_color[2], 0, 0, 0, 0.0f, 0.0f);
        } else if (std::strcmp(mesh, "side_window") == 0) {
            float hl = size.x * 0.5f, hh = size.y * 0.5f, slant = size.z;
            V3 a = pos + B.apply(V3(0, -hh, -hl));
            V3 b = pos + B.apply(V3(0, -hh, hl));
            V3 c = pos + B.apply(V3(0, hh, hl - slant));
            V3 d = pos + B.apply(V3(0, hh, -hl));
            V3 n = B.apply(V3(1, 0, 0));
            mb.quad_flat(m, a, b, c, d, n);
        } else if (std::strcmp(mesh, "a_pillar") == 0) {
            float s = pos.x < 0 ? -1.0f : 1.0f;
            V3 c00(s * 1.17f, 2.73f, 6.45f), c10(s * 1.04f, 2.73f, 7.83f), c11(s * 0.94f, 3.66f, 6.68f), c01(s * 1.17f, 3.45f, 6.18f);
            int nu = 6, nv = 6;
            V3 nrm = normalize(cross(c10 - c00, c01 - c00));
            if (dot(nrm, V3(s * 0.3f, -0.2f, -1.0f)) < 0) nrm = -nrm;
            for (int iv = 0; iv < nv; iv++) {
                for (int iu = 0; iu < nu; iu++) {
                    auto pt = [&](float u, float v) {
                        V3 a2 = lerp(c00, c10, u), b2 = lerp(c01, c11, u);
                        return lerp(a2, b2, v);
                    };
                    float u0 = (float)iu / nu, u1 = (float)(iu + 1) / nu, v0 = (float)iv / nv, v1 = (float)(iv + 1) / nv;
                    mb.quad_flat(m, pt(u0, v0), pt(u1, v0), pt(u1, v1), pt(u0, v1), nrm);
                }
            }
        } else if (std::strcmp(mesh, "header") == 0) {
            int n = 10;
            for (int i = 0; i < n; i++) {
                float t0 = (float)i / n, t1 = (float)(i + 1) / n;
                auto top = [&](float t) {
                    float x = -0.94f + 1.88f * t;
                    float z = hst_nose_surface_z(x, 3.66f);
                    if (z <= 0.0f) z = 6.80f;
                    return V3(x, 3.66f, z - 0.020f);
                };
                auto bot = [&](float t) {
                    float x = (-0.94f + 1.88f * t) * 1.06f;
                    return V3(x, 3.52f, 6.20f);
                };
                mb.quad_flat(m, top(t0), top(t1), bot(t1), bot(t0), normalize(V3(0, -0.75f, -0.65f)));
            }
        } else if (std::strcmp(mesh, "windscreen") == 0) {
            std::vector<V3> boundary = rounded_polygon({V3(-0.97f, 2.79f, 0), V3(0.97f, 2.79f, 0), V3(0.87f, 3.60f, 0), V3(-0.87f, 3.60f, 0)}, 0.14f, 4);
            int nb = (int)boundary.size();
            float cy = 3.195f;
            std::vector<V3> ring, inner;
            for (auto& b : boundary) {
                float z = hst_nose_surface_z(b.x, b.y);
                if (z <= 0) z = 7.3f;
                ring.push_back(V3(b.x, b.y, z - 0.035f));
            }
            for (auto& b : boundary) {
                float ix = b.x * 0.55f, iy = cy + (b.y - cy) * 0.55f;
                float z = hst_nose_surface_z(ix, iy);
                if (z <= 0) z = 7.3f;
                inner.push_back(V3(ix, iy, z - 0.035f));
            }
            float cz = hst_nose_surface_z(0.0f, cy);
            if (cz <= 0) cz = 7.3f;
            V3 centre(0.0f, cy, cz - 0.035f);
            V3 face_n = normalize(V3(0, 0.35f, 1.0f));
            for (int i = 0; i < nb; i++) {
                int j = (i + 1) % nb;
                mb.quad_flat(m, ring[i], ring[j], inner[j], inner[i], face_n);
                mb.tri_flat(m, inner[i], inner[j], centre, face_n);
            }
        } else if (std::strcmp(mesh, "windscreen_frame") == 0) {
            std::vector<V3> outer = rounded_polygon({V3(-1.01f, 2.76f, 0), V3(1.01f, 2.76f, 0), V3(0.91f, 3.63f, 0), V3(-0.91f, 3.63f, 0)}, 0.16f, 4);
            std::vector<V3> inner = rounded_polygon({V3(-0.97f, 2.79f, 0), V3(0.97f, 2.79f, 0), V3(0.87f, 3.60f, 0), V3(-0.87f, 3.60f, 0)}, 0.14f, 4);
            int n = (int)std::min(outer.size(), inner.size());
            V3 face_n = normalize(V3(0, 0.35f, 1.0f));
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                float oz = hst_nose_surface_z(outer[i].x, outer[i].y), iz = hst_nose_surface_z(inner[i].x, inner[i].y);
                float oz2 = hst_nose_surface_z(outer[j].x, outer[j].y), iz2 = hst_nose_surface_z(inner[j].x, inner[j].y);
                if (oz <= 0) oz = 7.3f;
                if (iz <= 0) iz = 7.3f;
                if (oz2 <= 0) oz2 = 7.3f;
                if (iz2 <= 0) iz2 = 7.3f;
                mb.quad_flat(m, V3(outer[i].x, outer[i].y, oz - 0.018f), V3(outer[j].x, outer[j].y, oz2 - 0.018f),
                             V3(inner[j].x, inner[j].y, iz2 - 0.032f), V3(inner[i].x, inner[i].y, iz - 0.032f), face_n);
            }
        } else if (std::strcmp(mesh, "dash_top") == 0) {
            int nu = 10, nv = 4;
            auto pt = [&](float u, float v) {
                float x = -1.15f + 2.30f * u;
                float xf = x * 0.89f;
                float px = x + (xf - x) * v;
                float y = 2.82f + (2.73f - 2.82f) * v + 0.018f * std::sin(C_PI * v);
                float z = 6.55f + (7.86f - 6.55f) * v;
                return V3(px, y, z);
            };
            for (int iv = 0; iv < nv; iv++) {
                for (int iu = 0; iu < nu; iu++) {
                    float u0 = (float)iu / nu, u1 = (float)(iu + 1) / nu, v0 = (float)iv / nv, v1 = (float)(iv + 1) / nv;
                    mb.quad_flat(m, pt(u0, v0), pt(u1, v0), pt(u1, v1), pt(u0, v1), normalize(V3(0, 1, -0.35f)));
                }
            }
        } else if (std::strcmp(mesh, "panel") == 0) {
            // The panel face sits behind the dials, levers and labels.
            V3 ppos = pos + B.apply(V3(0, 0, 0.034f));
            mb.box(ppos, V3(size.x > 0 ? size.x : 2.3f, size.y > 0 ? size.y : 0.46f, 0.016f), m, B);
        }
        // "shell" and any unknown mesh names are ignored.
    }

    // ---- lights ----
    for (int i = 0; i < def->light_count; i++) {
        const cabdata::Light& l = def->lights[i];
        CabLightDef c;
        c.pos = V3(l.pos[0], l.pos[1], l.pos[2]);
        c.r = l.color[0];
        c.g = l.color[1];
        c.b = l.color[2];
        c.intensity = l.intensity;
        c.range = l.range;
        out.lights.push_back(c);
    }

    // ---- dials ----
    int dark_rim = mb.mat("gauge_rim", 0.015f, 0.016f, 0.018f, 0.55f, 0.35f);
    for (int i = 0; i < def->dial_count; i++) {
        const cabdata::Dial& d = def->dials[i];
        V3 pos;
        Basis B;
        if (d.panel) {
            pos = PanelFrame::point(d.panel_pos[0], d.panel_pos[1], d.panel_offset);
            B = PanelFrame::basis();
        } else {
            pos = V3(d.panel_pos[0], d.panel_pos[1], d.panel_offset);
            B = Basis();
        }
        bool amber = std::strcmp(d.face_style, "amber") == 0;
        int face_m = amber ? mb.mat("dial_amber", 0.05f, 0.045f, 0.035f, 0.0f, 0.45f, 0.10f)
                           : mb.mat("dial_face", 0.82f, 0.80f, 0.72f, 0.0f, 0.5f, 0.06f);
        int tick_m = amber ? mb.mat("dial_tick_amber", 1.0f, 0.72f, 0.25f, 0.0f, 0.4f, 0.7f)
                           : mb.mat("dial_tick", 0.06f, 0.06f, 0.06f, 0.0f, 0.5f, 0.0f);
        int needle_m = amber ? mb.mat("needle_amber", 1.0f, 0.72f, 0.20f, 0.0f, 0.4f, 0.85f)
                             : mb.mat("needle_white", 0.95f, 0.95f, 0.92f, 0.0f, 0.4f, 0.7f);
        float R = d.radius;
        // Face disc (thin cylinder along the dial normal).
        {
            MeshBuilder fb;
            fb.cyl(V3(0, 0, 0), R * 0.99f, 0.004f, fb.mat("f", 0.5f, 0.5f, 0.5f, 0.0f, 0.5f), 2, 28);
            mb.add_override(fb, face_m, B, pos + B.apply(V3(0, 0, -0.002f)));
        }
        // Rim
        mb.torus(pos + B.apply(V3(0, 0, -0.004f)), R, std::max(0.004f, R * 0.07f), 360.0f, dark_rim, B, 28, 6);
        // Tick marks around the upper arc.
        int major_n = std::max(2, (int)std::round((d.max - d.min) / std::max(1e-6f, d.major_step)));
        int minor_n = (int)std::round((d.max - d.min) / std::max(1e-6f, d.minor_step));
        bool draw_minor = minor_n <= 48;
        int total = draw_minor ? minor_n : major_n;
        for (int k = 0; k <= total; k++) {
            float frac = (float)k / (float)total;
            float val = d.min + (d.max - d.min) * frac;
            bool is_major = std::fabs(std::fmod(val - d.min, d.major_step)) < d.minor_step * 0.25f || std::fabs(std::fmod(val - d.min, d.major_step) - d.major_step) < d.minor_step * 0.25f;
            float ang = d.from_deg + (d.to_deg - d.from_deg) * frac;
            float a = crad(ang);
            V3 dir(-std::sin(a), std::cos(a), 0);
            float r_out = R * 0.90f, r_in = R * (is_major ? 0.70f : 0.80f);
            float w = is_major ? R * 0.075f : R * 0.04f;
            float len = r_out - r_in;
            V3 mid = dir * ((r_out + r_in) * 0.5f);
            mb.box(pos + B.apply(mid + V3(0, 0, -0.008f)), V3(w, len, 0.004f), is_major ? tick_m : dark_rim, B.mul(rot_z(ang)));
        }
        // Labels around the dial.
        if (d.label[0]) {
            add_label(out.labels, d.label, pos + B.apply(V3(0, -R * 1.32f, -0.012f)), B.mul(rot_y(180.0f)), R * 0.24f, 0.9f, 0.9f, 0.85f, 0, 0, 0, 0.0f, 5.0f);
        }
        if (d.label_left[0]) {
            add_label(out.labels, d.label_left, pos + B.apply(V3(-R * 1.05f, -R * 1.05f, -0.012f)), B.mul(rot_y(180.0f)), R * 0.22f, 0.9f, 0.9f, 0.85f, 0, 0, 0, 0.0f, 5.0f);
        }
        if (d.label_right[0]) {
            add_label(out.labels, d.label_right, pos + B.apply(V3(R * 1.05f, -R * 1.05f, -0.012f)), B.mul(rot_y(180.0f)), R * 0.22f, 0.9f, 0.9f, 0.85f, 0, 0, 0, 0.0f, 5.0f);
        }
        // Needle(s): meshes with the pivot at the dial centre.
        int needles = d.has_value2 ? 2 : 1;
        for (int nidx = 0; nidx < needles; nidx++) {
            CabDyn dyn;
            dyn.kind = "needle";
            dyn.key = d.key;
            dyn.pivot = pos + B.apply(V3(0, 0, -0.014f - 0.004f * nidx));
            dyn.basis = B;
            dyn.value_kind = nidx == 0 ? d.value : d.value2;
            dyn.has_value2 = d.has_value2;
            dyn.radius = R;
            dyn.vmin = d.min;
            dyn.vmax = d.max;
            dyn.from_deg = d.from_deg;
            dyn.to_deg = d.to_deg;
            MeshBuilder nb;
            int nm = nb.mat("needle", 0.95f, 0.95f, 0.92f, 0.0f, 0.4f, 0.75f);
            if (nidx == 1) nm = nb.mat("needle_amber", 1.0f, 0.72f, 0.20f, 0.0f, 0.4f, 0.85f);
            nb.box(V3(0, R * 0.42f, 0), V3(R * 0.085f, R * 0.86f, 0.004f), nm);
            nb.box(V3(0, -R * 0.08f, 0), V3(R * 0.11f, R * 0.20f, 0.004f), nm);
            nb.cyl(V3(0, 0, 0.002f), R * 0.11f, 0.012f, nb.mat("gauge_rim", 0.015f, 0.016f, 0.018f, 0.55f, 0.35f), 2, 12);
            dyn.mesh = nb.data;
            out.dynamics.push_back(dyn);
        }
    }

    // ---- levers ----
    int lever_base_m = mb.mat("lever_base", 0.04f, 0.04f, 0.045f, 0.4f, 0.45f);
    for (int i = 0; i < def->lever_count; i++) {
        const cabdata::Lever& lv = def->levers[i];
        V3 pos;
        Basis B;
        if (lv.panel) {
            pos = PanelFrame::point(lv.panel_pos[0], lv.panel_pos[1], lv.panel_offset);
            B = PanelFrame::basis();
        } else {
            pos = V3(lv.pivot[0], lv.pivot[1], lv.pivot[2]);
            B = Basis();
        }
        mb.cyl(pos - B.apply(V3(0, 0, lv.base_height * 0.5f)), lv.base_radius, lv.base_height, lever_base_m, 2, 16);
        CabDyn dyn;
        dyn.kind = "lever";
        dyn.key = lv.key;
        dyn.pivot = pos;
        dyn.basis = B;
        dyn.axis = lv.axis[0];
        dyn.sweep_deg = lv.sweep_deg;
        MeshBuilder lb;
        int lm = lb.mat(lv.material[0] ? lv.material : "lever_metal", 0.55f, 0.56f, 0.58f, 0.8f, 0.3f);
        int km = lb.mat(lv.knob_material[0] ? lv.knob_material : "knob_black", 0.03f, 0.03f, 0.035f, 0.05f, 0.4f);
        float hy = lv.handle_size[1];
        lb.box(V3(0, hy * 0.5f - 0.01f, 0), V3(lv.handle_size[0], hy, lv.handle_size[2]), lm);
        lb.sphere(V3(0, hy, 0), lv.knob_radius, km, 14);
        dyn.mesh = lb.data;
        out.dynamics.push_back(dyn);
    }

    // ---- lamps ----
    for (int i = 0; i < def->lamp_count; i++) {
        const cabdata::Lamp& lp = def->lamps[i];
        V3 pos;
        Basis B;
        if (lp.panel) {
            pos = PanelFrame::point(lp.panel_pos[0], lp.panel_pos[1], lp.panel_offset);
            B = PanelFrame::basis();
        } else {
            pos = V3(lp.panel_pos[0], lp.panel_pos[1], lp.panel_offset);
            B = Basis();
        }
        CabDyn dyn;
        dyn.kind = "lamp";
        int kind = lp.kind;
        const char* names[] = {"Green", "Caution", "Danger", "Aws"};
        dyn.key = names[((kind % 4) + 4) % 4];
        dyn.pivot = pos;
        dyn.basis = B;
        dyn.lamp_radius = lp.radius;
        MeshBuilder lb;
        int lm = lb.mat("lamp", 0.8f, 0.8f, 0.8f, 0.0f, 0.4f, 1.0f);
        lb.sphere(V3(0, 0, 0.0f), lp.radius, lm, 14);
        lb.cyl(V3(0, 0, -0.006f), lp.radius * 1.25f, 0.012f, lm, 2, 14);
        dyn.mesh = lb.data;
        if (kind == 1) { dyn.lr = 1.0f; dyn.lg = 0.66f; dyn.lb = 0.12f; }
        else if (kind == 2) { dyn.lr = 1.0f; dyn.lg = 0.22f; dyn.lb = 0.18f; }
        else if (kind == 3) { dyn.lr = 1.0f; dyn.lg = 0.85f; dyn.lb = 0.10f; }
        else { dyn.lr = 0.2f; dyn.lg = 0.92f; dyn.lb = 0.38f; }
        out.dynamics.push_back(dyn);
    }

    // ---- readouts for the 2D cab overlay ----
    for (int i = 0; i < def->readout_count; i++) {
        const cabdata::Readout& r = def->readouts[i];
        CabReadout cr;
        cr.label = r.label;
        cr.value = r.value;
        cr.unit = r.unit;
        cr.x = r.x;
        cr.y = r.y;
        cr.width = r.width;
        cr.font_size = r.font_size;
        cr.r = r.color[0];
        cr.g = r.color[1];
        cr.b = r.color[2];
        out.readouts.push_back(cr);
    }

    out.statics = mb.data;
    return out;
}

}  // namespace tcore
