// Open World Train Sim: cab interior builder.
//
// Faithful C++ port of the Rust Open World mode's cab builders
// (src/hst_cab.rs: material(), Canvas painters, panel_image, label_image,
// radio_image, cctv_image, plate_image, quad/needle/torus/polygon meshes,
// windscreen/frame/a-pillar/header/dash-top/side-window meshes, spawn_seat,
// spawn_generic_cab and spawn_hst_cab; main-rc 110c67de).
//
// The Rust code builds the cab in vehicle coordinates with +X to the driver's
// right. Rust's cab view uses a mirrored projection; Godot's cab camera is not
// mirrored, so the finished cab is mirrored in X (mirror_v / mirror_b /
// mirror_mesh) as the previous Godot cab builder did.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cab_data.h"
#include "cab_glyphs.h"
#include "hst_geom.h"
#include "train_core.h"

namespace tcore {
namespace {

struct RGB {
    int r, g, b;
};

// ------------------------------------------------------------ stroke text ---
// Port of hst_livery.rs stroke_text_width / draw_stroke_text / draw_text_auto
// (the cab painters always draw unsheared text).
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

void draw_stroke_text(std::vector<unsigned char>& px, int width, int height, const std::string& text, float x0,
                      float baseline, float cap_h, float thickness, RGB rgb, float alpha) {
    float pen = 0.0f;
    struct Seg {
        float ax, ay, bx, by;
    };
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
                const int ch[3] = {rgb.r, rgb.g, rgb.b};
                for (int k = 0; k < 3; k++) {
                    float src = (float)ch[k], dst = (float)px[i + k];
                    px[i + k] =
                        (unsigned char)std::clamp((src * src_a + dst * dst_a * (1.0f - src_a)) / out_a, 0.0f, 255.0f);
                }
                px[i + 3] = (unsigned char)std::clamp(out_a * 255.0f, 0.0f, 255.0f);
            }
        }
    }
}

void draw_text_auto(std::vector<unsigned char>& px, int width, int height, const std::string& text, float x0,
                    float baseline, float cap_h, float thickness, RGB rgb, float alpha) {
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

// ------------------------------------------------------------- 2D canvas ---
// Port of the Rust hst_cab.rs Canvas.
struct Canvas {
    int w = 0, h = 0;
    std::vector<unsigned char> px;
    Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * (size_t)h_ * 4, 0) {}

    void blend(int x, int y, RGB rgb, float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        size_t i = ((size_t)y * (size_t)w + (size_t)x) * 4;
        float sa = std::clamp(a, 0.0f, 1.0f);
        float da = (float)px[i + 3] / 255.0f;
        float oa = sa + da * (1.0f - sa);
        if (oa <= 1e-5f) return;
        const int ch[3] = {rgb.r, rgb.g, rgb.b};
        for (int k = 0; k < 3; k++) {
            float s = (float)ch[k], d = (float)px[i + k];
            px[i + k] = (unsigned char)std::clamp((s * sa + d * da * (1.0f - sa)) / oa, 0.0f, 255.0f);
        }
        px[i + 3] = (unsigned char)std::clamp(oa * 255.0f, 0.0f, 255.0f);
    }

    void rect(float x0, float y0, float x1, float y1, RGB rgb, float a) {
        float xa = std::min(x0, x1), xb = std::max(x0, x1);
        float ya = std::min(y0, y1), yb = std::max(y0, y1);
        int px0 = std::max(0, (int)std::floor(xa));
        int px1 = std::min(w, (int)std::ceil(xb));
        int py0 = std::max(0, (int)std::floor(ya));
        int py1 = std::min(h, (int)std::ceil(yb));
        for (int y = py0; y < py1; y++) {
            float cy = std::clamp(std::min((float)y + 1.0f, yb) - std::max((float)y, ya), 0.0f, 1.0f);
            if (cy <= 0.0f) continue;
            for (int x = px0; x < px1; x++) {
                float cx = std::clamp(std::min((float)x + 1.0f, xb) - std::max((float)x, xa), 0.0f, 1.0f);
                if (cx > 0.0f) blend(x, y, rgb, a * cx * cy);
            }
        }
    }

    void round_rect(float x0, float y0, float x1, float y1, float r, RGB rgb, float a) {
        float xa = std::min(x0, x1), xb = std::max(x0, x1);
        float ya = std::min(y0, y1), yb = std::max(y0, y1);
        float cx = (xa + xb) * 0.5f, cy = (ya + yb) * 0.5f;
        float hw = (xb - xa) * 0.5f, hh = (yb - ya) * 0.5f;
        r = std::max(0.0f, std::min(r, std::min(hw, hh)));
        int px0 = std::max(0, (int)std::floor(xa));
        int px1 = std::min(w, (int)std::ceil(xb));
        int py0 = std::max(0, (int)std::floor(ya));
        int py1 = std::min(h, (int)std::ceil(yb));
        for (int y = py0; y < py1; y++) {
            for (int x = px0; x < px1; x++) {
                float dx = std::fabs((float)x + 0.5f - cx) - (hw - r);
                float dy = std::fabs((float)y + 0.5f - cy) - (hh - r);
                float mx = std::max(dx, 0.0f), my = std::max(dy, 0.0f);
                float d = std::sqrt(mx * mx + my * my) + std::min(std::max(dx, dy), 0.0f) - r;
                float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f) blend(x, y, rgb, a * cov);
            }
        }
    }

    void circle(float cx, float cy, float r, RGB rgb, float a) {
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

    void ring(float cx, float cy, float r, float thickness, RGB rgb, float a) {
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

    void line(float x0, float y0, float x1, float y1, float thickness, RGB rgb, float a) {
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

    void text(const std::string& t, float x, float baseline, float cap_h, float thickness, RGB rgb, float a) {
        draw_text_auto(px, w, h, t, x, baseline, cap_h, thickness, rgb, a);
    }
    void text_centered(const std::string& t, float cx, float baseline, float cap_h, float thickness,
                       RGB rgb, float a) {
        float wd = stroke_text_width(t, cap_h);
        text(t, cx - wd * 0.5f, baseline, cap_h, thickness, rgb, a);
    }

    Img to_image() {
        Img im;
        im.w = w;
        im.h = h;
        im.rgba = std::move(px);
        return im;
    }
};

// ---------------------------------------------------- painted panel parts ---
void screw(Canvas& c, float x, float y) {
    c.circle(x, y, 8.0f, {58, 60, 60}, 1.0f);
    c.circle(x, y, 6.0f, {176, 178, 176}, 1.0f);
    c.line(x - 4.0f, y - 2.0f, x + 4.0f, y + 2.0f, 2.0f, {70, 72, 72}, 1.0f);
}

void draw_lamp(Canvas& c, float cx, float cy, float r, RGB rgb, bool lit) {
    c.circle(cx, cy, r + 4.5f, {16, 17, 19}, 1.0f);
    c.ring(cx, cy, r + 2.5f, 2.5f, {92, 94, 95}, 1.0f);
    if (lit) {
        c.circle(cx, cy, r, rgb, 1.0f);
        c.circle(cx - r * 0.28f, cy - r * 0.28f, r * 0.32f, {255, 255, 255}, 0.45f);
    } else {
        RGB dim{(int)((float)rgb.r * 0.22f + 10.0f), (int)((float)rgb.g * 0.22f + 10.0f),
                (int)((float)rgb.b * 0.22f + 10.0f)};
        c.circle(cx, cy, r, dim, 1.0f);
    }
}

void draw_knob(Canvas& c, float cx, float cy, float r) {
    c.circle(cx, cy, r + 3.0f, {20, 21, 23}, 1.0f);
    c.circle(cx, cy, r, {34, 36, 38}, 1.0f);
    c.line(cx, cy, cx + r * 0.55f, cy - r * 0.55f, 3.0f, {220, 220, 214}, 1.0f);
}

void draw_recess(Canvas& c, float cx, float cy, float r_out, float r_in) {
    int px0 = std::max(0, (int)std::floor(cx - r_out - 2.0f));
    int px1 = std::min(c.w, (int)std::ceil(cx + r_out + 2.0f));
    int py0 = std::max(0, (int)std::floor(cy - r_out - 2.0f));
    int py1 = std::min(c.h, (int)std::ceil(cy + r_out + 2.0f));
    for (int y = py0; y < py1; y++) {
        for (int x = px0; x < px1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d <= r_out) {
                float t = std::clamp((d - r_in) / std::max(r_out - r_in, 1.0f), 0.0f, 1.0f);
                float base = 150.0f * (0.62f + 0.38f * t);
                float dir = (dx * 0.55f + dy * 0.83f) / r_out;
                float lift = dir * 26.0f * (1.0f - t * 0.45f);
                int v = (int)std::clamp(base + lift, 0.0f, 255.0f);
                int g = (int)std::min(255.0f, (float)v * 1.01f);
                float cov = std::clamp(r_out - d + 0.5f, 0.0f, 1.0f);
                RGB rgb{v, g, v};
                c.blend(x, y, rgb, cov);
            }
            if (d <= r_in) {
                float cov = std::clamp(r_in - d + 0.5f, 0.0f, 1.0f);
                c.blend(x, y, {15, 16, 18}, cov);
            }
        }
    }
    c.ring(cx, cy, r_out, 2.5f, {98, 100, 99}, 0.85f);
    c.ring(cx, cy, r_in, 2.0f, {64, 66, 66}, 0.85f);
}

void draw_strip(Canvas& c, float x0, float y0, float x1, float y1) {
    c.round_rect(x0, y0, x1, y1, 5.0f, {36, 38, 40}, 1.0f);
    c.rect(x0 + 3.0f, y0 + 2.0f, x1 - 3.0f, y0 + 4.0f, {92, 94, 96}, 0.8f);
    c.rect(x0 + 3.0f, y1 - 4.0f, x1 - 3.0f, y1 - 2.0f, {16, 17, 19}, 0.9f);
}

// ------------------------------------------------------------- textures -----
Img label_image(const std::string& text, const float text_color[3], const float bg_color[3], float bg_alpha,
                float font_scale, float width_m, float height_m) {
    const int w = 512;
    int h = (int)std::lround(512.0 * (double)height_m / (double)std::max(width_m, 1e-3f));
    h = std::clamp(h, 24, 512);
    Canvas c(w, h);
    RGB bg{(int)(std::clamp(bg_color[0], 0.0f, 1.0f) * 255.0f), (int)(std::clamp(bg_color[1], 0.0f, 1.0f) * 255.0f),
           (int)(std::clamp(bg_color[2], 0.0f, 1.0f) * 255.0f)};
    if (bg_alpha > 0.0f) c.rect(0.0f, 0.0f, (float)w, (float)h, bg, bg_alpha);
    RGB tc{(int)(std::clamp(text_color[0], 0.0f, 1.0f) * 255.0f),
           (int)(std::clamp(text_color[1], 0.0f, 1.0f) * 255.0f),
           (int)(std::clamp(text_color[2], 0.0f, 1.0f) * 255.0f)};
    float cap = (float)h * std::clamp(font_scale, 0.2f, 0.95f);
    float tw = stroke_text_width(text, cap);
    if (tw > (float)w * 0.92f) cap *= (float)w * 0.92f / tw;
    float thickness = std::max(cap * 0.11f, 1.5f);
    float baseline = (float)h * 0.5f + cap * 0.5f;
    c.text_centered(text, (float)w * 0.5f, baseline, cap, thickness, tc, 1.0f);
    return c.to_image();
}

Img radio_image() {
    Canvas c(512, 384);
    c.round_rect(0.0f, 0.0f, 512.0f, 384.0f, 14.0f, {36, 38, 42}, 1.0f);
    c.round_rect(4.0f, 4.0f, 508.0f, 380.0f, 12.0f, {58, 60, 64}, 0.0f);
    c.rect(8.0f, 8.0f, 504.0f, 11.0f, {86, 88, 92}, 0.8f);
    // Emergency call button.
    c.circle(68.0f, 66.0f, 40.0f, {120, 16, 14}, 1.0f);
    c.circle(68.0f, 66.0f, 35.0f, {206, 32, 26}, 1.0f);
    c.text_centered("SOS", 68.0f, 76.0f, 22.0f, 4.0f, {255, 255, 255}, 1.0f);
    c.text_centered("EMERGENCY", 68.0f, 126.0f, 9.0f, 1.8f, {238, 238, 232}, 1.0f);
    // Signal button.
    c.circle(160.0f, 62.0f, 28.0f, {150, 118, 16}, 1.0f);
    c.circle(160.0f, 62.0f, 24.0f, {236, 196, 34}, 1.0f);
    c.text_centered("SIG", 160.0f, 70.0f, 15.0f, 3.0f, {24, 24, 24}, 1.0f);
    // LCD screen.
    c.round_rect(206.0f, 26.0f, 486.0f, 150.0f, 6.0f, {12, 30, 74}, 1.0f);
    c.round_rect(210.0f, 30.0f, 482.0f, 146.0f, 4.0f, {18, 48, 112}, 1.0f);
    c.text("Network Rail", 224.0f, 74.0f, 22.0f, 3.5f, {150, 200, 255}, 1.0f);
    c.text("GSM-R  READY", 224.0f, 106.0f, 16.0f, 2.6f, {190, 220, 255}, 1.0f);
    c.text("Cell 4041  -72 dBm", 224.0f, 132.0f, 12.0f, 2.0f, {140, 180, 240}, 1.0f);
    // Keypad.
    const char* keys[4][4] = {{"1", "2", "3", "A"}, {"4", "5", "6", "B"}, {"7", "8", "9", "C"}, {"*", "0", "#", "D"}};
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            float x = 212.0f + (float)col * 68.0f;
            float y = 168.0f + (float)row * 48.0f;
            c.round_rect(x, y, x + 58.0f, y + 38.0f, 5.0f, {176, 178, 174}, 1.0f);
            c.round_rect(x + 2.0f, y + 2.0f, x + 56.0f, y + 36.0f, 4.0f, {208, 210, 204}, 1.0f);
            c.text_centered(keys[row][col], x + 29.0f, y + 28.0f, 18.0f, 3.0f, {26, 26, 26}, 1.0f);
        }
    }
    // Left side labels and speaker.
    c.text("GSM-R", 30.0f, 190.0f, 24.0f, 4.0f, {232, 232, 226}, 1.0f);
    c.text("CAB RADIO", 30.0f, 218.0f, 12.0f, 2.2f, {190, 192, 188}, 1.0f);
    c.circle(68.0f, 292.0f, 32.0f, {22, 24, 26}, 1.0f);
    c.ring(68.0f, 292.0f, 32.0f, 3.0f, {92, 94, 96}, 1.0f);
    for (int gy = -2; gy <= 2; gy++) {
        for (int gx = -2; gx <= 2; gx++) {
            if (gx * gx + gy * gy <= 5) {
                c.circle(68.0f + (float)gx * 10.0f, 292.0f + (float)gy * 10.0f, 2.6f, {110, 112, 114}, 0.9f);
            }
        }
    }
    return c.to_image();
}

Img cctv_image() {
    Canvas c(256, 320);
    c.round_rect(0.0f, 0.0f, 256.0f, 320.0f, 10.0f, {236, 236, 230}, 1.0f);
    c.round_rect(3.0f, 3.0f, 253.0f, 317.0f, 8.0f, {150, 152, 150}, 0.0f);
    c.rect(6.0f, 6.0f, 250.0f, 9.0f, {150, 152, 150}, 0.9f);
    c.rect(6.0f, 311.0f, 250.0f, 314.0f, {150, 152, 150}, 0.9f);
    c.rect(6.0f, 6.0f, 9.0f, 314.0f, {150, 152, 150}, 0.9f);
    c.rect(247.0f, 6.0f, 250.0f, 314.0f, {150, 152, 150}, 0.9f);
    c.text_centered("CCTV", 128.0f, 48.0f, 26.0f, 4.0f, {40, 40, 40}, 1.0f);
    c.text_centered("SURVEY", 128.0f, 76.0f, 17.0f, 2.8f, {40, 40, 40}, 1.0f);
    c.text_centered("MODE", 128.0f, 98.0f, 17.0f, 2.8f, {40, 40, 40}, 1.0f);
    c.ring(128.0f, 136.0f, 22.0f, 3.0f, {120, 122, 120}, 1.0f);
    c.text_centered("CCTV", 128.0f, 200.0f, 26.0f, 4.0f, {40, 40, 40}, 1.0f);
    c.text_centered("EVENT", 128.0f, 228.0f, 17.0f, 2.8f, {40, 40, 40}, 1.0f);
    c.ring(128.0f, 268.0f, 22.0f, 3.0f, {120, 122, 120}, 1.0f);
    return c.to_image();
}

Img plate_image(const std::string& name) {
    if (name == "radio") return radio_image();
    if (name == "cctv") return cctv_image();
    Canvas c(64, 64);
    c.rect(0.0f, 0.0f, 64.0f, 64.0f, {40, 42, 44}, 1.0f);
    return c.to_image();
}


// Painted HST instrument panel, 2300 x 460, port of Rust panel_image().
Img panel_image(const cabdata::Def& def) {
    const int w = 2300, h = 460;
    Canvas c(w, h);
    auto mx = [](float x) { return (x + 1.15f) * 1000.0f; };
    auto my = [](float y) { return (0.23f - y) * 1000.0f; };

    // Grey painted metal with a soft vertical gradient and fine grain.
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float t = (float)y / (float)h;
            float base = 154.0f - 14.0f * t;
            float n = (float)((((uint32_t)x * 73856093u) ^ ((uint32_t)y * 19349663u)) % 9u) - 4.0f;
            int vi = (int)std::clamp(base + n, 0.0f, 255.0f);
            size_t i = ((size_t)y * (size_t)w + (size_t)x) * 4;
            c.px[i] = (unsigned char)vi;
            c.px[i + 1] = (unsigned char)std::min(255.0f, (float)vi * 1.005f);
            c.px[i + 2] = (unsigned char)vi;
            c.px[i + 3] = 255;
        }
    }
    // Panel edge shadow and top highlight.
    c.rect(0.0f, 0.0f, (float)w, 4.0f, {196, 198, 196}, 0.8f);
    c.rect(0.0f, (float)h - 5.0f, (float)w, (float)h, {70, 72, 72}, 0.9f);
    c.rect(0.0f, 0.0f, 4.0f, (float)h, {80, 82, 82}, 0.8f);
    c.rect((float)w - 4.0f, 0.0f, (float)w, (float)h, {80, 82, 82}, 0.8f);

    // Section seams.
    for (float seam : {-0.30f, 0.02f, 0.62f}) {
        float x = mx(seam);
        c.rect(x - 2.0f, 0.0f, x + 1.0f, (float)h, {74, 76, 76}, 0.9f);
        c.rect(x + 1.0f, 0.0f, x + 3.0f, (float)h, {186, 188, 186}, 0.7f);
    }

    // Screws around the panel sections.
    const float screws[22][2] = {
        {-1.12f, 0.212f}, {-0.72f, 0.212f}, {-0.33f, 0.212f}, {-0.33f, -0.212f}, {-0.72f, -0.212f}, {-1.12f, -0.212f},
        {-0.27f, 0.212f}, {-0.27f, -0.212f}, {0.0f, 0.212f},   {0.0f, -0.212f},  {0.05f, 0.212f},  {0.32f, 0.212f},
        {0.59f, 0.212f},  {0.05f, -0.212f},  {0.32f, -0.212f}, {0.59f, -0.212f}, {0.65f, 0.212f},  {0.88f, 0.212f},
        {1.12f, 0.212f},  {0.65f, -0.212f},  {0.88f, -0.212f}, {1.12f, -0.212f}};
    for (const auto& sc : screws) screw(c, mx(sc[0]), my(sc[1]));

    // --- Left panel ---------------------------------------------------------
    // Black switch plate with two small toggles.
    c.round_rect(mx(-1.13f), my(0.205f), mx(-1.02f), my(0.145f), 4.0f, {30, 32, 34}, 1.0f);
    for (float tx : {-1.095f, -1.055f}) {
        c.circle(mx(tx), my(0.175f), 8.0f, {14, 15, 16}, 1.0f);
        c.line(mx(tx), my(0.175f), mx(tx) + 3.0f, my(0.175f) - 9.0f, 3.0f, {170, 172, 170}, 1.0f);
    }
    // Orange rotary switch.
    c.circle(mx(-1.075f), my(0.092f), 30.0f, {150, 70, 8}, 1.0f);
    c.circle(mx(-1.075f), my(0.092f), 26.0f, {232, 118, 18}, 1.0f);
    c.circle(mx(-1.075f), my(0.092f), 15.0f, {188, 88, 10}, 1.0f);
    c.line(mx(-1.075f), my(0.092f), mx(-1.075f) + 12.0f, my(0.092f) - 16.0f, 5.0f, {250, 240, 220}, 1.0f);

    // TPWS plate.
    c.round_rect(mx(-1.145f), my(0.02f), mx(-1.058f), my(-0.20f), 3.0f, {206, 206, 198}, 1.0f);
    c.rect(mx(-1.145f), my(0.02f), mx(-1.058f), my(0.018f), {90, 92, 92}, 0.9f);
    c.rect(mx(-1.145f), my(-0.198f), mx(-1.058f), my(-0.20f), {90, 92, 92}, 0.9f);
    float tpx = mx(-1.1015f);
    c.text_centered("BRAKE", tpx, my(0.002f), 7.0f, 1.6f, {30, 30, 30}, 1.0f);
    c.text_centered("DEMAND", tpx, my(-0.010f), 7.0f, 1.6f, {30, 30, 30}, 1.0f);
    draw_lamp(c, tpx, my(-0.032f), 9.0f, {215, 35, 28}, true);
    c.text_centered("TEMP", tpx, my(-0.055f), 6.0f, 1.4f, {30, 30, 30}, 1.0f);
    c.text_centered("ISOLATION", tpx, my(-0.066f), 6.0f, 1.4f, {30, 30, 30}, 1.0f);
    c.text_centered("FAULT", tpx, my(-0.077f), 6.0f, 1.4f, {30, 30, 30}, 1.0f);
    draw_lamp(c, tpx, my(-0.094f), 8.0f, {235, 170, 30}, true);
    c.text_centered("TRAIN STOP", tpx, my(-0.112f), 5.5f, 1.3f, {30, 30, 30}, 1.0f);
    c.text_centered("OVERRIDE", tpx, my(-0.122f), 5.5f, 1.3f, {30, 30, 30}, 1.0f);
    c.rect(tpx - 8.0f, my(-0.132f), tpx + 8.0f, my(-0.148f), {235, 170, 30}, 1.0f);
    c.text_centered("TPWS", tpx, my(-0.182f), 9.0f, 2.0f, {30, 30, 30}, 1.0f);

    // Reverser plate.
    c.round_rect(mx(-1.05f), my(-0.02f), mx(-0.90f), my(-0.18f), 3.0f, {20, 22, 24}, 1.0f);
    c.round_rect(mx(-1.05f), my(-0.02f), mx(-0.90f), my(-0.18f), 3.0f, {96, 98, 98}, 0.0f);
    c.rect(mx(-1.05f), my(-0.02f), mx(-0.90f), my(-0.022f), {110, 112, 112}, 0.9f);
    c.rect(mx(-1.05f), my(-0.178f), mx(-0.90f), my(-0.18f), {110, 112, 112}, 0.9f);
    c.text_centered("FWD", mx(-0.975f), my(-0.040f), 8.0f, 1.8f, {238, 238, 232}, 1.0f);
    c.text_centered("REV", mx(-0.975f), my(-0.168f), 8.0f, 1.8f, {238, 238, 232}, 1.0f);
    c.text_centered("OFF", mx(-1.030f), my(-0.108f), 7.0f, 1.6f, {238, 238, 232}, 1.0f);
    c.text_centered("ENG", mx(-0.925f), my(-0.098f), 6.5f, 1.5f, {238, 238, 232}, 1.0f);
    c.text_centered("ONLY", mx(-0.925f), my(-0.110f), 6.5f, 1.5f, {238, 238, 232}, 1.0f);
    c.line(mx(-0.975f), my(-0.055f), mx(-0.975f), my(-0.150f), 5.0f, {64, 66, 68}, 1.0f);
    for (float ty : {-0.055f, -0.085f, -0.115f, -0.150f}) {
        c.line(mx(-0.975f) - 7.0f, my(ty), mx(-0.975f) + 7.0f, my(ty), 2.0f, {150, 152, 150}, 0.9f);
    }

    // Indicator strips.
    draw_strip(c, mx(-0.89f), my(-0.065f), mx(-0.36f), my(-0.125f));
    draw_strip(c, mx(-0.89f), my(-0.130f), mx(-0.36f), my(-0.190f));
    struct StripEntry {
        float lx;
        RGB rgb;
        bool lit;
        const char* label;
    };
    const StripEntry strip1[6] = {{-0.845f, {215, 35, 28}, false, "OFF"},
                                  {-0.760f, {235, 170, 30}, false, "TRAIN SUPPLY"},
                                  {-0.675f, {232, 232, 224}, true, "ON"},
                                  {-0.590f, {40, 110, 220}, true, "LED TEST"},
                                  {-0.505f, {205, 208, 204}, true, "GENERAL FAULT"},
                                  {-0.420f, {215, 35, 28}, true, "WINDSCREEN WASH"}};
    for (const auto& e : strip1) {
        float r = (e.lx == -0.505f) ? 19.0f : 15.0f;
        draw_lamp(c, mx(e.lx), my(-0.090f), r, e.rgb, e.lit);
        c.text_centered(e.label, mx(e.lx), my(-0.125f) + 10.0f, 6.0f, 1.3f, {228, 228, 220}, 1.0f);
    }
    const StripEntry strip2[6] = {{-0.845f, {30, 190, 80}, false, "OFF"},
                                  {-0.760f, {232, 232, 224}, true, "OFF"},
                                  {-0.675f, {215, 35, 28}, true, "ON"},
                                  {-0.590f, {215, 35, 28}, true, "FIRE ALARM TEST"},
                                  {-0.505f, {215, 35, 28}, false, "AWS"},
                                  {-0.420f, {215, 35, 28}, true, "WIPER"}};
    for (const auto& e : strip2) {
        draw_lamp(c, mx(e.lx), my(-0.155f), 15.0f, e.rgb, e.lit);
        c.text_centered(e.label, mx(e.lx), my(-0.190f) + 10.0f, 6.0f, 1.3f, {228, 228, 220}, 1.0f);
    }

    // --- Centre panel -------------------------------------------------------
    c.rect(mx(-0.30f), my(0.23f), mx(0.02f), my(-0.23f), {124, 126, 124}, 1.0f);
    c.rect(mx(-0.30f), my(0.23f), mx(-0.292f), my(-0.23f), {86, 88, 88}, 0.9f);
    c.rect(mx(0.012f), my(0.23f), mx(0.02f), my(-0.23f), {86, 88, 88}, 0.9f);
    // Clipboard with a printed timetable.
    c.round_rect(mx(-0.20f), my(0.18f), mx(-0.02f), my(-0.17f), 5.0f, {104, 80, 52}, 1.0f);
    c.round_rect(mx(-0.20f), my(0.18f), mx(-0.02f), my(-0.17f), 5.0f, {60, 46, 30}, 0.0f);
    c.round_rect(mx(-0.135f), my(0.20f), mx(-0.085f), my(0.155f), 4.0f, {186, 188, 184}, 1.0f);
    c.rect(mx(-0.125f), my(0.175f), mx(-0.095f), my(0.165f), {120, 122, 120}, 1.0f);
    c.rect(mx(-0.19f), my(0.15f), mx(-0.03f), my(-0.16f), {238, 236, 228}, 1.0f);
    c.text("DEPARTURES", mx(-0.178f), my(0.128f), 9.0f, 1.8f, {50, 50, 50}, 1.0f);
    c.line(mx(-0.18f), my(0.120f), mx(-0.04f), my(0.120f), 1.5f, {80, 80, 80}, 1.0f);
    const char* rows[12][2] = {{"07:42", "PADDINGTON"}, {"08:15", "READING"},    {"08:48", "SWINDON"},
                               {"09:12", "BATH SPA"},    {"09:30", "BRISTOL TM"}, {"10:05", "NEWPORT"},
                               {"10:35", "CARDIFF"},     {"11:10", "SWANSEA"},    {"11:55", "BRIDGEND"},
                               {"12:20", "PORT TALBOT"}, {"12:45", "NEATH"},      {"13:05", "SWANSEA"}};
    for (int i = 0; i < 12; i++) {
        float base = my(0.102f - (float)i * 0.0215f);
        c.text(rows[i][0], mx(-0.178f), base, 6.0f, 1.3f, {55, 55, 55}, 1.0f);
        c.text(rows[i][1], mx(-0.132f), base, 6.0f, 1.3f, {55, 55, 55}, 1.0f);
    }
    // Speaker grille and vent.
    c.circle(mx(-0.255f), my(-0.10f), 27.0f, {34, 36, 38}, 1.0f);
    c.ring(mx(-0.255f), my(-0.10f), 27.0f, 2.5f, {92, 94, 94}, 1.0f);
    for (int gy = -2; gy <= 2; gy++) {
        for (int gx = -2; gx <= 2; gx++) {
            if (gx * gx + gy * gy <= 5) {
                c.circle(mx(-0.255f) + (float)gx * 8.0f, my(-0.10f) + (float)gy * 8.0f, 2.2f, {120, 122, 122}, 0.9f);
            }
        }
    }
    c.circle(mx(-0.255f), my(0.12f), 21.0f, {44, 46, 48}, 1.0f);
    c.ring(mx(-0.255f), my(0.12f), 21.0f, 3.0f, {110, 112, 112}, 1.0f);
    for (int k = -1; k <= 1; k++) {
        c.line(mx(-0.255f) - 13.0f, my(0.12f) + (float)k * 8.0f, mx(-0.255f) + 13.0f, my(0.12f) + (float)k * 8.0f, 2.5f,
               {92, 94, 94}, 0.9f);
    }

    // --- Right panel --------------------------------------------------------
    // MAX SPEED plate.
    c.round_rect(mx(0.05f), my(0.215f), mx(0.36f), my(0.183f), 3.0f, {22, 24, 26}, 1.0f);
    c.round_rect(mx(0.05f), my(0.215f), mx(0.36f), my(0.183f), 3.0f, {110, 112, 112}, 0.0f);
    c.rect(mx(0.05f), my(0.215f), mx(0.36f), my(0.213f), {120, 122, 122}, 0.9f);
    c.rect(mx(0.05f), my(0.185f), mx(0.36f), my(0.183f), {120, 122, 122}, 0.9f);
    c.text_centered("MAX SPEED 125 MPH", mx(0.205f), my(0.192f), 13.0f, 2.6f, {238, 238, 232}, 1.0f);

    // Clock.
    c.round_rect(mx(0.50f), my(0.195f), mx(0.60f), my(0.125f), 6.0f, {8, 10, 14}, 1.0f);
    c.round_rect(mx(0.50f), my(0.195f), mx(0.60f), my(0.125f), 6.0f, {70, 72, 74}, 0.0f);
    c.rect(mx(0.50f), my(0.195f), mx(0.60f), my(0.193f), {70, 72, 74}, 0.9f);
    c.rect(mx(0.50f), my(0.127f), mx(0.60f), my(0.125f), {70, 72, 74}, 0.9f);
    c.text_centered("11:59", mx(0.55f), my(0.147f), 23.0f, 4.0f, {96, 176, 255}, 1.0f);

    // Engine lamp strips.
    draw_strip(c, mx(0.05f), my(-0.065f), mx(0.42f), my(-0.125f));
    draw_strip(c, mx(0.05f), my(-0.130f), mx(0.42f), my(-0.190f));
    const StripEntry eng1[4] = {{0.09f, {215, 35, 28}, true, "ENGINE STOP/START"},
                                {0.17f, {235, 170, 30}, true, "ENGINE STOP"},
                                {0.25f, {0, 0, 0}, false, "DRIVE"},
                                {0.33f, {0, 0, 0}, false, "GAUGE"}};
    for (const auto& e : eng1) {
        if (std::strcmp(e.label, "DRIVE") == 0 || std::strcmp(e.label, "GAUGE") == 0) {
            draw_knob(c, mx(e.lx), my(-0.090f), 15.0f);
        } else {
            draw_lamp(c, mx(e.lx), my(-0.090f), 15.0f, e.rgb, e.lit);
        }
        c.text_centered(e.label, mx(e.lx), my(-0.125f) + 10.0f, 5.5f, 1.2f, {228, 228, 220}, 1.0f);
    }
    const StripEntry eng2[4] = {{0.09f, {215, 35, 28}, true, "WHEELSLIP"},
                                {0.17f, {232, 232, 224}, true, "ENGINE START"},
                                {0.25f, {235, 170, 30}, true, "ON-SLOW"},
                                {0.33f, {215, 35, 28}, true, "SPEED-OFF"}};
    for (const auto& e : eng2) {
        draw_lamp(c, mx(e.lx), my(-0.155f), 15.0f, e.rgb, e.lit);
        c.text_centered(e.label, mx(e.lx), my(-0.190f) + 10.0f, 5.5f, 1.2f, {228, 228, 220}, 1.0f);
    }

    // Brake test plate.
    c.round_rect(mx(0.43f), my(-0.04f), mx(0.50f), my(-0.17f), 3.0f, {160, 162, 160}, 1.0f);
    c.rect(mx(0.43f), my(-0.04f), mx(0.50f), my(-0.042f), {96, 98, 98}, 0.9f);
    c.rect(mx(0.43f), my(-0.168f), mx(0.50f), my(-0.17f), {96, 98, 98}, 0.9f);
    c.text_centered("BRAKE", mx(0.465f), my(-0.058f), 7.0f, 1.6f, {30, 30, 30}, 1.0f);
    c.text_centered("TEST", mx(0.465f), my(-0.070f), 7.0f, 1.6f, {30, 30, 30}, 1.0f);
    c.text_centered("OFF", mx(0.445f), my(-0.150f), 6.0f, 1.3f, {30, 30, 30}, 1.0f);
    c.text_centered("ON", mx(0.488f), my(-0.150f), 6.0f, 1.3f, {30, 30, 30}, 1.0f);

    // TPWS brake demand warning plate.
    c.round_rect(mx(0.47f), my(0.115f), mx(0.60f), my(0.045f), 3.0f, {238, 236, 228}, 1.0f);
    c.round_rect(mx(0.47f), my(0.115f), mx(0.60f), my(0.045f), 3.0f, {190, 30, 28}, 0.0f);
    c.rect(mx(0.47f), my(0.115f), mx(0.60f), my(0.112f), {190, 30, 28}, 1.0f);
    c.rect(mx(0.47f), my(0.048f), mx(0.60f), my(0.045f), {190, 30, 28}, 1.0f);
    c.rect(mx(0.47f), my(0.115f), mx(0.473f), my(0.045f), {190, 30, 28}, 1.0f);
    c.rect(mx(0.597f), my(0.115f), mx(0.60f), my(0.045f), {190, 30, 28}, 1.0f);
    const char* tpws_lines[6] = {"CHECK THE TPWS", "BRAKE DEMAND", "LIGHT", "IF BRAKE DEMAND", "LIGHT IS", "ILLUMINATED"};
    for (int i = 0; i < 6; i++) {
        c.text_centered(tpws_lines[i], mx(0.535f), my(0.100f - (float)i * 0.0105f), 5.5f, 1.2f, {190, 30, 28}, 1.0f);
    }

    // --- Right extension ----------------------------------------------------
    // Number plate.
    c.round_rect(mx(0.72f), my(0.19f), mx(0.86f), my(0.14f), 3.0f, {232, 232, 226}, 1.0f);
    c.rect(mx(0.72f), my(0.19f), mx(0.86f), my(0.188f), {50, 50, 50}, 0.9f);
    c.rect(mx(0.72f), my(0.142f), mx(0.86f), my(0.14f), {50, 50, 50}, 0.9f);
    c.rect(mx(0.72f), my(0.19f), mx(0.722f), my(0.14f), {50, 50, 50}, 0.9f);
    c.rect(mx(0.858f), my(0.19f), mx(0.86f), my(0.14f), {50, 50, 50}, 0.9f);
    c.text_centered("43159", mx(0.79f), my(0.152f), 27.0f, 5.0f, {18, 18, 18}, 1.0f);
    // Handset cradle.
    c.round_rect(mx(0.895f), my(0.13f), mx(0.965f), my(-0.09f), 6.0f, {26, 28, 30}, 1.0f);
    c.round_rect(mx(0.905f), my(0.12f), mx(0.955f), my(-0.08f), 4.0f, {44, 46, 50}, 1.0f);
    // Key switch and white button.
    c.circle(mx(1.06f), my(0.14f), 18.0f, {86, 88, 88}, 1.0f);
    c.circle(mx(1.06f), my(0.14f), 14.0f, {176, 178, 176}, 1.0f);
    c.line(mx(1.06f), my(0.14f), mx(1.06f) + 6.0f, my(0.14f) - 8.0f, 3.0f, {50, 52, 54}, 1.0f);
    c.circle(mx(1.06f), my(0.06f), 16.0f, {110, 112, 112}, 1.0f);
    c.circle(mx(1.06f), my(0.06f), 12.0f, {236, 236, 230}, 1.0f);

    // Dial recesses sit above the panel paint.
    for (int i = 0; i < def.dial_count; i++) {
        const cabdata::Dial& d = def.dials[i];
        if (d.panel) {
            float r = d.radius * 1000.0f;
            draw_recess(c, mx(d.panel_pos[0]), my(d.panel_pos[1]), r * 1.32f, r * 1.02f);
        }
    }
    return c.to_image();
}


// Painted instrument panel for the four generic cabs (class66, class158,
// class390, class08). Rust draws their main instrument panel as a plain
// panel_dark box; this paints the same kind of panel texture as the HST
// panel_image(): painted metal with a gradient and grain, edge shadow and
// highlight, section seams, screws, dial recesses, lamp bezels, a vent grille,
// the maximum speed bar and a printed cab card, all in the cab's own main
// panel coordinates at 1000 px per metre. front_z is the panel front face.
Img generic_panel_image(const cabdata::Def& def, float cy, float W, float H, float front_z, RGB base,
                        const std::string& title, const std::string& max_mph) {
    const int w = std::max(64, (int)std::lround(W * 1000.0f));
    const int h = std::max(64, (int)std::lround(H * 1000.0f));
    Canvas c(w, h);
    auto mx = [&](float x) { return (x + W * 0.5f) * 1000.0f; };
    auto my = [&](float y) { return ((cy + H * 0.5f) - y) * 1000.0f; };

    // Painted metal with a soft vertical gradient and fine grain.
    for (int y = 0; y < h; y++) {
        float k = 1.0f - 0.10f * ((float)y / (float)h);
        for (int x = 0; x < w; x++) {
            int n = (int)(((unsigned)x * 73856093u ^ (unsigned)y * 19349663u) % 9u) - 4;
            int i = (y * w + x) * 4;
            c.px[i] = (unsigned char)std::clamp((int)((float)base.r * k) + n, 0, 255);
            c.px[i + 1] = (unsigned char)std::clamp((int)((float)base.g * k) + n, 0, 255);
            c.px[i + 2] = (unsigned char)std::clamp((int)((float)base.b * k) + n, 0, 255);
            c.px[i + 3] = 255;
        }
    }
    // Panel edge highlight and shadow.
    c.rect(0.0f, 0.0f, (float)w, 4.0f, {210, 212, 208}, 0.75f);
    c.rect(0.0f, (float)h - 5.0f, (float)w, (float)h, {46, 48, 48}, 0.9f);
    c.rect(0.0f, 0.0f, 4.0f, (float)h, {58, 60, 60}, 0.8f);
    c.rect((float)w - 4.0f, 0.0f, (float)w, (float)h, {58, 60, 60}, 0.8f);

    // Gauge cluster edge (dials and lamps) and the button/knob field.
    float gauge_xmax = -W * 0.5f + 0.06f;
    for (int i = 0; i < def.dial_count; i++) {
        const cabdata::Dial& d = def.dials[i];
        if (!d.panel) gauge_xmax = std::max(gauge_xmax, d.panel_pos[0] + d.radius + 0.02f);
    }
    for (int i = 0; i < def.lamp_count; i++) {
        const cabdata::Lamp& lp = def.lamps[i];
        if (!lp.panel) gauge_xmax = std::max(gauge_xmax, lp.panel_pos[0] + lp.radius + 0.02f);
    }
    float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
    for (int i = 0; i < def.part_count; i++) {
        const cabdata::Part& pt = def.parts[i];
        if (std::strcmp(pt.mesh, "cylinder") != 0) continue;
        if (pt.radius <= 0.0f || pt.radius > 0.03f) continue;
        if (std::fabs(pt.pos[2] - (front_z - 0.01f)) > 0.035f) continue;
        if (pt.pos[0] < gauge_xmax) continue;
        bx0 = std::min(bx0, pt.pos[0] - pt.radius);
        bx1 = std::max(bx1, pt.pos[0] + pt.radius);
        by0 = std::min(by0, pt.pos[1] - pt.radius);
        by1 = std::max(by1, pt.pos[1] + pt.radius);
    }
    if (bx1 < bx0) {
        bx0 = 0.22f;
        bx1 = 0.90f;
        by0 = cy - 0.07f;
        by1 = cy + 0.05f;
    }

    // Section seams: one strip between the gauges and the centre card, one
    // between the centre card and the button field.
    const float sx_a = gauge_xmax + 0.035f;
    const float sx_b = sx_a + 0.050f;
    for (float sx : {sx_a, sx_b}) {
        c.rect(mx(sx) - 2.0f, 0.0f, mx(sx) + 1.0f, (float)h, {66, 68, 68}, 0.85f);
        c.rect(mx(sx) + 1.0f, 0.0f, mx(sx) + 3.0f, (float)h, {200, 202, 198}, 0.6f);
    }

    // Screws along the top and bottom edges.
    for (int k = 0; k <= 8; k++) {
        float sx = -W * 0.5f + 0.085f + (W - 0.17f) * (float)k / 8.0f;
        screw(c, mx(sx), my(cy + H * 0.5f - 0.030f));
        screw(c, mx(sx), my(cy - H * 0.5f + 0.030f));
    }

    // Dial recesses.
    for (int i = 0; i < def.dial_count; i++) {
        const cabdata::Dial& d = def.dials[i];
        if (d.panel) continue;
        float r = d.radius * 1000.0f;
        draw_recess(c, mx(d.panel_pos[0]), my(d.panel_pos[1]), r * 1.32f, r * 1.02f);
    }

    // Lamp bezels with printed captions where the panel face has room for
    // them (class158, class390 and class08 carry the lamp row on the hood
    // above the panel face, so nothing is painted there).
    static const char* LAMP_CAPTION[4] = {"POWER", "CAUTION", "FAULT", "AWS"};
    for (int i = 0; i < def.lamp_count; i++) {
        const cabdata::Lamp& lp = def.lamps[i];
        if (lp.panel) continue;
        float lx = mx(lp.panel_pos[0]);
        float ly = my(lp.panel_pos[1]);
        float lr = lp.radius * 1000.0f;
        float ring_r = lr + 10.0f;
        if (ly - ring_r < 8.0f || lx - ring_r < 8.0f || lx + ring_r > (float)w - 8.0f) continue;
        c.ring(lx, ly, ring_r, 2.5f, {40, 42, 44}, 0.9f);
        c.ring(lx, ly, lr + 7.0f, 1.5f, {212, 214, 208}, 0.5f);
        // Caption below the lamp, only if it stays inside the panel and clear
        // of the dial recesses.
        std::string cap = LAMP_CAPTION[std::clamp(lp.kind, 0, 3)];
        const float ccap = 10.0f;
        float tw = stroke_text_width(cap, ccap);
        float base_y = ly + ring_r + 14.0f;
        if (base_y + 2.0f > (float)h - 10.0f) continue;
        bool clear = true;
        for (int k = 0; k < def.dial_count; k++) {
            const cabdata::Dial& d = def.dials[k];
            if (d.panel) continue;
            float dcx = mx(d.panel_pos[0]);
            float dcy = my(d.panel_pos[1]);
            float near_x = std::clamp(dcx, lx - tw * 0.5f, lx + tw * 0.5f);
            float dx = near_x - dcx;
            float dy = (base_y - ccap * 0.5f) - dcy;
            float rr = d.radius * 1000.0f * 1.32f + 6.0f;
            if (dx * dx + dy * dy < rr * rr) clear = false;
        }
        if (!clear) continue;
        c.text(cap, lx - tw * 0.5f, base_y, ccap, 1.6f, {36, 40, 44}, 0.92f);
    }

    // Vent grille in the strip right of the button field.
    float vx0 = bx1 + 0.035f;
    float vx1 = W * 0.5f - 0.035f;
    if (vx1 - vx0 >= 0.035f) {
        int cols = std::max(1, (int)((vx1 - vx0) / 0.045f));
        float sw = (vx1 - vx0) / (float)cols;
        for (int r = 0; r < 6; r++) {
            float vy = cy - 0.090f + 0.026f * (float)r;
            if (vy + 0.008f > cy + H * 0.5f - 0.040f || vy - 0.008f < cy - H * 0.5f + 0.045f) continue;
            for (int col = 0; col < cols; col++) {
                float x0 = vx0 + sw * (float)col + 0.005f;
                float x1 = vx0 + sw * (float)(col + 1) - 0.005f;
                if (x1 - x0 < 0.012f) continue;
                c.round_rect(mx(x0), my(vy + 0.005f), mx(x1), my(vy - 0.005f), 2.0f, {40, 42, 44}, 0.95f);
                c.rect(mx(x0), my(vy - 0.0065f), mx(x1), my(vy - 0.0085f), {212, 214, 208}, 0.45f);
            }
        }
    }

    // Maximum speed bar above the button field.
    const float bar_y1 = by1 + 0.028f;
    float bar_y0 = by1 + 0.064f;
    float bar_top = cy + H * 0.5f - 0.012f;
    if (bar_y0 > bar_top) bar_y0 = bar_top;
    const float bar_x0 = std::max(bx0 - 0.020f, sx_b + 0.015f);
    const float bar_x1 = std::min(bx1 + 0.020f, W * 0.5f - 0.030f);
    if (bar_x1 - bar_x0 >= 0.20f && bar_y0 - bar_y1 >= 0.018f) {
        c.round_rect(mx(bar_x0), my(bar_y0), mx(bar_x1), my(bar_y1), 5.0f, {80, 84, 86}, 1.0f);
        c.rect(mx(bar_x0) + 4.0f, my(bar_y0) + 2.0f, mx(bar_x1) - 4.0f, my(bar_y0) + 4.0f, {156, 160, 160}, 0.7f);
        std::string bar = "MAX SPEED " + max_mph + " MPH";
        float cap = std::min(20.0f, (bar_y0 - bar_y1) * 1000.0f * 0.56f);
        float tw = stroke_text_width(bar, cap);
        float maxw = (bar_x1 - bar_x0) * 1000.0f - 22.0f;
        if (tw > maxw) {
            cap *= maxw / tw;
            tw = maxw;
        }
        c.text(bar, mx((bar_x0 + bar_x1) * 0.5f) - tw * 0.5f, my((bar_y0 + bar_y1) * 0.5f) + cap * 0.5f, cap,
               std::max(cap * 0.12f, 2.0f), {240, 240, 232}, 1.0f);
    }

    // Printed cab card between the gauge cluster and the button field.
    const float cx0 = sx_b + 0.022f;
    const float cx1 = bx0 - 0.040f;
    if (cx1 - cx0 >= 0.13f) {
        float half_h = 0.080f;
        float y0 = cy - half_h;
        float y1 = cy + half_h;
        if (y1 > cy + H * 0.5f - 0.040f) {
            y1 = cy + H * 0.5f - 0.040f;
            y0 = y1 - 2.0f * half_h;
        }
        if (y0 < cy - H * 0.5f + 0.045f) y0 = cy - H * 0.5f + 0.045f;
        c.round_rect(mx(cx0), my(y1), mx(cx1), my(y0), 5.0f, {206, 204, 192}, 1.0f);
        c.round_rect(mx(cx0) + 3.0f, my(y1) + 3.0f, mx(cx1) - 3.0f, my(y0) - 3.0f, 3.0f, {236, 234, 222}, 1.0f);
        c.rect(mx(cx0) + 3.0f, my(y1) + 3.0f, mx(cx1) - 3.0f, my(y1) + 25.0f, {52, 58, 64}, 1.0f);
        float tcap = std::min(15.0f, (cx1 - cx0) * 1000.0f * 0.16f);
        float ttw = stroke_text_width(title, tcap);
        float tmax = (cx1 - cx0) * 1000.0f - 20.0f;
        if (ttw > tmax) {
            tcap *= tmax / ttw;
            ttw = tmax;
        }
        c.text(title, mx((cx0 + cx1) * 0.5f) - ttw * 0.5f, my(y1) + 20.0f, tcap, std::max(tcap * 0.12f, 1.8f), {244, 242, 232}, 1.0f);
        float ty = my(y1) + 50.0f;
        for (int i = 0; i < def.lever_count; i++) {
            std::string k = def.levers[i].key ? def.levers[i].key : "";
            for (char& ch : k) ch = (char)std::toupper((unsigned char)ch);
            float tw = stroke_text_width(k, 13.0f);
            float kmax = (cx1 - cx0) * 1000.0f - 26.0f;
            float kc = 13.0f;
            if (tw > kmax) {
                kc *= kmax / tw;
                tw = kmax;
            }
            c.text(k, mx(cx0) + 13.0f, ty, kc, 2.0f, {34, 38, 44}, 0.95f);
            c.rect(mx(cx0) + 13.0f, ty + 8.0f, mx(cx1) - 13.0f, ty + 9.5f, {128, 130, 126}, 0.55f);
            ty += 30.0f;
        }
    }
    return c.to_image();
}


// ------------------------------------------------------------ mesh helpers ---
// Rotation helpers in radians (Rust Quat::from_rotation_* takes radians).
Basis rrx(float rad) { return rot_x(rad * 57.29577951308232f); }

float near_z(float x, float y, float fallback) {
    float z = hst_nose_surface_z(x, y);
    return z < 0.0f ? fallback : z;
}

// Connected triangle mesh with Bevy-style compute_normals (area-weighted
// vertex normal accumulation), placed by B and t, winding fixed for Godot.
void emit_mesh(MeshBuilder& mb, int m, const std::vector<V3>& pos, const std::vector<uint32_t>& idx, const Basis& B,
               const V3& t) {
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
        mb.tri_n(m, t + B.apply(pos[a]), t + B.apply(pos[b]), t + B.apply(pos[c]), B.apply(acc[a]), B.apply(acc[b]),
                 B.apply(acc[c]));
    }
}

// Rust quad_mesh(w, h): XY plane facing -Z, +X right, +Y up, u left to right,
// v from top to bottom, placed at pos with basis B.
void emit_quad_uv(MeshBuilder& mb, int m, const V3& pos, const Basis& B, float w, float h) {
    float hw = w * 0.5f, hh = h * 0.5f;
    const V3 lp[4] = {V3(-hw, -hh, 0), V3(hw, -hh, 0), V3(hw, hh, 0), V3(-hw, hh, 0)};
    const float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    V3 wp[4], wn[4];
    const V3 ln(0, 0, -1);
    for (int k = 0; k < 4; k++) {
        wp[k] = pos + B.apply(lp[k]);
        wn[k] = B.apply(ln);
    }
    mb.quad_uv(m, wp[0], wp[1], wp[2], wp[3], wn[0], wn[1], wn[2], wn[3], uv[0], uv[1], uv[2], uv[3], uv[4], uv[5],
               uv[6], uv[7]);
}

// Upright cylinder (Bevy Cylinder::new(radius, height)) placed at pos with B.
void emit_cyl(MeshBuilder& mb, int m, float radius, float height, float r2, const V3& pos, const Basis& B) {
    MeshBuilder tmp;
    int tm = tmp.mat("c", 0.5f, 0.5f, 0.5f, 0.0f, 0.5f);
    tmp.cyl(V3(), radius, height, tm, 1, 16, r2);
    mb.add_override(tmp, m, B, pos);
}

void emit_sphere(MeshBuilder& mb, int m, float radius, const V3& pos, const Basis& B) {
    MeshBuilder tmp;
    int tm = tmp.mat("c", 0.5f, 0.5f, 0.5f, 0.0f, 0.5f);
    tmp.sphere(V3(), radius, tm, 16);
    mb.add_override(tmp, m, B, pos);
}

// Rust needle_mesh + extrude_polygon_mesh: flat tapered needle in the XY
// plane, hub at the origin, tip at +Y.
void emit_needle(MeshBuilder& mb, int m, float length, float width, float thickness) {
    float hw = width * 0.5f;
    float tail = -length * 0.16f;
    const float pts[6][2] = {{-hw * 0.45f, tail}, {hw * 0.45f, tail},  {hw, 0.0f},
                             {hw * 0.16f, length}, {-hw * 0.16f, length}, {-hw, 0.0f}};
    const int n = 6;
    float zf = thickness * 0.5f, zb = -thickness * 0.5f;
    for (int i = 1; i < n - 1; i++) {
        mb.tri_flat(m, V3(pts[0][0], pts[0][1], zf), V3(pts[i][0], pts[i][1], zf), V3(pts[i + 1][0], pts[i + 1][1], zf),
                    V3(0, 0, 1));
        mb.tri_flat(m, V3(pts[0][0], pts[0][1], zb), V3(pts[i + 1][0], pts[i + 1][1], zb),
                    V3(pts[i][0], pts[i][1], zb), V3(0, 0, -1));
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float x0 = pts[i][0], y0 = pts[i][1], x1 = pts[j][0], y1 = pts[j][1];
        float dx = x1 - x0, dy = y1 - y0;
        float len = std::max(std::sqrt(dx * dx + dy * dy), 1e-6f);
        float nx = dy / len, ny = -dx / len;
        mb.quad_flat(m, V3(x0, y0, zf), V3(x1, y1, zf), V3(x1, y1, zb), V3(x0, y0, zb), V3(nx, ny, 0));
    }
}

// Rust torus_arc_mesh: torus arc around +Y in the XY plane, centred at origin.
void torus_arc_positions(float radius, float tube, float arc_deg, int segments, std::vector<V3>& pos,
                         std::vector<uint32_t>& idx) {
    float arc = arc_deg * 3.14159265358979323846f / 180.0f;
    const int tube_segs = 10;
    for (int i = 0; i <= segments; i++) {
        float theta = -arc * 0.5f + arc * (float)i / (float)segments;
        float st = std::sin(theta), ct = std::cos(theta);
        for (int j = 0; j <= tube_segs; j++) {
            float phi = 6.283185307179586f * (float)j / (float)tube_segs;
            float sp = std::sin(phi), cp = std::cos(phi);
            float rr = radius + tube * cp;
            pos.push_back(V3(rr * st, rr * ct, tube * sp));
        }
    }
    int row = tube_segs + 1;
    for (int i = 0; i < segments; i++) {
        for (int j = 0; j < tube_segs; j++) {
            uint32_t a = (uint32_t)(i * row + j), b = (uint32_t)(i * row + j + 1);
            uint32_t c = (uint32_t)((i + 1) * row + j), d = (uint32_t)((i + 1) * row + j + 1);
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
}

// Rust rounded_polygon: tangent arcs at each corner of a 2D polygon.
std::vector<std::pair<float, float>> rounded_polygon(const std::vector<std::pair<float, float>>& verts, float r,
                                                     int segs) {
    const float PI = 3.14159265358979323846f, TAU = 6.28318530717958647692f;
    int n = (int)verts.size();
    std::vector<std::pair<float, float>> out;
    for (int i = 0; i < n; i++) {
        auto v = verts[i];
        auto p = verts[(i + n - 1) % n];
        auto q = verts[(i + 1) % n];
        float ul = std::max(std::sqrt((p.first - v.first) * (p.first - v.first) + (p.second - v.second) * (p.second - v.second)), 1e-6f);
        float wl = std::max(std::sqrt((q.first - v.first) * (q.first - v.first) + (q.second - v.second) * (q.second - v.second)), 1e-6f);
        float ux = (p.first - v.first) / ul, uy = (p.second - v.second) / ul;
        float wx = (q.first - v.first) / wl, wy = (q.second - v.second) / wl;
        float dot = std::clamp(ux * wx + uy * wy, -1.0f, 1.0f);
        float theta = std::acos(dot);
        float half = std::max(theta * 0.5f, 1e-3f);
        float d = r / std::tan(half);
        float t1x = v.first + ux * d, t1y = v.second + uy * d;
        float t2x = v.first + wx * d, t2y = v.second + wy * d;
        float bl = std::max(std::sqrt((ux + wx) * (ux + wx) + (uy + wy) * (uy + wy)), 1e-6f);
        float bisx = (ux + wx) / bl, bisy = (uy + wy) / bl;
        float cdist = r / std::sin(half);
        float cx = v.first + bisx * cdist, cy = v.second + bisy * cdist;
        float a1 = std::atan2(t1y - cy, t1x - cx);
        float a2 = std::atan2(t2y - cy, t2x - cx);
        float da = a2 - a1;
        while (da > PI) da -= TAU;
        while (da < -PI) da += TAU;
        for (int k = 0; k <= segs; k++) {
            float a = a1 + da * (float)k / (float)segs;
            out.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
        }
    }
    return out;
}

// Rust windscreen_mesh / windscreen_frame_mesh / a_pillar_mesh / header_mesh /
// dash_top_mesh / side_window_mesh: build positions and indices only; the
// normals come from emit_mesh (Bevy compute_normals).
void windscreen_positions(std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    auto boundary = rounded_polygon({{-0.97f, 2.79f}, {0.97f, 2.79f}, {0.87f, 3.60f}, {-0.87f, 3.60f}}, 0.14f, 6);
    int n = (int)boundary.size();
    float cy = 3.195f, offset = -0.035f;
    for (auto& b : boundary) pos.push_back(V3(b.first, b.second, near_z(b.first, b.second, 7.3f) + offset));
    for (auto& b : boundary) {
        float ix = b.first * 0.55f, iy = cy + (b.second - cy) * 0.55f;
        pos.push_back(V3(ix, iy, near_z(ix, iy, 7.3f) + offset));
    }
    uint32_t centre = (uint32_t)pos.size();
    pos.push_back(V3(0.0f, cy, near_z(0.0f, cy, 7.3f) + offset));
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        uint32_t b0 = (uint32_t)i, b1 = (uint32_t)j, i0 = (uint32_t)(n + i), i1 = (uint32_t)(n + j);
        idx.insert(idx.end(), {b0, b1, i1, b0, i1, i0});
        idx.insert(idx.end(), {i0, i1, centre});
    }
}

void windscreen_frame_positions(std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    auto outer = rounded_polygon({{-1.01f, 2.76f}, {1.01f, 2.76f}, {0.91f, 3.63f}, {-0.91f, 3.63f}}, 0.16f, 6);
    auto inner = rounded_polygon({{-0.97f, 2.79f}, {0.97f, 2.79f}, {0.87f, 3.60f}, {-0.87f, 3.60f}}, 0.14f, 6);
    int n = (int)std::min(outer.size(), inner.size());
    for (int i = 0; i < n; i++) {
        float ox = outer[i].first, oy = outer[i].second, ix = inner[i].first, iy = inner[i].second;
        float oz = near_z(ox, oy, 7.3f) - 0.018f;
        float iz = near_z(ix, iy, 7.3f) - 0.032f;
        pos.push_back(V3(ox, oy, oz));
        pos.push_back(V3(ix, iy, iz));
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        uint32_t o0 = (uint32_t)(i * 2), i0 = (uint32_t)(i * 2 + 1), o1 = (uint32_t)(j * 2), i1 = (uint32_t)(j * 2 + 1);
        idx.insert(idx.end(), {o0, o1, i1, o0, i1, i0});
    }
}

void a_pillar_positions(float side, std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    V3 c00(side * 1.17f, 2.73f, 6.45f), c10(side * 1.04f, 2.73f, 7.83f);
    V3 c11(side * 0.94f, 3.66f, 6.68f), c01(side * 1.17f, 3.45f, 6.18f);
    const int nu = 8, nv = 8;
    for (int iv = 0; iv <= nv; iv++) {
        float v = (float)iv / (float)nv;
        for (int iu = 0; iu <= nu; iu++) {
            float u = (float)iu / (float)nu;
            V3 a = lerp(c00, c10, u), b = lerp(c01, c11, u);
            pos.push_back(lerp(a, b, v));
        }
    }
    int row = nu + 1;
    for (int iv = 0; iv < nv; iv++) {
        for (int iu = 0; iu < nu; iu++) {
            uint32_t a = (uint32_t)(iv * row + iu), b = a + 1;
            uint32_t c = (uint32_t)((iv + 1) * row + iu), d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
}

void header_positions(std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    const int n = 10;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / (float)n;
        float x = -0.94f + 1.88f * t;
        float fz = near_z(x, 3.66f, 6.8f) - 0.020f;
        pos.push_back(V3(x, 3.66f, fz));
        pos.push_back(V3(x * 1.06f, 3.52f, 6.20f));
    }
    for (int i = 0; i < n; i++) {
        uint32_t a = (uint32_t)(i * 2), b = a + 1, c = (uint32_t)((i + 1) * 2), d = c + 1;
        idx.insert(idx.end(), {a, c, b, b, c, d});
    }
}

void dash_top_positions(std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    const int nu = 10, nv = 4;
    const float PI = 3.14159265358979323846f;
    for (int iv = 0; iv <= nv; iv++) {
        float v = (float)iv / (float)nv;
        for (int iu = 0; iu <= nu; iu++) {
            float u = (float)iu / (float)nu;
            float x = -1.15f + 2.30f * u;
            float xf = x * 0.89f;
            float px = x + (xf - x) * v;
            float y = 2.82f + (2.73f - 2.82f) * v + 0.018f * std::sin(PI * v);
            float z = 6.55f + (7.86f - 6.55f) * v;
            pos.push_back(V3(px, y, z));
        }
    }
    int row = nu + 1;
    for (int iv = 0; iv < nv; iv++) {
        for (int iu = 0; iu < nu; iu++) {
            uint32_t a = (uint32_t)(iv * row + iu), b = a + 1;
            uint32_t c = (uint32_t)((iv + 1) * row + iu), d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
}

void side_window_positions(float length, float height, float slant, std::vector<V3>& pos, std::vector<uint32_t>& idx) {
    float hl = length * 0.5f, hh = height * 0.5f;
    pos.push_back(V3(0.0f, -hh, -hl));
    pos.push_back(V3(0.0f, -hh, hl));
    pos.push_back(V3(0.0f, hh, hl - slant));
    pos.push_back(V3(0.0f, hh, -hl));
    idx.insert(idx.end(), {0, 1, 2, 0, 2, 3});
}

// Rust spawn_seat.
void spawn_seat(MeshBuilder& mb, int seat_mat, int frame_mat, const V3& pos) {
    auto box = [&](V3 size, V3 offset, const Basis& rot, int m) { mb.box(pos + offset, size, m, rot); };
    box(V3(0.34f, 0.34f, 0.30f), V3(0.0f, 0.17f, 0.02f), Basis(), frame_mat);
    box(V3(0.50f, 0.12f, 0.48f), V3(0.0f, 0.40f, 0.0f), Basis(), seat_mat);
    box(V3(0.50f, 0.72f, 0.12f), V3(0.0f, 0.80f, -0.24f), rrx(-0.14f), seat_mat);
    box(V3(0.30f, 0.20f, 0.10f), V3(0.0f, 1.22f, -0.31f), rrx(-0.14f), seat_mat);
    for (float sx : {-0.24f, 0.24f}) {
        box(V3(0.06f, 0.10f, 0.44f), V3(sx, 0.45f, 0.0f), Basis(), seat_mat);
        box(V3(0.05f, 0.05f, 0.34f), V3(sx * 1.12f, 0.62f, 0.02f), Basis(), frame_mat);
    }
}


// ------------------------------------------------------------- mirroring ----
// M = diag(-1, 1, 1): Godot's cab camera looks along +Z without Rust's
// mirrored projection, so the cab is built in Rust coordinates and mirrored.
V3 mirror_v3(const V3& p) { return V3(-p.x, p.y, p.z); }
Basis mirror_basis(const Basis& b) {
    Basis r;
    r.x = V3(b.x.x, -b.x.y, -b.x.z);
    r.y = V3(-b.y.x, b.y.y, b.y.z);
    r.z = V3(-b.z.x, b.z.y, b.z.z);
    return r;
}
void mirror_mesh_data(MeshData& md) {
    for (auto& s : md.surfaces) {
        for (size_t k = 0; k + 5 < s.v.size(); k += 6) {
            s.v[k] = -s.v[k];
            s.v[k + 3] = -s.v[k + 3];
        }
        for (size_t k = 0; k + 2 < s.i.size(); k += 3) std::swap(s.i[k + 1], s.i[k + 2]);
    }
}

// Rust rotation_deg(): from_rotation_x * from_rotation_y * from_rotation_z.
Basis rotation_deg(const float deg[3]) { return rot_x(deg[0]).mul(rot_y(deg[1])).mul(rot_z(deg[2])); }

// Instrument panel plane: centre point, 20 degree rake, panel-local x to the
// driver's right, y up the panel, z away from the driver.
const V3 PANEL_CENTRE(0.0f, 2.60f, 6.47f);
const float PANEL_TILT_DEG = 20.0f;
Basis panel_quat() { return rot_x(PANEL_TILT_DEG); }
V3 panel_point(float x, float y, float toward) { return PANEL_CENTRE + panel_quat().apply(V3(x, y, -toward)); }

}  // namespace

CabData build_cab(const std::string& id) {
    CabData out;
    out.id = id;
    const cabdata::Def* def = cabdata::find(id.c_str());
    if (!def) return out;
    out.title = def->title ? def->title : "";
    out.eye_point = V3(def->eye_point[0], def->eye_point[1], def->eye_point[2]);
    out.start_pitch = def->start_direction[0];
    out.start_yaw = def->start_direction[1];
    out.limit_pitch = def->rotation_limit[0];
    out.limit_yaw = def->rotation_limit[1];
    const bool is_hst = (id == "hst");

    MeshBuilder mb;
    // Rust material(): plain PBR, emissive = linear colour * emissive energy,
    // opacity < 0.999 gives alpha blending. Names are prefixed so the vehicle
    // material special cases in train_extension.cpp leave cab materials as-is.
    std::vector<int> matmap(def->mat_count, 0);
    for (int i = 0; i < def->mat_count; i++) {
        const cabdata::Mat& m = def->mats[i];
        std::string nm = std::string("cab_") + (m.name ? m.name : "");
        matmap[i] = mb.mat(nm.c_str(), m.r, m.g, m.b, std::clamp(m.metallic, 0.0f, 1.0f),
                           std::clamp(m.roughness, 0.02f, 1.0f), m.emissive, m.opacity, m.unlit);
    }
    auto mat_for = [&](const char* name) -> int {
        for (int i = 0; i < def->mat_count; i++) {
            if (std::strcmp(def->mats[i].name, name) == 0) return matmap[i];
        }
        return mb.mat("cab_fallback", 0.12f, 0.13f, 0.14f, 0.0f, 0.8f);
    };
    auto part_mat = [&](const char* name) -> int {
        for (int i = 0; i < def->mat_count; i++) {
            if (std::strcmp(def->mats[i].name, name) == 0) return matmap[i];
        }
        return mb.mat("cab_part_fallback", 0.5f, 0.5f, 0.5f, 0.0f, 0.7f);
    };
    auto dyn_mat = [&](MeshBuilder& nb, const char* name) -> int {
        for (int i = 0; i < def->mat_count; i++) {
            if (std::strcmp(def->mats[i].name, name) == 0) {
                const cabdata::Mat& m = def->mats[i];
                return nb.mat(m.name, m.r, m.g, m.b, std::clamp(m.metallic, 0.0f, 1.0f),
                              std::clamp(m.roughness, 0.02f, 1.0f), m.emissive, m.opacity, m.unlit);
            }
        }
        return nb.mat("fallback", 0.12f, 0.13f, 0.14f, 0.0f, 0.8f);
    };
    int rim_mat = mat_for("gauge_rim");
    int needle_mat = mat_for("needle_white");
    int needle2_mat = mat_for("needle_amber");

    // Painted instrument panel texture (HST): panel_image, 2300 x 460, white
    // base * texture, emission rgb(0.34) * texture, roughness 0.62, metallic 0.05.
    int panel_mat = -1;
    if (is_hst) {
        bool has_panel = false;
        for (int pi = 0; pi < def->part_count; pi++) {
            if (std::strcmp(def->parts[pi].mesh, "panel") == 0) has_panel = true;
        }
        if (has_panel) {
            Img pimg = panel_image(*def);
            panel_mat = mb.mat_tex("cab_panel", 0.05f, 0.62f, 1.0f, 1.0f, 1.0f, 0.34f, false, pimg);
        }
    }
    // Painted instrument panel texture for the generic cabs: covers the front
    // face of the main panel_dark box (the panel the dials are mounted on).
    int gpanel_pi = -1;
    int gpanel_mat = -1;
    if (!is_hst) {
        for (int pi = 0; pi < def->part_count; pi++) {
            const cabdata::Part& pt = def->parts[pi];
            if (std::strcmp(pt.mesh, "box") != 0) continue;
            if (std::strcmp(pt.material, "panel_dark") != 0) continue;
            if (std::fabs(pt.pos[0]) > 0.05f || pt.size[0] < 1.5f || pt.size[1] < 0.3f || pt.size[1] > 0.55f) continue;
            gpanel_pi = pi;
            break;
        }
        if (gpanel_pi >= 0) {
            const cabdata::Part& pt = def->parts[gpanel_pi];
            // Lift the dark panel colour to painted-metal grey so the print reads.
            float mr = 0.24f, mg = 0.25f, mbv = 0.25f;
            for (int i = 0; i < def->mat_count; i++) {
                if (std::strcmp(def->mats[i].name, "panel_dark") == 0) {
                    mr = def->mats[i].r;
                    mg = def->mats[i].g;
                    mbv = def->mats[i].b;
                }
            }
            RGB base{(int)((mr * 0.35f + 0.40f) * 255.0f), (int)((mg * 0.35f + 0.40f) * 255.0f),
                     (int)((mbv * 0.35f + 0.40f) * 255.0f)};
            // Card title: the cab title in capitals without "driving cab".
            std::string title = def->title ? def->title : "";
            size_t br = title.find('(');
            if (br != std::string::npos) title = title.substr(0, br);
            while (!title.empty() && title.back() == ' ') title.pop_back();
            for (const char* tail : {" driving cab", " cab"}) {
                size_t tl = std::strlen(tail);
                if (title.size() > tl && title.compare(title.size() - tl, tl, tail) == 0) {
                    title = title.substr(0, title.size() - tl);
                    break;
                }
            }
            for (char& ch : title) {
                if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            }
            const char* mph = "75";
            if (std::strcmp(id.c_str(), "class158") == 0) mph = "90";
            else if (std::strcmp(id.c_str(), "class390") == 0) mph = "125";
            else if (std::strcmp(id.c_str(), "class08") == 0) mph = "15";
            Img gimg = generic_panel_image(*def, pt.pos[1], pt.size[0], pt.size[1], pt.pos[2] - pt.size[2] * 0.5f, base,
                                           title, mph);
            gpanel_mat = mb.mat_tex("cab_panel", 0.08f, 0.62f, 1.0f, 1.0f, 1.0f, 0.24f, false, gimg);
        }
    }
    int tex_counter = 0;

    // ---- static parts (spawn_hst_cab / spawn_generic_cab part loop) --------
    for (int pi = 0; pi < def->part_count; pi++) {
        const cabdata::Part& part = def->parts[pi];
        int m = part_mat(part.material);
        V3 base_pos(part.pos[0], part.pos[1], part.pos[2]);
        Basis base_b;
        if (is_hst && part.panel) {
            base_pos = panel_point(part.panel_pos[0], part.panel_pos[1], part.panel_offset);
            base_b = panel_quat();
        }
        Basis rot = rotation_deg(part.rot);
        Basis xf_b = base_b.mul(rot);
        V3 xf_pos = base_pos;
        const char* mesh = part.mesh ? part.mesh : "box";
        if (std::strcmp(mesh, "cylinder") == 0) {
            emit_cyl(mb, m, part.radius, part.height, -1.0f, xf_pos, xf_b);
        } else if (std::strcmp(mesh, "sphere") == 0) {
            emit_sphere(mb, m, part.radius, xf_pos, xf_b);
        } else if (std::strcmp(mesh, "cone") == 0) {
            emit_cyl(mb, m, part.radius, part.height, 0.0f, xf_pos, xf_b);
        } else if (std::strcmp(mesh, "torus") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            torus_arc_positions(part.radius, part.radius2, part.arc_deg, 28, pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (std::strcmp(mesh, "beam") == 0) {
            // Rust beam uses part.pos / part.to directly (no part transform).
            V3 a(part.pos[0], part.pos[1], part.pos[2]);
            V3 b(part.to[0], part.to[1], part.to[2]);
            mb.beam(a, b, part.radius, m, 16);
        } else if (std::strcmp(mesh, "plate") == 0) {
            Img img = plate_image(part.texture ? part.texture : "");
            char nm[64];
            std::snprintf(nm, sizeof(nm), "cab_plate_%d", tex_counter++);
            int tm2 = mb.mat_tex(nm, 0.0f, 0.60f, 1.0f, 1.0f, 1.0f, 0.30f, true, img);
            emit_quad_uv(mb, tm2, xf_pos, xf_b, part.size[0], part.size[1]);
        } else if (std::strcmp(mesh, "label") == 0) {
            Img img = label_image(part.text ? part.text : "", part.text_color, part.bg_color, part.bg_alpha,
                                  part.font_scale, part.size[0], part.size[1]);
            char nm[64];
            std::snprintf(nm, sizeof(nm), "cab_label_%d", tex_counter++);
            int tm2 = mb.mat_tex(nm, 0.0f, 0.60f, 1.0f, 1.0f, 1.0f, 0.34f, true, img);
            emit_quad_uv(mb, tm2, xf_pos, xf_b, part.size[0], part.size[1]);
        } else if (std::strcmp(mesh, "side_window") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            side_window_positions(part.size[0], part.size[1], part.size[2], pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "windscreen") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            windscreen_positions(pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "windscreen_frame") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            windscreen_frame_positions(pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "a_pillar") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            a_pillar_positions(part.pos[0], pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "header") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            header_positions(pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "dash_top") == 0) {
            std::vector<V3> pos;
            std::vector<uint32_t> idx;
            dash_top_positions(pos, idx);
            emit_mesh(mb, m, pos, idx, xf_b, xf_pos);
        } else if (is_hst && std::strcmp(mesh, "panel") == 0) {
            int pm = panel_mat >= 0 ? panel_mat : mat_for("panel_grey");
            emit_quad_uv(mb, pm, xf_pos, xf_b, part.size[0], part.size[1]);
        } else if (std::strcmp(mesh, "seat") == 0) {
            int seat_mat = mat_for("seat");
            int frame_mat = mat_for("seat_frame");
            spawn_seat(mb, seat_mat, frame_mat, V3(part.pos[0], part.pos[1], part.pos[2]));
        } else {
            mb.box(xf_pos, V3(part.size[0], part.size[1], part.size[2]), m, xf_b);
            if (pi == gpanel_pi && gpanel_mat >= 0) {
                // Painted panel face, 1.5 mm in front of the box face; the
                // dials, lamps, knobs and labels sit in front of it.
                V3 qp(part.pos[0], part.pos[1], part.pos[2] - part.size[2] * 0.5f - 0.0015f);
                emit_quad_uv(mb, gpanel_mat, qp, Basis(), part.size[0], part.size[1]);
            }
        }
    }

    // ---- dials: bezel, face, needle pivots and hubs ------------------------
    for (int di = 0; di < def->dial_count; di++) {
        const cabdata::Dial& d = def->dials[di];
        // HST: panel_point(panel_pos, panel_offset) for panel dials, else pos;
        // generic cabs use dial.pos (stored in panel_pos/panel_offset).
        V3 centre;
        if (is_hst && d.panel) {
            centre = panel_point(d.panel_pos[0], d.panel_pos[1], d.panel_offset);
        } else {
            centre = V3(d.panel_pos[0], d.panel_pos[1], d.panel_offset);
        }
        Basis base_rot = (is_hst && d.panel) ? panel_quat() : Basis();
        const char* key = d.key ? d.key : "";
        // Bezel.
        emit_cyl(mb, rim_mat, d.radius * 1.10f, 0.020f, -1.0f, centre + base_rot.apply(V3(0.0f, 0.0f, 0.012f)),
                 base_rot.mul(rot_x(90.0f)));
        // Painted face quad (existing Godot texture pipeline; face_instance
        // maps u=0 to local +X, v=0 to +Y, which is the mirrored Rust quad).
        {
            CabFace face;
            face.key = key;
            face.pivot = mirror_v3(centre + base_rot.apply(V3(0.0f, 0.0f, -0.004f)));
            face.basis = mirror_basis(base_rot);
            face.radius = d.radius;
            face.size = 512;
            face.amber = std::strcmp(d.face_style, "amber") == 0;
            paint_dial_face(d.label, d.unit, d.label_left, d.label_right, d.min, d.max, d.major_step, d.minor_step,
                            d.from_deg, d.to_deg, face.amber, face.size, face.rgba);
            out.faces.push_back(std::move(face));
        }
        // Needles: white main needle, optional amber second needle.
        struct NeedleDef {
            int value;
            float len_scale;
            int mat;
            float z_off;
        };
        std::vector<NeedleDef> needles;
        needles.push_back({d.value, 1.0f, needle_mat, 0.0f});
        if (d.has_value2) needles.push_back({d.value2, 0.86f, needle2_mat, 0.004f});
        for (size_t ni = 0; ni < needles.size(); ni++) {
            const NeedleDef& nd = needles[ni];
            V3 pivot_pos = centre + base_rot.apply(V3(0.0f, 0.0f, -0.012f - nd.z_off));
            CabDyn dyn;
            dyn.kind = "needle";
            dyn.key = key;
            dyn.pivot = mirror_v3(pivot_pos);
            dyn.basis = mirror_basis(base_rot);
            dyn.value_kind = nd.value;
            dyn.has_value2 = d.has_value2;
            dyn.value2_kind = d.value2;
            dyn.radius = d.radius;
            dyn.vmin = d.min;
            dyn.vmax = d.max;
            dyn.from_deg = d.from_deg;
            dyn.to_deg = d.to_deg;
            MeshBuilder nb;
            int nm = dyn_mat(nb, ni == 0 ? "needle_white" : "needle_amber");
            emit_needle(nb, nm, d.radius * 0.90f * nd.len_scale, d.radius * 0.075f, 0.004f);
            int hub_mat = (ni == 0) ? dyn_mat(nb, "gauge_rim") : nm;
            emit_cyl(nb, hub_mat, d.radius * (ni == 0 ? 0.12f : 0.09f), 0.008f, -1.0f, V3(), rot_x(90.0f));
            dyn.mesh = nb.data;
            out.dynamics.push_back(std::move(dyn));
        }
    }

    // ---- levers: fixed base, moving handle and knob ------------------------
    for (int li = 0; li < def->lever_count; li++) {
        const cabdata::Lever& lv = def->levers[li];
        V3 pivot;
        Basis base_rot;
        if (is_hst && lv.panel) {
            pivot = panel_point(lv.panel_pos[0], lv.panel_pos[1], lv.panel_offset);
            base_rot = panel_quat();
        } else {
            pivot = V3(lv.pivot[0], lv.pivot[1], lv.pivot[2]);
        }
        const char* key = lv.key ? lv.key : "";
        emit_cyl(mb, rim_mat, lv.base_radius, lv.base_height, -1.0f, pivot - base_rot.apply(V3(0.0f, 0.02f, 0.0f)),
                 base_rot);
        CabDyn dyn;
        dyn.kind = "lever";
        dyn.key = key;
        dyn.pivot = mirror_v3(pivot);
        dyn.basis = mirror_basis(base_rot);
        dyn.axis = (lv.axis && lv.axis[0]) ? lv.axis[0] : 'x';
        dyn.sweep_deg = lv.sweep_deg;
        MeshBuilder nb;
        int hm = dyn_mat(nb, lv.material);
        int km = dyn_mat(nb, lv.knob_material);
        nb.box(V3(0.0f, lv.handle_size[1] * 0.5f, 0.0f),
               V3(lv.handle_size[0], lv.handle_size[1], lv.handle_size[2]), hm);
        emit_sphere(nb, km, lv.knob_radius, V3(0.0f, lv.handle_size[1] + lv.knob_radius * 0.35f, 0.0f), Basis());
        dyn.mesh = nb.data;
        out.dynamics.push_back(std::move(dyn));
    }

    // ---- signal and AWS lamps ----------------------------------------------
    for (int i = 0; i < def->lamp_count; i++) {
        const cabdata::Lamp& lp = def->lamps[i];
        V3 pos;
        if (is_hst && lp.panel) {
            pos = panel_point(lp.panel_pos[0], lp.panel_pos[1], lp.panel_offset);
        } else {
            pos = V3(lp.panel_pos[0], lp.panel_pos[1], lp.panel_offset);
        }
        CabDyn dyn;
        dyn.kind = "lamp";
        const char* names[4] = {"Green", "Caution", "Danger", "Aws"};
        dyn.key = names[(((lp.kind % 4) + 4) % 4)];
        dyn.pivot = mirror_v3(pos);
        dyn.basis = mirror_basis(Basis());
        dyn.lamp_radius = lp.radius;
        MeshBuilder nb;
        int lm = nb.mat("lamp", 0.8f, 0.8f, 0.8f, 0.0f, 0.4f, 1.0f);
        nb.sphere(V3(), lp.radius, lm, 16);
        dyn.mesh = nb.data;
        // Lit colours from the Rust lamp_green/caution/danger/aws materials.
        if (lp.kind == 1) {
            dyn.lr = 1.0f; dyn.lg = 0.62f; dyn.lb = 0.10f;
        } else if (lp.kind == 2) {
            dyn.lr = 1.0f; dyn.lg = 0.18f; dyn.lb = 0.14f;
        } else if (lp.kind == 3) {
            dyn.lr = 1.0f; dyn.lg = 0.85f; dyn.lb = 0.12f;
        } else {
            dyn.lr = 0.16f; dyn.lg = 0.90f; dyn.lb = 0.34f;
        }
        out.dynamics.push_back(std::move(dyn));
    }

    // ---- lights ------------------------------------------------------------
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

    // ---- readouts for the 2D cab overlay -----------------------------------
    for (int i = 0; i < def->readout_count; i++) {
        const cabdata::Readout& r = def->readouts[i];
        CabReadout cr;
        cr.label = r.label ? r.label : "";
        cr.value = r.value;
        cr.unit = r.unit ? r.unit : "";
        cr.x = r.x;
        cr.y = r.y;
        cr.width = r.width;
        cr.font_size = r.font_size;
        cr.r = r.color[0];
        cr.g = r.color[1];
        cr.b = r.color[2];
        out.readouts.push_back(cr);
    }

    // ---- mirror the cab in X (see mirror_v3 / mirror_basis above) ----------
    mirror_mesh_data(mb.data);
    for (auto& lt : out.lights) lt.pos = mirror_v3(lt.pos);
    out.eye_point = mirror_v3(out.eye_point);
    out.start_yaw = -out.start_yaw;
    out.statics = mb.data;
    return out;
}

}  // namespace tcore
