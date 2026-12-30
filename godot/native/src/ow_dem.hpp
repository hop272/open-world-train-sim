// Elevation grid (OWDEM001): loading and safe height sampling.
// Pure C++ so the DEM edge tests can run without Godot.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ow {

struct Dem {
    double x0 = 0, y0 = 0, dx = 0, dy = 0;
    int w = 0, h = 0;
    std::vector<float> a;

    bool valid() const {
        return w >= 2 && h >= 2 && std::isfinite(x0) && std::isfinite(y0) &&
               std::isfinite(dx) && std::isfinite(dy) && dx > 0.0 && dy > 0.0 &&
               a.size() >= (size_t)w * (size_t)h;
    }

    bool load(const std::string &path) {
        FILE *fp = std::fopen(path.c_str(), "rb");
        if (!fp) return false;
        char magic[8];
        bool ok = std::fread(magic, 1, 8, fp) == 8 && std::memcmp(magic, "OWDEM001", 8) == 0;
        if (ok) {
            ok = std::fread(&x0, 8, 1, fp) == 1 && std::fread(&y0, 8, 1, fp) == 1 &&
                 std::fread(&dx, 8, 1, fp) == 1 && std::fread(&w, 4, 1, fp) == 1 &&
                 std::fread(&h, 4, 1, fp) == 1 && std::fread(&dy, 8, 1, fp) == 1;
        }
        if (ok) {
            ok = std::isfinite(x0) && std::isfinite(y0) && std::isfinite(dx) && std::isfinite(dy) &&
                 dx > 0.0 && dy > 0.0 && w >= 2 && h >= 2 && w <= 20000 && h <= 20000;
        }
        if (!ok) { std::fclose(fp); return false; }
        a.assign((size_t)w * (size_t)h, 0.0f);
        ok = std::fread(a.data(), sizeof(float), a.size(), fp) == a.size();
        std::fclose(fp);
        if (!ok) { a.clear(); return false; }
        return true;
    }

    bool contains(double lat, double lon) const {
        if (!valid() || !std::isfinite(lat) || !std::isfinite(lon)) return false;
        return lon >= x0 && lon <= x0 + dx * (double)w && lat <= y0 && lat >= y0 - dy * (double)h;
    }

    // Bilinear height at lat/lon. Outside the grid the edge is clamped; a
    // missing or non-finite cell returns 0.0 as the safe fallback height.
    double at(double lat, double lon) const {
        if (!valid() || !std::isfinite(lat) || !std::isfinite(lon)) return 0.0;
        double fx = (lon - x0) / dx;
        double fy = (y0 - lat) / dy;
        if (!std::isfinite(fx) || !std::isfinite(fy)) return 0.0;
        fx = fx < 0.0 ? 0.0 : (fx > (double)w - 1.0 ? (double)w - 1.0 : fx);
        fy = fy < 0.0 ? 0.0 : (fy > (double)h - 1.0 ? (double)h - 1.0 : fy);
        int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
        if (ix < 0) ix = 0;
        if (iy < 0) iy = 0;
        if (ix > w - 2) ix = w - 2;
        if (iy > h - 2) iy = h - 2;
        double tx = fx - ix, ty = fy - iy;
        const float *p = &a[(size_t)iy * (size_t)w + (size_t)ix];
        double v00 = p[0], v10 = p[1], v01 = p[w], v11 = p[w + 1];
        if (!std::isfinite(v00) || !std::isfinite(v10) || !std::isfinite(v01) || !std::isfinite(v11))
            return 0.0;
        return (v00 * (1 - tx) + v10 * tx) * (1 - ty) + (v01 * (1 - tx) + v11 * tx) * ty;
    }
};

// Height from the loaded DEM tiles: the tile that covers the point, else the
// nearest valid tile (with its edge clamped), else the safe 0.0 fallback.
inline double dem_sample(const std::vector<Dem> &dems, double lat, double lon) {
    if (!std::isfinite(lat) || !std::isfinite(lon)) return 0.0;
    for (const Dem &d : dems)
        if (d.contains(lat, lon)) return d.at(lat, lon);
    const Dem *best = nullptr;
    double bd = 1e300;
    for (const Dem &d : dems) {
        if (!d.valid()) continue;
        double clat = d.y0 - 0.5 * d.dy * (double)d.h;
        double clon = d.x0 + 0.5 * d.dx * (double)d.w;
        double dlat = lat - clat, dlon = lon - clon;
        double dd = dlat * dlat + dlon * dlon;
        if (std::isfinite(dd) && dd < bd) { bd = dd; best = &d; }
    }
    return best ? best->at(lat, lon) : 0.0;
}

} // namespace ow
