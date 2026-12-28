// Bridge between the world core and the lineside builder (godot/lineside).
//
// This file keeps the lineside / data headers (namespace ow) away from the
// world core headers, supplies a PROJ-free ow::Projection that uses the same
// local metric as the world core, parses the cached Overpass reply into an
// ow::CorridorData, and runs ow::build_lineside() on the driven route.
#include "ow_lineside.hpp"

#include "ow/data.hpp"
#include "ow/lineside.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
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
    std::string t = lower_str(tags.get("tunnel"));
    if (!t.empty() && t != "no" && t != "false" && t != "0") return true;
    std::string c = lower_str(tags.get("covered"));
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

} // namespace

bool build(const Input &in, Output &out) {
    out = Output();
    if (in.lat.size() < 2 || in.lat.size() != in.lon.size() || in.lat.size() != in.rail_y.size()) {
        out.error = "driven line is empty";
        return false;
    }
    ow::Projection proj({in.origin_lat, in.origin_lon});
    ow::CorridorData data = parse_corridor(in.osm_json, ow::Bbox(in.south, in.west, in.north, in.east));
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
    auto rail_at = [&](ow::LatLon p) {
        ow::LocalPoint q = proj.to_local(p);
        double best = 1e30, y = in.rail_y[0];
        for (size_t i = 0; i + 1 < n; ++i) {
            double ax = lp[i].x, ay = lp[i].north, bx = lp[i + 1].x, by = lp[i + 1].north;
            double dx = bx - ax, dy = by - ay;
            double l2 = dx * dx + dy * dy;
            double t = l2 > 1e-12 ? std::clamp(((q.x - ax) * dx + (q.north - ay) * dy) / l2, 0.0, 1.0) : 0.0;
            double ddx = q.x - (ax + dx * t), ddy = q.north - (ay + dy * t);
            double d2 = ddx * ddx + ddy * ddy;
            if (d2 < best) {
                best = d2;
                y = in.rail_y[i] + (in.rail_y[i + 1] - in.rail_y[i]) * t;
            }
        }
        return y;
    };
    ow::HeightFn rail_top_at = rail_at;
    ow::HeightFn ground_at = [&](ow::LatLon p) {
        return in.ground_fn ? in.ground_fn(p.lat, p.lon) : 0.0;
    };

    ow::DrivenLine line(ll, proj, rail_top_at);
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
    copy_mesh(sc.road_mesh, out.road);
    copy_mesh(sc.ramp_mesh, out.ramp);
    copy_mesh(sc.deck_mesh, out.deck);
    copy_mesh(sc.platform_mesh, out.platform);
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
        for (const auto &fb : s.footbridge_world) si.footbridges.push_back({fb.x, fb.y, fb.z});
        out.station_list.push_back(si);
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
    out.diagnoses = sc.diagnostics;
    out.json = sc.to_json();
    out.error.clear();
    return true;
}

} // namespace owx
