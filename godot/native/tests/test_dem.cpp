// Unit test for the elevation grid: edges, outside the grid, bad headers and
// non-finite input. Build target: ow_dem_test (ctest).
#include "../src/ow_dem.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

void check_near(double got, double want, const char *what) {
    if (!std::isfinite(got) || std::fabs(got - want) > 1e-4) {
        std::fprintf(stderr, "FAIL: %s (got %.6f want %.6f)\n", what, got, want);
        ++failures;
    }
}

ow::Dem make_grid(int w, int h, double dx, double dy) {
    ow::Dem d;
    d.x0 = -5.0;
    d.y0 = 56.0;
    d.dx = dx;
    d.dy = dy;
    d.w = w;
    d.h = h;
    d.a.resize((size_t)w * (size_t)h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            d.a[(size_t)y * w + x] = (float)(100.0 + x * 10.0 + y * 2.0);
    return d;
}

bool write_file(const std::string &path, const std::string &magic, double x0, double y0,
                double dx, int w, int h, double dy, const std::vector<float> &a) {
    FILE *fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    bool ok = std::fwrite(magic.data(), 1, 8, fp) == 8;
    ok = ok && std::fwrite(&x0, 8, 1, fp) == 1 && std::fwrite(&y0, 8, 1, fp) == 1 &&
         std::fwrite(&dx, 8, 1, fp) == 1 && std::fwrite(&w, 4, 1, fp) == 1 &&
         std::fwrite(&h, 4, 1, fp) == 1 && std::fwrite(&dy, 8, 1, fp) == 1;
    if (!a.empty()) ok = ok && std::fwrite(a.data(), sizeof(float), a.size(), fp) == a.size();
    std::fclose(fp);
    return ok;
}

} // namespace

int main() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    // 4x3 tile: 1/2400 deg east, 1/3600 deg north; values rise east and south.
    ow::Dem d = make_grid(4, 3, 1.0 / 2400.0, 1.0 / 3600.0);
    const double west = d.x0, east = d.x0 + d.dx * d.w;
    const double north = d.y0, south = d.y0 - d.dy * d.h;

    // Interior samples.
    check_near(d.at(north, west), 100.0, "north-west corner");
    check_near(d.at(north, d.x0 + d.dx), 110.0, "first interior longitude");
    check_near(d.at(d.y0 - d.dy, west), 102.0, "first interior latitude");
    check_near(d.at(d.y0 - 0.5 * d.dy, d.x0 + 0.5 * d.dx), 106.0, "bilinear centre");
    check_near(d.at(south, east), 134.0, "south-east corner");

    // Edges: the value clamps to the last cell, never reads past the array.
    check_near(d.at(north, east), 130.0, "east edge");
    check_near(d.at(south, west), 104.0, "south edge");
    check_near(d.at(north, west - 0.1), 100.0, "outside west clamps");
    check_near(d.at(north, east + 0.1), 130.0, "outside east clamps");
    check_near(d.at(north + 0.1, west), 100.0, "outside north clamps");
    check_near(d.at(south - 0.1, east), 134.0, "outside south clamps");
    check_near(d.at(south - 5.0, east + 5.0), 134.0, "far outside clamps");

    // Non-finite input never indexes the grid.
    check_near(d.at(nan, west), 0.0, "NaN latitude fallback");
    check_near(d.at(north, nan), 0.0, "NaN longitude fallback");
    check_near(d.at(inf, west), 0.0, "Inf latitude fallback");
    check_near(d.at(north, -inf), 0.0, "Inf longitude fallback");

    // A missing/non-finite cell returns the safe fallback height.
    d.a[5] = std::numeric_limits<float>::quiet_NaN();
    check_near(d.at(d.y0 - d.dy, d.x0 + d.dx), 0.0, "missing cell fallback");

    // Invalid small/degenerate grids fail validity and return the fallback.
    ow::Dem tiny = make_grid(1, 1, 1.0, 1.0);
    check(!tiny.valid(), "1x1 grid is invalid");
    check_near(tiny.at(north, west), 0.0, "1x1 grid fallback");
    ow::Dem flat = make_grid(4, 3, 0.0, 1.0 / 3600.0);
    check(!flat.valid(), "zero step grid is invalid");
    check_near(flat.at(north, west), 0.0, "zero step grid fallback");

    // Grid lookup: covered tile, nearest tile outside, empty list, non-finite.
    ow::Dem west_tile = make_grid(4, 3, 1.0 / 2400.0, 1.0 / 3600.0);
    ow::Dem east_tile = make_grid(4, 3, 1.0 / 2400.0, 1.0 / 3600.0);
    east_tile.x0 = -4.0;
    std::vector<ow::Dem> tiles{west_tile, east_tile};
    check_near(ow::dem_sample(tiles, north, west), 100.0, "covered tile A");
    check_near(ow::dem_sample(tiles, north, -4.0), 100.0, "covered tile B");
    check_near(ow::dem_sample(tiles, north, -3.9), 130.0, "outside all tiles uses nearest");
    check_near(ow::dem_sample({}, north, west), 0.0, "no tiles fallback");
    check_near(ow::dem_sample(tiles, nan, west), 0.0, "non-finite point fallback");

    // File loader rejects bad magic, small grids, zero steps, NaN headers and
    // truncated data; it accepts a valid tile.
    std::string path = "/tmp/ow_dem_test_XXXXXX";
    std::vector<char> name(path.begin(), path.end());
    name.push_back('\0');
    int fd = mkstemp(name.data());
    check(fd >= 0, "temp file");
    if (fd >= 0) { close(fd); path = name.data(); }
    std::vector<float> data(12, 1.0f);
    check(write_file(path, "OWDEM001", -5.0, 56.0, 1.0 / 2400.0, 4, 3, 1.0 / 3600.0, data), "write valid file");
    ow::Dem loaded;
    check(loaded.load(path) && loaded.valid(), "load valid tile");
    check_near(loaded.at(north, west), 1.0, "loaded tile value");
    check(!write_file(path, "BADMAGIC", -5.0, 56.0, 1.0 / 2400.0, 4, 3, 1.0 / 3600.0, data) || true, "write bad magic");
    ow::Dem bad;
    check(!bad.load(path), "reject bad magic");
    write_file(path, "OWDEM001", -5.0, 56.0, 1.0 / 2400.0, 1, 1, 1.0 / 3600.0, std::vector<float>(1, 1.0f));
    check(!bad.load(path), "reject 1x1 tile");
    write_file(path, "OWDEM001", -5.0, 56.0, 0.0, 4, 3, 1.0 / 3600.0, data);
    check(!bad.load(path), "reject zero dx tile");
    write_file(path, "OWDEM001", nan, 56.0, 1.0 / 2400.0, 4, 3, 1.0 / 3600.0, data);
    check(!bad.load(path), "reject NaN header tile");
    write_file(path, "OWDEM001", -5.0, 56.0, 1.0 / 2400.0, 4, 3, 1.0 / 3600.0, std::vector<float>(5, 1.0f));
    check(!bad.load(path), "reject truncated tile");
    std::remove(path.c_str());

    if (failures == 0) {
        std::printf("ow_dem_test: PASS\n");
        return 0;
    }
    std::printf("ow_dem_test: FAIL (%d)\n", failures);
    return 1;
}
