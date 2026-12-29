// Open World Train Sim: painted cab instrument faces.
//
// Pixel painter and dial face layout ported from the Rust Open World mode
// (src/hst_cab.rs Canvas / dial_face_image, src/hst_livery.rs stroke text,
// main-rc 110c67de). Each dial gets a 512 x 512 RGBA texture: dark face with
// a soft centre lift, bevelled rings, tick marks, numbered labels, the dial
// caption, unit and the left/right captions, drawn with the stroke font.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cab_glyphs.h"
#include "train_core.h"

namespace tcore {
namespace {

struct Canvas {
    int w = 0, h = 0;
    std::vector<unsigned char> px;

    Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * (size_t)h_ * 4, 0) {}

    void blend(int x, int y, const int rgb[3], float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        size_t i = ((size_t)y * (size_t)w + (size_t)x) * 4;
        float sa = std::clamp(a, 0.0f, 1.0f);
        float da = (float)px[i + 3] / 255.0f;
        float oa = sa + da * (1.0f - sa);
        if (oa <= 1e-5f) return;
        for (int k = 0; k < 3; k++) {
            float s = (float)rgb[k];
            float d = (float)px[i + k];
            px[i + k] = (unsigned char)std::clamp((s * sa + d * da * (1.0f - sa)) / oa, 0.0f, 255.0f);
        }
        px[i + 3] = (unsigned char)std::clamp(oa * 255.0f, 0.0f, 255.0f);
    }

    void circle(float cx, float cy, float r, const int rgb[3], float a) {
        int px0 = std::max(0, (int)std::floor(cx - r - 1.0f));
        int px1 = std::min(w, (int)std::ceil(cx + r + 1.0f));
        int py0 = std::max(0, (int)std::floor(cy - r - 1.0f));
        int py1 = std::min(h, (int)std::ceil(cy + r + 1.0f));
        for (int y = py0; y < py1; y++) {
            for (int x = px0; x < px1; x++) {
                float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
                float d = std::sqrt(dx * dx + dy * dy) - r;
                float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend(x, y, rgb, a * cov);
            }
        }
    }

    void ring(float cx, float cy, float r, float thickness, const int rgb[3], float a) {
        float ro = r + thickness * 0.5f + 1.0f;
        int px0 = std::max(0, (int)std::floor(cx - ro));
        int px1 = std::min(w, (int)std::ceil(cx + ro));
        int py0 = std::max(0, (int)std::floor(cy - ro));
        int py1 = std::min(h, (int)std::ceil(cy + ro));
        for (int y = py0; y < py1; y++) {
            for (int x = px0; x < px1; x++) {
                float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
                float d = std::sqrt(dx * dx + dy * dy);
                float cov = std::clamp(0.5f - std::fabs(d - r) + thickness * 0.5f, 0.0f, 1.0f);
                if (cov > 0.0f) blend(x, y, rgb, a * cov);
            }
        }
    }

    void line(float x0, float y0, float x1, float y1, float thickness, const int rgb[3], float a) {
        float half = thickness * 0.5f;
        float pad = half + 1.0f;
        int px0 = std::max(0, (int)std::floor(std::min(x0, x1) - pad));
        int px1 = std::min(w, (int)std::ceil(std::max(x0, x1) + pad));
        int py0 = std::max(0, (int)std::floor(std::min(y0, y1) - pad));
        int py1 = std::min(h, (int)std::ceil(std::max(y0, y1) + pad));
        float dx = x1 - x0, dy = y1 - y0;
        float len2 = dx * dx + dy * dy;
        for (int y = py0; y < py1; y++) {
            for (int x = px0; x < px1; x++) {
                float qx = (float)x + 0.5f - x0, qy = (float)y + 0.5f - y0;
                float t = len2 > 1e-6f ? std::clamp((qx * dx + qy * dy) / len2, 0.0f, 1.0f) : 0.0f;
                float rx = qx - dx * t, ry = qy - dy * t;
                float d = std::sqrt(rx * rx + ry * ry) - half;
                float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend(x, y, rgb, a * cov);
            }
        }
    }

    void text(const std::string& t, float x, float baseline, float cap_h, float thickness, const int rgb[3], float a);
    void text_centered(const std::string& t, float cx, float baseline, float cap_h, float thickness, const int rgb[3], float a);
};

float stroke_text_width(const std::string& text, float cap_height) {
    float w = 0.0f;
    for (char c : text) {
        bool lower = c >= 'a' && c <= 'z';
        std::vector<cabglyph::Stroke> st;
        if (lower) {
            cabglyph::strokes(c, st);
            if (st.empty()) {
                w += cabglyph::advance((char)(c - 'a' + 'A')) * cap_height * 0.72f;
                continue;
            }
        }
        w += cabglyph::advance(c) * cap_height;
    }
    return w;
}

// One run of stroke text with one cap height, in pixels (y down).
void draw_stroke_text(std::vector<unsigned char>& px, int width, int height, const std::string& text, float x0, float baseline,
                      float cap_h, float thickness, const int rgb[3], float alpha) {
    float pen = 0.0f;
    struct Seg { float ax, ay, bx, by; };
    std::vector<Seg> segs;
    for (char c : text) {
        std::vector<cabglyph::Stroke> strokes;
        cabglyph::strokes(c, strokes);
        for (const auto& st : strokes) {
            for (size_t k = 0; k + 1 < st.size(); k++) {
                float ax = x0 + pen + st[k].x * cap_h, ay = baseline - st[k].y * cap_h;
                float bx = x0 + pen + st[k + 1].x * cap_h, by = baseline - st[k + 1].y * cap_h;
                segs.push_back({ax, ay, bx, by});
            }
        }
        pen += cabglyph::advance(c) * cap_h;
    }
    float half = thickness * 0.5f;
    float pad = half + 1.5f;
    for (const auto& s : segs) {
        int min_x = std::max(0, (int)std::floor(std::min(s.ax, s.bx) - pad));
        int max_x = std::min(width - 1, (int)std::ceil(std::max(s.ax, s.bx) + pad));
        int min_y = std::max(0, (int)std::floor(std::min(s.ay, s.by) - pad));
        int max_y = std::min(height - 1, (int)std::ceil(std::max(s.ay, s.by) + pad));
        float dx = s.bx - s.ax, dy = s.by - s.ay;
        float len2 = dx * dx + dy * dy;
        for (int y = min_y; y <= max_y; y++) {
            for (int x = min_x; x <= max_x; x++) {
                float qx = (float)x + 0.5f - s.ax, qy = (float)y + 0.5f - s.ay;
                float t = len2 > 1e-6f ? std::clamp((qx * dx + qy * dy) / len2, 0.0f, 1.0f) : 0.0f;
                float rx = qx - dx * t, ry = qy - dy * t;
                float dist = std::sqrt(rx * rx + ry * ry);
                float cov = std::clamp((half + 0.7f - dist) / 1.4f, 0.0f, 1.0f) * alpha;
                if (cov <= 0.0f) continue;
                size_t i = ((size_t)y * (size_t)width + (size_t)x) * 4;
                float src_a = cov;
                float dst_a = (float)px[i + 3] / 255.0f;
                float out_a = src_a + dst_a * (1.0f - src_a);
                if (out_a <= 1e-5f) continue;
                for (int k = 0; k < 3; k++) {
                    float src = (float)rgb[k], dst = (float)px[i + k];
                    px[i + k] = (unsigned char)std::clamp((src * src_a + dst * dst_a * (1.0f - src_a)) / out_a, 0.0f, 255.0f);
                }
                px[i + 3] = (unsigned char)std::clamp(out_a * 255.0f, 0.0f, 255.0f);
            }
        }
    }
}

// Stroke text with small-cap fallback for lowercase letters that have no
// glyph of their own (the Rust draw_text_auto).
void draw_text_auto(std::vector<unsigned char>& px, int width, int height, const std::string& text, float x0, float baseline,
                    float cap_h, float thickness, const int rgb[3], float alpha) {
    float pen = x0;
    for (char c : text) {
        bool lower = c >= 'a' && c <= 'z';
        std::vector<cabglyph::Stroke> st;
        if (lower) {
            cabglyph::strokes(c, st);
            if (st.empty()) {
                char up = (char)(c - 'a' + 'A');
                float ch = cap_h * 0.72f;
                draw_stroke_text(px, width, height, std::string(1, up), pen, baseline, ch, thickness * 0.9f, rgb, alpha);
                pen += cabglyph::advance(up) * ch;
                continue;
            }
        }
        draw_stroke_text(px, width, height, std::string(1, c), pen, baseline, cap_h, thickness, rgb, alpha);
        pen += cabglyph::advance(c) * cap_h;
    }
}

void Canvas::text(const std::string& t, float x, float baseline, float cap_h, float thickness, const int rgb[3], float a) {
    draw_text_auto(px, w, h, t, x, baseline, cap_h, thickness, rgb, a);
}

void Canvas::text_centered(const std::string& t, float cx, float baseline, float cap_h, float thickness, const int rgb[3], float a) {
    float wd = stroke_text_width(t, cap_h);
    text(t, cx - wd * 0.5f, baseline, cap_h, thickness, rgb, a);
}

}  // namespace

float dial_angle_degrees(float from_deg, float to_deg, float fraction) {
    float f = std::clamp(fraction, 0.0f, 1.0f);
    float sweep = std::fmod(to_deg - from_deg, 360.0f);
    if (sweep < 0.0f) sweep += 360.0f;
    if (sweep <= 0.0f) sweep = 360.0f;
    return from_deg + sweep * f;
}

void paint_dial_face(const char* label, const char* unit, const char* label_left, const char* label_right, float dmin, float dmax,
                     float major_step, float minor_step, float from_deg, float to_deg, bool amber, int size,
                     std::vector<unsigned char>& rgba) {
    Canvas c(size, size);
    float centre = (float)size * 0.5f;
    const int ink_w[3] = {242, 242, 236};
    const int ink_dim_w[3] = {206, 206, 200};
    const int ink_a[3] = {250, 196, 96};
    const int ink_dim_a[3] = {214, 158, 70};
    const int* ink = amber ? ink_a : ink_w;
    const int* ink_dim = amber ? ink_dim_a : ink_dim_w;

    // Face disc: dark with a soft lift toward the centre.
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - centre;
            float dy = (float)y + 0.5f - centre;
            float r = std::sqrt(dx * dx + dy * dy) / centre;
            if (r > 0.495f) continue;
            float glow = std::clamp(1.0f - r / 0.495f, 0.0f, 1.0f);
            int lift = (int)(glow * glow * 24.0f);
            float cov = std::clamp((0.495f - r) * centre + 0.5f, 0.0f, 1.0f);
            int rgb[3] = {14 + lift, 15 + lift, 18 + lift};
            c.blend(x, y, rgb, cov);
        }
    }
    const int ring_o[3] = {70, 72, 74};
    const int ring_i[3] = {40, 42, 44};
    c.ring(centre, centre, centre * 0.485f, 5.0f, ring_o, 1.0f);
    c.ring(centre, centre, centre * 0.465f, 2.0f, ring_i, 1.0f);

    // Ticks and numbers.
    float radius = centre * 0.90f;
    float span = std::max(std::fabs(dmax - dmin), 1e-6f);
    float mstep = minor_step != 0.0f ? minor_step : (dmax >= dmin ? 1.0f : -1.0f);
    int count = (int)std::round(std::fabs(dmax - dmin) / std::max(std::fabs(mstep), 1e-3f));
    float major_count = major_step > 0.0f ? std::round(span / major_step) : 0.0f;
    for (int index = 0; index <= std::max(count, 1); index++) {
        float value = dmin + (float)index * mstep;
        if (value > dmax + 0.001f) break;
        float fraction = std::clamp((value - dmin) / span, 0.0f, 1.0f);
        float angle = dial_angle_degrees(from_deg, to_deg, fraction) * 3.14159265358979f / 180.0f;
        float dirx = std::sin(angle), diry = -std::cos(angle);
        bool major = false;
        if (major_step > 0.0f) {
            float nearest = std::round((value - dmin) / major_step) * major_step;
            major = std::fabs(nearest - (value - dmin)) <= std::max(std::fabs(mstep) * 0.05f, 0.001f);
        }
        float inner, thickness;
        const int* colour;
        if (major) {
            inner = radius * 0.76f;
            thickness = 5.0f;
            colour = ink;
        } else {
            inner = radius * 0.84f;
            thickness = 2.6f;
            colour = ink_dim;
        }
        float ax = centre + dirx * inner, ay = centre + diry * inner;
        float bx = centre + dirx * radius * 0.97f, by = centre + diry * radius * 0.97f;
        c.line(ax, ay, bx, by, thickness, colour, 1.0f);
        if (major) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.0f", value);
            float lr = major_count > 10.0f ? radius * 0.56f : radius * 0.60f;
            float cap = major_count > 10.0f ? 0.046f * (float)size : (major_count > 7.0f ? 0.062f * (float)size : 0.080f * (float)size);
            c.text_centered(buf, centre + dirx * lr, centre + diry * lr + cap * 0.5f, cap, major_count > 10.0f ? 3.0f : 4.0f, ink, 1.0f);
        }
    }

    // Captions.
    if (label && label[0]) {
        c.text_centered(label, centre, centre - radius * 0.66f, 0.036f * (float)size, 2.6f, ink, 1.0f);
    }
    if (unit && unit[0]) {
        size_t ul = std::strlen(unit);
        float cap = ul > 5 ? 0.044f * (float)size : 0.058f * (float)size;
        c.text_centered(unit, centre, centre + radius * 0.80f, cap, 3.0f, ink, 1.0f);
    }
    if (label_left && label_left[0]) {
        float cap = 0.040f * (float)size;
        float w = stroke_text_width(label_left, cap);
        c.text(label_left, centre - radius * 0.30f - w * 0.5f, centre + radius * 0.10f, cap, 2.5f, ink, 1.0f);
    }
    if (label_right && label_right[0]) {
        float cap = 0.040f * (float)size;
        float w = stroke_text_width(label_right, cap);
        c.text(label_right, centre + radius * 0.30f - w * 0.5f, centre + radius * 0.10f, cap, 2.5f, ink, 1.0f);
    }
    const int hub[3] = {6, 7, 8};
    c.circle(centre, centre, centre * 0.055f, hub, 1.0f);
    rgba = std::move(c.px);
}

}  // namespace tcore
