// Open World Train Sim - Godot 4 C++ core: data, ground, track and junctions.
#include "ow_core.hpp"
#include "ow_lineside.hpp"
#include "ow_dem.hpp"
#include "ow_nwr.hpp"
#include "ow/scenery_consts.hpp"

#include <fstream>
#include <iomanip>
#include <iterator>
#include "ow_json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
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
#include <unordered_set>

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

struct RawEdge {
    long long way_id = 0;
    long long start_node = 0, end_node = 0;
    std::vector<V2> pts;
    std::string usage, service;
    bool main_line = false;
    bool tunnel = false;  // bore: part of the route graph, not drawn as an open-air track
};

// One live railway way from OpenStreetMap that carries a speed limit or a
// gradient tag. Stored for every map source, also when NWR draws the rail.
struct OsmTagEdge {
    long long way_id = 0;
    std::vector<V2> pts;
    bool has_base = false, has_fwd = false, has_bwd = false;
    double base_kmh = 0.0, fwd_kmh = 0.0, bwd_kmh = 0.0;
    bool has_grade = false;
    double grade_pct = 0.0;  // signed along the way point order
    bool main_line = true;
    int penalty_m = 0;       // siding / yard ways lose to the running line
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

// ---- ground features (parsed from the same OSM cache as the scenery) ----
struct LandArea {
    double x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    std::vector<V2> outer;
    std::vector<std::vector<V2>> holes;
    float w[4] = {0.94f, 0.06f, 0.0f, 0.0f}; // grass, meadow, soil, rock (gravel = rest)
    float seed = 0.5f;
};
struct WaterBed {
    bool flowing = false;
    std::vector<V2> outer;
    std::vector<std::vector<V2>> holes;
    double x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    double cx = 0, cz = 0, r = 0;
    double level = 0;
    V2 a, b;      // river centreline segment
    double hw = 0; // river half width
};
struct BuildPad {
    std::vector<V2> outer;
    double x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    double y = 0;
    int group = -1;  // pads of one OSM multipolygon building share a level
    bool graded = false; // pad level already chosen (lazy streaming keeps old pads)
};
struct RoadSeg {
    V2 a, b;
    double ya = 0, yb = 0;
    double hw = 3;
};
inline long long grid_key(int ix, int iz) {
    return ((long long)ix << 32) ^ (long long)(unsigned int)iz;
}
inline bool point_in_ring(V2 p, const std::vector<V2> &ring) {
    bool in = false;
    const size_t n = ring.size();
    for (size_t i = 0, j = n ? n - 1 : 0; i < n; j = i++) {
        const V2 &a = ring[i], &b = ring[j];
        if (((a.z > p.z) != (b.z > p.z)) &&
            (p.x < (b.x - a.x) * (p.z - a.z) / ((b.z - a.z) + 1e-30) + a.x))
            in = !in;
    }
    return in;
}
inline bool point_in_area(V2 p, const std::vector<V2> &outer, const std::vector<std::vector<V2>> &holes) {
    if (!point_in_ring(p, outer)) return false;
    for (const auto &h : holes)
        if (point_in_ring(p, h)) return false;
    return true;
}
inline double seg_dist(V2 p, V2 a, V2 b) {
    V2 ab = b - a;
    double l2 = dot2(ab, ab);
    double t = l2 > 1e-12 ? clampd(dot2(p - a, ab) / l2, 0.0, 1.0) : 0.0;
    return dist2(p, a + ab * t);
}
inline double ring_dist(V2 p, const std::vector<V2> &ring) {
    double best = 1e30;
    const size_t n = ring.size();
    for (size_t i = 0; i < n; ++i) best = std::min(best, seg_dist(p, ring[i], ring[(i + 1) % n]));
    return best;
}
inline V2 ring_centroid(const std::vector<V2> &p) {
    V2 c{0, 0};
    if (p.empty()) return c;
    for (const V2 &q : p) c = c + q;
    return c * (1.0 / (double)p.size());
}

} // namespace

struct World::Impl {
    const WorldConfig *cfg = nullptr;
    double mlat = 110574.0, mlon = 70000.0; // metres per degree at the origin
    std::vector<Dem> dems;

    // Ground features (land cover, water beds, building pads, road beds).
    std::vector<LandArea> land_areas;
    std::vector<WaterBed> water_beds;
    std::vector<BuildPad> pads;
    std::vector<RoadSeg> road_segs;
    int road_ways = 0;
    bool pads_graded = false;
    std::unordered_map<long long, std::vector<int>> land_cells, water_cells, pad_cells, road_cells;
    std::vector<float> g_land; // per ground vertex land-cover weights (4 floats)

    std::vector<RawEdge> raw;
    std::vector<OsmTagEdge> osm_tags;
    // Free Network Rail gradient / speed tables read in place from localdata/nwr.
    ownwr::GradientData nwr_gradients;
    ownwr::SpeedData nwr_speeds;
    // Per route sample profiles (aligned with route_pts):
    std::vector<float> route_speed_kmh;   // 0 = no speed data
    std::vector<unsigned char> route_speed_src; // 0 default gap, 1 OSM, 2 NWR table
    std::vector<float> route_grade_pct;   // -999 = no real gradient data
    std::vector<unsigned char> route_grade_src; // 0 terrain fit, 1 OSM, 2 NWR table
    std::vector<long long> route_speed_way, route_grade_way;
    std::string speed_report, gradient_report;
    std::map<long long, std::string> node_tags;
    std::map<long long, std::vector<std::pair<int, bool>>> node_adj; // node -> (raw edge, at start)

    // Network Rail Track Model: on-disk index plus only the links of the
    // corridor window. The whole national graph is never held here.
    std::shared_ptr<ownwr::Store> nwr;
    bool nwr_used = false;
    std::vector<ownwr::Link> nwr_links;
    std::unordered_map<long long, std::pair<double, double>> nwr_node_pos; // negative key -> lat/lon
    std::unordered_map<long long, V2> nwr_node_orig;  // NWR node -> measured position (local)
    std::unordered_map<long long, V2> nwr_node_local; // NWR node -> smoothed joint position (local)
    std::unordered_map<long long, int> nwr_node_valency;
    std::vector<int> nwr_profile_link; // per route sample: index into nwr_links or -1
    std::string nwr_note;
    // Running side: -1 = left-hand running (Great Britain), +1 = right-hand
    // (all other countries and an unknown country).
    int run_side = 1;
    std::string run_country;
    double run_shift_max = 0.0;
    int run_samples = 0, run_par_left = 0, run_par_right = 0, run_par_none = 0;

    std::vector<Track> tracks;
    std::vector<V2> route_pts; // uniform spacing kRouteStep, s = s0 + i*step
    double route_s0 = 0, route_step = 2.0;
    bool planned_route = false; // route follows a map polyline from start to end
    double route_end_s = 0.0;   // world s of the route end
    std::vector<double> R; // smoothed rail level per route sample index (same spacing)
    double r_s0 = 0, r_step = 2.0;
    std::vector<V2> route_before; // chord centreline before smoothing (curve proof)
    bool smooth_pass = false;     // false for the first route pass, true after smoothing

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
    std::vector<char> g_row_done, g_land_done; // per-row lazy ground field state
    // Lazy route data tiles: seen OSM elements (dedupe), pad group ids.
    std::unordered_set<long long> ground_seen;
    int pad_group_seq = 0;
    std::unordered_set<int> osm_tiles_done;
    // Per-chunk lineside/scenery data are kept on StreamData.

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
        double lat = 0, lon = 0;
        to_geo(x, z, lat, lon);
        return dem_sample(dems, lat, lon);
    }
    // Smoothed ground raster built from the raw DEM (DSM) once per route area.
    // Local x/z grid in metres: a 3x3 grey opening removes single-cell spikes
    // (tree clumps, roofs), then a Gaussian pass makes the ground roll. Both
    // passes are symmetric, so slopes, valleys and hill tops keep their height
    // (a plane stays the same plane) and no point is pulled downhill by a
    // neighbourhood sample.
    bool gr_ok = false;
    double gr_x0 = 0, gr_z0 = 0, gr_cell = 10.0;
    int gr_nx = 0, gr_nz = 0;
    std::vector<float> gr_h;
    // Raw DEM smoothed on the fly (before the raster exists or outside it).
    double dem_soft_raw(double x, double z) const {
        double s = dem_at_xy(x, z) * 0.4;
        s += 0.15 * (dem_at_xy(x + 25.0, z) + dem_at_xy(x - 25.0, z) + dem_at_xy(x, z + 25.0) + dem_at_xy(x, z - 25.0));
        return s;
    }
    // Natural ground: bilinear sample of the smoothed ground raster.
    double dem_ground_xy(double x, double z) const {
        if (dems.empty()) return 0.0;
        if (!std::isfinite(x) || !std::isfinite(z)) return 0.0;
        if (!gr_ok || gr_nx < 2 || gr_nz < 2 ||
            gr_h.size() < (size_t)gr_nx * (size_t)gr_nz) return dem_soft_raw(x, z);
        double fx = clampd((x - gr_x0) / gr_cell, 0.0, (double)gr_nx - 1.001);
        double fz = clampd((z - gr_z0) / gr_cell, 0.0, (double)gr_nz - 1.001);
        if (!std::isfinite(fx) || !std::isfinite(fz)) return 0.0;
        int ix = (int)fx, iz = (int)fz;
        if (ix < 0) ix = 0;
        if (iz < 0) iz = 0;
        if (ix > gr_nx - 2) ix = gr_nx - 2;
        if (iz > gr_nz - 2) iz = gr_nz - 2;
        double tx = fx - ix, tz = fz - iz;
        const float *p = &gr_h[(size_t)iz * (size_t)gr_nx + (size_t)ix];
        double v0 = p[0] * (1.0 - tx) + p[1] * tx;
        double v1 = p[gr_nx] * (1.0 - tx) + p[gr_nx + 1] * tx;
        double v = v0 * (1.0 - tz) + v1 * tz;
        return std::isfinite(v) ? v : 0.0;
    }
    // Still-water level from the lowest tenth of filtered DEM samples inside
    // the outline (same rule the scenery water mesh uses).
    double water_level_for(const std::vector<V2> &outer, const std::vector<std::vector<V2>> &holes) const {
        double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
        for (const V2 &p : outer) {
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            z0 = std::min(z0, p.z); z1 = std::max(z1, p.z);
        }
        std::vector<double> hs;
        const int N = 16;
        for (int iy = 0; iy <= N; ++iy)
            for (int ix = 0; ix <= N; ++ix) {
                V2 q{x0 + (x1 - x0) * ix / N, z0 + (z1 - z0) * iy / N};
                if (!point_in_area(q, outer, holes)) continue;
                hs.push_back(dem_ground_xy(q.x, q.z));
            }
        if (hs.size() < 3) {
            for (const V2 &p : outer) hs.push_back(dem_ground_xy(p.x, p.z));
        }
        if (hs.empty()) return dem_ground_xy(0.5 * (x0 + x1), 0.5 * (z0 + z1)) - 0.17;
        std::sort(hs.begin(), hs.end());
        int take = std::max(1, (int)(hs.size() / 10));
        double sum = 0;
        for (int i = 0; i < take; ++i) sum += hs[i];
        return sum / (double)take - 0.17;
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
            double u = L2 > 1e-12 ? dot2(p - a, ab) / L2 : 0.0;
            // On the first and last segment let the projection run past the
            // route end, so a point behind the start (or past the end) gets
            // its true s and t. route_frame() extrapolates the same way, and
            // the ground grid bounds check can then reject it instead of
            // mapping it onto the wrong cell at s = 0 or s = end.
            if (k > 0) u = std::max(0.0, u);
            if (k < (int)route_pts.size() - 2) u = std::min(1.0, u);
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

    // nearest_track() with a starting hint: (ti, si) is the segment nearest
    // to the previous lateral sample. The grid search continues outward until
    // no unvisited cell can hold a nearer (or equal-distance) segment, so the
    // returned segment is the same as the unhinted search.
    void nearest_track_hint(double x, double z, int hint_t, int hint_s,
                            double *out_d, double *out_f, int *out_t, int *out_s) const {
        double best = 1e30, by = 0;
        int best_t = INT_MAX, best_s = INT_MAX;
        if (sg_built && hint_t >= 0 && hint_t < (int)tracks.size()) {
            const Track &tr = tracks[(size_t)hint_t];
            if (hint_s >= 0 && hint_s + 1 < (int)tr.pts.size()) {
                V2 a = tr.pts[(size_t)hint_s], b = tr.pts[(size_t)hint_s + 1];
                V2 ab = b - a;
                double L2 = dot2(ab, ab);
                double u = L2 > 1e-12 ? clampd(dot2(V2{x - a.x, z - a.z}, ab) / L2, 0.0, 1.0) : 0.0;
                V2 q = a + ab * u;
                double dx = x - q.x, dz = z - q.z;
                best = dx * dx + dz * dz;
                by = tr.y[(size_t)hint_s] * (1 - u) + tr.y[(size_t)hint_s + 1] * u;
                best_t = hint_t; best_s = hint_s;
            }
        }
        if (!sg_built) {
            for (int ti = 0; ti < (int)tracks.size(); ++ti) {
                const Track &tr = tracks[(size_t)ti];
                for (int si = 0; si + 1 < (int)tr.pts.size(); ++si) {
                    V2 a = tr.pts[(size_t)si], b = tr.pts[(size_t)si + 1];
                    V2 ab = b - a;
                    double L2 = dot2(ab, ab);
                    double u = L2 > 1e-12 ? clampd(dot2(V2{x - a.x, z - a.z}, ab) / L2, 0.0, 1.0) : 0.0;
                    V2 q = a + ab * u;
                    double dx = x - q.x, dz = z - q.z;
                    double d2 = dx * dx + dz * dz;
                    if (d2 < best || (d2 == best && (ti < best_t || (ti == best_t && si < best_s)))) {
                        best = d2;
                        by = tr.y[(size_t)si] * (1 - u) + tr.y[(size_t)si + 1] * u;
                        best_t = ti; best_s = si;
                    }
                }
            }
        } else {
            int cx = (int)std::floor((x - sg_x0) / sg_cell);
            int cz = (int)std::floor((z - sg_z0) / sg_cell);
            int max_r = std::max(std::max(cx, sg_nx - 1 - cx), std::max(cz, sg_nz - 1 - cz)) + 1;
            auto proc = [&](int ix, int iz) {
                if (ix < 0 || iz < 0 || ix >= sg_nx || iz >= sg_nz) return;
                for (const auto &ref : sg_cells[(size_t)ix + (size_t)iz * sg_nx]) {
                    const Track &tr = tracks[(size_t)ref.first];
                    const V2 a = tr.pts[(size_t)ref.second], b = tr.pts[(size_t)ref.second + 1];
                    V2 ab = b - a;
                    double L2 = dot2(ab, ab);
                    double u = L2 > 1e-12 ? clampd(dot2(V2{x - a.x, z - a.z}, ab) / L2, 0.0, 1.0) : 0.0;
                    V2 q = a + ab * u;
                    double dx = x - q.x, dz = z - q.z;
                    double d2 = dx * dx + dz * dz;
                    if (d2 < best || (d2 == best && (ref.first < best_t || (ref.first == best_t && ref.second < best_s)))) {
                        best = d2;
                        by = tr.y[(size_t)ref.second] * (1 - u) + tr.y[(size_t)ref.second + 1] * u;
                        best_t = ref.first; best_s = ref.second;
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
                if (best < 1e29 && best < lim * lim) break;
            }
        }
        if (out_d) *out_d = best < 1e29 ? std::sqrt(best) : 1e15;
        if (out_f) *out_f = by - cfg->ballast_depth;
        if (out_t) *out_t = best_t;
        if (out_s) *out_s = best_s;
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

// Running side helpers (defined above World::build_route).
static std::string detect_running_country(const WorldConfig &cfg, bool nwr_route, const JValue *els);
static bool country_is_left_hand(const std::string &cc);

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

static bool file_exists(const std::string &path) {
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    std::fclose(fp);
    return true;
}

// An area name is used in cache file names. It must not be a path.
static bool safe_area_name(const std::string &area) {
    if (area.empty() || area == "." || area == "..") return false;
    for (unsigned char c : area) {
        if (c == '/' || c == '\\' || c < 0x20) return false;
    }
    return true;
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
        const std::string path = cfg.cache_dir + "/" + name;
        if (d.load(path)) {
            I.dems.push_back(std::move(d));
        } else {
            std::fprintf(stderr, "[ow] DEM cache %s is empty, cut short or not a valid OWDEM001 file; skipped\n", path.c_str());
        }
    }
    if (I.dems.empty()) return false;
    bool covers = false;
    for (const Dem &d : I.dems)
        if (d.contains(cfg.start_lat, cfg.start_lon)) covers = true;
    return covers;
}

// Build the smoothed ground raster from the raw DEM for the corridor area.
// The area comes from the route polyline if it is known, else from the loaded
// window around the start point, plus a margin so water banks, road shoulders
// and building pads stay inside. Cell 10 m; coarser only for a very long route.
// Passes: 3x3 grey opening (min, max) then a Gaussian roll with sigma 25 m.
static bool build_ground_raster(World::Impl &I, const WorldConfig &cfg) {
    I.gr_ok = false;
    if (I.dems.empty()) return false;
    double minx = 1e30, maxx = -1e30, minz = 1e30, maxz = -1e30;
    auto add = [&](double x, double z) {
        minx = std::min(minx, x); maxx = std::max(maxx, x);
        minz = std::min(minz, z); maxz = std::max(maxz, z);
    };
    if (cfg.route_lat.size() >= 2 && cfg.route_lat.size() == cfg.route_lon.size()) {
        for (size_t i = 0; i < cfg.route_lat.size(); ++i) {
            V2 p = I.to_local(cfg.route_lat[i], cfg.route_lon[i]);
            add(p.x, p.z);
        }
    } else {
        double reach = std::max(cfg.ahead, cfg.back) + cfg.ground_half + 200.0;
        add(-reach, -reach); add(reach, reach);
    }
    double margin = cfg.ground_half + 200.0;
    minx -= margin; maxx += margin; minz -= margin; maxz += margin;
    double w = maxx - minx, h = maxz - minz;
    if (w < 1.0 || h < 1.0) return false;
    double cell = std::max(10.0, std::sqrt(w * h / 12000000.0));
    int nx = (int)std::ceil(w / cell) + 1, nz = (int)std::ceil(h / cell) + 1;
    if (nx < 3 || nz < 3 || nx > 8000 || nz > 8000) return false;
    std::vector<float> raw((size_t)nx * nz);
    for (int iz = 0; iz < nz; ++iz) {
        double z = minz + iz * cell;
        for (int ix = 0; ix < nx; ++ix) raw[(size_t)iz * nx + ix] = (float)I.dem_at_xy(minx + ix * cell, z);
    }
    // 3x3 grey opening (min then max, edge clamped): removes single-cell spikes
    // (tree clumps, roofs) and leaves slopes unchanged.
    auto pass3 = [&](const std::vector<float> &in, std::vector<float> &out, bool take_max) {
        out.resize(in.size());
        for (int iz = 0; iz < nz; ++iz) {
            int z0 = std::max(0, iz - 1), z1 = std::min(nz - 1, iz + 1);
            for (int ix = 0; ix < nx; ++ix) {
                int x0 = std::max(0, ix - 1), x1 = std::min(nx - 1, ix + 1);
                float v = in[(size_t)z0 * nx + x0];
                for (int kz = z0; kz <= z1; ++kz)
                    for (int kx = x0; kx <= x1; ++kx) {
                        float q = in[(size_t)kz * nx + kx];
                        v = take_max ? std::max(v, q) : std::min(v, q);
                    }
                out[(size_t)iz * nx + ix] = v;
            }
        }
    };
    std::vector<float> tmp, opened;
    pass3(raw, tmp, false);
    pass3(tmp, opened, true);
    // Gaussian roll (sigma 25 m): separable, edge clamped.
    double sigma = 25.0 / cell;
    int rad = std::max(1, (int)std::ceil(2.5 * sigma));
    std::vector<double> kern((size_t)(2 * rad + 1));
    double ksum = 0.0;
    for (int k = -rad; k <= rad; ++k) {
        double v = std::exp(-0.5 * (double)(k * k) / (sigma * sigma));
        kern[(size_t)(k + rad)] = v;
        ksum += v;
    }
    for (double &v : kern) v /= ksum;
    std::vector<float> hb((size_t)nx * nz, 0.0f), hc((size_t)nx * nz, 0.0f);
    for (int iz = 0; iz < nz; ++iz)
        for (int ix = 0; ix < nx; ++ix) {
            double s = 0.0;
            for (int k = -rad; k <= rad; ++k) {
                int jx = std::max(0, std::min(nx - 1, ix + k));
                s += (double)opened[(size_t)iz * nx + jx] * kern[(size_t)(k + rad)];
            }
            hb[(size_t)iz * nx + ix] = (float)s;
        }
    for (int iz = 0; iz < nz; ++iz)
        for (int ix = 0; ix < nx; ++ix) {
            double s = 0.0;
            for (int k = -rad; k <= rad; ++k) {
                int jz = std::max(0, std::min(nz - 1, iz + k));
                s += (double)hb[(size_t)jz * nx + ix] * kern[(size_t)(k + rad)];
            }
            hc[(size_t)iz * nx + ix] = (float)s;
        }
    I.gr_x0 = minx; I.gr_z0 = minz; I.gr_cell = cell; I.gr_nx = nx; I.gr_nz = nz;
    I.gr_h = std::move(hc);
    I.gr_ok = true;
    return true;
}

// Rebuild the smoothed ground raster when the final route reaches outside it
// (the route can move a little after the first build, e.g. a platform start).
static void ensure_ground_raster(World::Impl &I, const WorldConfig &cfg) {
    if (!I.gr_ok) { build_ground_raster(I, cfg); return; }
    for (const V2 &p : I.route_pts) {
        double lx = (p.x - I.gr_x0) / I.gr_cell, lz = (p.z - I.gr_z0) / I.gr_cell;
        if (lx < 0.0 || lz < 0.0 || lx > (double)(I.gr_nx - 1) || lz > (double)(I.gr_nz - 1)) {
            build_ground_raster(I, cfg);
            return;
        }
    }
}


// ---------------------------------------------------------------- ground features

static std::string lower_str_ascii(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static double ground_rule_point(const World::Impl &I, const WorldConfig &cfg, double x, double z, double nat) {
    if (I.tracks.empty()) return nat;
    double d = 0, f = 0;
    I.nearest_track(x, z, &d, &f);
    if (d <= cfg.flat_half) return f;
    double rise = (d - cfg.flat_half) / cfg.side_slope;
    return clampd(nat, f - rise, f + rise);
}

// Carve water into a ground height at one point. Still water: bed 0.8 m below
// the water level inside the outline, a 9 m lip at level - 0.12 m, then a bank
// at 0.45 rise/run (about 1 : 2.2) that climbs back to the natural ground.
// Flowing water (river or canal) follows the valley: a bed below the smoothed
// DEM along its ribbon.
static double carve_water_at(const World::Impl &I, double x, double z, double g, double nat) {
    if (I.water_beds.empty()) return g;
    V2 p{x, z};
    auto it = I.water_cells.find(grid_key((int)std::floor(x / 64.0), (int)std::floor(z / 64.0)));
    if (it == I.water_cells.end()) return g;
    double best = g;
    for (int wi : it->second) {
        const WaterBed &w = I.water_beds[(size_t)wi];
        if (x < w.x0 - 210.0 || x > w.x1 + 210.0 || z < w.z0 - 210.0 || z > w.z1 + 210.0) continue;
        if (w.flowing) {
            // River/channel: find the nearest point on the centreline and carve
            // the valley floor below the valley-following water surface. The
            // reach is wider than the ground cell so coarse cells cannot leave
            // the ribbon hanging above the hillside.
            V2 ab = w.b - w.a;
            double l2 = dot2(ab, ab);
            double t = l2 > 1e-12 ? clampd(dot2(p - w.a, ab) / l2, 0.0, 1.0) : 0.0;
            V2 q = w.a + ab * t;
            double d = dist2(p, q);
            double reach = w.hw + 22.0;
            if (d <= reach) {
                double natq = I.dem_ground_xy(q.x, q.z);
                double cap = natq - 0.55;
                if (d > w.hw + 6.0) {
                    // Blend all the way back to the natural ground at the reach
                    // edge, so the valley side has no step where it ends.
                    double e = (d - (w.hw + 6.0)) / 16.0;
                    e = e * e * (3.0 - 2.0 * e);
                    cap = cap + (nat - cap) * e;
                }
                best = std::min(best, cap);
            }
            continue;
        }
        bool inside = false;
        if (w.r <= 30.0) {
            double dc = dist2(p, V2{w.cx, w.cz});
            if (dc <= w.r * 0.9) inside = true;
        } else {
            inside = point_in_area(p, w.outer, w.holes);
        }
        if (inside) {
            best = std::min(best, w.level - 0.8);
            continue;
        }
        double d = (w.r <= 30.0) ? std::max(0.0, dist2(p, V2{w.cx, w.cz}) - w.r * 0.9) : ring_dist(p, w.outer);
        // Lip 9 m, then a bank rising at 0.45. The lip reaches past one 6.25 m
        // grid cell diagonal so even a narrow riverbank polygon has its
        // surrounding ground vertices below the water surface. The bank line
        // meets the natural ground by itself; a high terrace beside a low pond
        // becomes a long steady bank, never a wall.
        double cap = (d <= 9.0) ? (w.level - 0.12) : (w.level - 0.12 + (d - 9.0) * 0.45);
        if (best > cap) best = cap;
    }
    return best;
}

// Grade the ground to a road bed inside its carriageway and blend back over a
// shoulder. A cut keeps a wider flat shelf so coarse ground cannot poke through.
static double carve_road_at(const World::Impl &I, double x, double z, double g, double nat) {
    if (I.road_segs.empty()) return g;
    V2 p{x, z};
    auto it = I.road_cells.find(grid_key((int)std::floor(x / 64.0), (int)std::floor(z / 64.0)));
    if (it == I.road_cells.end()) return g;
    (void)nat;
    // Apply every nearby road one after another. Each blend is continuous in
    // space, so where two roads (a street and its pavement, a slip road and
    // its parent) meet the ground changes over the shoulder instead of
    // stepping. The shoulder is 3 m + 2 m per metre of cut/fill, so its slope
    // stays below about 0.75.
    for (int si : it->second) {
        const RoadSeg &sg = I.road_segs[(size_t)si];
        double d = seg_dist(p, sg.a, sg.b);
        if (d > sg.hw + 70.0) continue;
        V2 ab = sg.b - sg.a;
        double l2 = dot2(ab, ab);
        double t = l2 > 1e-12 ? clampd(dot2(p - sg.a, ab) / l2, 0.0, 1.0) : 0.0;
        double road_y = sg.ya + (sg.yb - sg.ya) * t;
        double target = road_y - 0.10;
        double delta = std::fabs(g - target);
        double shelf = sg.hw + (g > target + 0.01 ? 4.6 : 2.5);
        double w = 1.0;
        if (d > shelf) {
            double shoulder = clampd(3.0 + delta * 2.0, 3.0, 70.0);
            double e = d - shelf;
            if (e >= shoulder) continue;
            double t2 = e / shoulder;
            t2 = t2 * t2 * (3.0 - 2.0 * t2);
            w = 1.0 - t2;
        }
        g = g + (target - g) * w;
    }
    return g;
}

// Ground without building pads: filtered DEM, track formation rule, water and
// road carving. Used to choose each building pad level from its footprint.
static double pre_pad_ground(const World::Impl &I, const WorldConfig &cfg, double x, double z) {
    double nat = I.dem_ground_xy(x, z);
    double g = ground_rule_point(I, cfg, x, z, nat);
    g = carve_water_at(I, x, z, g, nat);
    g = carve_road_at(I, x, z, g, nat);
    if (!I.tracks.empty()) {
        double d = 0, f = 0;
        I.nearest_track(x, z, &d, &f);
        if (d <= cfg.flat_half) g = f;
        else {
            double rise = (d - cfg.flat_half) / cfg.side_slope;
            g = clampd(g, f - rise, f + rise);
        }
    }
    return g;
}

static void grade_building_pads(World::Impl &I, const WorldConfig &cfg) {
    if (I.pads_graded) return;
    I.pad_cells.clear();
    std::vector<double> plo(I.pads.size(), 1e30), phi(I.pads.size(), -1e30);
    std::vector<int> pgroup(I.pads.size(), -1);
    for (size_t pi = 0; pi < I.pads.size(); ++pi) {
        BuildPad &pad = I.pads[pi];
        if (pad.outer.size() < 3) continue;
        if (!pad.graded) {
            double lo = 1e30, hi = -1e30;
            auto sample = [&](V2 p) {
                double g = pre_pad_ground(I, cfg, p.x, p.z);
                lo = std::min(lo, g);
                hi = std::max(hi, g);
            };
            for (V2 p : pad.outer) sample(p);
            for (size_t i = 0; i < pad.outer.size(); ++i) sample((pad.outer[i] + pad.outer[(i + 1) % pad.outer.size()]) * 0.5);
            sample(ring_centroid(pad.outer));
            if (lo <= hi) {
                pad.y = 0.5 * (lo + hi);
                plo[pi] = lo; phi[pi] = hi; pgroup[pi] = pad.group;
            }
        }
        int ax = (int)std::floor((pad.x0 - 70.0) / 24.0), bx = (int)std::floor((pad.x1 + 70.0) / 24.0);
        int az = (int)std::floor((pad.z0 - 70.0) / 24.0), bz = (int)std::floor((pad.z1 + 70.0) / 24.0);
        for (int ix = ax; ix <= bx; ++ix)
            for (int iz = az; iz <= bz; ++iz) I.pad_cells[grid_key(ix, iz)].push_back((int)pi);
    }
    // Outer rings of one OSM multipolygon building (a mall with two wings, a
    // school with a hall and a classroom block) share one finished level, so
    // ground cannot jump between two ring pads a few metres apart.
    std::unordered_map<int, std::pair<double, double>> groups;
    for (size_t pi = 0; pi < I.pads.size(); ++pi) {
        if (pgroup[pi] < 0 || plo[pi] > phi[pi]) continue;
        auto it = groups.find(pgroup[pi]);
        if (it == groups.end()) groups[pgroup[pi]] = {plo[pi], phi[pi]};
        else {
            it->second.first = std::min(it->second.first, plo[pi]);
            it->second.second = std::max(it->second.second, phi[pi]);
        }
    }
    for (size_t pi = 0; pi < I.pads.size(); ++pi) {
        if (pgroup[pi] < 0 || plo[pi] > phi[pi]) continue;
        auto it = groups.find(pgroup[pi]);
        if (it != groups.end()) I.pads[pi].y = 0.5 * (it->second.first + it->second.second);
    }
    // Overlapping pads (a building outline and its parts, or courtyard wings)
    // share one finished level, so the ground under a footprint cannot step
    // between two different pad heights.
    std::vector<V2> cents(I.pads.size());
    for (size_t i = 0; i < I.pads.size(); ++i) cents[i] = ring_centroid(I.pads[i].outer);
    auto pads_overlap = [&](size_t a, size_t b) {
        const BuildPad &A = I.pads[a], &B = I.pads[b];
        if (A.x1 < B.x0 || B.x1 < A.x0 || A.z1 < B.z0 || B.z1 < A.z0) return false;
        if (point_in_ring(cents[a], B.outer) || point_in_ring(cents[b], A.outer)) return true;
        for (const V2 &p : A.outer) if (point_in_ring(p, B.outer)) return true;
        for (const V2 &p : B.outer) if (point_in_ring(p, A.outer)) return true;
        // Edge crossing or touching: two footprints overlap in a strip even
        // when no vertex of one lies inside the other.
        auto segs_cross = [](V2 p, V2 p2, V2 q, V2 q2) {
            auto cr = [](V2 a, V2 b) { return a.x * b.z - a.z * b.x; };
            V2 r = p2 - p, s = q2 - q;
            double den = cr(r, s);
            if (std::fabs(den) < 1e-12) return false;
            double t = cr(q - p, s) / den;
            double u = cr(q - p, r) / den;
            return t >= -1e-9 && t <= 1.0 + 1e-9 && u >= -1e-9 && u <= 1.0 + 1e-9;
        };
        for (size_t i = 0; i < A.outer.size(); ++i) {
            V2 a0 = A.outer[i], a1 = A.outer[(i + 1) % A.outer.size()];
            for (size_t j = 0; j < B.outer.size(); ++j) {
                V2 b0 = B.outer[j], b1 = B.outer[(j + 1) % B.outer.size()];
                if (segs_cross(a0, a1, b0, b1)) return true;
            }
        }
        return false;
    };
    for (size_t pi = 0; pi < I.pads.size(); ++pi) {
        BuildPad &pad = I.pads[pi];
        if (pad.outer.size() < 3) continue;
        if (pad.graded) continue;
        int best_j = -1;
        int ax = (int)std::floor((pad.x0 - 2.0) / 24.0), bx = (int)std::floor((pad.x1 + 2.0) / 24.0);
        int az = (int)std::floor((pad.z0 - 2.0) / 24.0), bz = (int)std::floor((pad.z1 + 2.0) / 24.0);
        for (int ix = ax; ix <= bx && best_j < 0; ++ix)
            for (int iz = az; iz <= bz && best_j < 0; ++iz) {
                auto it = I.pad_cells.find(grid_key(ix, iz));
                if (it == I.pad_cells.end()) continue;
                for (int j : it->second) {
                    if (j >= (int)pi) continue;
                    if (pads_overlap(pi, (size_t)j)) {
                        if (best_j < 0 || j < best_j) { best_j = j; break; }
                    }
                }
            }
        if (best_j >= 0) pad.y = I.pads[(size_t)best_j].y;
        pad.graded = true;
    }
    I.pads_graded = true;
}

// Apply one building pad at a point: 1 inside the footprint and a 2.5 m level
// rim, then a smooth fall to 0 across an apron of 5 m + 2.2 m per metre of
// cut/fill, capped at 60 m. The resulting bank stays at or below about 0.68
// rise/run, even under a large store on a slope.
static double pad_weight_at(const World::Impl &I, double x, double z, double natural, double &pad_y) {
    int ix = (int)std::floor(x / 24.0), iz = (int)std::floor(z / 24.0);
    auto it = I.pad_cells.find(grid_key(ix, iz));
    if (it == I.pad_cells.end()) return 0.0;
    V2 p{x, z};
    double best_w = 0.0, best_d = 1e30;
    int best_prio = 0;
    for (int pi : it->second) {
        const BuildPad &pad = I.pads[(size_t)pi];
        if (x < pad.x0 - 70.0 || x > pad.x1 + 70.0 || z < pad.z0 - 70.0 || z > pad.z1 + 70.0) continue;
        double w = 0.0;
        double d = point_in_ring(p, pad.outer) ? 0.0 : ring_dist(p, pad.outer);
        if (d <= 2.5) {
            w = 1.0; // footprint plus a 2.5 m level rim, so a 6.25 m ground cell sits flat
        } else {
            double delta = std::fabs(pad.y - natural);
            double apron = clampd(5.0 + delta * 2.2, 5.0, 60.0);
            double e = d - 2.5;
            if (e < apron) {
                double t = e / apron;
                w = 1.0 - t * t * (3.0 - 2.0 * t);
            }
        }
        if (w <= 0.0) continue;
        // A full-weight rim of one pad can touch the rim of a neighbour.
        // Pick the pad whose footprint is closest, so each building owns its
        // own level and a neighbour cannot tilt the ground through the walls.
        int prio = (w >= 0.999) ? 2 : 1;
        bool take = false;
        if (prio > best_prio) take = true;
        else if (prio == best_prio) {
            if (prio == 2) take = d < best_d - 1e-9;
            else take = w > best_w;
        }
        if (take) {
            best_prio = prio; best_d = d; best_w = w; pad_y = pad.y;
        }
    }
    return best_w;
}

// Parse the land cover, water, road and building layers from the cached OSM
// reply and build the spatial grids the ground field uses.
static void apply_ground_features(World::Impl &I, const WorldConfig &cfg, const JValue &els, WorldStats &stats, bool reset) {
    if (reset) {
        I.land_areas.clear(); I.water_beds.clear(); I.pads.clear(); I.road_segs.clear();
        I.land_cells.clear(); I.water_cells.clear(); I.pad_cells.clear(); I.road_cells.clear();
        I.ground_seen.clear();
        I.road_ways = 0;
        I.pad_group_seq = 0;
    }
    I.pads_graded = false;
    auto elem_key = [](const JValue &e) -> long long {
        long long id = (long long)e.n("id");
        std::string t = e.s("type");
        long long tc = (t == "node") ? 0 : (t == "way" ? 1 : 2);
        return (id << 2) | tc;
    };

    auto add_cells = [](std::unordered_map<long long, std::vector<int>> &cells, int idx,
                        double x0, double z0, double x1, double z1, double cell, double pad) {
        int ax = (int)std::floor((x0 - pad) / cell), bx = (int)std::floor((x1 + pad) / cell);
        int az = (int)std::floor((z0 - pad) / cell), bz = (int)std::floor((z1 + pad) / cell);
        if ((long long)(bx - ax + 1) * (long long)(bz - az + 1) > 200000LL) return;
        for (int ix = ax; ix <= bx; ++ix)
            for (int iz = az; iz <= bz; ++iz) cells[grid_key(ix, iz)].push_back(idx);
    };
    auto read_ring = [&](const JValue *geom, std::vector<V2> &out) {
        if (!geom || geom->type != JValue::Arr) return;
        out.clear();
        out.reserve(geom->arr.size());
        for (const JValue &g : geom->arr) out.push_back(I.to_local(g.n("lat"), g.n("lon")));
    };
    auto is_closed = [](const std::vector<V2> &r) {
        return r.size() >= 4 && dist2(r.front(), r.back()) < 0.05;
    };
    auto num_tag = [](const JValue &tags, const char *k, double def) {
        std::string v = tags.s(k);
        if (v.empty()) return def;
        char *endp = nullptr;
        double d = std::strtod(v.c_str(), &endp);
        return endp != v.c_str() ? d : def;
    };
    auto area_kind_of = [](const JValue &tags) -> std::string {
        std::string natural = lower_str_ascii(tags.s("natural"));
        std::string landuse = lower_str_ascii(tags.s("landuse"));
        std::string leisure = lower_str_ascii(tags.s("leisure"));
        std::string waterway = lower_str_ascii(tags.s("waterway"));
        if (natural == "water" || landuse == "reservoir" || waterway == "riverbank" || waterway == "dock" ||
            natural == "bay" || natural == "strait")
            return "water";
        if (natural == "bare_rock" || natural == "scree" || natural == "rock") return "rock";
        if (natural == "sand" || natural == "beach" || natural == "shingle") return "sand";
        if (natural == "wetland") return "wetland";
        if (natural == "wood" || landuse == "forest") return "wood";
        if (natural == "scrub" || natural == "heath" || natural == "grassland") return "scrub";
        if (landuse == "farmland" || landuse == "orchard" || landuse == "allotments") return "farmland";
        if (landuse == "residential" || landuse == "industrial" || landuse == "commercial" || landuse == "retail" ||
            landuse == "farmyard" || landuse == "quarry" || landuse == "landfill" || landuse == "brownfield" ||
            landuse == "greenfield" || landuse == "railway" || landuse == "construction")
            return "urban";
        if (leisure == "park" || leisure == "garden" || leisure == "nature_reserve" || leisure == "common" ||
            leisure == "golf_course" || leisure == "pitch" || leisure == "playing_fields" ||
            leisure == "recreation_ground" || landuse == "recreation_ground" || landuse == "village_green" ||
            landuse == "cemetery" || landuse == "grass" || landuse == "meadow" || natural == "fell" ||
            natural == "moor")
            return "green";
        return "";
    };
    auto road_half_width = [&](const JValue &tags, const std::string &sub) {
        std::string hw = lower_str_ascii(sub);
        bool path = hw == "footway" || hw == "path" || hw == "cycleway" || hw == "steps" ||
                    hw == "pedestrian" || hw == "corridor" || hw == "bridleway";
        double w = 3.0;
        if (hw == "motorway" || hw == "trunk" || hw == "motorway_link" || hw == "trunk_link") w = 11.0;
        else if (hw == "primary" || hw == "primary_link") w = 9.0;
        else if (hw == "secondary" || hw == "secondary_link") w = 7.5;
        else if (hw == "tertiary" || hw == "tertiary_link") w = 6.5;
        else if (hw == "residential" || hw == "living_street" || hw == "unclassified" || hw == "road") w = 5.5;
        else if (hw == "service") w = 3.5;
        else if (hw == "track") w = 2.6;
        else if (path) w = 1.6;
        double tw = num_tag(tags, "width", 0.0);
        if (tw > 0.6) w = tw;
        else {
            double lanes = num_tag(tags, "lanes", 0.0);
            if (lanes >= 1.0 && !path && hw != "service" && hw != "track") w = std::max(w, lanes * 3.2);
        }
        return 0.5 * clampd(w, 1.0, 30.0);
    };

    auto add_water_bed = [&](std::vector<V2> outer, std::vector<std::vector<V2>> holes) {
        if (outer.size() < 3) return;
        WaterBed w;
        w.outer = std::move(outer);
        w.holes = std::move(holes);
        w.x0 = w.z0 = 1e30; w.x1 = w.z1 = -1e30;
        for (const V2 &p : w.outer) {
            w.x0 = std::min(w.x0, p.x); w.x1 = std::max(w.x1, p.x);
            w.z0 = std::min(w.z0, p.z); w.z1 = std::max(w.z1, p.z);
        }
        V2 c = ring_centroid(w.outer);
        w.cx = c.x; w.cz = c.z; w.r = 4.0;
        for (const V2 &p : w.outer) w.r = std::max(w.r, dist2(p, c));
        w.level = I.water_level_for(w.outer, w.holes);
        int idx = (int)I.water_beds.size();
        I.water_beds.push_back(std::move(w));
        add_cells(I.water_cells, idx, I.water_beds.back().x0, I.water_beds.back().z0,
                  I.water_beds.back().x1, I.water_beds.back().z1, 64.0, 210.0);
        stats.water_areas++;
    };
    auto add_land_area = [&](const std::string &kind, const JValue &tags, const std::string &natural,
                             const std::string &landuse, std::vector<V2> outer) {
        if (outer.size() < 3) return;
        LandArea la;
        la.outer = std::move(outer);
        la.x0 = la.z0 = 1e30; la.x1 = la.z1 = -1e30;
        for (const V2 &p : la.outer) {
            la.x0 = std::min(la.x0, p.x); la.x1 = std::max(la.x1, p.x);
            la.z0 = std::min(la.z0, p.z); la.z1 = std::max(la.z1, p.z);
        }
        V2 c = ring_centroid(la.outer);
        double rad = 0.0;
        for (const V2 &p : la.outer) rad = std::max(rad, dist2(p, c));
        double h = std::sin(c.x * 12.9898 + c.z * 78.233 + rad * 0.371 + (double)la.outer.size() * 1.13) * 43758.5453;
        h -= std::floor(h);
        la.seed = (float)clampd(h, 0.03, 0.97);
        auto setw = [&](float g, float m, float so, float r) {
            la.w[0] = g; la.w[1] = m; la.w[2] = so; la.w[3] = r;
        };
        if (kind == "wood") setw(0.14f, 0.04f, 0.82f, 0.0f);
        else if (kind == "scrub") setw(0.34f, 0.30f, 0.36f, 0.0f);
        else if (kind == "farmland") {
            if (landuse == "orchard") setw(0.40f, 0.30f, 0.30f, 0.0f);
            else if (la.seed < 0.30f) setw(0.25f, 0.20f, 0.55f, 0.0f);
            else if (la.seed < 0.55f) setw(0.38f, 0.52f, 0.10f, 0.0f);
            else setw(0.45f, 0.50f, 0.05f, 0.0f);
        } else if (kind == "urban") setw(0.30f, 0.08f, 0.30f, 0.0f);
        else if (kind == "green") {
            if (landuse == "meadow" || natural == "grassland" || natural == "moor" || natural == "fell")
                setw(0.36f, 0.56f, 0.08f, 0.0f);
            else setw(0.72f, 0.28f, 0.0f, 0.0f);
        } else if (kind == "wetland") setw(0.35f, 0.18f, 0.37f, 0.0f);
        else if (kind == "rock") setw(0.0f, 0.0f, 0.12f, 0.88f);
        else if (kind == "sand") setw(0.0f, 0.05f, 0.25f, 0.0f);
        else setw(0.45f, 0.10f, 0.25f, 0.0f);
        int idx = (int)I.land_areas.size();
        I.land_areas.push_back(std::move(la));
        add_cells(I.land_cells, idx, I.land_areas.back().x0, I.land_areas.back().z0,
                  I.land_areas.back().x1, I.land_areas.back().z1, 128.0, 0.0);
    };

    for (const JValue &e : els.arr) {
        if (e.s("type") != "way") continue;
        const JValue *tags = e.get("tags");
        if (!tags || tags->type != JValue::Obj) continue;
        if (!I.ground_seen.insert(elem_key(e)).second) continue;
        const std::string natural = lower_str_ascii(tags->s("natural"));
        const std::string landuse = lower_str_ascii(tags->s("landuse"));
        const std::string highway = lower_str_ascii(tags->s("highway"));
        const std::string waterway = lower_str_ascii(tags->s("waterway"));
        const std::string building = lower_str_ascii(tags->s("building"));
        const std::string bpart = lower_str_ascii(tags->s("building:part"));
        std::vector<V2> ring;
        read_ring(e.get("geometry"), ring);
        if (ring.size() < 2) continue;

        // ---- buildings (closed ways)
        if (((!building.empty() && building != "no") || (!bpart.empty() && bpart != "no")) && is_closed(ring)) {
            BuildPad pad;
            pad.outer.assign(ring.begin(), ring.end() - 1);
            if (pad.outer.size() >= 3) {
                pad.x0 = pad.z0 = 1e30; pad.x1 = pad.z1 = -1e30;
                for (const V2 &p : pad.outer) {
                    pad.x0 = std::min(pad.x0, p.x); pad.x1 = std::max(pad.x1, p.x);
                    pad.z0 = std::min(pad.z0, p.z); pad.z1 = std::max(pad.z1, p.z);
                }
                I.pads.push_back(std::move(pad));
            }
            continue;
        }
        // ---- NWR only: land cover and water are off; buildings and roads stay.
        const bool land_off = (cfg.map_source == "nwr");
        // ---- highways: road beds and verges
        if (!highway.empty() && highway != "bus_stop" && highway != "elevator" && highway != "via_ferrata") {
            if (tags->has("bridge") || tags->has("tunnel") || tags->has("covered")) continue;
            if ((int)num_tag(*tags, "layer", 0.0) != 0) continue;
            double hw = road_half_width(*tags, highway);
            std::vector<V2> pts;
            for (size_t i = 0; i + 1 < ring.size(); ++i) {
                V2 a = ring[i], b = ring[i + 1];
                if (pts.empty()) pts.push_back(a);
                double L = dist2(a, b);
                if (L < 0.25) continue;
                int n = std::max(1, (int)std::ceil(L / 8.0));
                for (int k = 1; k <= n; ++k) pts.push_back(a + (b - a) * ((double)k / n));
            }
            if (pts.size() < 2) continue;
            std::vector<double> ys(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) ys[i] = I.dem_ground_xy(pts[i].x, pts[i].z);
            for (size_t i = 1; i < pts.size(); ++i) {
                double lim = 0.12 * dist2(pts[i], pts[i - 1]);
                ys[i] = clampd(ys[i], ys[i - 1] - lim, ys[i - 1] + lim);
            }
            for (size_t i = pts.size() - 1; i-- > 0;) {
                double lim = 0.12 * dist2(pts[i + 1], pts[i]);
                ys[i] = clampd(ys[i], ys[i + 1] - lim, ys[i + 1] + lim);
            }
            I.road_ways++;
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                V2 a = pts[i], b = pts[i + 1];
                if (dist2(a, b) < 0.05) continue;
                RoadSeg sg;
                sg.a = a; sg.b = b; sg.ya = ys[i]; sg.yb = ys[i + 1]; sg.hw = hw;
                int idx = (int)I.road_segs.size();
                I.road_segs.push_back(sg);
                add_cells(I.road_cells, idx, std::min(a.x, b.x), std::min(a.z, b.z),
                          std::max(a.x, b.x), std::max(a.z, b.z), 64.0, 75.0);
            }
            continue;
        }
        if (land_off) continue;
        // ---- waterways: rivers and canals as valley-following beds.
        // A closed river polygon tagged natural=water is still water, not a
        // line around its bank.
        bool closed_water_area = is_closed(ring) &&
            (natural == "water" || landuse == "reservoir" || waterway == "riverbank" || waterway == "dock");
        if ((waterway == "river" || waterway == "canal") && !closed_water_area) {
            if (tags->has("tunnel") || tags->has("covered")) continue;
            double hw = waterway == "canal" ? 3.0 : 5.0;
            double wdt = num_tag(*tags, "width", 0.0);
            if (wdt > 1.0 && wdt < 200.0) hw = 0.5 * wdt;
            for (size_t i = 0; i + 1 < ring.size(); ++i) {
                V2 a = ring[i], b = ring[i + 1];
                if (dist2(a, b) < 0.1) continue;
                WaterBed w;
                w.flowing = true;
                w.a = a; w.b = b; w.hw = hw + 0.5;
                double reach = w.hw + 18.0;
                w.x0 = std::min(a.x, b.x) - reach; w.x1 = std::max(a.x, b.x) + reach;
                w.z0 = std::min(a.z, b.z) - reach; w.z1 = std::max(a.z, b.z) + reach;
                w.cx = 0.5 * (a.x + b.x); w.cz = 0.5 * (a.z + b.z);
                w.r = 0.5 * dist2(a, b) + w.hw;
                int idx = (int)I.water_beds.size();
                I.water_beds.push_back(w);
                add_cells(I.water_cells, idx, w.x0, w.z0, w.x1, w.z1, 64.0, 20.0);
            }
            continue;
        }
        // ---- closed areas: water, land cover
        if (!is_closed(ring)) continue;
        std::string kind = area_kind_of(*tags);
        if (kind.empty()) continue;
        std::vector<V2> outer(ring.begin(), ring.end() - 1);
        if (outer.size() < 3) continue;
        if (kind == "water") {
            add_water_bed(std::move(outer), {});
            continue;
        }
        add_land_area(kind, *tags, natural, landuse, std::move(outer));
    }
    // Multipolygon relations (lakes, forests, building complexes): member
    // geometry is already in the OSM reply, so use it the same way as ways.
    int pad_group_seq = I.pad_group_seq;
    for (const JValue &e : els.arr) {
        if (e.s("type") != "relation") continue;
        const JValue *tags = e.get("tags");
        if (!tags || tags->type != JValue::Obj) continue;
        if (!I.ground_seen.insert(elem_key(e)).second) continue;
        std::string rtype = lower_str_ascii(tags->s("type"));
        if (rtype != "multipolygon" && rtype != "boundary") continue;
        const JValue *mem = e.get("members");
        if (!mem || mem->type != JValue::Arr) continue;
        std::vector<std::vector<V2>> outers;
        std::vector<std::vector<V2>> holes;
        for (const JValue &m : mem->arr) {
            if (m.s("type") != "way") continue;
            std::string role = lower_str_ascii(m.s("role"));
            std::vector<V2> ring;
            read_ring(m.get("geometry"), ring);
            if (ring.size() < 3) continue;
            if (is_closed(ring)) ring.pop_back();
            if (role == "inner") holes.push_back(std::move(ring));
            else if (role == "outer" || role.empty()) outers.push_back(std::move(ring));
        }
        if (outers.empty()) continue;
        const std::string natural = lower_str_ascii(tags->s("natural"));
        const std::string landuse = lower_str_ascii(tags->s("landuse"));
        const std::string building = lower_str_ascii(tags->s("building"));
        const std::string bpart = lower_str_ascii(tags->s("building:part"));
        bool is_building = (!building.empty() && building != "no") || (!bpart.empty() && bpart != "no");
        if (is_building) {
            int group = ++pad_group_seq;
            for (auto &outer : outers) {
                if (outer.size() < 3) continue;
                BuildPad pad;
                pad.outer = outer;
                pad.group = group;
                pad.x0 = pad.z0 = 1e30; pad.x1 = pad.z1 = -1e30;
                for (const V2 &p : pad.outer) {
                    pad.x0 = std::min(pad.x0, p.x); pad.x1 = std::max(pad.x1, p.x);
                    pad.z0 = std::min(pad.z0, p.z); pad.z1 = std::max(pad.z1, p.z);
                }
                I.pads.push_back(std::move(pad));
            }
            continue;
        }
        if (cfg.map_source == "nwr") continue; // NWR only: no OpenStreetMap land cover or water
        std::string kind = area_kind_of(*tags);
        if (kind.empty()) continue;
        for (auto &outer : outers) {
            if (outer.size() < 3) continue;
            if (kind == "water") {
                add_water_bed(outer, holes);
            } else {
                add_land_area(kind, *tags, natural, landuse, outer);
            }
        }
    }
    I.pad_group_seq = pad_group_seq;
    stats.land_areas = (int)I.land_areas.size();
    stats.water_beds = (int)I.water_beds.size();
    stats.building_pads = (int)I.pads.size();
    stats.road_beds = I.road_ways;
}

static void load_ground_features(World::Impl &I, const WorldConfig &cfg, const JValue &els, WorldStats &stats) {
    apply_ground_features(I, cfg, els, stats, true);
}

static void load_nwr_window(World::Impl &I, const WorldConfig &cfg, WorldStats &stats);

// Planned NWR route that starts at a station: pick a platform of that station
// from the OSM platform ways and start the route on the track that serves the
// platform, at the platform end behind the direction of travel. Then the
// train can stand along the platform with its front at the stopping point.
static void adjust_route_start_to_platform(World::Impl &I, const ow::JValue &els, WorldConfig &cfg) {
    if (!I.nwr || !I.nwr->ready()) return;
    if (cfg.route_lat.size() < 2 || cfg.route_lon.size() != cfg.route_lat.size()) return;
    ownwr::LatLon start{cfg.route_lat.front(), cfg.route_lon.front()};
    ownwr::LatLon end{cfg.route_lat.back(), cfg.route_lon.back()};
    // The re-planned route ends at the chosen destination, not at the end of
    // the overrun tail past it. The NWR plan adds its own tail once.
    if (cfg.route_trip_end_lat <= 90.0 && cfg.route_trip_end_lat >= -90.0 &&
        cfg.route_trip_end_lon >= -180.0 && cfg.route_trip_end_lon <= 180.0) {
        end = {cfg.route_trip_end_lat, cfg.route_trip_end_lon};
    }
    struct Plat { long long id = 0; double lat = 0, lon = 0; std::vector<ownwr::LatLon> pts; };
    std::vector<Plat> plats;
    double st_lat = 0, st_lon = 0, st_d = 1e30;
    bool have_st = false;
    for (const ow::JValue &e : els.arr) {
        std::string type = e.s("type");
        const ow::JValue *tags = e.get("tags");
        if (!tags) continue;
        std::string rw = tags->s("railway");
        std::string pt = tags->s("public_transport");
        bool is_st = (rw == "station" || rw == "halt" || pt == "station");
        bool is_pl = (rw == "platform" || pt == "platform");
        if (type == "node") {
            const ow::JValue *la = e.get("lat");
            const ow::JValue *lo = e.get("lon");
            if (!la || !lo || la->type != ow::JValue::Num || lo->type != ow::JValue::Num) continue;
            ownwr::LatLon p{la->num, lo->num};
            if (is_st) {
                double d = ownwr::Store::haversine_m(start, p);
                if (d < st_d) { st_d = d; st_lat = p.lat; st_lon = p.lon; have_st = true; }
            } else if (is_pl) {
                Plat c; c.id = (long long)e.n("id"); c.lat = p.lat; c.lon = p.lon; c.pts.push_back(p);
                plats.push_back(std::move(c));
            }
        } else if (type == "way") {
            if (!is_st && !is_pl) continue;
            const ow::JValue *geom = e.get("geometry");
            if (!geom || geom->type != ow::JValue::Arr || geom->arr.size() < 2) continue;
            double la = 0, lo = 0;
            std::vector<ownwr::LatLon> pts;
            for (const ow::JValue &q : geom->arr) {
                double a = q.n("lat"), o = q.n("lon");
                pts.push_back({a, o}); la += a; lo += o;
            }
            la /= (double)pts.size(); lo /= (double)pts.size();
            ownwr::LatLon c0{la, lo};
            if (is_st) {
                double d = ownwr::Store::haversine_m(start, c0);
                if (d < st_d) { st_d = d; st_lat = la; st_lon = lo; have_st = true; }
            }
            if (is_pl) {
                Plat c; c.id = (long long)e.n("id"); c.lat = la; c.lon = lo; c.pts = std::move(pts);
                plats.push_back(std::move(c));
            }
        }
    }
    if (!have_st || st_d > 300.0) return;
    ownwr::LatLon station{st_lat, st_lon};
    const double latm = 111132.92, lonm = 111412.84 * std::cos(rad(st_lat));
    auto dir_of = [&](const std::vector<ownwr::LatLon> &pts, double ref_lat, double ref_lon, double &hx, double &hz) -> bool {
        double acc = 0, sx = 0, sz = 0;
        for (size_t k = 1; k < pts.size() && acc < 15.0; ++k) {
            double x0 = (pts[k - 1].lon - ref_lon) * lonm, z0 = (pts[k - 1].lat - ref_lat) * latm;
            double x1 = (pts[k].lon - ref_lon) * lonm, z1 = (pts[k].lat - ref_lat) * latm;
            double seg = std::hypot(x1 - x0, z1 - z0);
            if (seg <= 1e-6) continue;
            double take = std::min(seg, 15.0 - acc);
            sx += (x1 - x0) / seg * take; sz += (z1 - z0) / seg * take; acc += take;
        }
        double l = std::hypot(sx, sz);
        if (l <= 1e-6) return false;
        hx = sx / l; hz = sz / l;
        return true;
    };
    double ex = (end.lon - start.lon) * lonm, ez = (end.lat - start.lat) * latm;
    double el = std::hypot(ex, ez);
    if (el > 1e-6) { ex /= el; ez /= el; }
    // NWR links near the start station: the serving track of each platform is
    // the aligned link nearest the platform centre.
    ownwr::Bbox wb{st_lat - 0.004, st_lon - 0.004, st_lat + 0.004, st_lon + 0.004};
    std::vector<ownwr::Link> near_links = I.nwr->links_in(wb);
    struct Best { bool ok = false; bool on_running = false; long long id = 0; double d_station = 0, plat_len = 0; std::vector<ownwr::LatLon> pts; };
    Best best;
    for (const Plat &pl : plats) {
        double dc = ownwr::Store::haversine_m({pl.lat, pl.lon}, station);
        if (dc > 150.0) continue;
        ownwr::RoutePlan rp = I.nwr->plan({pl.lat, pl.lon}, end);
        if (!rp.ok || rp.points.size() < 2 || rp.start_snap_m > 25.0) continue;
        double hx = 0, hz = 0;
        if (!dir_of(rp.points, pl.lat, pl.lon, hx, hz)) continue;
        if (el > 1e-6 && hx * ex + hz * ez < -0.2) continue;  // track heads away from the destination
        auto xy = [&](const ownwr::LatLon &p, double &x, double &z) {
            x = (p.lon - pl.lon) * lonm; z = (p.lat - pl.lat) * latm;
        };
        // Nearest link to the platform centre that runs along the platform.
        int slink = -1;
        double sdist = 1e30;
        for (int li = 0; li < (int)near_links.size(); ++li) {
            const ownwr::Link &L = near_links[(size_t)li];
            if (L.pts.size() < 2) continue;
            for (size_t k = 0; k + 1 < L.pts.size(); ++k) {
                double ax, az, bx, bz; xy(L.pts[k], ax, az); xy(L.pts[k + 1], bx, bz);
                double dx = bx - ax, dz = bz - az;
                double dd = dx * dx + dz * dz;
                if (dd <= 1e-9) continue;
                double t = std::clamp(-(ax * dx + az * dz) / dd, 0.0, 1.0);
                double qx = ax + dx * t, qz = az + dz * t;
                double dist = std::hypot(qx, qz);
                double l = std::sqrt(dd);
                if (std::fabs((dx / l) * hx + (dz / l) * hz) < 0.6) continue;
                if (dist < sdist) { sdist = dist; slink = li; }
            }
        }
        if (slink < 0 || sdist > 25.0) continue;
        // Running side: is the platform track the running line, or is there
        // another parallel running line on the driver's side of it? Where a
        // station has more than one line, the platform on the running line wins.
        bool on_running = true;
        {
            const ownwr::Link &L0 = near_links[(size_t)slink];
            double cx = 0, cz = 0, cdist = 1e30;
            for (size_t k = 0; k + 1 < L0.pts.size(); ++k) {
                double ax, az, bx, bz; xy(L0.pts[k], ax, az); xy(L0.pts[k + 1], bx, bz);
                double dx = bx - ax, dz = bz - az, dd = dx * dx + dz * dz;
                double t = dd > 1e-9 ? std::clamp(-(ax * dx + az * dz) / dd, 0.0, 1.0) : 0.0;
                double qx = ax + dx * t, qz = az + dz * t;
                double dist = std::hypot(qx, qz);
                if (dist < cdist) { cdist = dist; cx = qx; cz = qz; }
            }
            const double lx = -hz, lz = hx;  // left of travel in (east, north)
            for (int li = 0; li < (int)near_links.size() && on_running; ++li) {
                if (li == slink) continue;
                const ownwr::Link &L2 = near_links[(size_t)li];
                for (size_t k = 0; k + 1 < L2.pts.size(); ++k) {
                    double ax, az, bx, bz; xy(L2.pts[k], ax, az); xy(L2.pts[k + 1], bx, bz);
                    double dx = bx - ax, dz = bz - az, dd = dx * dx + dz * dz;
                    if (dd < 1e-9) continue;
                    double t = std::clamp(((cx - ax) * dx + (cz - az) * dz) / dd, 0.0, 1.0);
                    double qx = ax + dx * t, qz = az + dz * t;
                    double l = std::sqrt(dd);
                    if (std::fabs((dx / l) * hx + (dz / l) * hz) < 0.94) continue;  // not parallel
                    if (std::fabs((qx - cx) * hx + (qz - cz) * hz) > 3.0) continue;
                    double lat = (qx - cx) * lx + (qz - cz) * lz;  // + = left of travel
                    double need = I.run_side < 0 ? lat : -lat;
                    if (need >= 1.8 && need <= 9.0) { on_running = false; break; }
                }
            }
        }
        // Platform extent along the travel direction, and the point on the
        // serving track level with the platform rear end (behind travel).
        double minp = 1e30, maxp = -1e30;
        double rx = 0, rz = 0;  // platform rear end, relative to platform centre
        for (const ownwr::LatLon &p : pl.pts) {
            double x, z; xy(p, x, z);
            double pr = x * hx + z * hz;
            if (pr < minp) { minp = pr; rx = x; rz = z; }
            maxp = std::max(maxp, pr);
        }
        const ownwr::Link &L = near_links[(size_t)slink];
        bool have_start = false;
        double best_close = 1e30;
        ownwr::LatLon rear_pt{0, 0};
        for (size_t k = 0; k + 1 < L.pts.size(); ++k) {
            double ax, az, bx, bz; xy(L.pts[k], ax, az); xy(L.pts[k + 1], bx, bz);
            double p0 = ax * hx + az * hz, p1 = bx * hx + bz * hz;
            double lo = std::min(p0, p1), hi = std::max(p0, p1);
            if (minp < lo - 1e-6 || minp > hi + 1e-6) continue;
            double den = p1 - p0;
            double t = std::fabs(den) > 1e-9 ? (minp - p0) / den : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            double qx = ax + (bx - ax) * t, qz = az + (bz - az) * t;
            double close = std::hypot(qx - rx, qz - rz);
            if (close < best_close) {
                best_close = close;
                rear_pt.lat = L.pts[k].lat + (L.pts[k + 1].lat - L.pts[k].lat) * t;
                rear_pt.lon = L.pts[k].lon + (L.pts[k + 1].lon - L.pts[k].lon) * t;
                have_start = true;
            }
        }
        if (!have_start || best_close > 25.0) continue;
        // Plan from the platform rear point on that serving track.
        ownwr::RoutePlan rp2 = I.nwr->plan(rear_pt, end);
        if (!rp2.ok || rp2.points.size() < 2 || rp2.start_snap_m > 2.5) continue;
        double h2x = 0, h2z = 0;
        if (!dir_of(rp2.points, rear_pt.lat, rear_pt.lon, h2x, h2z)) continue;
        if (h2x * hx + h2z * hz < 0.8) continue;
        double plat_len = maxp - minp;
        if (std::getenv("OW_RUN_SIDE_DEBUG"))
            std::fprintf(stderr, "[runside] platform candidate id=%lld d_station=%.1f len=%.1f on_running=%d\n", pl.id, dc, plat_len, on_running ? 1 : 0);
        bool better = !best.ok || (on_running && !best.on_running) ||
                      (on_running == best.on_running &&
                       (dc < best.d_station - 0.5 ||
                        (std::fabs(dc - best.d_station) <= 0.5 && plat_len > best.plat_len + 0.5)));
        if (better) {
            best.ok = true; best.on_running = on_running; best.id = pl.id; best.d_station = dc; best.plat_len = plat_len; best.pts = rp2.points;
        }
    }
    if (best.ok && best.pts.size() >= 2) {
        cfg.route_lat.clear(); cfg.route_lon.clear();
        for (const ownwr::LatLon &p : best.pts) { cfg.route_lat.push_back(p.lat); cfg.route_lon.push_back(p.lon); }
        char buf[180];
        std::snprintf(buf, sizeof(buf), "Start platform: OSM platform %lld (%.0f m), route starts on its track at the platform rear end. ", best.id, best.plat_len);
        I.nwr_note += buf;
        if (std::getenv("OW_RUN_SIDE_DEBUG"))
            std::fprintf(stderr, "[runside] start platform chosen id=%lld d_station=%.1f len=%.0f on_running=%d side=%d start=%.6f,%.6f\n",
                         best.id, best.d_station, best.plat_len, best.on_running ? 1 : 0, I.run_side, best.pts.front().lat, best.pts.front().lon);
    } else if (std::getenv("OW_RUN_SIDE_DEBUG")) {
        std::fprintf(stderr, "[runside] no start platform chosen (side=%d)\n", I.run_side);
    }
}

// ---------------------------------------------------------------- speed limits and gradients

static bool parse_num_prefix(const std::string &raw, double &out) {
    std::string s = raw;
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    s = s.substr(a, b - a);
    if (s.empty()) return false;
    if (s.find('.') == std::string::npos) {
        size_t c = s.find(',');
        if (c != std::string::npos && c + 1 < s.size() && std::isdigit((unsigned char)s[c + 1])) s[c] = '.';
    }
    char *end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

// OSM maxspeed text in km/h. Explicit unit wins; a bare number uses mph in
// Great Britain (the country rule of OSM maxspeed) and km/h elsewhere.
static bool parse_speed_tag_kmh(const std::string &raw, bool default_mph, double &out_kmh) {
    std::string s = lower_str_ascii(raw);
    if (s.empty()) return false;
    if (s.find("none") != std::string::npos || s.find("unknown") != std::string::npos ||
        s.find("signals") != std::string::npos || s.find("variable") != std::string::npos)
        return false;
    double v = 0.0;
    if (!parse_num_prefix(s, v)) return false;
    bool mph = default_mph;
    if (s.find("mph") != std::string::npos) mph = true;
    else if (s.find("km/h") != std::string::npos || s.find("kmh") != std::string::npos ||
             s.find("kph") != std::string::npos) mph = false;
    else if (s.find("knot") != std::string::npos) v *= 1.852;
    if (mph) v *= 1.609344;
    if (!(v > 0.0) || v > 500.0) return false;
    out_kmh = v;
    return true;
}

// OSM incline/gradient text in percent: percent, per-mille, ratio (1 in N,
// 1:N, 1/N) or a bare reciprocal above 20. "up" and "down" without a number
// have no magnitude and are ignored.
static bool parse_grade_tag_pct(const std::string &raw, double &out_pct) {
    std::string s = lower_str_ascii(raw);
    if (s.empty()) return false;
    std::string c;
    for (char ch : s) if (ch != ' ' && ch != '\t') c += ch;
    if (c.empty()) return false;
    bool neg = c[0] == '-';
    bool percent = c.find('%') != std::string::npos;
    bool permille = c.find("\xE2\x80\xB0") != std::string::npos || c.find("permil") != std::string::npos ||
                    c.find("per1000") != std::string::npos || c.find("mm/m") != std::string::npos;
    double v = 0.0;
    if (!parse_num_prefix(c, v)) return false;
    double mag = std::fabs(v);
    size_t in_pos = c.find("in");
    size_t sep = c.find(':');
    if (sep == std::string::npos) sep = c.find('/');
    if (in_pos != std::string::npos && mag > 0.0 && mag <= 1.0) {
        double den = 0.0;
        if (parse_num_prefix(c.substr(in_pos + 2), den) && den > 0.0) mag = 100.0 / den;
    } else if (sep != std::string::npos && mag > 0.0 && mag <= 1.0) {
        double den = 0.0;
        if (parse_num_prefix(c.substr(sep + 1), den) && den > 0.0) mag = 100.0 / den;
    } else if (percent) {
        // already percent
    } else if (permille) {
        mag /= 10.0;
    } else if (mag > 20.0) {
        mag = 100.0 / mag;
    }
    if (!std::isfinite(mag) || mag > 25.0) return false;
    out_pct = neg ? -mag : mag;
    return true;
}

static bool osm_way_is_dead(const JValue &tags) {
    static const std::set<std::string> dead = {"abandoned", "disused", "dismantled", "razed", "removed", "lifted", "proposed", "construction"};
    for (const char *k : {"abandoned:railway", "disused:railway", "razed:railway", "construction:railway", "proposed:railway", "dismantled:railway", "removed:railway"})
        if (tags.has(k)) return true;
    for (const auto &d : dead) {
        std::string v = tags.s(d.c_str());
        if (v == "yes" || v == "railway") return true;
    }
    return false;
}

// Keep every live rail way that carries a speed or gradient tag, with its
// local polyline. This runs for every map source, including NWR only, so the
// driven route can use OSM speed tags even when NWR draws the rails.
static void collect_osm_tag_edges(World::Impl &I, const JValue &els) {
    I.osm_tags.clear();
    const bool default_mph = I.run_side < 0;
    for (const JValue &e : els.arr) {
        if (e.s("type") != "way") continue;
        const JValue *tags = e.get("tags");
        if (!tags) continue;
        std::string rw = tags->s("railway");
        if (rw != "rail" && rw != "light_rail") continue;
        std::string gauge = tags->s("gauge");
        if (!gauge.empty() && gauge != "1435") continue;
        std::string service = tags->s("service");
        if (service == "derail" || service == "runaway") continue;
        if (osm_way_is_dead(*tags)) continue;
        OsmTagEdge te;
        double v = 0.0;
        if (parse_speed_tag_kmh(tags->s("maxspeed"), default_mph, v)) { te.has_base = true; te.base_kmh = v; }
        if (parse_speed_tag_kmh(tags->s("maxspeed:forward"), default_mph, v)) { te.has_fwd = true; te.fwd_kmh = v; }
        if (parse_speed_tag_kmh(tags->s("maxspeed:backward"), default_mph, v)) { te.has_bwd = true; te.bwd_kmh = v; }
        for (const char *k : {"railway:gradient", "gradient", "railway:incline", "incline", "grade"}) {
            double g = 0.0;
            if (parse_grade_tag_pct(tags->s(k), g)) { te.has_grade = true; te.grade_pct = g; break; }
        }
        if (!te.has_base && !te.has_fwd && !te.has_bwd && !te.has_grade) continue;
        const JValue *nodes = e.get("nodes");
        const JValue *geom = e.get("geometry");
        if (!nodes || !geom || nodes->arr.size() != geom->arr.size() || nodes->arr.size() < 2) continue;
        for (size_t i = 0; i < geom->arr.size(); ++i) {
            const JValue &g = geom->arr[i];
            te.pts.push_back(I.to_local(g.n("lat"), g.n("lon")));
        }
        te.way_id = (long long)e.n("id");
        std::string usage = tags->s("usage");
        te.main_line = service.empty() && (usage == "main" || usage == "branch" || usage.empty());
        te.penalty_m = service.empty() ? 0 : (usage == "main" || usage == "branch" ? 10 : 25);
        I.osm_tags.push_back(std::move(te));
    }
}

// Build the per-sample speed and gradient profile of the route from OSM tags,
// Network Rail gradient/speed tables and, for the rest, the existing terrain
// fit. Also writes the two plain-words reports.
static void build_route_profile(World::Impl &I, const WorldConfig &cfg) {
    const int n = (int)I.route_pts.size();
    I.route_speed_kmh.assign((size_t)std::max(0, n), 0.0f);
    I.route_speed_src.assign((size_t)std::max(0, n), 0);
    I.route_speed_way.assign((size_t)std::max(0, n), 0);
    I.route_grade_pct.assign((size_t)std::max(0, n), -999.0f);
    I.route_grade_src.assign((size_t)std::max(0, n), 0);
    I.route_grade_way.assign((size_t)std::max(0, n), 0);
    I.speed_report.clear();
    I.gradient_report.clear();
    if (n < 2) return;
    const double step = I.r_step > 0.1 ? I.r_step : 1.0;
    const double s_first = I.route_s0;
    // Route unit tangent per sample (direction of increasing s).
    std::vector<V2> rtan((size_t)n, V2{1, 0});
    for (int i = 0; i < n; ++i) {
        V2 a = I.route_pts[(size_t)std::max(0, i - 1)], b = I.route_pts[(size_t)std::min(n - 1, i + 1)];
        V2 d = b - a;
        double l = len2(d);
        if (l > 1e-9) rtan[(size_t)i] = V2{d.x / l, d.z / l};
    }

    // ---- NWR link segment grid: map a route sample to its nearest NWR link
    // and chainage (start/end are in miles, the chainage unit of the tables).
    struct NwrSeg { int link; V2 a, b; double l2, l, arc0; };
    std::vector<NwrSeg> nseg;
    std::vector<double> link_len(I.nwr_links.size(), 0.0);
    const bool have_nwr_tables = !I.nwr_speeds.rows.empty() || !I.nwr_gradients.rows.empty();
    std::unordered_map<long long, std::vector<int>> ngrid;
    double ngx0 = 0, ngz0 = 0;
    const double ncell = 64.0;
    if (have_nwr_tables && !I.nwr_links.empty() && !I.route_pts.empty()) {
        double minx = I.route_pts[0].x, minz = I.route_pts[0].z;
        for (const V2 &p : I.route_pts) { minx = std::min(minx, p.x); minz = std::min(minz, p.z); }
        ngx0 = minx - ncell; ngz0 = minz - ncell;
        auto cell_of = [&](double x, double z) -> long long {
            long long ix = (long long)std::floor((x - ngx0) / ncell);
            long long iz = (long long)std::floor((z - ngz0) / ncell);
            return (ix << 32) ^ (iz & 0xffffffffLL);
        };
        for (size_t li = 0; li < I.nwr_links.size(); ++li) {
            const ownwr::Link &L = I.nwr_links[li];
            if (L.pts.size() < 2 || !L.has_ch) continue;
            std::vector<V2> lp;
            lp.reserve(L.pts.size());
            for (const ownwr::LatLon &p : L.pts) lp.push_back(I.to_local(p.lat, p.lon));
            double arc = 0.0;
            for (size_t k = 0; k + 1 < lp.size(); ++k) {
                V2 ab = lp[k + 1] - lp[k];
                double l = len2(ab);
                if (l < 1e-6) continue;
                NwrSeg sg;
                sg.link = (int)li; sg.a = lp[k]; sg.b = lp[k + 1]; sg.l = l; sg.l2 = l * l; sg.arc0 = arc;
                int si = (int)nseg.size();
                nseg.push_back(sg);
                arc += l;
                double x0 = std::min(sg.a.x, sg.b.x), x1 = std::max(sg.a.x, sg.b.x);
                double z0 = std::min(sg.a.z, sg.b.z), z1 = std::max(sg.a.z, sg.b.z);
                int ix0 = (int)std::floor((x0 - ngx0) / ncell), ix1 = (int)std::floor((x1 - ngx0) / ncell);
                int iz0 = (int)std::floor((z0 - ngz0) / ncell), iz1 = (int)std::floor((z1 - ngz0) / ncell);
                if (ix1 - ix0 > 400 || iz1 - iz0 > 400) continue;
                for (int ix = ix0; ix <= ix1; ++ix)
                    for (int iz = iz0; iz <= iz1; ++iz)
                        ngrid[(long long)(ix << 32) ^ (iz & 0xffffffffLL)].push_back(si);
            }
            link_len[li] = arc;
        }
    }
    auto nwr_hit = [&](int i, int &out_link, double &out_ch, bool &out_inc) -> bool {
        if (nseg.empty()) return false;
        const V2 p = I.route_pts[(size_t)i];
        long long cx = (long long)std::floor((p.x - ngx0) / ncell);
        long long cz = (long long)std::floor((p.z - ngz0) / ncell);
        double best = 1e30;
        int bi = -1;
        double bu = 0.0;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                auto it = ngrid.find((long long)((cx + dx) << 32) ^ ((cz + dz) & 0xffffffffLL));
                if (it == ngrid.end()) continue;
                for (int si : it->second) {
                    const NwrSeg &sg = nseg[(size_t)si];
                    V2 ab = sg.b - sg.a;
                    double u = clampd(dot2(V2{p.x - sg.a.x, p.z - sg.a.z}, ab) / sg.l2, 0.0, 1.0);
                    V2 q = sg.a + ab * u;
                    double d2 = (p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z);
                    if (d2 < best) { best = d2; bi = si; bu = u; }
                }
            }
        }
        if (bi < 0 || best > 35.0 * 35.0) return false;
        const NwrSeg &sg = nseg[(size_t)bi];
        const ownwr::Link &L = I.nwr_links[(size_t)sg.link];
        double tot = link_len[(size_t)sg.link];
        if (!(tot > 1e-6)) return false;
        double arc = sg.arc0 + sg.l * bu;
        out_link = sg.link;
        out_ch = L.start_ch + (arc / tot) * (L.end_ch - L.start_ch);
        V2 dir = (sg.b - sg.a);
        double dl = len2(dir);
        double along = dl > 1e-9 ? (rtan[(size_t)i].x * dir.x + rtan[(size_t)i].z * dir.z) / dl : 1.0;
        bool link_inc = L.end_ch >= L.start_ch;
        out_inc = link_inc ? (along >= 0.0) : (along < 0.0);
        return true;
    };

    // ---- OSM rail way matching for each sample.
    auto osm_match = [&](int i, bool for_speed, int &out_edge, bool &out_fwd) -> bool {
        if (I.osm_tags.empty()) return false;
        const V2 p = I.route_pts[(size_t)i];
        double best_score = 1e30, best_raw = 1e30;
        int bi = -1;
        bool bfwd = true;
        for (int ei = 0; ei < (int)I.osm_tags.size(); ++ei) {
            const OsmTagEdge &te = I.osm_tags[(size_t)ei];
            if (for_speed && !(te.has_base || te.has_fwd || te.has_bwd)) continue;
            if (!for_speed && !te.has_grade) continue;
            for (size_t k = 0; k + 1 < te.pts.size(); ++k) {
                V2 a = te.pts[k], b = te.pts[k + 1];
                V2 ab = b - a;
                double l2 = dot2(ab, ab);
                if (l2 < 1e-9) continue;
                double u = clampd(dot2(V2{p.x - a.x, p.z - a.z}, ab) / l2, 0.0, 1.0);
                V2 q = a + ab * u;
                double d2 = (p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z);
                double raw = std::sqrt(d2);
                double score = raw + (double)te.penalty_m;
                if (score < best_score) {
                    double l = std::sqrt(l2);
                    double align = (rtan[(size_t)i].x * ab.x + rtan[(size_t)i].z * ab.z) / l;
                    best_score = score;
                    best_raw = raw;
                    bi = ei;
                    bfwd = align >= 0.0;
                }
            }
        }
        if (bi < 0 || best_raw > 35.0) return false;
        out_edge = bi;
        out_fwd = bfwd;
        return true;
    };

    // ---- per-sample profile.
    for (int i = 0; i < n; ++i) {
        int nlink = -1;
        double nch = 0.0;
        bool ninc = true;
        bool nok = have_nwr_tables && nwr_hit(i, nlink, nch, ninc);
        if (nok && !I.nwr_speeds.rows.empty()) {
            const ownwr::Link &L = I.nwr_links[(size_t)nlink];
            double kmh = 0.0;
            if (ownwr::speed_at(I.nwr_speeds.rows, L.elr, L.track_id, nch, ninc, kmh)) {
                I.route_speed_kmh[(size_t)i] = (float)kmh;
                I.route_speed_src[(size_t)i] = 2;
            }
        }
        if (I.route_speed_src[(size_t)i] == 0) {
            int ei = -1;
            bool fwd = true;
            if (osm_match(i, true, ei, fwd)) {
                const OsmTagEdge &te = I.osm_tags[(size_t)ei];
                double kmh = 0.0;
                bool ok = false;
                if (fwd) {
                    if (te.has_fwd) { kmh = te.fwd_kmh; ok = true; }
                    else if (te.has_base) { kmh = te.base_kmh; ok = true; }
                } else {
                    if (te.has_bwd) { kmh = te.bwd_kmh; ok = true; }
                    else if (te.has_base) { kmh = te.base_kmh; ok = true; }
                }
                if (ok) {
                    I.route_speed_kmh[(size_t)i] = (float)kmh;
                    I.route_speed_src[(size_t)i] = 1;
                    I.route_speed_way[(size_t)i] = te.way_id;
                }
            }
        }
        if (nok && !I.nwr_gradients.rows.empty()) {
            const ownwr::Link &L = I.nwr_links[(size_t)nlink];
            double g = 0.0;
            if (ownwr::gradient_at(I.nwr_gradients.rows, L.elr, L.track_id, nch, g)) {
                I.route_grade_pct[(size_t)i] = (float)(ninc ? g : -g);
                I.route_grade_src[(size_t)i] = 2;
            }
        }
        if (I.route_grade_src[(size_t)i] == 0) {
            int ei = -1;
            bool fwd = true;
            if (osm_match(i, false, ei, fwd)) {
                const OsmTagEdge &te = I.osm_tags[(size_t)ei];
                I.route_grade_pct[(size_t)i] = (float)(fwd ? te.grade_pct : -te.grade_pct);
                I.route_grade_src[(size_t)i] = 1;
                I.route_grade_way[(size_t)i] = te.way_id;
            }
        }
    }

    // ---- reports: source per stretch and gaps.
    struct Stretch { int a, b; int src; double val; long long way; };
    auto runs = [&](bool speed) {
        std::vector<Stretch> out;
        for (int i = 0; i < n; ++i) {
            int src = speed ? (int)I.route_speed_src[(size_t)i] : (int)I.route_grade_src[(size_t)i];
            double val = speed ? (double)I.route_speed_kmh[(size_t)i] : (double)I.route_grade_pct[(size_t)i];
            long long way = speed ? I.route_speed_way[(size_t)i] : I.route_grade_way[(size_t)i];
            bool same = !out.empty() && out.back().src == src && out.back().way == way &&
                        std::fabs(out.back().val - val) < (speed ? 0.05 : 0.005);
            if (same) out.back().b = i;
            else out.push_back(Stretch{i, i, src, val, way});
        }
        return out;
    };
    auto dist_of = [&](int i0, int i1) -> std::pair<double, double> {
        return {s_first + i0 * step, s_first + (i1 + 1) * step};
    };
    auto geo_of = [&](int i, double &lat, double &lon) {
        I.to_geo(I.route_pts[(size_t)i].x, I.route_pts[(size_t)i].z, lat, lon);
    };
    auto osm_ways_with = [&](bool speed) {
        int c = 0;
        for (const OsmTagEdge &te : I.osm_tags) {
            if (speed && (te.has_base || te.has_fwd || te.has_bwd)) ++c;
            if (!speed && te.has_grade) ++c;
        }
        return c;
    };
    double route_end = s_first + (n - 1) * step;

    // Speed report.
    {
        std::vector<Stretch> rs = runs(true);
        double d_osm = 0, d_nwr = 0, d_gap = 0;
        for (const Stretch &r : rs) {
            auto dd = dist_of(r.a, r.b);
            double len = dd.second - dd.first;
            if (r.src == 1) d_osm += len;
            else if (r.src == 2) d_nwr += len;
            else d_gap += len;
        }
        std::ostringstream rep;
        rep << "Speed limits for the route (" << std::fixed << std::setprecision(1) << (route_end - s_first) << " m):\n";
        rep << "  Sources: OpenStreetMap maxspeed tags on " << osm_ways_with(true) << " railway ways; ";
        if (I.nwr_speeds.rows.empty()) rep << "Network Rail speed table: not found";
        else rep << "Network Rail speed table: " << I.nwr_speeds.source << " (" << I.nwr_speeds.rows.size() << " rows)";
        rep << "\n  Route use: OSM " << d_osm << " m, NWR table " << d_nwr << " m, no speed data (default "
            << std::setprecision(0) << cfg.default_limit_kmh << " km/h) " << std::setprecision(1) << d_gap << " m.\n";
        rep << "  Stretches with speed data:\n";
        bool any = false;
        for (const Stretch &r : rs) {
            if (r.src == 0) continue;
            auto dd = dist_of(r.a, r.b);
            any = true;
            char buf[300];
            std::snprintf(buf, sizeof(buf), "    %.1f-%.1f m (%.1f m): %.1f km/h (%.0f mph)  [%s]", dd.first, dd.second, dd.second - dd.first,
                          r.val, r.val / 1.609344, r.src == 2 ? ("NWR speed table " + I.nwr_speeds.source).c_str() : ("OSM maxspeed way " + std::to_string(r.way)).c_str());
            rep << buf << "\n";
        }
        if (!any) rep << "    (none)\n";
        rep << "  Gaps with no speed data (default " << std::setprecision(0) << cfg.default_limit_kmh << " km/h):\n";
        bool gap_any = false;
        for (const Stretch &r : rs) {
            if (r.src != 0) continue;
            auto dd = dist_of(r.a, r.b);
            double lat = 0, lon = 0;
            geo_of(r.a, lat, lon);
            gap_any = true;
            char buf[300];
            std::snprintf(buf, sizeof(buf), "    %.1f-%.1f m (%.1f m)  start %.5f,%.5f", dd.first, dd.second, dd.second - dd.first, lat, lon);
            rep << buf << "\n";
        }
        if (!gap_any) rep << "    (none)\n";
        I.speed_report = rep.str();
        std::ofstream f(cfg.cache_dir + "/speed_profile_report.txt", std::ios::binary);
        if (f) f << I.speed_report;
        if (std::getenv("OW_SPEED_REPORT_STDERR")) std::fprintf(stderr, "%s", I.speed_report.c_str());
    }

    // Gradient report.
    {
        std::vector<Stretch> rs = runs(false);
        double d_osm = 0, d_nwr = 0, d_terrain = 0;
        for (const Stretch &r : rs) {
            auto dd = dist_of(r.a, r.b);
            double len = dd.second - dd.first;
            if (r.src == 1) d_osm += len;
            else if (r.src == 2) d_nwr += len;
            else d_terrain += len;
        }
        std::ostringstream rep;
        rep << "Gradients for the route (" << std::fixed << std::setprecision(1) << (route_end - s_first) << " m):\n";
        rep << "  Sources: Network Rail gradient table: ";
        if (I.nwr_gradients.rows.empty()) rep << "not loaded (no gradient/grade file in localdata/nwr or inside the Track Model zip)";
        else rep << I.nwr_gradients.source << " (" << I.nwr_gradients.rows.size() << " rows)";
        rep << "; OpenStreetMap gradient/incline tags on " << osm_ways_with(false) << " railway ways; terrain fit = existing DEM/NWR-link profile.\n";
        rep << "  Route use: NWR gradient table " << d_nwr << " m, OSM gradient tags " << d_osm << " m, terrain fit " << d_terrain << " m.\n";
        rep << "  Stretches with real gradient data:\n";
        bool any = false;
        for (const Stretch &r : rs) {
            if (r.src == 0) continue;
            auto dd = dist_of(r.a, r.b);
            any = true;
            char buf[300];
            std::snprintf(buf, sizeof(buf), "    %.1f-%.1f m (%.1f m): %+.2f%%  [%s]", dd.first, dd.second, dd.second - dd.first, r.val,
                          r.src == 2 ? ("NWR gradient table " + I.nwr_gradients.source).c_str() : ("OSM gradient way " + std::to_string(r.way)).c_str());
            rep << buf << "\n";
        }
        if (!any) rep << "    (none)\n";
        rep << "  Gaps with no real gradient data (terrain fit used):\n";
        bool gap_any = false;
        for (const Stretch &r : rs) {
            if (r.src != 0) continue;
            auto dd = dist_of(r.a, r.b);
            double lat = 0, lon = 0;
            geo_of(r.a, lat, lon);
            gap_any = true;
            char buf[300];
            std::snprintf(buf, sizeof(buf), "    %.1f-%.1f m (%.1f m)  start %.5f,%.5f", dd.first, dd.second, dd.second - dd.first, lat, lon);
            rep << buf << "\n";
        }
        if (!gap_any) rep << "    (none)\n";
        I.gradient_report = rep.str();
        std::ofstream f(cfg.cache_dir + "/gradient_profile_report.txt", std::ios::binary);
        if (f) f << I.gradient_report;
        if (std::getenv("OW_GRADIENT_REPORT_STDERR")) std::fprintf(stderr, "%s", I.gradient_report.c_str());
    }
}

bool World::load_data() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    if (!safe_area_name(cfg.area)) {
        error = "bad area name for cache files: " + cfg.area;
        std::fprintf(stderr, "[ow] cannot build world: bad area name '%s' (it must not be a path)\n", cfg.area.c_str());
        return false;
    }
    // metres per degree (WGS84 series at the start latitude)
    double phi = rad(cfg.start_lat);
    I.mlat = 111132.92 - 559.82 * std::cos(2 * phi) + 1.175 * std::cos(4 * phi);
    I.mlon = 111412.84 * std::cos(phi) - 93.5 * std::cos(3 * phi) + 0.118 * std::cos(5 * phi);

    if (!load_dems(I, cfg)) { error = "no .owdem tile in cache folder covers the start point"; return false; }
    build_ground_raster(I, cfg);
    const bool map_nwr_only = (cfg.map_source == "nwr");
    const bool want_nwr = !cfg.nwr_zip.empty() && cfg.map_source != "osm";
    bool nwr_ok = false;
    if (want_nwr) {
        I.nwr = std::make_shared<ownwr::Store>();
        if (!I.nwr->open(cfg.nwr_zip, cfg.cache_dir)) {
            std::string ne = I.nwr->error();
            I.nwr.reset();
            if (map_nwr_only) { error = "Map source NWR only: " + ne; return false; }
            I.nwr_note = "NWR not used: " + ne + ". ";
        } else {
            nwr_ok = true;
        }
    }
    JValue root;
    const JValue *els = nullptr;
    // Map source NWR only: OpenStreetMap still supplies stations, platforms,
    // signals, bridges, tunnels and other lineside, but not rail, land cover or water.
    std::string osm_path = cfg.cache_dir + "/osm_" + cfg.area + ".json";
    JValue lazy_root, rail_root;
    const JValue *rail_els = nullptr;
    std::string text;
    if (cfg.lazy_data) {
        // Route data tiles: only the start-area tiles are ready at START.
        bool ok = true;
        std::string bad_path, bad_why;
        for (size_t fi = 0; fi < cfg.start_osm_files.size(); ++fi) {
            const std::string &path = cfg.start_osm_files[fi];
            std::string text;
            if (!read_text_file(path, text)) {
                ok = false;
                bad_path = path;
                bad_why = file_exists(path) ? "cannot be read" : "is missing";
                break;
            }
            if (text.empty()) {
                ok = false;
                bad_path = path;
                bad_why = "is empty";
                break;
            }
            JValue one;
            JParser parser(text);
            if (!parser.parse(one)) {
                ok = false;
                bad_path = path;
                bad_why = "is cut short or not valid JSON";
                break;
            }
            const JValue *oe = one.get("elements");
            if (!oe || oe->type != JValue::Arr) {
                ok = false;
                bad_path = path;
                bad_why = "has no elements array";
                break;
            }
            if (fi == 0) lazy_root = std::move(one);
            else {
                for (auto &kv : lazy_root.obj) {
                    if (kv.first == "elements" && kv.second.type == JValue::Arr) {
                        for (const JValue &e : oe->arr) kv.second.arr.push_back(e);
                        break;
                    }
                }
            }
        }
        if (ok) {
            els = lazy_root.get("elements");
            if (!els || els->type != JValue::Arr) { els = nullptr; ok = false; bad_why = "has no elements array"; }
        }
        if (!ok) {
            if (bad_path.empty()) bad_path = "start-area tile for " + cfg.area;
            std::fprintf(stderr, "[ow] start-area OSM tile %s %s; %s\n", bad_path.c_str(), bad_why.c_str(),
                         map_nwr_only ? "lineside data skipped, route continues" : "cannot build the route");
            if (map_nwr_only) I.nwr_note += "Start-area OpenStreetMap tiles missing or bad for lineside. ";
            else { error = "start-area OSM tile missing or bad for " + cfg.area; return false; }
        }
        if (!cfg.rail_osm_file.empty()) {
            std::string text;
            const bool exists = file_exists(cfg.rail_osm_file);
            if (!read_text_file(cfg.rail_osm_file, text)) {
                std::fprintf(stderr, "[ow] route rail file %s %s; using start-area rail data only\n",
                             cfg.rail_osm_file.c_str(), exists ? "cannot be read" : "is missing");
            } else if (text.empty()) {
                std::fprintf(stderr, "[ow] route rail file %s is empty; using start-area rail data only\n",
                             cfg.rail_osm_file.c_str());
            } else {
                JParser parser(text);
                if (!parser.parse(rail_root)) {
                    std::fprintf(stderr, "[ow] route rail file %s is cut short or not valid JSON; using start-area rail data only\n",
                                 cfg.rail_osm_file.c_str());
                } else {
                    const JValue *re = rail_root.get("elements");
                    if (re && re->type == JValue::Arr) rail_els = re;
                    else std::fprintf(stderr, "[ow] route rail file %s has no elements array; using start-area rail data only\n",
                                      cfg.rail_osm_file.c_str());
                }
            }
        }
        if (!rail_els) rail_els = els;
        if (!rail_els && !map_nwr_only) { error = "missing rail OSM data for " + cfg.area; return false; }
    } else {
        std::string why;
        const bool exists = file_exists(osm_path);
        bool osm_ok = read_text_file(osm_path, text);
        if (!osm_ok) {
            why = exists ? "cannot be read" : "is missing";
        } else if (text.empty()) {
            osm_ok = false;
            why = "is empty";
        } else {
            JParser parser(text);
            if (!parser.parse(root)) {
                osm_ok = false;
                why = "is cut short or not valid JSON";
            } else {
                els = root.get("elements");
                if (!els || els->type != JValue::Arr) { els = nullptr; osm_ok = false; why = "has no elements array"; }
            }
        }
        if (!osm_ok) {
            els = nullptr;
            std::fprintf(stderr, "[ow] OSM cache file %s %s; %s\n", osm_path.c_str(), why.c_str(),
                         map_nwr_only ? "lineside data skipped, route continues" : "cannot build the route");
            if (map_nwr_only) {
                I.nwr_note += "OpenStreetMap file missing or bad for lineside: " + osm_path + ". ";
            } else {
                error = why == "is missing" ? ("missing OSM cache file " + osm_path)
                                             : ("bad OSM JSON in " + osm_path);
                return false;
            }
        }
        rail_els = els;
    }
    if (rail_els) {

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

    for (const JValue &e : rail_els->arr) {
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
        if (map_nwr_only) continue; // Map source NWR only: OpenStreetMap rail is off
        std::string rw = tags->s("railway");
        if (rw != "rail" && rw != "light_rail") continue; // live standard-gauge rail only
        std::string gauge = tags->s("gauge");
        if (!gauge.empty() && gauge != "1435") continue;
        std::string service = tags->s("service");
        if (service == "derail" || service == "runaway") continue;
        std::string tunnel = lower_str_ascii(tags->s("tunnel"));
        std::string covered = lower_str_ascii(tags->s("covered"));
        // Tunnel ways stay in the route graph: the route drives into the bore, the ground
        // is raised over it and the scenery builder draws the bore rails and the portals.
        // They are not drawn as open-air tracks (see prepare_tracks). Only an explicit
        // tunnel or covered tag marks a tunnel; a lower layer alone does not.
        bool is_tunnel = (!tunnel.empty() && tunnel != "no" && tunnel != "false" && tunnel != "0") ||
                         covered == "yes" || covered == "true" || covered == "1";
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
    }
    // Running side from the route data: explicit country first, then the NWR
    // Track Model (Great Britain), then OpenStreetMap country / network /
    // operator tags. An unknown country runs on the right.
    {
        const bool nwr_route = nwr_ok && cfg.map_source != "osm";
        I.run_country = detect_running_country(cfg, nwr_route, els);
        I.run_side = country_is_left_hand(I.run_country) ? -1 : 1;
    }
    // Free speed and gradient data from the OSM rail ways: read for every map
    // source (also NWR only) so the line limit still comes from OSM tags.
    if (rail_els) collect_osm_tag_edges(I, *rail_els);
    // Planned NWR route from a station: start at a platform of that station on
    // the track that serves the platform (OSM platform way, not the station point).
    if (nwr_ok && els && cfg.map_source != "osm" && cfg.route_lat.size() >= 2)
        adjust_route_start_to_platform(I, *els, this->cfg);
    // Network Rail Track Model first: read only the links and nodes in the
    // corridor window from the on-disk index, add them as rail edges and drop
    // OSM rail edges that duplicate a NWR line (within 30 m).
    if (nwr_ok) {
        I.nwr_speeds = ownwr::load_nwr_speeds(cfg.nwr_zip);
        I.nwr_gradients = ownwr::load_gradients(cfg.nwr_zip);
        if (I.nwr_speeds.rows.empty())
            std::fprintf(stderr, "[ow] NWR speed table not found in %s; speed limits fall back to OSM maxspeed tags or the default limit\n", cfg.nwr_zip.c_str());
        if (I.nwr_gradients.rows.empty())
            std::fprintf(stderr, "[ow] NWR gradient table not found in %s; gradients fall back to OSM tags or the terrain fit\n", cfg.nwr_zip.c_str());
        load_nwr_window(I, cfg, stats);
    }
    if (!I.raw.empty() && els && !cfg.lazy_data) load_ground_features(I, cfg, *els, stats);
    if (I.raw.empty()) {
        if (cfg.map_source == "nwr") error = "map source NWR only: no NWR links near this route";
    }
    return !I.raw.empty();
}

// Read the NWR window around the route into I.raw (negative way ids, negative
// node keys), drop OSM rail edges that lie within 30 m of a NWR link, and
// rebuild node_adj. Called from load_data().
static void load_nwr_window(World::Impl &I, const WorldConfig &cfg, WorldStats &stats) {
    if (!I.nwr || !I.nwr->ready()) return;
    double minlat = 90, maxlat = -90, minlon = 180, maxlon = -180;
    if (cfg.route_lat.size() >= 2) {
        for (size_t i = 0; i < cfg.route_lat.size() && i < cfg.route_lon.size(); ++i) {
            minlat = std::min(minlat, cfg.route_lat[i]); maxlat = std::max(maxlat, cfg.route_lat[i]);
            minlon = std::min(minlon, cfg.route_lon[i]); maxlon = std::max(maxlon, cfg.route_lon[i]);
        }
    } else {
        double reach = std::max(cfg.back, cfg.ahead) + cfg.track_half + 200.0;
        minlat = cfg.start_lat - reach / I.mlat; maxlat = cfg.start_lat + reach / I.mlat;
        minlon = cfg.start_lon - reach / I.mlon; maxlon = cfg.start_lon + reach / I.mlon;
    }
    double padm = cfg.track_half + 120.0;
    minlat -= padm / I.mlat; maxlat += padm / I.mlat;
    minlon -= padm / I.mlon; maxlon += padm / I.mlon;
    ownwr::Bbox wb{minlat, minlon, maxlat, maxlon};
    I.nwr_links = I.nwr->links_in(wb);
    std::vector<ownwr::Node> nodes = I.nwr->nodes_in(wb);
    if (I.nwr_links.empty()) {
        I.nwr_note += "NWR index has no links in the corridor window. ";
        return;
    }
    const size_t os_raw = I.raw.size();
    // Node keys: existing NWR nodes first (negative), then endpoint clusters.
    const double ncell = 0.0002;
    auto cell_key = [](double lat, double lon, double c) -> long long {
        long long cy = (long long)std::floor(lat / c), cx = (long long)std::floor(lon / c);
        return (cy << 32) ^ (cx & 0xffffffffLL);
    };
    std::unordered_map<long long, std::vector<int>> nhash;
    for (size_t i = 0; i < nodes.size(); ++i) nhash[cell_key(nodes[i].pos.lat, nodes[i].pos.lon, ncell)].push_back((int)i);
    auto find_node = [&](ownwr::LatLon p) -> int {
        long long cy = (long long)std::floor(p.lat / ncell), cx = (long long)std::floor(p.lon / ncell);
        int best = -1; double bd = 5.0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto it = nhash.find(cell_key((double)(cy + dy) * ncell + ncell * 0.5, (double)(cx + dx) * ncell + ncell * 0.5, ncell));
                if (it == nhash.end()) continue;
                for (int ni : it->second) {
                    double d = ownwr::Store::haversine_m(p, nodes[(size_t)ni].pos);
                    if (d <= bd) { bd = d; best = ni; }
                }
            }
        return best;
    };
    std::unordered_map<long long, std::vector<int>> chash;
    std::vector<ownwr::LatLon> clusters;
    auto cluster_v = [&](ownwr::LatLon p) -> int {
        long long cy = (long long)std::floor(p.lat / ncell), cx = (long long)std::floor(p.lon / ncell);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                auto it = chash.find(cell_key((double)(cy + dy) * ncell + ncell * 0.5, (double)(cx + dx) * ncell + ncell * 0.5, ncell));
                if (it == chash.end()) continue;
                for (int ci : it->second)
                    if (ownwr::Store::haversine_m(p, clusters[(size_t)ci]) <= 6.0) return ci;
            }
        int ci = (int)clusters.size();
        clusters.push_back(p);
        chash[cell_key(p.lat, p.lon, ncell)].push_back(ci);
        return ci;
    };
    auto node_key = [&](ownwr::LatLon p) -> long long {
        int ni = find_node(p);
        if (ni >= 0) {
            long long key = -(long long)(ni + 1);
            I.nwr_node_pos[key] = {nodes[(size_t)ni].pos.lat, nodes[(size_t)ni].pos.lon};
            if (nodes[(size_t)ni].valency > 0) I.nwr_node_valency[key] = nodes[(size_t)ni].valency;
            return key;
        }
        int ci = cluster_v(p);
        long long key = -(long long)(nodes.size() + ci + 1);
        I.nwr_node_pos[key] = {clusters[(size_t)ci].lat, clusters[(size_t)ci].lon};
        return key;
    };
    int added = 0;
    for (size_t k = 0; k < I.nwr_links.size(); ++k) {
        const ownwr::Link &L = I.nwr_links[k];
        if (L.pts.size() < 2) continue;
        RawEdge re;
        re.way_id = -(2000000LL + (long long)k);
        re.usage = "main";
        re.service = "";
        re.main_line = true;
        re.tunnel = false;
        re.start_node = node_key(L.pts.front());
        re.end_node = node_key(L.pts.back());
        for (const ownwr::LatLon &p : L.pts) re.pts.push_back(I.to_local(p.lat, p.lon));
        if (re.pts.size() < 2) continue;
        I.raw.push_back(std::move(re));
        ++added;
    }
    stats.nwr_links_loaded = (int)I.nwr_links.size();
    stats.nwr_active = 1;
    I.nwr_used = true;
    // Drop OSM rail edges that lie within 30 m of a NWR link (one line drawn once).
    std::unordered_map<long long, std::vector<int>> sgrid;
    const double scell = 0.0004; // ~44 m
    auto add_seg = [&](int li, V2 a, V2 b) {
        double len = dist2(a, b);
        if (len < 1e-6) return;
        int n = std::max(1, (int)std::ceil(len / 15.0));
        for (int i = 0; i <= n; ++i) {
            V2 p = a + (b - a) * ((double)i / (double)n);
            double lat = 0, lon = 0;
            I.to_geo(p.x, p.z, lat, lon);
            sgrid[cell_key(lat, lon, scell)].push_back(li);
        }
    };
    std::vector<std::vector<V2>> npts(I.nwr_links.size());
    for (size_t k = 0; k < I.nwr_links.size(); ++k) {
        for (const ownwr::LatLon &p : I.nwr_links[k].pts) npts[k].push_back(I.to_local(p.lat, p.lon));
        for (size_t i = 0; i + 1 < npts[k].size(); ++i) add_seg((int)k, npts[k][i], npts[k][i + 1]);
    }
    std::vector<char> drop(os_raw, 0);
    if (!sgrid.empty() && os_raw > 0) {
        for (size_t ei = 0; ei < os_raw; ++ei) {
            const RawEdge &re = I.raw[ei];
            bool near = false;
            for (size_t i = 0; i + 1 < re.pts.size() && !near; ++i) {
                V2 a = re.pts[i], b = re.pts[i + 1];
                double len = dist2(a, b);
                int n = std::max(1, (int)std::ceil(len / 6.0));
                for (int j = 0; j <= n && !near; ++j) {
                    V2 p = a + (b - a) * ((double)j / (double)n);
                    double lat = 0, lon = 0;
                    I.to_geo(p.x, p.z, lat, lon);
                    long long cy = (long long)std::floor(lat / scell), cx = (long long)std::floor(lon / scell);
                    for (int dy = -1; dy <= 1 && !near; ++dy)
                        for (int dx = -1; dx <= 1 && !near; ++dx) {
                            auto it = sgrid.find(cell_key((double)(cy + dy) * scell + scell * 0.5, (double)(cx + dx) * scell + scell * 0.5, scell));
                            if (it == sgrid.end()) continue;
                            for (int li : it->second) {
                                const auto &lp = npts[(size_t)li];
                                for (size_t s = 0; s + 1 < lp.size(); ++s) {
                                    V2 ab = lp[s + 1] - lp[s];
                                    double L2 = dot2(ab, ab);
                                    double u = L2 > 1e-12 ? clampd(dot2(p - lp[s], ab) / L2, 0.0, 1.0) : 0.0;
                                    if (dist2(p, lp[s] + ab * u) <= 30.0) { near = true; break; }
                                }
                                if (near) break;
                            }
                        }
                }
            }
            if (near) { drop[ei] = 1; stats.nwr_links_dropped_osm++; }
        }
    }
    if (stats.nwr_links_dropped_osm > 0) {
        std::vector<RawEdge> kept;
        kept.reserve(I.raw.size() - (size_t)stats.nwr_links_dropped_osm);
        for (size_t i = 0; i < I.raw.size(); ++i)
            if (i >= os_raw || !drop[i]) kept.push_back(std::move(I.raw[i]));
        I.raw = std::move(kept);
    }
    // Rebuild node adjacency so it always includes the NWR links just added.
    // OSM-only mode rebuilds it in load_data(); NWR-only mode has no OSM rail
    // edges, and without this the link joints and switch nodes had no shared
    // tangents (each link was smoothed on its own, giving a corner per joint).
    I.node_adj.clear();
    for (int i = 0; i < (int)I.raw.size(); ++i) {
        I.node_adj[I.raw[i].start_node].emplace_back(i, true);
        I.node_adj[I.raw[i].end_node].emplace_back(i, false);
    }
    // Compute node degree (links ending at each node) for switch detection.
    I.nwr_note = "NWR corridor window: " + std::to_string(added) + " links read (index table " +
                 std::to_string(I.nwr->info().links) + " links; index " + (I.nwr->info().index_hit ? "reused" : "built") +
                 ", " + std::to_string(I.nwr->info().window_reads) + " window read(s), " +
                 std::to_string(I.nwr->info().window_links) + " links decoded). ";
}


// ---------------------------------------------------------------- smoothing
// Fit a C1 cubic Hermite curve through a sparse polyline and resample it at a
// fixed short spacing. Hermite slopes follow arc length; at an edge end the
// tangent continues into the straightest neighbouring edge at the same OSM
// node, so joins stay smooth. The curve passes through every original point.
static const double kSmoothStep = 1.0;
// Corner-cut tolerance of the smooth fit: the fitted centreline stays within
// this distance of the measured link geometry (target 0.15 m; 0.07 m leaves
// margin for the 1 m resampling at a sharp measured corner).
static const double kSmoothTol = 0.07;

static std::vector<V2> hermite_sample(const std::vector<V2> &pts, const std::vector<V2> &der,
                                      double step, bool round_corners = true) {
    std::vector<V2> dense;
    const size_t n = pts.size();
    if (n < 2) return pts;
    for (size_t i = 0; i + 1 < n; ++i) {
        V2 p0 = pts[i], p1 = pts[i + 1];
        double L = dist2(p0, p1);
        if (L < 1e-6) continue;
        V2 m0 = der[i] * L, m1 = der[i + 1] * L;
        if (len2(m0) > 1.6 * L) m0 = norm2(m0) * (1.6 * L);
        if (len2(m1) > 1.6 * L) m1 = norm2(m1) * (1.6 * L);
        if (i == 0) dense.push_back(p0);
        int k = std::max(6, (int)std::ceil(L / 0.5));
        for (int q = 1; q <= k; ++q) {
            double t = (double)q / (double)k, t2 = t * t, t3 = t2 * t;
            double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t;
            double h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
            dense.push_back(p0 * h00 + m0 * h10 + p1 * h01 + m1 * h11);
        }
    }
    if (dense.size() < 2) return pts;
    std::vector<V2> out;
    out.push_back(dense.front());
    double next = step, acc = 0.0;
    for (size_t i = 0; i + 1 < dense.size(); ++i) {
        V2 a = dense[i], b = dense[i + 1];
        double L = dist2(a, b);
        if (L < 1e-9) continue;
        while (next <= acc + L) {
            V2 q = a + (b - a) * ((next - acc) / L);
            if (dist2(out.back(), q) > 1e-4) out.push_back(q);
            next += step;
        }
        acc += L;
    }
    if (dist2(out.back(), dense.back()) > 0.05) out.push_back(dense.back());
    else out.back() = dense.back();
    // Round any remaining local corner within a tolerance: tight bends keep
    // their radius (the points may move at most kSmoothTol), while a small
    // node kink is spread over a few metres. Endpoints stay fixed.
    if (round_corners && out.size() >= 5) {
        std::vector<V2> orig = out;
        const double tol = kSmoothTol;
        for (int pass = 0; pass < 6; ++pass) {
            for (size_t i = 1; i + 1 < out.size(); ++i) {
                V2 avg = (out[i - 1] + out[i + 1]) * 0.5;
                V2 q = out[i] + (avg - out[i]) * 0.5;
                V2 dv = q - orig[i];
                double dl = len2(dv);
                if (dl > tol) q = orig[i] + dv * (tol / dl);
                out[i] = q;
            }
        }
    }
    return out;
}

static std::vector<V2> free_derivatives(const std::vector<V2> &p) {
    std::vector<V2> d(p.size(), V2{1, 0});
    for (size_t i = 0; i < p.size(); ++i) {
        if (i == 0) d[i] = p.size() > 1 ? norm2(p[1] - p[0]) : V2{1, 0};
        else if (i + 1 == p.size()) d[i] = norm2(p[i] - p[i - 1]);
        else {
            double dl = dist2(p[i - 1], p[i]), dr = dist2(p[i], p[i + 1]);
            d[i] = dl + dr > 1e-9 ? (p[i + 1] - p[i - 1]) * (1.0 / (dl + dr)) : norm2(p[i + 1] - p[i - 1]);
            if (len2(d[i]) > 1.5) d[i] = norm2(d[i]) * 1.5;
        }
    }
    return d;
}

static std::vector<V2> smooth_free_polyline(const std::vector<V2> &p) {
    if (p.size() < 3) return p;
    return hermite_sample(p, free_derivatives(p), kSmoothStep);
}

// Resample a polyline at a fixed step, keeping its first and last points exact.
static std::vector<V2> linear_resample(const std::vector<V2> &pts, double step) {
    std::vector<V2> out;
    if (pts.size() < 2) return pts;
    out.push_back(pts.front());
    double next = step, acc = 0.0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        V2 a = pts[i], b = pts[i + 1];
        double L = dist2(a, b);
        if (L < 1e-9) continue;
        while (next <= acc + L) {
            V2 q = a + (b - a) * ((next - acc) / L);
            if (dist2(out.back(), q) > 1e-4) out.push_back(q);
            next += step;
        }
        acc += L;
    }
    if (dist2(out.back(), pts.back()) > 0.05) out.push_back(pts.back());
    else out.back() = pts.back();
    return out;
}

// Nearest point on a polyline.
static V2 nearest_on_poly(const std::vector<V2> &poly, const V2 &q) {
    V2 best = poly[0];
    double bd = 1e30;
    for (size_t i = 0; i + 1 < poly.size(); ++i) {
        V2 a = poly[i], b = poly[i + 1], ab = b - a;
        double L2 = dot2(ab, ab);
        double u = L2 > 1e-12 ? clampd(dot2(q - a, ab) / L2, 0.0, 1.0) : 0.0;
        V2 c = a + ab * u;
        double d = dist2(q, c);
        if (d < bd) { bd = d; best = c; }
    }
    return best;
}

// Fit a smooth centreline to a measured polyline. The measured points are
// resampled at 1 m, then a clamped Laplacian smooths the corners: every point
// may move at most `tol` from the measured polyline, so the fit stays within
// tol of the measured geometry (not only of the vertices) and a corner becomes
// a fillet of at most `tol` depth. Pins (a measured point and its target, for
// shared link joints) stay fixed.
static std::vector<V2> fit_clamped(const std::vector<V2> &meas, double tol, int passes,
                                   const std::vector<std::pair<V2, V2>> &pins,
                                   const std::vector<V2> *ref2 = nullptr) {
    std::vector<V2> p = linear_resample(meas, kSmoothStep);
    if (p.size() < 3) return p;
    std::vector<char> pinned(p.size(), 0);
    for (const auto &pn : pins) {
        size_t bi = 0;
        double bd = 1e30;
        for (size_t i = 0; i < p.size(); ++i) {
            double d = dist2(p[i], pn.first);
            if (d < bd) { bd = d; bi = i; }
        }
        if (bd < 0.75 * 0.75) { p[bi] = pn.second; pinned[bi] = 1; }
    }
    for (int pass = 0; pass < passes; ++pass) {
        std::vector<V2> old = p;
        for (size_t i = 1; i + 1 < p.size(); ++i) {
            if (pinned[i]) continue;
            V2 avg = (old[i - 1] + old[i + 1]) * 0.5;
            V2 q = old[i] + (avg - old[i]) * 0.5;
            V2 r = nearest_on_poly(meas, q);
            if (ref2) {
                V2 r2 = nearest_on_poly(*ref2, q);
                if (dist2(q, r2) < dist2(q, r)) r = r2;
            }
            double dl = dist2(q, r);
            if (dl > tol) q = r + (q - r) * (tol / dl);
            p[i] = q;
        }
    }
    return p;
}

// NWR link geometry: fit every chain of links with the shared joint treatment.
// Links are paired at each node by the straightest continuation (a through
// pair at a switch node) and joined into chains; a chain is fitted as one
// continuous measured polyline with the joint nodes pinned to one shared
// position (moved at most kSmoothTol toward the corner bisector). The fit
// passes through the measured points and stays within kSmoothTol of the
// measured link polylines, and the curve is C1 across every link joint and
// switch through-pair. Switch branches leave the through curve at the node.
static void fit_nwr_edges(World::Impl &I, std::vector<std::vector<V2>> &done) {
    std::vector<int> nwr;
    for (size_t ei = 0; ei < I.raw.size(); ++ei)
        if (I.raw[ei].way_id <= -2000000LL && I.raw[ei].pts.size() >= 2) nwr.push_back((int)ei);
    if (nwr.empty()) return;
    auto end_pt = [&](int ei, bool at_start, double dist) -> V2 {
        const std::vector<V2> &p = I.raw[(size_t)ei].pts;
        V2 acc = at_start ? p.front() : p.back();
        double rem = dist;
        if (at_start) {
            for (size_t k = 1; k < p.size(); ++k) {
                double L = dist2(acc, p[k]);
                if (L >= rem) return acc + (p[k] - acc) * (rem / L);
                rem -= L; acc = p[k];
            }
            return p.back();
        }
        for (size_t k = p.size() - 1; k-- > 0;) {
            double L = dist2(p[k], acc);
            if (L >= rem) return acc + (p[k] - acc) * (rem / L);
            rem -= L; acc = p[k];
        }
        return p.front();
    };
    struct End { int ei; bool at_start; };
    std::unordered_map<long long, std::vector<End>> ends;
    for (int ei : nwr) {
        ends[I.raw[(size_t)ei].start_node].push_back({ei, true});
        ends[I.raw[(size_t)ei].end_node].push_back({ei, false});
    }
    auto ekey = [](int ei, bool s) { return ((long long)ei << 1) | (s ? 0 : 1); };
    std::unordered_map<long long, V2> node_pos, node_orig;
    std::unordered_map<long long, std::pair<int, bool>> pair_of;
    for (auto &kv : ends) {
        long long node = kv.first;
        auto &v = kv.second;
        const RawEdge &e0 = I.raw[(size_t)v[0].ei];
        V2 np = v[0].at_start ? e0.pts.front() : e0.pts.back();
        node_pos[node] = np;
        node_orig[node] = np;
        if (v.size() == 1) continue;
        std::vector<V2> q(v.size());
        for (size_t i = 0; i < v.size(); ++i) q[i] = end_pt(v[i].ei, v[i].at_start, 1.5);
        int bi = -1, bj = -1;
        double best = 0.5; // straightest pair: turn under 60 degrees
        for (size_t i = 0; i < v.size(); ++i)
            for (size_t j = i + 1; j < v.size(); ++j) {
                double score = -dot2(norm2(q[i] - np), norm2(q[j] - np));
                if (score > best) { best = score; bi = (int)i; bj = (int)j; }
            }
        if (bi < 0) continue;
        V2 tgt = (q[(size_t)bi] + q[(size_t)bj]) * 0.5;
        V2 dv = tgt - np;
        double dl = len2(dv);
        if (dl > 1e-9) node_pos[node] = np + dv * (std::min(kSmoothTol, dl) / dl);
        pair_of[ekey(v[(size_t)bi].ei, v[(size_t)bi].at_start)] = {v[(size_t)bj].ei, v[(size_t)bj].at_start};
        pair_of[ekey(v[(size_t)bj].ei, v[(size_t)bj].at_start)] = {v[(size_t)bi].ei, v[(size_t)bi].at_start};
    }
    I.nwr_node_orig = node_orig;
    I.nwr_node_local = node_pos;
    auto node_at = [&](int ei, bool at_start) -> long long {
        return at_start ? I.raw[(size_t)ei].start_node : I.raw[(size_t)ei].end_node;
    };
    std::vector<char> visited(I.raw.size(), 0);
    for (int ei0 : nwr) {
        if (visited[(size_t)ei0]) continue;
        // Walk back to a chain end (an end with no continuation pair).
        int first = ei0;
        bool first_start = true;
        {
            int cur = ei0;
            bool at_start = true;
            int guard = 0;
            while (guard++ < 100000) {
                auto it = pair_of.find(ekey(cur, at_start));
                if (it == pair_of.end()) break;
                int pe = it->second.first;
                bool p_start = it->second.second;
                auto it2 = pair_of.find(ekey(pe, p_start));
                if (it2 == pair_of.end() || it2->second.first == cur) break;
                cur = pe; at_start = p_start;
                if (cur == ei0) break;
            }
            first = cur;
            first_start = at_start;
        }
        // Walk the chain from (first, first_start) away from that end.
        std::vector<std::pair<int, bool>> chain; // (edge, forward in raw order)
        int cur = first;
        bool conn_at_start = first_start;
        int guard = 0;
        while (guard++ < 100000) {
            if (visited[(size_t)cur]) break;
            visited[(size_t)cur] = 1;
            bool dir = conn_at_start; // entering at start -> forward
            chain.push_back({cur, dir});
            bool out_at_start = !dir;
            auto it = pair_of.find(ekey(cur, out_at_start));
            if (it == pair_of.end()) break;
            int ne = it->second.first;
            bool n_start = it->second.second;
            if (visited[(size_t)ne]) break;
            cur = ne;
            conn_at_start = n_start;
        }
        if (chain.empty()) continue;
        // Concatenate the measured points and collect pins at the joints.
        std::vector<V2> meas;
        std::vector<long long> chain_nodes; // node at the start of each link + chain end node
        for (size_t k = 0; k < chain.size(); ++k) {
            int ei = chain[k].first;
            bool fwd = chain[k].second;
            const std::vector<V2> &rp = I.raw[(size_t)ei].pts;
            chain_nodes.push_back(fwd ? I.raw[(size_t)ei].start_node : I.raw[(size_t)ei].end_node);
            if (fwd) {
                for (size_t i = (k == 0 ? 0 : 1); i < rp.size(); ++i) meas.push_back(rp[i]);
            } else {
                for (size_t i = rp.size(); i-- > (k == 0 ? 0 : 1);) meas.push_back(rp[i]);
            }
        }
        {
            int ele = chain.back().first;
            bool fwd = chain.back().second;
            chain_nodes.push_back(fwd ? I.raw[(size_t)ele].end_node : I.raw[(size_t)ele].start_node);
        }
        std::vector<std::pair<V2, V2>> pins;
        for (long long nd : chain_nodes) {
            auto io = node_orig.find(nd), ip = node_pos.find(nd);
            if (io == node_orig.end() || ip == node_pos.end()) continue;
            if (dist2(io->second, ip->second) > 1e-8) pins.push_back({io->second, ip->second});
        }
        std::vector<V2> fit = fit_clamped(meas, kSmoothTol, 8, pins);
        // Split the fitted chain back into links at the pinned joint points.
        for (size_t k = 0; k < chain.size(); ++k) {
            int ei = chain[k].first;
            bool fwd = chain[k].second;
            long long ns = chain_nodes[k], ne = chain_nodes[k + 1];
            V2 ts = node_pos.count(ns) ? node_pos[ns] : I.raw[(size_t)ei].pts.front();
            V2 te = node_pos.count(ne) ? node_pos[ne] : I.raw[(size_t)ei].pts.back();
            size_t ia = 0, ib = fit.size() - 1;
            double da = 1e30, db = 1e30;
            for (size_t i = 0; i < fit.size(); ++i) {
                double d = dist2(fit[i], ts);
                if (d < da) { da = d; ia = i; }
                double e = dist2(fit[i], te);
                if (e < db) { db = e; ib = i; }
            }
            if (ia >= ib) { done[(size_t)ei] = linear_resample(I.raw[(size_t)ei].pts, kSmoothStep); continue; }
            std::vector<V2> sub(fit.begin() + (long long)ia, fit.begin() + (long long)ib + 1);
            if (!fwd) std::reverse(sub.begin(), sub.end());
            done[(size_t)ei] = std::move(sub);
        }
    }
}

// Smooth every raw rail edge through its OSM nodes. Endpoint tangents join
// the straightest neighbouring edge at the same node, so a joint between two
// OSM ways has one shared tangent. The endpoints themselves do not move.
// NWR links are fitted by fit_nwr_edges() as continuous chains instead.
static void smooth_raw_edges(World::Impl &I) {
    std::vector<std::vector<V2>> done(I.raw.size());
    for (size_t ei = 0; ei < I.raw.size(); ++ei) {
        const RawEdge &re = I.raw[ei];
        if (re.way_id <= -2000000LL) continue; // NWR: fitted as chains below
        const std::vector<V2> &p = re.pts;
        if (p.size() < 2) { done[ei] = p; continue; }
        const size_t n = p.size();
        std::vector<V2> der(n, V2{1, 0});
        for (size_t i = 1; i + 1 < n; ++i) {
            double dl = dist2(p[i - 1], p[i]), dr = dist2(p[i], p[i + 1]);
            der[i] = dl + dr > 1e-9 ? (p[i + 1] - p[i - 1]) * (1.0 / (dl + dr)) : norm2(p[i + 1] - p[i - 1]);
            if (len2(der[i]) > 1.5) der[i] = norm2(der[i]) * 1.5;
        }
        auto endpoint_der = [&](bool at_start) -> V2 {
            long long node = at_start ? re.start_node : re.end_node;
            V2 out_e = at_start ? norm2(p[1] - p[0]) : norm2(p[n - 2] - p[n - 1]);
            V2 best_d = at_start ? out_e : V2{-out_e.x, -out_e.z};
            if (node) {
                auto it = I.node_adj.find(node);
                if (it != I.node_adj.end()) {
                    double best = 0.2;
                    for (const auto &cand : it->second) {
                        if (cand.first == (int)ei) continue;
                        const RawEdge &f = I.raw[(size_t)cand.first];
                        if (f.pts.size() < 2) continue;
                        if (f.way_id <= -2000000LL) continue; // NWR links share tangents in fit_nwr_edges
                        size_t fn = f.pts.size();
                        bool f_start = cand.second;
                        V2 out_f = f_start ? norm2(f.pts[1] - f.pts[0]) : norm2(f.pts[fn - 2] - f.pts[fn - 1]);
                        double score = dot2(out_f, V2{-out_e.x, -out_e.z});
                        if (score > best) {
                            best = score;
                            V2 f_inner = f_start ? f.pts[1] : f.pts[fn - 2];
                            double den = dist2(p[at_start ? 0 : n - 1], f_inner) + dist2(p[0], p[1]);
                            V2 delta = at_start ? (p[1] - f_inner) : (f_inner - p[n - 2]);
                            best_d = den > 1e-9 ? delta * (1.0 / den) : out_e;
                            if (len2(best_d) > 1.5) best_d = norm2(best_d) * 1.5;
                        }
                    }
                }
            }
            return best_d;
        };
        der[0] = endpoint_der(true);
        der[n - 1] = endpoint_der(false);
        done[ei] = hermite_sample(p, der, kSmoothStep);
    }
    fit_nwr_edges(I, done);
    for (size_t ei = 0; ei < I.raw.size(); ++ei) I.raw[ei].pts = std::move(done[ei]);
}

// Planned NWR route: the same clamped fit as the link tracks. Plan points that
// sit on a moved link joint are pinned to the smoothed joint position, so the
// route centreline and the rail centreline are the same curve.
static std::vector<V2> fit_nwr_route(const World::Impl &I, const std::vector<V2> &plan) {
    std::vector<std::pair<V2, V2>> pins;
    for (const auto &kv : I.nwr_node_local) {
        auto io = I.nwr_node_orig.find(kv.first);
        if (io == I.nwr_node_orig.end()) continue;
        if (dist2(io->second, kv.second) > 1e-8) pins.push_back({io->second, kv.second});
    }
    return fit_clamped(plan, kSmoothTol, 8, pins);
}

// Round the route centreline at any remaining joint (for example a switch toe
// where two OSM ways meet). Moves interior points only, within a tolerance so
// tight bends keep their shape.
static void polish_route(World &W, World::Impl &I) {
    std::vector<V2> &p = I.route_pts;
    if (p.size() < 5) return;
    std::vector<V2> orig = p;
    const double tol = kSmoothTol;
    for (int pass = 0; pass < 8; ++pass) {
        for (size_t i = 1; i + 1 < p.size(); ++i) {
            V2 avg = (p[i - 1] + p[i + 1]) * 0.5;
            V2 q = p[i] + (avg - p[i]) * 0.5;
            V2 dv = q - orig[i];
            double dl = len2(dv);
            if (dl > tol) q = orig[i] + dv * (tol / dl);
            p[i] = q;
        }
    }
    // Keep route[] in step with route_pts (world s spacing is unchanged).
    W.route.resize(p.size());
    for (size_t i = 0; i < p.size(); ++i) {
        W.route[i].s = I.route_s0 + (double)i * I.route_step;
        W.route[i].p = {p[i].x, p[i].z};
    }
}

// Round every raw OSM track polyline, including shared OSM nodes. Shared node
// ends move together to the average corner-cut target, so two track pieces
// that meet stay joined while the kink is spread over nearby points.
// NWR link tracks and switch connectors are already smooth Hermite curves with
// shared joint tangents and pass through the measured points, so they are left
// untouched here (rounding them would move the fit and add 1 m kinks).
static void polish_tracks(World::Impl &I) {
    if (I.tracks.empty()) return;
    const double tol = kSmoothTol;
    std::vector<std::vector<V2>> orig(I.tracks.size());
    std::unordered_map<long long, std::vector<std::pair<int, bool>>> ends;
    auto is_nwr_track = [&](const Track &tr) {
        return tr.raw_edge >= 0 && tr.raw_edge < (int)I.raw.size() && I.raw[tr.raw_edge].way_id <= -2000000LL;
    };
    for (size_t ti = 0; ti < I.tracks.size(); ++ti) {
        Track &tr = I.tracks[ti];
        if (tr.connector || tr.pts.size() < 2) continue;
        if (is_nwr_track(tr)) continue;
        orig[ti] = tr.pts;
        if (tr.start_node) ends[tr.start_node].emplace_back((int)ti, true);
        if (tr.end_node) ends[tr.end_node].emplace_back((int)ti, false);
    }
    for (int pass = 0; pass < 8; ++pass) {
        // Shared node endpoints: average the corner-cut target of every track
        // that meets at this node, then move the node there within tolerance.
        for (auto &kv : ends) {
            auto &vec = kv.second;
            V2 sum{0, 0};
            int cnt = 0;
            for (const auto &e : vec) {
                Track &tr = I.tracks[(size_t)e.first];
                if (tr.pts.size() < 2) continue;
                V2 end = e.second ? tr.pts.front() : tr.pts.back();
                V2 inner = e.second ? tr.pts[1] : tr.pts[tr.pts.size() - 2];
                sum = sum + (end + inner) * 0.5;
                ++cnt;
            }
            if (cnt == 0) continue;
            V2 target = sum * (1.0 / (double)cnt);
            for (const auto &e : vec) {
                Track &tr = I.tracks[(size_t)e.first];
                if (tr.pts.size() < 2) continue;
                V2 &endp = e.second ? tr.pts.front() : tr.pts.back();
                V2 base = e.second ? orig[(size_t)e.first].front() : orig[(size_t)e.first].back();
                V2 dv = target - base;
                double dl = len2(dv);
                endp = dl > tol ? base + dv * (tol / dl) : target;
            }
        }
        for (size_t ti = 0; ti < I.tracks.size(); ++ti) {
            Track &tr = I.tracks[ti];
            if (tr.connector || tr.pts.size() < 5) continue;
            if (is_nwr_track(tr)) continue;
            for (size_t i = 1; i + 1 < tr.pts.size(); ++i) {
                V2 avg = (tr.pts[i - 1] + tr.pts[i + 1]) * 0.5;
                V2 q = tr.pts[i] + (avg - tr.pts[i]) * 0.5;
                V2 dv = q - orig[ti][i];
                double dl = len2(dv);
                if (dl > tol) q = orig[ti][i] + dv * (tol / dl);
                tr.pts[i] = q;
            }
        }
    }
    for (size_t ti = 0; ti < I.tracks.size(); ++ti) {
        Track &tr = I.tracks[ti];
        if (tr.pts.size() < 2) continue;
        tr.arc.assign(tr.pts.size(), 0.0);
        for (size_t i = 1; i < tr.pts.size(); ++i)
            tr.arc[i] = tr.arc[i - 1] + dist2(tr.pts[i - 1], tr.pts[i]);
        tr.length = tr.arc.back();
        tr.y.resize(tr.pts.size());
        for (size_t i = 0; i < tr.pts.size(); ++i) tr.y[i] = I.rail_level(I.s_of_point(tr.pts[i]));
    }
}

// ---------------------------------------------------------------- vertical profile
// Vertical limits follow the OpenRails route builder: the gradient stays
// inside 2.5 % and its change stays inside 0.01 % per metre (a vertical curve
// radius of about 10,000 m, so a full 2.5 % change is spread over 250 m).
// The fit keeps every 1 m sample as near as possible to the height target
// while both limits hold at every sample, so the gradient is continuous
// through link joints and switch connectors and never steps at a joint.
static const double kMaxGrade = 0.025;       // 2.5 %
static const double kMaxGradeRate = 0.0001;  // 0.01 % per metre
static const double kGradeRateSafety = 0.85; // margin inside the limit

struct ProfileRow {
    int idx[3] = {0, 0, 0};
    double coef[3] = {0.0, 0.0, 0.0};
    int len = 0;
    double b = 0.0;
};

// Lower Cholesky of a symmetric positive definite pentadiagonal matrix
// (band0 = diagonal, band1 = first off-diagonal, band2 = second).
static void factor_banded(int m, const std::vector<double> &band0, const std::vector<double> &band1,
                          const std::vector<double> &band2, std::vector<double> &low0,
                          std::vector<double> &low1, std::vector<double> &low2) {
    for (int i = 0; i < m; ++i) {
        for (int d = 0; d <= 2; ++d) {
            int row = i + d;
            if (row >= m) break;
            double sum = d == 0 ? band0[(size_t)i] : (d == 1 ? band1[(size_t)i] : band2[(size_t)i]);
            for (int k = std::max(0, i - 2); k < i; ++k) {
                int rd = row - k, id = i - k;
                double lrk = rd == 0 ? low0[(size_t)k] : (rd == 1 ? low1[(size_t)k] : (rd == 2 ? low2[(size_t)k] : 0.0));
                double lik = id == 1 ? low1[(size_t)k] : (id == 2 ? low2[(size_t)k] : 0.0);
                sum -= lrk * lik;
            }
            if (d == 0) low0[(size_t)i] = std::sqrt(std::max(sum, 1e-12));
            else if (d == 1) low1[(size_t)i] = sum / low0[(size_t)i];
            else low2[(size_t)i] = sum / low0[(size_t)i];
        }
    }
}

static void solve_banded(const std::vector<double> &low0, const std::vector<double> &low1,
                         const std::vector<double> &low2, std::vector<double> &rhs) {
    int m = (int)low0.size();
    for (int i = 0; i < m; ++i) {
        double sum = rhs[(size_t)i];
        if (i >= 1) sum -= low1[(size_t)i - 1] * rhs[(size_t)i - 1];
        if (i >= 2) sum -= low2[(size_t)i - 2] * rhs[(size_t)i - 2];
        rhs[(size_t)i] = sum / low0[(size_t)i];
    }
    for (int i = m - 1; i >= 0; --i) {
        double sum = rhs[(size_t)i];
        if (i + 1 < m) sum -= low1[(size_t)i] * rhs[(size_t)i + 1];
        if (i + 2 < m) sum -= low2[(size_t)i] * rhs[(size_t)i + 2];
        rhs[(size_t)i] = sum / low0[(size_t)i];
    }
}

static void profile_direction(const std::vector<ProfileRow> &rows, const std::vector<double> &rd,
                              const std::vector<double> &rp, const std::vector<double> &rc,
                              const std::vector<double> &slack, const std::vector<double> &dual,
                              const std::vector<double> &low0, const std::vector<double> &low1,
                              const std::vector<double> &low2, std::vector<double> &w, std::vector<double> &dx,
                              std::vector<double> &adx, std::vector<double> &ds_dir,
                              std::vector<double> &dlam) {
    size_t nr = rows.size();
    for (size_t r = 0; r < nr; ++r) {
        double sr = std::max(slack[r], 1e-12);
        w[r] = -dual[r] + (rc[r] + dual[r] * rp[r]) / sr;
    }
    dx = rd;
    for (size_t r = 0; r < nr; ++r) {
        const ProfileRow &row = rows[r];
        for (int k = 0; k < row.len; ++k) dx[(size_t)row.idx[k]] -= w[r] * row.coef[k];
    }
    solve_banded(low0, low1, low2, dx);
    for (size_t r = 0; r < nr; ++r) {
        const ProfileRow &row = rows[r];
        double sum = 0.0;
        for (int k = 0; k < row.len; ++k) sum += row.coef[k] * dx[(size_t)row.idx[k]];
        adx[r] = sum;
        dlam[r] = w[r] + (dual[r] / std::max(slack[r], 1e-12)) * sum;
        ds_dir[r] = -rp[r] - sum;
    }
}

// Fit the rail height along the route at the same spacing as the plan fit.
// The target is changed as little as possible subject to the grade limit and
// the gradient-change (vertical curve) limit at every sample.
static void fit_vertical_profile(std::vector<double> &y, double step) {
    int n = (int)y.size();
    if (n < 2) return;
    const double ds = std::max(step, 1e-4);
    const double max_g = kMaxGrade * 0.99;
    const double max_rate = kMaxGradeRate * kGradeRateSafety;
    std::vector<ProfileRow> rows;
    rows.reserve((size_t)n * 4);
    auto push_row = [&](const int *idx, const double *coef, int len, double bound) {
        double norm2 = 0.0;
        for (int k = 0; k < len; ++k) norm2 += coef[k] * coef[k];
        if (norm2 <= 1e-18) return;
        double norm = std::sqrt(norm2);
        ProfileRow r;
        r.len = len;
        for (int k = 0; k < len; ++k) { r.idx[k] = idx[k]; r.coef[k] = coef[k] / norm; }
        r.b = bound / norm;
        rows.push_back(r);
    };
    // Grade limit: |y[i+1] - y[i]| / ds <= max_g.
    for (int i = 0; i + 1 < n; ++i) {
        const int idx[2] = {i, i + 1};
        const double lim = max_g * ds;
        const double c1[2] = {-1.0, 1.0};
        const double c2[2] = {1.0, -1.0};
        push_row(idx, c1, 2, lim);
        push_row(idx, c2, 2, lim);
    }
    // Vertical curve limit: |(y[i+1] - 2 y[i] + y[i-1]) / ds^2| <= max_rate.
    for (int i = 1; i + 1 < n; ++i) {
        const int idx[3] = {i - 1, i, i + 1};
        const double inv = 1.0 / (ds * ds);
        const double c1[3] = {inv, -2.0 * inv, inv};
        const double c2[3] = {-inv, 2.0 * inv, -inv};
        push_row(idx, c1, 3, max_rate);
        push_row(idx, c2, 3, max_rate);
    }
    const int m = n;
    const int nr = (int)rows.size();
    if (nr == 0) return;
    const std::vector<double> target = y;
    std::vector<double> x = y;
    std::vector<double> slack((size_t)nr, 1.0), dual((size_t)nr, 1.0), rp((size_t)nr), rc((size_t)nr);
    std::vector<double> adx((size_t)nr), ds_dir((size_t)nr), dlam_aff((size_t)nr), dlam((size_t)nr), w((size_t)nr);
    std::vector<double> band0((size_t)m), band1((size_t)std::max(0, m - 1)), band2((size_t)std::max(0, m - 2));
    std::vector<double> low0((size_t)m), low1((size_t)std::max(0, m - 1)), low2((size_t)std::max(0, m - 2));
    std::vector<double> dx((size_t)m);
    for (int it = 0; it < 220; ++it) {
        std::vector<double> rd((size_t)m);
        for (int i = 0; i < m; ++i) {
            rd[(size_t)i] = x[(size_t)i] - y[(size_t)i];
            band0[(size_t)i] = 1.0;
        }
        std::fill(band1.begin(), band1.end(), 0.0);
        std::fill(band2.begin(), band2.end(), 0.0);
        for (int r = 0; r < nr; ++r) {
            const ProfileRow &row = rows[(size_t)r];
            double ax = 0.0;
            for (int k = 0; k < row.len; ++k) ax += row.coef[k] * x[(size_t)row.idx[k]];
            double l = dual[(size_t)r];
            for (int k = 0; k < row.len; ++k) rd[(size_t)row.idx[k]] += l * row.coef[k];
            rp[(size_t)r] = ax + slack[(size_t)r] - row.b;
            double d = l / std::max(slack[(size_t)r], 1e-12);
            for (int a = 0; a < row.len; ++a) {
                int ia = row.idx[a];
                double ca = row.coef[a];
                for (int b = a; b < row.len; ++b) {
                    int ib = row.idx[b];
                    double cb = row.coef[b];
                    int lo = std::min(ia, ib), hi = std::max(ia, ib);
                    double v = d * ca * cb;
                    int dist = hi - lo;
                    if (dist == 0) band0[(size_t)lo] += v;
                    else if (dist == 1) band1[(size_t)lo] += v;
                    else if (dist == 2) band2[(size_t)lo] += v;
                }
            }
        }
        factor_banded(m, band0, band1, band2, low0, low1, low2);
        double mu_sum = 0.0;
        for (int r = 0; r < nr; ++r) mu_sum += slack[(size_t)r] * dual[(size_t)r];
        double mu = mu_sum / (double)nr;
        // Converged: the barrier is tiny and the constraint residuals are below
        // 1e-5 m. Stop before extreme barrier terms lose floating-point range.
        if (!std::isfinite(mu) || mu <= 1e-9) break;
        std::fill(rc.begin(), rc.end(), 0.0);
        profile_direction(rows, rd, rp, rc, slack, dual, low0, low1, low2, w, dx, adx, ds_dir, dlam_aff);
        double ap = 1.0, ad = 1.0;
        for (int r = 0; r < nr; ++r) {
            if (ds_dir[(size_t)r] < 0.0) ap = std::min(ap, -slack[(size_t)r] / ds_dir[(size_t)r]);
            if (dlam_aff[(size_t)r] < 0.0) ad = std::min(ad, -dual[(size_t)r] / dlam_aff[(size_t)r]);
        }
        ap = std::min(ap, 1.0); ad = std::min(ad, 1.0);
        double mu_aff = 0.0;
        for (int r = 0; r < nr; ++r)
            mu_aff += (slack[(size_t)r] + ap * ds_dir[(size_t)r]) * (dual[(size_t)r] + ad * dlam_aff[(size_t)r]);
        mu_aff /= (double)nr;
        double sigma = (mu > 0.0 && std::isfinite(mu_aff))
                           ? std::pow(std::min(std::max(mu_aff / mu, 1e-12), 1e12), 3.0)
                           : 0.0;
        if (!std::isfinite(sigma)) sigma = 0.0;
        sigma = std::min(std::max(sigma, 1e-4), 0.9);
        for (int r = 0; r < nr; ++r) rc[(size_t)r] = sigma * mu - ds_dir[(size_t)r] * dlam_aff[(size_t)r];
        profile_direction(rows, rd, rp, rc, slack, dual, low0, low1, low2, w, dx, adx, ds_dir, dlam);
        ap = 1.0; ad = 1.0;
        for (int r = 0; r < nr; ++r) {
            if (ds_dir[(size_t)r] < 0.0) ap = std::min(ap, -slack[(size_t)r] / ds_dir[(size_t)r]);
            if (dlam[(size_t)r] < 0.0) ad = std::min(ad, -dual[(size_t)r] / dlam[(size_t)r]);
        }
        double alpha = std::min(0.995 * std::min(ap, ad), 1.0);
        if (!std::isfinite(alpha) || alpha < 0.0) break;
        double max_rp = 0.0, max_rd = 0.0;
        for (int r = 0; r < nr; ++r) max_rp = std::max(max_rp, std::fabs(rp[(size_t)r]));
        for (int i = 0; i < m; ++i) max_rd = std::max(max_rd, std::fabs(rd[(size_t)i]));
        if (max_rp <= 1e-8 && max_rd <= 1e-8 && mu <= 1e-8) break;
        for (int i = 0; i < m; ++i) x[(size_t)i] += alpha * dx[(size_t)i];
        for (int r = 0; r < nr; ++r) {
            slack[(size_t)r] += alpha * ds_dir[(size_t)r];
            dual[(size_t)r] += alpha * dlam[(size_t)r];
        }
        bool finite = true;
        for (int i = 0; i < m && finite; ++i) finite = std::isfinite(x[(size_t)i]);
        for (int r = 0; r < nr && finite; ++r)
            finite = std::isfinite(slack[(size_t)r]) && std::isfinite(dual[(size_t)r]);
        if (!finite) break;
    }
    bool finite = x.size() == (size_t)n;
    for (int i = 0; i < n && finite; ++i) finite = std::isfinite(x[(size_t)i]);
    y = finite ? std::move(x) : target;
}

// ---------------------------------------------------------------- running side
// Left-hand running in Great Britain, right-hand running in every other
// country. The side comes from the route data: an explicit country (opts or
// OW_COUNTRY), the NWR Track Model (Network Rail data is Great Britain), or
// OpenStreetMap country / network / operator tags along the route. An unknown
// country runs on the right.

static std::string upper_trim_ascii(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    std::string o;
    for (size_t i = a; i < b; ++i) o.push_back((char)std::toupper((unsigned char)s[i]));
    return o;
}

static bool text_has_ci(const std::string &hay, const char *needle) {
    std::string h, n;
    for (unsigned char c : hay) h.push_back((char)std::tolower(c));
    for (const char *p = needle; *p; ++p) n.push_back((char)std::tolower((unsigned char)*p));
    return h.find(n) != std::string::npos;
}

static bool country_is_left_hand(const std::string &cc) {
    const std::string u = upper_trim_ascii(cc);
    return u == "GB" || u == "GBR" || u == "UK" || u == "UNITED KINGDOM" || u == "GREAT BRITAIN" ||
           u == "SCOTLAND" || u == "ENGLAND" || u == "WALES";
}

// Country of the loaded route: explicit setting first, then the data.
// nwr_route = the route rail comes from the NWR Track Model (Great Britain).
static std::string detect_running_country(const WorldConfig &cfg, bool nwr_route, const JValue *els) {
    if (!cfg.country.empty()) {
        const std::string c = upper_trim_ascii(cfg.country);
        return (c == "UNKNOWN" || c == "NONE") ? std::string() : c;
    }
    const char *env = std::getenv("OW_COUNTRY");
    if (env && *env) {
        const std::string c = upper_trim_ascii(std::string(env));
        // Test hook: OW_COUNTRY=UNKNOWN pretends the data carries no country.
        return (c == "UNKNOWN" || c == "NONE") ? std::string() : c;
    }
    if (nwr_route) return "GB";
    std::string gb_op;
    if (els && els->type == JValue::Arr) {
        for (const JValue &e : els->arr) {
            const JValue *tags = e.get("tags");
            if (!tags) continue;
            std::string cc = tags->s("country");
            if (cc.empty()) cc = tags->s("addr:country");
            if (!cc.empty()) return upper_trim_ascii(cc);
            std::string net = tags->s("network"), op = tags->s("operator");
            if (text_has_ci(net, "national rail") || text_has_ci(op, "network rail") || text_has_ci(op, "national rail"))
                gb_op = "GB";
        }
    }
    return gb_op;
}

// One track segment that can be a running line for the side choice.
struct RunSeg {
    V2 a, b;
    double len = 0.0;
    int edge = -1;
};

// Move the route polyline onto the running line: the nearest parallel running
// line on the driver's side (left in Great Britain, right elsewhere). On single
// track, or where no parallel running line is beside the route, the route does
// not move. Short parallel pieces (crossovers, connections, short loops) and
// the junction where two lines merge are left out, so the route stays smooth
// and follows the real track geometry.
static void shift_route_to_running_side(World::Impl &I, std::vector<V2> &full) {
    I.run_shift_max = 0.0;
    I.run_samples = 0; I.run_par_left = 0; I.run_par_right = 0; I.run_par_none = 0;
    if (full.size() < 2) return;
    const int side = I.run_side < 0 ? -1 : 1;  // -1 left, +1 right
    std::vector<RunSeg> segs;
    for (int ei = 0; ei < (int)I.raw.size(); ++ei) {
        const RawEdge &re = I.raw[ei];
        if (!re.main_line || !re.service.empty()) continue;  // running lines only, no sidings
        for (size_t k = 0; k + 1 < re.pts.size(); ++k) {
            double L = dist2(re.pts[k], re.pts[k + 1]);
            if (L < 0.5) continue;
            RunSeg g;
            g.a = re.pts[k]; g.b = re.pts[k + 1]; g.len = L; g.edge = ei;
            segs.push_back(g);
        }
    }
    // Dense route samples at 1 m with unit tangents.
    std::vector<V2> P, T;
    std::vector<double> S;
    {
        std::vector<double> cum(full.size(), 0.0);
        for (size_t i = 1; i < full.size(); ++i) cum[i] = cum[i - 1] + dist2(full[i - 1], full[i]);
        const double total = cum.back();
        if (total < 1.0) return;
        size_t si = 0;
        for (double s = 0.0; s <= total + 1e-6; s += 1.0) {
            double sc = std::min(s, total);
            while (si + 2 < full.size() && cum[si + 1] < sc) ++si;
            double d = cum[si + 1] - cum[si];
            double u = d > 1e-9 ? clampd((sc - cum[si]) / d, 0.0, 1.0) : 0.0;
            P.push_back(full[si] + (full[si + 1] - full[si]) * u);
            S.push_back(sc);
        }
        if (dist2(P.back(), full.back()) > 0.05) { P.push_back(full.back()); S.push_back(total); }
        const int n = (int)P.size();
        T.resize((size_t)n);
        for (int i = 0; i < n; ++i) {
            int a = std::max(0, i - 3), b = std::min(n - 1, i + 3);
            T[(size_t)i] = norm2(P[(size_t)b] - P[(size_t)a]);
        }
    }
    const int n = (int)P.size();
    if (n < 3 || segs.empty()) return;
    // Spatial hash of the running-line segments (cell 24 m).
    const double cell = 24.0;
    std::unordered_map<long long, std::vector<int>> grid;
    auto cell_key = [&](double x, double z) -> long long {
        long long ix = (long long)std::floor(x / cell), iz = (long long)std::floor(z / cell);
        return (ix << 32) ^ (iz & 0xffffffffLL);
    };
    for (int k = 0; k < (int)segs.size(); ++k) {
        const RunSeg &g = segs[(size_t)k];
        int m = std::max(1, (int)std::ceil(g.len / (cell * 0.5)));
        for (int j = 0; j <= m; ++j) {
            V2 q = g.a + (g.b - g.a) * ((double)j / (double)m);
            grid[cell_key(q.x, q.z)].push_back(k);
        }
    }
    // Nearest parallel running line on one side of a route sample. need = lateral
    // distance on that side (metres), edge = raw edge index or -1. The move is
    // limited to one track spacing (6.5 m) so the route only steps to the line
    // paired with its own, never to an unrelated line across a yard or platform.
    const double dmin = 0.5, dmax = 6.5, sin_par = std::sin(rad(22.0));
    std::vector<int> stamp(segs.size(), 0);
    int stamp_cur = 0;
    auto scan = [&](const std::vector<V2> &pts, const std::vector<V2> &tans, int i, int want_side,
                    double &best_need, int &best_edge) {
        best_need = 1e9; best_edge = -1;
        ++stamp_cur;
        const V2 p = pts[(size_t)i], d = tans[(size_t)i], lf = perp2(d);
        long long ix = (long long)std::floor(p.x / cell), iz = (long long)std::floor(p.z / cell);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                auto it = grid.find(((ix + dx) << 32) ^ ((iz + dz) & 0xffffffffLL));
                if (it == grid.end()) continue;
                for (int k : it->second) {
                    if (stamp[(size_t)k] == stamp_cur) continue;
                    stamp[(size_t)k] = stamp_cur;
                    const RunSeg &g = segs[(size_t)k];
                    V2 ab = g.b - g.a;
                    double t = clampd(dot2(p - g.a, ab) / (g.len * g.len), 0.0, 1.0);
                    V2 v = (g.a + ab * t) - p;
                    if (std::fabs(dot2(v, d)) > 2.0) continue;
                    V2 gt = ab * (1.0 / g.len);
                    if (std::fabs(gt.x * d.z - gt.z * d.x) > sin_par) continue;  // not parallel
                    double lat = dot2(v, lf);          // + = left of travel
                    double need = want_side < 0 ? lat : -lat;
                    if (need < dmin || need > dmax) continue;
                    if (need < best_need) { best_need = need; best_edge = g.edge; }
                }
            }
        }
    };
    std::vector<int> cand_edge((size_t)n, -1);
    std::vector<double> target((size_t)n, 0.0);
    for (int i = 0; i < n; ++i) {
        double need; int edge;
        scan(P, T, i, side, need, edge);
        if (edge >= 0) {
            // If the route already has a parallel running line on the other side
            // at about the same distance, it is already the running line (for
            // example the left line of a pair when running on the left). Stay.
            double oneed; int oedge;
            scan(P, T, i, -side, oneed, oedge);
            if (oedge >= 0 && oneed <= need + 1.5) continue;
            cand_edge[(size_t)i] = edge;
            target[(size_t)i] = side < 0 ? need : -need;  // signed lateral, + left
        }
    }
    // Drop short runs of a candidate line: a real running line runs beside the
    // route for at least 80 m. Runs of one edge are joined across short gaps
    // (turnout and switch nodes split an edge into short pieces), and across a
    // change from one candidate edge to the next when the shift continues.
    for (int i = 0; i < n; ) {
        if (cand_edge[(size_t)i] < 0) { ++i; continue; }
        int j = i + 1;
        while (j < n) {
            if (cand_edge[(size_t)j] >= 0) { ++j; continue; }
            int k = j;
            while (k < n && cand_edge[(size_t)k] < 0) ++k;
            if (k < n && k - j <= 15) { j = k; continue; }
            break;
        }
        if (j - i < 80) {
            for (int k = i; k < j; ++k) { cand_edge[(size_t)k] = -1; target[(size_t)k] = 0.0; }
        }
        i = j;
    }
    // Smooth the offset: at most 1 m sideways per 20 m along the line, then a
    // 11 m box filter and one more rate limit. The shift starts and ends at 0.
    const double max_step = 0.045;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 1; i < n; ++i) target[(size_t)i] = clampd(target[(size_t)i], target[(size_t)i - 1] - max_step, target[(size_t)i - 1] + max_step);
        for (int i = n - 2; i >= 0; --i) target[(size_t)i] = clampd(target[(size_t)i], target[(size_t)i + 1] - max_step, target[(size_t)i + 1] + max_step);
    }
    {
        std::vector<double> sm((size_t)n, 0.0);
        for (int i = 0; i < n; ++i) {
            double a = 0.0; int c = 0;
            for (int k = std::max(0, i - 5); k <= std::min(n - 1, i + 5); ++k) { a += target[(size_t)k]; ++c; }
            sm[(size_t)i] = a / (double)c;
        }
        target = sm;
        for (int i = 1; i < n; ++i) target[(size_t)i] = clampd(target[(size_t)i], target[(size_t)i - 1] - max_step, target[(size_t)i - 1] + max_step);
        for (int i = n - 2; i >= 0; --i) target[(size_t)i] = clampd(target[(size_t)i], target[(size_t)i + 1] - max_step, target[(size_t)i + 1] + max_step);
    }
    // Apply the lateral shift to the route vertices.
    {
        std::vector<double> cum(full.size(), 0.0);
        for (size_t i = 1; i < full.size(); ++i) cum[i] = cum[i - 1] + dist2(full[i - 1], full[i]);
        int k = 0;
        for (size_t i = 0; i < full.size(); ++i) {
            while (k + 2 < n && S[(size_t)k + 1] < cum[i]) ++k;
            int k2 = std::min(n - 1, k + 1);
            double u = S[(size_t)k2] > S[(size_t)k] ? clampd((cum[i] - S[(size_t)k]) / (S[(size_t)k2] - S[(size_t)k]), 0.0, 1.0) : 0.0;
            V2 d = T[(size_t)k] * (1.0 - u) + T[(size_t)k2] * u;
            if (len2(d) < 1e-6) d = T[(size_t)k];
            double off = target[(size_t)k] * (1.0 - u) + target[(size_t)k2] * u;
            full[i] = full[i] + perp2(norm2(d)) * off;
            I.run_shift_max = std::max(I.run_shift_max, std::fabs(off));
        }
    }
    // Proof numbers on the shifted route: is another running line on the left or
    // right of the driven line? Left-hand running expects parallel_right > 0 and
    // parallel_left == 0 in the double-track sections, right-hand the reverse.
    {
        std::vector<V2> P2((size_t)n), T2((size_t)n);
        for (int i = 0; i < n; ++i) P2[(size_t)i] = P[(size_t)i] + perp2(T[(size_t)i]) * target[(size_t)i];
        for (int i = 0; i < n; ++i) {
            int a = std::max(0, i - 3), b = std::min(n - 1, i + 3);
            T2[(size_t)i] = norm2(P2[(size_t)b] - P2[(size_t)a]);
        }
        for (int i = 0; i < n; ++i) {
            double nl, nr; int el, er;
            scan(P2, T2, i, -1, nl, el);
            scan(P2, T2, i, +1, nr, er);
            ++I.run_samples;
            if (el >= 0 && er < 0) ++I.run_par_left;
            else if (er >= 0 && el < 0) ++I.run_par_right;
            else if (el < 0 && er < 0) ++I.run_par_none;
        }
        // Debug (OW_RUN_SIDE_DEBUG=1): where the route moved and where another
        // running line sits on the driver's side.
        if (std::getenv("OW_RUN_SIDE_DEBUG")) {
            int pre_l = 0, pre_r = 0, pre_n = 0, pre_b = 0;
            for (int i = 0; i < n; ++i) {
                double a, b; int ea, eb;
                scan(P, T, i, -1, a, ea);
                scan(P, T, i, +1, b, eb);
                if (ea >= 0 && eb < 0) ++pre_l;
                else if (eb >= 0 && ea < 0) ++pre_r;
                else if (ea < 0 && eb < 0) ++pre_n;
                else ++pre_b;
            }
            std::fprintf(stderr, "[runside] before: left=%d right=%d none=%d both=%d\n", pre_l, pre_r, pre_n, pre_b);
            for (int i = 0; i < n; ) {
                if (std::fabs(target[(size_t)i]) < 0.05) { ++i; continue; }
                int j = i + 1;
                double mx = 0.0, sum = 0.0;
                while (j < n && std::fabs(target[(size_t)j]) >= 0.05) ++j;
                for (int k = i; k < j; ++k) { mx = std::max(mx, std::fabs(target[(size_t)k])); sum += target[(size_t)k]; }
                std::fprintf(stderr, "[runside] shift s=%.0f..%.0f m len=%d mean=%.2f max=%.2f\n", S[(size_t)i], S[(size_t)j - 1], j - i, sum / (double)(j - i), mx);
                i = j;
            }
            for (int i = 0; i < n; ) {
                double nl, nr; int el2, er2;
                scan(P2, T2, i, -1, nl, el2);
                scan(P2, T2, i, +1, nr, er2);
                bool bad = (side < 0) ? (el2 >= 0 && er2 < 0) : (er2 >= 0 && el2 < 0);
                if (!bad) { ++i; continue; }
                int j = i + 1;
                while (j < n) {
                    double ql, qr; int qel, qer;
                    scan(P2, T2, j, -1, ql, qel);
                    scan(P2, T2, j, +1, qr, qer);
                    bool qbad = (side < 0) ? (qel >= 0 && qer < 0) : (qer >= 0 && qel < 0);
                    if (!qbad) break;
                    ++j;
                }
                std::fprintf(stderr, "[runside] driver-side line only s=%.0f..%.0f m len=%d shift=%.2f\n", S[(size_t)i], S[(size_t)j - 1], j - i, target[(size_t)i]);
                i = j;
            }
        }
    }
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
        const bool nwr_route = I.nwr_used && cfg.map_source != "osm";
        // Running side: put the planned route on the left-hand line in Great
        // Britain and on the right-hand line everywhere else.
        shift_route_to_running_side(I, full);
        if (I.smooth_pass) full = nwr_route ? fit_nwr_route(I, full) : smooth_free_polyline(full);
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
        I.route_step = kSmoothStep;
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
        if (!I.smooth_pass && I.route_before.empty()) I.route_before = I.route_pts;
        if (I.smooth_pass && !nwr_route) polish_route(*this, I);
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
        // NWR vertical profile. Use link heights when the NWR links carry them;
        // otherwise sample the DEM along each NWR link. The 90 m smoothing and
        // the 2.5% grade limit below make the grade continuous across link joints.
        const bool nwr_prof = I.nwr_used && !I.nwr_links.empty() && cfg.map_source != "osm";
        I.nwr_profile_link.assign((size_t)n, -1);
        if (nwr_prof) {
            std::vector<double> nh((size_t)n, 0.0);
            std::vector<char> nset((size_t)n, 0), nz((size_t)n, 0);
            for (size_t li = 0; li < I.nwr_links.size(); ++li) {
                const ownwr::Link &L = I.nwr_links[li];
                for (size_t k = 0; k < L.pts.size(); ++k) {
                    V2 p = I.to_local(L.pts[k].lat, L.pts[k].lon);
                    double s = I.s_of_point(p);
                    int idx = (int)std::llround((s - I.r_s0) / I.r_step);
                    if (idx < 0 || idx >= n) continue;
                    if (dist2(I.route_pts[(size_t)idx], p) > 25.0) continue;
                    bool hz = L.has_z && k < L.z.size();
                    double h = hz ? (double)L.z[k] : raw[(size_t)idx];
                    if (!nset[(size_t)idx] || (hz && !nz[(size_t)idx])) {
                        nh[(size_t)idx] = h;
                        nset[(size_t)idx] = 1;
                        nz[(size_t)idx] = hz ? 1 : 0;
                        I.nwr_profile_link[(size_t)idx] = (int)li;
                    }
                }
            }
            // Interpolate between NWR sample points along the same stretch (links
            // can be sparse) so a whole link length is covered, not only its vertices.
            int prev = -1;
            for (int i = 0; i < n; ++i) {
                if (!nset[(size_t)i]) continue;
                if (prev >= 0 && i - prev > 1 && (i - prev) * I.r_step <= 80.0) {
                    for (int j = prev + 1; j < i; ++j) {
                        double u = (double)(j - prev) / (double)(i - prev);
                        nh[(size_t)j] = nh[(size_t)prev] * (1.0 - u) + nh[(size_t)i] * u;
                        nset[(size_t)j] = 1;
                        nz[(size_t)j] = (nz[(size_t)prev] && nz[(size_t)i]) ? 1 : 0;
                        I.nwr_profile_link[(size_t)j] = I.nwr_profile_link[(size_t)prev];
                    }
                }
                prev = i;
            }
            int nzcount = 0, ncount = 0;
            for (int i = 0; i < n; ++i)
                if (nset[(size_t)i]) { raw[(size_t)i] = nh[(size_t)i]; ++ncount; if (nz[(size_t)i]) ++nzcount; }
            stats.nwr_profile_links = ncount;
            stats.nwr_profile_source = ncount == 0 ? 0 : (nzcount == ncount ? 1 : (nzcount > 0 ? 3 : 2));
        }
        const int win = std::max(6, (int)std::llround(90.0 / I.r_step));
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
        // Vertical curve fit at the plan sample spacing (1 m): grade and grade
        // change are continuous through every link joint and switch connector.
        fit_vertical_profile(I.R, I.r_step);
        double rmin = 1e30, rmax = -1e30;
        for (double v : I.R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
        stats.rails_min = rmin; stats.rails_max = rmax;
        if (nwr_prof) {
            // Gradient range over the route and the worst grade step at a NWR link joint.
            std::vector<double> grade((size_t)n, 0.0);
            double gmin = 1e30, gmax = -1e30;
            for (int i = 1; i < n; ++i) {
                double g = (I.R[(size_t)i] - I.R[(size_t)i - 1]) / std::max(1e-6, I.r_step) * 100.0;
                grade[(size_t)i] = g;
                gmin = std::min(gmin, g); gmax = std::max(gmax, g);
            }
            int joints = 0;
            double stepmax = 0.0;
            const int w = std::max(1, (int)std::llround(20.0 / I.r_step));
            for (int i = 1; i < n; ++i) {
                int a = I.nwr_profile_link[(size_t)i - 1], b = I.nwr_profile_link[(size_t)i];
                if (a < 0 || b < 0 || a == b) continue;
                double gb = 0, ga = 0; int cb = 0, ca = 0;
                for (int k = std::max(1, i - w); k < i; ++k) { gb += grade[(size_t)k]; ++cb; }
                for (int k = i; k < std::min(n, i + w); ++k) { ga += grade[(size_t)k]; ++ca; }
                if (cb > 0 && ca > 0) { stepmax = std::max(stepmax, std::fabs(ga / ca - gb / cb)); ++joints; }
            }
            stats.nwr_profile_joints = joints;
            stats.nwr_grad_min_pct = gmin < 1e29 ? gmin : 0.0;
            stats.nwr_grad_max_pct = gmax > -1e29 ? gmax : 0.0;
            stats.nwr_joint_step_max_pct = stepmax;
        }
        build_route_profile(I, cfg);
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
            double step = kSmoothStep;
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
    // Running side: same rule for a walked route.
    shift_route_to_running_side(I, full);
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
    I.route_step = kSmoothStep;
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
    if (!I.smooth_pass && I.route_before.empty()) I.route_before = I.route_pts;
    if (I.smooth_pass) polish_route(*this, I);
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
    const int win = std::max(6, (int)std::llround(90.0 / I.r_step));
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
    fit_vertical_profile(I.R, I.r_step);
    double rmin = 1e30, rmax = -1e30;
    for (double v : I.R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
    stats.rails_min = rmin; stats.rails_max = rmax;
    build_route_profile(I, cfg);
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

// A box with a vertex colour (sleepers: rgb tint, alpha = 1 timber, 0 concrete).
void add_tinted_box(MeshBuf &m, const Vec3 &c, Vec3 ax, Vec3 ay, Vec3 az, float hx, float hy, float hz,
                    float cr, float cg, float cb, float ca) {
    uint32_t v0 = m.vert_count();
    add_box(m, c, ax, ay, az, hx, hy, hz, 1.0f);
    for (uint32_t i = v0; i < m.vert_count(); ++i) m.add_color(cr, cg, cb, ca);
}

float stone_hash(uint32_t x);

// Per-sleeper tint (rgb): concrete is a light grey variation; timber gets a
// brown-black creosote variation, some sleepers darker and some greyer.
void sleeper_tint(double a, int ti, bool concrete, float *cr, float *cg, float *cb) {
    float h0 = stone_hash((uint32_t)(a * 131.0 + ti * 17.0));
    if (concrete) {
        float t = 0.84f + 0.16f * h0;
        *cr = t; *cg = t; *cb = t;
        return;
    }
    float h1 = stone_hash((uint32_t)(a * 977.0 + ti * 53.0 + 7.0));
    float tone = 0.74f + 0.32f * h0;
    *cr = tone * (1.00f + 0.07f * h1);
    *cg = tone * (0.95f + 0.05f * (1.0f - h1));
    *cb = tone * (0.86f + 0.12f * (1.0f - h1));
    if (h1 < 0.16f) { *cr *= 0.72f; *cg *= 0.72f; *cb *= 0.70f; }
    else if (h1 > 0.84f) { *cr *= 0.96f; *cg *= 1.00f; *cb *= 1.06f; }
}

float stone_hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return (float)(x & 0xFFFFFFu) / 16777216.0f;
}

// One angular ballast stone: 4 base corners and an off-centre peak, 4 faces,
// flat enough to sit in the ballast top or shoulder.
void add_ballast_stone(MeshBuf &m, const Vec3 &c, const Vec3 &ax, const Vec3 &az, float size,
                       float cr, float cg, float cb, uint32_t seed) {
    const Vec3 up{0, 1, 0};
    Vec3 corner[4];
    for (int i = 0; i < 4; ++i) {
        float fx = (i == 0 || i == 3) ? -1.0f : 1.0f;
        float fz = (i < 2) ? -1.0f : 1.0f;
        float vx = 0.72f + 0.55f * stone_hash(seed + (uint32_t)i * 7u);
        float vz = 0.72f + 0.55f * stone_hash(seed + (uint32_t)i * 7u + 3u);
        corner[i] = c + ax * (fx * 0.55f * size * vx) + az * (fz * 0.52f * size * vz) - up * (0.26f * size);
    }
    Vec3 apex = c + up * (0.64f * size) + ax * ((stone_hash(seed + 11u) - 0.5f) * 0.38f * size) +
                az * ((stone_hash(seed + 12u) - 0.5f) * 0.38f * size);
    // Smooth-ish outward normals keep the vertex count low.
    uint32_t idx[5];
    for (int i = 0; i < 4; ++i) {
        Vec3 n = norm3(corner[i] - c + up * (0.55f * size));
        idx[i] = m.vert_count();
        m.add_vertex(corner[i], n, 0.17f + 0.41f * stone_hash(seed + 21u + (uint32_t)i), 0.23f + 0.37f * stone_hash(seed + 31u + (uint32_t)i));
        m.add_color(cr, cg, cb, 1.0f);
    }
    idx[4] = m.vert_count();
    m.add_vertex(apex, norm3(up + (apex - c) * 0.6f), 0.53f, 0.47f);
    m.add_color(cr * 1.08f, cg * 1.08f, cb * 1.06f, 1.0f);
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        Vec3 p0 = apex, p1 = corner[i], p2 = corner[j];
        Vec3 out = norm3((p1 + p2) * 0.5f - c);
        Vec3 g = cross3(p1 - p0, p2 - p0);
        if (dot3(g, out) > 0.0f) m.add_tri(idx[4], idx[j], idx[i]);
        else m.add_tri(idx[4], idx[i], idx[j]);
    }
}

// Base plate and two rail clips under one rail on one sleeper. Low-poly: top
// and side of the plate plus a raised clip either side of the rail foot.
void add_plate_clips(MeshBuf &steel, V2 rc, V2 l2, V2 tan2, double y_plate) {
    Vec3 L{l2.x, 0, l2.z}, T{tan2.x, 0, tan2.z}, U{0, 1, 0};
    auto P = [&](double along, double across, double h) {
        return Vec3{rc.x + T.x * along + L.x * across, y_plate + h, rc.z + T.z * along + L.z * across};
    };
    const float ha = 0.17f, hs = 0.125f;
    add_quad_n(steel, P(-ha, -hs, 0), P(ha, -hs, 0), P(ha, hs, 0), P(-ha, hs, 0), U, 0, 0, 0.34f, 0.25f);
    add_quad_n(steel, P(-ha, -hs, 0), P(ha, -hs, 0), P(ha, -hs, -0.020), P(-ha, -hs, -0.020), L * -1.0, 0, 0, 0.34f, 0.02f);
    add_quad_n(steel, P(-ha, hs, 0), P(ha, hs, 0), P(ha, hs, -0.020), P(-ha, hs, -0.020), L, 0, 0, 0.34f, 0.02f);
    for (int sd = -1; sd <= 1; sd += 2) {
        double ac = sd * 0.108;
        add_quad_n(steel, P(-0.048, ac - 0.030, 0.038), P(0.048, ac - 0.030, 0.038),
                   P(0.048, ac + 0.030, 0.038), P(-0.048, ac + 0.030, 0.038), U, 0, 0, 0.096f, 0.06f);
        Vec3 out = sd > 0 ? L : L * -1.0;
        double sf = sd * 0.138;
        add_quad_n(steel, P(-0.048, sf, 0.038), P(0.048, sf, 0.038), P(0.048, sf, 0.0), P(-0.048, sf, 0.0),
                   out, 0, 0, 0.096f, 0.038f);
    }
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
            int n = std::max(1, (int)std::ceil(L / kSmoothStep));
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

// A tunnel rail profile is a straight chord between the two portal ends: the
// line keeps one continuous grade through the bore, and the ground builder
// raises the hill cover from that same rail level. The chord replaces the DEM
// profile under the hill, whose grade at a portal differs from the chord; refit
// the vertical curve so the grade and curvature stay continuous at both ends.
static void lock_tunnel_profile(World::Impl &I) {
    if (I.R.empty() || I.r_step <= 0.0) return;
    const int n = (int)I.R.size();
    bool locked = false;
    for (const owx::RailSpanInfo &sp : I.spans) {
        if (sp.kind != 1) continue;
        int i0 = (int)std::llround((sp.s0 - I.r_s0) / I.r_step);
        int i1 = (int)std::llround((sp.s1 - I.r_s0) / I.r_step);
        i0 = std::max(0, std::min(n - 1, i0));
        i1 = std::max(0, std::min(n - 1, i1));
        if (i1 <= i0) continue;
        const double y0 = I.R[(size_t)i0], y1 = I.R[(size_t)i1];
        for (int i = i0; i <= i1; ++i) {
            double u = (double)(i - i0) / (double)(i1 - i0);
            I.R[(size_t)i] = y0 + (y1 - y0) * u;
        }
        locked = true;
    }
    if (locked) fit_vertical_profile(I.R, I.r_step);
}

// Measure every tunnel span's width from the corridor tracks that actually run
// through it at the bore rail level. Two or more distinct track positions widen
// the bore so each track keeps the usual wall clearance. The width is needed
// before the ground field is built, so the hill cover spans the whole bore.
static void measure_tunnel_widths(World &W, World::Impl &I) {
    for (owx::RailSpanInfo &sp : I.spans) {
        if (sp.kind != 1 || sp.s1 - sp.s0 < 1.0) continue;
        const double len = sp.s1 - sp.s0;
        std::vector<double> cands{0.0};
        for (const Track &tr : I.tracks) {
            if (tr.pts.size() < 2) continue;
            std::vector<double> os;
            double s_lo = 1e30, s_hi = -1e30;
            for (size_t i = 0; i < tr.pts.size(); ++i) {
                const V2 p = tr.pts[i];
                double s = I.s_of_point(p);
                if (s < sp.s0 + 0.5 || s > sp.s1 - 0.5) continue;
                V2 rp, dir, lat;
                I.route_frame(s, rp, dir, lat);
                double off = dot2(p - rp, lat);
                if (std::fabs(off) > 12.0) continue;
                double y = i < tr.y.size() ? tr.y[i] : I.rail_level(s);
                if (std::fabs(y - I.rail_level(s)) > 1.6) continue;
                os.push_back(off);
                s_lo = std::min(s_lo, s);
                s_hi = std::max(s_hi, s);
            }
            if (os.size() < 2) continue;
            if (s_hi - s_lo < std::min(len * 0.5, 16.0)) continue;
            std::sort(os.begin(), os.end());
            cands.push_back(os[os.size() / 2]);
        }
        std::sort(cands.begin(), cands.end());
        double max_abs = 0.0;
        int tracks = 0;
        double last = -1e9;
        std::vector<double> distinct;
        for (double o : cands) {
            if (o - last > 0.75) {
                distinct.push_back(o);
                max_abs = std::max(max_abs, std::fabs(o));
                last = o;
                ++tracks;
            }
        }
        (void)distinct;
        sp.tracks = std::max(1, tracks);
        sp.half_w = std::max(scenery_const::kTunnelBoreHalfW, max_abs + scenery_const::kTunnelBoreHalfW);
        if (sp.half_w > 14.0) sp.half_w = 14.0;
    }
    W.spans = I.spans;
}

static void prepare_tracks(World::Impl &I, const WorldConfig &cfg) {
    const double tm0 = ow_now_ms();
    double tm_clip = 0, tm_pts = 0, tm_y = 0;
    I.tracks.clear();
    double s_lo = I.planned_route ? (I.route_s0 - 20.0) : (-cfg.back - 20.0);
    double s_hi = I.planned_route ? (I.route_end_s + 20.0) : (cfg.ahead + 20.0);
    for (int ei = 0; ei < (int)I.raw.size(); ++ei) {
        const RawEdge &re = I.raw[ei];
        // Tunnel ways stay in the track list: their rail head heights follow the
        // locked tunnel profile, the bore uses them to size itself for every
        // track that runs through, and the open-air track mesh is skipped inside
        // tunnel spans (the bore draws the track there).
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
                int n = std::max(1, (int)std::ceil(L / kSmoothStep));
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

        // NWR link curves are the real turnout geometry from the track model.
        // Their loose ends at a switch must not get a second, invented Hermite
        // curve laid alongside or over the real rails: one rail pair per line.
        const bool src_nwr = src.raw_edge >= 0 && src.raw_edge < (int)I.raw.size() &&
                             I.raw[src.raw_edge].way_id <= -2000000LL;
        if (src_nwr) continue;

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
        // resample the connector at the same 1 m step as the link tracks
        Track ct;
        ct.connector = true;
        ct.raw_edge = -1;
        ct.service = src.service;
        ct.usage = src.usage;
        double acc = 0, next_arc = kSmoothStep;
        ct.pts.push_back(cp[0]);
        for (size_t i = 0; i + 1 < cp.size(); ++i) {
            V2 a = cp[i], b = cp[i + 1];
            double len = dist2(a, b);
            if (len < 1e-6) continue;
            while (next_arc <= acc + len) {
                V2 p = a + (b - a) * ((next_arc - acc) / len);
                if (dist2(ct.pts.back(), p) > 0.05) ct.pts.push_back(p);
                next_arc += kSmoothStep;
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

    // NWR switch nodes: build the switch assembly from the NWR link geometry
    // (the three links that meet at the node). The data has no separate
    // switch-blade records, so the link curves drive the switch; the frog and
    // check rails sit where the branch link reaches gauge offset from the
    // through link. Anything that does not fit falls back to the Hermite
    // turnout above.
    if (I.nwr_used) {
        std::map<long long, std::vector<std::pair<int, int>>> ends; // node key -> (track, side 0=start 1=end)
        for (int ti = 0; ti < (int)I.tracks.size(); ++ti) {
            const Track &tr = I.tracks[ti];
            if (tr.connector || tr.raw_edge < 0 || tr.raw_edge >= (int)I.raw.size()) continue;
            if (I.raw[tr.raw_edge].way_id > 0) continue; // NWR edges have negative way ids
            if (tr.start_node < 0) ends[tr.start_node].push_back({ti, 0});
            if (tr.end_node < 0) ends[tr.end_node].push_back({ti, 1});
        }
        for (auto &kv : ends) {
            const long long node = kv.first;
            auto pit = I.nwr_node_pos.find(node);
            if (pit == I.nwr_node_pos.end()) continue;
            auto vit = I.nwr_node_valency.find(node);
            const int val = vit == I.nwr_node_valency.end() ? 0 : vit->second;
            auto &lst = kv.second;
            if (val == 3 || lst.size() == 3) W.stats.nwr_switches_found++;
            if (val == 3 && lst.size() != 3) { W.stats.nwr_switches_fallback++; continue; }
            if (lst.size() != 3) continue;
            struct Arm { int ti; bool at_start; V2 dir; };
            std::vector<Arm> arms;
            for (auto &e : lst) {
                const Track &tr = I.tracks[e.first];
                bool at_start = e.second == 0;
                V2 farp = I.track_point(tr, at_start ? std::min(tr.length, 20.0) : std::max(0.0, tr.length - 20.0));
                V2 q = at_start ? tr.pts.front() : tr.pts.back();
                V2 dir = norm2(farp - q);
                if (dir.x == 0 && dir.z == 0) dir = {1, 0};
                arms.push_back({e.first, at_start, dir});
            }
            int bi = -1;
            double bestdot = 1e9;
            for (int a = 0; a < 3; ++a)
                for (int b = a + 1; b < 3; ++b) {
                    double d = dot2(arms[a].dir, arms[b].dir);
                    if (d < bestdot) { bestdot = d; bi = 3 - a - b; }
                }
            if (bi < 0 || bestdot > -0.85) { W.stats.nwr_switches_fallback++; continue; }
            const int ia = bi == 0 ? 1 : 0;
            const Track &tb = I.tracks[arms[bi].ti];
            const Track &tt = I.tracks[arms[ia].ti];
            const double g = cfg.gauge;
            double cross_arc = -1, best_lat = 1e9;
            int through_seg = -1;
            double through_u = 0;
            for (size_t k = 1; k < tb.pts.size(); ++k) {
                double a = tb.arc[k];
                if (a > 90.0) break;
                V2 p = tb.pts[k];
                double bd = 1e30;
                int bs = -1;
                double bu = 0;
                for (size_t j = 0; j + 1 < tt.pts.size(); ++j) {
                    V2 ab = tt.pts[j + 1] - tt.pts[j];
                    double L2 = dot2(ab, ab);
                    double u = L2 > 1e-12 ? clampd(dot2(p - tt.pts[j], ab) / L2, 0.0, 1.0) : 0.0;
                    double d = dist2(p, tt.pts[j] + ab * u);
                    if (d < bd) { bd = d; bs = (int)j; bu = u; }
                }
                double dd = std::sqrt(bd);
                if (std::fabs(dd - g) < best_lat) { best_lat = std::fabs(dd - g); cross_arc = a; through_seg = bs; through_u = bu; }
                if (dd > g + 0.5) break;
            }
            if (cross_arc < 0 || best_lat > 0.6 || through_seg < 0) { W.stats.nwr_switches_fallback++; continue; }
            double by = 0;
            V2 btan;
            V2 bp = I.track_point(tb, cross_arc, &by, &btan);
            double tarc = tt.arc[through_seg] + (tt.arc[through_seg + 1] - tt.arc[through_seg]) * through_u;
            V2 tp = I.track_point(tt, tarc);
            V2 T = norm2(tt.pts[through_seg + 1] - tt.pts[through_seg]);
            V2 perp = perp2(T);
            double lat = dot2(bp - tp, perp);
            double sgn = lat >= 0 ? 1.0 : -1.0;
            V2 n = perp * sgn;
            Vec3 frog{tp.x, I.rail_level(I.s_of_point(tp)) - 0.035, tp.z};
            I.steel_boxes.push_back(BoxItem{frog, Vec3{T.x, 0, T.z}, Vec3{0, 1, 0}, Vec3{n.x, 0, n.z}, 0.85f, 0.085f, 0.17f, I.s_of_point(tp)});
            const double lat_off = -sgn * (g * 0.5 - 0.07);
            {
                double lo2 = std::max(0.0, tarc - 3.2), hi2 = std::min(tt.length, tarc + 3.2);
                if (hi2 - lo2 > 0.5) {
                    int nseg = std::max(1, (int)std::ceil((hi2 - lo2) / 2.0));
                    for (int k = 0; k < nseg; ++k) {
                        double a0 = lo2 + (hi2 - lo2) * k / nseg, a1 = lo2 + (hi2 - lo2) * (k + 1) / nseg, am = (a0 + a1) * 0.5;
                        double yy = 0;
                        V2 tan;
                        V2 mid = I.track_point(tt, am, &yy, &tan);
                        V2 l2 = perp2(tan);
                        V2 c2 = mid + l2 * lat_off;
                        I.steel_boxes.push_back(BoxItem{Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((a1 - a0) * 0.5), 0.045f, 0.035f, I.s_of_point(c2)});
                    }
                    W.stats.check_rails++;
                }
            }
            {
                double lo3 = std::max(0.0, cross_arc - 0.5), hi3 = std::min(tb.length, cross_arc + 4.5);
                if (hi3 - lo3 > 0.5) {
                    int nseg = std::max(1, (int)std::ceil((hi3 - lo3) / 2.0));
                    for (int k = 0; k < nseg; ++k) {
                        double a0 = lo3 + (hi3 - lo3) * k / nseg, a1 = lo3 + (hi3 - lo3) * (k + 1) / nseg, am = (a0 + a1) * 0.5;
                        double yy = 0;
                        V2 tan;
                        V2 mid = I.track_point(tb, am, &yy, &tan);
                        V2 l2 = perp2(tan);
                        V2 c2 = mid + l2 * lat_off;
                        I.steel_boxes.push_back(BoxItem{Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((a1 - a0) * 0.5), 0.045f, 0.035f, I.s_of_point(c2)});
                    }
                    W.stats.check_rails++;
                }
            }
            W.stats.frogs++;
            W.stats.nwr_switches_used++;
        }
    }
}

// ---------------------------------------------------------------- ground

double World::natural_height(double x, double z) const { return impl_ ? impl_->dem_ground_xy(x, z) : 0.0; }

// Natural ground rule without pads, water or roads (filtered DEM plus the
// track formation strip and 2.5 % side slope). Used by the height-rule test.

World::CurveProofResult World::curve_proof(double s0, double s1) const {
    CurveProofResult out;
    if (!impl_ || impl_->route_pts.size() < 4) return out;
    const Impl &I = *impl_;
    const double step = I.route_step;
    auto joint_angles = [&](const std::vector<V2> &pts) {
        std::vector<double> a(pts.size(), 0.0);
        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            V2 d0 = norm2(pts[i] - pts[i - 1]);
            V2 d1 = norm2(pts[i + 1] - pts[i]);
            double c = clampd(dot2(d0, d1), -1.0, 1.0);
            a[i] = std::acos(c) * 180.0 / 3.14159265358979323846;
        }
        return a;
    };
    std::vector<double> ab = joint_angles(I.route_before);
    std::vector<double> aa = joint_angles(I.route_pts);
    auto idx_of = [&](double s, size_t n) {
        int i = (int)std::llround((s - I.route_s0) / step);
        return (size_t)std::max(1, std::min((int)n - 2, i));
    };
    size_t ia0 = idx_of(s0, I.route_pts.size());
    size_t ia1 = idx_of(s1, I.route_pts.size());
    if (ia1 <= ia0 + 2) return out;
    size_t ib0 = idx_of(s0, I.route_before.size());
    size_t ib1 = idx_of(s1, I.route_before.size());
    if (ib1 <= ib0 + 2) { ib0 = 1; ib1 = I.route_before.size() > 3 ? I.route_before.size() - 2 : 1; }
    // Bend: the largest joint spike on the old chord line inside the window.
    size_t spike = ib0;
    double maxb = 0.0, maxa = 0.0;
    for (size_t i = ib0; i <= ib1 && i < ab.size(); ++i)
        if (ab[i] > maxb) { maxb = ab[i]; spike = i; }
    for (size_t i = ia0; i <= ia1 && i < aa.size(); ++i) maxa = std::max(maxa, aa[i]);
    out.max_angle_before = maxb;
    out.max_angle_after = maxa;
    // Compare a 16-joint window around the same arc length on both lines.
    const int half = 8;
    double bend_s = I.route_s0 + (double)spike * step;
    out.bend_s = bend_s;
    size_t ca = idx_of(bend_s, I.route_pts.size());
    double sum = 0.0; int cnt = 0;
    for (int k = -half; k <= half; ++k) {
        long long ib = (long long)spike + k;
        long long ia = (long long)ca + k;
        if (ib >= 1 && ib + 1 < (long long)ab.size()) out.before.push_back(ab[(size_t)ib]);
        if (ia >= 1 && ia + 1 < (long long)aa.size()) {
            out.after.push_back(aa[(size_t)ia]);
            sum += aa[(size_t)ia]; ++cnt;
        }
    }
    out.joints = cnt;
    out.mean_angle_after = cnt > 0 ? sum / (double)cnt : 0.0;
    for (double v : out.before) out.window_max_before = std::max(out.window_max_before, v);
    for (double v : out.after) out.window_max_after = std::max(out.window_max_after, v);
    // Arc length of the tightest final joint (used for the top-down frame).
    {
        double best_t = 0.0;
        size_t ti = ia0;
        for (size_t i = ia0; i <= ia1 && i < aa.size(); ++i)
            if (aa[i] > best_t) { best_t = aa[i]; ti = i; out.tight_s = I.route_s0 + (double)i * step; }
        size_t tbi = idx_of(out.tight_s, I.route_before.size());
        for (int k = -8; k <= 8; ++k) {
            long long ib2 = (long long)tbi + k, ia2 = (long long)ti + k;
            if (ib2 >= 1 && ib2 + 1 < (long long)ab.size()) out.tight_before.push_back(ab[(size_t)ib2]);
            if (ia2 >= 1 && ia2 + 1 < (long long)aa.size()) out.tight_after.push_back(aa[(size_t)ia2]);
        }
    }
    // Route centreline to nearest rail centreline: must be the same line.
    // Compare where both exist (track pieces cover back/ahead, the route has
    // a short tail beyond); bridge/tunnel spans are carried by deck or bore.
    double gs0 = s0, gs1 = s1;
    if (I.planned_route) {
        gs0 = std::max(gs0, I.route_s0 + 25.0);
        gs1 = std::min(gs1, I.route_end_s - 25.0);
    } else {
        gs0 = std::max(gs0, -cfg.back + 25.0);
        gs1 = std::min(gs1, cfg.ahead - 25.0);
    }
    for (double s = gs0; s <= gs1 + 0.01; s += 2.0) {
        bool in_span = false;
        for (const owx::RailSpanInfo &sp : I.spans)
            if (s >= sp.s0 - 4.0 && s <= sp.s1 + 4.0) { in_span = true; break; }
        if (in_span) continue;
        V2 p, d, l;
        I.route_frame(s, p, d, l);
        double gap = 1e15, f = 0;
        I.nearest_track(p.x, p.z, &gap, &f);
        if (gap < 1e14) out.max_route_track_gap = std::max(out.max_route_track_gap, gap);
    }
    // Bridge and tunnel span ends: s from the spline must match the span s.
    for (const owx::RailSpanInfo &sp : I.spans) {
        for (double sb : {sp.s0, sp.s1}) {
            if (sb < s0 || sb > s1) continue;
            V2 p, d, l;
            I.route_frame(sb, p, d, l);
            double ss = I.s_of_point(p);
            out.max_span_s_error = std::max(out.max_span_s_error, std::abs(ss - sb));
        }
    }
    // NWR link fit: worst corner at a joint and worst distance to the measured
    // NWR link points, before (raw chords) and after (drawn tracks/route).
    {
        auto seg_d = [](V2 p, V2 a, V2 b) -> double {
            V2 ab = b - a;
            double L2 = dot2(ab, ab);
            double u = L2 > 1e-12 ? clampd(dot2(p - a, ab) / L2, 0.0, 1.0) : 0.0;
            return dist2(p, a + ab * u);
        };
        auto poly_d = [&](V2 p, const std::vector<V2> &poly) -> double {
            double best = 1e30;
            for (size_t i = 0; i + 1 < poly.size(); ++i) best = std::min(best, seg_d(p, poly[i], poly[i + 1]));
            return best;
        };
        auto ang = [](V2 d0, V2 d1) -> double {
            double l0 = len2(d0), l1 = len2(d1);
            if (l0 < 1e-9 || l1 < 1e-9) return 0.0;
            return std::acos(clampd(dot2(d0, d1) / (l0 * l1), -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
        };
        auto poly_turn = [&](const std::vector<V2> &p, double &worst, int *count) -> void {
            for (size_t i = 1; i + 1 < p.size(); ++i) {
                V2 a = p[i] - p[i - 1], b = p[i + 1] - p[i];
                if (len2(a) < 0.2 || len2(b) < 0.2) continue;
                worst = std::max(worst, ang(a, b));
                if (count) ++(*count);
            }
        };
        auto node_joint = [&](const std::unordered_map<long long, std::vector<V2>> &dirs, double &worst, int *count) -> void {
            for (const auto &kv : dirs) {
                const auto &v = kv.second;
                if (v.size() < 2) continue;
                double best = 1e30;
                for (size_t a = 0; a < v.size(); ++a)
                    for (size_t b = a + 1; b < v.size(); ++b)
                        best = std::min(best, ang(V2{-v[a].x, -v[a].z}, v[b]));
                if (best < 1e29) {
                    worst = std::max(worst, best);
                    if (count) ++(*count);
                }
            }
        };
        // Route: measured points are the map plan points (NWR link points).
        if (I.route_pts.size() >= 2) {
            std::vector<V2> plan;
            for (size_t i = 0; i < cfg.route_lat.size() && i < cfg.route_lon.size(); ++i)
                plan.push_back(I.to_local(cfg.route_lat[i], cfg.route_lon[i]));
            for (const V2 &q : plan) out.nwr_route_dev_after = std::max(out.nwr_route_dev_after, poly_d(q, I.route_pts));
            for (size_t i = 1; i + 1 < plan.size(); ++i)
                out.nwr_plan_angle_before = std::max(out.nwr_plan_angle_before, ang(plan[i] - plan[i - 1], plan[i + 1] - plan[i]));
        }
        // Original NWR link geometry (measured points).
        std::unordered_map<long long, std::vector<V2>> before_ends, after_ends;
        std::vector<std::vector<V2>> orig_local(I.nwr_links.size());
        for (size_t k = 0; k < I.nwr_links.size(); ++k) {
            for (const ownwr::LatLon &lp : I.nwr_links[k].pts) orig_local[k].push_back(I.to_local(lp.lat, lp.lon));
            poly_turn(orig_local[k], out.nwr_track_angle_before, &out.nwr_track_joints_before);
            out.nwr_measured_points += (int)orig_local[k].size();
        }
        for (size_t ei = 0; ei < I.raw.size(); ++ei) {
            const RawEdge &re = I.raw[ei];
            if (re.way_id > -2000000LL) continue;
            long long kk = -re.way_id - 2000000LL;
            if (kk < 0 || kk >= (long long)orig_local.size()) continue;
            const auto &p = orig_local[(size_t)kk];
            if (p.size() < 2) continue;
            if (re.start_node) before_ends[re.start_node].push_back(norm2(p[1] - p[0]));
            if (re.end_node) before_ends[re.end_node].push_back(norm2(p[p.size() - 2] - p[p.size() - 1]));
        }
        node_joint(before_ends, out.nwr_joint_angle_before, &out.nwr_track_joints_before);
        out.nwr_track_angle_before = std::max(out.nwr_track_angle_before, out.nwr_joint_angle_before);
        // All original NWR link polylines, for nearest-point deviation.
        std::vector<const std::vector<V2> *> orig_all;
        for (const auto &o : orig_local) if (o.size() >= 2) orig_all.push_back(&o);
        // Final drawn NWR tracks, including switch connectors.
        for (const Track &tr : I.tracks) {
            if (tr.connector) {
                ++out.nwr_connectors;
                double w = 0.0;
                poly_turn(tr.pts, w, &out.nwr_track_joints_after);
                out.nwr_connector_angle_after = std::max(out.nwr_connector_angle_after, w);
                out.nwr_track_angle_after = std::max(out.nwr_track_angle_after, w);
                continue;
            }
            if (tr.raw_edge < 0 || tr.raw_edge >= (int)I.raw.size()) continue;
            if (I.raw[tr.raw_edge].way_id > -2000000LL) continue;
            poly_turn(tr.pts, out.nwr_track_angle_after, &out.nwr_track_joints_after);
            if (tr.pts.size() >= 2) {
                V2 o0 = tr.pts[0], o1 = tr.pts[1];
                for (size_t i = 1; i < tr.pts.size(); ++i)
                    if (dist2(tr.pts[i], o0) >= 1.0) { o1 = tr.pts[i]; break; }
                V2 e0 = tr.pts.back(), e1 = tr.pts[tr.pts.size() - 2];
                for (size_t i = tr.pts.size() - 1; i-- > 0;)
                    if (dist2(tr.pts[i], e0) >= 1.0) { e1 = tr.pts[i]; break; }
                if (tr.start_node) after_ends[tr.start_node].push_back(norm2(o1 - o0));
                if (tr.end_node) after_ends[tr.end_node].push_back(norm2(e1 - e0));
            }
            for (const V2 &q : tr.pts) {
                double bd = 1e30;
                for (const auto *o : orig_all) bd = std::min(bd, poly_d(q, *o));
                if (bd < 1e29) out.nwr_track_dev_after = std::max(out.nwr_track_dev_after, bd);
            }
        }
        node_joint(after_ends, out.nwr_joint_angle_after, &out.nwr_track_joints_after);
        out.nwr_track_angle_after = std::max(out.nwr_track_angle_after, out.nwr_joint_angle_after);
        // Measured NWR link points to the nearest drawn NWR track centreline.
        for (const auto &orig : orig_local) {
            for (const V2 &q : orig) {
                if (I.planned_route) {
                    double ss = I.s_of_point(q);
                    if (ss < I.route_s0 - 0.5 || ss > I.route_end_s + 0.5) continue;
                }
                double bd = 1e30;
                for (const Track &tr : I.tracks) {
                    if (tr.connector || tr.raw_edge < 0 || tr.raw_edge >= (int)I.raw.size()) continue;
                    if (I.raw[tr.raw_edge].way_id > -2000000LL) continue;
                    bd = std::min(bd, poly_d(q, tr.pts));
                }
                if (bd < 4.5) out.nwr_track_dev_after = std::max(out.nwr_track_dev_after, bd);
            }
        }
    }
    // Rail centreline (the driven track, not the route): nearest track point at
    // each 1 m route station and the turn between successive track segments.
    // A kinked joint shows as a large turn over 1 m (small curve radius).
    {
        int hint_t = -1, hint_s = -1, prev_t = -1;
        V2 prev_dir{0, 0};
        bool have_prev = false;
        for (double s = gs0; s <= gs1 + 0.01; s += 1.0) {
            V2 p, d, l;
            I.route_frame(s, p, d, l);
            double gap = 1e15, fy = 0;
            int ti = hint_t, si = hint_s;
            I.nearest_track_hint(p.x, p.z, hint_t, hint_s, &gap, &fy, &ti, &si);
            if (ti < 0 || ti >= (int)I.tracks.size() || si < 0 || si + 1 >= (int)I.tracks[(size_t)ti].pts.size() || gap > 6.0)
                continue;
            const Track &tr = I.tracks[(size_t)ti];
            V2 dir = norm2(tr.pts[(size_t)si + 1] - tr.pts[(size_t)si]);
            hint_t = ti; hint_s = si;
            out.rail_gap = std::max(out.rail_gap, gap);
            if (have_prev) {
                if (ti != prev_t) out.rail_switches++;
                else {
                    double ang = std::acos(clampd(dot2(prev_dir, dir), -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
                    out.rail_turn_sum += ang;
                    out.rail_samples++;
                    if (ang > out.rail_max_angle) { out.rail_max_angle = ang; out.rail_s = s; }
                }
            }
            prev_dir = dir; prev_t = ti; have_prev = true;
        }
        out.rail_mean_angle = out.rail_samples > 0 ? out.rail_turn_sum / (double)out.rail_samples : 0.0;
        out.rail_min_radius = out.rail_max_angle > 1e-9 ? 1.0 / (out.rail_max_angle * 3.14159265358979323846 / 180.0) : 0.0;
    }
    return out;
}

double World::ground_base(double x, double z) const {
    if (!impl_) return 0.0;
    const Impl &I = *impl_;
    double nat = I.dem_ground_xy(x, z);
    return ground_rule_point(I, cfg, x, z, nat);
}

// Check each building pad against the built terrain: sample the centroid and
// the midpoints to its outline. Pads inside the rail formation strip are
// skipped because the formation rule owns that ground.
void World::pad_check(int *out_count, double *out_worst, double *out_x, double *out_z) const {
    int count = 0;
    double worst = 0.0, wx = 0.0, wz = 0.0;
    if (impl_) {
        const Impl &I = *impl_;
        for (const BuildPad &pad : I.pads) {
            if (pad.outer.size() < 3) continue;
            V2 c = ring_centroid(pad.outer);
            // Only pads on the built ground grid can be checked or seen. Far
            // OSM buildings outside the loaded corridor are not part of it.
            if (I.ns > 1 && I.nt > 1 && (int)I.scols.size() == I.ns) {
                double ts = 0.0;
                double ss = I.s_of_point(c, &ts);
                if (ss < I.scols.front() || ss > I.scols.back() ||
                    ts < I.tcols.front() || ts > I.tcols.back()) continue;
                bool on_span = false;
                for (const owx::RailSpanInfo &sp : I.spans)
                    if (ss >= sp.s0 - 30.0 && ss <= sp.s1 + 30.0) { on_span = true; break; }
                if (on_span) continue; // bridge valley and tunnel hill rows keep their rule
            }
            bool near_track = false;
            double lo = 1e30, hi = -1e30;
            double pad_r = 0.0;
            for (const V2 &p : pad.outer) pad_r = std::max(pad_r, dist2(p, c));
            if (!I.tracks.empty()) {
                double d0 = 0, f0 = 0;
                I.nearest_track(c.x, c.z, &d0, &f0);
                if (d0 <= pad_r + cfg.flat_half + 3.5) near_track = true;
            }
            auto probe = [&](V2 p) {
                // Test the interior of the pad, at least one ground cell
                // diagonal inside the outline, away from a neighbour's walls
                // and out of any courtyard.
                if (!point_in_ring(p, pad.outer) || ring_dist(p, pad.outer) < 7.0) return;
                double h = ground_height(p.x, p.z);
                lo = std::min(lo, h); hi = std::max(hi, h);
            };
            probe(c);
            // Points 0.4 m around the centroid, and quarter points toward up
            // to eight outline vertices that stay inside a concave footprint.
            probe({c.x + 0.4, c.z}); probe({c.x - 0.4, c.z});
            probe({c.x, c.z + 0.4}); probe({c.x, c.z - 0.4});
            size_t step = std::max<size_t>(1, pad.outer.size() / 8);
            for (size_t k = 0; k < pad.outer.size(); k += step) {
                V2 p = c + (pad.outer[k] - c) * 0.5;
                probe(p);
            }
            if (near_track || lo > hi) continue;
            count++;
            if (hi - lo > worst) { worst = hi - lo; wx = c.x; wz = c.z; }
        }
    }
    *out_count = count; *out_worst = worst; *out_x = wx; *out_z = wz;
}

// A route-aligned ground cell is only usable when its four corners form a
// convex quad with the grid's orientation and normal ground spacing. Where the
// route doubles back (or turns tighter than the lateral offset), rows fan out,
// invert or stretch by hundreds of metres; such cells do not describe the
// ground under the points projected into them.
static bool ground_cell_geom_ok(const World::Impl &I, int i, int j) {
    const int nt = I.nt;
    if (i < 0 || j < 0 || i + 1 >= I.ns || j + 1 >= nt) return false;
    const size_t a = (size_t)i * nt + j, b = (size_t)(i + 1) * nt + j;
    const size_t c = (size_t)(i + 1) * nt + j + 1, d = (size_t)i * nt + j + 1;
    const double ax = I.g_wx[a], az = I.g_wz[a], bx = I.g_wx[b], bz = I.g_wz[b];
    const double cx = I.g_wx[c], cz = I.g_wz[c], dx = I.g_wx[d], dz = I.g_wz[d];
    if (!(std::isfinite(ax) && std::isfinite(az) && std::isfinite(bx) && std::isfinite(bz) &&
          std::isfinite(cx) && std::isfinite(cz) && std::isfinite(dx) && std::isfinite(dz) &&
          std::isfinite(I.gh[a]) && std::isfinite(I.gh[b]) && std::isfinite(I.gh[c]) && std::isfinite(I.gh[d])))
        return false;
    const double ds = I.scols[(size_t)i + 1] - I.scols[(size_t)i];
    const double dt = I.tcols[(size_t)j + 1] - I.tcols[(size_t)j];
    if (!(ds > 1e-6) || !(dt > 1e-6)) return false;
    auto cr = [](double x0, double z0, double x1, double z1, double x2, double z2) {
        return (x1 - x0) * (z2 - z0) - (z1 - z0) * (x2 - x0);
    };
    const double sgn = I.g_ref_sign;
    const double nominal = ds * dt;
    if (cr(ax, az, bx, bz, dx, dz) * sgn <= 0.08 * nominal) return false;
    // All four corners must turn the same way (rejects bow-ties and folds).
    if (cr(ax, az, bx, bz, cx, cz) * sgn <= 0.0) return false;
    if (cr(bx, bz, cx, cz, dx, dz) * sgn <= 0.0) return false;
    if (cr(cx, cz, dx, dz, ax, az) * sgn <= 0.0) return false;
    if (cr(dx, dz, ax, az, bx, bz) * sgn <= 0.0) return false;
    // A fold can keep a convex outline while one pair of opposite edges turns
    // round (the rows fan out with their lateral directions swapped). Require
    // both lateral edges and both longitudinal edges to point the same way.
    if ((dx - ax) * (cx - bx) + (dz - az) * (cz - bz) <= 0.0) return false;
    if ((bx - ax) * (cx - dx) + (bz - az) * (cz - dz) <= 0.0) return false;
    // Lateral edges stay at their nominal width; a stretched lateral edge is a
    // bad cell even when its corners still turn the right way.
    const double et0 = std::hypot(dx - ax, dz - az) / dt;
    const double et1 = std::hypot(cx - bx, cz - bz) / dt;
    if (et0 > 3.0 || et1 > 3.0 || et0 < 0.25 || et1 < 0.25) return false;
    return true;
}

// Height of the rendered ground mesh triangles in one valid cell, using the
// same split as ground_height: a-b-c when us >= ut, a-d-c otherwise.
static bool ground_cell_tri_y(const World::Impl &I, int i, int j, double x, double z,
                              double *out_y, double *out_margin) {
    const int nt = I.nt;
    const size_t ia = (size_t)i * nt + j, ib = (size_t)(i + 1) * nt + j;
    const size_t ic = (size_t)(i + 1) * nt + j + 1, id = (size_t)i * nt + j + 1;
    auto solve = [&](size_t p0, size_t p1, size_t p2, double &y, double &m) {
        const double x0 = I.g_wx[p0], z0 = I.g_wz[p0], h0 = I.gh[p0];
        const double x1 = I.g_wx[p1], z1 = I.g_wz[p1], h1 = I.gh[p1];
        const double x2 = I.g_wx[p2], z2 = I.g_wz[p2], h2 = I.gh[p2];
        const double den = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2);
        if (std::fabs(den) < 1e-12) return false;
        const double w0 = ((z1 - z2) * (x - x2) + (x2 - x1) * (z - z2)) / den;
        const double w1 = ((z2 - z0) * (x - x2) + (x0 - x2) * (z - z2)) / den;
        const double w2 = 1.0 - w0 - w1;
        m = std::min(w0, std::min(w1, w2));
        if (m < -1e-9) return false;
        y = w0 * h0 + w1 * h1 + w2 * h2;
        return true;
    };
    double y = 0.0, m = 0.0;
    if (solve(ia, ib, ic, y, m) || solve(ia, id, ic, y, m)) {
        *out_y = y; *out_margin = m;
        return true;
    }
    return false;
}

static double ground_rule_impl(const World::Impl &I, const WorldConfig &cfg, double x, double z);

static double ground_height_impl(const World::Impl &I, const WorldConfig &cfg, double x, double z) {
    if (I.ns > 1 && I.nt > 1 && (int)I.scols.size() == I.ns) {
        double t = 0;
        double s = I.s_of_point({x, z}, &t);
        if (s >= I.scols.front() && s <= I.scols.back() && t >= I.tcols.front() && t <= I.tcols.back()) {
            auto is = std::upper_bound(I.scols.begin(), I.scols.end(), s);
            int i = std::min(I.ns - 2, std::max(0, (int)(is - I.scols.begin()) - 1));
            double us = (s - I.scols[i]) / (I.scols[i + 1] - I.scols[i]);
            auto it = std::upper_bound(I.tcols.begin(), I.tcols.end(), t);
            int j = std::min(I.nt - 2, std::max(0, (int)(it - I.tcols.begin()) - 1));
            const bool rows_known = ((int)I.g_row_done.size() == I.ns);
            if (rows_known && (!I.g_row_done[(size_t)i] || !I.g_row_done[(size_t)i + 1]))
                return ground_rule_impl(I, cfg, x, z);
            if (ground_cell_geom_ok(I, i, j)) {
                double ut = (t - I.tcols[j]) / (I.tcols[j + 1] - I.tcols[j]);
                auto H = [&](int a, int b) { return I.gh[(size_t)a * I.nt + b]; };
                // Interpolate on the same triangles the ground mesh uses (quad split
                // along the diagonal a(i,j) - c(i+1,j+1)), so anything placed on
                // ground_height() sits exactly on the rendered terrain.
                if (us >= ut) return H(i, j) + (H(i + 1, j) - H(i, j)) * us + (H(i + 1, j + 1) - H(i + 1, j)) * ut;
                return H(i, j) + (H(i + 1, j + 1) - H(i, j + 1)) * us + (H(i, j + 1) - H(i, j)) * ut;
            }
            // The projected cell is folded or stretched. A point near a tight
            // turn can also lie under a valid neighbouring sheet (the grid rows
            // just after or before the turn overlap here); use the nearest valid
            // cell that really covers the point, else the point ground rule.
            double best_y = 0.0, best_margin = -1.0;
            int best_d = 1 << 30;
            for (int di = -12; di <= 12; ++di) {
                for (int dj = -24; dj <= 24; ++dj) {
                    if (di == 0 && dj == 0) continue;
                    const int ci = i + di, cj = j + dj;
                    if (ci < 0 || cj < 0 || ci + 1 >= I.ns || cj + 1 >= I.nt) continue;
                    if (rows_known && (!I.g_row_done[(size_t)ci] || !I.g_row_done[(size_t)ci + 1])) continue;
                    if (!ground_cell_geom_ok(I, ci, cj)) continue;
                    double cy = 0.0, cm = 0.0;
                    if (!ground_cell_tri_y(I, ci, cj, x, z, &cy, &cm)) continue;
                    const int d = std::max(std::abs(di), std::abs(dj));
                    if (d < best_d || (d == best_d && cm > best_margin)) {
                        best_d = d; best_margin = cm; best_y = cy;
                    }
                }
            }
            if (best_margin >= -1e-9) return best_y;
        }
    }
    return ground_rule_impl(I, cfg, x, z);
}

double World::ground_height(double x, double z) const {
    return ground_height_impl(*impl_, cfg, x, z);
}

static double ground_rule_impl(const World::Impl &I, const WorldConfig &cfg, double x, double z) {
    double nat = I.dem_ground_xy(x, z);
    double g = ground_rule_point(I, cfg, x, z, nat);
    double pad_y = g;
    double pw = pad_weight_at(I, x, z, nat, pad_y);
    bool feature = false;
    if (pw > 0.0) { g = g + (pad_y - g) * pw; feature = true; }
    if (pw < 1.0) {
        double gw = carve_water_at(I, x, z, g, nat);
        g = g + (gw - g) * (1.0 - pw);
    }
    if (!I.tracks.empty()) {
        double d = 0, f = 0;
        I.nearest_track(x, z, &d, &f);
        if (d <= cfg.flat_half) g = f;
        else if (!feature) {
            double rise = (d - cfg.flat_half) / cfg.side_slope;
            g = clampd(g, f - rise, f + rise);
        }
    }
    // The road bed has the last word over pad aprons and the track shoulder:
    // a street beside a pad or an embankment keeps one graded road surface,
    // so the road ribbon and the terrain mesh under it agree.
    g = carve_road_at(I, x, z, g, nat);
    return g;
}

double World::ground_rule(double x, double z) const {
    // Point rule with the same DEM filter and feature carves as the mesh.
    return ground_rule_impl(*impl_, cfg, x, z);
}

// Global terrain height field: formation strip, 1:2.5 side slopes, DEM blend.
// Runs once per world; the mesh is emitted per tile from these arrays so the
// rows shared by two tiles (and their normals) are the same numbers.
static void setup_ground_grid(World::Impl &I, const WorldConfig &cfg) {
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
            if (t >= fine_half - 1e-9) step = std::min(step * 1.3, 4.0);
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
    I.gh.assign((size_t)I.ns * I.nt, 0.0);
    I.gn.assign((size_t)I.ns * I.nt, 0.0);
    I.g_land.assign((size_t)I.ns * I.nt * 4, 0.0f);
    I.g_row_done.assign((size_t)I.ns, 0);
    I.g_land_done.assign((size_t)I.ns, 0);
    // Fold-guard reference sign from the grid centre (same for every tile).
    // Computed from the route frame so it does not depend on row order.
    auto cpt = [&](int i, int j, double &x, double &z) {
        V2 rp, dir, lat;
        I.route_frame(I.scols[(size_t)i], rp, dir, lat);
        x = rp.x + lat.x * I.tcols[(size_t)j];
        z = rp.z + lat.z * I.tcols[(size_t)j];
    };
    int ci = std::min(I.ns - 2, I.ns / 2), cj = std::min(I.nt - 2, I.nt / 2);
    ci = std::max(0, ci); cj = std::max(0, cj);
    double x00, z00, x10, z10, x01, z01;
    cpt(ci, cj, x00, z00); cpt(ci + 1, cj, x10, z10); cpt(ci, cj + 1, x01, z01);
    I.g_ref_sign = ((x10 - x00) * (z01 - z00) - (z10 - z00) * (x01 - x00)) >= 0 ? 1.0 : -1.0;
}

// One ground grid row i: lateral profile, DEM blend, track formation, spans,
// building pads, water and road carving. Rows are independent, so a range
// of rows can be computed (or recomputed) without touching the rest.
static void compute_ground_row(World::Impl &I, const WorldConfig &cfg, int i, double &lcut, double &lfill) {
    std::vector<double> &wx = I.g_wx, &wz = I.g_wz;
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
    // row owns this slice: wx/wz/gn/gh
        double s = I.scols[i];
        V2 rp, dir, lat;
        I.route_frame(s, rp, dir, lat);
        const owx::RailSpanInfo *tun = span_at(s, 1);
        const owx::RailSpanInfo *brg = span_at(s, 0);
        if (tun || brg) {
            double cover = tun ? I.rail_level(s) + scenery_const::tunnelCover(tun->half_w)
                               : I.rail_level(s) + scenery_const::kTunnelCover;
            double cover_half = tun ? scenery_const::tunnelCoverHalf(tun->half_w) : scenery_const::kTunnelCoverHalfW;
            double cap = I.rail_level(s) - scenery_const::kDeckTopDrop - scenery_const::kDeckThick - 0.35;
            for (int j = 0; j < I.nt; ++j) {
                double t = I.tcols[j];
                double x = rp.x + lat.x * t, z = rp.z + lat.z * t;
                size_t id = (size_t)i * I.nt + j;
                wx[id] = x; wz[id] = z;
                double nat = I.dem_ground_xy(x, z);
                I.gn[id] = nat;
                drow[j] = 0; frow[j] = 0; flat[j] = 1;
                if (tun) {
                    // Rust tunnel rule: raise the ground to the bore apex plus roof cover
                    // over the bore width, then blend back to the natural hillside.
                    double capc = std::max(nat, cover);
                    double d = std::fabs(t);
                    if (d <= cover_half) {
                        row[j] = capc;
                    } else {
                        double u = std::min(1.0, (d - cover_half) / scenery_const::kTunnelCoverBlend);
                        double sm = u * u * (3.0 - 2.0 * u);
                        row[j] = capc + (nat - capc) * sm;
                    }
                    // A road on the hillside beside the tunnel keeps its graded
                    // bed, so its ribbon sits on the rendered mesh with a steady
                    // grade instead of climbing raw hillside cells.
                    row[j] = carve_road_at(I, x, z, row[j], nat);
                } else {
                    // Bridge valley stays raw, but water beds are still carved
                    // under the deck so a river or lake does not bury under
                    // the uncarved valley floor. The deck underside cap is
                    // kept to the bridge footprint, so the hillsides beside
                    // the bridge keep their natural shape.
                    double natf = I.dem_ground_xy(x, z);
                    double deck_half = (brg->half_w > 0.0 ? brg->half_w : scenery_const::kDeckHalfW) + 2.0;
                    if (std::fabs(t) <= deck_half) {
                        double g = carve_water_at(I, x, z, std::min(nat, cap), natf);
                        row[j] = std::min(g, cap);
                    } else {
                        row[j] = carve_water_at(I, x, z, nat, natf);
                    }
                    // A road on the valley side or under the bridge keeps its
                    // graded bed, so its ribbon sits on the rendered mesh with
                    // a steady grade instead of climbing raw hillside cells.
                    row[j] = carve_road_at(I, x, z, row[j], natf);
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
        int hint_t = -1, hint_s = -1;
        for (int j = 0; j < I.nt; ++j) {
            double t = I.tcols[j];
            double x = rp.x + lat.x * t, z = rp.z + lat.z * t;
            size_t id = (size_t)i * I.nt + j;
            wx[id] = x; wz[id] = z;
            double nat = I.dem_ground_xy(x, z);
            I.gn[id] = nat;
            double d = 0, f = 0;
            I.nearest_track_hint(x, z, hint_t, hint_s, &d, &f, &hint_t, &hint_s);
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
        // Apply building pads, water beds and road beds, then keep the track
        // formation and 2.5 % side-slope rules as the last word.
        for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            double x = wx[id], z = wz[id];
            double nat = I.gn[id];
            double g = row[j];
            if (!flat[j]) {
                bool feature = false;
                double pad_y = g;
                double pw = pad_weight_at(I, x, z, nat, pad_y);
                if (pw > 0.0) { g = g + (pad_y - g) * pw; feature = true; }
                if (pw < 1.0) {
                    // Fade water carving out under the pad rim, so a shore
                    // that meets a raised pad blends over its apron.
                    double gw = carve_water_at(I, x, z, g, nat);
                    g = g + (gw - g) * (1.0 - pw);
                }
                // A building pad keeps its own level; other ground near the
                // line still keeps the 2.5 % side-slope rule.
                if (!feature) {
                    double rise = (drow[j] - cfg.flat_half) / cfg.side_slope;
                    g = clampd(g, frow[j] - rise, frow[j] + rise);
                }
                // The road bed has the last word over pad aprons and the
                // track shoulder: a street beside a pad or an embankment
                // keeps one graded road surface, so the road ribbon and the
                // terrain mesh under it agree.
                g = carve_road_at(I, x, z, g, nat);
            } else {
                g = frow[j]; // flat formation under the track is always kept
            }
            row[j] = g;
        }
        for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            double nat = I.gn[id];
            I.gh[id] = row[j];
            lcut = std::max(lcut, nat - row[j]);
            lfill = std::max(lfill, row[j] - nat);
        }
}

// Land cover weights of one ground row (uses gh rows i-1..i+1).
static void compute_land_row(World::Impl &I, int i) {
    std::vector<double> &wx = I.g_wx, &wz = I.g_wz;
    int hint_t = -1, hint_s = -1;
    for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            double x = wx[id], z = wz[id];
            float w[4] = {0.94f, 0.06f, 0.0f, 0.0f};
            auto it = I.land_cells.find(grid_key((int)std::floor(x / 128.0), (int)std::floor(z / 128.0)));
            if (it != I.land_cells.end()) {
                V2 p{x, z};
                for (int ai : it->second) {
                    const LandArea &a = I.land_areas[(size_t)ai];
                    if (x < a.x0 || x > a.x1 || z < a.z0 || z > a.z1) continue;
                    if (!point_in_area(p, a.outer, a.holes)) continue;
                    for (int k = 0; k < 4; ++k) w[k] = a.w[k];
                }
            }
            // Shoreline: damp soil/gravel mix near still water.
            auto wt = I.water_cells.find(grid_key((int)std::floor(x / 64.0), (int)std::floor(z / 64.0)));
            if (wt != I.water_cells.end()) {
                V2 p{x, z};
                float shore = 0.0f;
                for (int wi : wt->second) {
                    const WaterBed &wb = I.water_beds[(size_t)wi];
                    if (wb.flowing) continue;
                    if (x < wb.x0 - 6.0 || x > wb.x1 + 6.0 || z < wb.z0 - 6.0 || z > wb.z1 + 6.0) continue;
                    if (point_in_area(p, wb.outer, wb.holes)) { shore = 1.0f; break; }
                    double dmin = ring_dist(p, wb.outer);
                    if (dmin < 6.0) shore = std::max(shore, (float)(1.0 - dmin / 6.0));
                }
                if (shore > 0.001f) {
                    float k = shore * 0.80f;
                    w[0] = w[0] * (1.0f - k);
                    w[1] = w[1] * (1.0f - k);
                    w[2] = w[2] * (1.0f - k) + 0.42f * k;
                    w[3] = w[3] * (1.0f - k);
                }
            }
            // Lineside shoulder: trackbed soil and gravel near the ballast.
            if (!I.tracks.empty()) {
                double d = 0, f = 0;
                I.nearest_track_hint(x, z, hint_t, hint_s, &d, &f, &hint_t, &hint_s);
                double sh = clampd(1.0 - ((d - 2.2) / 3.2), 0.0, 1.0);
                if (sh > 0.001) {
                    float k = (float)(sh * 0.85);
                    w[0] = w[0] * (1.0f - k) + 0.12f * k;
                    w[1] = w[1] * (1.0f - k);
                    w[2] = w[2] * (1.0f - k) + 0.28f * k;
                    w[3] = w[3] * (1.0f - k);
                }
            }
            // Slope pushes weight to rock (about 31 to 42 degrees).
            int ia = std::max(0, i - 1), ib = std::min(I.ns - 1, i + 1);
            int ja = std::max(0, j - 1), jb = std::min(I.nt - 1, j + 1);
            size_t ida = (size_t)ia * I.nt + j, idb = (size_t)ib * I.nt + j;
            size_t idj = (size_t)i * I.nt + ja, idk = (size_t)i * I.nt + jb;
            double ds = std::max(1e-4, std::sqrt((wx[idb] - wx[ida]) * (wx[idb] - wx[ida]) + (wz[idb] - wz[ida]) * (wz[idb] - wz[ida])));
            double dt = std::max(1e-4, std::sqrt((wx[idk] - wx[idj]) * (wx[idk] - wx[idj]) + (wz[idk] - wz[idj]) * (wz[idk] - wz[idj])));
            double gx = (I.gh[idb] - I.gh[ida]) / ds;
            double gz = (I.gh[idk] - I.gh[idj]) / dt;
            double slope = std::sqrt(gx * gx + gz * gz);
            double rock = clampd((slope - 0.55) / 0.45, 0.0, 1.0);
            if (rock > 0.0) {
                float k = (float)(1.0 - rock * 0.92);
                for (int q = 0; q < 4; ++q) w[q] *= k;
                w[3] += (float)(rock * 0.92);
            }
            float sum = w[0] + w[1] + w[2] + w[3];
            if (sum > 0.999f) {
                float f = 0.999f / sum;
                for (int q = 0; q < 4; ++q) w[q] *= f;
            }
            for (int q = 0; q < 4; ++q) I.g_land[id * 4 + (size_t)q] = w[q];
    }
}

// Compute any missing ground rows in [i0-1, i1+1] and land rows in
// [i0-1, i1+1]. Accumulates cut/fill into stats. Caller holds row_mu_.
static void ensure_ground_rows(World::Impl &I, const WorldConfig &cfg, int i0, int i1, WorldStats *stats) {
    if (I.ns < 2 || I.nt < 2 || (int)I.g_row_done.size() != I.ns) return;
    int a = std::max(0, i0 - 1), b = std::min(I.ns - 1, i1 + 1);
    bool any = false;
    for (int i = a; i <= b; ++i) if (!I.g_row_done[(size_t)i]) { any = true; break; }
    if (any) {
        double cut = 0.0, fill = 0.0;
        int n = b - a + 1;
        unsigned hw = std::thread::hardware_concurrency();
        int nth = (int)std::min(4u, std::max(1u, hw));
        if (n < 160) nth = 1;
        if (nth <= 1) {
            for (int i = a; i <= b; ++i) {
                if (I.g_row_done[(size_t)i]) continue;
                double c = 0, f = 0;
                compute_ground_row(I, cfg, i, c, f);
                I.g_row_done[(size_t)i] = 1;
                cut = std::max(cut, c); fill = std::max(fill, f);
            }
        } else {
            std::vector<double> cts((size_t)nth, 0.0), fts((size_t)nth, 0.0);
            std::vector<std::thread> threads;
            for (int t = 0; t < nth; ++t) {
                int r0 = a + (int)((long long)n * t / nth), r1 = a + (int)((long long)n * (t + 1) / nth);
                threads.emplace_back([&, t, r0, r1]() {
                    for (int i = r0; i < r1; ++i) {
                        if (I.g_row_done[(size_t)i]) continue;
                        double c = 0, f = 0;
                        compute_ground_row(I, cfg, i, c, f);
                        I.g_row_done[(size_t)i] = 1;
                        cts[(size_t)t] = std::max(cts[(size_t)t], c);
                        fts[(size_t)t] = std::max(fts[(size_t)t], f);
                    }
                });
            }
            for (std::thread &th : threads) th.join();
            for (int t = 0; t < nth; ++t) {
                cut = std::max(cut, cts[(size_t)t]);
                fill = std::max(fill, fts[(size_t)t]);
            }
        }
        if (stats) { stats->cut_max = std::max(stats->cut_max, cut); stats->fill_max = std::max(stats->fill_max, fill); }
    }
    {
        int n = b - a + 1;
        unsigned hw = std::thread::hardware_concurrency();
        int nth = (int)std::min(4u, std::max(1u, hw));
        if (n < 160) nth = 1;
        if (nth <= 1) {
            for (int i = a; i <= b; ++i) {
                if (I.g_land_done[(size_t)i]) continue;
                compute_land_row(I, i);
                I.g_land_done[(size_t)i] = 1;
            }
        } else {
            std::vector<std::thread> threads;
            for (int t = 0; t < nth; ++t) {
                int r0 = a + (int)((long long)n * t / nth), r1 = a + (int)((long long)n * (t + 1) / nth);
                threads.emplace_back([&, r0, r1]() {
                    for (int i = r0; i < r1; ++i) {
                        if (I.g_land_done[(size_t)i]) continue;
                        compute_land_row(I, i);
                        I.g_land_done[(size_t)i] = 1;
                    }
                });
            }
            for (std::thread &th : threads) th.join();
        }
    }
}

// Global terrain height field: formation strip, 1:2.5 side slopes, DEM blend.
// Runs once per world; the mesh is emitted per tile from these arrays so the
// rows shared by two tiles (and their normals) are the same numbers.
static void build_ground_field_impl(World::Impl &I, const WorldConfig &cfg, WorldStats &stats) {
    grade_building_pads(I, cfg);
    setup_ground_grid(I, cfg);
    ensure_ground_rows(I, cfg, 0, I.ns - 1, &stats);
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
    // Fold guard: where a route-aligned lateral row folds over itself or fans
    // out into long stretched sheets, skip the bad quads. Use the same cell
    // check as ground_height() so sampling and the rendered mesh agree.
    auto quad_ok = [&](int i, int j) {
        return ground_cell_geom_ok(I, i, j);
    };
    // Tunnel portals: the thin quad between the two portal columns is left open
    // across the mouth (|t| <= 4.6 m); the stone headwall closes it from outside.
    auto portal_open = [&](int i, int j) {
        for (const owx::RailSpanInfo &sp : I.spans) {
            if (sp.kind != 1) continue;
            double open_half = scenery_const::tunnelOpeningHalf(sp.half_w);
            if (I.tcols[j] < -open_half - 1e-6 || I.tcols[j + 1] > open_half + 1e-6) continue;
            // The cliff from the cutting up to the hill cover is the thin grid
            // quad that contains the portal plane. A uniform grid column can
            // sit exactly on the portal s and split that quad in two, so match
            // any thin quad that covers the plane, not only one spanning it.
            for (double e : {sp.s0, sp.s1})
                if (I.scols[i + 1] - I.scols[i] < 0.25 &&
                    I.scols[i] <= e + 0.06 && I.scols[i + 1] >= e - 0.06) return true;
        }
        return false;
    };

    const bool has_land = I.g_land.size() == (size_t)I.ns * nt * 4;
    auto add_land = [&](MeshBuf &m, size_t id) {
        if (has_land)
            m.add_color(I.g_land[id * 4], I.g_land[id * 4 + 1], I.g_land[id * 4 + 2], I.g_land[id * 4 + 3]);
        else
            m.add_color(0.94f, 0.06f, 0.0f, 0.0f);
    };
    // World-space fill grid for gaps left by folded route-grid cells. The
    // route-aligned grid folds over itself on tight curves and station turns;
    // valid quads are kept as they are and only uncovered corridor cells are
    // filled from the same ground lookup, so roads and scenery still sit on
    // the rendered ground. Streamed tiles only (the global debug mesh skips it).
    const double fb_cell = 2.5;
    bool have_fb = false;
    double fb_minx = 0.0, fb_minz = 0.0;
    int fb_nx = 0, fb_nz = 0;
    std::vector<unsigned char> fb_cov;
    if (st_out == nullptr && i1 > i0) {
        double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
        for (int i = i0; i <= i1; ++i) {
            for (int j = 0; j < nt; ++j) {
                const size_t id = (size_t)i * nt + j;
                x0 = std::min(x0, wx[id]); x1 = std::max(x1, wx[id]);
                z0 = std::min(z0, wz[id]); z1 = std::max(z1, wz[id]);
            }
        }
        if (x1 > x0 && z1 > z0) {
            fb_minx = x0 - fb_cell; fb_minz = z0 - fb_cell;
            fb_nx = (int)std::ceil((x1 - x0 + 2.0 * fb_cell) / fb_cell) + 1;
            fb_nz = (int)std::ceil((z1 - z0 + 2.0 * fb_cell) / fb_cell) + 1;
            const double cells = (double)fb_nx * (double)fb_nz;
            if (cells > 0.0 && cells <= 4.0e6) {
                fb_cov.assign((size_t)fb_nx * (size_t)fb_nz, 0);
                have_fb = true;
            }
        }
    }
    auto fb_mark_tri = [&](double ax, double az, double bx, double bz, double cx, double cz) {
        if (!have_fb) return;
        const double mnx = std::min(ax, std::min(bx, cx)), mxx = std::max(ax, std::max(bx, cx));
        const double mnz = std::min(az, std::min(bz, cz)), mxz = std::max(az, std::max(bz, cz));
        int cx0 = std::max(0, (int)std::floor((mnx - fb_minx) / fb_cell - 0.5));
        int cx1 = std::min(fb_nx - 1, (int)std::ceil((mxx - fb_minx) / fb_cell - 0.5));
        int cz0 = std::max(0, (int)std::floor((mnz - fb_minz) / fb_cell - 0.5));
        int cz1 = std::min(fb_nz - 1, (int)std::ceil((mxz - fb_minz) / fb_cell - 0.5));
        for (int cz2 = cz0; cz2 <= cz1; ++cz2) {
            const double pz = fb_minz + ((double)cz2 + 0.5) * fb_cell;
            for (int cx2 = cx0; cx2 <= cx1; ++cx2) {
                const double px = fb_minx + ((double)cx2 + 0.5) * fb_cell;
                const double d0 = (bx - ax) * (pz - az) - (bz - az) * (px - ax);
                const double d1 = (cx - bx) * (pz - bz) - (cz - bz) * (px - bx);
                const double d2 = (ax - cx) * (pz - cz) - (az - cz) * (px - cx);
                const bool pos = d0 >= 0.0 && d1 >= 0.0 && d2 >= 0.0;
                const bool neg = d0 <= 0.0 && d1 <= 0.0 && d2 <= 0.0;
                if (pos || neg) fb_cov[(size_t)cz2 * (size_t)fb_nx + (size_t)cx2] = 1;
            }
        }
    };
    // top surface
    std::vector<uint32_t> top_id((size_t)nr * nt);
    for (int i = i0; i <= i1; ++i) {
        for (int j = 0; j < nt; ++j) {
            size_t id = (size_t)i * nt + j;
            Vec3 n = normal_at(i, j);
            top_id[(size_t)(i - i0) * nt + j] = g.vert_count();
            g.add_vertex(V3(wx[id], gh[id], wz[id]), n, (float)(wx[id] / 7.0), (float)(wz[id] / 7.0));
            add_land(g, id);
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
            if (!quad_ok(i, j)) { ++skipped; continue; }
            if (portal_open(i, j)) continue;              // open tunnel mouth
            size_t la = (size_t)(i - i0) * nt + j, lb = (size_t)(i + 1 - i0) * nt + j,
                   lc = (size_t)(i + 1 - i0) * nt + j + 1, ld = (size_t)(i - i0) * nt + j + 1;
            uint32_t a = top_id[la], b = top_id[lb], c = top_id[lc], d = top_id[ld];
            // Godot front faces wind clockwise: a,b,c,d is up-facing for this grid orientation.
            g.add_tri(a, c, b);
            g.add_tri(a, d, c);
            if (have_fb) {
                const size_t ia = (size_t)i * nt + j, ib = (size_t)(i + 1) * nt + j;
                const size_t ic = (size_t)(i + 1) * nt + j + 1, idp = (size_t)i * nt + j + 1;
                fb_mark_tri(wx[ia], wz[ia], wx[ic], wz[ic], wx[ib], wz[ib]);
                fb_mark_tri(wx[ia], wz[ia], wx[idp], wz[idp], wx[ic], wz[ic]);
            }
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
    if (st_out == nullptr && skipped > 0 && have_fb) {
        std::vector<double> fh((size_t)(fb_nx + 1) * (size_t)(fb_nz + 1), NAN);
        auto node_h = [&](int cx, int cz) -> double {
            const double x = fb_minx + (double)cx * fb_cell, z = fb_minz + (double)cz * fb_cell;
            if (cx < 0 || cz < 0 || cx > fb_nx || cz > fb_nz) return ground_rule_impl(I, cfg, x, z);
            double &v = fh[(size_t)cx * (size_t)(fb_nz + 1) + (size_t)cz];
            if (std::isnan(v)) v = ground_rule_impl(I, cfg, x, z);
            return v;
        };
        std::vector<int> vid((size_t)(fb_nx + 1) * (size_t)(fb_nz + 1), -1);
        auto add_fb_vert = [&](int cx, int cz) -> uint32_t {
            int &vi = vid[(size_t)cx * (size_t)(fb_nz + 1) + (size_t)cz];
            if (vi >= 0) return (uint32_t)vi;
            const double x = fb_minx + (double)cx * fb_cell, z = fb_minz + (double)cz * fb_cell;
            const double h = node_h(cx, cz);
            const double gx = (node_h(cx + 1, cz) - node_h(cx - 1, cz)) / (2.0 * fb_cell);
            const double gz = (node_h(cx, cz + 1) - node_h(cx, cz - 1)) / (2.0 * fb_cell);
            const Vec3 n = norm3(Vec3{-gx, 1.0, -gz});
            vi = (int)g.vert_count();
            g.add_vertex(V3(x, h - 0.02, z), n, (float)(x / 7.0), (float)(z / 7.0));
            float w[4] = {0.94f, 0.06f, 0.0f, 0.0f};
            auto it = I.land_cells.find(grid_key((int)std::floor(x / 128.0), (int)std::floor(z / 128.0)));
            if (it != I.land_cells.end()) {
                V2 p{x, z};
                for (int ai : it->second) {
                    const LandArea &a = I.land_areas[(size_t)ai];
                    if (x < a.x0 || x > a.x1 || z < a.z0 || z > a.z1) continue;
                    if (!point_in_area(p, a.outer, a.holes)) continue;
                    for (int k = 0; k < 4; ++k) w[k] = a.w[k];
                }
            }
            g.add_color(w[0], w[1], w[2], w[3]);
            return (uint32_t)vi;
        };
        const bool last_tile = (i1 >= I.ns - 1);
        for (int cz = 0; cz < fb_nz; ++cz) {
            const double z0 = fb_minz + (double)cz * fb_cell, zs = z0 + fb_cell;
            for (int cx = 0; cx < fb_nx; ++cx) {
                if (fb_cov[(size_t)cz * (size_t)fb_nx + (size_t)cx]) continue;
                const double px = fb_minx + ((double)cx + 0.5) * fb_cell;
                const double pz = fb_minz + ((double)cz + 0.5) * fb_cell;
                double tproj = 0.0;
                const double sproj = I.s_of_point({px, pz}, &tproj);
                if (sproj < I.scols[(size_t)i0] || (last_tile ? sproj > I.scols.back() : sproj >= I.scols[(size_t)i1])) continue;
                if (tproj < I.tcols.front() || tproj > I.tcols.back()) continue;
                const double x0 = fb_minx + (double)cx * fb_cell;
                // Same corner order and winding as the route-grid top triangles.
                const uint32_t a = add_fb_vert(cx + 1, cz + 1), b = add_fb_vert(cx + 1, cz);
                const uint32_t c = add_fb_vert(cx, cz), d = add_fb_vert(cx, cz + 1);
                g.add_tri(a, c, b);
                g.add_tri(a, d, c);
            }
        }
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
            // Never let the terrain underside slice through a tunnel bore: under
            // the bore footprint the shell goes below the tunnel floor.
            double ss = I.scols[i], tt = I.tcols[j];
            for (const owx::RailSpanInfo &sp : I.spans) {
                if (sp.kind != 1 || ss < sp.s0 || ss > sp.s1) continue;
                if (std::fabs(tt) <= scenery_const::tunnelHalf(sp.half_w) + 1.0) {
                    gb = std::min(gb, I.rail_level(ss) - scenery_const::kTunnelFloorDrop - 1.5);
                }
                break;
            }
            shell.add_vertex(V3(wx[id], gb, wz[id]), Vec3{0, -1, 0}, (float)(wx[id] / 20.0), (float)(wz[id] / 20.0));
            add_land(shell, id);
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
        add_land(shell, ida);
        shell.add_vertex(topb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, 0);
        add_land(shell, idb);
        shell.add_vertex(botb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, vlen / 7.0f);
        add_land(shell, idb);
        shell.add_vertex(bota, n, 0, vlen / 7.0f);
        add_land(shell, ida);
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
    double top_drop = 0.25; // ballast top below rail top (clear of sleeper top)
    double g = cfg.gauge;
    double rh = cfg.rail_height;

    // simple 12-point rail profile: (lateral offset, height above rail top)
    static const double prof[12][2] = {
        {-0.075, -0.175}, {0.075, -0.175}, {0.075, -0.14}, {0.018, -0.115}, {0.018, -0.05}, {0.038, -0.035},
        {0.038, 0.0}, {-0.038, 0.0}, {-0.038, -0.035}, {-0.018, -0.05}, {-0.018, -0.115}, {-0.075, -0.14}};
    double scale_h = cfg.rail_height / 0.17;

    int ti = 0;
    for (const Track &tr : I.tracks) {
        ++ti;
        if (tr.pts.size() < 2) continue;
        stats.track_len += tr.length;
        if (tr.connector) stats.connector_edges++; else stats.track_edges++;
        double eps = 0.006 * (ti % 5);  // tiny per-track lift so overlapping ballast never z-fights at a join

        // ---- ballast prism: clear crown (raised centre), shoulder break and slope
        {
            const double crown = 0.060;
            std::vector<uint32_t> bl(tr.pts.size()), tl(tr.pts.size()), tc(tr.pts.size()), trr(tr.pts.size()), br(tr.pts.size());
            for (size_t i = 0; i < tr.pts.size(); ++i) {
                V2 p = tr.pts[i];
                V2 tan = norm2((i + 1 < tr.pts.size() ? tr.pts[i + 1] : tr.pts[i]) - (i > 0 ? tr.pts[i - 1] : tr.pts[i]));
                V2 l = perp2(tan);
                double y = tr.y[i] + eps;
                double yt = y - top_drop, yb = y - cfg.ballast_depth;
                V2 pl = p + l * (-hb), pr = p + l * hb;
                uint32_t b0 = ballast.vert_count();
                bl[i] = b0; tl[i] = b0 + 1; tc[i] = b0 + 2; trr[i] = b0 + 3; br[i] = b0 + 4;
                float v = (float)(tr.arc[i] / 3.0);
                ballast.add_vertex(V3(pl.x, yb, pl.z), norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43)), 0.0f, v);
                ballast.add_vertex(V3(p.x - l.x * ht, yt, p.z - l.z * ht), norm3(V3(-l.x * 0.30, 1.0, -l.z * 0.30)), 0.18f, v);
                ballast.add_vertex(V3(p.x, yt + crown, p.z), up, 0.5f, v);
                ballast.add_vertex(V3(p.x + l.x * ht, yt, p.z + l.z * ht), norm3(V3(l.x * 0.30, 1.0, l.z * 0.30)), 0.82f, v);
                ballast.add_vertex(V3(pr.x, yb, pr.z), norm3(V3(l.x * 0.43, 0.75, l.z * 0.43)), 1.0f, v);
                for (int q = 0; q < 5; ++q) ballast.add_color(0.0f, 0.0f, 0.0f, 0.0f);
            }
            for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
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
                Vec3 nlt = norm3(V3(-l.x * 0.30, 1.0, -l.z * 0.30));
                Vec3 nrt = norm3(V3(l.x * 0.30, 1.0, l.z * 0.30));
                emit(bl[i], bl[i + 1], tl[i + 1], tl[i], nl);
                emit(tl[i], tl[i + 1], tc[i + 1], tc[i], nlt);
                emit(tc[i], tc[i + 1], trr[i + 1], trr[i], nrt);
                emit(trr[i], trr[i + 1], br[i + 1], br[i], nr);
            }
            // end caps
            for (int side = 0; side < 2; ++side) {
                size_t i = side ? tr.pts.size() - 1 : 0;
                V2 p = tr.pts[i];
                V2 tan = side ? norm2(tr.pts[i] - tr.pts[i - 1]) : norm2(tr.pts[0] - tr.pts[1]);
                Vec3 n{tan.x, 0, tan.z};
                auto P3 = [&](uint32_t k) { return V3(ballast.pos[k * 3], ballast.pos[k * 3 + 1], ballast.pos[k * 3 + 2]); };
                auto tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
                    Vec3 pa = P3(ia), pb = P3(ib), pc = P3(ic);
                    if (dot3(cross3(pb - pa, pc - pa), n) > 0) ballast.add_tri(ia, ib, ic);
                    else ballast.add_tri(ia, ic, ib);
                };
                tri(bl[i], tl[i], tc[i]);
                tri(bl[i], tc[i], trr[i]);
                tri(bl[i], trr[i], br[i]);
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
                bool concrete = (ti % 3) != 0;
                float sr = 0, sg = 0, sb = 0;
                sleeper_tint(a, ti, concrete, &sr, &sg, &sb);
                add_tinted_box(sleepers, c, Vec3{l.x, 0, l.z}, up, Vec3{tan.x, 0, tan.z},
                               (float)(cfg.sleeper_len * 0.5), 0.08f, 0.13f, sr, sg, sb, concrete ? 0.0f : 1.0f);
                for (int side = 0; side < 2; ++side) {
                    V2 rc = p + l * (side ? g * 0.5 : -g * 0.5);
                    add_plate_clips(steel, rc, l, tan, y - rh + eps + 0.020);
                }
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
                    // One vertex pair per profile edge, with that edge's face normal:
                    // the flat head top gets a true up normal (polished running
                    // surface), the head sides, web and foot get rust-side normals.
                    for (int e = 0; e < 12; ++e) {
                        Vec3 ne = norm3(Vec3{en[e].x * l.x, en[e].y, en[e].x * l.z});
                        for (int q = 0; q < 2; ++q) {
                            int vi = (e + q) % 12;
                            double a = prof[vi][0], b = prof[vi][1] * scale_h;
                            Vec3 pos{rc.x + l.x * a, y + b, rc.z + l.z * a};
                            // U = height in the rail profile: 0 at the foot bottom, 1 at the rail top.
                            float hfrac = (float)((b + 0.175 * scale_h) / (0.175 * scale_h));
                            rails.add_vertex(pos, ne, hfrac, v);
                        }
                    }
                }
                for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
                    V2 tan = norm2(tr.pts[i + 1] - tr.pts[i]);
                    V2 l = perp2(tan);
                    for (int e = 0; e < 12; ++e) {
                        uint32_t a = base[i] + e * 2, b = base[i] + e * 2 + 1;
                        uint32_t c = base[i + 1] + e * 2 + 1, d = base[i + 1] + e * 2;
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

std::vector<float> World::route_speed_profile() const {
    return impl_ ? impl_->route_speed_kmh : std::vector<float>();
}
std::vector<float> World::route_grade_profile() const {
    return impl_ ? impl_->route_grade_pct : std::vector<float>();
}
std::string World::speed_report_text() const { return impl_ ? impl_->speed_report : std::string(); }
std::string World::gradient_report_text() const { return impl_ ? impl_->gradient_report : std::string(); }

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

void World::reset() {
    shutdown_data_thread();
    delete stream_;
    stream_ = nullptr;
    delete impl_;
    impl_ = nullptr;
}

World::~World() {
    shutdown_data_thread();
    delete stream_;
    stream_ = nullptr;
    delete impl_;
    impl_ = nullptr;
}

// ---------------------------------------------------------------- lineside

static void make_lineside_input(World &W, World::Impl &I, const WorldConfig &c,
                               const std::string &osm_text, owx::Input &in) {
    in = owx::Input();
    in.osm_json = osm_text;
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
    in.ground_fn = [&W, &I](double lat, double lon) {
        V2 p = I.to_local(lat, lon);
        return W.ground_height(p.x, p.z);
    };
    in.natural_fn = [&W, &I](double lat, double lon) {
        V2 p = I.to_local(lat, lon);
        return W.natural_height(p.x, p.z);
    };
    // Rail spans (world s -> DrivenLine s) and the placement window (inside the built ground).
    for (const owx::RailSpanInfo &sp : I.spans) {
        owx::RailSpanInfo info;
        info.kind = sp.kind;
        info.s0 = sp.s0 - I.route_s0;
        info.s1 = sp.s1 - I.route_s0;
        info.tracks = sp.tracks;
        info.half_w = sp.half_w;
        in.spans.push_back(info);
    }
    {
        double gs0 = I.scols.empty() ? I.g_s0 : I.scols.front();
        double gs1 = I.scols.empty() ? I.g_s0 + (I.ns - 1) * I.g_ds : I.scols.back();
        in.place_s_min = (gs0 + 1.0) - I.route_s0;
        in.place_s_max = (gs1 - 1.0) - I.route_s0;
        in.place_t_max = c.ground_half - 5.0;
    }
    in.running_side = I.run_side;
    in.replace_stations = c.station_replace;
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
    in.build_scenery = false;
    in.running_side = I.run_side;
}

void World::build_lineside() {
    Impl &I = *impl_;
    const WorldConfig &c = this->cfg;
    std::string path = c.cache_dir + "/osm_" + c.area + ".json";
    std::string text;
    if (!read_text_file(path, text)) {
        lineside_note = "no OSM cache file at " + path;
        std::fprintf(stderr, "[ow] lineside: OSM cache file %s is missing or cannot be read; lineside scenery skipped\n", path.c_str());
        return;
    }
    if (text.size() < 64) {
        lineside_note = "OSM cache file is empty";
        std::fprintf(stderr, "[ow] lineside: OSM cache file %s is empty or cut short; lineside scenery skipped\n", path.c_str());
        return;
    }
    owx::Input in;
    make_lineside_input(*this, I, c, text, in);
    // Streamed world: the scenery is built per tile from the scenery state (see
    // scenery_open() below), not as one whole-corridor mesh here.
    in.build_scenery = (stream_ == nullptr);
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
        in.station_excl = out.station_excl;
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
    s_lamp_marks = std::move(out.lamp_marks);
    s_building = std::move(out.s_building);
    s_signal = std::move(out.s_signal);
    s_tree = std::move(out.s_tree);
    s_bush = std::move(out.s_bush);
    s_barrier = std::move(out.s_barrier);
    s_water = std::move(out.s_water);
    s_road = std::move(out.s_road);
    s_structure = std::move(out.s_structure);
    s_tunnel = std::move(out.s_tunnel);
    s_mesh_tris = {(int)s_building.tri_count(), (int)s_signal.tri_count(), (int)s_tree.tri_count(),
                   (int)s_bush.tri_count(), (int)s_barrier.tri_count(), (int)s_water.tri_count(),
                   (int)s_road.tri_count(), (int)s_structure.tri_count(), (int)s_tunnel.tri_count()};
    s_mesh_tris[2] = (int)std::llround(out.tree_tris);  // trees are instanced, counted by budget
    s_mesh_tris[3] = (int)std::llround(out.bush_tris);  // bushes are instanced too
    grass_tris = out.grass_tris;
    scenery_stats = std::move(out.scenery_stats);
    road_surface_verts = out.road_surface_verts;
    road_off_ground = out.road_off_ground;
    road_off_02 = out.road_off_02;
    road_ground_tol = out.road_ground_tol;
    road_worst_height_err = out.road_worst_height_err;
    road_worst_gap = out.road_worst_gap;
    road_worst_height_x = out.road_worst_height_x;
    road_worst_height_z = out.road_worst_height_z;
    road_worst_height_s = out.road_worst_height_s;
    road_worst_grade = out.road_worst_grade;
    road_worst_grade_change = out.road_worst_grade_change;
    road_worst_grade_x = out.road_worst_grade_x;
    road_worst_grade_z = out.road_worst_grade_z;
    road_worst_grade_s = out.road_worst_grade_s;
    road_worst_step = out.road_worst_step;
    road_worst_step_x = out.road_worst_step_x;
    road_worst_step_z = out.road_worst_step_z;
    road_worst_step_s = out.road_worst_step_s;
    s_signal_marks = std::move(out.signal_marks);
    s_building_marks = std::move(out.building_marks);
    scenery_tris = out.scenery_tris;
    rail_bridges = out.rail_bridges;
    rail_tunnels = out.rail_tunnels;
    tunnel_portals = out.tunnel_portals;
    boards = std::move(out.boards);
    cross_list = std::move(out.cross_list);
    station_list = std::move(out.station_list);
    start_platform = out.start_platform;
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
    if (c.lazy_data && !c.rail_osm_file.empty()) path = c.rail_osm_file;
    std::string text;
    if (!read_text_file(path, text)) {
        std::fprintf(stderr, "[ow] rail structures: OSM file %s is missing or cannot be read; bridge/tunnel spans skipped\n", path.c_str());
        return;
    }
    if (text.size() < 64) {
        std::fprintf(stderr, "[ow] rail structures: OSM file %s is empty or cut short; bridge/tunnel spans skipped\n", path.c_str());
        return;
    }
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

// Plain words for the log and the Content report: one row for each data type
// (route, other rails, terrain, stations, signals, lineside) shows its source
// for the active map source mode.
static std::string make_source_report(const WorldStats &st, const WorldConfig &cfg, bool nwr_used, std::string &nwr_note) {
    std::string mode = cfg.map_source == "nwr" ? "NWR only" : (cfg.map_source == "osm" ? "OSM only" : "All sources");
    const std::string cnt = std::to_string(st.stations) + " stations, " + std::to_string(st.platforms) + " platforms on this world";
    const std::string osm_terrain = "Copernicus DEM ground + OpenStreetMap land cover, water, buildings and roads";
    const std::string osm_stations = "OpenStreetMap stations and platforms (" + cnt + ")";
    const std::string osm_signals = "OpenStreetMap signal nodes and signal boxes";
    const std::string osm_lineside = "OpenStreetMap platforms, buildings, roads, paths, bridges, tunnels and lineside scenery";
    std::string route_src, other_src, terrain_src, stations_src, signals_src, lineside_src;
    if (cfg.map_source == "osm") {
        route_src = "OpenStreetMap rail (NWR is off)";
        other_src = "OpenStreetMap rail";
        terrain_src = osm_terrain;
        stations_src = osm_stations;
        signals_src = osm_signals;
        lineside_src = osm_lineside;
    } else if (cfg.map_source == "nwr") {
        if (nwr_used) {
            route_src = "NWR Track Model link geometry" + std::string(st.nwr_profile_links > 0 ? " (vertical profile from NWR/DEM along the links)" : "");
            other_src = "NWR links only (" + std::to_string(st.nwr_links_loaded) + " in the corridor window); OpenStreetMap rail is off";
        } else {
            route_src = "none (NWR only, no links loaded)";
            other_src = "none";
        }
        terrain_src = "Copernicus DEM only; OpenStreetMap land cover and water are off";
        stations_src = "OpenStreetMap stations and platforms (" + cnt + "), matched to the NWR route";
        signals_src = osm_signals;
        lineside_src = osm_lineside;
    } else if (nwr_used) {
        route_src = "NWR Track Model link geometry" + std::string(st.nwr_profile_links > 0 ? " (vertical profile from NWR/DEM along the links)" : "");
        other_src = "NWR links first (" + std::to_string(st.nwr_links_loaded) + " in the corridor window); OpenStreetMap rail only for gaps outside 30 m of NWR (" + std::to_string(st.nwr_links_dropped_osm) + " OSM edges dropped as duplicates); OS Open Zoomstack has no rail layer in this build";
        terrain_src = osm_terrain;
        stations_src = osm_stations;
        signals_src = osm_signals;
        lineside_src = osm_lineside;
    } else {
        route_src = "OpenStreetMap rail (NWR not used: " + std::string(cfg.nwr_zip.empty() ? "no zip chosen" : "index open failed") + ")";
        other_src = "OpenStreetMap rail";
        terrain_src = osm_terrain;
        stations_src = osm_stations;
        signals_src = osm_signals;
        lineside_src = osm_lineside;
    }
    std::string prof;
    if (st.nwr_profile_source == 1) prof = "NWR link heights";
    else if (st.nwr_profile_source == 2) prof = "DEM sampled along each NWR link + 90 m smoothing";
    else if (st.nwr_profile_source == 3) prof = "NWR link heights where present, DEM elsewhere";
    char buf[1600];
    std::snprintf(buf, sizeof(buf),
                  "Map source: %s.\nRoute: %s.\nOther rails: %s.\nTerrain: %s.\nStations: %s.\nSignals: %s.\nLineside: %s.\nNWR profile: %s; links on route=%d, gradient range %.2f%%..%.2f%%, joints=%d, worst step at a joint=%.3f%%; NWR switch nodes found=%d used=%d fallback=%d",
                  mode.c_str(), route_src.c_str(), other_src.c_str(), terrain_src.c_str(), stations_src.c_str(), signals_src.c_str(), lineside_src.c_str(),
                  prof.empty() ? "none (OpenStreetMap/DEM)" : prof.c_str(), st.nwr_profile_links, st.nwr_grad_min_pct, st.nwr_grad_max_pct,
                  st.nwr_profile_joints, st.nwr_joint_step_max_pct, st.nwr_switches_found, st.nwr_switches_used, st.nwr_switches_fallback);
    std::string rep = buf;
    {
        const bool left = st.running_side < 0;
        char rbuf[200];
        std::snprintf(rbuf, sizeof(rbuf), "\nRunning side: %s-hand running (country %s; lateral shift onto the running line up to %.2f m).",
                      left ? "left" : "right", st.running_country.empty() ? "unknown" : st.running_country.c_str(), st.running_shift_max);
        rep += rbuf;
    }
    if (!nwr_note.empty()) {
        rep += "\n";
        rep += nwr_note;
    }
    if (st.nwr_switches_found > 0) {
        rep += "\nTurnouts: NWR nodes with switch geometry (3 links) drive the switch assemblies; the Track Model has no separate switch-blade records, so the link curves are the switch geometry and the Hermite turnout remains the fallback.";
    } else if (nwr_used) {
        rep += "\nTurnouts: no NWR switch nodes in this corridor window; turnouts stay as the Hermite fallback.";
    }
    return rep;
}

bool World::load_and_build(const WorldConfig &c) {
    cfg = c;
    delete impl_;
    impl_ = new Impl();
    impl_->cfg = &cfg;
    if (!load_data()) { if (error.empty()) error = "data load failed"; return false; }
    // First pass on the OSM chord centreline (kept as the before curve), then
    // fit the smooth spline and build the final route and tracks from it.
    build_route();
    if (!error.empty()) return false;
    if (!impl_->smooth_pass) {
        smooth_raw_edges(*impl_);
        impl_->smooth_pass = true;
        error.clear();
        build_route();
        if (!error.empty()) return false;
    }
    stats.running_side = impl_->run_side;
    stats.running_country = impl_->run_country;
    stats.running_shift_max = impl_->run_shift_max;
    stats.running_samples = impl_->run_samples;
    stats.running_parallel_left = impl_->run_par_left;
    stats.running_parallel_right = impl_->run_par_right;
    stats.running_parallel_none = impl_->run_par_none;
    ensure_ground_raster(*impl_, cfg);
    load_rail_spans(*this, *impl_, cfg);
    lock_tunnel_profile(*impl_);
    {
        double rmin = 1e30, rmax = -1e30;
        for (double v : impl_->R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
        stats.rails_min = rmin; stats.rails_max = rmax;
    }
    prepare_tracks(*impl_, cfg);
    polish_tracks(*impl_);
    build_junctions(*this, *impl_, cfg);
    measure_tunnel_widths(*this, *impl_);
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
    source_report = make_source_report(stats, cfg, impl_->nwr_used, impl_->nwr_note);
    nwr_note = impl_->nwr_note;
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
    // Lazy route data tiles: one lineside/scenery state per applied OSM tile.
    struct DataChunk {
        int index = -1;
        int k0 = 0, k1 = -1;
        double s0 = 0, s1 = 0;
        owx::SceneryState *scenery = nullptr;
    };
    std::vector<DataChunk> chunks;
    ~StreamData() {
        for (DataChunk &ch : chunks) if (ch.scenery) owx::scenery_close(ch.scenery);
        chunks.clear();
    }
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
                                   &s_structure, &s_tunnel})
        n += (int)((m->pos.size() + m->nrm.size() + m->col.size() + m->idx.size()) * 4);
    n += (int)((s_trees.size() + s_bushes.size() + s_grass.size()) * sizeof(owx::TreeInstance));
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
    const double top_drop = 0.25;
    const double g = cfg.gauge;
    const double rh = cfg.rail_height;
    static const double prof[12][2] = {
        {-0.075, -0.175}, {0.075, -0.175}, {0.075, -0.14}, {0.018, -0.115}, {0.018, -0.05}, {0.038, -0.035},
        {0.038, 0.0}, {-0.038, 0.0}, {-0.038, -0.035}, {-0.018, -0.05}, {-0.018, -0.115}, {-0.075, -0.14}};
    const double scale_h = cfg.rail_height / 0.17;
    const double eps = 0.006 * (ti % 5);  // per-track ballast lift (same as build_track)
    const size_t cnt = b - a + 1;
    if (cnt < 2) return;

    // ---- ballast prism
    {
        const double crown = 0.060;
        std::vector<uint32_t> bl(cnt), tl(cnt), tc(cnt), trr(cnt), br(cnt);
        for (size_t k = 0; k < cnt; ++k) {
            const TSample &smp = sm[a + k];
            V2 l = perp2(smp.tan);
            double y = smp.y + eps;
            double yt = y - top_drop, yb = y - cfg.ballast_depth;
            V2 pl = smp.p + l * (-hb), pr = smp.p + l * hb;
            uint32_t b0 = ballast.vert_count();
            bl[k] = b0; tl[k] = b0 + 1; tc[k] = b0 + 2; trr[k] = b0 + 3; br[k] = b0 + 4;
            float v = (float)(smp.arc / 3.0);
            ballast.add_vertex(V3(pl.x, yb, pl.z), norm3(V3(-l.x * 0.43, 0.75, -l.z * 0.43)), 0.0f, v);
            ballast.add_vertex(V3(smp.p.x - l.x * ht, yt, smp.p.z - l.z * ht), norm3(V3(-l.x * 0.30, 1.0, -l.z * 0.30)), 0.18f, v);
            ballast.add_vertex(V3(smp.p.x, yt + crown, smp.p.z), up, 0.5f, v);
            ballast.add_vertex(V3(smp.p.x + l.x * ht, yt, smp.p.z + l.z * ht), norm3(V3(l.x * 0.30, 1.0, l.z * 0.30)), 0.82f, v);
            ballast.add_vertex(V3(pr.x, yb, pr.z), norm3(V3(l.x * 0.43, 0.75, l.z * 0.43)), 1.0f, v);
            for (int q = 0; q < 5; ++q) ballast.add_color(0.0f, 0.0f, 0.0f, 0.0f);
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
            Vec3 nlt = norm3(V3(-l.x * 0.30, 1.0, -l.z * 0.30));
            Vec3 nrt = norm3(V3(l.x * 0.30, 1.0, l.z * 0.30));
            emit(bl[k], bl[k + 1], tl[k + 1], tl[k], nl);
            emit(tl[k], tl[k + 1], tc[k + 1], tc[k], nlt);
            emit(tc[k], tc[k + 1], trr[k + 1], trr[k], nrt);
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
            auto tri = [&](uint32_t ia, uint32_t ib, uint32_t ic) {
                Vec3 pa = P3(ia), pb = P3(ib), pc = P3(ic);
                if (dot3(cross3(pb - pa, pc - pa), n) > 0) ballast.add_tri(ia, ib, ic);
                else ballast.add_tri(ia, ic, ib);
            };
            tri(bl[k], tl[k], tc[k]);
            tri(bl[k], tc[k], trr[k]);
            tri(bl[k], trr[k], br[k]);
        }
        // Individual ballast stones on the top and shoulders (3 per 0.5 m).
        {
            const double slope = (cfg.ballast_depth - top_drop) / std::max(1e-6, hb - ht);
            size_t seg = a;
            double arc0 = std::ceil((sm[a].arc + 1e-6) / 0.5) * 0.5;
            for (double arc = arc0; arc < sm[b].arc - 0.05; arc += 0.5) {
                while (seg + 1 < b && sm[seg + 1].arc < arc) ++seg;
                if (seg + 1 > b) break;
                double span = sm[seg + 1].arc - sm[seg].arc;
                double u = span > 1e-9 ? clampd((arc - sm[seg].arc) / span, 0.0, 1.0) : 0.0;
                V2 p = sm[seg].p + (sm[seg + 1].p - sm[seg].p) * u;
                V2 tan = norm2(sm[seg + 1].p - sm[seg].p);
                V2 l = perp2(tan);
                double y = sm[seg].y + (sm[seg + 1].y - sm[seg].y) * u + eps;
                double yt = y - top_drop;
                for (int j = 0; j < 8; ++j) {
                    uint32_t seed = (uint32_t)((uint32_t)ti * 7919u + (uint32_t)(long long)(arc * 10.0) * 131u + (uint32_t)j * 37u);
                    float r1 = stone_hash(seed), r2 = stone_hash(seed + 1u), r3 = stone_hash(seed + 2u);
                    double lat, sy;
                    if (j < 5) {
                        lat = ((double)r1 * 2.0 - 1.0) * ht * 0.92;
                        if (std::fabs(lat) < 0.20) lat += lat < 0.0 ? -0.28 : 0.28;
                        sy = yt + crown * (1.0 - std::min(1.0, std::fabs(lat) / std::max(ht, 0.1)));
                    } else {
                        int sgn = (j < 7) ? -1 : 1;
                        double off = ht + 0.06 + (double)r2 * std::max(0.05, hb - ht - 0.14);
                        lat = sgn * off;
                        sy = yt - (off - ht) * slope;
                    }
                    double size = 0.030 + 0.042 * (double)r3;
                    Vec3 c{p.x + l.x * lat, sy + size * 0.14, p.z + l.z * lat};
                    Vec3 ax{l.x, 0, l.z}, az{tan.x, 0, tan.z};
                    // Packed granite / basalt chips: cool neutral greys, lighter and darker faces.
                    float gst = 0.170f + 0.140f * r2 + 0.012f * (float)(ti % 3);
                    if (r1 > 0.58f) gst += 0.070f;
                    float cr = gst * (0.97f + 0.05f * r1);
                    float cg = gst * (0.97f + 0.04f * r3);
                    float cb = gst * (0.96f + 0.05f * r2);
                    // Oil and dirt down the four foot (between the rails), fading to the shoulders.
                    double fo = std::fabs(lat);
                    double f4 = fo <= 0.55 ? 1.0 : (fo >= 1.55 ? 0.0 : 1.0 - (fo - 0.55));
                    f4 = f4 * f4 * (3.0 - 2.0 * f4);
                    float oilm = (float)(f4 * (0.50 + 0.50 * r2));
                    cr *= 1.0f - 0.52f * oilm;
                    cg *= 1.0f - 0.55f * oilm;
                    cb *= 1.0f - 0.54f * oilm;
                    add_ballast_stone(ballast, c, ax, az, (float)size, cr, cg, cb, seed);
                }
            }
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
                // One vertex pair per profile edge, with that edge's face normal:
                // the flat head top gets a true up normal (polished running
                // surface), the head sides, web and foot get rust-side normals.
                for (int e = 0; e < 12; ++e) {
                    Vec3 ne = norm3(Vec3{en[e].x * l.x, en[e].y, en[e].x * l.z});
                    for (int q = 0; q < 2; ++q) {
                        int vi = (e + q) % 12;
                        double pa = prof[vi][0], pb = prof[vi][1] * scale_h;
                        Vec3 pos{rc.x + l.x * pa, smp.y + pb, rc.z + l.z * pa};
                        // U = height in the rail profile: 0 at the foot bottom, 1 at the rail top.
                        float hfrac = (float)((pb + 0.175 * scale_h) / (0.175 * scale_h));
                        rails.add_vertex(pos, ne, hfrac, v);
                    }
                }
            }
            for (size_t k = 0; k + 1 < cnt; ++k) {
                V2 tan = norm2(sm[a + k + 1].p - sm[a + k].p);
                V2 l = perp2(tan);
                for (int e = 0; e < 12; ++e) {
                    uint32_t va = base[k] + e * 2, vb = base[k] + e * 2 + 1;
                    uint32_t vc = base[k + 1] + e * 2 + 1, vd = base[k + 1] + e * 2;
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
            double ss_arc = track_s_at_arc(tr, a, &y, &p, &tan);
            bool in_tun = false;
            for (const owx::RailSpanInfo &sp : I.spans)
                if (sp.kind == 1 && ss_arc > sp.s0 + 0.05 && ss_arc < sp.s1 - 0.05) in_tun = true;
            if (in_tun) continue;  // the tunnel bore carries the sleepers
            V2 l = perp2(tan);
            Vec3 c{p.x, y - cfg.rail_height - 0.08 + eps, p.z};
            int ti = sr.track + 1;
            bool concrete = (ti % 3) != 0;
            float sr = 0, sg = 0, sb = 0;
            sleeper_tint(a, ti, concrete, &sr, &sg, &sb);
            add_tinted_box(out.sleepers, c, Vec3{l.x, 0, l.z}, Vec3{0, 1, 0}, Vec3{tan.x, 0, tan.z},
                           (float)(cfg.sleeper_len * 0.5), 0.08f, 0.13f, sr, sg, sb, concrete ? 0.0f : 1.0f);
            for (int side = 0; side < 2; ++side) {
                V2 rc = p + l * (side ? cfg.gauge * 0.5 : -cfg.gauge * 0.5);
                add_plate_clips(out.steel, rc, l, tan, y - cfg.rail_height + eps + 0.020);
            }
        }
    }
    for (int bi : S.steel_by_tile[(size_t)k]) {
        const BoxItem &b = I.steel_boxes[(size_t)bi];
        bool in_tun = false;
        for (const owx::RailSpanInfo &sp : I.spans)
            if (sp.kind == 1 && b.s > sp.s0 + 0.1 && b.s < sp.s1 - 0.1) in_tun = true;
        if (in_tun) continue;
        add_box(out.steel, b.c, b.ax, b.ay, b.az, b.hx, b.hy, b.hz, 1.0f);
    }
    for (int bi : S.buffer_by_tile[(size_t)k]) {
        const BoxItem &b = I.buffer_boxes[(size_t)bi];
        bool in_tun = false;
        for (const owx::RailSpanInfo &sp : I.spans)
            if (sp.kind == 1 && b.s > sp.s0 + 0.1 && b.s < sp.s1 - 0.1) in_tun = true;
        if (in_tun) continue;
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
        // Segments inside a tunnel bore are left to the tunnel bore mesh: the
        // open-air track stops at the portal face on every track.
        auto in_tunnel_seg = [&](double s) {
            for (const owx::RailSpanInfo &sp : I.spans)
                if (sp.kind == 1 && s > sp.s0 + 0.02 && s < sp.s1 - 0.02) return true;
            return false;
        };
        size_t a = 0;
        while (a + 1 < smp.size()) {
            double mid = 0.5 * (smp[a].s + smp[a + 1].s);
            int t = tile_of_s_impl(I, mid);
            bool tun = in_tunnel_seg(mid);
            size_t b = a + 1;
            while (b + 1 < smp.size()) {
                double mid2 = 0.5 * (smp[b].s + smp[b + 1].s);
                if (tile_of_s_impl(I, mid2) != t || in_tunnel_seg(mid2) != tun) break;
                ++b;
            }
            if (!tun && t >= 0 && t < nt)
                S.track_runs[(size_t)t].push_back({ti0, (int)a, (int)b, a == 0, b + 1 == smp.size()});
            a = b;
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
        }
        for (int d = 0; d < 4; ++d) {
            if ((size_t)vi * 4 + 4 <= src.col.size()) dst.col.push_back(src.col[(size_t)vi * 4 + d]);
            else dst.col.push_back((size_t)vi * 3 + d < src.col.size() && d < 3 ? src.col[(size_t)vi * 3 + d] : (d < 3 ? 0.6f : 1.0f));
        }
    }
    dst.idx.push_back(base);
    dst.idx.push_back(base + 1);
    dst.idx.push_back(base + 2);
}

void World::apply_osm_tile_file(int index, const std::string &path, double lat0, double lon0,
                                double lat1, double lon1) {
    std::unique_lock<std::shared_mutex> dk(data_mu_);
    if (!impl_ || !stream_ || !cfg.lazy_data) return;
    Impl &I = *impl_;
    const WorldConfig &c = cfg;
    if (I.osm_tiles_done.count(index)) return;
    std::string text;
    if (!read_text_file(path, text)) return;
    JValue root;
    {
        JParser parser(text);
        if (!parser.parse(root)) return;
    }
    const JValue *els = root.get("elements");
    if (!els || els->type != JValue::Arr) return;
    // Route stretch this tile owns: tile range k0..k1 from its route bounds.
    double sA = I.g_s0, sB = I.g_s0;
    if (!I.route_pts.empty()) {
        V2 p0 = I.to_local(lat0, lon0), p1 = I.to_local(lat1, lon1);
        sA = I.s_of_point(p0);
        sB = I.s_of_point(p1);
    }
    if (index == 0 || sA <= I.g_s0 + 1.0) sA = I.g_s0;
    double tile_end_s = I.g_s0 + (double)I.tile_n * I.tile_len_m;
    if (sB > tile_end_s - 0.01) sB = tile_end_s;
    int k0 = tile_of_s_impl(I, std::max(sA, I.g_s0));
    int k1 = tile_of_s_impl(I, std::max(sA, std::min(sB - 0.02, tile_end_s - 0.02)));
    if (k1 < k0) k1 = k0;
    const double coreA = I.g_s0 + (double)k0 * I.tile_len_m;
    const double coreB = (k1 + 1 >= I.tile_n) ? 1e12 : I.g_s0 + (double)(k1 + 1) * I.tile_len_m;

    const bool tm_on = std::getenv("OW_TIMING") != nullptr;
    const double tm0 = tm_on ? ow_now_ms() : 0.0;
    // 1. Ground features (OSM land cover, water, road beds, building pads).
    apply_ground_features(I, c, *els, stats, false);
    const double tg1 = tm_on ? ow_now_ms() : 0.0;
    grade_building_pads(I, c);
    const double tm1 = tm_on ? ow_now_ms() : 0.0;

    // 2. Ground rows and land cover of this stretch (and a margin so tiles on
    //    the boundary pick up features near the seam).
    double margin = c.ground_half + 60.0;
    double rowA = coreA - margin;
    double rowB = (k1 + 1 >= I.tile_n) ? (I.g_s0 + (double)(I.ns - 1) * I.g_ds) : (coreB + margin);
    int ia = (int)(std::lower_bound(I.scols.begin(), I.scols.end(), rowA) - I.scols.begin());
    int ib = (int)(std::upper_bound(I.scols.begin(), I.scols.end(), rowB) - I.scols.begin()) - 1;
    ia = std::max(0, std::min(I.ns - 1, ia));
    ib = std::max(ia, std::min(I.ns - 1, ib));
    {
        std::lock_guard<std::mutex> rk(row_mu_);
        int ma = std::max(0, ia - 2), mb = std::min(I.ns - 1, ib + 2);
        for (int i = ma; i <= mb; ++i) {
            I.g_row_done[(size_t)i] = 0;
            I.g_land_done[(size_t)i] = 0;
        }
        ensure_ground_rows(I, c, std::max(0, ia - 1), std::min(I.ns - 1, ib + 1), &stats);
    }

    const double tm2 = tm_on ? ow_now_ms() : 0.0;
    // 3. Lineside and scenery for this tile's OSM. Keep only corridor tracks
    // near this tile: the whole route has hundreds of tracks and building a
    // carrier line for each one on every tile is slow and wasteful.
    owx::Input in;
    make_lineside_input(*this, I, c, text, in);
    {
        const double pad = 0.03;
        const double midlat = 0.5 * (lat0 + lat1);
        const double pad_lon = pad / std::max(0.25, std::cos(midlat * 3.141592653589793 / 180.0));
        const double s_lo = std::min(lat0, lat1) - pad, s_hi = std::max(lat0, lat1) + pad;
        const double w_lo = std::min(lon0, lon1) - pad_lon, w_hi = std::max(lon0, lon1) + pad_lon;
        std::vector<owx::CorridorRail> near;
        near.reserve(8);
        for (owx::CorridorRail &r : in.rails) {
            bool hit = false;
            for (size_t ri = 0; ri < r.lat.size() && ri < r.lon.size(); ++ri) {
                if (r.lat[ri] >= s_lo && r.lat[ri] <= s_hi && r.lon[ri] >= w_lo && r.lon[ri] <= w_hi) {
                    hit = true;
                    break;
                }
            }
            if (hit) near.push_back(std::move(r));
        }
        in.rails = std::move(near);
    }
    owx::Output out;
    bool lok = owx::build(in, out);
    if (lok) {
        in.cross_excl = out.scen_excl;
        in.platform_quads = out.scen_plat_quads;
        in.station_excl = out.station_excl;
    } else if (lineside_note.empty()) {
        lineside_note = out.error.empty() ? "lineside build failed" : out.error;
    }
    // The scenery chunk is registered even when the lineside build found no
    // rail ways, roads or platforms in this reply: its buildings, trees, water,
    // barriers and structures still belong to this stretch, and the tiles need
    // that chunk to build or reload them.
    const double sc0 = ow_now_ms();
    owx::SceneryState *sc = owx::scenery_open(in);
    if (tm_on)
        std::fprintf(stderr, "[ow_timing] tile_data index=%d tile=%d..%d rows=%d..%d ground_feat=%.0f grade=%.0f rows=%.0f lineside=%.0f scenery_open=%.0f ms\n",
                     index, k0, k1, ia, ib, tg1 - tm0, tm1 - tg1, tm2 - tm1, sc0 - tm2, ow_now_ms() - sc0);
    if (lok || sc) {
        StreamData::DataChunk cd;
        cd.index = index; cd.k0 = k0; cd.k1 = k1; cd.s0 = coreA; cd.s1 = coreB; cd.scenery = sc;
        stream_->chunks.push_back(cd);
    }
    if (lok) {
        // Partition only the triangles of tiles this tile owns, so overlapping
        // OSM replies of neighbouring tiles never draw a feature twice.
        const owx::MeshData *srcs[8] = {&out.road, &out.ramp, &out.deck, &out.platform,
                                        &out.safety, &out.board, &out.bridge, &out.subway};
        for (int m = 0; m < 8; ++m) {
            const owx::MeshData &src = *srcs[m];
            for (size_t t = 0; t + 2 < src.idx.size(); t += 3) {
                uint32_t iax = src.idx[t], ibx = src.idx[t + 1], icx = src.idx[t + 2];
                if ((size_t)(iax * 3 + 2) >= src.pos.size() || (size_t)(ibx * 3 + 2) >= src.pos.size() ||
                    (size_t)(icx * 3 + 2) >= src.pos.size()) continue;
                double cx = (src.pos[iax * 3] + src.pos[ibx * 3] + src.pos[icx * 3]) / 3.0;
                double cz = (src.pos[iax * 3 + 2] + src.pos[ibx * 3 + 2] + src.pos[icx * 3 + 2]) / 3.0;
                double ss = I.s_of_point({cx, cz});
                int k = tile_of_s_impl(I, ss);
                if (k < k0 || k > k1) continue;
                append_tri(stream_->lineside[(size_t)k][(size_t)m], src, iax, ibx, icx);
            }
        }
        for (const owx::Board &b : out.boards) {
            double ss = I.s_of_point({b.x, b.z});
            int k = tile_of_s_impl(I, ss);
            if (k < k0 || k > k1) continue;
            boards.push_back(b);
            stream_->board_tile.push_back(k);
        }
        for (const owx::CrossInfo &ci : out.cross_list) {
            double ss = I.s_of_point({ci.x, ci.z});
            if (ss < coreA || ss >= coreB) continue;
            cross_list.push_back(ci);
            stats.crossings++;
            stats.crossing_tracks_sum += ci.tracks;
            stats.crossing_tracks_max = std::max(stats.crossing_tracks_max, ci.tracks);
            if (ci.joined) stats.crossings_joined++;
            stats.worst_flush = std::max(stats.worst_flush, ci.flush);
            stats.worst_ramp_grade = std::max(stats.worst_ramp_grade, ci.ramp_grade);
        }
        for (const owx::StationInfo &si : out.station_list) {
            double ss = I.s_of_point({si.x, si.z});
            if (ss < coreA || ss >= coreB) continue;
            station_list.push_back(si);
            stats.stations++;
            stats.platforms += si.platforms;
        }
        if (k0 == 0 && out.start_platform.found && !start_platform.found) start_platform = out.start_platform;
        stats.footbridges += out.footbridges;
        stats.subways += out.subways;
        s_lamp_marks.insert(s_lamp_marks.end(), out.lamp_marks.begin(), out.lamp_marks.end());
        stats.lineside_tris += (double)(out.road.tri_count() + out.ramp.tri_count() + out.deck.tri_count() +
                                       out.platform.tri_count() + out.safety.tri_count() + out.board.tri_count() +
                                       out.bridge.tri_count() + out.subway.tri_count());
        stats.station_boards = (int)boards.size();
        for (const auto &d : out.diagnoses) { lineside_note += d; lineside_note += "\n"; }
    }

    // 4. Mark the tiles whose geometry changed (this stretch and its seam).
    // Only a reply that gave the world a chunk is marked done, so a failed
    // apply never leaves a one-shot "already loaded" mark without scenery.
    if (lok || sc) {
        std::lock_guard<std::mutex> jl(data_job_mu_);
        int d0 = std::max(0, k0 - 1), d1 = std::min(I.tile_n - 1, k1 + 1);
        for (int k = d0; k <= d1; ++k) dirty_tiles_.push_back(k);
        data_applied_++;
        I.osm_tiles_done.insert(index);
    }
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
    shutdown_data_thread();
    data_applied_ = 0;
    data_busy_ = false;
    dirty_tiles_.clear();
    delete impl_;
    delete stream_;
    impl_ = new Impl();
    stream_ = new StreamData();
    impl_->cfg = &cfg;
    if (!load_data()) { if (error.empty()) error = "data load failed"; return false; }
    report("Reading route", 0.22);
    build_route();
    if (!error.empty()) return false;
    if (!impl_->smooth_pass) {
        smooth_raw_edges(*impl_);
        impl_->smooth_pass = true;
        error.clear();
        build_route();
        if (!error.empty()) return false;
    }
    stats.running_side = impl_->run_side;
    stats.running_country = impl_->run_country;
    stats.running_shift_max = impl_->run_shift_max;
    stats.running_samples = impl_->run_samples;
    stats.running_parallel_left = impl_->run_par_left;
    stats.running_parallel_right = impl_->run_par_right;
    stats.running_parallel_none = impl_->run_par_none;
    ensure_ground_raster(*impl_, cfg);
    tm_mark("load", tm_load);
    load_rail_spans(*this, *impl_, cfg);
    lock_tunnel_profile(*impl_);
    {
        double rmin = 1e30, rmax = -1e30;
        for (double v : impl_->R) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
        stats.rails_min = rmin; stats.rails_max = rmax;
    }
    tm_mark("spans", tm_spans);
    report("Building track", 0.34);
    prepare_tracks(*impl_, cfg);
    polish_tracks(*impl_);
    build_junctions(*this, *impl_, cfg);
    measure_tunnel_widths(*this, *impl_);
    tm_mark("tracks", tm_tracks);
    report("Sampling ground height", 0.50);
    impl_->build_seg_grid();
    if (cfg.lazy_data) {
        // Lazy route data tiles: make the grid and compute rows only for the
        // stretches whose OSM tiles are loaded (start tiles now, others as
        // they arrive while driving).
        setup_ground_grid(*impl_, cfg);
        impl_->g_field_built = true;
    } else {
        build_ground_field_impl(*impl_, cfg, stats);
    }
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
    if (cfg.lazy_data) {
        Impl &I = *impl_;
        stream_->lineside.assign((size_t)I.tile_n, {});
        // Reset accumulators; the start-area tiles fill lineside and scenery now
        // and the other tiles add theirs while driving.
        s_mesh_tris = {};
        scenery_tris = 0.0; grass_tris = 0.0;
        road_surface_verts = road_off_ground = road_off_02 = 0;
        road_worst_height_err = road_worst_gap = road_worst_grade = road_worst_grade_change = road_worst_step = 0.0;
        road_worst_height_x = road_worst_height_z = road_worst_height_s = 0.0;
        road_worst_grade_x = road_worst_grade_z = road_worst_grade_s = 0.0;
        road_worst_step_x = road_worst_step_z = road_worst_step_s = 0.0;
        rail_bridges = rail_tunnels = tunnel_portals = 0;
        s_signal_marks.clear(); s_building_marks.clear(); s_lamp_marks.clear();
        boards.clear(); cross_list.clear(); station_list.clear();
        start_platform = owx::StartPlatformInfo();
        stats.crossings = 0; stats.stations = 0; stats.platforms = 0;
        stats.footbridges = 0; stats.subways = 0;
        stats.crossing_tracks_max = stats.crossing_tracks_sum = stats.crossings_joined = 0;
        stats.worst_flush = 0; stats.worst_ramp_grade = 0; stats.lineside_tris = 0;
        stats.station_boards = 0;
        stats.ground_verts = 0; stats.ballast_tris = 0; stats.sleeper_tris = 0; stats.rail_tris = 0;
        stats.steel_tris = 0; stats.buffer_tris = 0; stats.ground_tris = 0; stats.track_tris = 0;
        tile_counted_.assign((size_t)std::max(1, I.tile_n), 0);
        tile_override_masks.assign((size_t)std::max(1, impl_->tile_n), 0);
        report("Building lineside", 0.82);
        for (size_t si = 0; si < c.start_osm_files.size(); ++si) {
            double lat0 = 0, lon0 = 0, lat1 = 0, lon1 = 0;
            if (c.start_osm_bounds.size() >= (si + 1) * 4) {
                lat0 = c.start_osm_bounds[si * 4]; lon0 = c.start_osm_bounds[si * 4 + 1];
                lat1 = c.start_osm_bounds[si * 4 + 2]; lon1 = c.start_osm_bounds[si * 4 + 3];
            }
            int idx = (si < c.start_osm_index.size()) ? c.start_osm_index[si] : (int)si;
            apply_osm_tile_file(idx, c.start_osm_files[si], lat0, lon0, lat1, lon1);
        }
        tm_mark("lineside", tm_lineside);
        tm_mark("partition", tm_part);
        tm_mark("totals", tm_totals);
        report("Loading tiles", 1.0, "0 / 0");
        source_report = make_source_report(stats, cfg, impl_->nwr_used, impl_->nwr_note);
        nwr_note = impl_->nwr_note;
        if (std::getenv("OW_TIMING"))
            std::fprintf(stderr, "[ow_timing] prepare total=%.0f ms: load=%.0f tracks=%.0f spans=%.0f ground=%.0f tile_grid=%.0f lineside=%.0f partition=%.0f totals=%.0f\n",
                         ow_now_ms() - tm0, tm_load, tm_tracks, tm_spans, tm_ground, tm_tiles, tm_lineside, tm_part, tm_totals);
        return true;
    }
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
    grass_tris = 0.0;
    rail_bridges = rail_tunnels = tunnel_portals = 0;
    s_signal_marks.clear();
    s_building_marks.clear();
    // s_lamp_marks comes from the whole-corridor lineside build above; keep it.
    scenery_stats.clear();
    stats.ground_verts = 0; stats.ballast_tris = 0; stats.sleeper_tris = 0; stats.rail_tris = 0;
    stats.steel_tris = 0; stats.buffer_tris = 0; stats.ground_tris = 0; stats.track_tris = 0;
    tile_counted_.assign((size_t)std::max(1, impl_->tile_n), 0);
    tile_override_masks.assign((size_t)std::max(1, impl_->tile_n), 0);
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
    source_report = make_source_report(stats, cfg, impl_->nwr_used, impl_->nwr_note);
    nwr_note = impl_->nwr_note;
    if (std::getenv("OW_TIMING"))
        std::fprintf(stderr, "[ow_timing] prepare total=%.0f ms: load=%.0f tracks=%.0f spans=%.0f ground=%.0f tile_grid=%.0f lineside=%.0f partition=%.0f totals=%.0f\n",
                     ow_now_ms() - tm0, tm_load, tm_tracks, tm_spans, tm_ground, tm_tiles, tm_lineside, tm_part, tm_totals);
    return true;
}

void World::shutdown_data_thread() {
    {
        std::lock_guard<std::mutex> lk(data_job_mu_);
        data_stop_ = true;
        data_jobs_.clear();
    }
    data_cv_.notify_all();
    if (data_thread_.joinable()) data_thread_.join();
    data_thread_started_ = false;
    std::lock_guard<std::mutex> lk(data_job_mu_);
    data_stop_ = false;
}

void World::queue_osm_tile(int index, const std::string &path, double lat0, double lon0,
                           double lat1, double lon1) {
    if (!cfg.lazy_data) return;
    {
        std::lock_guard<std::mutex> lk(data_job_mu_);
        data_jobs_.push_back(DataTileJob{index, path, lat0, lon0, lat1, lon1});
        if (!data_thread_started_) {
            data_stop_ = false;
            data_thread_started_ = true;
            data_thread_ = std::thread([this]() {
                for (;;) {
                    DataTileJob job;
                    {
                        std::unique_lock<std::mutex> lk(data_job_mu_);
                        data_cv_.wait(lk, [this] { return data_stop_ || !data_jobs_.empty(); });
                        if (data_stop_ && data_jobs_.empty()) return;
                        job = data_jobs_.front();
                        data_jobs_.pop_front();
                        // Count the job as pending while it is being read and
                        // applied, so the caller does not think the tile is
                        // finished as soon as the queue is empty.
                        data_busy_ = true;
                    }
                    apply_osm_tile_file(job.index, job.path, job.lat0, job.lon0, job.lat1, job.lon1);
                    {
                        std::lock_guard<std::mutex> lk(data_job_mu_);
                        data_busy_ = false;
                    }
                }
            });
        }
    }
    data_cv_.notify_all();
}

int World::osm_tiles_applied() const {
    std::lock_guard<std::mutex> lk(data_job_mu_);
    return data_applied_;
}

int World::osm_tiles_pending() const {
    std::lock_guard<std::mutex> lk(data_job_mu_);
    return (int)data_jobs_.size() + (data_busy_ ? 1 : 0);
}

std::vector<int> World::take_dirty_tiles() {
    std::lock_guard<std::mutex> lk(data_job_mu_);
    std::vector<int> out;
    out.swap(dirty_tiles_);
    return out;
}

int World::tile_count() const { return impl_ ? impl_->tile_n : 0; }
double World::tile_len() const { return impl_ ? impl_->tile_len_m : 0.0; }
double World::tile_start() const { return impl_ ? impl_->g_s0 : 0.0; }
int World::tile_of_s(double s) const { return impl_ ? tile_of_s_impl(*impl_, s) : 0; }

void World::set_tile_override(int k, int mask) {
    std::unique_lock<std::shared_mutex> dk(data_mu_);
    if (!impl_ || k < 0 || k >= impl_->tile_n) return;
    if (tile_override_masks.size() < (size_t)impl_->tile_n)
        tile_override_masks.assign((size_t)impl_->tile_n, 0);
    const int prev = tile_override_masks[(size_t)k];
    tile_override_masks[(size_t)k] = mask;
    if (prev != mask) {
        // The mask changes which generated layers tile k holds: queue a rebuild
        // so geometry that is already built is replaced, not kept under the tile.
        std::lock_guard<std::mutex> jl(data_job_mu_);
        dirty_tiles_.push_back(k);
    }
}

void World::clear_tile_overrides() {
    std::unique_lock<std::shared_mutex> dk(data_mu_);
    if (!impl_ || tile_override_masks.empty()) return;
    {
        std::lock_guard<std::mutex> jl(data_job_mu_);
        for (int k = 0; k < (int)tile_override_masks.size() && k < impl_->tile_n; ++k)
            if (tile_override_masks[(size_t)k] != 0) dirty_tiles_.push_back(k);
    }
    tile_override_masks.assign((size_t)impl_->tile_n, 0);
}

int World::tile_override_mask(int k) const {
    std::shared_lock<std::shared_mutex> dk(data_mu_);
    if (k < 0 || (size_t)k >= tile_override_masks.size()) return 0;
    return tile_override_masks[(size_t)k];
}

std::vector<owx::StationInfo> World::stations_snapshot() const {
    std::shared_lock<std::shared_mutex> dk(data_mu_);
    return station_list;
}

double World::route_s_near(double x, double z, double max_dist) const {
    if (!impl_ || impl_->route_pts.size() < 2) return -1.0;
    const Impl &I = *impl_;
    const V2 p{x, z};
    double best = 1e300, best_s = -1.0;
    const size_t n = I.route_pts.size();
    for (size_t i = 0; i + 1 < n; ++i) {
        V2 a = I.route_pts[i], b = I.route_pts[i + 1];
        V2 d = b - a;
        double dd = d.x * d.x + d.z * d.z;
        double u = dd > 1e-12 ? clampd(((p.x - a.x) * d.x + (p.z - a.z) * d.z) / dd, 0.0, 1.0) : 0.0;
        V2 q{a.x + d.x * u, a.z + d.z * u};
        double dx = p.x - q.x, dz = p.z - q.z;
        double dist2 = dx * dx + dz * dz;
        if (dist2 < best) {
            best = dist2;
            best_s = I.route_s0 + ((double)i + u) * I.route_step;
        }
    }
    return (best <= max_dist * max_dist) ? best_s : -1.0;
}

void World::build_tile_geom(int k, TileGeom &out) const {
    out = TileGeom();
    out.index = k;
    if (!impl_ || !stream_ || !impl_->g_field_built || k < 0 || k >= impl_->tile_n) return;
    std::shared_lock<std::shared_mutex> dk(data_mu_);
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
    if (cfg.lazy_data) {
        std::lock_guard<std::mutex> rk(row_mu_);
        ensure_ground_rows(*impl_, cfg, i0, i1, &const_cast<World *>(this)->stats);
    }
    const int omask = ((size_t)k < tile_override_masks.size()) ? tile_override_masks[(size_t)k] : 0;
    if (!(omask & 1) && i0 < I.ns - 1 && i1 > i0)
        emit_ground_rows(I, c, i0, i1, k == 0, k == I.tile_n - 1, out.ground, out.ground_shell, nullptr);
    double tm_g = tm_on ? ow_now_ms() : 0.0;
    if (!(omask & 8)) build_track_tile(I, c, *stream_, k, out);
    double tm_t = tm_on ? ow_now_ms() : 0.0;
    owx::MeshData *dst[8] = {&out.road, &out.ramp, &out.deck, &out.platform, &out.safety, &out.board, &out.bridge, &out.subway};
    for (int m = 0; m < 8; ++m) {
        if ((size_t)k >= stream_->lineside.size()) continue;
        if ((omask & 4) && (m == 0 || m == 1 || m == 2)) continue;       // roads: road, ramp, deck
        if ((omask & 8) && (m == 3 || m == 4 || m == 6 || m == 7)) continue; // track detail: platform, safety, bridge, subway
        *dst[m] = stream_->lineside[(size_t)k][(size_t)m];
    }
    // Scenery for this tile: the tile owns DrivenLine s in [B_k, B_{k+1}); the last
    // tile owns the corridor end. Every piece of scenery belongs to exactly one
    // tile (SceneryOptions::tile_partition), so tiles join at their seams.
    owx::SceneryState *scen = I.scenery;
    if (!scen && stream_) {
        for (const auto &ch : stream_->chunks)
            if (ch.scenery && k >= ch.k0 && k <= ch.k1) { scen = ch.scenery; break; }
    }
    if (scen) {
        const double Bk = I.g_s0 + (double)k * L;
        const double t0 = Bk - I.route_s0;
        const double t1 = (k + 1 < I.tile_n) ? (Bk + L - I.route_s0) : 1e12;
        owx::Output so;
        if (owx::scenery_window(scen, t0, t1, 0.0, so)) {
            out.s_building = std::move(so.s_building);
            out.s_signal = std::move(so.s_signal);
            out.s_tree = std::move(so.s_tree);
            out.s_trees = std::move(so.trees);
            out.tree_tris = so.tree_tris;
            out.s_bushes = std::move(so.bushes);
            out.s_grass = std::move(so.grass);
            out.bush_tris = so.bush_tris;
            out.grass_tris = so.grass_tris;
            out.s_bush = std::move(so.s_bush);
            out.s_barrier = std::move(so.s_barrier);
            out.s_water = std::move(so.s_water);
            out.s_road = std::move(so.s_road);
            out.s_structure = std::move(so.s_structure);
            out.s_tunnel = std::move(so.s_tunnel);
            out.scenery_stats = std::move(so.scenery_stats);
            out.road_surface_verts = so.road_surface_verts;
            out.road_off_ground = so.road_off_ground;
            out.road_off_02 = so.road_off_02;
            out.road_ground_tol = so.road_ground_tol;
            out.road_worst_height_err = so.road_worst_height_err;
            out.road_worst_gap = so.road_worst_gap;
            out.road_worst_height_x = so.road_worst_height_x;
            out.road_worst_height_z = so.road_worst_height_z;
            out.road_worst_height_s = so.road_worst_height_s;
            out.road_worst_grade = so.road_worst_grade;
            out.road_worst_grade_change = so.road_worst_grade_change;
            out.road_worst_grade_x = so.road_worst_grade_x;
            out.road_worst_grade_z = so.road_worst_grade_z;
            out.road_worst_grade_s = so.road_worst_grade_s;
            out.road_worst_step = so.road_worst_step;
            out.road_worst_step_x = so.road_worst_step_x;
            out.road_worst_step_z = so.road_worst_step_z;
            out.road_worst_step_s = so.road_worst_step_s;
            out.s_signal_marks = std::move(so.signal_marks);
            out.s_building_marks = std::move(so.building_marks);
            out.scenery_tris = so.scenery_tris;
            out.rail_bridges = so.rail_bridges;
            out.rail_tunnels = so.rail_tunnels;
            out.tunnel_portals = so.tunnel_portals;
        }
    }
    if (omask & 2) {
        out.s_building = owx::MeshData();
        out.s_barrier = owx::MeshData();
        out.s_building_marks.clear();
    }
    if (omask & 4) {
        out.s_road = owx::MeshData();
        out.road_surface_verts = 0;
        out.road_off_ground = 0;
        out.road_off_02 = 0;
    }
    if (omask & 8) {
        out.s_structure = owx::MeshData();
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
            const owx::MeshData *scm[9] = {&out.s_building, &out.s_signal, &out.s_tree, &out.s_bush,
                                           &out.s_barrier, &out.s_water, &out.s_road, &out.s_structure,
                                           &out.s_tunnel};
            for (int m = 0; m < 9; ++m) self->s_mesh_tris[(size_t)m] += (int)scm[m]->tri_count();
            self->s_mesh_tris[2] += (int)std::llround(out.tree_tris);  // instanced tree budget
            self->s_mesh_tris[3] += (int)std::llround(out.bush_tris);  // instanced bush budget
            self->grass_tris += out.grass_tris;                        // instanced grass budget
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
            self->road_surface_verts += out.road_surface_verts;
            self->road_off_ground += out.road_off_ground;
            self->road_off_02 += out.road_off_02;
            self->road_ground_tol = out.road_ground_tol;
            if (out.road_worst_height_err > self->road_worst_height_err) {
                self->road_worst_height_err = out.road_worst_height_err;
                self->road_worst_gap = out.road_worst_gap;
                self->road_worst_height_x = out.road_worst_height_x;
                self->road_worst_height_z = out.road_worst_height_z;
                self->road_worst_height_s = out.road_worst_height_s;
            }
            if (out.road_worst_grade > self->road_worst_grade) self->road_worst_grade = out.road_worst_grade;
            if (out.road_worst_grade_change > self->road_worst_grade_change) {
                self->road_worst_grade_change = out.road_worst_grade_change;
                self->road_worst_grade_x = out.road_worst_grade_x;
                self->road_worst_grade_z = out.road_worst_grade_z;
                self->road_worst_grade_s = out.road_worst_grade_s;
            }
            if (out.road_worst_step > self->road_worst_step) {
                self->road_worst_step = out.road_worst_step;
                self->road_worst_step_x = out.road_worst_step_x;
                self->road_worst_step_z = out.road_worst_step_z;
                self->road_worst_step_s = out.road_worst_step_s;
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
