// Plain interface between the world core and the lineside builder
// (level crossings + stations from godot/lineside). No Godot types.
#pragma once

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
    std::vector<P3> footbridges; // deck centres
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
};

struct Output {
    MeshData road, ramp, deck, platform, safety, board, bridge, subway;
    std::vector<Board> boards;
    std::vector<CrossInfo> cross_list;
    std::vector<StationInfo> station_list;
    std::vector<std::string> diagnoses; // crossings, stations, skipped items
    std::string json;                   // full lineside report
    int crossings = 0, stations = 0, platforms = 0, footbridges = 0, subways = 0;
    int crossing_tracks_max = 0, crossing_tracks_sum = 0, crossings_joined = 0;
    double worst_flush = 0, worst_ramp_grade = 0;
    std::string error;
};

bool build(const Input &in, Output &out);

} // namespace owx
