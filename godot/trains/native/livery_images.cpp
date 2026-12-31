// Procedural livery textures and lettering for the built-in trains, ported
// from the Rust Open World mode (src/hst_livery.rs and src/builtin_livery.rs,
// main-rc 110c67de). Every image is generated in code with the stroke font in
// cab_glyphs.h; no third-party artwork is used.
#include "livery_images.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "cab_glyphs.h"

namespace tcore {
namespace {

// ------------------------------------------------------------ pixel tools --
inline unsigned char to_u8(float v) { return (unsigned char)std::clamp(v, 0.0f, 255.0f); }

// Source-over blend of one pixel, matching the Rust helpers.
inline void blend_px(unsigned char* dst, const float rgb[3], float a) {
    a = std::clamp(a, 0.0f, 1.0f);
    if (a <= 0.0f) return;
    float dst_a = (float)dst[3] / 255.0f;
    float out_a = a + dst_a * (1.0f - a);
    if (out_a <= 1e-5f) return;
    for (int k = 0; k < 3; k++) {
        float out = (rgb[k] * a + (float)dst[k] * dst_a * (1.0f - a)) / out_a;
        dst[k] = to_u8(out);
    }
    dst[3] = to_u8(out_a * 255.0f);
}

inline void put_px(std::vector<unsigned char>& px, size_t i, const unsigned char rgb[3]) {
    px[i] = rgb[0];
    px[i + 1] = rgb[1];
    px[i + 2] = rgb[2];
    px[i + 3] = 255;
}

static void fill_rect(std::vector<unsigned char>& px, int width, int height, float x0, float y0, float x1, float y1,
                      const int rgb[3], float alpha) {
    int xa = (int)std::max(0.0f, std::floor(x0));
    int xb = (int)std::ceil(std::min((float)width, x1));
    int ya = (int)std::max(0.0f, std::floor(y0));
    int yb = (int)std::ceil(std::min((float)height, y1));
    float frgb[3] = {(float)rgb[0], (float)rgb[1], (float)rgb[2]};
    for (int y = ya; y < yb; y++) {
        for (int x = xa; x < xb; x++) {
            size_t i = ((size_t)y * (size_t)width + (size_t)x) * 4;
            blend_px(&px[i], frgb, alpha);
        }
    }
}

// -------------------------------------------------------------- stroke text --
static void glyph_strokes(char c, std::vector<cabglyph::Stroke>& out) { cabglyph::strokes(c, out); }

static float glyph_advance(char c) { return cabglyph::advance(c); }

// Draw stroke text into an RGBA buffer. x0, baseline, cap_height give the text
// box in pixels (y down); shear leans the glyphs to the right; thickness is
// the stroke width in pixels.
static void draw_stroke_text(std::vector<unsigned char>& px, int width, int height, const std::string& text,
                             float x0, float baseline, float cap_height, float thickness, float shear,
                             const int rgb[3], float alpha) {
    struct Seg {
        float ax, ay, bx, by;
    };
    float pen = 0.0f;
    std::vector<Seg> segs;
    for (char c : text) {
        std::vector<cabglyph::Stroke> strokes;
        glyph_strokes(c, strokes);
        for (const cabglyph::Stroke& stroke : strokes) {
            for (size_t k = 0; k + 1 < stroke.size(); k++) {
                const cabglyph::Pt& p0 = stroke[k];
                const cabglyph::Pt& p1 = stroke[k + 1];
                float gx0 = x0 + pen + (p0.x + p0.y * shear) * cap_height;
                float gy0 = baseline - p0.y * cap_height;
                float gx1 = x0 + pen + (p1.x + p1.y * shear) * cap_height;
                float gy1 = baseline - p1.y * cap_height;
                segs.push_back({gx0, gy0, gx1, gy1});
            }
        }
        pen += glyph_advance(c) * cap_height;
    }
    float half = thickness * 0.5f;
    float pad = half + 1.5f;
    float frgb[3] = {(float)rgb[0], (float)rgb[1], (float)rgb[2]};
    for (const Seg& s : segs) {
        int min_x = (int)std::max(0.0f, std::floor(std::min(s.ax, s.bx) - pad));
        int max_x = (int)std::min((float)(width - 1), std::ceil(std::max(s.ax, s.bx) + pad));
        int min_y = (int)std::max(0.0f, std::floor(std::min(s.ay, s.by) - pad));
        int max_y = (int)std::min((float)(height - 1), std::ceil(std::max(s.ay, s.by) + pad));
        float dx = s.bx - s.ax;
        float dy = s.by - s.ay;
        float len2 = dx * dx + dy * dy;
        for (int py = min_y; py <= max_y; py++) {
            for (int pxi = min_x; pxi <= max_x; pxi++) {
                float qx = (float)pxi + 0.5f - s.ax;
                float qy = (float)py + 0.5f - s.ay;
                float t = len2 > 1e-6f ? std::clamp((qx * dx + qy * dy) / len2, 0.0f, 1.0f) : 0.0f;
                float rx = qx - dx * t;
                float ry = qy - dy * t;
                float dist = std::sqrt(rx * rx + ry * ry);
                float cov = std::clamp((half + 0.7f - dist) / 1.4f, 0.0f, 1.0f) * alpha;
                if (cov <= 0.0f) continue;
                size_t i = ((size_t)py * (size_t)width + (size_t)pxi) * 4;
                blend_px(&px[i], frgb, cov);
            }
        }
    }
}

static bool has_glyph(char c) {
    std::vector<cabglyph::Stroke> s;
    glyph_strokes(c, s);
    return !s.empty();
}

static bool is_ascii_lower(char c) { return c >= 'a' && c <= 'z'; }
static char to_upper(char c) { return is_ascii_lower(c) ? (char)(c - 'a' + 'A') : c; }

// Width in pixels of stroke text at the given cap height.
static float stroke_text_width(const std::string& text, float cap_height) {
    float total = 0.0f;
    for (char c : text) {
        if (is_ascii_lower(c) && !has_glyph(c)) {
            total += glyph_advance(to_upper(c)) * cap_height * 0.72f;
        } else {
            total += glyph_advance(c) * cap_height;
        }
    }
    return total;
}

// Draw stroke text with small-cap fallback for lowercase letters that have
// no dedicated glyph. Returns the pen x after the last character.
static float draw_text_auto(std::vector<unsigned char>& px, int width, int height, const std::string& text, float x0,
                            float baseline, float cap_height, float thickness, const int rgb[3], float alpha) {
    float pen = x0;
    for (char c : text) {
        if (is_ascii_lower(c) && !has_glyph(c)) {
            std::string up(1, to_upper(c));
            float ch = cap_height * 0.72f;
            draw_stroke_text(px, width, height, up, pen, baseline, ch, thickness * 0.9f, 0.0f, rgb, alpha);
            pen += glyph_advance(to_upper(c)) * ch;
        } else {
            std::string one(1, c);
            draw_stroke_text(px, width, height, one, pen, baseline, cap_height, thickness, 0.0f, rgb, alpha);
            pen += glyph_advance(c) * cap_height;
        }
    }
    return pen;
}

static void fill_polygon(std::vector<unsigned char>& px, int width, int height,
                         const std::vector<std::pair<float, float>>& poly, const int rgb[3], float alpha) {
    if (poly.size() < 3) return;
    float min_yf = poly[0].second, max_yf = poly[0].second;
    for (const auto& p : poly) {
        min_yf = std::min(min_yf, p.second);
        max_yf = std::max(max_yf, p.second);
    }
    int min_y = (int)std::max(0.0f, std::floor(min_yf));
    int max_y = (int)std::min((float)(height - 1), std::ceil(max_yf));
    float frgb[3] = {(float)rgb[0], (float)rgb[1], (float)rgb[2]};
    std::vector<float> xs;
    for (int py = min_y; py <= max_y; py++) {
        float y = (float)py + 0.5f;
        xs.clear();
        for (size_t i = 0; i < poly.size(); i++) {
            float x0 = poly[i].first, y0 = poly[i].second;
            float x1 = poly[(i + 1) % poly.size()].first, y1 = poly[(i + 1) % poly.size()].second;
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) {
                float t = (y - y0) / (y1 - y0);
                xs.push_back(x0 + (x1 - x0) * t);
            }
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            float cx0 = xs[k], cx1 = xs[k + 1];
            int ix0 = (int)std::max(0.0f, std::floor(cx0));
            int ix1 = (int)std::min((float)(width - 1), std::ceil(cx1));
            for (int pxi = ix0; pxi <= ix1; pxi++) {
                float cov = std::clamp(std::min(cx1 - (float)pxi, (float)pxi + 1.0f - cx0), 0.0f, 1.0f) * alpha;
                if (cov <= 0.0f) continue;
                size_t i = ((size_t)py * (size_t)width + (size_t)pxi) * 4;
                blend_px(&px[i], frgb, cov);
            }
        }
    }
}

// ------------------------------------------------------------ HST livery --
// Body stations of the Class 43 power car (z, half_width, bottom_y, top_y,
// shoulder_height, roof_arch), ordered rear end to nose tip.
struct Station {
    float z, w, y0, y1, shoulder, arch;
};
static const Station HST_ST[19] = {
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

// Livery band heights above rail level (metres).
static const float RED_BOTTOM = 2.29f;
static const float RED_TOP = 2.45f;
static const float WHITE_TOP = 2.57f;
static const float LAMP_BAND_BOTTOM = 1.88f;
static const float LAMP_BAND_TOP = 2.16f;
static const float YELLOW_TOP_Z = 4.55f;
static const float YELLOW_BOTTOM_Z = 3.75f;
static const float CREAM_START_Z = -2.55f;
static const float CAB_ROOF_BACK_Z = 5.00f;
static const float WINDSCREEN_TOP_Z = 6.95f;

// Rounded vehicle body cross-section (same 14 points as parts::body_section).
static void body_section_pairs(float w, float y0, float y1, float shoulder, float arch,
                               std::vector<std::pair<float, float>>& out) {
    out.clear();
    float mid = y0 + (y1 - y0) * 0.45f;
    float sh = std::min(shoulder, (y1 - y0) * 0.48f);
    const float pts[14][2] = {
        {-w, y0},          {-w, mid},         {-w, y1 - sh},      {-w * 0.985f, y1 - sh * 0.42f},
        {-w * 0.88f, y1 - sh * 0.10f},         {-w * 0.58f, y1 + arch * 0.78f}, {-w * 0.22f, y1 + arch * 1.02f},
        {w * 0.22f, y1 + arch * 1.02f},        {w * 0.58f, y1 + arch * 0.78f},  {w * 0.88f, y1 - sh * 0.10f},
        {w * 0.985f, y1 - sh * 0.42f},         {w, y1 - sh},      {w, mid},           {w, y0},
    };
    for (int i = 0; i < 14; i++) out.push_back({pts[i][0], pts[i][1]});
}

static void livery_colour(float z, float y, bool on_roof, unsigned char out[3]) {
    static const unsigned char FALCON[3] = {54, 58, 62};
    static const unsigned char ROOF[3] = {32, 35, 38};
    static const unsigned char SILVER[3] = {198, 198, 192};
    static const unsigned char WHITE[3] = {230, 230, 224};
    static const unsigned char RED[3] = {202, 26, 32};
    static const unsigned char YELLOW[3] = {240, 172, 22};
    static const unsigned char CREAM[3] = {214, 204, 180};
    const unsigned char* c = SILVER;
    if (on_roof && y > WHITE_TOP) {
        if (z >= CAB_ROOF_BACK_Z && z <= WINDSCREEN_TOP_Z) {
            c = YELLOW;
        } else if (z > WINDSCREEN_TOP_Z) {
            c = FALCON;
        } else {
            c = ROOF;
        }
    } else if (y > WHITE_TOP) {
        c = FALCON;
    } else if (y > RED_TOP) {
        c = WHITE;
    } else if (y > RED_BOTTOM) {
        c = RED;
    } else if (z > 7.95f && y > LAMP_BAND_TOP) {
        c = WHITE;
    } else if (z > 7.95f && y > LAMP_BAND_BOTTOM) {
        c = FALCON;
    } else {
        float boundary = YELLOW_BOTTOM_Z + (y - 1.10f) * (YELLOW_TOP_Z - YELLOW_BOTTOM_Z) / (RED_BOTTOM - 1.10f);
        if (z > boundary) {
            c = YELLOW;
        } else if (z < CREAM_START_Z) {
            c = CREAM;
        } else {
            c = SILVER;
        }
    }
    out[0] = c[0];
    out[1] = c[1];
    out[2] = c[2];
}

static Img hst_livery_image_impl() {
    const int width = 2048, height = 1024;
    float z_min = HST_ST[0].z;
    float z_max = HST_ST[18].z;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);

    struct Column {
        std::vector<std::pair<float, float>> pts;
        std::vector<float> cum;
        float total = 0.0f;
    };
    std::vector<Column> columns((size_t)width);
    for (int px = 0; px < width; px++) {
        float u = (float)px / (float)(width - 1);
        float z = z_min + u * (z_max - z_min);
        int idx = 0;
        while (idx + 2 < 19 && HST_ST[idx + 1].z < z) idx++;
        const Station& a = HST_ST[idx];
        const Station& b = HST_ST[std::min(idx + 1, 18)];
        float t = std::fabs(b.z - a.z) > 1e-6f ? std::clamp((z - a.z) / (b.z - a.z), 0.0f, 1.0f) : 0.0f;
        auto lerp = [t](float x, float y) { return x + (y - x) * t; };
        Column& col = columns[(size_t)px];
        body_section_pairs(lerp(a.w, b.w), lerp(a.y0, b.y0), lerp(a.y1, b.y1), lerp(a.shoulder, b.shoulder),
                           lerp(a.arch, b.arch), col.pts);
        col.cum.reserve(col.pts.size());
        col.total = 0.0f;
        col.cum.push_back(0.0f);
        for (size_t k = 0; k + 1 < col.pts.size(); k++) {
            float dx = col.pts[k + 1].first - col.pts[k].first;
            float dy = col.pts[k + 1].second - col.pts[k].second;
            col.total += std::sqrt(dx * dx + dy * dy);
            col.cum.push_back(col.total);
        }
    }
    for (int py = 0; py < height; py++) {
        float v = (float)py / (float)(height - 1);
        for (int px = 0; px < width; px++) {
            const Column& col = columns[(size_t)px];
            float target = v * col.total;
            size_t seg = 0;
            while (seg + 2 < col.cum.size() && col.cum[seg + 1] < target) seg++;
            float seg_len = std::max(col.cum[seg + 1] - col.cum[seg], 1e-6f);
            float t = std::clamp((target - col.cum[seg]) / seg_len, 0.0f, 1.0f);
            float y0 = col.pts[seg].second;
            float y1 = col.pts[seg + 1].second;
            float y = y0 + (y1 - y0) * t;
            bool on_roof = seg >= 2 && seg <= 10;
            float u = (float)px / (float)(width - 1);
            float z = z_min + u * (z_max - z_min);
            unsigned char rgb[3];
            livery_colour(z, y, on_roof, rgb);
            size_t i = ((size_t)py * (size_t)width + (size_t)px) * 4;
            put_px(im.rgba, i, rgb);
        }
    }
    return im;
}

// Stylised InterCity swallow emblem, unit box with y up mapped to pixels (y
// down): long vertical wing, small head and beak, horizontal wing/tail
// streaks and a forked tail.
static void draw_swallow(std::vector<unsigned char>& px, int width, int height, float cx, float cy, float h) {
    auto map = [&](float x, float y) { return std::pair<float, float>(cx + (x - 0.5f) * h * 0.72f, cy - (y - 0.5f) * h); };
    static const int white[3] = {232, 232, 226};
    auto poly_px = [&](std::initializer_list<std::pair<float, float>> pts) {
        std::vector<std::pair<float, float>> out;
        for (const auto& p : pts) out.push_back(map(p.first, p.second));
        return out;
    };
    fill_polygon(px, width, height,
                 poly_px({{0.50f, 0.95f}, {0.56f, 0.84f}, {0.55f, 0.60f}, {0.50f, 0.06f}, {0.45f, 0.60f}, {0.44f, 0.84f}}),
                 white, 1.0f);
    fill_polygon(px, width, height, poly_px({{0.50f, 0.95f}, {0.66f, 0.89f}, {0.54f, 0.83f}}), white, 1.0f);
    // Horizontal streaks to the right.
    {
        const float rows[4][3] = {{0.76f, 0.42f, 0.028f}, {0.66f, 0.34f, 0.026f}, {0.56f, 0.26f, 0.024f},
                                  {0.46f, 0.18f, 0.022f}};
        for (const auto& r : rows) {
            float y = r[0], len = r[1], thick = r[2];
            float x0 = 0.54f, x1 = x0 + len;
            fill_polygon(px, width, height,
                         poly_px({{x0, y - thick}, {x1, y - thick * 0.4f}, {x1, y + thick * 0.4f}, {x0, y + thick}}),
                         white, 1.0f);
        }
    }
    // Horizontal streaks to the left.
    {
        const float rows[3][3] = {{0.72f, 0.32f, 0.026f}, {0.62f, 0.24f, 0.024f}, {0.52f, 0.16f, 0.022f}};
        for (const auto& r : rows) {
            float y = r[0], len = r[1], thick = r[2];
            float x0 = 0.46f, x1 = x0 - len;
            fill_polygon(px, width, height,
                         poly_px({{x1, y - thick * 0.4f}, {x0, y - thick}, {x0, y + thick}, {x1, y + thick * 0.4f}}),
                         white, 1.0f);
        }
    }
    // Forked tail.
    const float tails[2][2] = {{0.36f, 0.06f}, {0.64f, 0.06f}};
    for (const auto& tl : tails) {
        fill_polygon(px, width, height, poly_px({{0.50f, 0.30f}, {0.50f, 0.16f}, {tl[0], tl[1]}}), white, 1.0f);
    }
}

static Img hst_lettering_image_impl(bool mirror) {
    const int width = 1024, height = 256;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    static const int white[3] = {234, 234, 228};
    float swallow_cx = mirror ? (float)width - 92.0f : 92.0f;
    draw_swallow(im.rgba, width, height, swallow_cx, 128.0f, 190.0f);
    const std::string text = "INTERCITY";
    float shear = 0.22f;
    float total = 0.0f;
    for (char c : text) total += glyph_advance(c);
    float area_left, area_right;
    if (mirror) {
        area_left = 24.0f;
        area_right = (float)width - 190.0f;
    } else {
        area_left = 190.0f;
        area_right = (float)width - 24.0f;
    }
    float cap = std::min((area_right - area_left) / (total + shear), 150.0f);
    float thickness = std::max(cap * 0.078f, 6.0f);
    float text_w = (total + shear) * cap;
    float x0 = area_left + (area_right - area_left - text_w) * 0.5f;
    float baseline = 128.0f + cap * 0.5f;
    static const int shadow[3] = {20, 22, 24};
    draw_stroke_text(im.rgba, width, height, text, x0 + 4.0f, baseline + 4.0f, cap, thickness, shear, shadow, 0.55f);
    draw_stroke_text(im.rgba, width, height, text, x0, baseline, cap, thickness, shear, white, 1.0f);
    return im;
}

static Img hst_number_image_impl(const char* number) {
    const int width = 256, height = 128;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    std::string text = number ? number : "";
    float total = 0.0f;
    for (char c : text) total += glyph_advance(c);
    float cap = std::min(((float)width - 28.0f) / std::max(total, 0.1f), 86.0f);
    float text_w = total * cap;
    float x0 = ((float)width - text_w) * 0.5f;
    float baseline = 64.0f + cap * 0.5f;
    static const int ink[3] = {18, 18, 20};
    draw_stroke_text(im.rgba, width, height, text, x0, baseline, cap, std::max(cap * 0.115f, 5.0f), 0.0f, ink, 1.0f);
    return im;
}

static Img hst_text_image_impl(const char* text_in, int r, int g, int b) {
    const int width = 256, height = 96;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    std::string text = text_in ? text_in : "";
    float total = 0.0f;
    for (char c : text) total += glyph_advance(c);
    float cap = std::min(((float)width - 24.0f) / std::max(total, 0.1f), 44.0f);
    float text_w = total * cap;
    float x0 = ((float)width - text_w) * 0.5f;
    float baseline = 48.0f + cap * 0.5f;
    int rgb[3] = {r, g, b};
    draw_stroke_text(im.rgba, width, height, text, x0, baseline, cap, std::max(cap * 0.115f, 3.0f), 0.0f, rgb, 1.0f);
    return im;
}

static Img mk3_livery_image_impl() {
    const int width = 512, height = 256;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    for (int py = 0; py < height; py++) {
        float v = (float)py / (float)(height - 1);
        // Body from y = 1.12 to 3.78 m.
        float y = 1.12f + v * (3.78f - 1.12f);
        const unsigned char* rgb;
        if (y > 3.42f) {
            static const unsigned char c[3] = {32, 35, 38};
            rgb = c;
        } else if (y > WHITE_TOP) {
            static const unsigned char c[3] = {54, 58, 62};
            rgb = c;
        } else if (y > RED_TOP) {
            static const unsigned char c[3] = {230, 230, 224};
            rgb = c;
        } else if (y > RED_BOTTOM) {
            static const unsigned char c[3] = {202, 26, 32};
            rgb = c;
        } else {
            static const unsigned char c[3] = {198, 198, 192};
            rgb = c;
        }
        for (int px = 0; px < width; px++) {
            size_t i = ((size_t)py * (size_t)width + (size_t)px) * 4;
            put_px(im.rgba, i, rgb);
        }
    }
    return im;
}

// ------------------------------------------------------- builtin lettering --
static void rounded_plate(std::vector<unsigned char>& px, int width, int height, const int rgb[3]) {
    float margin = std::max((float)height * 0.05f, 2.0f);
    fill_rect(px, width, height, margin, margin, (float)width - margin, (float)height - margin, rgb, 1.0f);
}

static void fit_text(std::vector<unsigned char>& px, int width, int height, const std::string& text,
                     const int rgb[3], float shear, float pad_x, float pad_y) {
    float total = 0.0f;
    for (char c : text) total += glyph_advance(c);
    float avail_w = std::max((float)width - pad_x * 2.0f, 10.0f);
    float avail_h = std::max((float)height - pad_y * 2.0f, 8.0f);
    float count = (float)text.size();
    float cap = std::min(avail_w / std::max(total + shear * count, 0.1f), avail_h * 0.86f);
    float text_w = (total + shear * count) * cap;
    float x0 = ((float)width - text_w) * 0.5f;
    float baseline = (float)height * 0.5f + cap * 0.5f;
    float thickness = std::clamp(cap * 0.11f, 3.0f, 14.0f);
    if (std::fabs(shear) > 0.01f) {
        static const int shadow[3] = {8, 10, 12};
        draw_stroke_text(px, width, height, text, x0 + 2.0f, baseline + 2.0f, cap, thickness, shear, shadow, 0.45f);
        draw_stroke_text(px, width, height, text, x0, baseline, cap, thickness, shear, rgb, 1.0f);
    } else {
        draw_text_auto(px, width, height, text, x0, baseline, cap, thickness, rgb, 1.0f);
    }
}

static Img lettering_image_impl(const char* text, int r, int g, int b, float shear) {
    const int width = 1024, height = 256;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    int rgb[3] = {r, g, b};
    fit_text(im.rgba, width, height, text ? text : "", rgb, shear, 28.0f, 26.0f);
    return im;
}

static Img number_image_impl(const char* text, int r, int g, int b) {
    const int width = 512, height = 192;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    int rgb[3] = {r, g, b};
    fit_text(im.rgba, width, height, text ? text : "", rgb, 0.0f, 30.0f, 24.0f);
    return im;
}

static Img small_text_image_impl(const char* text, int r, int g, int b) {
    const int width = 512, height = 96;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    int rgb[3] = {r, g, b};
    fit_text(im.rgba, width, height, text ? text : "", rgb, 0.0f, 18.0f, 14.0f);
    return im;
}

static Img number_plate_image_impl(const char* text, int br, int bg, int bb, int fr, int fg, int fb) {
    const int width = 384, height = 128;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    int bgc[3] = {br, bg, bb};
    int fgc[3] = {fr, fg, fb};
    rounded_plate(im.rgba, width, height, bgc);
    fit_text(im.rgba, width, height, text ? text : "", fgc, 0.0f, 34.0f, 24.0f);
    return im;
}

static Img data_panel_image_impl(const char* heading, const char* number) {
    const int width = 512, height = 320;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    static const int plate[3] = {22, 22, 22};
    rounded_plate(im.rgba, width, height, plate);
    static const int line[3] = {220, 220, 212};
    fill_rect(im.rgba, width, height, 26.0f, 26.0f, (float)width - 26.0f, 30.0f, line, 1.0f);
    static const int ink[3] = {232, 232, 224};
    fit_text(im.rgba, width, height, heading ? heading : "", ink, 0.0f, 32.0f, 160.0f);
    // Cover only the lower half with the number line.
    const int lh = 110;
    std::vector<unsigned char> lower((size_t)width * lh * 4, 0);
    fit_text(lower, width, lh, number ? number : "", ink, 0.0f, 26.0f, 18.0f);
    for (int y = 0; y < lh; y++) {
        for (int x = 0; x < width; x++) {
            size_t s = ((size_t)y * (size_t)width + (size_t)x) * 4;
            size_t d = ((size_t)(150 + y) * (size_t)width + (size_t)x) * 4;
            float a = (float)lower[s + 3] / 255.0f;
            if (a > 0.0f) {
                for (int k = 0; k < 3; k++) {
                    im.rgba[d + k] = (unsigned char)((float)lower[s + k] * a + (float)im.rgba[d + k] * (1.0f - a));
                }
                im.rgba[d + 3] = 255;
            }
        }
    }
    return im;
}

static Img strip_text_image_impl(const char* text, int br, int bg, int bb, int fr, int fg, int fb) {
    const int width = 768, height = 112;
    Img im;
    im.w = width;
    im.h = height;
    im.rgba.assign((size_t)width * (size_t)height * 4, 0);
    int bgc[3] = {br, bg, bb};
    int fgc[3] = {fr, fg, fb};
    rounded_plate(im.rgba, width, height, bgc);
    fit_text(im.rgba, width, height, text ? text : "", fgc, 0.0f, 26.0f, 18.0f);
    return im;
}

}  // namespace

Img hst_livery_image() { return hst_livery_image_impl(); }
Img mk3_livery_image() { return mk3_livery_image_impl(); }
Img hst_lettering_image(bool mirror) { return hst_lettering_image_impl(mirror); }
Img hst_number_image(const char* number) { return hst_number_image_impl(number); }
Img hst_text_image(const char* text, int r, int g, int b) { return hst_text_image_impl(text, r, g, b); }
Img lettering_image(const char* text, int r, int g, int b, float shear) {
    return lettering_image_impl(text, r, g, b, shear);
}
Img number_image(const char* text, int r, int g, int b) { return number_image_impl(text, r, g, b); }
Img small_text_image(const char* text, int r, int g, int b) { return small_text_image_impl(text, r, g, b); }
Img number_plate_image(const char* text, int br, int bg, int bb, int fr, int fg, int fb) {
    return number_plate_image_impl(text, br, bg, bb, fr, fg, fb);
}
Img data_panel_image(const char* heading, const char* number) { return data_panel_image_impl(heading, number); }
Img strip_text_image(const char* text, int br, int bg, int bb, int fr, int fg, int fb) {
    return strip_text_image_impl(text, br, bg, bb, fr, fg, fb);
}

}  // namespace tcore
