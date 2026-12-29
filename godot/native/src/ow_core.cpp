// Open World Train Sim - Godot 4 C++ core: data, ground, track and junctions.
#include "ow_core.hpp"
#include "ow_lineside.hpp"
#include "ow/scenery_consts.hpp"

#include <fstream>
#include <iterator>
#include "ow_json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace ow {

namespace {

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
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        char magic[8];
        f.read(magic, 8);
        if (!f || std::memcmp(magic, "OWDEM001", 8) != 0) return false;
        f.read((char *)&x0, 8); f.read((char *)&y0, 8); f.read((char *)&dx, 8);
        f.read((char *)&w, 4); f.read((char *)&h, 4); f.read((char *)&dy, 8);
        if (w <= 0 || h <= 0 || w > 20000 || h > 20000) return false;
        a.resize((size_t)w * (size_t)h);
        f.read((char *)a.data(), (std::streamsize)(a.size() * sizeof(float)));
        return (bool)f;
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
    bool connector = false;
    int raw_edge = -1;
    long long start_node = 0, end_node = 0; // 0 = clipped open end
    std::string service, usage;
    double length = 0;
};

struct BoxItem {
    Vec3 c, ax, ay, az;
    float hx, hy, hz;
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
    std::vector<double> R; // smoothed rail level per route sample index (same spacing)
    double r_s0 = 0, r_step = 5.0;

    // ground grid in corridor coordinates
    int ns = 0, nt = 0;
    double g_s0 = 0, g_ds = 4;
    std::vector<double> scols; // s coordinate of every grid row (world s; non-uniform at tunnel portals)
    std::vector<double> tcols; // lateral grid coordinates (fine near the route, coarser outward)
    std::vector<owx::RailSpanInfo> spans; // rail bridges and tunnels on the driven line
    std::vector<double> gh, gn; // ground height and natural height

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
        for (size_t i = 0; i < route_pts.size(); ++i) {
            double dx = route_pts[i].x - p.x, dz = route_pts[i].z - p.z;
            double d = dx * dx + dz * dz;
            if (d < bd) { bd = d; best = (int)i; }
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

    // Nearest track: distance d (m) and formation level f (rail top - ballast depth).
    void nearest_track(double x, double z, double *out_d, double *out_f) const {
        double best = 1e30, by = 0;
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

static bool load_dems(World::Impl &I, const WorldConfig &cfg) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto &de : fs::directory_iterator(cfg.cache_dir, ec)) {
        if (ec) break;
        if (!de.is_regular_file()) continue;
        std::string name = de.path().filename().string();
        if (name.size() > 6 && name.substr(name.size() - 6) == ".owdem") {
            Dem d;
            if (d.load(de.path().string())) I.dems.push_back(std::move(d));
        }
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
    std::ifstream f(osm_path, std::ios::binary);
    if (!f) { error = "missing OSM cache file " + osm_path; return false; }
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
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

static std::vector<Piece> clip_edge(const World::Impl &I, const RawEdge &re, double s_lo, double s_hi, double t_max) {
    // densify to <= 4 m so clipping follows the real shape
    std::vector<V2> pts;
    for (size_t i = 0; i + 1 < re.pts.size(); ++i) {
        V2 a = re.pts[i], b = re.pts[i + 1];
        double L = dist2(a, b);
        int n = std::max(1, (int)std::ceil(L / 4.0));
        for (int k = 0; k < n; ++k) pts.push_back(a + (b - a) * (k / (double)n));
    }
    pts.push_back(re.pts.back());
    auto inside = [&](V2 p) {
        double t = 0;
        double s = I.s_of_point(p, &t);
        return s >= s_lo && s <= s_hi && std::abs(t) <= t_max && p.x > -1e6;
    };
    std::vector<Piece> out;
    Piece cur;
    bool open = false;
    bool prev_in = inside(pts[0]);
    bool any = false;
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
    if (prev_in) { push_pt(pts[0]); cur.has_start = true; open = true; any = true; }
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        V2 a = pts[i], b = pts[i + 1];
        bool ina = prev_in, inb = inside(b);
        if (ina && inb) {
            push_pt(b);
            any = true;
        } else if (ina && !inb) {
            // bisect crossing
            double lo = 0, hi = 1;
            for (int k = 0; k < 14; ++k) { double mid = (lo + hi) / 2; if (inside(a + (b - a) * mid)) lo = mid; else hi = mid; }
            push_pt(a + (b - a) * lo);
            close(false);
            any = true;
        } else if (!ina && inb) {
            double lo = 0, hi = 1;
            for (int k = 0; k < 14; ++k) { double mid = (lo + hi) / 2; if (!inside(a + (b - a) * mid)) lo = mid; else hi = mid; }
            cur = Piece();
            push_pt(a + (b - a) * hi);
            push_pt(b);
            open = true;
            any = true;
        } else {
            // both outside: keep a short piece that crosses the corner region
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
                any = true;
            }
        }
        prev_in = inb;
    }
    if (open) close(true);
    (void)any;
    return out;
}

// ---------------------------------------------------------------- prepare tracks

static void prepare_tracks(World::Impl &I, const WorldConfig &cfg) {
    I.tracks.clear();
    double s_lo = -cfg.back - 20.0, s_hi = cfg.ahead + 20.0;
    for (int ei = 0; ei < (int)I.raw.size(); ++ei) {
        const RawEdge &re = I.raw[ei];
        if (re.tunnel) continue;  // bores are under the hill: the scenery bore carries the track
        std::vector<Piece> pieces = clip_edge(I, re, s_lo, s_hi, cfg.track_half);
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
            for (size_t i = 0; i < tr.pts.size(); ++i) {
                double s = I.s_of_point(tr.pts[i]);
                tr.y[i] = I.rail_level(s);
            }
            I.tracks.push_back(std::move(tr));
        }
    }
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

        if (bt < 0 || best > cfg.join_radius || tagged_buffer) {
            // true dead end (a mapped buffer stop, or no other track within reach): buffer stop
            W.stats.dead_ends++;
            V2 B = L.bdir;
            V2 lat = perp2(B);
            Vec3 up{0, 1, 0};
            Vec3 along{B.x, 0, B.z}, across{lat.x, 0, lat.z};
            V2 c2 = L.q - B * 0.55;
            Vec3 beam_c{c2.x, L.y + 0.62, c2.z};
            add_box(W.buffers, beam_c, across, up, along, 1.15f, 0.21f, 0.13f, 1.0f);
            for (double sd : {-0.95, 0.95}) {
                V2 p2 = c2 + lat * sd;
                Vec3 pc{p2.x, (L.y - cfg.ballast_depth + L.y + 0.95) * 0.5, p2.z};
                add_box(W.buffers, pc, across, up, along, 0.085f, (0.95f + (float)cfg.ballast_depth) * 0.5f, 0.085f, 1.0f);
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
        add_box(W.steel, frog_c, Vec3{D.x, 0, D.z}, Vec3{0, 1, 0}, Vec3{n.x, 0, n.z}, 0.85f, 0.085f, 0.17f, 1.0f);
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
                    add_box(W.steel, Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((a1 - a0) * 0.5), 0.045f, 0.035f, 1.0f);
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
                    add_box(W.steel, Vec3{c2.x, yy - 0.035, c2.z}, Vec3{tan.x, 0, tan.z}, Vec3{0, 1, 0}, Vec3{l2.x, 0, l2.z}, (float)((b1 - b0) * 0.5), 0.045f, 0.035f, 1.0f);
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

void World::build_ground() {
    Impl &I = *impl_;
    const WorldConfig &cfg = this->cfg;
    double cell = cfg.ground_cell;
    double s0 = -cfg.back - 80.0, s1 = cfg.ahead + 30.0;
    double fine_half = std::min(cfg.ground_fine_half, cfg.ground_half);
    I.g_s0 = s0; I.g_ds = cell;
    // s columns: uniform cell, plus two columns at every tunnel portal plane
    // (portal s +- 0.04 m) so the ground steps from the cutting up to the hill over
    // the bore in one thin row pair, and the tunnel mouth can stay open between them.
    {
        std::vector<double> sc;
        int ncol = (int)std::ceil((s1 - s0) / cell) + 1;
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
    std::vector<double> wx((size_t)I.ns * I.nt), wz((size_t)I.ns * I.nt);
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
    for (int i = 0; i < I.ns; ++i) {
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
                cut_max = std::max(cut_max, nat - row[j]);
                fill_max = std::max(fill_max, row[j] - nat);
            }
            continue;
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
            cut_max = std::max(cut_max, nat - row[j]);
            fill_max = std::max(fill_max, row[j] - nat);
        }
    }
    stats.cut_max = cut_max; stats.fill_max = fill_max;

    auto normal_at = [&](int i, int j) {
        int ia = std::max(0, i - 1), ib = std::min(I.ns - 1, i + 1);
        int ja = std::max(0, j - 1), jb = std::min(I.nt - 1, j + 1);
        double dhds = (I.gh[(size_t)ib * I.nt + j] - I.gh[(size_t)ia * I.nt + j]) / (I.scols[ib] - I.scols[ia]);
        double dhdt = (I.gh[(size_t)i * I.nt + jb] - I.gh[(size_t)i * I.nt + ja]) / (I.tcols[jb] - I.tcols[ja]);
        double s = I.scols[i];
        V2 rp, dir, lat;
        I.route_frame(s, rp, dir, lat);
        Vec3 slope{dir.x * dhds + lat.x * dhdt, 0, dir.z * dhds + lat.z * dhdt};
        return norm3(Vec3{0, 1, 0} - slope);
    };

    // Fold guard: where a route-aligned lateral row folds over itself on the inside of a curve
    // (columns cross), skip the folded quads so the terrain has no overlapping sheets.
    auto quad_area = [&](int i, int j) {
        size_t id00 = (size_t)i * I.nt + j, id10 = (size_t)(i + 1) * I.nt + j,
               id01 = (size_t)i * I.nt + j + 1;
        double ax = wx[id10] - wx[id00], az = wz[id10] - wz[id00];
        double bx = wx[id01] - wx[id00], bz = wz[id01] - wz[id00];
        return ax * bz - az * bx;
    };
    double ref_sign = quad_area(I.ns / 2, I.nt / 2) >= 0 ? 1.0 : -1.0;
    auto quad_ok = [&](int i, int j) {
        double ar = quad_area(i, j) * ref_sign;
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
    std::vector<uint32_t> top_id((size_t)I.ns * I.nt);
    for (int i = 0; i < I.ns; ++i) {
        for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            Vec3 n = normal_at(i, j);
            top_id[id] = ground.vert_count();
            ground.add_vertex(V3(wx[id], I.gh[id], wz[id]), n, (float)(wx[id] / 7.0), (float)(wz[id] / 7.0));
        }
    }
    double slope_max = 0;
    int skipped = 0;
    auto tri_slope = [&](size_t ia, size_t ib, size_t ic, int i, int j) {
        double hx = wx[ib] - wx[ia], hz = wz[ib] - wz[ia], hy = I.gh[ib] - I.gh[ia];
        double gx = wx[ic] - wx[ia], gz = wz[ic] - wz[ia], gy = I.gh[ic] - I.gh[ia];
        double nx = hy * gz - hz * gy, nz = hx * gy - hy * gx, ny = hx * gz - hz * gx;
        if (std::fabs(ny) < 1e-9) return;
        double sl = std::sqrt(nx * nx + nz * nz) / std::fabs(ny);
        if (sl > slope_max) {
            slope_max = sl;
            stats.ground_slope_s = I.g_s0 + i * I.g_ds;
            stats.ground_slope_t = I.tcols[j];
        }
    };
    for (int i = 0; i + 1 < I.ns; ++i) {
        for (int j = 0; j + 1 < I.nt; ++j) {
            if (!quad_ok(i, j)) { ++skipped; continue; }  // folded / collapsed inside a curve
            if (portal_open(i, j)) continue;              // open tunnel mouth
            uint32_t a = top_id[(size_t)i * I.nt + j], b = top_id[(size_t)(i + 1) * I.nt + j];
            uint32_t c = top_id[(size_t)(i + 1) * I.nt + j + 1], d = top_id[(size_t)i * I.nt + j + 1];
            // Godot front faces wind clockwise: a,b,c,d is up-facing for this grid orientation.
            ground.add_tri(a, c, b);
            ground.add_tri(a, d, c);
            tri_slope((size_t)i * I.nt + j, (size_t)(i + 1) * I.nt + j + 1, (size_t)(i + 1) * I.nt + j, i, j);
            tri_slope((size_t)i * I.nt + j, (size_t)i * I.nt + j + 1, (size_t)(i + 1) * I.nt + j + 1, i, j);
        }
    }
    stats.ground_slope_max = slope_max;
    stats.ground_quads_skipped = skipped;
    stats.ground_slope_max = slope_max;
    stats.ground_quads_skipped = skipped;
    if (getenv("OW_GROUND_AUDIT")) {
        double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
        for (size_t k = 0; k < wx.size(); ++k) { x0 = std::min(x0, wx[k]); x1 = std::max(x1, wx[k]); z0 = std::min(z0, wz[k]); z1 = std::max(z1, wz[k]); }
        const double cs = 2.0;
        int nx = (int)((x1 - x0) / cs) + 2, nz = (int)((z1 - z0) / cs) + 2;
        std::vector<unsigned char> cov((size_t)nx * nz, 0);
        auto mark = [&](double x, double z) {
            int ix = (int)((x - x0) / cs), iz = (int)((z - z0) / cs);
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                int cx = ix + a, cz = iz + b;
                if (cx >= 0 && cx < nx && cz >= 0 && cz < nz) cov[(size_t)cx * nz + cz] = 1;
            }
        };
        auto covered = [&](double x, double z) {
            int ix = (int)((x - x0) / cs), iz = (int)((z - z0) / cs);
            if (ix < 0 || ix >= nx || iz < 0 || iz >= nz) return false;
            return cov[(size_t)ix * nz + iz] != 0;
        };
        for (int i = 0; i + 1 < I.ns; ++i) for (int j = 0; j + 1 < I.nt; ++j) {
            if (!quad_ok(i, j)) continue;
            size_t a = (size_t)i * I.nt + j, b = (size_t)(i + 1) * I.nt + j, c = (size_t)(i + 1) * I.nt + j + 1, d = (size_t)i * I.nt + j + 1;
            for (size_t k : {a, b, c, d}) mark(wx[k], wz[k]);
            mark(0.5 * (wx[a] + wx[c]), 0.5 * (wz[a] + wz[c]));
            mark(0.5 * (wx[b] + wx[d]), 0.5 * (wz[b] + wz[d]));
        }
        int holes = 0;
        double hx0 = 1e30, hx1 = -1e30, hz0 = 1e30, hz1 = -1e30;
        for (int i = 0; i + 1 < I.ns; ++i) for (int j = 0; j + 1 < I.nt; ++j) {
            if (quad_ok(i, j)) continue;
            size_t a = (size_t)i * I.nt + j, b = (size_t)(i + 1) * I.nt + j, c = (size_t)(i + 1) * I.nt + j + 1, d = (size_t)i * I.nt + j + 1;
            double cxm = 0.25 * (wx[a] + wx[b] + wx[c] + wx[d]), czm = 0.25 * (wz[a] + wz[b] + wz[c] + wz[d]);
            bool covd = covered(cxm, czm) || covered(wx[a], wz[a]) || covered(wx[b], wz[b]) || covered(wx[c], wz[c]) || covered(wx[d], wz[d]) ||
                        covered(0.5 * (wx[a] + wx[c]), 0.5 * (wz[a] + wz[c]));
            if (!covd) {
                ++holes;
                hx0 = std::min(hx0, cxm); hx1 = std::max(hx1, cxm);
                hz0 = std::min(hz0, czm); hz1 = std::max(hz1, czm);
                if (holes <= 12)
                    printf("AUDIT hole quad i=%d s=%.0f t0=%.1f t1=%.1f at (%.1f, %.1f, y=%.1f)\n", i, I.g_s0 + i * I.g_ds,
                           I.tcols[j], I.tcols[j + 1], cxm, czm, 0.25 * (I.gh[a] + I.gh[b] + I.gh[c] + I.gh[d]));
            }
        }
        printf("AUDIT skipped=%d uncovered=%d bbox x %.0f..%.0f z %.0f..%.0f\n", skipped, holes, hx0, hx1, hz0, hz1);
    }
    // underside at natural ground minus a few metres, following the real terrain
    std::vector<uint32_t> bot_id((size_t)I.ns * I.nt);
    for (int i = 0; i < I.ns; ++i) {
        for (int j = 0; j < I.nt; ++j) {
            size_t id = (size_t)i * I.nt + j;
            bot_id[id] = ground_shell.vert_count();
            ground_shell.add_vertex(V3(wx[id], I.gn[id] - cfg.underside_below, wz[id]), Vec3{0, -1, 0}, (float)(wx[id] / 20.0), (float)(wz[id] / 20.0));
        }
    }
    for (int i = 0; i + 1 < I.ns; ++i) {
        for (int j = 0; j + 1 < I.nt; ++j) {
            if (!quad_ok(i, j) || portal_open(i, j)) continue;
            uint32_t a = bot_id[(size_t)i * I.nt + j], b = bot_id[(size_t)(i + 1) * I.nt + j];
            uint32_t c = bot_id[(size_t)(i + 1) * I.nt + j + 1], d = bot_id[(size_t)i * I.nt + j + 1];
            ground_shell.add_tri(a, c, b);
            ground_shell.add_tri(a, d, c);
        }
    }
    // skirt around the outer edge, closing the solid
    auto add_skirt = [&](int ia, int ja, int ib, int jb, double nx, double nz) {
        size_t ida = (size_t)ia * I.nt + ja, idb = (size_t)ib * I.nt + jb;
        Vec3 topa{wx[ida], I.gh[ida], wz[ida]}, topb{wx[idb], I.gh[idb], wz[idb]};
        Vec3 bota = topa; bota.y = I.gn[ida] - cfg.underside_below;
        Vec3 botb = topb; botb.y = I.gn[idb] - cfg.underside_below;
        Vec3 n{nx, 0, nz};
        uint32_t base = ground_shell.vert_count();
        float vlen = (float)std::max(0.1, topa.y - bota.y);
        ground_shell.add_vertex(topa, n, 0, 0);
        ground_shell.add_vertex(topb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, 0);
        ground_shell.add_vertex(botb, n, (float)dist2({topa.x, topa.z}, {topb.x, topb.z}) / 7.0f, vlen / 7.0f);
        ground_shell.add_vertex(bota, n, 0, vlen / 7.0f);
        // choose winding so the face looks outward
        Vec3 g = cross3(topb - topa, botb - topa);
        if (dot3(g, n) > 0) { ground_shell.add_tri(base, base + 1, base + 2); ground_shell.add_tri(base, base + 2, base + 3); }
        else { ground_shell.add_tri(base, base + 2, base + 1); ground_shell.add_tri(base, base + 3, base + 2); }
    };
    for (int i = 0; i + 1 < I.ns; ++i) {
        // t = t0 edge (j=0): outward normal is -lat; t = t1 edge (j=nt-1): +lat
        for (int side = 0; side < 2; ++side) {
            int j = side ? I.nt - 1 : 0;
            double s = 0.5 * (I.scols[i] + I.scols[i + 1]);
            V2 rp, dir, lat;
            I.route_frame(s, rp, dir, lat);
            double sign = side ? 1.0 : -1.0;
            add_skirt(i, j, i + 1, j, lat.x * sign, lat.z * sign);
        }
    }
    for (int j = 0; j + 1 < I.nt; ++j) {
        // s = s0 edge (i=0): outward is -dir; s = s1 edge: +dir
        for (int side = 0; side < 2; ++side) {
            int i = side ? I.ns - 1 : 0;
            double s = I.scols[i];
            V2 rp, dir, lat;
            I.route_frame(s, rp, dir, lat);
            double sign = side ? 1.0 : -1.0;
            add_skirt(i, j, i, j + 1, dir.x * sign, dir.z * sign);
        }
    }
    stats.ground_tris = (double)ground.tri_count() + (double)ground_shell.tri_count();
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
        double eps = 0.0012 * (ti % 5);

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
    delete impl_;
    impl_ = nullptr;
}

// ---------------------------------------------------------------- lineside

void World::build_lineside() {
    Impl &I = *impl_;
    const WorldConfig &c = this->cfg;
    std::string path = c.cache_dir + "/osm_" + c.area + ".json";
    std::ifstream f(path, std::ios::binary);
    if (!f) { lineside_note = "no OSM cache file at " + path; return; }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text.size() < 64) { lineside_note = "OSM cache file is empty"; return; }
    owx::Input in;
    in.osm_json = std::move(text);
    in.origin_lat = c.start_lat;
    in.origin_lon = c.start_lon;
    double reach = std::max(c.ahead, c.back) + c.ground_half + 200.0;
    in.south = c.start_lat - reach / I.mlat;
    in.north = c.start_lat + reach / I.mlat;
    in.west = c.start_lon - reach / I.mlon;
    in.east = c.start_lon + reach / I.mlon;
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
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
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
    build_ground();
    build_track();
    build_lineside();
    return true;
}

} // namespace ow
