// Bridge between the world core and the lineside builder (godot/lineside).
//
// This file keeps the lineside / data headers (namespace ow) away from the
// world core headers, supplies a PROJ-free ow::Projection that uses the same
// local metric as the world core, parses the cached Overpass reply into an
// ow::CorridorData, and runs ow::build_lineside() on the driven route.
#include "ow_lineside.hpp"

#include "ow/data.hpp"
#include "ow/lineside.hpp"
#include "ow/scenery.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

// ------------------------------------------------------------------ ow data shims
namespace ow {

namespace {
struct ProjConsts {
    double mlat = 110574.0, mlon = 70000.0;
};
ProjConsts proj_consts(double lat) {
    const double phi = lat * M_PI / 180.0;
    ProjConsts c;
    c.mlat = 111132.92 - 559.82 * std::cos(2 * phi) + 1.175 * std::cos(4 * phi);
    c.mlon = 111412.84 * std::cos(phi) - 93.5 * std::cos(3 * phi) + 0.118 * std::cos(5 * phi);
    return c;
}
} // namespace

struct Projection::Impl {
    ProjConsts c;
};

Projection::Projection(LatLon origin) : origin_(origin) {
    impl_ = std::make_unique<Impl>();
    impl_->c = proj_consts(origin.lat);
    ok_ = true;
}
Projection::~Projection() = default;
bool Projection::ok() const { return ok_; }
const std::string &Projection::error() const { return error_; }

LocalPoint Projection::to_local(LatLon p) const {
    return {(p.lon - origin_.lon) * impl_->c.mlon, (p.lat - origin_.lat) * impl_->c.mlat};
}
LatLon Projection::from_local(LocalPoint p) const {
    return {origin_.lat + p.north / impl_->c.mlat, origin_.lon + p.x / impl_->c.mlon};
}
Vec3 Projection::to_world(LatLon p, double height_m) const {
    LocalPoint lp = to_local(p);
    return {lp.x, height_m, -lp.north};
}
Vec3 Projection::to_world(LocalPoint p, double height_m) const { return {p.x, height_m, -p.north}; }

bool Tags::has(const std::string &key) const { return kv.find(key) != kv.end(); }
std::string Tags::get(const std::string &key, const std::string &def) const {
    auto it = kv.find(key);
    return it == kv.end() ? def : it->second;
}
double Tags::number(const std::string &key, double def) const {
    auto it = kv.find(key);
    if (it == kv.end()) return def;
    try {
        return std::stod(it->second);
    } catch (...) {
        return def;
    }
}
bool write_file_atomic(const std::string &path, const void *data, std::size_t size) {
    std::string tmp = path + ".part";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = size == 0 || std::fwrite(data, 1, size, f) == size;
    ok = std::fclose(f) == 0 && ok;
    if (ok) ok = std::rename(tmp.c_str(), path.c_str()) == 0;
    return ok;
}

bool Bbox::contains(LatLon p) const {
    return p.lat >= south && p.lat <= north && p.lon >= west && p.lon <= east;
}

} // namespace ow

// ------------------------------------------------------------------ OSM parsing
namespace owx {
namespace {

bool in_list(const std::string &v, std::initializer_list<const char *> list) {
    for (const char *s : list)
        if (v == s) return true;
    return false;
}
std::string lower_str(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool is_footway_highway(const std::string &h) {
    return in_list(h, {"footway", "path", "steps", "cycleway", "bridleway", "pedestrian", "corridor",
                       "raceway", "bus_guideway"});
}
bool is_drivable_highway(const std::string &h) {
    return in_list(h, {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified",
                       "residential", "living_street", "service", "motorway_link", "trunk_link",
                       "primary_link", "secondary_link", "tertiary_link", "road", "track"});
}

ow::Tags read_tags(const nlohmann::json &el) {
    ow::Tags tags;
    auto it = el.find("tags");
    if (it != el.end() && it->is_object()) {
        for (auto &[k, v] : it->items()) {
            if (v.is_string())
                tags.kv[k] = v.get<std::string>();
            else if (v.is_number())
                tags.kv[k] = v.dump();
            else if (v.is_boolean())
                tags.kv[k] = v.get<bool>() ? "yes" : "no";
        }
    }
    return tags;
}

std::vector<ow::LatLon> read_geometry(const nlohmann::json &el) {
    std::vector<ow::LatLon> pts;
    auto g = el.find("geometry");
    if (g == el.end() || !g->is_array()) return pts;
    pts.reserve(g->size());
    for (auto &p : *g) {
        if (p.is_object() && p.contains("lat") && p.contains("lon"))
            pts.push_back({p["lat"].get<double>(), p["lon"].get<double>()});
    }
    return pts;
}

int parse_layer(const ow::Tags &tags) {
    std::string l = tags.get("layer");
    if (l.empty()) return 0;
    try {
        return (int)std::lround(std::stod(l));
    } catch (...) {
        return 0;
    }
}
bool bridge_tag(const ow::Tags &tags) {
    std::string b = lower_str(tags.get("bridge"));
    return !b.empty() && b != "no" && b != "false" && b != "0";
}
bool tunnel_tag(const ow::Tags &tags) {
    // Only an explicit tunnel or covered tag marks a tunnel. A lower layer
    // alone does not (station tracks under a concourse, cuttings).
    const std::string t = lower_str(tags.get("tunnel"));
    if (!t.empty() && t != "no" && t != "false" && t != "0") return true;
    const std::string c = lower_str(tags.get("covered"));
    return c == "yes" || c == "true" || c == "1";
}

// Parse a cached Overpass reply (ways with "geometry", nodes) into CorridorData
// with the same tag rules as the data layer (godot/data/src/osm.cpp).
ow::CorridorData parse_corridor(const std::string &text, const ow::Bbox &bbox) {
    ow::CorridorData data;
    data.bbox = bbox;
    data.source = "cache";
    auto root = nlohmann::json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("elements") ||
        !root["elements"].is_array())
        return data;
    if (root.contains("osm3s") && root["osm3s"].is_object()) {
        auto &o = root["osm3s"];
        if (o.contains("timestamp_osm_base") && o["timestamp_osm_base"].is_string())
            data.osm_timestamp = o["timestamp_osm_base"].get<std::string>();
    }
    for (const auto &el : root["elements"]) {
        if (!el.is_object()) continue;
        std::string type = el.value("type", std::string());
        long long id = 0;
        if (el.contains("id") && el["id"].is_number_integer()) id = el["id"].get<long long>();
        ow::Tags tags = read_tags(el);
        if (tags.kv.empty()) continue;
        if (type == "node") {
            ow::LatLon pos{el.value("lat", 0.0), el.value("lon", 0.0)};
            std::string railway = tags.get("railway");
            if (railway == "station" || railway == "halt" || railway == "tram_stop") {
                ow::Station s;
                s.id = id;
                s.name = tags.get("name");
                s.ref = tags.get("ref");
                s.kind = railway;
                s.pos = pos;
                s.from_node = true;
                s.tags = tags;
                data.stations.push_back(s);
            }
            if (!railway.empty() || tags.has("public_transport")) {
                ow::RailNode n;
                n.id = id;
                n.pos = pos;
                n.kind = railway.empty() ? tags.get("public_transport") : railway;
                n.name = tags.get("name");
                n.tags = tags;
                data.rail_nodes.push_back(n);
            }
            continue;
        }
        if (type != "way") continue;
        std::vector<ow::LatLon> pts = read_geometry(el);
        if (pts.size() < 2) continue;
        std::string railway = tags.get("railway");
        if (railway == "platform" ||
            (tags.get("public_transport") == "platform" &&
             (tags.has("railway") || tags.get("train") == "yes"))) {
            ow::Platform p;
            p.id = id;
            p.name = tags.get("name");
            p.ref = tags.get("ref");
            p.points = pts;
            p.area = pts.size() >= 4 &&
                     std::fabs(pts.front().lat - pts.back().lat) < 1e-7 &&
                     std::fabs(pts.front().lon - pts.back().lon) < 1e-7;
            p.tags = tags;
            data.platforms.push_back(p);
            continue;
        }
        if (railway == "station" || railway == "halt") {
            ow::Station s;
            s.id = id;
            s.name = tags.get("name");
            s.ref = tags.get("ref");
            s.kind = railway;
            double lat = 0, lon = 0;
            for (auto &p : pts) {
                lat += p.lat;
                lon += p.lon;
            }
            s.pos = {lat / (double)pts.size(), lon / (double)pts.size()};
            s.from_node = false;
            s.tags = tags;
            data.stations.push_back(s);
            continue;
        }
        if (in_list(railway, {"rail", "light_rail", "narrow_gauge", "tram", "subway", "disused",
                              "abandoned", "dismantled", "razed", "preserved", "construction",
                              "proposed", "funicular"})) {
            ow::RailWay w;
            w.id = id;
            w.railway = railway;
            w.name = tags.get("name");
            w.usage = tags.get("usage");
            w.service = tags.get("service");
            w.ref = tags.get("ref");
            w.gauge = tags.get("gauge");
            w.electrified = tags.get("electrified");
            w.maxspeed = tags.get("maxspeed");
            w.bridge = bridge_tag(tags);
            w.tunnel = tunnel_tag(tags);
            w.layer = parse_layer(tags);
            w.points = pts;
            w.tags = tags;
            data.rail_ways.push_back(w);
            continue;
        }
        std::string highway = tags.get("highway");
        if (!highway.empty()) {
            ow::Road r;
            r.id = id;
            r.highway = highway;
            r.name = tags.get("name");
            r.surface = tags.get("surface");
            r.tracktype = tags.get("tracktype");
            r.bridge = bridge_tag(tags);
            r.tunnel = tunnel_tag(tags);
            r.covered = lower_str(tags.get("covered")) == "yes";
            r.is_footway = is_footway_highway(highway);
            r.is_drivable = is_drivable_highway(highway);
            std::string oneway = tags.get("oneway");
            r.oneway = oneway == "yes" || oneway == "1" || oneway == "-1" || oneway == "true";
            std::string access = lower_str(tags.get("access"));
            std::string motor = lower_str(tags.get("motor_vehicle"));
            if (motor == "no" || motor == "private") r.is_drivable = false;
            if (r.is_drivable && (access == "no" || access == "foot" || access == "bicycle"))
                r.is_drivable = false;
            r.layer = parse_layer(tags);
            r.width_m = tags.number("width", 0.0);
            r.lanes = tags.number("lanes", 0.0);
            r.points = pts;
            r.tags = tags;
            data.roads.push_back(r);
        }
    }
    return data;
}

// Copy a lineside mesh. The lineside builder winds triangles counter-clockwise
// (OpenGL style) with the stored normal on the front side; Godot front faces
// are clockwise, so swap the last two indices of each triangle. The stored
// normal then matches Godot's front face normal for every face.
void copy_mesh(const ow::Mesh &m, MeshData &o) {
    o.pos = m.positions;
    o.nrm = m.normals;
    o.col = m.colors;
    o.idx = m.indices;
    for (size_t i = 0; i + 2 < o.idx.size(); i += 3) std::swap(o.idx[i + 1], o.idx[i + 2]);
}

// Fast nearest-segment lookup for the driven polyline. A long route has tens
// of thousands of points, so a full scan per query is far too slow for tile
// builds and scenery placement.
struct RailHeightIndex {
    static constexpr double kCell = 64.0;
    std::vector<ow::LocalPoint> lp;
    std::vector<double> y;
    std::unordered_map<uint64_t, std::vector<int>> cells;
    double gx0 = 0.0, gy0 = 0.0;

    void build(const ow::Projection &proj, const std::vector<ow::LocalPoint> &pts, const std::vector<double> &ys) {
        lp = pts;
        y = ys;
        const size_t n = std::min(lp.size(), y.size());
        if (n < 2) return;
        double minx = lp[0].x, maxx = lp[0].x, miny = lp[0].north, maxy = lp[0].north;
        for (size_t i = 1; i < n; ++i) {
            minx = std::min(minx, lp[i].x); maxx = std::max(maxx, lp[i].x);
            miny = std::min(miny, lp[i].north); maxy = std::max(maxy, lp[i].north);
        }
        gx0 = minx - kCell;
        gy0 = miny - kCell;
        for (size_t i = 0; i + 1 < n; ++i) {
            double sx0 = std::min(lp[i].x, lp[i + 1].x), sx1 = std::max(lp[i].x, lp[i + 1].x);
            double sy0 = std::min(lp[i].north, lp[i + 1].north), sy1 = std::max(lp[i].north, lp[i + 1].north);
            long long ix0 = (long long)std::floor((sx0 - gx0) / kCell), ix1 = (long long)std::floor((sx1 - gx0) / kCell);
            long long iy0 = (long long)std::floor((sy0 - gy0) / kCell), iy1 = (long long)std::floor((sy1 - gy0) / kCell);
            for (long long ix = ix0; ix <= ix1; ++ix)
                for (long long iy = iy0; iy <= iy1; ++iy)
                    cells[(uint64_t)(uint32_t)ix << 32 | (uint64_t)(uint32_t)iy].push_back((int)i);
        }
        (void)proj;
    }

    void scan(long long ix, long long iy, const ow::LocalPoint &q, double &best, double &out) const {
        auto it = cells.find((uint64_t)(uint32_t)ix << 32 | (uint64_t)(uint32_t)iy);
        if (it == cells.end()) return;
        const size_t n = std::min(lp.size(), y.size());
        for (int i : it->second) {
            if (i < 0 || (size_t)i + 1 >= n) continue;
            const ow::LocalPoint &a = lp[(size_t)i], &b = lp[(size_t)i + 1];
            double dx = b.x - a.x, dy = b.north - a.north;
            double l2 = dx * dx + dy * dy;
            double t = l2 > 1e-12 ? std::clamp(((q.x - a.x) * dx + (q.north - a.north) * dy) / l2, 0.0, 1.0) : 0.0;
            double ddx = q.x - (a.x + dx * t), ddy = q.north - (a.north + dy * t);
            double d2 = ddx * ddx + ddy * ddy;
            if (d2 < best) {
                best = d2;
                out = y[(size_t)i] + (y[(size_t)i + 1] - y[(size_t)i]) * t;
            }
        }
    }

    double eval(ow::LocalPoint q) const {
        const size_t n = std::min(lp.size(), y.size());
        if (n < 2) return y.empty() ? 0.0 : y[0];
        long long cx = (long long)std::floor((q.x - gx0) / kCell);
        long long cy = (long long)std::floor((q.north - gy0) / kCell);
        double best = 1e30, out = y[0];
        for (int r = 0; r < 4000; ++r) {
            if (r == 0) {
                scan(cx, cy, q, best, out);
            } else {
                for (long long ix = cx - r; ix <= cx + r; ++ix) { scan(ix, cy - r, q, best, out); scan(ix, cy + r, q, best, out); }
                for (long long iy = cy - r + 1; iy <= cy + r - 1; ++iy) { scan(cx - r, iy, q, best, out); scan(cx + r, iy, q, best, out); }
            }
            if (best < 1e29) {
                double lim = (double)r * kCell;
                if (best <= lim * lim) break;
            }
        }
        return out;
    }
};

// Rail-top height at a point: nearest point on the driven polyline, linear interpolation.
ow::HeightFn rail_fn(const Input &in, const ow::Projection &proj) {
    const size_t n = std::min(in.lat.size(), std::min(in.lon.size(), in.rail_y.size()));
    std::vector<ow::LocalPoint> lp(n);
    for (size_t i = 0; i < n; ++i) lp[i] = proj.to_local({in.lat[i], in.lon[i]});
    auto idx = std::make_shared<RailHeightIndex>();
    idx->build(proj, lp, in.rail_y);
    return [idx, &proj](ow::LatLon p) -> double { return idx->eval(proj.to_local(p)); };
}

// Rail-top height from copies of the driven polyline: the returned function owns
// its data, so the streamed scenery state can keep it after Input is gone.
ow::HeightFn make_rail_fn(const ow::Projection &proj, const std::vector<ow::LatLon> &ll,
                          const std::vector<double> &rail_y) {
    const size_t n = ll.size();
    std::vector<ow::LocalPoint> lp(n);
    for (size_t i = 0; i < n; ++i) lp[i] = proj.to_local(ll[i]);
    auto idx = std::make_shared<RailHeightIndex>();
    idx->build(proj, lp, rail_y);
    return [idx, &proj](ow::LatLon p) -> double { return idx->eval(proj.to_local(p)); };
}

// Copy the scenery scene into the bridge output and list the counts per source
// dataset. Used by build() and by the streamed per-tile scenery_window().
void fill_scenery_output(const ow::SceneryScene &ss, Output &out) {
    copy_mesh(ss.building_mesh, out.s_building);
    copy_mesh(ss.signal_mesh, out.s_signal);
    // Trees are instanced, not baked: copy the instances and their triangle budget.
    out.trees.clear();
    out.trees.reserve(ss.tree_instances.size());
    for (const ow::TreeInstance &t : ss.tree_instances) {
        owx::TreeInstance o;
        o.x = t.x; o.y = t.y; o.z = t.z;
        o.yaw = t.yaw; o.height = t.height; o.width = t.width;
        o.r = t.r; o.g = t.g; o.b = t.b;
        o.seed = t.seed; o.proto = t.proto;
        out.trees.push_back(o);
    }
    out.tree_tris = ss.tree_tris;
    auto copy_plants = [](const std::vector<ow::TreeInstance> &src, std::vector<owx::TreeInstance> &dst) {
        dst.clear();
        dst.reserve(src.size());
        for (const ow::TreeInstance &t : src) {
            owx::TreeInstance o;
            o.x = t.x; o.y = t.y; o.z = t.z;
            o.yaw = t.yaw; o.height = t.height; o.width = t.width;
            o.r = t.r; o.g = t.g; o.b = t.b;
            o.seed = t.seed; o.proto = t.proto;
            dst.push_back(o);
        }
    };
    copy_plants(ss.bush_instances, out.bushes);
    copy_plants(ss.grass_instances, out.grass);
    out.bush_tris = ss.bush_tris;
    out.grass_tris = ss.grass_tris;
    copy_mesh(ss.bush_mesh, out.s_bush);
    copy_mesh(ss.barrier_mesh, out.s_barrier);
    copy_mesh(ss.water_mesh, out.s_water);
    copy_mesh(ss.road_mesh, out.s_road);
    copy_mesh(ss.structure_mesh, out.s_structure);
    copy_mesh(ss.tunnel_mesh, out.s_tunnel);
    const ow::SceneryCounts &k = ss.counts;
    out.road_surface_verts = k.road_surface_verts;
    out.road_off_ground = k.road_off_ground;
    out.road_off_02 = k.road_off_02;
    out.road_ground_tol = k.road_ground_tol;
    out.road_worst_height_err = k.road_worst_height_err;
    out.road_worst_gap = k.road_worst_gap;
    out.road_worst_height_x = k.road_worst_height_x;
    out.road_worst_height_z = k.road_worst_height_z;
    out.road_worst_height_s = k.road_worst_height_s;
    out.road_worst_grade = k.road_worst_grade;
    out.road_worst_grade_change = k.road_worst_grade_change;
    out.road_worst_grade_x = k.road_worst_grade_x;
    out.road_worst_grade_z = k.road_worst_grade_z;
    out.road_worst_grade_s = k.road_worst_grade_s;
    out.road_worst_step = k.road_worst_step;
    out.road_worst_step_x = k.road_worst_step_x;
    out.road_worst_step_z = k.road_worst_step_z;
    out.road_worst_step_s = k.road_worst_step_s;
    auto add = [&](const char *name, int v) { out.scenery_stats.emplace_back(name, v); };
    add("buildings_osm", k.buildings_osm);
    add("buildings_placed", k.buildings_placed);
    add("buildings_flat", k.buildings_flat);
    add("buildings_pitched", k.buildings_pitched);
    add("buildings_lod_full", k.buildings_lod_full);
    add("buildings_lod_mid", k.buildings_lod_mid);
    add("buildings_lod_far", k.buildings_lod_far);
    add("buildings_street_facing", k.buildings_street_facing);
    add("buildings_skipped_track", k.buildings_skipped_track);
    add("buildings_skipped_road", k.buildings_skipped_road);
    add("buildings_skipped_bounds", k.buildings_skipped_bounds);
    add("buildings_skipped_platform", k.buildings_skipped_platform);
    add("buildings_skipped_water", k.buildings_skipped_water);
    add("buildings_skipped_broken", k.buildings_skipped_broken);
    add("buildings_skipped_station", k.buildings_skipped_station);
    add("signals_osm", k.signals_osm);
    add("signals_placed", k.signals_placed);
    add("signals_skipped", k.signals_skipped);
    add("masts_osm", k.masts_osm);
    add("masts_placed", k.masts_placed);
    add("masts_synthetic", k.masts_synthetic);
    add("mast_wire_spans", k.mast_wire_spans);
    add("electrified_ways", k.electrified_ways);
    add("electrified_ways_ole", k.electrified_ways_ole);
    add("ole_masts", k.ole_masts);
    add("ole_spans", k.ole_spans);
    add("ole_portals", k.ole_portals);
    add("ole_twin_cantilevers", k.ole_twin_cantilevers);
    add("ole_tunnel_supports", k.ole_tunnel_supports);
    add("trees_osm", k.trees_osm);
    add("trees_placed", k.trees_placed);
    add("trees_woodland", k.trees_woodland);
    add("trees_lineside", k.trees_lineside);
    add("bushes_placed", k.bushes_placed);
    add("bushes_hedge", k.bushes_hedge);
    add("bushes_scrub", k.bushes_scrub);
    add("bushes_woodland", k.bushes_woodland);
    add("bushes_lineside", k.bushes_lineside);
    add("bushes_field", k.bushes_field);
    add("bushes_embankment", k.bushes_embankment);
    add("bushes_fence", k.bushes_fence);
    add("bushes_edge", k.bushes_edge);
    add("bushes_waste", k.bushes_waste);
    add("grass_placed", k.grass_placed);
    add("grass_lineside", k.grass_lineside);
    add("grass_field", k.grass_field);
    add("barriers_osm", k.barriers_osm);
    add("wall_panels", k.wall_panels);
    add("wall_metres", k.wall_metres);
    add("fence_posts", k.fence_posts);
    add("fence_metres", k.fence_metres);
    add("guard_posts", k.guard_posts);
    add("guard_metres", k.guard_metres);
    add("barriers_skipped_track", k.barriers_skipped_track);
    add("hedges_osm", k.hedges_osm);
    add("water_areas_osm", k.water_areas_osm);
    add("water_areas_placed", k.water_areas_placed);
    add("water_lines_osm", k.water_lines_osm);
    add("water_lines_placed", k.water_lines_placed);
    add("roads_osm", k.roads_osm);
    add("roads_placed", k.roads_placed);
    add("roads_clipped_track", k.roads_clipped_track);
    add("roads_clipped_platform", k.roads_clipped_platform);
    add("roads_clipped_building", k.roads_clipped_building);
    add("roads_clipped_water", k.roads_clipped_water);
    add("roads_build_ms", k.roads_build_ms);
    add("road_class_motorway", k.road_class_motorway);
    add("road_class_trunk", k.road_class_trunk);
    add("road_class_primary", k.road_class_primary);
    add("road_class_secondary", k.road_class_secondary);
    add("road_class_tertiary", k.road_class_tertiary);
    add("road_class_residential", k.road_class_residential);
    add("road_class_unclassified", k.road_class_unclassified);
    add("road_class_service", k.road_class_service);
    add("road_class_track", k.road_class_track);
    add("road_class_living_street", k.road_class_living_street);
    add("road_class_link", k.road_class_link);
    add("road_class_path", k.road_class_path);
    add("bridges_placed", k.bridges_placed);
    add("bridge_piers", k.bridge_piers);
    add("bridge_abutments", k.bridge_abutments);
    add("bridge_wide", k.bridge_wide);
    add("bridge_tracks_max", k.bridge_tracks_max);
    add("road_bridges", k.road_bridges);
    add("road_bridge_piers", k.road_bridge_piers);
    add("road_bridge_abutments", k.road_bridge_abutments);
    add("tunnels_placed", k.tunnels_placed);
    add("tunnel_portals", k.tunnel_portals);
    add("lamps_osm", k.lamps_osm);
    add("lamps_placed", k.lamps_placed);
    add("traffic_signals_osm", k.traffic_signals_osm);
    add("traffic_signals_placed", k.traffic_signals_placed);
    add("furniture_osm", k.furniture_osm);
    add("furniture_placed", k.furniture_placed);
    add("gantries_osm", k.gantries_osm);
    add("gantries_placed", k.gantries_placed);
    add("wood_areas", k.wood_areas);
    add("scrub_areas", k.scrub_areas);
    add("farmland_areas", k.farmland_areas);
    add("clearances_violations", k.clearances_violations);
    out.signal_marks = ss.signal_marks;
    out.building_marks = ss.building_marks;
    out.rail_bridges = k.bridges_placed;
    out.rail_tunnels = k.tunnels_placed;
    out.tunnel_portals = k.tunnel_portals;
    out.scenery_tris = (double)(out.s_building.tri_count() + out.s_signal.tri_count() + out.s_tree.tri_count() +
                                out.s_bush.tri_count() + out.s_barrier.tri_count() + out.s_water.tri_count() +
                                out.s_road.tri_count() + out.s_structure.tri_count() + out.s_tunnel.tri_count()) +
                             out.tree_tris + out.bush_tris + out.grass_tris;
    for (const auto &d : ss.diagnoses) out.diagnoses.push_back(d);
}

} // namespace

bool find_structures(const Input &in, std::vector<RailSpanInfo> &out) {
    out.clear();
    if (in.lat.size() < 2 || in.lat.size() != in.lon.size() || in.lat.size() != in.rail_y.size()) return false;
    ow::SceneryData sd;
    ow::parse_scenery_layers(in.osm_json, sd);
    ow::Projection proj({in.origin_lat, in.origin_lon});
    const size_t n = in.lat.size();
    std::vector<ow::LatLon> ll(n);
    for (size_t i = 0; i < n; ++i) ll[i] = {in.lat[i], in.lon[i]};
    ow::HeightFn rail_top_at = rail_fn(in, proj);
    ow::DrivenLine line(ll, proj, rail_top_at);
    std::function<double(ow::LatLon)> nat = [&](ow::LatLon p) {
        return in.natural_fn ? in.natural_fn(p.lat, p.lon) : 0.0;
    };
    for (const ow::RailSpan &s : ow::find_rail_spans(sd, proj, line, nat)) {
        RailSpanInfo info;
        info.kind = s.kind;
        info.s0 = s.s0;
        info.s1 = s.s1;
        info.tracks = s.tracks;
        info.half_w = s.half_w;
        out.push_back(info);
    }
    return true;
}

bool build(const Input &in, Output &out) {
    out = Output();
    if (in.lat.size() < 2 || in.lat.size() != in.lon.size() || in.lat.size() != in.rail_y.size()) {
        out.error = "driven line is empty";
        return false;
    }
    const bool tm_on = std::getenv("OW_TIMING") != nullptr;
    const auto now_ms = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t_b0 = now_ms();
    ow::Projection proj({in.origin_lat, in.origin_lon});
    ow::CorridorData data = parse_corridor(in.osm_json, ow::Bbox(in.south, in.west, in.north, in.east));
    const double t_b1 = now_ms();
    if (data.rail_ways.empty() && data.roads.empty() && data.platforms.empty()) {
        out.error = "cached OSM data has no rail ways, roads or platforms";
        return false;
    }

    const size_t n = in.lat.size();
    std::vector<ow::LatLon> ll(n);
    std::vector<ow::LocalPoint> lp(n);
    for (size_t i = 0; i < n; ++i) {
        ll[i] = {in.lat[i], in.lon[i]};
        lp[i] = proj.to_local(ll[i]);
    }
    ow::HeightFn rail_top_at = rail_fn(in, proj);
    ow::HeightFn ground_at = [&](ow::LatLon p) {
        return in.ground_fn ? in.ground_fn(p.lat, p.lon) : 0.0;
    };

    ow::DrivenLine line(ll, proj, rail_top_at);
    const double t_b2 = now_ms();
    ow::LinesideOptions opt;
    std::vector<ow::ExtraRail> extra;
    extra.reserve(in.rails.size());
    for (const auto &r : in.rails) {
        if (r.lat.size() < 2 || r.lat.size() != r.lon.size() || r.lat.size() != r.rail_y.size()) continue;
        ow::ExtraRail er;
        er.points.reserve(r.lat.size());
        for (size_t i = 0; i < r.lat.size(); ++i) er.points.push_back({r.lat[i], r.lon[i]});
        er.rail_y = r.rail_y;
        extra.push_back(std::move(er));
    }
    ow::LinesideScene sc = ow::build_lineside(data, proj, line, rail_top_at, ground_at, opt, extra);
    if (tm_on)
        std::fprintf(stderr, "[ow_timing] ls_build: parse=%.0f line=%.0f build=%.0f ms (osm=%zu MB)\n", t_b1 - t_b0, t_b2 - t_b1,
                     now_ms() - t_b2, in.osm_json.size() / 1048576);

    // Lineside results the scenery needs: the level crossing centres (the lineside
    // builder already draws their roads, ramps and decks) and the platform footprints
    // of every track (convex quads in the local plane, projected on the same corridor
    // polylines the lineside builder uses). Always filled: the streamed world passes
    // them back in to scenery_open().
    for (const auto &cr : sc.crossings)
        out.scen_excl.push_back({cr.world.x, cr.world.z, 16.0});
    // Station plugins: for every station covered by an enabled plugin, leave out
    // the normal OSM station building(s) within 150 m. The game draws the plugin
    // model at the station; its platforms, boards and footbridges stay.
    if (!in.replace_stations.empty()) {
        for (const auto &st : sc.stations) {
            if (st.name.empty()) continue;
            std::string norm = ow::normalize_station_name(st.name);
            for (const auto &rn : in.replace_stations) {
                if (ow::normalize_station_name(rn) == norm) {
                    out.station_excl.push_back({st.world.x, st.world.z, 150.0});
                    break;
                }
            }
        }
    }
    {
        std::vector<std::unique_ptr<ow::DrivenLine>> clines;
        auto carrier_line = [&](int carrier) -> const ow::DrivenLine * {
            if (carrier <= 0) return &line;
            size_t idx = (size_t)(carrier - 1);
            if (idx >= extra.size()) return nullptr;
            while (clines.size() <= idx) clines.emplace_back();
            if (!clines[idx]) {
                const ow::ExtraRail &er = extra[idx];
                // Carrier rail top height for the plugin's curved placement path.
                std::vector<ow::LocalPoint> lp(er.points.size());
                for (size_t k = 0; k < er.points.size(); ++k) lp[k] = proj.to_local(er.points[k]);
                std::vector<double> top = er.rail_y;
                auto fn = [lp, top, &proj](ow::LatLon p) -> double {
                    ow::LocalPoint q = proj.to_local(p);
                    double best = 1e30, y = top.empty() ? 0.0 : top[0];
                    for (size_t k = 0; k + 1 < lp.size(); ++k) {
                        double dx = lp[k + 1].x - lp[k].x, dn = lp[k + 1].north - lp[k].north;
                        double l2 = dx * dx + dn * dn;
                        double t = l2 > 1e-12 ? std::clamp(((q.x - lp[k].x) * dx + (q.north - lp[k].north) * dn) / l2, 0.0, 1.0) : 0.0;
                        double fx = lp[k].x + dx * t - q.x, fn2 = lp[k].north + dn * t - q.north;
                        double dd = fx * fx + fn2 * fn2;
                        if (dd < best) { best = dd; y = top[k] + (top[k + 1] - top[k]) * t; }
                    }
                    return y;
                };
                clines[idx] = std::make_unique<ow::DrivenLine>(er.points, proj, fn);
            }
            return clines[idx].get();
        };
        for (auto &st : sc.stations)
            for (auto &pl : st.platforms) {
                const ow::DrivenLine *cl = carrier_line(pl.carrier);
                if (!cl) continue;
                // Curved placement path: carrier track centreline from 150 m
                // before to 150 m after the platform midpoint, every 1 m, at
                // platform top height (rail top + platform height).
                {
                    double sm = 0.5 * (pl.s0 + pl.s1);
                    double len = cl->length();
                    double u_lo = std::max(-150.0, -sm);
                    double u_hi = std::min(150.0, len - sm);
                    if (u_hi > u_lo + 2.0) {
                        pl.curve_u0 = u_lo;
                        pl.curve_step = 1.0;
                        pl.curve.clear();
                        int ns = (int)std::floor((u_hi - u_lo) / pl.curve_step + 1e-9) + 1;
                        for (int k = 0; k < ns; ++k) {
                            double u = u_lo + k * pl.curve_step;
                            double tx = 0.0, ty = 1.0;
                            ow::LocalPoint q = cl->at(sm + u, &tx, &ty);
                            double tl = std::sqrt(tx * tx + ty * ty);
                            if (tl < 1e-9) { tx = 0.0; ty = 1.0; } else { tx /= tl; ty /= tl; }
                            pl.curve.push_back((float)q.x);
                            pl.curve.push_back((float)(cl->rail_top_at_s(sm + u) + opt.platform_height_m));
                            pl.curve.push_back((float)(-q.north));
                            pl.curve.push_back((float)tx);
                            pl.curve.push_back((float)(-ty));
                        }
                    }
                }
                double a = pl.edge_m, b = pl.edge_m + pl.width_m;
                int n = std::max(1, (int)std::ceil((pl.s1 - pl.s0) / 8.0));
                for (int k = 0; k < n; ++k) {
                    double sA = pl.s0 + (pl.s1 - pl.s0) * k / n, sB = pl.s0 + (pl.s1 - pl.s0) * (k + 1) / n;
                    auto corner = [&](double s, double off) {
                        double tx = 0, ty = 0;
                        ow::LocalPoint q = cl->at(s, &tx, &ty);
                        double l = std::sqrt(tx * tx + ty * ty);
                        double nx = 0, ny = 0;
                        if (l > 1e-9) { nx = -ty / l; ny = tx / l; }  // left normal
                        double o = pl.side * off;
                        return std::array<double, 2>{q.x + nx * o, q.north + ny * o};
                    };
                    auto p0 = corner(sA, a), p1 = corner(sA, b), p2 = corner(sB, b), p3 = corner(sB, a);
                    out.scen_plat_quads.push_back({p0[0], p0[1], p1[0], p1[1], p2[0], p2[1], p3[0], p3[1]});
                }
            }
        if (in.build_scenery && std::getenv("OW_SCENERY_DEBUG"))
            std::fprintf(stderr, "[scenery] platform quads: %zu\n", out.scen_plat_quads.size());
    }

    // ---- scenery (godot/scenery): buildings, signals, vegetation, barriers, water,
    // roads, rail bridges and tunnels. Same data, same ground, same driven line.
    if (in.build_scenery) {
        ow::SceneryData sd;
        ow::parse_scenery_layers(in.osm_json, sd);
        ow::SceneryOptions so;
        so.natural_at = [&in](ow::LatLon p) { return in.natural_fn ? in.natural_fn(p.lat, p.lon) : 0.0; };
        so.s_min = in.place_s_min;
        so.s_max = in.place_s_max;
        so.t_max = in.place_t_max;
        for (const auto &e : out.scen_excl) {
            ow::CrossingExclusion ex;
            ex.x = e[0];
            ex.z = e[1];
            ex.radius = e[2];
            so.crossing_exclusions.push_back(ex);
        }
        for (const auto &q : out.scen_plat_quads) {
            ow::SceneryPlatform sp;
            for (int k = 0; k < 4; ++k) {
                sp.x[k] = q[2 * k];
                sp.y[k] = q[2 * k + 1];
            }
            so.platforms.push_back(sp);
        }
        for (const auto &e : out.station_excl) {
            ow::StationExclusion ex;
            ex.x = e[0]; ex.z = e[1]; ex.radius = e[2];
            so.station_exclusions.push_back(ex);
        }
        std::vector<ow::RailSpan> spans;
        for (const RailSpanInfo &s : in.spans) spans.push_back(ow::RailSpan{s.kind, s.s0, s.s1, std::string()});
        so.running_side = in.running_side;
        ow::SceneryScene ss = ow::build_scenery(sd, proj, line, rail_top_at, ground_at, extra, spans, so);
        fill_scenery_output(ss, out);
    }

    copy_mesh(sc.road_mesh, out.road);
    copy_mesh(sc.ramp_mesh, out.ramp);
    copy_mesh(sc.deck_mesh, out.deck);
    copy_mesh(sc.platform_mesh, out.platform);
    out.lamp_marks = sc.lamp_marks;
    copy_mesh(sc.safety_line_mesh, out.safety);
    copy_mesh(sc.board_mesh, out.board);
    copy_mesh(sc.bridge_mesh, out.bridge);
    copy_mesh(sc.subway_mesh, out.subway);
    for (const auto &s : sc.stations) {
        out.stations++;
        out.platforms += (int)s.platforms.size();
        out.footbridges += s.footbridges;
        out.subways += s.subways;
        if (s.board_count > 0) {
            Board b;
            b.name = s.board_name.empty() ? s.name : s.board_name;
            b.x = s.board_world.x;
            b.y = s.board_world.y;
            b.z = s.board_world.z;
            b.fx = s.board_facing.x;
            b.fy = s.board_facing.y;
            b.fz = s.board_facing.z;
            out.boards.push_back(b);
        }
    }
    for (const auto &s : sc.stations) {
        StationInfo si;
        si.name = s.name;
        si.x = s.world.x;
        si.y = s.world.y;
        si.z = s.world.z;
        si.platforms = (int)s.platforms.size();
        for (const auto &pl : s.platforms) {
            StationInfo::Plat pi;
            pi.osm_id = pl.osm_id;
            pi.s0 = pl.s0; pi.s1 = pl.s1;
            pi.side = pl.side; pi.carrier = pl.carrier; pi.width = pl.width_m;
            pi.edge = pl.edge_m; pi.length = pl.s1 - pl.s0;
            pi.ax = pl.anchor_world.x; pi.ay = pl.anchor_world.y; pi.az = pl.anchor_world.z;
            pi.tx = pl.tangent_world.x; pi.tz = pl.tangent_world.z;
            pi.lx = pl.lateral_world.x; pi.lz = pl.lateral_world.z;
            pi.curve_u0 = pl.curve_u0; pi.curve_step = pl.curve_step; pi.curve = pl.curve;
            si.platform_list.push_back(pi);
        }
        for (const auto &fb : s.footbridge_world) si.footbridges.push_back({fb.x, fb.y, fb.z});
        out.station_list.push_back(si);
    }
    // Start platform: the platform of the station at the route start that is
    // on the driven track (carrier 0). Its forward end (s1) is the stopping
    // point for the front of the train.
    {
        double best_gap = 1e30, best_len = -1.0, best_s0 = 1e30;
        for (const auto &s : sc.stations) {
            for (const auto &p : s.platforms) {
                if (p.carrier != 0 || p.s1 <= 1.0) continue;
                double gap = p.s0 > 0.0 ? p.s0 : (p.s1 < 0.0 ? -p.s1 : 0.0);
                if (gap > 250.0) continue;  // platform must be at the route start
                double len = p.s1 - p.s0;
                bool better = gap < best_gap - 0.5 ||
                              (std::fabs(gap - best_gap) <= 0.5 &&
                               (len > best_len + 0.5 ||
                                (std::fabs(len - best_len) <= 0.5 && p.s0 < best_s0)));
                if (better) {
                    best_gap = gap; best_len = len; best_s0 = p.s0;
                    out.start_platform.found = true;
                    out.start_platform.station = s.name;
                    out.start_platform.osm_id = p.osm_id;
                    out.start_platform.s0 = p.s0;
                    out.start_platform.s1 = p.s1;
                    out.start_platform.stop_s = p.s1;
                    out.start_platform.gap_to_s0 = std::fabs(p.s1 - p.s0);
                    out.start_platform.gap_to_s1 = 0.0;
                }
            }
        }
    }
    for (const auto &c : sc.crossings) {
        CrossInfo ci;
        ci.x = c.world.x;
        ci.y = c.world.y;
        ci.z = c.world.z;
        ci.tracks = c.track_count;
        ci.deck_len = c.deck_length_m;
        ci.deck_w = c.deck_width_m;
        ci.ramp_grade = c.max_ramp_grade;
        ci.flush = c.flush_error_m;
        ci.joined = c.road_joined_both_sides;
        ci.dx = c.road_dir.x;
        ci.dz = c.road_dir.z;
        ci.road = c.road_name;
        out.cross_list.push_back(ci);
        out.crossings++;
        out.crossing_tracks_sum += c.track_count;
        out.crossing_tracks_max = std::max(out.crossing_tracks_max, c.track_count);
        if (c.road_joined_both_sides) out.crossings_joined++;
        out.worst_flush = std::max(out.worst_flush, c.flush_error_m);
        out.worst_ramp_grade = std::max(out.worst_ramp_grade, c.max_ramp_grade);
    }
    out.diagnoses.insert(out.diagnoses.end(), sc.diagnostics.begin(), sc.diagnostics.end());
    out.json = sc.to_json();
    out.error.clear();
    return true;
}

// ------------------------------------------------------------------ streamed scenery
// One state for the whole corridor (parsed scenery layers, driven line, lineside
// exclusions). scenery_window() builds only the tile window [tile_s0, tile_s1) and
// is safe to call from several tiles at the same time: every call reads the state
// and writes only its own Output.
struct SceneryState {
    ow::SceneryData sd;
    std::unique_ptr<ow::Projection> proj;
    ow::HeightFn rail_top_at;
    ow::HeightFn ground_at;
    ow::HeightFn natural_at;
    std::unique_ptr<ow::DrivenLine> line;
    std::vector<ow::ExtraRail> extra;
    std::vector<ow::RailSpan> spans;
    ow::SceneryOptions base;
    ow::SceneryIndex index;
    bool has_index = false;
};

SceneryState *scenery_open(const Input &in) {
    if (in.lat.size() < 2 || in.lat.size() != in.lon.size() || in.lat.size() != in.rail_y.size()) return nullptr;
    std::unique_ptr<SceneryState> st(new SceneryState());
    st->proj = std::make_unique<ow::Projection>(ow::LatLon{in.origin_lat, in.origin_lon});
    ow::parse_scenery_layers(in.osm_json, st->sd);
    const size_t n = in.lat.size();
    std::vector<ow::LatLon> ll(n);
    std::vector<double> rail_y(n);
    for (size_t i = 0; i < n; ++i) {
        ll[i] = {in.lat[i], in.lon[i]};
        rail_y[i] = in.rail_y[i];
    }
    st->rail_top_at = make_rail_fn(*st->proj, ll, rail_y);
    st->ground_at = [g = in.ground_fn](ow::LatLon p) { return g ? g(p.lat, p.lon) : 0.0; };
    st->natural_at = [g = in.natural_fn](ow::LatLon p) { return g ? g(p.lat, p.lon) : 0.0; };
    st->line = std::make_unique<ow::DrivenLine>(ll, *st->proj, st->rail_top_at);
    for (const auto &r : in.rails) {
        if (r.lat.size() < 2 || r.lat.size() != r.lon.size() || r.lat.size() != r.rail_y.size()) continue;
        ow::ExtraRail er;
        er.points.reserve(r.lat.size());
        for (size_t i = 0; i < r.lat.size(); ++i) er.points.push_back({r.lat[i], r.lon[i]});
        er.rail_y = r.rail_y;
        st->extra.push_back(std::move(er));
    }
    for (const RailSpanInfo &s : in.spans) {
        ow::RailSpan sp;
        sp.kind = s.kind;
        sp.s0 = s.s0;
        sp.s1 = s.s1;
        sp.tracks = s.tracks;
        sp.half_w = s.half_w;
        st->spans.push_back(sp);
    }
    st->base.natural_at = st->natural_at;
    st->base.s_min = in.place_s_min;
    st->base.s_max = in.place_s_max;
    st->base.t_max = in.place_t_max;
    st->base.running_side = in.running_side;
    for (const auto &e : in.cross_excl) {
        ow::CrossingExclusion ex;
        ex.x = e[0];
        ex.z = e[1];
        ex.radius = e[2];
        st->base.crossing_exclusions.push_back(ex);
    }
    for (const auto &q : in.platform_quads) {
        ow::SceneryPlatform sp;
        for (int k = 0; k < 4; ++k) {
            sp.x[k] = q[2 * k];
            sp.y[k] = q[2 * k + 1];
        }
        st->base.platforms.push_back(sp);
    }
    for (const auto &e : in.station_excl) {
        ow::StationExclusion ex;
        ex.x = e[0]; ex.z = e[1]; ex.radius = e[2];
        st->base.station_exclusions.push_back(ex);
    }
    // One-time per-feature route s ranges so each streamed tile builds only its
    // own stretch of scenery.
    ow::build_scenery_index(st->sd, *st->proj, *st->line, st->extra, st->index);
    st->has_index = true;
    return st.release();
}

void scenery_close(SceneryState *st) { delete st; }

bool scenery_window(SceneryState *st, double tile_s0, double tile_s1, double t_max, Output &out) {
    out = Output();
    if (!st || !st->line) return false;
    ow::SceneryOptions so = st->base;
    so.tile_partition = true;
    so.tile_s0 = tile_s0;
    so.tile_s1 = tile_s1;
    if (t_max > 0.0) so.t_max = t_max;
    ow::SceneryScene ss = ow::build_scenery(st->sd, *st->proj, *st->line, st->rail_top_at, st->ground_at, st->extra, st->spans, so,
                                             st->has_index ? &st->index : nullptr);
    fill_scenery_output(ss, out);
    return true;
}

} // namespace owx
