// Open World map core: basemap, OSM rail tiles, station search helpers,
// route planner (graph.rs port) and the CPU map painter (map.rs port).
// Pure C++17, no Godot types, no iostreams (Godot 4.8 links its own static
// libstdc++, so C++ stream/locale objects must not cross the boundary).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace owm {

struct LatLon {
    double lat = 0, lon = 0;
};

struct Bbox {
    double south = 0, west = 0, north = 0, east = 0;
    static Bbox around(LatLon a, LatLon b, double margin_deg);
    static Bbox tile_at(double lat, double lon, double step);
    Bbox expand(double margin_deg) const;
    Bbox snap_out(double step) const;
    std::vector<Bbox> tiles(double step) const;
    bool contains(LatLon p) const;
    bool contains_box(const Bbox &o) const;
    bool intersects(const Bbox &o) const;
    bool operator==(const Bbox &o) const {
        return south == o.south && west == o.west && north == o.north && east == o.east;
    }
};

constexpr double TILE_DEG = 0.25;
constexpr double DRIVE_SNAP_STATION_M = 250.0;
constexpr double PREVIEW_SNAP_STATION_M = 2000.0;
constexpr double PREVIEW_SNAP_RAIL_M = 500.0;

struct RailTags {
    std::string railway;
    std::string name;
    bool has_gauge = false;
    double gauge_mm = 0;
    bool gauge_odd = false;
    std::string electrified;
    bool has_tracks = false;
    int tracks = 0;
    bool has_maxspeed = false;
    double maxspeed_kmh = 0;
    std::string usage;
    std::string service;
    bool bridge = false;
    bool tunnel = false;
    int layer = 0;
    long long way_id = 0;

    bool is_drivable() const;
    bool is_live() const;
    bool is_bridge() const { return bridge && layer >= 0; }
    bool is_tunnel() const { return tunnel && layer <= 0; }
    bool is_electrified() const;
    bool gauge_assumed() const { return !has_gauge && !gauge_odd; }
    double cost_penalty() const;
};

struct RailWay {
    RailTags tags;
    std::vector<LatLon> points;
};

struct Station {
    std::string name;
    std::string kind;
    LatLon pos;
    bool from_node = false;  // true for an OSM station point, false for a station area
};

struct Place {
    std::string name;
    LatLon pos;
    int rank = 0;
};

struct RailData {
    std::vector<RailWay> ways;
    std::vector<Station> stations;
    std::vector<Place> places;
    std::vector<Bbox> boxes;

    bool is_empty() const { return ways.empty() && stations.empty(); }
    bool covers(const Bbox &b) const;
    void merge(RailData &&other);
};

struct SearchResult {
    std::string name;
    std::string display_name;
    std::string kind;
    LatLon pos;
    double distance_m = 0;
};

// How far the line runs past the chosen end point where the track data
// continues. The route stops at the data end, or here.
constexpr double ROUTE_OVERRUN_M = 400.0;

struct RoutePlan {
    LatLon start, end;
    // points = trip points (start to end) + the overrun tail past the end.
    std::vector<LatLon> points;
    int trip_point_count = 0;   // points that belong to the start-to-end trip
    double length_m = 0;        // trip length, start to end
    double route_length_m = 0;  // full route length with the tail
    double overrun_m = 0;       // tail length past the end point
    std::vector<std::string> stations;
    double start_snap_m = 0, end_snap_m = 0;
    bool electrified = false;
    double electrified_fraction = 0;
    bool gauge_assumed = false;
    bool has_maxspeed = false;
    double maxspeed_kmh = 0;
    int tracks_max = 1;
    std::vector<std::string> warnings;
    int way_count = 0;
    bool can_drive() const {
        return start_snap_m <= DRIVE_SNAP_STATION_M && end_snap_m <= DRIVE_SNAP_STATION_M;
    }
};

struct RouteError {
    enum Kind { None, TooClose, NoRailNearStart, NoRailNearEnd, NoPath, TooFarFromRail };
    Kind kind = None;
    double nearest_m = 0;
    bool nonstandard_only = false;
    bool start = true;
    double limit_m = 0;
    int components = 0;
    bool has_nearest_connected = false;
    std::string nearest_connected;
    std::string message(const std::string &start_name, const std::string &end_name) const;
};

// Natural Earth basemap (basemap.bin "LTBM1").
struct Basemap {
    struct Ring {
        std::vector<float> lonlat; // pairs lon, lat
    };
    struct Poly {
        std::vector<Ring> rings;
        float bounds[4] = {0, 0, 0, 0}; // min lon, min lat, max lon, max lat
    };
    std::vector<Poly> land, lakes;
    std::vector<Ring> borders;
    std::vector<float> border_bounds; // 4 per ring
    bool parse(const uint8_t *data, size_t len, std::string &error);
    bool loaded() const { return parsed_; }
    bool parsed_ = false;
};

struct RailIndex {
    double cell = 0.02;
    std::unordered_map<uint64_t, std::vector<int>> stations;
    std::unordered_map<uint64_t, std::vector<int>> ways;
    std::vector<int> large_ways;
    size_t key_ways = 0, key_stations = 0, key_boxes = 0;
    bool built = false;
    void rebuild(const RailData &rail);
    bool matches(const RailData &rail) const;
    bool nearest_station(const RailData &rail, LatLon p, double max_m, LatLon &pos, std::string &name, double &dist) const;
    bool nearest_track(const RailData &rail, LatLon p, double max_m, LatLon &pos, double &dist) const;
};

struct PaintInput {
    double center_x = 0.5, center_y = 0.5, zoom = 0.0;
    const Basemap *base = nullptr;
    std::vector<RailWay> ways;
    std::vector<Station> stations;
    std::vector<Place> places;
    std::vector<LatLon> route;
    std::vector<std::string> route_stations;
    bool has_start = false, has_end = false, has_marker = false;
    LatLon start, end, marker;
};

constexpr int MAP_W = 1024;
constexpr int MAP_H = 640;

bool parse_overpass_rail(const std::string &json, const Bbox &bbox, RailData &out, std::string &error);
bool parse_nominatim(const std::string &json, std::vector<SearchResult> &out, std::string &error);
bool plan_route(const RailData &data, LatLon start, LatLon end, const std::string &start_name,
                const std::string &end_name, RoutePlan &out, RouteError &err);
void paint_map(const PaintInput &in, std::vector<uint8_t> &rgba);

double haversine_m(LatLon a, LatLon b);
double nearest_point_on_polyline_m(LatLon p, const std::vector<LatLon> &line, LatLon &out, double &t);
double distance_to_polyline_m(LatLon p, const std::vector<LatLon> &line);
double zoom_to_span(double zoom);
double span_to_zoom(double span);
void lonlat_to_merc(double lon, double lat, double &x, double &y);
void merc_to_lonlat(double x, double y, double &lon, double &lat);
void clamp_center(double &cx, double &cy, double span);
void fit_lonlat(LatLon a, LatLon b, double &cx, double &cy, double &zoom);

// OSM `rail_query` / Nominatim helpers.
std::string rail_query(const Bbox &bbox);
std::string corridor_query(const Bbox &bbox);
std::string nominatim_url(const std::string &query);
std::string url_encode(const std::string &text);
std::string plain_map_error(const std::string &error);

// DEM: decode a Copernicus COG GeoTIFF (full tile bytes) into .owdem (OWDEM001).
bool decode_dem(const uint8_t *tif, size_t len, const std::string &out_path, std::string &error);
bool read_owdem_bounds(const std::string &path, Bbox &out);
bool read_osm_bounds(const std::string &path, Bbox &out);
// Join Overpass JSON part files into one reply (elements deduplicated by type:id).
bool merge_osm_parts(const std::vector<std::string> &paths, const std::string &out_path, std::string &error);

} // namespace owm
