// Plain interface between the world core and the lineside builder
// (level crossings + stations from godot/lineside). No Godot types.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace owx {

struct MeshData {
    std::vector<float> pos; // xyz
    std::vector<float> nrm; // xyz
    std::vector<float> col; // rgb
    std::vector<uint32_t> idx;
    uint32_t vert_count() const { return (uint32_t)(pos.size() / 3); }
    uint32_t tri_count() const { return (uint32_t)(idx.size() / 3); }
};

struct Board {
    std::string name;
    double x = 0, y = 0, z = 0;       // centre of the board panel (world)
    double fx = 0, fy = 0, fz = 1;    // unit vector the board face looks along
};

// One placed tree (instanced by the Godot extension, never baked into a tile mesh).
struct TreeInstance {
    float x = 0.0f, y = 0.0f, z = 0.0f;   // trunk base, world metres
    float yaw = 0.0f;                     // radians about Y
    float height = 10.0f, width = 6.0f;   // metres
    float r = 1.0f, g = 1.0f, b = 1.0f;   // foliage tint
    float seed = 0.0f;                    // per-tree shape seed
    int proto = 0;                        // 0 = broadleaf, 1 = conifer
};

struct CrossInfo {
    double x = 0, y = 0, z = 0; // deck centre (world)
    int tracks = 0;
    double deck_len = 0, deck_w = 0, ramp_grade = 0, flush = 0;
    bool joined = false;
    double dx = 1, dz = 0; // unit road direction at the deck (world)
    std::string road;
};

struct StationInfo {
    std::string name;
    double x = 0, y = 0, z = 0;
    int platforms = 0;
    struct P3 { double x = 0, y = 0, z = 0; };
    struct Plat {
        long long osm_id = 0;
        double s0 = 0, s1 = 0;
        int side = 0, carrier = 0;
        double width = 0, edge = 1.6, length = 0;
        // Station plugin anchor (world metres): platform midpoint on the track
        // at platform top height, unit tangent along travel, unit lateral from
        // the track centre towards the platform side.
        double ax = 0, ay = 0, az = 0;
        double tx = 0, tz = -1;
        double lx = 0, lz = 0;
        // Carrier track centreline samples for curved station plugin placement
        // (five floats each: world x, platform top y, world z, tangent x, z;
        // u = 0 at the platform midpoint, sample i at curve_u0 + i * curve_step).
        double curve_u0 = 0.0, curve_step = 1.0;
        std::vector<float> curve;
    };
    std::vector<Plat> platform_list;
    std::vector<P3> footbridges; // deck centres
};

// Platform of the chosen start station on the driven track, used to stop the
// train with its front at the platform stopping point.
struct StartPlatformInfo {
    bool found = false;
    std::string station;
    long long osm_id = 0;
    double s0 = 0, s1 = 0;
    double stop_s = -1;   // train front distance along the driven line (path s)
    double gap_to_s0 = 0, gap_to_s1 = 0;
};

// A rail bridge (kind 0) or tunnel (kind 1) span on the driven line, arc length in metres.
struct RailSpanInfo {
    int kind = 0;
    double s0 = 0, s1 = 0;
    int tracks = 1;       // tracks through the structure
    double half_w = 0.0;  // structure half width in metres (0 = not measured yet)
};

// One track of the corridor (other than the driven line) with rail-top heights.
struct CorridorRail {
    long long id = 0;                   // OSM way id (0 if unknown)
    std::vector<double> lat, lon, rail_y;
};

struct Input {
    std::string osm_json;               // cached Overpass reply (ways with geometry, nodes)
    double origin_lat = 0, origin_lon = 0;
    double south = 0, west = 0, north = 0, east = 0; // corridor box (metadata)
    // Driven line: route polyline in lat/lon with the rail top height at each point.
    std::vector<double> lat, lon, rail_y;
    // Ground height (metres) at a lat/lon point: the rendered terrain surface.
    std::function<double(double lat, double lon)> ground_fn;
    // Every track in the corridor (all tracks the core built), so platforms and
    // other lineside items can be built for every track, not only the driven line.
    std::vector<CorridorRail> rails;
    // Natural ground height (metres) at a lat/lon point: the bare DEM, used to find
    // where a tunnel bore has hill cover (find_structures).
    std::function<double(double lat, double lon)> natural_fn;
    // Rail bridge / tunnel spans on the driven line (find_structures fills them).
    std::vector<RailSpanInfo> spans;
    // Placement window of the built ground, in metres along the DrivenLine (s) and
    // metres each side of it (t). Scenery is only placed inside this window.
    double place_s_min = 0, place_s_max = 1e12, place_t_max = 420;
    bool build_scenery = true;
    // Running side: -1 = left-hand running (Great Britain), +1 = right-hand
    // (all other countries and unknown). Signals stand on the driver's side.
    int running_side = 1;
    // Lineside results the scenery needs. build() fills them into Output; the
    // streamed world passes them back in for scenery_open().
    std::vector<std::array<double, 3>> cross_excl;     // level crossing centres: x, z, radius (world)
    std::vector<std::array<double, 8>> platform_quads; // platform footprints: 4 (x, north) corners
    // Station plugins: station names whose normal station building is replaced
    // by a plugin model, and the station building exclusion circles
    // (x, z, radius in world metres) computed by build().
    std::vector<std::string> replace_stations;
    std::vector<std::array<double, 3>> station_excl;
};

struct Output {
    MeshData road, ramp, deck, platform, safety, board, bridge, subway;
    // Scenery (godot/scenery): buildings, signals, trees, bushes, barriers, water,
    // roads, rail bridges + tunnels. Counts per source dataset as name/value pairs.
    MeshData s_building, s_signal, s_tree, s_bush, s_barrier, s_water, s_road, s_structure, s_tunnel;
    std::vector<TreeInstance> trees;    // placed trees (instanced by the Godot extension)
    double tree_tris = 0.0;             // full-detail triangle budget of the placed trees
    std::vector<TreeInstance> bushes;   // placed bushes (instanced; proto 0 shrub, 1 gorse, 2 bramble)
    std::vector<TreeInstance> grass;    // placed grass tufts (instanced; proto 0 tuft, 1 clump)
    double bush_tris = 0.0, grass_tris = 0.0;  // full-detail triangle budgets
    std::vector<std::pair<std::string, int>> scenery_stats;
    // Scenery road surface self-check (see godot/scenery/src/roads.cpp).
    int road_surface_verts = 0, road_off_ground = 0, road_off_02 = 0;
    double road_ground_tol = 0.35;
    double road_worst_height_err = 0.0, road_worst_gap = 0.0;
    double road_worst_height_x = 0.0, road_worst_height_z = 0.0, road_worst_height_s = 0.0;
    double road_worst_grade = 0.0, road_worst_grade_change = 0.0;
    double road_worst_grade_x = 0.0, road_worst_grade_z = 0.0, road_worst_grade_s = 0.0;
    double road_worst_step = 0.0;
    double road_worst_step_x = 0.0, road_worst_step_z = 0.0, road_worst_step_s = 0.0;
    std::vector<std::array<double, 3>> signal_marks, building_marks;  // world (x, y, z)
    std::vector<std::array<double, 3>> lamp_marks;                     // platform lamp heads (x, y, z)
    double scenery_tris = 0;
    int rail_bridges = 0, rail_tunnels = 0, tunnel_portals = 0;
    // Level crossing exclusions and platform footprints for the scenery (see Input).
    std::vector<std::array<double, 3>> scen_excl;
    std::vector<std::array<double, 8>> scen_plat_quads;
    std::vector<std::array<double, 3>> station_excl;   // replaced station building circles: x, z, radius
    std::vector<Board> boards;
    std::vector<CrossInfo> cross_list;
    std::vector<StationInfo> station_list;
    StartPlatformInfo start_platform;
    std::vector<std::string> diagnoses; // crossings, stations, skipped items
    std::string json;                   // full lineside report
    int crossings = 0, stations = 0, platforms = 0, footbridges = 0, subways = 0;
    int crossing_tracks_max = 0, crossing_tracks_sum = 0, crossings_joined = 0;
    double worst_flush = 0, worst_ramp_grade = 0;
    std::string error;
};

bool build(const Input &in, Output &out);
// Find the rail bridge / tunnel spans of the driven line from the cached OSM rail
// ways (bridge / tunnel tags) and the natural ground (a tunnel needs hill cover).
bool find_structures(const Input &in, std::vector<RailSpanInfo> &out);

// Streamed scenery (world tiles): open the scenery once for the whole corridor
// (parses the cached OSM scenery layers, the driven line and the lineside
// exclusions from in.cross_excl / in.platform_quads), then build one tile window
// at a time with scenery_window(). Windows [tile_s0, tile_s1) in DrivenLine s are
// half open and each piece of scenery belongs to exactly one window, so tiles
// join at their seams. Safe to call scenery_window() from several threads.
struct SceneryState;
SceneryState *scenery_open(const Input &in);
void scenery_close(SceneryState *st);
bool scenery_window(SceneryState *st, double tile_s0, double tile_s1, double t_max, Output &out);

} // namespace owx
