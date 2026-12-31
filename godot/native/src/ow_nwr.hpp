// Network Rail Track Model (NWR) reader, on-disk spatial index and route
// planner for the Godot C++ core. Pure C++17 (no Godot types).
//
// A Track Model zip holds shapefiles: Railway Links (centre lines between
// nodes), Railway Nodes (link ends) and Waymarks. The zip is read in place,
// never unpacked to disk. The first read builds a small index in the cache
// folder (record boxes plus compact link/node records); later reads of a
// window near the route decode only the records that touch the window, so the
// whole national graph is never held in memory.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ownwr {

struct LatLon {
    double lat = 0.0, lon = 0.0;
};

struct Bbox {
    double south = 0, west = 0, north = 0, east = 0;
    bool valid() const { return north >= south && east >= west; }
    bool intersects(const Bbox& o) const {
        return !(o.east < west || o.west > east || o.north < south || o.south > north);
    }
    Bbox expand(double deg) const { return {south - deg, west - deg, north + deg, east + deg}; }
};

struct Link {
    long long id = 0;          // ASSET_ID or record number
    int zip_index = 0;         // record number in the links layer
    std::string elr;
    std::string track_id;
    double start_ch = 0.0, end_ch = 0.0;
    bool has_ch = false;
    bool has_z = false;
    std::vector<LatLon> pts;
    std::vector<float> z;      // same size as pts when has_z
};

struct Node {
    long long id = 0;
    LatLon pos;
    int valency = 0;           // from the node attribute, else 0
    int degree = 0;            // links that end at this node (filled in a window)
};

struct Info {
    bool ok = false;
    std::string error;
    std::string zip_path;
    std::string index_path;
    std::string prj;
    bool bng = false;          // coordinates were British National Grid
    bool has_z = false;
    bool index_hit = false;
    int links = 0, nodes = 0, switches = 0, diamonds = 0;
    int links_scanned = 0, links_invalid = 0;
    int window_reads = 0;
    long long window_links = 0;
    double last_open_ms = 0.0;
};

// How far the line runs past the chosen end point (the last station or click)
// where the track data continues. The route stops at the data end, or here.
constexpr double ROUTE_OVERRUN_M = 400.0;

struct RoutePlan {
    bool ok = false;
    std::string error;
    // points = trip points (start to end) + the overrun tail past the end.
    std::vector<LatLon> points;
    int trip_point_count = 0;   // points that belong to the start-to-end trip
    double length_m = 0.0;      // trip length, start to end
    double route_length_m = 0.0; // full route length with the tail
    double overrun_m = 0.0;     // tail length past the end point
    double start_snap_m = 0.0, end_snap_m = 0.0;
    int links_used = 0;
    bool can_drive = false;
    bool from_index = false;
};

// One gradient row from a Network Rail Track Gradient table, in percent.
// `start` and `end` are chainage in miles along the ELR track.
struct GradientRow {
    std::string elr;
    std::string track_id;
    double start = 0.0, end = 0.0;
    double grade_pct = 0.0;  // +1.0 = 1 in 100 rising with increasing chainage
};

// One line speed row from a Network Rail speed table, in km/h.
struct SpeedRow {
    std::string elr;
    std::string track_id;
    double start = 0.0, end = 0.0;
    bool has_any = false, has_base = false;
    double base_kmh = 0.0;
    bool has_forward = false, has_backward = false;
    double forward_kmh = 0.0, backward_kmh = 0.0;
};

struct GradientData {
    std::vector<GradientRow> rows;
    std::string source;
};

struct SpeedData {
    std::vector<SpeedRow> rows;
    std::string source;
};

// Read free Network Rail gradient / speed tables in place (no unpacking, no
// downloads): the Track Model zip may hold a Track Gradient / Line Speed DBF or
// CSV layer, and separate *.zip or *.csv / *.dbf files beside it whose name
// holds gradient/grade or speed are read too. Empty rows means none was found.
GradientData load_gradients(const std::string& nwr_zip_path);
SpeedData load_nwr_speeds(const std::string& nwr_zip_path);
bool gradient_at(const std::vector<GradientRow>& rows, const std::string& elr,
                 const std::string& track_id, double chainage, double& grade_pct);
bool speed_at(const std::vector<SpeedRow>& rows, const std::string& elr,
              const std::string& track_id, double chainage, bool forward, double& kmh);

class Store {
public:
    Store();
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    // Open a Track Model zip. Builds or reuses the on-disk index in cache_dir.
    bool open(const std::string& zip_path, const std::string& cache_dir);
    void close();
    bool ready() const;
    const Info& info() const;
    const std::string& zip_path() const;
    const std::string& error() const;

    // Decode only the links / nodes whose boxes touch the window.
    std::vector<Link> links_in(const Bbox& b);
    std::vector<Node> nodes_in(const Bbox& b);

    // Plan a route along NWR links from the nearest point to start to the
    // nearest point to end. Reads only the links in a growing window around
    // the line between the two points.
    RoutePlan plan(LatLon start, LatLon end);
    // True when the store's index table holds any link that touches b.
    bool has_links_in(const Bbox& b);

    static double haversine_m(LatLon a, LatLon b);
    static std::string status_text(const Info& info);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ownwr
