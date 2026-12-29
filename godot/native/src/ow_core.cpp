// Open World Train Sim - Godot 4 C++ core: data, ground, track and junctions.
#include "ow_core.hpp"
#include "ow_lineside.hpp"
#include "ow/scenery_consts.hpp"

#include <fstream>
#include <iterator>
#include "ow_json.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace ow {

namespace {

// Wall-clock milliseconds for the optional OW_TIMING prepare log.
double ow_now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

constexpr double kPi = 3.14159265358979323846;
inline double rad(double d) { return d * kPi / 180.0; }
inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double smooth(double t) { t = clampd(t, 0.0, 1.0); return t * t * (3 - 2 * t); }

struct V2 {
    double x = 0, z = 0;
};
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.z + b.z}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.z - b.z}; }
inline V2 operator*(V2 a, double k) { return {a.x * k, a.z * k}; }
inline double dot2(V2 a, V2 b) { return a.x * b.x + a.z * b.z; }
inline double len2(V2 a) { return std::sqrt(dot2(a, a)); }
inline V2 norm2(V2 a) {
    double l = len2(a);
    return l > 1e-12 ? V2{a.x / l, a.z / l} : V2{1, 0};
}
inline V2 perp2(V2 a) { return {a.z, -a.x}; } // left of travel (north for east)
inline double dist2(V2 a, V2 b) { return len2(a - b); }

inline Vec3 V3(double x, double y, double z) { return {x, y, z}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline double dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 norm3(Vec3 a) {
    double l = std::sqrt(dot3(a, a));
    return l > 1e-12 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 1, 0};
}

struct Dem {
    double x0 = 0, y0 = 0, dx = 0, dy = 0;
    int w = 0, h = 0;
    std::vector<float> a;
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
        if (!ok || w <= 0 || h <= 0 || w > 20000 || h > 20000) { std::fclose(fp); return false; }
        a.resize((size_t)w * (size_t)h);
        ok = std::fread(a.data(), sizeof(float), a.size(), fp) == a.size();
        std::fclose(fp);
        return ok;
    }
    bool contains(double lat, double lon) const {
        return lon >= x0 && lon <= x0 + dx * w && lat <= y0 && lat >= y0 - dy * h;
    }
    double at(double lat, double lon) const {
        double fx = (lon - x0) / dx;
        double fy = (y0 - lat) / dy;
        fx = clampd(fx, 0.0, (double)w - 1.001);
        fy = clampd(fy, 0.0, (double)h - 1.001);
        int ix = (int)fx, iy = (int)fy;
        double tx = fx - ix, ty = fy - iy;
        const float *p = &a[(size_t)iy * w + ix];
        double v00 = p[0], v10 = p[1], v01 = p[w], v11 = p[w + 1];
        return (v00 * (1 - tx) + v10 * tx) * (1 - ty) + (v01 * (1 - tx) + v11 * tx) * ty;
    }
};

struct RawEdge {
    long long way_id = 0;
    long long start_node = 0, end_node = 0;
    std::vector<V2> pts;
    std::string usage, service;
    bool main_line = false;
    bool tunnel = false;  // bore: part of the route graph, not drawn as an open-air track
};

struct Track {
    std::vector<V2> pts;
    std::vector<double> arc;
    std::vector<double> y; // rail top height at each point
    std::vector<double> s; // route s at each point (for tiles)
    std::vector<V2> tan;   // unit tangent at each point from the full track
    bool connector = false;
    int raw_edge = -1;
    long long start_node = 0, end_node = 0; // 0 = clipped open end
    std::string service, usage;
    double length = 0;
};

struct BoxItem {
    Vec3 c, ax, ay, az;
    float hx, hy, hz;
    double s = 0;
};

} // namespace

struct World::Impl {
    const WorldConfig *cfg = nullptr;
    double mlat = 110574.0, mlon = 70000.0; // metres per degree at the origin
    std::vector<Dem> dems;

    std::vector<RawEdge> raw;
    std::map<long long, std::string> node_tags;
    std::map<long long, std::vector<std::pair<int, bool>>> node_adj; // node -> (raw edge, at start)

    std::vector<Track> tracks;
    std::vector<V2> route_pts; // uniform spacing kRouteStep, s = s0 + i*step
    double route_s0 = 0, route_step = 5.0;
    bool planned_route = false; // route follows a map polyline from start to end
    double route_end_s = 0.0;   // world s of the route end
    std::vector<double> R; // smoothed rail level per route sample index (same spacing)
    double r_s0 = 0, r_step = 5.0;

    // Spatial hash of the route vertices for fast s_of_point() on long routes.
    bool rg_built = false;
    double rg_cell = 64.0, rg_x0 = 0.0, rg_z0 = 0.0;
    double rg_minx = 0.0, rg_maxx = 0.0, rg_minz = 0.0, rg_maxz = 0.0;
    std::unordered_map<long long, std::vector<int>> rg_cells;
    void build_route_grid() {
        rg_built = false;
        rg_cells.clear();
        if (route_pts.size() < 2) return;
        double minx = route_pts[0].x, maxx = route_pts[0].x, minz = route_pts[0].z, maxz = route_pts[0].z;
        for (const V2 &p : route_pts) {
            minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
            minz = std::min(minz, p.z); maxz = std::max(maxz, p.z);
        }
        rg_minx = minx; rg_maxx = maxx; rg_minz = minz; rg_maxz = maxz;
        rg_x0 = minx - rg_cell;
        rg_z0 = minz - rg_cell;
        for (int i = 0; i < (int)route_pts.size(); ++i) {
            long long ix = (long long)std::floor((route_pts[i].x - rg_x0) / rg_cell);
            long long iz = (long long)std::floor((route_pts[i].z - rg_z0) / rg_cell);
            rg_cells[(ix << 32) ^ (iz & 0xffffffffLL)].push_back(i);
        }
        rg_built = true;
    }

    // ground grid in corridor coordinates
    int ns = 0, nt = 0;
    double g_s0 = 0, g_ds = 4;
    int g_ns_uniform = 0; // s columns of the uniform cell grid (without the portal columns)
    std::vector<double> scols; // s coordinate of every grid row (world s; non-uniform at tunnel portals)
    std::vector<double> tcols; // lateral grid coordinates (fine near the route, coarser outward)
    std::vector<owx::RailSpanInfo> spans; // rail bridges and tunnels on the driven line (world s)
    std::vector<double> gh, gn; // ground height and natural height
    std::vector<double> g_wx, g_wz; // world x/z of every grid point
    double g_ref_sign = 1.0;
    bool g_field_built = false;

    // streamed scenery: one state for the whole corridor, each tile builds its own window
    owx::SceneryState *scenery = nullptr;
    std::vector<std::array<double, 3>> scen_excl;     // level crossing exclusions for the scenery
    std::vector<std::array<double, 8>> scen_plat_quads; // platform footprints for the scenery
    ~Impl() {
        if (scenery) owx::scenery_close(scenery);
        scenery = nullptr;
    }

    // streaming tiles along the route
    double tile_len_m = 500.0;
    int tile_n = 0;
    std::vector<int> tile_cut; // ground row index of every tile boundary (tile_n + 1 entries)

    // Segment grid for exact nearest-track queries.
    bool sg_built = false;
    double sg_cell = 64.0, sg_x0 = 0, sg_z0 = 0;
    int sg_nx = 0, sg_nz = 0;
    std::vector<std::vector<std::pair<int, int>>> sg_cells;

    // junction results
    std::vector<BoxItem> steel_boxes;
    std::vector<BoxItem> buffer_boxes;
    std::vector<std::pair<V2, Vec2>> report_dead; // placeholder (unused)

    V2 to_local(double lat, double lon) const { return {(lon - cfg->start_lon) * mlon, -(lat - cfg->start_lat) * mlat}; }
    void to_geo(double x, double z, double &lat, double &lon) const {
        lat = cfg->start_lat - z / mlat;
        lon = cfg->start_lon + x / mlon;
    }
    double dem_at_xy(double x, double z) const {
        double lat, lon;
        to_geo(x, z, lat, lon);
        for (const Dem &d : dems)
            if (d.contains(lat, lon)) return d.at(lat, lon);
        // nearest tile fallback
        for (const Dem &d : dems) return d.at(lat, lon);
        return 0;
    }

    double s_of_point(V2 p, double *out_t = nullptr, V2 *out_dir = nullptr) const {
        if (route_pts.empty()) return 0;
        int best = 0;
        double bd = 1e30;
        if (rg_built) {
            // Nearest route vertex by expanding rings on the route grid; the
            // result is the same as the full scan (ties take the lower index).
            long long cx = (long long)std::floor((p.x - rg_x0) / rg_cell);
            long long cz = (long long)std::floor((p.z - rg_z0) / rg_cell);
            auto proc = [&](long long ix, long long iz) {
                auto it = rg_cells.find((ix << 32) ^ (iz & 0xffffffffLL));
                if (it == rg_cells.end()) return;
                for (int i : it->second) {
                    double dx = route_pts[i].x - p.x, dz = route_pts[i].z - p.z;
                    double d = dx * dx + dz * dz;
                    if (d < bd || (d == bd && i < best)) { bd = d; best = i; }
                }
            };
            for (int r = 0; r < 4000; ++r) {
                if (r == 0) {
                    proc(cx, cz);
                } else {
                    for (long long ix = cx - r; ix <= cx + r; ++ix) { proc(ix, cz - r); proc(ix, cz + r); }
                    for (long long iz = cz - r + 1; iz <= cz + r - 1; ++iz) { proc(cx - r, iz); proc(cx + r, iz); }
                }
                double lim = (double)r * rg_cell;
                if (bd < 1e29 && bd <= lim * lim) break;
            }
        } else {
            for (size_t i = 0; i < route_pts.size(); ++i) {
                double dx = route_pts[i].x - p.x, dz = route_pts[i].z - p.z;
                double d = dx * dx + dz * dz;
                if (d < bd) { bd = d; best = (int)i; }
            }
        }
        double bs = route_s0 + best * route_step, bt = 0;
        V2 bdir{1, 0}, bpos = route_pts[best];
        double bdist = 1e30;
        for (int k = std::max(0, best - 1); k < std::min((int)route_pts.size() - 1, best + 1); ++k) {
            V2 a = route_pts[k], b = route_pts[k + 1];
            V2 ab = b - a;
            double L2 = dot2(ab, ab);
            double u = L2 > 1e-12 ? clampd(dot2(p - a, ab) / L2, 0.0, 1.0) : 0.0;
            V2 q = a + ab * u;
            double d = dist2(p, q);
            if (d < bdist) {
                bdist = d;
                bpos = q;
                bs = route_s0 + (k + u) * route_step;
                bdir = norm2(ab);
            }
        }
        V2 lat = perp2(bdir);
        bt = dot2(p - bpos, lat);
        if (out_t) *out_t = bt;
        if (out_dir) *out_dir = bdir;
        return bs;
    }

    // Interpolated frame along the route at arc length s (extrapolates at the ends).
    void route_frame(double s, V2 &p, V2 &dir, V2 &lat) const {
        int n = (int)route_pts.size();
        if (n == 0) { p = {0, 0}; dir = {1, 0}; lat = perp2(dir); return; }
        double f = (s - route_s0) / route_step;
        if (f <= 0) {
            V2 d = norm2(route_pts[1] - route_pts[0]);
            dir = d; lat = perp2(d);
            p = route_pts[0] + d * (s - route_s0);
            return;
        }
        if (f >= n - 1) {
            V2 d = norm2(route_pts[n - 1] - route_pts[n - 2]);
            dir = d; lat = perp2(d);
            p = route_pts[n - 1] + d * (s - (route_s0 + (n - 1) * route_step));
            return;
        }
        int i = (int)f;
        double u = f - i;
        p = route_pts[i] + (route_pts[i + 1] - route_pts[i]) * u;
        int a = std::max(0, i - 1), b = std::min(n - 1, i + 2);
        dir = norm2(route_pts[b] - route_pts[a]);
        lat = perp2(dir);
    }

    // Build a uniform grid over the track segments (called after the tracks
    // are final). nearest_track() then searches cells outward from the query
    // and returns the same nearest segment as a full scan, only faster.
    void build_seg_grid() {
        sg_built = false;
        double minx = 1e30, maxx = -1e30, minz = 1e30, maxz = -1e30;
        bool any = false;
        for (const Track &tr : tracks) {
            for (const V2 &p : tr.pts) {
                any = true;
                minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
                minz = std::min(minz, p.z); maxz = std::max(maxz, p.z);
            }
        }
        if (!any) return;
        sg_x0 = minx - sg_cell;
        sg_z0 = minz - sg_cell;
        sg_nx = (int)std::ceil((maxx - minx) / sg_cell) + 2;
        sg_nz = (int)std::ceil((maxz - minz) / sg_cell) + 2;
        sg_cells.assign((size_t)sg_nx * (size_t)sg_nz, {});
        for (int ti = 0; ti < (int)tracks.size(); ++ti) {
            const Track &tr = tracks[ti];
            for (int si = 0; si + 1 < (int)tr.pts.size(); ++si) {
                V2 a = tr.pts[si], b = tr.pts[si + 1];
                int x0 = std::max(0, std::min(sg_nx - 1, (int)std::floor((std::min(a.x, b.x) - sg_x0) / sg_cell)));
                int x1 = std::max(0, std::min(sg_nx - 1, (int)std::floor((std::max(a.x, b.x) - sg_x0) / sg_cell)));
                int z0 = std::max(0, std::min(sg_nz - 1, (int)std::floor((std::min(a.z, b.z) - sg_z0) / sg_cell)));
                int z1 = std::max(0, std::min(sg_nz - 1, (int)std::floor((std::max(a.z, b.z) - sg_z0) / sg_cell)));
                for (int ix = x0; ix <= x1; ++ix)
                    for (int iz = z0; iz <= z1; ++iz) sg_cells[(size_t)ix + (size_t)iz * sg_nx].push_back({ti, si});
            }
        }
        sg_built = true;
    }

    // Nearest track: distance d (m) and formation level f (rail top - ballast depth).
    void nearest_track(double x, double z, double *out_d, double *out_f) const {
        double best = 1e30, by = 0;
        if (!sg_built) {
            for (const Track &tr : tracks) {
                for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
                    V2 a = tr.pts[i], b = tr.pts[i + 1];
                    V2 ab = b - a;
                    double L2 = dot2(ab, ab);
                    double u = L2 > 1e-12 ? clampd(dot2(V2{x - a.x, z - a.z}, ab) / L2, 0.0, 1.0) : 0.0;
                    V2 q = a + ab * u;
                    double dx = x - q.x, dz = z - q.z;
                    double d2 = dx * dx + dz * dz;
                    if (d2 < best) { best = d2; by = tr.y[i] * (1 - u) + tr.y[i + 1] * u; }
                }
            }
        } else {
            int best_t = INT_MAX, best_s = INT_MAX;
            int cx = (int)std::floor((x - sg_x0) / sg_cell);
            int cz = (int)std::floor((z - sg_z0) / sg_cell);
            int max_r = std::max(std::max(cx, sg_nx - 1 - cx), std::max(cz, sg_nz - 1 - cz)) + 1;
            auto proc = [&](int ix, int iz) {
                if (ix < 0 || iz < 0 || ix >= sg_nx || iz >= sg_nz) return;
                for (const auto &ref : sg_cells[(size_t)ix + (size_t)iz * sg_nx]) {
                    const Track &tr = tracks[ref.first];
                    const V2 a = tr.pts[ref.second], b = tr.pts[ref.second + 1];
                    V2 ab = b - a;
                    double L2 = dot2(ab, ab);
                    double u = L2 > 1e-12 ? clampd(dot2(V2{x - a.x, z - a.z}, ab) / L2, 0.0, 1.0) : 0.0;
                    V2 q = a + ab * u;
                    double dx = x - q.x, dz = z - q.z;
                    double d2 = dx * dx + dz * dz;
                    if (d2 < best || (d2 == best && (ref.first < best_t || (ref.first == best_t && ref.second < best_s)))) {
                        best = d2;
                        by = tr.y[ref.second] * (1 - u) + tr.y[ref.second + 1] * u;
                        best_t = ref.first;
                        best_s = ref.second;
                    }
                }
            };
            for (int r = 0; r <= max_r; ++r) {
                if (r == 0) {
                    proc(cx, cz);
                } else {
                    for (int ix = cx - r; ix <= cx + r; ++ix) { proc(ix, cz - r); proc(ix, cz + r); }
                    for (int iz = cz - r + 1; iz <= cz + r - 1; ++iz) { proc(cx - r, iz); proc(cx + r, iz); }
                }
                // Every unvisited cell is at least r * cell away from the query.
                double lim = (double)r * sg_cell;
                if (best < 1e29 && best <= lim * lim) break;
            }
        }
        if (out_d) *out_d = best < 1e29 ? std::sqrt(best) : 1e15;
        if (out_f) *out_f = by - cfg->ballast_depth;
    }

    double rail_level(double s) const {
        if (R.empty()) return 0;
        double f = (s - r_s0) / r_step;
        if (f <= 0) return R.front();
        if (f >= (double)R.size() - 1) return R.back();
        int i = (int)f;
        double u = f - i;
        return R[i] * (1 - u) + R[i + 1] * u;
    }

    static V2 track_point(const Track &tr, double arc, double *out_y = nullptr, V2 *out_tan = nullptr) {
        if (tr.pts.empty()) return {0, 0};
        if (arc <= 0) {
            V2 t = norm2(tr.pts.size() > 1 ? tr.pts[1] - tr.pts[0] : V2{1, 0});
            if (out_y) *out_y = tr.y.front();
            if (out_tan) *out_tan = t;
            return tr.pts.front();
        }
        if (arc >= tr.length) {
            V2 t = norm2(tr.pts.size() > 1 ? tr.pts.back() - tr.pts[tr.pts.size() - 2] : V2{1, 0});
            if (out_y) *out_y = tr.y.back();
            if (out_tan) *out_tan = t;
            return tr.pts.back();
        }
        // uniform-ish arc: binary search
        int lo = 0, hi = (int)tr.arc.size() - 1;
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (tr.arc[mid] <= arc) lo = mid; else hi = mid;
        }
        double seg = tr.arc[hi] - tr.arc[lo];
        double u = seg > 1e-9 ? (arc - tr.arc[lo]) / seg : 0.0;
        V2 p = tr.pts[lo] + (tr.pts[hi] - tr.pts[lo]) * u;
        if (out_y) *out_y = tr.y[lo] * (1 - u) + tr.y[hi] * u;
        if (out_tan) *out_tan = norm2(tr.pts[hi] - tr.pts[lo]);
        return p;
    }

    double raw_len(int e) const;
    V2 raw_point(int e, double arc) const;
    V2 raw_tangent(int e, double arc, int dirSign) const;
};

// ---------------------------------------------------------------- loading

// Read a whole file with C stdio. Godot 4.8 links its own static libstdc++,
// so C++ iostream objects (ifstream/ostringstream) must not cross the
// extension boundary: their locale state is split between two libraries.
static bool read_text_file(const std::string &path, std::string &out) {
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    out.clear();
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0) out.append(buf, n);
    bool ok = !std::ferror(fp);
    std::fclose(fp);
    return ok;
}

static bool load_dems(World::Impl &I, const WorldConfig &cfg) {
    DIR *dir = opendir(cfg.cache_dir.c_str());
    if (!dir) return false;
    std::vector<std::string> names;
    while (struct dirent *ent = readdir(dir)) {
        std::string name = ent->d_name;
        if (name.size() > 6 && name.substr(name.size() - 6) == ".owdem") names.push_back(name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    for (const std::string &name : names) {
        Dem d;
        if (d.load(cfg.cache_dir + "/" + name)) I.dems.push_back(std::move(d));
    }
    if (I.dems.empty()) return false;
    bool covers = false;
    for (const Dem &d : I.dems)
        if (d.contains(cfg.start_lat, cfg.start_lon)) covers = true;
    return covers;
}

bool World::load_data() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    // metres per degree (WGS84 series at the start latitude)
    double phi = rad(cfg.start_lat);
    I.mlat = 111132.92 - 559.82 * std::cos(2 * phi) + 1.175 * std::cos(4 * phi);
    I.mlon = 111412.84 * std::cos(phi) - 93.5 * std::cos(3 * phi) + 0.118 * std::cos(5 * phi);

    if (!load_dems(I, cfg)) { error = "no .owdem tile in cache folder covers the start point"; return false; }
    std::string osm_path = cfg.cache_dir + "/osm_" + cfg.area + ".json";
    std::string text;
    if (!read_text_file(osm_path, text)) { error = "missing OSM cache file " + osm_path; return false; }
    JValue root;
    JParser parser(text);
    if (!parser.parse(root)) { error = "bad OSM JSON in " + osm_path; return false; }
    const JValue *els = root.get("elements");
    if (!els || els->type != JValue::Arr) { error = "OSM JSON has no elements"; return false; }

    static const std::set<std::string> dead_keys = {"abandoned", "disused", "dismantled", "razed", "removed", "lifted", "proposed", "construction"};
    auto is_dead = [&](const JValue &tags) {
        for (const char *k : {"abandoned:railway", "disused:railway", "razed:railway", "construction:railway", "proposed:railway", "dismantled:railway", "removed:railway"})
            if (tags.has(k)) return true;
        for (const auto &d : dead_keys) {
            std::string v = tags.s(d.c_str());
            if (v == "yes" || v == "railway") return true;
        }
        return false;
    };

    for (const JValue &e : els->arr) {
        std::string type = e.s("type");
        if (type == "node") {
            const JValue *tags = e.get("tags");
            if (tags) {
                std::string rw = tags->s("railway");
                if (!rw.empty()) I.node_tags[(long long)e.n("id")] = rw;
            }
            continue;
        }
        if (type != "way") continue;
        const JValue *tags = e.get("tags");
        if (!tags) continue;
        std::string rw = tags->s("railway");
        if (rw != "rail" && rw != "light_rail") continue; // live standard-gauge rail only
        std::string gauge = tags->s("gauge");
        if (!gauge.empty() && gauge != "1435") continue;
        std::string service = tags->s("service");
        if (service == "derail" || service == "runaway") continue;
        std::string tunnel = tags->s("tunnel");
        // Tunnel ways stay in the route graph: the route drives into the bore, the ground
        // is raised over it and the scenery builder draws the bore rails and the portals.
        // They are not drawn as open-air tracks (see prepare_tracks).
        bool is_tunnel = !tunnel.empty() && tunnel != "no";
        if (is_dead(*tags)) continue;
        const JValue *nodes = e.get("nodes");
        const JValue *geom = e.get("geometry");
        if (!nodes || !geom || nodes->arr.size() != geom->arr.size() || nodes->arr.size() < 2) continue;
        RawEdge re;
        re.way_id = (long long)e.n("id");
        re.usage = tags->s("usage");
        re.service = service;
        re.main_line = (re.usage == "main" || re.usage == "branch" || re.usage.empty()) && service.empty();
        re.tunnel = is_tunnel;
        for (size_t i = 0; i < nodes->arr.size(); ++i) {
            const JValue &g = geom->arr[i];
            re.pts.push_back(I.to_local(g.n("lat"), g.n("lon")));
        }
        static thread_local std::vector<std::pair<long long, V2>> tmp_nodes;
        tmp_nodes.clear();
        for (size_t i = 0; i < nodes->arr.size(); ++i) tmp_nodes.emplace_back((long long)nodes->arr[i].num, re.pts[i]);

        // Split the way at every node used by more than one way, and at its ends.
        std::unordered_map<long long, int> use;
        for (const auto &kv : tmp_nodes) use[kv.first]++;
        size_t start = 0;
        for (size_t i = 1; i < tmp_nodes.size(); ++i) {
            bool cut = (i == tmp_nodes.size() - 1) || use[tmp_nodes[i].first] > 1;
            if (cut) {
                RawEdge piece;
                piece.way_id = re.way_id;
                piece.usage = re.usage;
                piece.service = re.service;
                piece.main_line = re.main_line;
                piece.tunnel = re.tunnel;
                piece.start_node = tmp_nodes[start].first;
                piece.end_node = tmp_nodes[i].first;
                for (size_t k = start; k <= i; ++k) piece.pts.push_back(tmp_nodes[k].second);
                if (piece.pts.size() >= 2) {
                    int idx = (int)I.raw.size();
                    I.raw.push_back(std::move(piece));
                    I.node_adj[I.raw[idx].start_node].emplace_back(idx, true);
                    I.node_adj[I.raw[idx].end_node].emplace_back(idx, false);
                }
                start = i;
            }
        }
        stats.ways++;
    }
    stats.osm_buffer_stop_nodes = 0;
    for (const auto &kv : I.node_tags)
        if (kv.second == "buffer_stop") stats.osm_buffer_stop_nodes++;
    return !I.raw.empty();
}

// ---------------------------------------------------------------- route

void World::build_route() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    // Planned map route: follow the polyline from the map screen exactly.
    if (cfg.route_lat.size() >= 2 && cfg.route_lon.size() == cfg.route_lat.size()) {
        std::vector<V2> full;
        full.reserve(cfg.route_lat.size());
        for (size_t i = 0; i < cfg.route_lat.size(); ++i)
            full.push_back(I.to_local(cfg.route_lat[i], cfg.route_lon[i]));
        std::vector<double> cum(full.size(), 0.0);
        for (size_t i = 1; i < full.size(); ++i) cum[i] = cum[i - 1] + dist2(full[i - 1], full[i]);
        double total = cum.back();
        if (total < 1.0) { error = "planned route is too short"; return; }
        // The planned route is the whole map route from start to destination.
        // The world streams its tiles along it while the train drives; the
        // ahead window is a streaming window, not a route limit.
        I.planned_route = true;
        double s_lo = 0.0, s_hi = total;
        I.route_s0 = s_lo;
        I.route_step = 5.0;
        I.route_pts.clear();
        auto at = [&](double arc) {
            arc = clampd(arc, 0.0, total);
            size_t lo = 0, hi = cum.size() - 1;
            while (hi - lo > 1) { size_t mid = (lo + hi) / 2; if (cum[mid] <= arc) lo = mid; else hi = mid; }
            double d = cum[hi] - cum[lo];
            double u = d > 1e-9 ? (arc - cum[lo]) / d : 0.0;
            return full[lo] + (full[hi] - full[lo]) * u;
        };
        route.clear();
        for (double s = s_lo; s <= s_hi + 0.01; s += I.route_step) {
            double sc = std::min(s, s_hi);
            I.route_pts.push_back(at(sc));
            RoutePoint rp; rp.s = sc; rp.p = {I.route_pts.back().x, I.route_pts.back().z};
            route.push_back(rp);
        }
        if (route.empty() || route.back().s < s_hi - 0.01) {
            I.route_pts.push_back(at(s_hi));
            RoutePoint rp; rp.s = s_hi; rp.p = {I.route_pts.back().x, I.route_pts.back().z};
            route.push_back(rp);
        }
        stats.route_len = s_hi;
        I.route_end_s = s_hi;
        I.build_route_grid();
        // Rail level profile: DEM along the route, smoothed, then grade limited to 2.5%.
        I.r_s0 = s_lo;
        I.r_step = I.route_step;
        int n = (int)I.route_pts.size();
        I.R.assign(n, 0.0);
        std::vector<double> raw(n);
        double dmin = 1e30, dmax = -1e30;
        for (int i = 0; i < n; ++i) {
            raw[i] = I.dem_at_xy(I.route_pts[i].x, I.route_pts[i].z);
            dmin = std::min(dmin, raw[i]); dmax = std::max(dmax, raw[i]);
        }
        stats.dem_min = dmin; stats.dem_max = dmax;
        const int win = 18;
        for (int i = 0; i < n; ++i) {
            double sum = 0, wsum = 0;
            for (int k = -win; k <= win; ++k) {
                int j = std::min(n - 1, std::max(0, i + k));
                double w = 1.0 - std::abs(k) / (double)(win + 1);
                sum += raw[j] * w; wsum += w;
            }
            I.R[i] = sum / wsum;
        }
        if (cfg.rail_level > -1e8) {
            for (double &v : I.R) v = cfg.rail_level;
            stats.rails_min = stats.rails_max = cfg.rail_level;
            return;
        }
        const double maxGrade = 0.025;
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 1; i < n; ++i) I.R[i] = clampd(I.R[i], I.R[i - 1] - maxGrade * I.r_step, I.R[i - 1] + maxGrade * I.r_step);
            for (int i = n - 2; i >= 0; --i) I.R[i] = clampd(I.R[i], I.R[i + 1] - maxGrade * I.r_step, I.R[i + 1] + maxGrade * I.r_step);
        }
        double rmin = 1e30, rmax = -1e30;
        for (double v : I.R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
        stats.rails_min = rmin; stats.rails_max = rmax;
        return;
    }
    // Heading vector in (east, south).
    V2 hd{std::sin(rad(cfg.heading_deg)), -std::cos(rad(cfg.heading_deg))};

    // Nearest raw edge point to the start point (0,0).
    int bestEdge = -1;
    double bestArc = 0, bestDist = 1e30;
    V2 bestDir{1, 0};
    for (int ei = 0; ei < (int)I.raw.size(); ++ei) {
        const auto &p = I.raw[ei].pts;
        double acc = 0;
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            V2 ab = p[i + 1] - p[i];
            double L = len2(ab);
            double L2 = L * L;
            double u = L2 > 1e-12 ? clampd(-dot2(p[i], ab) / L2, 0.0, 1.0) : 0.0;
            V2 q = p[i] + ab * u;
            double d = len2(q);
            if (d < bestDist) { bestDist = d; bestEdge = ei; bestArc = acc + u * L; bestDir = norm2(ab); }
            acc += L;
        }
    }
    if (bestEdge < 0) { error = "no rail near the start point"; return; }
    double sign0 = dot2(bestDir, hd) >= 0 ? 1.0 : -1.0;
    V2 p0 = I.raw_point(bestEdge, bestArc);

    // Walk the graph from p0 in two directions, always taking the straightest live rail.
    auto walk = [&](int e0, double arc0, double sign, double want) {
        std::vector<V2> out;
        out.push_back(p0);
        int e = e0;
        double arc = arc0;
        double cur = sign;
        double acc = 0;
        V2 arriveDir = (cur > 0) ? I.raw_tangent(e, arc, +1) : I.raw_tangent(e, arc, -1);
        for (int guard = 0; guard < 400 && acc < want; ++guard) {
            const RawEdge &re = I.raw[e];
            double L = I.raw_len(e);
            double endArc = cur > 0 ? L : 0.0;
            // append points between arc and endArc
            std::vector<double> ss;
            double step = 10.0;
            if (cur > 0) {
                for (double a = arc + step; a < endArc; a += step) ss.push_back(a);
            } else {
                for (double a = arc - step; a > endArc; a -= step) ss.push_back(a);
            }
            ss.push_back(endArc);
            for (double a : ss) {
                V2 q = I.raw_point(e, a);
                acc += dist2(out.back(), q);
                out.push_back(q);
            }
            arc = endArc;
            long long node = cur > 0 ? re.end_node : re.start_node;
            auto it = I.node_adj.find(node);
            if (it == I.node_adj.end()) break;
            int nextE = -1; bool nextAtStart = true; double bestScore = -1e9;
            for (const auto &cand : it->second) {
                if (cand.first == e) continue;
                V2 od = cand.second ? I.raw_tangent(cand.first, 0.0, +1) : I.raw_tangent(cand.first, I.raw_len(cand.first), -1);
                double score = dot2(od, arriveDir);
                if (score < -0.2) continue;
                if (I.raw[cand.first].main_line) score += 0.05;
                if (score > bestScore) { bestScore = score; nextE = cand.first; nextAtStart = cand.second; }
            }
            if (nextE < 0) break;
            e = nextE;
            cur = nextAtStart ? 1.0 : -1.0;
            arc = nextAtStart ? 0.0 : I.raw_len(e);
            arriveDir = nextAtStart ? I.raw_tangent(e, 0.0, +1) : I.raw_tangent(e, I.raw_len(e), -1);
        }
        return out;
    };

    std::vector<V2> fwd = walk(bestEdge, bestArc, sign0, cfg.ahead + 120.0);
    std::vector<V2> bwd = walk(bestEdge, bestArc, -sign0, cfg.back + 120.0);
    std::vector<V2> full;
    for (int i = (int)bwd.size() - 1; i >= 1; --i) full.push_back(bwd[i]);
    full.push_back(p0);
    for (size_t i = 1; i < fwd.size(); ++i) full.push_back(fwd[i]);
    // cumulative length of the backward part = arclength of p0 in full
    double sP0 = 0;
    {
        std::vector<V2> bw(bwd.rbegin(), bwd.rend());
        for (size_t i = 0; i + 1 < bw.size(); ++i) sP0 += dist2(bw[i], bw[i + 1]);
    }
    std::vector<double> cum(full.size(), 0.0);
    for (size_t i = 1; i < full.size(); ++i) cum[i] = cum[i - 1] + dist2(full[i - 1], full[i]);
    double total = cum.back();
    double s_lo = -std::min(cfg.back + 90.0, sP0 - 2.0);
    double s_hi = std::min(cfg.ahead + 90.0, total - sP0 - 2.0);
    I.route_s0 = s_lo;
    I.route_step = 5.0;
    I.route_pts.clear();
    auto at = [&](double arc) {
        arc = clampd(arc, 0.0, total);
        size_t lo = 0, hi = cum.size() - 1;
        while (hi - lo > 1) { size_t mid = (lo + hi) / 2; if (cum[mid] <= arc) lo = mid; else hi = mid; }
        double d = cum[hi] - cum[lo];
        double u = d > 1e-9 ? (arc - cum[lo]) / d : 0.0;
        return full[lo] + (full[hi] - full[lo]) * u;
    };
    route.clear();
    for (double s = s_lo; s <= s_hi + 0.01; s += I.route_step) {
        I.route_pts.push_back(at(sP0 + s));
        RoutePoint rp; rp.s = s; rp.p = {I.route_pts.back().x, I.route_pts.back().z};
        route.push_back(rp);
    }
    I.planned_route = false;
    I.route_end_s = s_hi;
    I.build_route_grid();
    stats.route_len = std::max(0.0, s_hi);

    // Rail level profile: DEM along the route, smoothed, then grade limited to 2.5%.
    I.r_s0 = s_lo;
    I.r_step = I.route_step;
    int n = (int)I.route_pts.size();
    I.R.assign(n, 0.0);
    std::vector<double> raw(n);
    double dmin = 1e30, dmax = -1e30;
    for (int i = 0; i < n; ++i) {
        raw[i] = I.dem_at_xy(I.route_pts[i].x, I.route_pts[i].z);
        dmin = std::min(dmin, raw[i]); dmax = std::max(dmax, raw[i]);
    }
    stats.dem_min = dmin; stats.dem_max = dmax;
    const int win = 18; // +-90 m smoothing
    for (int i = 0; i < n; ++i) {
        double sum = 0, wsum = 0;
        for (int k = -win; k <= win; ++k) {
            int j = std::min(n - 1, std::max(0, i + k));
            double w = 1.0 - std::abs(k) / (double)(win + 1);
            sum += raw[j] * w; wsum += w;
        }
        I.R[i] = sum / wsum;
    }
    if (cfg.rail_level > -1e8) {
        for (double &v : I.R) v = cfg.rail_level;
        stats.rails_min = stats.rails_max = cfg.rail_level;
        return;
    }
    const double maxGrade = 0.025;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 1; i < n; ++i) I.R[i] = clampd(I.R[i], I.R[i - 1] - maxGrade * I.r_step, I.R[i - 1] + maxGrade * I.r_step);
        for (int i = n - 2; i >= 0; --i) I.R[i] = clampd(I.R[i], I.R[i + 1] - maxGrade * I.r_step, I.R[i + 1] + maxGrade * I.r_step);
    }
    double rmin = 1e30, rmax = -1e30;
    for (double v : I.R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
    stats.rails_min = rmin; stats.rails_max = rmax;
}

// ---------------------------------------------------------------- helpers on raw edges

double World::Impl::raw_len(int e) const {
    const auto &p = raw[e].pts;
    double a = 0;
    for (size_t i = 0; i + 1 < p.size(); ++i) a += dist2(p[i], p[i + 1]);
    return a;
}
V2 World::Impl::raw_point(int e, double arc) const {
    const auto &p = raw[e].pts;
    if (arc <= 0) return p.front();
    double a = 0;
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        double L = dist2(p[i], p[i + 1]);
        if (arc <= a + L || i + 2 == p.size()) {
            double u = L > 1e-9 ? clampd((arc - a) / L, 0.0, 1.0) : 0.0;
            return p[i] + (p[i + 1] - p[i]) * u;
        }
        a += L;
    }
    return p.back();
}
V2 World::Impl::raw_tangent(int e, double arc, int dirSign) const {
    const auto &p = raw[e].pts;
    double L = raw_len(e);
    double a = clampd(arc + dirSign * 1.5, 0.0, L);
    double b = clampd(arc - dirSign * 1.5, 0.0, L);
    if (std::abs(a - b) < 1e-6) { a = 0; b = L; }
    return norm2(raw_point(e, a) - raw_point(e, b));
}

// ---------------------------------------------------------------- rendering helpers

namespace {
// Add a quad with a chosen outward normal. Corners are given in cyclic order.
void add_quad_n(MeshBuf &m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 n, float u0, float v0, float u1, float v1) {
    Vec3 g = cross3(b - a, c - a);
    if (dot3(g, n) > 0) { std::swap(b, d); } // Godot front faces are clockwise: right-hand normal points inward
    uint32_t base = m.vert_count();
    m.add_vertex(a, n, u0, v0);
    m.add_vertex(b, n, u1, v0);
    m.add_vertex(c, n, u1, v1);
    m.add_vertex(d, n, u0, v1);
    m.add_quad(base, base + 1, base + 2, base + 3);
}

void add_box(MeshBuf &m, const Vec3 &c, Vec3 ax, Vec3 ay, Vec3 az, float hx, float hy, float hz, float uv_scale = 1.0f) {
    ax = norm3(ax); ay = norm3(ay); az = norm3(az);
    Vec3 X = ax * hx, Y = ay * hy, Z = az * hz;
    // +X / -X faces
    add_quad_n(m, c + X - Y - Z, c + X + Y - Z, c + X + Y + Z, c + X - Y + Z, ax, 0, 0, hz * 2 * uv_scale, hy * 2 * uv_scale);
    add_quad_n(m, c - X - Y - Z, c - X + Y - Z, c - X + Y + Z, c - X - Y + Z, ax * -1.0, 0, 0, hz * 2 * uv_scale, hy * 2 * uv_scale);
    // +Y / -Y faces
    add_quad_n(m, c - X + Y - Z, c + X + Y - Z, c + X + Y + Z, c - X + Y + Z, ay, 0, 0, hx * 2 * uv_scale, hz * 2 * uv_scale);
    add_quad_n(m, c - X - Y - Z, c + X - Y - Z, c + X - Y + Z, c - X - Y + Z, ay * -1.0, 0, 0, hx * 2 * uv_scale, hz * 2 * uv_scale);
    // +Z / -Z faces
    add_quad_n(m, c - X - Y + Z, c + X - Y + Z, c + X + Y + Z, c - X + Y + Z, az, 0, 0, hx * 2 * uv_scale, hy * 2 * uv_scale);
    add_quad_n(m, c - X - Y - Z, c + X - Y - Z, c + X + Y - Z, c - X + Y - Z, az * -1.0, 0, 0, hx * 2 * uv_scale, hy * 2 * uv_scale);
}
} // namespace

// ---------------------------------------------------------------- clipping

namespace {
struct Piece {
    std::vector<V2> pts;
    bool has_start = false, has_end = false;
};
} // namespace

// Liang-Barsky: clip segment a-b to an axis-aligned rectangle.
static bool clip_seg_rect(V2 a, V2 b, double x0, double x1, double z0, double z1, V2 &oa, V2 &ob) {
    double t0 = 0.0, t1 = 1.0;
    double dx = b.x - a.x, dz = b.z - a.z;
    const double p[4] = {-dx, dx, -dz, dz};
    const double q[4] = {a.x - x0, x1 - a.x, a.z - z0, z1 - a.z};
    for (int i = 0; i < 4; ++i) {
        if (std::abs(p[i]) < 1e-12) {
            if (q[i] < 0) return false;
            continue;
        }
        double r = q[i] / p[i];
        if (p[i] < 0) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
    }
    oa = a + (b - a) * t0;
    ob = a + (b - a) * t1;
    return true;
}

static std::vector<Piece> clip_edge(const World::Impl &I, const RawEdge &re, double s_lo, double s_hi, double t_max) {
    std::vector<Piece> out;
    if (re.pts.size() < 2) return out;
    // Fast reject the parts of the way that are nowhere near the route before
    // densifying: Overpass returns whole ways, so a rail way can run far past
    // the fetched corridor.
    const bool use_grid = I.rg_built;
    const double margin = t_max + 12.0;
    const double bx0 = I.rg_minx - margin, bx1 = I.rg_maxx + margin;
    const double bz0 = I.rg_minz - margin, bz1 = I.rg_maxz + margin;
    auto inside = [&](V2 p) {
        double t = 0;
        double s = I.s_of_point(p, &t);
        return s >= s_lo && s <= s_hi && std::abs(t) <= t_max && p.x > -1e6;
    };
    // Split the raw way into runs of segments that touch the expanded route box.
    std::vector<std::vector<V2>> runs;
    bool open_run = false;
    for (size_t i = 0; i + 1 < re.pts.size(); ++i) {
        V2 a = re.pts[i], b = re.pts[i + 1];
        if (use_grid) {
            if (std::max(a.x, b.x) < bx0 || std::min(a.x, b.x) > bx1 || std::max(a.z, b.z) < bz0 ||
                std::min(a.z, b.z) > bz1) {
                open_run = false;
                continue;
            }
        }
        V2 ca = a, cb = b;
        if (use_grid && !clip_seg_rect(a, b, bx0, bx1, bz0, bz1, ca, cb)) {
            open_run = false;
            continue;
        }
        if (!open_run) {
            runs.emplace_back();
            runs.back().push_back(ca);
            open_run = true;
        } else {
            V2 &last = runs.back().back();
            if (dist2(last, ca) > 1e-6) runs.back().push_back(ca);
        }
        runs.back().push_back(cb);
        if (!(cb.x == b.x && cb.z == b.z)) open_run = false; // clipped at the box edge
    }
    for (const std::vector<V2> &run : runs) {
        // densify to <= 4 m so clipping follows the real shape
        std::vector<V2> pts;
        for (size_t i = 0; i + 1 < run.size(); ++i) {
            V2 a = run[i], b = run[i + 1];
            double L = dist2(a, b);
            if (L < 1e-9) continue;
            int n = std::max(1, (int)std::ceil(L / 4.0));
            for (int k = 0; k < n; ++k) pts.push_back(a + (b - a) * (k / (double)n));
        }
        pts.push_back(run.back());
        if (pts.size() < 2) continue;
        const bool run_at_start = run.front().x == re.pts.front().x && run.front().z == re.pts.front().z;
        const bool run_at_end = run.back().x == re.pts.back().x && run.back().z == re.pts.back().z;
        Piece cur;
        bool open = false;
        bool prev_in = inside(pts[0]);
        auto push_pt = [&](V2 p) { cur.pts.push_back(p); };
        auto close = [&](bool reachedEnd) {
            if (cur.pts.size() >= 2) {
                Piece pc = cur;
                if (cur.pts.back().x == re.pts.back().x && cur.pts.back().z == re.pts.back().z) pc.has_end = true;
                (void)reachedEnd;
                out.push_back(std::move(pc));
            }
            cur = Piece();
            open = false;
        };
        if (prev_in) {
            push_pt(pts[0]);
            cur.has_start = run_at_start;
            open = true;
        }
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            V2 a = pts[i], b = pts[i + 1];
            bool ina = prev_in, inb = inside(b);
            if (ina && inb) {
                push_pt(b);
            } else if (ina && !inb) {
                double lo = 0, hi = 1;
                for (int k = 0; k < 14; ++k) { double mid = (lo + hi) / 2; if (inside(a + (b - a) * mid)) lo = mid; else hi = mid; }
                push_pt(a + (b - a) * lo);
                close(false);
            } else if (!ina && inb) {
                double lo = 0, hi = 1;
                for (int k = 0; k < 14; ++k) { double mid = (lo + hi) / 2; if (!inside(a + (b - a) * mid)) lo = mid; else hi = mid; }
                cur = Piece();
                push_pt(a + (b - a) * hi);
                push_pt(b);
                open = true;
            } else {
                bool mid_in = inside((a + b) * 0.5);
                if (mid_in) {
                    double lo = 0, hi = 0.5;
                    for (int k = 0; k < 12; ++k) { double mid = (lo + hi) / 2; if (!inside(a + (b - a) * mid)) lo = mid; else hi = mid; }
                    V2 e1 = a + (b - a) * hi;
                    double lo2 = 0.5, hi2 = 1;
                    for (int k = 0; k < 12; ++k) { double mid = (lo2 + hi2) / 2; if (inside(a + (b - a) * mid)) lo2 = mid; else hi2 = mid; }
                    V2 e2 = a + (b - a) * lo2;
                    cur = Piece();
                    push_pt(e1); push_pt(e2);
                    close(false);
                }
            }
            prev_in = inb;
        }
        if (open) {
            if (!run_at_end) {
                // run was clipped at the box edge; close it like a corridor exit
                close(false);
            } else {
                close(true);
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- prepare tracks

static void prepare_tracks(World::Impl &I, const WorldConfig &cfg) {
    const double tm0 = ow_now_ms();
    double tm_clip = 0, tm_pts = 0, tm_y = 0;
    I.tracks.clear();
    double s_lo = I.planned_route ? (I.route_s0 - 20.0) : (-cfg.back - 20.0);
    double s_hi = I.planned_route ? (I.route_end_s + 20.0) : (cfg.ahead + 20.0);
    for (int ei = 0; ei < (int)I.raw.size(); ++ei) {
        const RawEdge &re = I.raw[ei];
        if (re.tunnel) continue;  // bores are under the hill: the scenery bore carries the track
        double c0 = ow_now_ms();
        std::vector<Piece> pieces = clip_edge(I, re, s_lo, s_hi, cfg.track_half);
        tm_clip += ow_now_ms() - c0;
        for (Piece &pc : pieces) {
            if (pc.pts.size() < 2) continue;
            // resample to ~3 m
            Track tr;
            tr.raw_edge = ei;
            tr.service = re.service;
            tr.usage = re.usage;
            tr.start_node = pc.has_start ? re.start_node : 0;
            tr.end_node = pc.has_end ? re.end_node : 0;
            std::vector<V2> rawp;
            double acc = 0;
            rawp.push_back(pc.pts[0]);
            for (size_t i = 0; i + 1 < pc.pts.size(); ++i) {
                V2 a = pc.pts[i], b = pc.pts[i + 1];
                double L = dist2(a, b);
                if (L < 1e-6) continue;
                int n = std::max(1, (int)std::ceil(L / 3.0));
                for (int k = 1; k <= n; ++k) rawp.push_back(a + (b - a) * (k / (double)n));
            }
            (void)acc;
            // drop duplicate consecutive points
            tr.pts.clear();
            for (V2 q : rawp) {
                if (tr.pts.empty() || dist2(tr.pts.back(), q) > 0.05) tr.pts.push_back(q);
            }
            if (tr.pts.size() < 2) continue;
            // Make the first/last points match the exact node positions for joins.
            if (pc.has_start) tr.pts.front() = re.pts.front();
            if (pc.has_end) tr.pts.back() = re.pts.back();
            // if clipping created an interior piece (no original ends), start/end nodes stay 0
            tr.arc.assign(tr.pts.size(), 0.0);
            for (size_t i = 1; i < tr.pts.size(); ++i) tr.arc[i] = tr.arc[i - 1] + dist2(tr.pts[i - 1], tr.pts[i]);
            tr.length = tr.arc.back();
            if (tr.length < 0.8) continue;
            tr.y.resize(tr.pts.size());
            double y0 = ow_now_ms();
            for (size_t i = 0; i < tr.pts.size(); ++i) {
                double s = I.s_of_point(tr.pts[i]);
                tr.y[i] = I.rail_level(s);
            }
            tm_y += ow_now_ms() - y0;
            I.tracks.push_back(std::move(tr));
        }
    }
    if (std::getenv("OW_TIMING"))
        std::fprintf(stderr, "[ow_timing] prepare_tracks: raw=%d tracks=%d clip=%.0f y=%.0f total=%.0f ms\n", (int)I.raw.size(),
                     (int)I.tracks.size(), tm_clip, tm_y, ow_now_ms() - tm0);
    (void)tm_pts;
}

// ---------------------------------------------------------------- junctions

static void build_junctions(World &W, World::Impl &I, const WorldConfig &cfg) {
    // node -> number of track ends at that node
    std::map<long long, int> end_count;
    for (const Track &tr : I.tracks) {
        if (tr.start_node) end_count[tr.start_node]++;
        if (tr.end_node) end_count[tr.end_node]++;
    }
    for (const auto &kv : end_count)
        if (kv.second >= 2) W.stats.shared_junctions++;

    struct Loose {
        int track;
        bool at_start;
        long long node;
        V2 q, bdir; // end point, direction pointing INTO the end
        double y;
    };
    std::vector<Loose> loose;
    for (int ti = 0; ti < (int)I.tracks.size(); ++ti) {
        const Track &tr = I.tracks[ti];
        for (int side = 0; side < 2; ++side) {
            bool at_start = side == 0;
            long long node = at_start ? tr.start_node : tr.end_node;
            if (!node) continue;
            if (end_count[node] != 1) continue;
            V2 q = at_start ? tr.pts.front() : tr.pts.back();
            double back = std::min(6.0, tr.length * 0.5);
            V2 inner = I.track_point(tr, at_start ? back : tr.length - back);
            V2 bdir = norm2(q - inner);
            double y = at_start ? tr.y.front() : tr.y.back();
            loose.push_back({ti, at_start, node, q, bdir, y});
        }
    }
    W.stats.loose_ends = (int)loose.size();

    for (const Loose &L : loose) {
        const Track &src = I.tracks[L.track];
        // nearest point on any other track
        double best = 1e30;
        int bt = -1, bseg = -1;
        double bu = 0;
        for (int tj = 0; tj < (int)I.tracks.size(); ++tj) {
            const Track &tg = I.tracks[tj];
            if (tj == L.track) continue;
            if (tg.start_node == L.node || tg.end_node == L.node) continue;
            if (src.raw_edge >= 0 && tg.raw_edge == src.raw_edge) continue;
            for (size_t i = 0; i + 1 < tg.pts.size(); ++i) {
                V2 a = tg.pts[i], b = tg.pts[i + 1];
                V2 ab = b - a;
                double L2 = dot2(ab, ab);
                double u = L2 > 1e-12 ? clampd(dot2(L.q - a, ab) / L2, 0.0, 1.0) : 0.0;
                V2 q = a + ab * u;
                double d = dist2(L.q, q);
                if (d < best) { best = d; bt = tj; bseg = (int)i; bu = u; }
            }
        }
        bool tagged_buffer = false;
        auto it = I.node_tags.find(L.node);
        if (it != I.node_tags.end() && it->second == "buffer_stop") tagged_buffer = true;

        const bool dbg_j = std::getenv("OW_DEBUG_JUNCTIONS") != nullptr;
        const bool as_buffer = (bt < 0 || best > cfg.join_radius || tagged_buffer);
        if (dbg_j)
            std::printf("[owj] node=%lld at %.1f,%.1f tagged=%d nearest=%.1f way=%d -> %s\n", L.node, L.q.x,
                        L.q.z, tagged_buffer ? 1 : 0, best < 1e29 ? best : -1.0,
                        bt >= 0 ? (I.tracks[bt].raw_edge >= 0 && I.tracks[bt].raw_edge < (int)I.raw.size() ? I.raw[I.tracks[bt].raw_edge].way_id : -1) : 0,
                        as_buffer ? "BUFFER" : "JOIN");
        if (as_buffer) {
            // true dead end (a mapped buffer stop, or no other track within reach): buffer stop
            W.stats.dead_ends++;
            V2 B = L.bdir;
            V2 lat = perp2(B);
            Vec3 up{0, 1, 0};
            Vec3 along{B.x, 0, B.z}, across{lat.x, 0, lat.z};
            V2 c2 = L.q - B * 0.55;
            double bs = I.s_of_point(c2);
            Vec3 beam_c{c2.x, L.y + 0.62, c2.z};
            I.buffer_boxes.push_back(BoxItem{beam_c, across, up, along, 1.15f, 0.21f, 0.13f, bs});
            for (double sd : {-0.95, 0.95}) {
                V2 p2 = c2 + lat * sd;
                Vec3 pc{p2.x, (L.y - cfg.ballast_depth + L.y + 0.95) * 0.5, p2.z};
                I.buffer_boxes.push_back(BoxItem{pc, across, up, along, 0.085f, (0.95f + (float)cfg.ballast_depth) * 0.5f, 0.085f, bs});
            }
            W.stats.buffer_stops++;
            if (tagged_buffer) W.stats.osm_buffer_stops++;
            continue;
        }

        // near end beside another drivable track: join it with a turnout
        const Track &tg = I.tracks[bt];
        V2 P = I.track_point(tg, tg.arc[bseg]) + (tg.pts[bseg + 1] - tg.pts[bseg]) * bu;
        V2 T = norm2(tg.pts[bseg + 1] - tg.pts[bseg]);
        double target_arc = tg.arc[bseg] + (tg.arc[bseg + 1] - tg.arc[bseg]) * bu;
        double target_y = tg.y[bseg] * (1 - bu) + tg.y[bseg + 1] * bu;
        V2 C = L.bdir * -1.0; // direction that enters the branch and runs away from the end
        V2 D = dot2(T, C) >= 0 ? T : T * -1.0;
        V2 perpD = perp2(D);
        double q_lat = dot2(L.q - P, perpD);
        double sgn = q_lat >= 0 ? 1.0 : -1.0;
        V2 n = perpD * sgn;
        double d_lat = std::abs(q_lat);
        double q_long = dot2(L.q - P, D);
        double g = cfg.gauge;
        if (d_lat < 0.6) {
            // The end lies on the other track's centreline: the two rails already meet.
            W.stats.near_joins++;
            W.stats.shared_junctions++;
            continue;
        }
        double L_pre = clampd(10.0 + 9.0 * std::max(d_lat, 0.5), 12.0, 55.0);
        if (q_long < 0) L_pre = std::max(L_pre, -q_long + 12.0);
        V2 A = P - D * L_pre + n * g;
        V2 Q = L.q;
        // Hermite curve A -> Q, tangents D and C
        double chord = dist2(Q, A);
        double m = 0.55 * chord;
        std::vector<V2> cp;
        const int N = 48;
        for (int i = 0; i <= N; ++i) {
            double t = i / (double)N;
            double t2 = t * t, t3 = t2 * t;
            double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
            V2 p = A * h00 + D * (m * h10) + Q * h01 + C * (m * h11);
            if (cp.empty() || dist2(cp.back(), p) > 0.05) cp.push_back(p);
        }
        // resample the connector every 2 m
        Track ct;
        ct.connector = true;
        ct.raw_edge = -1;
        ct.service = src.service;
        ct.usage = src.usage;
        double acc = 0, next_arc = 2.0;
        ct.pts.push_back(cp[0]);
        for (size_t i = 0; i + 1 < cp.size(); ++i) {
            V2 a = cp[i], b = cp[i + 1];
            double len = dist2(a, b);
            if (len < 1e-6) continue;
            while (next_arc <= acc + len) {
                V2 p = a + (b - a) * ((next_arc - acc) / len);
                if (dist2(ct.pts.back(), p) > 0.05) ct.pts.push_back(p);
                next_arc += 2.0;
            }
            acc += len;
        }
        if (dist2(ct.pts.back(), cp.back()) > 0.05) ct.pts.push_back(cp.back());
        else ct.pts.back() = cp.back();
        if (ct.pts.size() < 4) {
            W.stats.dead_ends++;
            continue; // degenerate; treat as nothing to draw
        }
        ct.arc.assign(ct.pts.size(), 0.0);
        for (size_t i = 1; i < ct.pts.size(); ++i) ct.arc[i] = ct.arc[i - 1] + dist2(ct.pts[i - 1], ct.pts[i]);
        ct.length = ct.arc.back();
        ct.y.resize(ct.pts.size());
        for (size_t i = 0; i < ct.pts.size(); ++i) ct.y[i] = I.rail_level(I.s_of_point(ct.pts[i]));
        int ct_idx = (int)I.tracks.size();

        W.stats.near_joins++;
        W.stats.frogs++;

        // Common crossing (frog) under the crossing point: on the target rail on the branch side.
        V2 frog_c2 = A - n * (g * 0.5);
        Vec3 frog_c{frog_c2.x, target_y - 0.035, frog_c2.z};
        I.steel_boxes.push_back(BoxItem{frog_c, Vec3{D.x, 0, D.z}, Vec3{0, 1, 0}, Vec3{n.x, 0, n.z}, 0.85f, 0.085f, 0.17f, I.s_of_point(frog_c2)});
        if (I.tracks.size() > 0) I.tracks[bt].pts[bseg].x += 0.0; // no-op keeps references valid
        // Check rail on the target, 3.2 m each side of the frog, in the four-foot opposite the branch.
        {
            const Track &tgt = I.tracks[bt];
            double lat_off = -sgn * (g * 0.5 - 0.07);
            double startArc = std::max(0.0, target_arc - 3.2);
            double endArc = std::min(tgt.length, target_arc + 3.2);
            if (endArc - startArc > 0.5) {
                int nseg = std::max(1, (int)std::ceil((endArc - startArc) / 2.0));
                for (int k = 0; k < nseg; ++k) {
                    double a0 = startArc + (endArc - startArc) * k / nseg;
                    double a1 = startArc + (endArc - startArc) * (k + 1) / nseg;
                    double am = (a0 + a1) * 0.5;
                    double yy = 0; V2 tan;
                    V2 mid = I.track_point(tgt, am, &yy, &tan);
                    V2 l2 = perp2(tan);
                    V2 c2 = mid + l2 * lat_off;
                    I.steel_boxes.push_back(BoxItem{Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((a1 - a0) * 0.5), 0.045f, 0.035f, I.s_of_point(c2)});
                }
                W.stats.check_rails++;
            }
        }
        // Check rail on the connector just past the frog.
        {
            double lat_off = -sgn * (g * 0.5 - 0.07);
            double a0 = 0.6, a1 = std::min(ct.length, 4.6);
            if (a1 - a0 > 0.5) {
                int nseg = std::max(1, (int)std::ceil((a1 - a0) / 2.0));
                for (int k = 0; k < nseg; ++k) {
                    double b0 = a0 + (a1 - a0) * k / nseg;
                    double b1 = a0 + (a1 - a0) * (k + 1) / nseg;
                    double am = (b0 + b1) * 0.5;
                    double yy = 0; V2 tan;
                    V2 mid = I.track_point(ct, am, &yy, &tan);
                    V2 l2 = perp2(tan);
                    V2 c2 = mid + l2 * lat_off;
                    I.steel_boxes.push_back(BoxItem{Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((b1 - b0) * 0.5), 0.045f, 0.035f, I.s_of_point(c2)});
                }
                W.stats.check_rails++;
            }
        }
        I.tracks.push_back(std::move(ct));
        (void)ct_idx;
    }
}

// ---------------------------------------------------------------- ground

double World::natural_height(double x, double z) const { return impl_ ? impl_->dem_at_xy(x, z) : 0.0; }

double World::ground_height(double x, double z) const {
    const Impl &I = *impl_;
    if (I.ns > 1 && I.nt > 1 && (int)I.scols.size() == I.ns) {
        double t = 0;
        double s = I.s_of_point({x, z}, &t);
        if (s >= I.scols.front() && s <= I.scols.back() && t >= I.tcols.front() && t <= I.tcols.back()) {
            auto is = std::upper_bound(I.scols.begin(), I.scols.end(), s);
            int i = std::min(I.ns - 2, std::max(0, (int)(is - I.scols.begin()) - 1));
            double us = (s - I.scols[i]) / (I.scols[i + 1] - I.scols[i]);
            auto it = std::upper_bound(I.tcols.begin(), I.tcols.end(), t);
            int j = std::min(I.nt - 2, std::max(0, (int)(it - I.tcols.begin()) - 1));
            double ut = (t - I.tcols[j]) / (I.tcols[j + 1] - I.tcols[j]);
            auto H = [&](int a, int b) { return I.gh[(size_t)a * I.nt + b]; };
            // Interpolate on the same triangles the ground mesh uses (quad split
            // along the diagonal a(i,j) - c(i+1,j+1)), so anything placed on
            // ground_height() sits exactly on the rendered terrain.
            if (us >= ut) return H(i, j) + (H(i + 1, j) - H(i, j)) * us + (H(i + 1, j + 1) - H(i + 1, j)) * ut;
            return H(i, j) + (H(i + 1, j + 1) - H(i, j + 1)) * us + (H(i, j + 1) - H(i, j)) * ut;
        }
    }
    return ground_rule(x, z);
}

double World::ground_rule(double x, double z) const {
    // Point rule (the mesh applies the same rule along each lateral profile so
    // steep DEM slopes are graded back to 1 : side_slope from the ballast toe).
    const Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    double natural = I.dem_at_xy(x, z);
    if (I.tracks.empty()) return natural;
    double d = 0, f = 0;
    I.nearest_track(x, z, &d, &f);
    if (d <= cfg.flat_half) return f; // flat formation strip under the ballast
    double rise = (d - cfg.flat_half) / cfg.side_slope; // 1 : 2.5 from the ballast toe, no shelf
    return clampd(natural, f - rise, f + rise);
}

// Global terrain height field: formation strip, 1:2.5 side slopes, DEM blend.
// Runs once per world; the mesh is emitted per tile from these arrays so the
// rows shared by two tiles (and their normals) are the same numbers.
static void build_ground_field_impl(World::Impl &I, const WorldConfig &cfg, WorldStats &stats) {
    double cell = cfg.ground_cell;
    double s0 = I.planned_route ? (I.route_s0 - 80.0) : (-cfg.back - 80.0);
    double s1 = I.planned_route ? (I.route_end_s + 30.0) : (cfg.ahead + 30.0);
    double fine_half = std::min(cfg.ground_fine_half, cfg.ground_half);
    I.g_s0 = s0; I.g_ds = cell;
    // s columns: uniform cell, plus two columns at every tunnel portal plane
    // (portal s +- 0.04 m) so the ground steps from the cutting up to the hill over
    // the bore in one thin row pair, and the tunnel mouth can stay open between them.
    {
        std::vector<double> sc;
        int ncol = (int)std::ceil((s1 - s0) / cell) + 1;
        I.g_ns_uniform = ncol;
        for (int i = 0; i < ncol; ++i) sc.push_back(s0 + i * cell);
        for (const owx::RailSpanInfo &sp : I.spans) {
            if (sp.kind != 1) continue;
            for (double e : {sp.s0, sp.s1}) {
                for (double off : {-0.04, 0.04}) {
                    double v = e + off;
                    if (v > s0 + 0.5 && v < s1 - 0.5) sc.push_back(v);
                }
            }
        }
        std::sort(sc.begin(), sc.end());
        I.scols.clear();
        for (double v : sc)
            if (I.scols.empty() || v - I.scols.back() > 0.02) I.scols.push_back(v);
        I.ns = (int)I.scols.size();
    }
    // Lateral grid: fine cells near the route so every track keeps its flat formation strip,
    // then growing cells out to the edge of the loaded ground.
    {
        std::vector<double> half;
        half.push_back(0.0);
        double t = 0.0, step = cfg.ground_fine_cell;
        while (t < cfg.ground_half - 1e-6) {
            double next = t + step;
            if (t < fine_half && next > fine_half) next = fine_half;
            if (next > cfg.ground_half) next = cfg.ground_half;
            half.push_back(next);
            t = next;
            if (t >= fine_half - 1e-9) step = std::min(step * 1.3, 12.0);
        }
        I.tcols.clear();
        for (int k = (int)half.size() - 1; k >= 1; --k) I.tcols.push_back(-half[k]);
        for (size_t k = 0; k < half.size(); ++k) I.tcols.push_back(half[k]);
        I.nt = (int)I.tcols.size();
    }
    I.gh.assign((size_t)I.ns * I.nt, 0.0);
    I.gn.assign((size_t)I.ns * I.nt, 0.0);
    I.g_wx.assign((size_t)I.ns * I.nt, 0.0);
    I.g_wz.assign((size_t)I.ns * I.nt, 0.0);
    std::vector<double> &wx = I.g_wx, &wz = I.g_wz;
    double cut_max = 0, fill_max = 0;
    // Terrain rule (general, no place data):
    //  * flat formation at f = rail top - ballast depth from every track centre to the ballast toe;
    //  * outside the toe the ground is the real DEM, limited so that it never rises or falls
    //    faster than 1 : side_slope (1 : 2.5) along the lateral profile. Steep DEM banks are cut
    //    back to a 1 : 2.5 slope and the slope blends back to the DEM where the DEM is gentler.
    //  * a hard cap from the nearest track stops the lateral grid from exceeding 1 : 2.5 where
    //    tracks are not parallel to the grid.
    std::vector<double> row(static_cast<size_t>(I.nt));
    std::vector<char> flat(static_cast<size_t>(I.nt));
    std::vector<double> drow(static_cast<size_t>(I.nt)), frow(static_cast<size_t>(I.nt));
    // Rail structures on the driven line (Rust rules):
    //  * tunnel: every ground point over the bore is raised to hill cover (rail + 8.1 m);
    //  * bridge: the terrain stays the raw valley, capped below the deck underside.
    auto span_at = [&](double s, int kind) -> const owx::RailSpanInfo * {
        for (const owx::RailSpanInfo &sp : I.spans)
            if (sp.kind == kind && s > sp.s0 + 1e-6 && s < sp.s1 - 1e-6) return &sp;
        return nullptr;
    };
    // Rows are independent (each row only sweeps along its own lateral profile),
    // so long routes build the height field on several threads. Every row writes
    // its own slice, so the numbers are the same as a single-threaded build.
    auto process_row = [&](int i, double &lcut, double &lfill, std::vector<double> &row,
                           std::vector<char> &flat, std::vector<double> &drow, std::vector<double> &frow) {
        double s = I.scols[i];
        V2 rp, dir, lat;
        I.route_frame(s, rp, dir, lat);
        const owx::RailSpanInfo *tun = span_at(s, 1);
        const owx::RailSpanInfo *brg = span_at(s, 0);
        if (tun || brg) {
            double cover = I.rail_level(s) + scenery_const::kTunnelCover;
            double cap = I.rail_level(s) - scenery_const::kDeckTopDrop - scenery_const::kDeckThick - 0.35;
            for (int j = 0; j < I.nt; ++j) {
                double t = I.tcols[j];
                double x = rp.x + lat.x * t, z = rp.z + lat.z * t;
                size_t id = (size_t)i * I.nt + j;
                wx[id] = x; wz[id] = z;
                double nat = I.dem_at_xy(x, z);
                I.gn[id] = nat;
                drow[j] = 0; frow[j] = 0; flat[j] = 1;
                if (tun) {
                    // Rust tunnel rule: raise the ground to the bore apex plus roof cover
                    // over the bore width, then blend back to the natural hillside.
                    double capc = std::max(nat, cover);
                    double d = std::fabs(t);
                    if (d <= scenery_const::kTunnelCoverHalfW) {
                        row[j] = capc;
                    } else {
                        double u = std::min(1.0, (d - scenery_const::kTunnelCoverHalfW) / scenery_const::kTunnelCoverBlend);
                        double sm = u * u * (3.0 - 2.0 * u);
                        row[j] = capc + (nat - capc) * sm;
                    }
                } else {
                    row[j] = std::min(nat, cap);
                }
            }
            for (int j = 0; j < I.nt; ++j) {
                size_t id = (size_t)i * I.nt + j;
                double nat = I.gn[id];
                I.gh[id] = row[j];
                lcut = std::max(lcut, nat - row[j]);
                lfill = std::max(lfill, row[j] - nat);
            }
            return;
        }
        bool any_flat = false;
        for (int j = 0; j < I.nt; ++j) {
            double t = I.tcols[j];
            double x = rp.x + lat.x * t, z = rp.z + lat.z * t;
            size_t id = (size_t)i * I.nt + j;
            wx[id] = x; wz[id] = z;
            double nat = I.dem_at_xy(x, z);
            I.gn[id] = nat;
            double d = 0, f = 0;
            I.nearest_track(x, z, &d, &f);
            drow[j] = d; frow[j] = f;
            if (d <= cfg.flat_half) {
                flat[j] = 1; any_flat = true; row[j] = f;
            } else {
                flat[j] = 0; row[j] = nat;
            }
        }
        if (!any_flat) {
            for (int j = 0; j < I.nt; ++j) {
                double rise = (drow[j] - cfg.flat_half) / cfg.side_slope;
                row[j] = clampd(row[j], frow[j] - rise, frow[j] + rise);
            }
        } else {
            // Sweeps use the true world distance between neighbouring columns, so the
            // 1 : side_slope limit holds in metres even where rows converge on a curve.
            for (int round = 0; round < 4; ++round) {
                for (int j = 1; j < I.nt; ++j) {
                    if (flat[j]) continue;
                    size_t id = (size_t)i * I.nt + j, idp = id - 1;
                    double ds = std::sqrt((wx[id] - wx[idp]) * (wx[id] - wx[idp]) +
                                          (wz[id] - wz[idp]) * (wz[id] - wz[idp])) / cfg.side_slope;
                    row[j] = clampd(row[j], row[j - 1] - ds, row[j - 1] + ds);
                }
                for (int j = I.nt - 2; j >= 0; --j) {
                    if (flat[j]) continue;
                    size_t id = (size_t)i * I.nt + j, idn = id + 1;
                    double ds = std::sqrt((wx[idn] - wx[id]) * (wx[idn] - wx[id]) +
                                          (wz[idn] - wz[id]) * (wz[idn] - wz[id])) / cfg.side_slope;
                    row[j] = clampd(row[j], row[j + 1] - ds, row[j + 1] + ds);
                }
            }
            for (int j = 0; j < I.nt; ++j) {
                if (flat[j]) continue;
                double rise = (drow[j] - cfg.flat_half) / cfg.side_slope;
                row[j] = clampd(row[j], frow[j] - rise, frow[j] + rise);
            }
        }
        for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            double nat = I.gn[id];
            I.gh[id] = row[j];
            lcut = std::max(lcut, nat - row[j]);
            lfill = std::max(lfill, row[j] - nat);
        }
    };
    unsigned hw = std::thread::hardware_concurrency();
    int nth = (int)std::min(4u, std::max(1u, hw));
    if (I.ns < 160) nth = 1;
    if (nth <= 1) {
        for (int i = 0; i < I.ns; ++i) process_row(i, cut_max, fill_max, row, flat, drow, frow);
    } else {
        std::vector<double> cts((size_t)nth, 0.0), fts((size_t)nth, 0.0);
        std::vector<std::thread> threads;
        for (int t = 0; t < nth; ++t) {
            int a = (int)((long long)I.ns * t / nth), b = (int)((long long)I.ns * (t + 1) / nth);
            threads.emplace_back([&, t, a, b]() {
                std::vector<double> r2((size_t)I.nt), d2((size_t)I.nt), f2((size_t)I.nt);
                std::vector<char> fl2((size_t)I.nt);
                for (int i = a; i < b; ++i) process_row(i, cts[(size_t)t], fts[(size_t)t], r2, fl2, d2, f2);
            });
        }
        for (std::thread &th : threads) th.join();
        for (int t = 0; t < nth; ++t) {
            cut_max = std::max(cut_max, cts[(size_t)t]);
            fill_max = std::max(fill_max, fts[(size_t)t]);
        }
    }
    stats.cut_max = cut_max; stats.fill_max = fill_max;
    // Fold-guard reference sign from the grid centre (same for every tile).
    auto quad_area0 = [&](int i, int j) {
        size_t id00 = (size_t)i * I.nt + j, id10 = (size_t)(i + 1) * I.nt + j,
               id01 = (size_t)i * I.nt + j + 1;
        double ax = wx[id10] - wx[id00], az = wz[id10] - wz[id00];
        double bx = wx[id01] - wx[id00], bz = wz[id01] - wz[id00];
        return ax * bz - az * bx;
    };
    I.g_ref_sign = quad_area0(I.ns / 2, I.nt / 2) >= 0 ? 1.0 : -1.0;
    I.g_field_built = true;
}

// Emit the ground mesh and its closed shell for grid rows i0..i1 inclusive.
// Rows are global, so two neighbouring tiles that share row i1 emit the same
// boundary vertices, normals and heights. cap_first/cap_last add the outer end
// skirts only at the two ends of the corridor.
static void emit_ground_rows(const World::Impl &I, const WorldConfig &cfg, int i0, int i1,
                             bool cap_first, bool cap_last, MeshBuf &g, MeshBuf &shell,
                             WorldStats *st_out) {
    const int nt = I.nt;
    const int nr = i1 - i0 + 1;
    if (nr < 2) return;
    const double *wx = I.g_wx.data(), *wz = I.g_wz.data();
    const double *gh = I.gh.data(), *gn = I.gn.data();
    auto normal_at = [&](int i, int j) {
        int ia = std::max(0, i - 1), ib = std::min(I.ns - 1, i + 1);
        int ja = std::max(0, j - 1), jb = std::min(I.nt - 1, j + 1);
        double dhds = (gh[(size_t)ib * nt + j] - gh[(size_t)ia * nt + j]) / (I.scols[ib] - I.scols[ia]);
        double dhdt = (gh[(size_t)i * nt + jb] - gh[(size_t)i * nt + ja]) / (I.tcols[jb] - I.tcols[ja]);
        double s = I.scols[i];
        V2 rp, dir, lat;
        I.route_frame(s, rp, dir, lat);
        Vec3 slope{dir.x * dhds + lat.x * dhdt, 0, dir.z * dhds + lat.z * dhdt};
        return norm3(Vec3{0, 1, 0} - slope);
    };
    // Fold guard: where a route-aligned lateral row folds over itself on the inside of a curve
    // (columns cross), skip the folded quads so the terrain has no overlapping sheets.
    auto quad_area = [&](int i, int j) {
        size_t id00 = (size_t)i * nt + j, id10 = (size_t)(i + 1) * nt + j,
               id01 = (size_t)i * nt + j + 1;
        double ax = wx[id10] - wx[id00], az = wz[id10] - wz[id00];
        double bx = wx[id01] - wx[id00], bz = wz[id01] - wz[id00];
        return ax * bz - az * bx;
    };
    auto quad_ok = [&](int i, int j) {
        double ar = quad_area(i, j) * I.g_ref_sign;
        double nominal = (I.scols[i + 1] - I.scols[i]) * (I.tcols[j + 1] - I.tcols[j]);
        return ar > 0.08 * nominal;
    };
    // Tunnel portals: the thin quad between the two portal columns is left open
    // across the mouth (|t| <= 4.6 m); the stone headwall closes it from outside.
    auto portal_open = [&](int i, int j) {
        if (I.tcols[j] < -scenery_const::kTunnelOpeningHalf - 1e-6 ||
            I.tcols[j + 1] > scenery_const::kTunnelOpeningHalf + 1e-6)
            return false;
        for (const owx::RailSpanInfo &sp : I.spans) {
            if (sp.kind != 1) continue;
            for (double e : {sp.s0, sp.s1})
                if (I.scols[i] < e - 0.02 && I.scols[i + 1] > e + 0.02) return true;
        }
        return false;
    };

    // top surface
    std::vector<uint32_t> top_id((size_t)nr * nt);
    for (int i = i0; i <= i1; ++i) {
        for (int j = 0; j < nt; ++j) {
            size_t id = (size_t)i * nt + j;
            Vec3 n = normal_at(i, j);
            top_id[(size_t)(i - i0) * nt + j] = g.vert_count();
            g.add_vertex(V3(wx[id], gh[id], wz[id]), n, (float)(wx[id] / 7.0), (float)(wz[id] / 7.0));
        }
    }
    double slope_max = 0;
    int skipped = 0;
    auto tri_slope = [&](size_t ia, size_t ib, size_t ic, int i, int j) {
        double hx = wx[ib] - wx[ia], hz = wz[ib] - wz[ia], hy = gh[ib] - gh[ia];
        double gx = wx[ic] - wx[ia], gz = wz[ic] - wz[ia], gy = gh[ic] - gh[ia];
        double nx = hy * gz - hz * gy, nz = hx * gy - hy * gx, ny = hx * gz - hz * gx;
        if (std::fabs(ny) < 1e-9) return;
        double sl = std::sqrt(nx * nx + nz * nz) / std::fabs(ny);
        if (sl > slope_max) {
            slope_max = sl;
            if (st_out) { st_out->ground_slope_s = I.scols[i]; st_out->ground_slope_t = I.tcols[j]; }
        }
    };
    for (int i = i0; i < i1; ++i) {
        for (int j = 0; j + 1 < nt; ++j) {
            if (!quad_ok(i, j)) { ++skipped; continue; }  // folded / collapsed inside a curve
            if (portal_open(i, j)) continue;              // open tunnel mouth
            size_t la = (size_t)(i - i0) * nt + j, lb = (size_t)(i + 1 - i0) * nt + j,
                   lc = (size_t)(i + 1 - i0) * nt + j + 1, ld = (size_t)(i - i0) * nt + j + 1;
            uint32_t a = top_id[la], b = top_id[lb], c = top_id[lc], d = top_id[ld];
            // Godot front faces wind clockwise: a,b,c,d is up-facing for this grid orientation.
            g.add_tri(a, c, b);
            g.add_tri(a, d, c);
            if (st_out) {
                tri_slope((size_t)i * nt + j, (size_t)(i + 1) * nt + j + 1, (size_t)(i + 1) * nt + j, i, j);
                tri_slope((size_t)i * nt + j, (size_t)i * nt + j + 1, (size_t)(i + 1) * nt + j + 1, i, j);
            }
        }
    }
    if (st_out) {
        st_out->ground_slope_max = slope_max;
        st_out->ground_quads_skipped = skipped;
    }
    // underside at natural ground minus a few metres, following the real terrain
    std::vector<uint32_t> bot_id((size_t)nr * nt);
    for (int i = i0; i <= i1; ++i) {
        for (int j = 0; j < nt; ++j) {
            size_t id = (size_t)i * nt + j;
            bot_id[(size_t)(i - i0) * nt + j] = shell.vert_count();
            // Underside at min(natural ground, graded top) minus the offset, so
            // the shell never rises above the graded top inside a cutting.
            double gb = std::min(gn[id], gh[id]) - cfg.underside_below;
            shell.add_vertex(V3(wx[id], gb, wz[id]), Vec3{0, -1, 0}, (float)(wx[id] / 20.0), (float)(wz[id] / 20.0));
        }
    }
    for (int i = i0; i < i1; ++i) {
        for (int j = 0; j + 1 < nt; ++j) {
            if (!quad_ok(i, j) || portal_open(i, j)) continue;
            size_t la = (size_t)(i - i0) * nt + j, lb = (size_t)(i + 1 - i0) * nt + j,
                   lc = (size_t)(i + 1 - i0) * nt + j + 1, ld = (size_t)(i - i0) * nt + j + 1;
            uint32_t a = bot_id[la], b = bot_id[lb], c = bot_id[lc], d = bot_id[ld];
            shell.add_tri(a, c, b);
            shell.add_tri(a, d, c);
        }
    }
    // skirt around the outer edge, closing the solid
    auto add_skirt = [&](int ia, int ja, int ib, int jb, double nx, double nz) {
        size_t ida = (size_t)ia * nt + ja, idb = (size_t)ib * nt + jb;
        Vec3 topa{wx[ida], gh[ida], wz[ida]}, topb{wx[idb], gh[idb], wz[idb]};
        Vec3 bota = topa; bota.y = std::min(gn[ida], gh[ida]) - cfg.underside_below;
        Vec3 botb = topb; botb.y = std::min(gn[idb], gh[idb]) - cfg.underside_below;
        Vec3 n{nx, 0, nz};
        uint32_t base = shell.vert_count();
        float vlen = (float)std::max(0.1, topa.y - bota.y);
        shell.add_vertex(topa, n, 0, 0);
        shell.add_vertex(topb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, 0);
        shell.add_vertex(botb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, vlen / 7.0f);
        shell.add_vertex(bota, n, 0, vlen / 7.0f);
        // choose winding so the face looks outward
        Vec3 g3 = cross3(topb - topa, botb - topa);
        if (dot3(g3, n) > 0) { shell.add_tri(base, base + 1, base + 2); shell.add_tri(base, base + 2, base + 3); }
        else { shell.add_tri(base, base + 2, base + 1); shell.add_tri(base, base + 3, base + 2); }
    };
    for (int i = i0; i < i1; ++i) {
        // t = t0 edge (j=0): outward normal is -lat; t = t1 edge (j=nt-1): +lat
        for (int side = 0; side < 2; ++side) {
            int j = side ? nt - 1 : 0;
            double s = 0.5 * (I.scols[i] + I.scols[i + 1]);
            V2 rp, dir, lat;
            I.route_frame(s, rp, dir, lat);
            double sign = side ? 1.0 : -1.0;
            add_skirt(i, j, i + 1, j, lat.x * sign, lat.z * sign);
        }
    }
    if (cap_first) {
        for (int j = 0; j + 1 < nt; ++j) {
            V2 rp, dir, lat;
            I.route_frame(I.scols[i0], rp, dir, lat);
            add_skirt(i0, j, i0, j + 1, -dir.x, -dir.z);
        }
    }
    if (cap_last) {
        for (int j = 0; j + 1 < nt; ++j) {
            V2 rp, dir, lat;
            I.route_frame(I.scols[i1], rp, dir, lat);
            add_skirt(i1, j, i1, j + 1, dir.x, dir.z);
        }
    }
    if (st_out) st_out->ground_tris = (double)g.tri_count() + (double)shell.tri_count();
}

static void build_ground_field_impl(World::Impl &I, const WorldConfig &cfg, WorldStats &stats);

void World::build_ground() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    build_ground_field_impl(I, cfg, stats);
    emit_ground_rows(I, cfg, 0, I.ns - 1, true, true, ground, ground_shell, &stats);
}

// ---------------------------------------------------------------- track meshes

void World::build_track() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    const Vec3 up{0, 1, 0};
    double hb = cfg.ballast_bottom_half, ht = cfg.ballast_top_half;
    double top_drop = 0.24; // ballast top below rail top
    double g = cfg.gauge;
    double rh = cfg.rail_height;

    // simple 12-point rail profile: (lateral offset, height above rail top)
    static const double prof[12][2] = {
        {-0.075, -0.17}, {0.075, -0.17}, {0.075, -0.14}, {0.018, -0.115}, {0.018, -0.05}, {0.038, -0.035},
        {0.038, 0.0}, {-0.038, 0.0}, {-0.038, -0.035}, {-0.018, -0.05}, {-0.018, -0.115}, {-0.075, -0.14}};
    double scale_h = cfg.rail_height / 0.17;

    int ti = 0;
    for (const Track &tr : I.tracks) {
        ++ti;
        if (tr.pts.size() < 2) continue;
        stats.track_len += tr.length;
        if (tr.connector) stats.connector_edges++; else stats.track_edges++;
        double eps = 0.006 * (ti % 5);  // tiny per-track lift so overlapping ballast never z-fights at a join

        // ---- ballast prism
        {
            std::vector<uint32_t> bl(tr.pts.size()), tl(tr.pts.size()), trr(tr.pts.size()), br(tr.pts.size());
            for (size_t i = 0; i < tr.pts.size(); ++i) {
                V2 p = tr.pts[i];
                V2 tan = norm2((i + 1 < tr.pts.size() ? tr.pts[i + 1] : tr.pts[i]) - (i > 0 ? tr.pts[i - 1] : tr.pts[i]));
                V2 l = perp2(tan);
                double y = tr.y[i] + eps;
                double yt = y - top_drop, yb = y - cfg.ballast_depth;
                V2 pl = p + l * (-hb), pr = p + l * hb;
                uint32_t b0 = ballast.vert_count();
                bl[i] = b0; tl[i] = b0 + 1; trr[i] = b0 + 2; br[i] = b0 + 3;
                float v = (float)(tr.arc[i] / 3.0);
                ballast.add_vertex(V3(pl.x, yb, pl.z), norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43)), 0.0f, v);
                ballast.add_vertex(V3(p.x - l.x * ht, yt, p.z - l.z * ht), up, 0.25f, v);
                ballast.add_vertex(V3(p.x + l.x * ht, yt, p.z + l.z * ht), up, 0.75f, v);
                ballast.add_vertex(V3(pr.x, yb, pr.z), norm3(V3(l.x * 0.43, 0.75, l.z * 0.43)), 1.0f, v);
            }
            for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
                // left shoulder, top, right shoulder (windings chosen for the outward normal)
                auto emit = [&](uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1, Vec3 n) {
                    Vec3 pa = V3(ballast.pos[a0 * 3], ballast.pos[a0 * 3 + 1], ballast.pos[a0 * 3 + 2]);
                    Vec3 pb = V3(ballast.pos[a1 * 3], ballast.pos[a1 * 3 + 1], ballast.pos[a1 * 3 + 2]);
                    Vec3 pc = V3(ballast.pos[b0 * 3], ballast.pos[b0 * 3 + 1], ballast.pos[b0 * 3 + 2]);
                    Vec3 g3 = cross3(pb - pa, pc - pa);
                    if (dot3(g3, n) > 0) { ballast.add_tri(a0, b0, a1); ballast.add_tri(a0, b1, b0); }
                    else { ballast.add_tri(a0, a1, b0); ballast.add_tri(a0, b0, b1); }
                };
                V2 p = tr.pts[i];
                V2 tan = norm2(tr.pts[i + 1] - p);
                V2 l = perp2(tan);
                Vec3 nl = norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43));
                Vec3 nr = norm3(V3(l.x * 0.43, 0.75, l.z * 0.43));
                emit(bl[i], bl[i + 1], tl[i + 1], tl[i], nl);
                emit(tl[i], tl[i + 1], trr[i + 1], trr[i], up);
                emit(trr[i], trr[i + 1], br[i + 1], br[i], nr);
            }
            // end caps
            for (int side = 0; side < 2; ++side) {
                size_t i = side ? tr.pts.size() - 1 : 0;
                V2 p = tr.pts[i];
                V2 tan = side ? norm2(tr.pts[i] - tr.pts[i - 1]) : norm2(tr.pts[0] - tr.pts[1]);
                Vec3 n{tan.x, 0, tan.z};
                auto P3 = [&](uint32_t k) { return V3(ballast.pos[k * 3], ballast.pos[k * 3 + 1], ballast.pos[k * 3 + 2]); };
                Vec3 a = P3(bl[i]), b = P3(tl[i]), c = P3(trr[i]), d = P3(br[i]);
                Vec3 g3 = cross3(b - a, c - a);
                if (dot3(g3, n) > 0) { ballast.add_quad(bl[i], br[i], trr[i], tl[i]); }
                else { ballast.add_quad(bl[i], tl[i], trr[i], br[i]); }
            }
        }

        // ---- sleepers
        {
            double start = tr.connector ? 2.0 : 0.3;
            for (double a = start; a <= tr.length - 0.2; a += cfg.sleeper_spacing) {
                double y = 0; V2 tan;
                V2 p = Impl::track_point(tr, a, &y, &tan);
                V2 l = perp2(tan);
                Vec3 c{p.x, y - rh - 0.08 + eps, p.z};
                add_box(sleepers, c, Vec3{l.x, 0, l.z}, up, Vec3{tan.x, 0, tan.z}, (float)(cfg.sleeper_len * 0.5), 0.08f, 0.13f, 1.0f);
            }
        }

        // ---- rails (two per track)
        {
            for (int side = 0; side < 2; ++side) {
                double lat0 = side ? g * 0.5 : -g * 0.5;
                // per profile edge normal (in profile plane): (db, -da) for a CCW profile
                Vec3 en[12];
                for (int e = 0; e < 12; ++e) {
                    const auto &p0 = prof[e];
                    const auto &p1 = prof[(e + 1) % 12];
                    double da = p1[0] - p0[0], db = p1[1] - p0[1];
                    double nl = db, nb = -da;
                    double ln = std::sqrt(nl * nl + nb * nb);
                    if (ln < 1e-9) ln = 1;
                    en[e] = Vec3{nl / ln, nb / ln, 0};
                }
                std::vector<uint32_t> base(tr.pts.size());
                for (size_t i = 0; i < tr.pts.size(); ++i) {
                    V2 p = tr.pts[i];
                    V2 tan = norm2((i + 1 < tr.pts.size() ? tr.pts[i + 1] : tr.pts[i]) - (i > 0 ? tr.pts[i - 1] : tr.pts[i]));
                    V2 l = perp2(tan);
                    V2 rc = p + l * lat0;
                    double y = tr.y[i];
                    base[i] = rails.vert_count();
                    float v = (float)(tr.arc[i] / 2.0);
                    for (int e = 0; e < 12; ++e) {
                        double a = prof[e][0], b = prof[e][1] * scale_h;
                        Vec3 pos{rc.x + l.x * a, y + b, rc.z + l.z * a};
                        Vec3 n{en[e].x * l.x, en[e].y, en[e].x * l.z};
                        rails.add_vertex(pos, norm3(n), 0.0f, v);
                    }
                }
                for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
                    V2 tan = norm2(tr.pts[i + 1] - tr.pts[i]);
                    V2 l = perp2(tan);
                    for (int e = 0; e < 12; ++e) {
                        int e1 = (e + 1) % 12;
                        uint32_t a = base[i] + e, b = base[i] + e1, c = base[i + 1] + e1, d = base[i + 1] + e;
                        Vec3 nn{en[e].x * l.x, en[e].y, en[e].x * l.z};
                        Vec3 pa = V3(rails.pos[a * 3], rails.pos[a * 3 + 1], rails.pos[a * 3 + 2]);
                        Vec3 pb = V3(rails.pos[b * 3], rails.pos[b * 3 + 1], rails.pos[b * 3 + 2]);
                        Vec3 pc = V3(rails.pos[c * 3], rails.pos[c * 3 + 1], rails.pos[c * 3 + 2]);
                        Vec3 g3 = cross3(pb - pa, pc - pa);
                        if (dot3(g3, nn) > 0) { rails.add_tri(a, c, b); rails.add_tri(a, d, c); }
                        else { rails.add_tri(a, b, c); rails.add_tri(a, c, d); }
                    }
                }
            }
        }
    }

    // steel items (frog blocks and check rails) and buffer stops collected at the junctions
    for (const BoxItem &b : I.steel_boxes) add_box(steel, b.c, b.ax, b.ay, b.az, b.hx, b.hy, b.hz, 1.0f);
    for (const BoxItem &b : I.buffer_boxes) add_box(buffers, b.c, b.ax, b.ay, b.az, b.hx, b.hy, b.hz, 1.0f);
    stats.track_tris = (double)ballast.tri_count() + (double)sleepers.tri_count() + (double)rails.tri_count() +
                       (double)steel.tri_count() + (double)buffers.tri_count();
}

// ---------------------------------------------------------------- public

double World::rail_level_at_s(double s) const { return impl_ ? impl_->rail_level(s) : 0.0; }

bool World::route_frame(double s, Vec2 &p, Vec2 &dir, Vec2 &lat) const {
    if (!impl_) return false;
    V2 a, b, c;
    impl_->route_frame(s, a, b, c);
    p = {a.x, a.z};
    dir = {b.x, b.z};
    lat = {c.x, c.z};
    return true;
}

Vec3 World::rail_point(double s, double lateral, double above_rail) const {
    Vec3 out{0, 0, 0};
    if (!impl_) return out;
    V2 rp, dir, lat;
    impl_->route_frame(s, rp, dir, lat);
    out.x = rp.x + lat.x * lateral;
    out.z = rp.z + lat.z * lateral;
    out.y = impl_->rail_level(s) + above_rail;
    return out;
}

World::~World() {
    delete stream_;
    stream_ = nullptr;
    delete impl_;
    impl_ = nullptr;
}

// ---------------------------------------------------------------- lineside

void World::build_lineside() {
    Impl &I = *impl_;
    const WorldConfig &c = this->cfg;
    std::string path = c.cache_dir + "/osm_" + c.area + ".json";
    std::string text;
    if (!read_text_file(path, text)) { lineside_note = "no OSM cache file at " + path; return; }
    if (text.size() < 64) { lineside_note = "OSM cache file is empty"; return; }
    owx::Input in;
    in.osm_json = std::move(text);
    in.origin_lat = c.start_lat;
    in.origin_lon = c.start_lon;
    if (I.planned_route && !I.route_pts.empty()) {
        // Long planned route: take the corridor around the whole route, not a
        // box around the start point.
        double pad = c.ground_half + 200.0;
        double minx = I.route_pts[0].x, maxx = I.route_pts[0].x;
        double minz = I.route_pts[0].z, maxz = I.route_pts[0].z;
        for (const V2 &p : I.route_pts) {
            minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
            minz = std::min(minz, p.z); maxz = std::max(maxz, p.z);
        }
        double la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
        I.to_geo(minx, maxz, la0, lo0); // north-west corner
        I.to_geo(maxx, minz, la1, lo1); // south-east corner
        in.south = std::min(la0, la1) - pad / I.mlat;
        in.north = std::max(la0, la1) + pad / I.mlat;
        in.west = std::min(lo0, lo1) - pad / I.mlon;
        in.east = std::max(lo0, lo1) + pad / I.mlon;
    } else {
        double reach = std::max(c.ahead, c.back) + c.ground_half + 200.0;
        in.south = c.start_lat - reach / I.mlat;
        in.north = c.start_lat + reach / I.mlat;
        in.west = c.start_lon - reach / I.mlon;
        in.east = c.start_lon + reach / I.mlon;
    }
    for (size_t i = 0; i < I.route_pts.size() && i < I.R.size(); ++i) {
        double lat = 0, lon = 0;
        I.to_geo(I.route_pts[i].x, I.route_pts[i].z, lat, lon);
        in.lat.push_back(lat);
        in.lon.push_back(lon);
        in.rail_y.push_back(I.R[i]);
    }
    // Terrain height for the lineside meshes: the built ground grid (bilinear), so
    // road approaches and footbridge steps sit on the rendered ground, not on raw DEM.
    in.ground_fn = [this, &I](double lat, double lon) {
        V2 p = I.to_local(lat, lon);
        return ground_height(p.x, p.z);
    };
    in.natural_fn = [this, &I](double lat, double lon) {
        V2 p = I.to_local(lat, lon);
        return natural_height(p.x, p.z);
    };
    // Rail spans (world s -> DrivenLine s) and the placement window (inside the built ground).
    for (const owx::RailSpanInfo &sp : I.spans)
        in.spans.push_back(owx::RailSpanInfo{sp.kind, sp.s0 - I.route_s0, sp.s1 - I.route_s0});
    {
        double gs0 = I.scols.empty() ? I.g_s0 : I.scols.front();
        double gs1 = I.scols.empty() ? I.g_s0 + (I.ns - 1) * I.g_ds : I.scols.back();
        in.place_s_min = (gs0 + 1.0) - I.route_s0;
        in.place_s_max = (gs1 - 1.0) - I.route_s0;
        in.place_t_max = c.ground_half - 5.0;
    }
    // Streamed world: the scenery is built per tile from the scenery state (see
    // scenery_open() below), not as one whole-corridor mesh here.
    in.build_scenery = (stream_ == nullptr);
    // Every track in the corridor, with its rail-top heights, so platforms of
    // other tracks can be built at their real height and offset from their own track.
    for (const Track &tr : I.tracks) {
        if (tr.pts.size() < 2) continue;
        owx::CorridorRail cr;
        cr.id = (tr.raw_edge >= 0 && tr.raw_edge < (int)I.raw.size()) ? I.raw[tr.raw_edge].way_id : 0;
        for (size_t k = 0; k < tr.pts.size(); ++k) {
            double glat = 0, glon = 0;
            I.to_geo(tr.pts[k].x, tr.pts[k].z, glat, glon);
            cr.lat.push_back(glat);
            cr.lon.push_back(glon);
            cr.rail_y.push_back(tr.y[k]);
        }
        in.rails.push_back(std::move(cr));
    }
    owx::Output out;
    if (!owx::build(in, out)) {
        lineside_note = out.error.empty() ? "lineside build failed" : out.error;
        return;
    }
    if (const char *jp = std::getenv("OW_LINESIDE_JSON")) {
        if (FILE *jf = std::fopen(jp, "wb")) { std::fwrite(out.json.data(), 1, out.json.size(), jf); std::fclose(jf); }
    }
    // Lineside results the scenery needs, and (streamed world) the corridor-wide
    // scenery state that every tile asks for its own window.
    I.scen_excl = out.scen_excl;
    I.scen_plat_quads = out.scen_plat_quads;
    if (stream_) {
        in.cross_excl = out.scen_excl;
        in.platform_quads = out.scen_plat_quads;
        const double sc0 = ow_now_ms();
        I.scenery = owx::scenery_open(in);
        if (std::getenv("OW_TIMING")) std::fprintf(stderr, "[ow_timing] scenery_open: %.0f ms\n", ow_now_ms() - sc0);
        if (!I.scenery) scenery_note = "scenery state could not be opened";
    }
    road = std::move(out.road);
    ramp = std::move(out.ramp);
    deck = std::move(out.deck);
    platform = std::move(out.platform);
    safety = std::move(out.safety);
    board = std::move(out.board);
    bridge = std::move(out.bridge);
    subway = std::move(out.subway);
    s_building = std::move(out.s_building);
    s_signal = std::move(out.s_signal);
    s_tree = std::move(out.s_tree);
    s_bush = std::move(out.s_bush);
    s_barrier = std::move(out.s_barrier);
    s_water = std::move(out.s_water);
    s_road = std::move(out.s_road);
    s_structure = std::move(out.s_structure);
    s_mesh_tris = {(int)s_building.tri_count(), (int)s_signal.tri_count(), (int)s_tree.tri_count(),
                   (int)s_bush.tri_count(), (int)s_barrier.tri_count(), (int)s_water.tri_count(),
                   (int)s_road.tri_count(), (int)s_structure.tri_count()};
    scenery_stats = std::move(out.scenery_stats);
    s_signal_marks = std::move(out.signal_marks);
    s_building_marks = std::move(out.building_marks);
    scenery_tris = out.scenery_tris;
    rail_bridges = out.rail_bridges;
    rail_tunnels = out.rail_tunnels;
    tunnel_portals = out.tunnel_portals;
    boards = std::move(out.boards);
    cross_list = std::move(out.cross_list);
    station_list = std::move(out.station_list);
    stats.crossings = out.crossings;
    stats.stations = out.stations;
    stats.platforms = out.platforms;
    stats.footbridges = out.footbridges;
    stats.subways = out.subways;
    stats.crossing_tracks_max = out.crossing_tracks_max;
    stats.crossing_tracks_sum = out.crossing_tracks_sum;
    stats.crossings_joined = out.crossings_joined;
    stats.station_boards = (int)boards.size();
    stats.worst_flush = out.worst_flush;
    stats.worst_ramp_grade = out.worst_ramp_grade;
    stats.lineside_tris = (double)(road.tri_count() + ramp.tri_count() + deck.tri_count() +
                                   platform.tri_count() + safety.tri_count() + board.tri_count() +
                                   bridge.tri_count() + subway.tri_count());
    lineside_note.clear();
    for (const auto &d : out.diagnoses) { lineside_note += d; lineside_note += "\n"; }
}

// Rail bridge and tunnel spans on the route (OSM rail way bridge / tunnel tags and
// the natural DEM). Runs before build_ground so the terrain can leave the valley
// under a bridge and raise the hill cover over a tunnel bore.
static void load_rail_spans(World &W, World::Impl &I, const WorldConfig &c) {
    I.spans.clear();
    std::string path = c.cache_dir + "/osm_" + c.area + ".json";
    std::string text;
    if (!read_text_file(path, text)) return;
    if (text.size() < 64) return;
    owx::Input in;
    in.osm_json = std::move(text);
    in.origin_lat = c.start_lat;
    in.origin_lon = c.start_lon;
    for (size_t i = 0; i < I.route_pts.size() && i < I.R.size(); ++i) {
        double lat = 0, lon = 0;
        I.to_geo(I.route_pts[i].x, I.route_pts[i].z, lat, lon);
        in.lat.push_back(lat);
        in.lon.push_back(lon);
        in.rail_y.push_back(I.R[i]);
    }
    in.natural_fn = [&W, &I](double lat, double lon) {
        V2 p = I.to_local(lat, lon);
        return W.natural_height(p.x, p.z);
    };
    owx::find_structures(in, I.spans);
    // Ground-grid rows are indexed in world s (= DrivenLine s + route_s0).
    for (owx::RailSpanInfo &sp : I.spans) {
        sp.s0 += I.route_s0;
        sp.s1 += I.route_s0;
    }
    W.spans = I.spans;
}

bool World::load_and_build(const WorldConfig &c) {
    cfg = c;
    delete impl_;
    impl_ = new Impl();
    impl_->cfg = &cfg;
    if (!load_data()) { if (error.empty()) error = "data load failed"; return false; }
    build_route();
    if (!error.empty()) return false;
    prepare_tracks(*impl_, cfg);
    build_junctions(*this, *impl_, cfg);
    load_rail_spans(*this, *impl_, cfg);
    impl_->build_seg_grid();
    build_ground();
    build_track();
    build_lineside();
    stats.ground_verts = (double)ground.vert_count();
    stats.ballast_tris = (double)ballast.tri_count();
    stats.sleeper_tris = (double)sleepers.tri_count();
    stats.rail_tris = (double)rails.tri_count();
    stats.steel_tris = (double)steel.tri_count();
    stats.buffer_tris = (double)buffers.tri_count();
    return true;
}

// ---------------------------------------------------------------- streaming tiles

// One sample along a track: position, tangent, rail-top height, route s and
// arc length along the full track. Boundary samples are inserted where a
// track crosses a tile boundary so both tiles use the same point.
struct TSample {
    V2 p;
    V2 tan;
    double y = 0, s = 0, arc = 0;
};

struct World::StreamData {
    // Per tile: road, ramp, deck, platform, safety, board, bridge, subway
    std::vector<std::array<owx::MeshData, 8>> lineside;
    // Per-tile track/sleeper/steel/buffer parts, prepared once so a tile only
    // builds the part of the corridor it owns (not the whole route).
    struct TrackRun { int track; int a; int b; bool gf; bool gl; };
    struct SleeperRun { int track; long long i0; int count; };
    std::vector<std::vector<TSample>> track_samples;
    std::vector<std::vector<TrackRun>> track_runs;
    std::vector<std::vector<SleeperRun>> sleeper_runs;
    std::vector<std::vector<int>> steel_by_tile, buffer_by_tile;
    std::vector<int> board_tile;
};

int TileGeom::size_bytes() const {
    int n = (int)((ground.pos.size() + ground.nrm.size() + ground.uv.size() + ground.idx.size() +
                   ground_shell.pos.size() + ground_shell.nrm.size() + ground_shell.uv.size() + ground_shell.idx.size() +
                   ballast.pos.size() + ballast.nrm.size() + ballast.uv.size() + ballast.idx.size() +
                   sleepers.pos.size() + sleepers.nrm.size() + sleepers.uv.size() + sleepers.idx.size() +
                   rails.pos.size() + rails.nrm.size() + rails.uv.size() + rails.idx.size() +
                   steel.pos.size() + steel.nrm.size() + steel.uv.size() + steel.idx.size() +
                   buffers.pos.size() + buffers.nrm.size() + buffers.uv.size() + buffers.idx.size()) * 4);
    for (const owx::MeshData *m : {&road, &ramp, &deck, &platform, &safety, &board, &bridge, &subway,
                                   &s_building, &s_signal, &s_tree, &s_bush, &s_barrier, &s_water, &s_road,
                                   &s_structure})
        n += (int)((m->pos.size() + m->nrm.size() + m->col.size() + m->idx.size()) * 4);
    return n;
}

static void prepare_track_samples(World::Impl &I) {
    for (Track &tr : I.tracks) {
        size_t n = tr.pts.size();
        tr.s.resize(n);
        tr.tan.resize(n);
        for (size_t i = 0; i < n; ++i) tr.s[i] = I.s_of_point(tr.pts[i]);
        for (size_t i = 0; i < n; ++i) {
            V2 a = tr.pts[i > 0 ? i - 1 : 0];
            V2 b = tr.pts[i + 1 < n ? i + 1 : n - 1];
            tr.tan[i] = norm2(b - a);
        }
    }
}

static double track_s_at_arc(const Track &tr, double a, double *y_out, V2 *p_out, V2 *tan_out) {
    if (tr.pts.empty()) return 0;
    if (tr.arc.empty()) return 0;
    size_t lo = 0, hi = tr.arc.size() - 1;
    if (a <= 0) { lo = 0; hi = std::min<size_t>(1, tr.arc.size() - 1); }
    else if (a >= tr.length) { lo = tr.arc.size() >= 2 ? tr.arc.size() - 2 : 0; hi = tr.arc.size() - 1; }
    else {
        while (hi - lo > 1) {
            size_t mid = (lo + hi) / 2;
            if (tr.arc[mid] <= a) lo = mid; else hi = mid;
        }
    }
    double seg = tr.arc[hi] - tr.arc[lo];
    double u = seg > 1e-9 ? clampd((a - tr.arc[lo]) / seg, 0.0, 1.0) : 0.0;
    if (y_out) *y_out = tr.y[lo] * (1 - u) + tr.y[hi] * u;
    if (p_out) *p_out = tr.pts[lo] + (tr.pts[hi] - tr.pts[lo]) * u;
    if (tan_out) *tan_out = norm2(tr.pts[hi] - tr.pts[lo]);
    return tr.s[lo] * (1 - u) + tr.s[hi] * u;
}

// Build the sample list of one track with a sample inserted at every tile
// boundary value it crosses. Deterministic from the full track, so the two
// tiles on either side of a boundary get identical boundary samples.
static void split_track_samples(const World::Impl &I, const Track &tr, std::vector<TSample> &out) {
    out.clear();
    const size_t n = tr.pts.size();
    if (n < 2) return;
    const double L = I.tile_len_m;
    const double s0 = I.g_s0;
    out.push_back({tr.pts[0], tr.tan[0], tr.y[0], tr.s[0], tr.arc[0]});
    for (size_t i = 0; i + 1 < n; ++i) {
        V2 pa = tr.pts[i], pb = tr.pts[i + 1];
        double sa = tr.s[i], sb = tr.s[i + 1];
        double lo = std::min(sa, sb), hi = std::max(sa, sb);
        // Tile boundary values strictly inside (lo, hi).
        long long kb = (long long)std::floor((lo - s0) / L) + 1;
        std::vector<double> cuts;
        for (; ; ++kb) {
            double B = s0 + (double)kb * L;
            if (B >= hi - 1e-9) break;
            if (B > lo + 1e-9) cuts.push_back(B);
            if (kb > 100000) break;
        }
        if (sb < sa) std::reverse(cuts.begin(), cuts.end());
        for (double B : cuts) {
            double t = (B - sa) / (sb - sa);
            auto pt_at = [&](double tt) { return pa + (pb - pa) * tt; };
            double f0 = I.s_of_point(pa) - B, f1 = I.s_of_point(pb) - B;
            if (f0 * f1 < 0) {
                double ta = 0, tb = 1;
                for (int it = 0; it < 40; ++it) {
                    double tm = 0.5 * (ta + tb);
                    double fm = I.s_of_point(pt_at(tm)) - B;
                    if ((f0 < 0) == (fm < 0)) ta = tm; else tb = tm;
                }
                t = 0.5 * (ta + tb);
            }
            TSample sp;
            sp.p = pt_at(t);
            sp.s = B;
            sp.y = I.rail_level(B);
            sp.tan = norm2(tr.tan[i] * (1 - t) + tr.tan[i + 1] * t);
            sp.arc = tr.arc[i] + (tr.arc[i + 1] - tr.arc[i]) * t;
            out.push_back(sp);
        }
        out.push_back({tr.pts[i + 1], tr.tan[i + 1], tr.y[i + 1], tr.s[i + 1], tr.arc[i + 1]});
    }
}

static int tile_of_s_impl(const World::Impl &I, double s) {
    if (I.tile_n <= 0) return 0;
    int k = (int)std::floor((s - I.g_s0) / I.tile_len_m);
    if (k < 0) k = 0;
    if (k >= I.tile_n) k = I.tile_n - 1;
    return k;
}

// Emit ballast, sleepers, rails for one contiguous run of samples of a track.
static void emit_track_piece(const WorldConfig &cfg, const Track &tr, const std::vector<TSample> &sm,
                             size_t a, size_t b, bool global_first, bool global_last, int ti,
                             MeshBuf &ballast, MeshBuf &sleepers, MeshBuf &rails) {
    const Vec3 up{0, 1, 0};
    const double hb = cfg.ballast_bottom_half, ht = cfg.ballast_top_half;
    const double top_drop = 0.24;
    const double g = cfg.gauge;
    const double rh = cfg.rail_height;
    static const double prof[12][2] = {
        {-0.075, -0.17}, {0.075, -0.17}, {0.075, -0.14}, {0.018, -0.115}, {0.018, -0.05}, {0.038, -0.035},
        {0.038, 0.0}, {-0.038, 0.0}, {-0.038, -0.035}, {-0.018, -0.05}, {-0.018, -0.115}, {-0.075, -0.14}};
    const double scale_h = cfg.rail_height / 0.17;
    const double eps = 0.006 * (ti % 5);  // per-track ballast lift (same as build_track)
    const size_t cnt = b - a + 1;
    if (cnt < 2) return;

    // ---- ballast prism
    {
        std::vector<uint32_t> bl(cnt), tl(cnt), trr(cnt), br(cnt);
        for (size_t k = 0; k < cnt; ++k) {
            const TSample &smp = sm[a + k];
            V2 l = perp2(smp.tan);
            double y = smp.y + eps;
            double yt = y - top_drop, yb = y - cfg.ballast_depth;
            V2 pl = smp.p + l * (-hb), pr = smp.p + l * hb;
            uint32_t b0 = ballast.vert_count();
            bl[k] = b0; tl[k] = b0 + 1; trr[k] = b0 + 2; br[k] = b0 + 3;
            float v = (float)(smp.arc / 3.0);
            ballast.add_vertex(V3(pl.x, yb, pl.z), norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43)), 0.0f, v);
            ballast.add_vertex(V3(smp.p.x - l.x * ht, yt, smp.p.z - l.z * ht), up, 0.25f, v);
            ballast.add_vertex(V3(smp.p.x + l.x * ht, yt, smp.p.z + l.z * ht), up, 0.75f, v);
            ballast.add_vertex(V3(pr.x, yb, pr.z), norm3(V3(l.x * 0.43, 0.75, l.z * 0.43)), 1.0f, v);
        }
        for (size_t k = 0; k + 1 < cnt; ++k) {
            auto emit = [&](uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1, Vec3 n) {
                Vec3 pa = V3(ballast.pos[a0 * 3], ballast.pos[a0 * 3 + 1], ballast.pos[a0 * 3 + 2]);
                Vec3 pb = V3(ballast.pos[a1 * 3], ballast.pos[a1 * 3 + 1], ballast.pos[a1 * 3 + 2]);
                Vec3 pc = V3(ballast.pos[b0 * 3], ballast.pos[b0 * 3 + 1], ballast.pos[b0 * 3 + 2]);
                Vec3 g3 = cross3(pb - pa, pc - pa);
                if (dot3(g3, n) > 0) { ballast.add_tri(a0, b0, a1); ballast.add_tri(a0, b1, b0); }
                else { ballast.add_tri(a0, a1, b0); ballast.add_tri(a0, b0, b1); }
            };
            V2 tan = norm2(sm[a + k + 1].p - sm[a + k].p);
            V2 l = perp2(tan);
            Vec3 nl = norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43));
            Vec3 nr = norm3(V3(l.x * 0.43, 0.75, l.z * 0.43));
            emit(bl[k], bl[k + 1], tl[k + 1], tl[k], nl);
            emit(tl[k], tl[k + 1], trr[k + 1], trr[k], up);
            emit(trr[k], trr[k + 1], br[k + 1], br[k], nr);
        }
        // End caps only at the true ends of the full track, never at a tile cut.
        for (int side = 0; side < 2; ++side) {
            if (side == 0 && !global_first) continue;
            if (side == 1 && !global_last) continue;
            size_t k = side ? cnt - 1 : 0;
            const TSample &smp = sm[a + k];
            V2 out_tan = side ? smp.tan : V2{-smp.tan.x, -smp.tan.z};
            Vec3 n{out_tan.x, 0, out_tan.z};
            auto P3 = [&](uint32_t idx) { return V3(ballast.pos[idx * 3], ballast.pos[idx * 3 + 1], ballast.pos[idx * 3 + 2]); };
            Vec3 p0 = P3(bl[k]), p1 = P3(tl[k]), p2 = P3(trr[k]), p3 = P3(br[k]);
            Vec3 g3 = cross3(p1 - p0, p2 - p0);
            if (dot3(g3, n) > 0) { ballast.add_quad(bl[k], br[k], trr[k], tl[k]); }
            else { ballast.add_quad(bl[k], tl[k], trr[k], br[k]); }
        }
    }

    // ---- rails (two per track)
    {
        Vec3 en[12];
        for (int e = 0; e < 12; ++e) {
            const auto &p0 = prof[e];
            const auto &p1 = prof[(e + 1) % 12];
            double da = p1[0] - p0[0], db = p1[1] - p0[1];
            double nl = db, nb = -da;
            double ln = std::sqrt(nl * nl + nb * nb);
            if (ln < 1e-9) ln = 1;
            en[e] = Vec3{nl / ln, nb / ln, 0};
        }
        for (int side = 0; side < 2; ++side) {
            double lat0 = side ? g * 0.5 : -g * 0.5;
            std::vector<uint32_t> base(cnt);
            for (size_t k = 0; k < cnt; ++k) {
                const TSample &smp = sm[a + k];
                V2 l = perp2(smp.tan);
                V2 rc = smp.p + l * lat0;
                base[k] = rails.vert_count();
                float v = (float)(smp.arc / 2.0);
                for (int e = 0; e < 12; ++e) {
                    double pa = prof[e][0], pb = prof[e][1] * scale_h;
                    Vec3 pos{rc.x + l.x * pa, smp.y + pb, rc.z + l.z * pa};
                    Vec3 n{en[e].x * l.x, en[e].y, en[e].x * l.z};
                    rails.add_vertex(pos, norm3(n), 0.0f, v);
                }
            }
            for (size_t k = 0; k + 1 < cnt; ++k) {
                V2 tan = norm2(sm[a + k + 1].p - sm[a + k].p);
                V2 l = perp2(tan);
                for (int e = 0; e < 12; ++e) {
                    int e1 = (e + 1) % 12;
                    uint32_t va = base[k] + e, vb = base[k] + e1, vc = base[k + 1] + e1, vd = base[k + 1] + e;
                    Vec3 nn{en[e].x * l.x, en[e].y, en[e].x * l.z};
                    Vec3 pa = V3(rails.pos[va * 3], rails.pos[va * 3 + 1], rails.pos[va * 3 + 2]);
                    Vec3 pb = V3(rails.pos[vb * 3], rails.pos[vb * 3 + 1], rails.pos[vb * 3 + 2]);
                    Vec3 pc = V3(rails.pos[vc * 3], rails.pos[vc * 3 + 1], rails.pos[vc * 3 + 2]);
                    Vec3 g3 = cross3(pb - pa, pc - pa);
                    if (dot3(g3, nn) > 0) { rails.add_tri(va, vc, vb); rails.add_tri(va, vd, vc); }
                    else { rails.add_tri(va, vb, vc); rails.add_tri(va, vc, vd); }
                }
            }
        }
    }
    (void)sleepers; (void)rh;
}

// One tile's track geometry from the global tracks. Track runs are split at
// exact tile boundary samples, sleepers keep their global arc spacing, and
// steel/buffer boxes go to the tile that holds their centre.
static void build_track_tile(const World::Impl &I, const WorldConfig &cfg, const World::StreamData &S, int k, TileGeom &out) {
    for (const auto &run : S.track_runs[(size_t)k]) {
        const Track &tr = I.tracks[(size_t)run.track];
        emit_track_piece(cfg, tr, S.track_samples[(size_t)run.track], (size_t)run.a, (size_t)run.b,
                         run.gf, run.gl, run.track + 1, out.ballast, out.sleepers, out.rails);
    }
    for (const auto &sr : S.sleeper_runs[(size_t)k]) {
        const Track &tr = I.tracks[(size_t)sr.track];
        double eps = 0.006 * ((sr.track + 1) % 5);
        double start = tr.connector ? 2.0 : 0.3;
        for (int j = 0; j < sr.count; ++j) {
            double a = start + (double)(sr.i0 + j) * cfg.sleeper_spacing;
            double y = 0; V2 p, tan;
            track_s_at_arc(tr, a, &y, &p, &tan);
            V2 l = perp2(tan);
            Vec3 c{p.x, y - cfg.rail_height - 0.08 + eps, p.z};
            add_box(out.sleepers, c, Vec3{l.x, 0, l.z}, Vec3{0, 1, 0}, Vec3{tan.x, 0, tan.z},
                    (float)(cfg.sleeper_len * 0.5), 0.08f, 0.13f, 1.0f);
        }
    }
    for (int bi : S.steel_by_tile[(size_t)k]) {
        const BoxItem &b = I.steel_boxes[(size_t)bi];
        add_box(out.steel, b.c, b.ax, b.ay, b.az, b.hx, b.hy, b.hz, 1.0f);
    }
    for (int bi : S.buffer_by_tile[(size_t)k]) {
        const BoxItem &b = I.buffer_boxes[(size_t)bi];
        add_box(out.buffers, b.c, b.ax, b.ay, b.az, b.hx, b.hy, b.hz, 1.0f);
    }
}

// One-time partition of the global track data into per-tile runs. Linear in the
// route length, so a tile builds only its own stretch of track and sleepers.
static void prepare_tile_partitions(World::Impl &I, World::StreamData &S, const WorldConfig &cfg) {
    const int nt = I.tile_n;
    S.track_samples.assign(I.tracks.size(), {});
    S.track_runs.assign((size_t)std::max(nt, 0), {});
    S.sleeper_runs.assign((size_t)std::max(nt, 0), {});
    S.steel_by_tile.assign((size_t)std::max(nt, 0), {});
    S.buffer_by_tile.assign((size_t)std::max(nt, 0), {});
    for (int ti0 = 0; ti0 < (int)I.tracks.size(); ++ti0) {
        const Track &tr = I.tracks[(size_t)ti0];
        if (tr.pts.size() < 2) continue;
        split_track_samples(I, tr, S.track_samples[(size_t)ti0]);
        const std::vector<TSample> &smp = S.track_samples[(size_t)ti0];
        if (smp.size() < 2) continue;
        size_t run_start = 0;
        int run_tile = tile_of_s_impl(I, 0.5 * (smp[0].s + smp[1].s));
        for (size_t i = 1; i < smp.size(); ++i) {
            int seg_tile = (i + 1 < smp.size()) ? tile_of_s_impl(I, 0.5 * (smp[i].s + smp[i + 1].s)) : -999;
            if (seg_tile != run_tile || i + 1 == smp.size()) {
                if (run_tile >= 0 && run_tile < nt)
                    S.track_runs[(size_t)run_tile].push_back(
                        {ti0, (int)run_start, (int)i, run_start == 0, i == smp.size() - 1});
                run_start = i;
                run_tile = seg_tile;
            }
        }
        double start = tr.connector ? 2.0 : 0.3;
        long long idx = 0, cur_i0 = 0;
        int cur_tile = -1;
        for (double a = start; a <= tr.length - 0.2; a += cfg.sleeper_spacing, ++idx) {
            double ss = track_s_at_arc(tr, a, nullptr, nullptr, nullptr);
            int tl = tile_of_s_impl(I, ss);
            if (tl != cur_tile) {
                if (cur_tile >= 0 && cur_tile < nt && idx > cur_i0)
                    S.sleeper_runs[(size_t)cur_tile].push_back({ti0, cur_i0, (int)(idx - cur_i0)});
                cur_tile = tl;
                cur_i0 = idx;
            }
        }
        if (cur_tile >= 0 && cur_tile < nt && idx > cur_i0)
            S.sleeper_runs[(size_t)cur_tile].push_back({ti0, cur_i0, (int)(idx - cur_i0)});
    }
    for (int bi = 0; bi < (int)I.steel_boxes.size(); ++bi) {
        int k = tile_of_s_impl(I, I.steel_boxes[(size_t)bi].s);
        if (k >= 0 && k < nt) S.steel_by_tile[(size_t)k].push_back(bi);
    }
    for (int bi = 0; bi < (int)I.buffer_boxes.size(); ++bi) {
        int k = tile_of_s_impl(I, I.buffer_boxes[(size_t)bi].s);
        if (k >= 0 && k < nt) S.buffer_by_tile[(size_t)k].push_back(bi);
    }
}

static void append_tri(owx::MeshData &dst, const owx::MeshData &src, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t base = dst.vert_count();
    for (uint32_t vi : {a, b, c}) {
        for (int d = 0; d < 3; ++d) {
            dst.pos.push_back(src.pos[(size_t)vi * 3 + d]);
            dst.nrm.push_back((size_t)vi * 3 + d < src.nrm.size() ? src.nrm[(size_t)vi * 3 + d] : (d == 1 ? 1.0f : 0.0f));
            dst.col.push_back((size_t)vi * 3 + d < src.col.size() ? src.col[(size_t)vi * 3 + d] : 0.6f);
        }
    }
    dst.idx.push_back(base);
    dst.idx.push_back(base + 1);
    dst.idx.push_back(base + 2);
}

bool World::prepare_stream(const WorldConfig &c) {
    const double tm0 = ow_now_ms();
    double tm_prev = tm0;
    auto tm_mark = [&](const char *what, double &out) {
        double t = ow_now_ms();
        out = t - tm_prev;
        tm_prev = t;
        (void)what;
    };
    double tm_load = 0, tm_tracks = 0, tm_spans = 0, tm_ground = 0, tm_tiles = 0, tm_lineside = 0, tm_part = 0, tm_totals = 0;
    auto report = [&](const char *stage, double phase, const char *detail = "") {
        if (on_progress) on_progress(std::string(stage), phase, std::string(detail));
    };
    report("Reading data", 0.02);
    cfg = c;
    delete impl_;
    delete stream_;
    impl_ = new Impl();
    stream_ = new StreamData();
    impl_->cfg = &cfg;
    if (!load_data()) { if (error.empty()) error = "data load failed"; return false; }
    report("Reading route", 0.22);
    build_route();
    if (!error.empty()) return false;
    tm_mark("load", tm_load);
    report("Building track", 0.34);
    prepare_tracks(*impl_, cfg);
    build_junctions(*this, *impl_, cfg);
    tm_mark("tracks", tm_tracks);
    load_rail_spans(*this, *impl_, cfg);
    tm_mark("spans", tm_spans);
    report("Sampling ground height", 0.50);
    impl_->build_seg_grid();
    build_ground_field_impl(*impl_, cfg, stats);
    report("Building track", 0.68);
    prepare_track_samples(*impl_);
    for (const Track &tr : impl_->tracks) {
        if (tr.pts.size() < 2) continue;
        stats.track_len += tr.length;
        if (tr.connector) stats.connector_edges++; else stats.track_edges++;
    }
    tm_mark("ground", tm_ground);
    // Tile grid: boundaries fall on the uniform ground grid rows so tiles share a
    // row. Tunnel portal columns are extra rows inside a tile, not boundaries.
    {
        Impl &I = *impl_;
        if (c.tile_len > 1.0) I.tile_len_m = c.tile_len;
        double cell = I.g_ds;
        double rpt = std::max(1.0, std::round(I.tile_len_m / cell));
        I.tile_len_m = rpt * cell;
        double rows = (double)(std::max(1, I.g_ns_uniform) - 1) / rpt;
        I.tile_n = std::max(1, (int)std::ceil(rows - 1e-9));
        I.tile_cut.assign((size_t)I.tile_n + 1, 0);
        for (int k = 0; k < I.tile_n; ++k) {
            double B = I.g_s0 + (double)k * I.tile_len_m;
            auto it = std::lower_bound(I.scols.begin(), I.scols.end(), B - 1e-6);
            int idx = (int)(it - I.scols.begin());
            I.tile_cut[(size_t)k] = std::max(0, std::min(I.ns - 1, idx));
        }
        I.tile_cut[(size_t)I.tile_n] = I.ns - 1;
        for (int k = 1; k <= I.tile_n; ++k)
            if (I.tile_cut[(size_t)k] < I.tile_cut[(size_t)k - 1]) I.tile_cut[(size_t)k] = I.tile_cut[(size_t)k - 1];
    }
    tm_mark("tiles", tm_tiles);
    report("Partitioning tiles", 0.76);
    prepare_tile_partitions(*impl_, *stream_, cfg);
    report("Building lineside", 0.82);
    build_lineside();
    tm_mark("lineside", tm_lineside);
    // Per-tile board ownership once the station boards exist.
    stream_->board_tile.resize(boards.size());
    for (size_t bi = 0; bi < boards.size(); ++bi)
        stream_->board_tile[bi] = tile_of_s_impl(*impl_, impl_->s_of_point({boards[bi].x, boards[bi].z}));
    // Totals are summed lazily by build_tile_geom() as tiles are built.
    s_mesh_tris = {};
    scenery_tris = 0.0;
    rail_bridges = rail_tunnels = tunnel_portals = 0;
    s_signal_marks.clear();
    s_building_marks.clear();
    scenery_stats.clear();
    stats.ground_verts = 0; stats.ballast_tris = 0; stats.sleeper_tris = 0; stats.rail_tris = 0;
    stats.steel_tris = 0; stats.buffer_tris = 0; stats.ground_tris = 0; stats.track_tris = 0;
    tile_counted_.assign((size_t)std::max(1, impl_->tile_n), 0);
    // Partition the lineside scene into tiles by triangle centroid route s.
    {
        Impl &I = *impl_;
        stream_->lineside.assign((size_t)I.tile_n, {});
        const owx::MeshData *srcs[8] = {&road, &ramp, &deck, &platform, &safety, &board, &bridge, &subway};
        for (int m = 0; m < 8; ++m) {
            const owx::MeshData &src = *srcs[m];
            for (size_t t = 0; t + 2 < src.idx.size(); t += 3) {
                uint32_t ia = src.idx[t], ib = src.idx[t + 1], ic = src.idx[t + 2];
                if ((size_t)(ia * 3 + 2) >= src.pos.size() || (size_t)(ib * 3 + 2) >= src.pos.size() || (size_t)(ic * 3 + 2) >= src.pos.size()) continue;
                double cx = (src.pos[ia * 3] + src.pos[ib * 3] + src.pos[ic * 3]) / 3.0;
                double cz = (src.pos[ia * 3 + 2] + src.pos[ib * 3 + 2] + src.pos[ic * 3 + 2]) / 3.0;
                double ss = I.s_of_point({cx, cz});
                int k = tile_of_s_impl(I, ss);
                append_tri(stream_->lineside[(size_t)k][(size_t)m], src, ia, ib, ic);
            }
        }
        // Free the global lineside copies: tiles hold the partitioned triangles.
        for (owx::MeshData *m : {&road, &ramp, &deck, &platform, &safety, &board, &bridge, &subway}) *m = owx::MeshData();
    }
    tm_mark("partition", tm_part);
    tm_mark("totals", tm_totals);
    report("Loading tiles", 1.0, "0 / 0");
    if (std::getenv("OW_TIMING"))
        std::fprintf(stderr, "[ow_timing] prepare total=%.0f ms: load=%.0f tracks=%.0f spans=%.0f ground=%.0f tile_grid=%.0f lineside=%.0f partition=%.0f totals=%.0f\n",
                     ow_now_ms() - tm0, tm_load, tm_tracks, tm_spans, tm_ground, tm_tiles, tm_lineside, tm_part, tm_totals);
    return true;
}

int World::tile_count() const { return impl_ ? impl_->tile_n : 0; }
double World::tile_len() const { return impl_ ? impl_->tile_len_m : 0.0; }
double World::tile_start() const { return impl_ ? impl_->g_s0 : 0.0; }
int World::tile_of_s(double s) const { return impl_ ? tile_of_s_impl(*impl_, s) : 0; }

void World::build_tile_geom(int k, TileGeom &out) const {
    out = TileGeom();
    out.index = k;
    if (!impl_ || !stream_ || !impl_->g_field_built || k < 0 || k >= impl_->tile_n) return;
    const Impl &I = *impl_;
    const WorldConfig &c = cfg;
    const double L = I.tile_len_m;
    // Ground rows for this tile (both ends included; the next tile repeats row i1).
    const bool tm_on = std::getenv("OW_TIMING") != nullptr;
    double tm_a = tm_on ? ow_now_ms() : 0.0;
    const int rpt = (int)std::llround(L / I.g_ds);
    const bool have_cut = (I.tile_cut.size() == (size_t)I.tile_n + 1);
    const int i0 = have_cut ? I.tile_cut[(size_t)k] : k * rpt;
    const int i1 = have_cut ? I.tile_cut[(size_t)k + 1] : std::min((k + 1) * rpt, I.ns - 1);
    if (i0 < I.ns - 1 && i1 > i0)
        emit_ground_rows(I, c, i0, i1, k == 0, k == I.tile_n - 1, out.ground, out.ground_shell, nullptr);
    double tm_g = tm_on ? ow_now_ms() : 0.0;
    build_track_tile(I, c, *stream_, k, out);
    double tm_t = tm_on ? ow_now_ms() : 0.0;
    owx::MeshData *dst[8] = {&out.road, &out.ramp, &out.deck, &out.platform, &out.safety, &out.board, &out.bridge, &out.subway};
    for (int m = 0; m < 8; ++m)
        if ((size_t)k < stream_->lineside.size()) *dst[m] = stream_->lineside[(size_t)k][(size_t)m];
    // Scenery for this tile: the tile owns DrivenLine s in [B_k, B_{k+1}); the last
    // tile owns the corridor end. Every piece of scenery belongs to exactly one
    // tile (SceneryOptions::tile_partition), so tiles join at their seams.
    if (I.scenery) {
        const double Bk = I.g_s0 + (double)k * L;
        const double t0 = Bk - I.route_s0;
        const double t1 = (k + 1 < I.tile_n) ? (Bk + L - I.route_s0) : 1e12;
        owx::Output so;
        if (owx::scenery_window(I.scenery, t0, t1, 0.0, so)) {
            out.s_building = std::move(so.s_building);
            out.s_signal = std::move(so.s_signal);
            out.s_tree = std::move(so.s_tree);
            out.s_bush = std::move(so.s_bush);
            out.s_barrier = std::move(so.s_barrier);
            out.s_water = std::move(so.s_water);
            out.s_road = std::move(so.s_road);
            out.s_structure = std::move(so.s_structure);
            out.scenery_stats = std::move(so.scenery_stats);
            out.s_signal_marks = std::move(so.signal_marks);
            out.s_building_marks = std::move(so.building_marks);
            out.scenery_tris = so.scenery_tris;
            out.rail_bridges = so.rail_bridges;
            out.rail_tunnels = so.rail_tunnels;
            out.tunnel_portals = so.tunnel_portals;
        }
    }
    if (stream_->board_tile.size() == boards.size()) {
        for (int bi = 0; bi < (int)boards.size(); ++bi)
            if (stream_->board_tile[(size_t)bi] == k) out.boards.push_back(bi);
    } else {
        for (int bi = 0; bi < (int)boards.size(); ++bi) {
            double ss = I.s_of_point({boards[bi].x, boards[bi].z});
            if (tile_of_s_impl(I, ss) == k) out.boards.push_back(bi);
        }
    }
    // Whole-corridor totals: add this tile once, as it is built.
    {
        World *self = const_cast<World *>(this);
        static std::mutex fallback_mu;
        std::lock_guard<std::mutex> lk(acc_mu_ ? *acc_mu_ : fallback_mu);
        if ((size_t)k < tile_counted_.size() && !tile_counted_[(size_t)k]) {
            tile_counted_[(size_t)k] = 1;
            self->stats.ground_verts += (double)out.ground.vert_count();
            self->stats.ballast_tris += (double)out.ballast.tri_count();
            self->stats.sleeper_tris += (double)out.sleepers.tri_count();
            self->stats.rail_tris += (double)out.rails.tri_count();
            self->stats.steel_tris += (double)out.steel.tri_count();
            self->stats.buffer_tris += (double)out.buffers.tri_count();
            self->stats.ground_tris += (double)out.ground.tri_count() + (double)out.ground_shell.tri_count();
            self->stats.track_tris += (double)out.ballast.tri_count() + (double)out.sleepers.tri_count() +
                                      (double)out.rails.tri_count() + (double)out.steel.tri_count() +
                                      (double)out.buffers.tri_count();
            const owx::MeshData *scm[8] = {&out.s_building, &out.s_signal, &out.s_tree, &out.s_bush,
                                           &out.s_barrier, &out.s_water, &out.s_road, &out.s_structure};
            for (int m = 0; m < 8; ++m) self->s_mesh_tris[(size_t)m] += (int)scm[m]->tri_count();
            self->scenery_tris += out.scenery_tris;
            self->rail_bridges += out.rail_bridges;
            self->rail_tunnels += out.rail_tunnels;
            self->tunnel_portals += out.tunnel_portals;
            for (const auto &kv : out.scenery_stats) {
                bool found = false;
                for (auto &e : self->scenery_stats)
                    if (e.first == kv.first) { e.second += kv.second; found = true; break; }
                if (!found) self->scenery_stats.emplace_back(kv.first, kv.second);
            }
            self->s_signal_marks.insert(self->s_signal_marks.end(), out.s_signal_marks.begin(), out.s_signal_marks.end());
            self->s_building_marks.insert(self->s_building_marks.end(), out.s_building_marks.begin(), out.s_building_marks.end());
        }
    }
    if (tm_on) {
        double t_end = ow_now_ms();
        std::fprintf(stderr, "[ow_timing] tile %d: ground=%.0f track=%.0f lineside=%.1f scenery=%.0f total=%.0f ms\n", k,
                     tm_g - tm_a, tm_t - tm_g, 0.0, t_end - tm_t, t_end - tm_a);
    }
}

} // namespace ow
