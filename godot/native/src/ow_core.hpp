// Open World Train Sim - Godot 4 C++ core (world owner).
// Pure C++ (no Godot types): data load, ground, track, junctions.
#pragma once

#include <array>
#include <condition_variable>
#include <thread>
#include <cstdint>
#include <functional>
#include <memory>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include "ow_lineside.hpp"

namespace ow {

struct Vec2 {
    double x = 0, z = 0; // x = east metres, z = south metres
};
struct Vec3 {
    double x = 0, y = 0, z = 0;
};

struct MeshBuf {
    std::vector<float> pos; // xyz
    std::vector<float> nrm; // xyz
    std::vector<float> uv;  // uv
    std::vector<float> col; // optional rgba per vertex (4 floats; empty = none)
    std::vector<uint32_t> idx;
    void add_vertex(const Vec3 &p, const Vec3 &n, float u, float v) {
        pos.push_back((float)p.x); pos.push_back((float)p.y); pos.push_back((float)p.z);
        nrm.push_back((float)n.x); nrm.push_back((float)n.y); nrm.push_back((float)n.z);
        uv.push_back(u); uv.push_back(v);
    }
    void add_color(float r, float g, float b, float a) {
        col.push_back(r); col.push_back(g); col.push_back(b); col.push_back(a);
    }
    void add_tri(uint32_t a, uint32_t b, uint32_t c) { idx.push_back(a); idx.push_back(b); idx.push_back(c); }
    void add_quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { add_tri(a, b, c); add_tri(a, c, d); }
    uint32_t vert_count() const { return (uint32_t)(pos.size() / 3); }
    uint32_t tri_count() const { return (uint32_t)(idx.size() / 3); }
};

struct WorldConfig {
    std::string cache_dir;
    std::string area;          // cache name, e.g. "tuebingen" -> osm_<area>.json
    double start_lat = 0, start_lon = 0;
    double heading_deg = 90;   // 0 = north, 90 = east
    double back = 200;         // metres loaded behind the start point
    double ahead = 1100;       // metres loaded ahead of the start point
    double ground_half = 420;  // metres each side of the route for the ground mesh
    double track_half = 330;   // metres each side of the route for loaded track
    // Ground rules (general, no place data):
    double flat_half = 2.6;        // flat formation strip each side of every centre line (ballast toe)
    double side_slope = 2.5;       // 1 : 2.5 side slope (run per unit rise)
    double slope_width_cap = 220;  // widest graded side slope in metres (kept for config compatibility)
    double ground_cell = 2.5;      // ground grid step along the route and in the outer band (metres)
    double ground_fine_cell = 1.5; // ground grid step across the route in the fine band near the tracks
    double ground_fine_half = 100.0; // half width of the fine band each side of the route (metres)
    double underside_below = 5.0;  // underside sits this far below natural ground
    double join_radius = 28.0;     // a loose track end nearer than this to another track joins it
    // Track cross-section (metres):
    double gauge = 1.435;
    double rail_height = 0.17;
    double sleeper_len = 2.6;
    double sleeper_spacing = 0.65;
    double ballast_top_half = 1.70;
    double ballast_bottom_half = 2.45;
    double ballast_depth = 0.67;   // formation is rail top minus this
    double rail_level = -1e9;      // optional fixed rail level for all tracks
    // Streaming tile length in metres (rounded to a multiple of ground_cell).
    double tile_len = 500.0;
    // Optional planned route polyline (lat/lon pairs, start to end). When set,
    // the world route follows this polyline instead of walking the rails from
    // the start point in the heading direction. The polyline may carry an
    // overrun tail past the chosen destination; route_trip_end is that
    // destination (the map end point). lat > 90 means "same as the last point".
    std::vector<double> route_lat, route_lon;
    double route_trip_end_lat = 1e9, route_trip_end_lon = 1e9;
    // Network Rail Track Model zip and map source: "all" (NWR > OS > OSM),
    // "nwr" (NWR rail + DEM terrain, OpenStreetMap for stations, signals and
    // lineside only), "osm" (OSM only).
    std::string nwr_zip;
    std::string map_source = "all";
    // Default line limit in km/h where the route has no speed data.
    double default_limit_kmh = 160.0;
    // Route data tiles (lazy pipeline): build from the start-area OSM tiles
    // only, take the rail graph and structures from rail_osm_file, and apply
    // the other route tiles while driving (queue_osm_tile).
    bool lazy_data = false;
    std::vector<std::string> start_osm_files; // paths of the start-area OSM tile files
    std::vector<double> start_osm_bounds;     // 4 per file: lat0, lon0, lat1, lon1 (route bounds)
    std::vector<int> start_osm_index;         // tile index per start file
    std::string rail_osm_file;                // merged rail-only OSM JSON covering the route
    // Running side. Empty = decide from the route data: the NWR Track Model
    // (Great Britain) or OpenStreetMap operator/network/country tags. An ISO
    // country code or name here (or in the OW_COUNTRY environment variable)
    // overrides the data. Great Britain runs on the left, every other
    // country and an unknown country run on the right.
    std::string country;
    // Station plugin names whose normal station building is replaced by a
    // plugin model. Empty = draw every station the normal way.
    std::vector<std::string> station_replace;
};

struct WorldStats {
    int ways = 0, edges = 0, track_edges = 0, connector_edges = 0;
    int loose_ends = 0, near_joins = 0, shared_junctions = 0, dead_ends = 0;
    int frogs = 0, check_rails = 0, buffer_stops = 0;
    int osm_buffer_stops = 0, osm_buffer_stop_nodes = 0;
    double route_len = 0, track_len = 0, ground_tris = 0, track_tris = 0;
    double dem_min = 0, dem_max = 0, rails_min = 0, rails_max = 0;
    double cut_max = 0, fill_max = 0;
    int land_areas = 0, water_areas = 0, water_beds = 0, building_pads = 0, road_beds = 0;
    double dem_smooth_passes = 3;  // opening-min, opening-max, Gaussian roll
    double ground_slope_max = 0;   // steepest emitted ground triangle (rise / run)
    double ground_slope_s = 0, ground_slope_t = 0;
    int ground_quads_skipped = 0;  // folded quads skipped inside curves
    // Lineside (level crossings, stations) from the lineside builder.
    int crossings = 0, stations = 0, platforms = 0, footbridges = 0, subways = 0;
    int crossing_tracks_max = 0, crossing_tracks_sum = 0, crossings_joined = 0;
    int station_boards = 0;
    double worst_flush = 0, worst_ramp_grade = 0, lineside_tris = 0;
    // Whole-corridor mesh totals (same totals the streaming tiles add up to).
    double ground_verts = 0, ballast_tris = 0, sleeper_tris = 0, rail_tris = 0, steel_tris = 0, buffer_tris = 0;
    // Network Rail Track Model (NWR) use.
    int nwr_active = 0;                  // 1 when NWR supplied rail for this world
    int nwr_links_loaded = 0;            // links read in the corridor window
    int nwr_links_dropped_osm = 0;       // OSM rail edges dropped as duplicates of NWR
    int nwr_switches_found = 0, nwr_switches_used = 0, nwr_switches_fallback = 0;
    int nwr_profile_source = 0;          // 0 = DEM smooth, 1 = NWR link heights, 2 = DEM along NWR links, 3 = mix
    int nwr_profile_links = 0;           // NWR links matched on the route
    int nwr_profile_joints = 0;
    double nwr_grad_min_pct = 0, nwr_grad_max_pct = 0, nwr_joint_step_max_pct = 0;
    // Running side: -1 = left-hand running (Great Britain), +1 = right-hand
    // (every other country and an unknown country).
    int running_side = 1;
    std::string running_country;         // country code used, empty = unknown
    double running_shift_max = 0.0;      // largest lateral move onto the running line
    int running_samples = 0;
    int running_parallel_left = 0;       // route samples with another running line on the left
    int running_parallel_right = 0;      // route samples with another running line on the right
    int running_parallel_none = 0;       // single-track samples
};

// Geometry for one streamed tile: all meshes in world metres for the tile's
// stretch of the route. Each tile is built from the global that prepare_stream()
// computed, so shared tile edges match exactly.
struct TileGeom {
    MeshBuf ground, ground_shell, ballast, sleepers, rails, steel, buffers;
    owx::MeshData road, ramp, deck, platform, safety, board, bridge, subway;
    // Scenery of this tile (streamed): buildings, signals, trees, bushes, barriers,
    // water, scenery roads, rail bridges + tunnels, with the tile's scenery counts.
    owx::MeshData s_building, s_signal, s_tree, s_bush, s_barrier, s_water, s_road, s_structure, s_tunnel;
    std::vector<owx::TreeInstance> s_trees;  // instanced trees of this tile (not baked)
    double tree_tris = 0.0;                  // full-detail triangle budget of s_trees
    std::vector<owx::TreeInstance> s_bushes;  // instanced bushes of this tile
    std::vector<owx::TreeInstance> s_grass;   // instanced grass tufts of this tile
    double bush_tris = 0.0, grass_tris = 0.0; // full-detail triangle budgets
    std::vector<std::pair<std::string, int>> scenery_stats;  // this tile's scenery counts
    // Scenery road surface self-check of this tile (worst values and location).
    int road_surface_verts = 0, road_off_ground = 0, road_off_02 = 0;
    double road_ground_tol = 0.35;
    double road_worst_height_err = 0.0, road_worst_gap = 0.0;
    double road_worst_height_x = 0.0, road_worst_height_z = 0.0, road_worst_height_s = 0.0;
    double road_worst_grade = 0.0, road_worst_grade_change = 0.0;
    double road_worst_grade_x = 0.0, road_worst_grade_z = 0.0, road_worst_grade_s = 0.0;
    double road_worst_step = 0.0;
    double road_worst_step_x = 0.0, road_worst_step_z = 0.0, road_worst_step_s = 0.0;
    std::vector<std::array<double, 3>> s_signal_marks, s_building_marks;
    double scenery_tris = 0.0;
    int rail_bridges = 0, rail_tunnels = 0, tunnel_portals = 0;
    std::vector<int> boards; // indices into World::boards
    int index = -1;
    int size_bytes() const;
};

class World {
public:
    WorldConfig cfg;
    WorldStats stats;
    std::string error;

    MeshBuf ground;      // top surface
    MeshBuf ground_shell; // skirt + underside (closed solid)
    MeshBuf ballast;
    MeshBuf sleepers;
    MeshBuf rails;
    MeshBuf steel;       // frog blocks, check rails
    MeshBuf buffers;     // buffer stop paintwork
    // Lineside meshes (vertex colour, world metres) and the station name boards.
    owx::MeshData road, ramp, deck, platform, safety, board, bridge, subway;
    // Scenery meshes (vertex colour): buildings, signals/masts/wires, trees, bushes,
    // barriers/furniture, water, scenery roads, rail bridges + tunnels. In the streamed
    // world every tile builds its own scenery; these whole-corridor meshes stay empty
    // and only the whole-corridor totals (s_mesh_tris, scenery_tris, counts, marks)
    // are kept for stats and scenery_info().
    owx::MeshData s_building, s_signal, s_tree, s_bush, s_barrier, s_water, s_road, s_structure, s_tunnel;
    std::array<int, 9> s_mesh_tris{};  // whole-corridor triangle counts of the 9 scenery meshes
    double grass_tris = 0.0;           // instanced grass triangle budget (trees, bushes in s_mesh_tris)
    std::vector<std::pair<std::string, int>> scenery_stats;  // counts per source dataset
    // Whole-corridor scenery road surface self-check (sums of vertex counts and
    // off-ground counts, worst error / grade / step with the place they occur).
    int road_surface_verts = 0, road_off_ground = 0, road_off_02 = 0;
    double road_ground_tol = 0.35;
    double road_worst_height_err = 0.0, road_worst_gap = 0.0;
    double road_worst_height_x = 0.0, road_worst_height_z = 0.0, road_worst_height_s = 0.0;
    double road_worst_grade = 0.0, road_worst_grade_change = 0.0;
    double road_worst_grade_x = 0.0, road_worst_grade_z = 0.0, road_worst_grade_s = 0.0;
    double road_worst_step = 0.0;
    double road_worst_step_x = 0.0, road_worst_step_z = 0.0, road_worst_step_s = 0.0;
    std::vector<std::array<double, 3>> s_signal_marks, s_building_marks, s_lamp_marks;  // world (x, y, z)
    std::vector<owx::RailSpanInfo> spans;                    // rail bridges and tunnels on the route
    std::string scenery_note;
    std::string source_report;   // plain words: which source supplied route, other rails, terrain
    std::string nwr_note;        // NWR window reads, switch nodes, profile method
    double scenery_tris = 0.0;
    int rail_bridges = 0, rail_tunnels = 0, tunnel_portals = 0;
    std::vector<owx::Board> boards;
    std::vector<owx::CrossInfo> cross_list;
    std::vector<owx::StationInfo> station_list;
    owx::StartPlatformInfo start_platform;
    std::string lineside_note;

    // Route (drivable main path found in the track graph from the start point).
    struct RoutePoint { double s; Vec2 p; };
    std::vector<RoutePoint> route;

    ~World();
    void reset();
    bool load_and_build(const WorldConfig &c);
    bool load_data();
    void build_route();
    void build_ground();
    void build_track();
    void build_lineside();

    // Optional loading progress callback (stage name, 0..1 phase progress,
    // detail text). Called from prepare_stream(), which may run on a worker
    // thread.
    std::function<void(const std::string &, double, const std::string &)> on_progress;

    // Streaming: prepare_stream() loads the real data once, finds the whole
    // route and turns the corridor into fixed-length tiles along it. It builds
    // the global height field and the lineside scene; no per-tile mesh yet.
    // build_tile_geom(k) then builds one tile's geometry and is safe to call
    // from worker threads at the same time for different tiles.
    bool prepare_stream(const WorldConfig &c);
    int tile_count() const;
    double tile_len() const;
    double tile_start() const;
    int tile_of_s(double s) const;
    // Editable tile overrides: per stream tile bit mask (1 ground, 2 buildings,
    // 4 roads, 8 track detail). Generated layers are skipped for set bits.
    void set_tile_override(int k, int mask);
    void clear_tile_overrides();
    int tile_override_mask(int k) const;
    // Route s of the nearest route point within max_dist, or -1 when farther.
    double route_s_near(double x, double z, double max_dist) const;
    // Stations loaded so far (start area plus applied route data tiles), as a
    // copy under the data lock; safe to call while route data tiles apply.
    std::vector<owx::StationInfo> stations_snapshot() const;
    void build_tile_geom(int k, TileGeom &out) const;

    // Lazy route data tiles: queue one OSM tile (Overpass JSON file on disk).
    // A worker thread reads and applies it under the data lock: ground
    // features, ground rows of its route stretch, lineside and scenery.
    void queue_osm_tile(int index, const std::string &path, double lat0, double lon0,
                        double lat1, double lon1);
    void apply_osm_tile_file(int index, const std::string &path, double lat0, double lon0,
                             double lat1, double lon1);
    int osm_tiles_applied() const;
    int osm_tiles_pending() const;
    // Tiles whose geometry must be rebuilt after data changes; clears the list.
    std::vector<int> take_dirty_tiles();
    void shutdown_data_thread();

    // Route speed limit and gradient profiles from free data (OSM tags and
    // Network Rail gradient/speed tables). Aligned with route_polyline(1.0).
    // Speed 0 means no speed data (caller keeps its default limit).
    // Grade -999 means no real gradient data (caller keeps the terrain fit).
    std::vector<float> route_speed_profile() const;
    std::vector<float> route_grade_profile() const;
    std::string speed_report_text() const;
    std::string gradient_report_text() const;

    // Helpers used by the Godot wrapper for cameras.
    double rail_level_at_s(double s) const;
    bool route_frame(double s, Vec2 &p, Vec2 &dir, Vec2 &lat_dir) const;
    Vec3 rail_point(double s, double lateral, double above_rail) const;
    double natural_height(double x, double z) const;
    double ground_height(double x, double z) const; // built grid, bilinear (equals the rendered terrain)
    double ground_base(double x, double z) const;   // filtered DEM + track rule, no features
    void pad_check(int *count, double *worst, double *x, double *z) const;
    double ground_rule(double x, double z) const;

    // Curve proof: angle change per joint along the route before and after
    // smoothing, plus route/track gap and span seam error.
    struct CurveProofResult {
        double max_angle_before = 0.0, max_angle_after = 0.0, mean_angle_after = 0.0;
        double max_route_track_gap = 0.0, max_span_s_error = 0.0;
        double bend_s = 0.0, tight_s = 0.0;
        double window_max_before = 0.0, window_max_after = 0.0;
        int joints = 0;
        std::vector<double> before, after, tight_before, tight_after;
        // NWR link geometry fit: worst corner and worst distance to the
        // measured NWR link points, before (raw chords) and after (final).
        double nwr_route_dev_after = 0.0;
        double nwr_plan_angle_before = 0.0;
        double nwr_track_angle_before = 0.0, nwr_track_angle_after = 0.0;
        double nwr_track_dev_after = 0.0;
        double nwr_connector_angle_after = 0.0;
        int nwr_measured_points = 0, nwr_track_joints_before = 0, nwr_track_joints_after = 0, nwr_connectors = 0;
        double nwr_joint_angle_before = 0.0, nwr_joint_angle_after = 0.0;
        // Rail centreline (the driven track, not the route): turn between
        // successive 1 m track samples, worst joint and its curve radius.
        double rail_max_angle = 0.0, rail_mean_angle = 0.0, rail_min_radius = 0.0, rail_s = 0.0, rail_gap = 0.0;
        double rail_turn_sum = 0.0;
        int rail_samples = 0, rail_switches = 0;
    };
    CurveProofResult curve_proof(double s0, double s1) const;

    struct Impl;
    Impl *impl_ = nullptr;
    struct StreamData;
    StreamData *stream_ = nullptr;

    // Lazy whole-corridor totals: build_tile_geom() adds each tile's numbers
    // once, under this lock, as the tiles are built while the train drives.
    mutable std::shared_ptr<std::mutex> acc_mu_ = std::make_shared<std::mutex>();
    mutable std::vector<char> tile_counted_;
    mutable std::vector<int> tile_override_masks;

    // Lazy route data tiles state.
    mutable std::shared_mutex data_mu_;   // shared: tile geometry builds; unique: data apply
    mutable std::mutex row_mu_;           // serialises lazy ground row computation
    struct DataTileJob { int index; std::string path; double lat0, lon0, lat1, lon1; };
    std::thread data_thread_;
    mutable std::mutex data_job_mu_;
    std::deque<DataTileJob> data_jobs_;
    mutable int data_applied_ = 0;
    bool data_busy_ = false;              // a popped job is being read and applied
    mutable std::vector<int> dirty_tiles_;
    bool data_thread_started_ = false;
    bool data_stop_ = false;
    std::condition_variable data_cv_;
};

} // namespace ow
