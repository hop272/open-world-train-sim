// Open World Train Sim - lineside builder (level crossings and stations).
//
// Builds from map tags only:
//   * Level crossings where a drivable road meets the driven rail line at
//     grade (no bridge or tunnel tag on the road or the rail). Flat deck
//     flush with the rail head, one continuous deck over all tracks, road
//     ramps no steeper than 1 in 25 on both approaches, road joined on both
//     sides. No crossings on road bridges, footways, cycleways or sidings.
//   * Stations from OSM station/platform tags: platform top 0.9 m above the
//     rail top of its own track, edge 1.60 m from that track's centre line,
//     white safety line, platform on its mapped side and offset, clear of
//     other lines and roads, one name board per station. Platforms of every
//     track in the corridor are built (the driven line and every extra track
//     the core supplies). Footbridges and subways only from tagged ways and
//     clear of the loading gauge.
//
// All geometry is in Godot world metres: x = east, y = up, z = -north.

#pragma once

#include "ow/data.hpp"

#include <functional>
#include <string>
#include <vector>

namespace ow {

using HeightFn = std::function<double(LatLon)>;

// Simple indexed triangle mesh with position, normal and vertex colour.
struct Mesh {
  std::vector<float> positions;  // xyz
  std::vector<float> normals;    // xyz
  std::vector<float> colors;     // rgba
  std::vector<std::uint32_t> indices;

  bool empty() const { return indices.empty(); }
  void clear();
  // Vertex colour is RGBA: rgb albedo tint, a the surface class (0 brick,
  // 0.5 stone, 1 render on walls; 0 slate, 1 tile on roofs).
  std::uint32_t add_vertex(const Vec3& p, const Vec3& n, float r, float g, float b, float a = 1.0f);
  void add_tri(std::uint32_t a, std::uint32_t b, std::uint32_t c);
  void add_quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float cr, float cg,
                float cb, float ca = 1.0f);
  void add_quad_double(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float cr,
                       float cg, float cb);
  // Axis-aligned-in-frame box: centre, unit axes u/v/w, half sizes hu/hv/hw.
  void add_box(const Vec3& center, const Vec3& u, const Vec3& v, const Vec3& w, double hu,
               double hv, double hw, float r, float g, float bl);
  void append(const Mesh& other);
};

// The driven rail line: an ordered polyline with arc length in metres and
// the rail top height at any point.
class DrivenLine {
 public:
  DrivenLine() = default;
  DrivenLine(std::vector<LatLon> points, const Projection& proj, HeightFn rail_top_at);
  bool valid() const { return pts_.size() >= 2; }
  double length() const { return total_; }
  const std::vector<LatLon>& latlons() const { return latlons_; }
  const std::vector<LocalPoint>& points() const { return pts_; }

  struct Hit {
    double s = 0.0;        // arc length from the start, metres
    double offset = 0.0;   // signed perpendicular offset, + = left of travel
    LocalPoint foot;       // nearest point on the line
    double tx = 0.0, ty = 0.0;  // unit tangent (east, north)
    double dist = 0.0;     // |offset|
    bool ok = false;
  };
  Hit project(LocalPoint p) const;
  // Point on the line at arc length s, clamped. Optional tangent out.
  LocalPoint at(double s, double* tx = nullptr, double* ty = nullptr) const;
  double rail_top_at_s(double s) const;
  double rail_top_at_latlon(LatLon p) const { return rail_top_at_ ? rail_top_at_(p) : 0.0; }
  double heading_at(double s) const;  // radians, 0 = north, clockwise

 private:
  std::vector<LatLon> latlons_;
  std::vector<LocalPoint> pts_;
  std::vector<double> cum_;  // cumulative length at each point
  std::vector<double> top_;  // rail top height at each point (smoothed)
  const Projection* proj_ = nullptr;
  HeightFn rail_top_at_;
  double total_ = 0.0;
  // Hint grid for project(): for every cell of the line's bounding box, the
  // segment nearest to the cell centre. Built once in the constructor; project()
  // is const and safe to call from several threads.
  double gc_ = 48.0;             // cell size (metres)
  double gx0_ = 0.0, gy0_ = 0.0; // grid origin (local metres)
  int gnx_ = 0, gny_ = 0;        // grid cells in x (east) and y (north)
  std::vector<int> ghint_;       // segment index per cell (gnx*gny entries)
};

struct LinesideOptions {
  double rail_gauge_m = 1.435;
  double platform_height_m = 0.90;       // platform top above rail top
  double platform_edge_m = 1.60;         // edge from track centre line
  double platform_default_width_m = 3.0;
  double platform_min_width_m = 0.80;
  double platform_max_width_m = 8.0;
  double safety_line_width_m = 0.15;
  double safety_line_inset_m = 0.30;     // from the platform edge
  double ramp_max_grade = 0.04;          // 1 in 25
  double crossing_margin_m = 2.0;        // deck past the outer rail
  double crossing_shoulder_m = 0.75;     // deck past the road edge
  double crossing_min_angle_deg = 12.0;  // below this the road runs along the rail
  double loading_gauge_m = 4.80;         // footbridge underside above rail top
  double footbridge_width_m = 2.4;
  double footbridge_thickness_m = 0.30;
  double footbridge_parapet_m = 1.0;
  double subway_clearance_m = 2.60;      // headroom under the rail
  double subway_cover_m = 1.20;          // track foundation below rail top
  double station_reach_m = 80.0;         // station node to driven line
  double platform_reach_m = 22.0;        // platform to driven line
  double platform_clearance_m = 1.60;    // clearance from other rails / 0.4 from roads
  double footbridge_reach_m = 120.0;     // tagged way to a station
  bool build_crossings = true;
  bool build_stations = true;
};

struct CrossingResult {
  long long road_id = 0;
  long long rail_id = 0;               // driven rail way id (or 0)
  std::string road_name;
  std::string road_kind;
  LatLon pos;
  Vec3 world;
  std::vector<long long> rail_ids;     // all tracks under the deck
  int track_count = 0;
  double rail_top_y = 0.0;
  double deck_top_y = 0.0;
  double flush_error_m = 0.0;
  double deck_length_m = 0.0;          // along the road
  double deck_width_m = 0.0;           // across the road
  double max_ramp_grade = 0.0;
  double ramp_length_a_m = 0.0, ramp_length_b_m = 0.0;
  bool road_joined_both_sides = false;
  double crossing_angle_deg = 0.0;
  Vec3 road_dir;                        // unit, world
  std::vector<LatLon> road_centre;      // joined centre line through the crossing
  std::vector<Vec3> road_centre_world;
};

struct PlatformResult {
  long long osm_id = 0;
  double s0 = 0.0, s1 = 0.0;           // arc length on the driven line
  int side = 0;                        // +1 left of travel, -1 right
  double width_m = 0.0;
  double edge_m = 1.60;
  double top_y_min = 0.0, top_y_max = 0.0;
  double mapped_offset_m = 0.0;
  double mapped_width_m = 0.0;
  int carrier = 0;                     // 0 = driven line, 1.. = extra track index + 1
  // Placement anchor for station plugins, in world metres (x east, y up,
  // z south): the platform midpoint on the carrier track at platform top
  // height, the unit tangent in the direction of travel and the unit lateral
  // pointing from the track centre towards the platform side.
  Vec3 anchor_world;
  Vec3 tangent_world;
  Vec3 lateral_world;
  // Carrier track centreline samples for station plugins that follow the
  // track curve. Each sample is five floats: world x, platform top y, world z,
  // unit world tangent x, unit world tangent z. u = 0 is the platform midpoint
  // (s = 0.5 * (s0 + s1) on the carrier track); samples sit at
  // curve_u0 + i * curve_step metres along the track.
  double curve_u0 = 0.0;
  double curve_step = 1.0;
  std::vector<float> curve;
};

struct StationResult {
  long long station_id = 0;
  std::string name;
  LatLon pos;
  Vec3 world;
  std::vector<PlatformResult> platforms;
  int board_count = 0;
  Vec3 board_world;
  Vec3 board_facing;   // unit vector the board face looks along
  std::string board_name;
  int footbridges = 0;
  int subways = 0;
  std::vector<Vec3> footbridge_world;  // deck centre of each footbridge at this station
  std::vector<std::string> notes;
};

struct LinesideScene {
  Mesh road_mesh;         // road approaches beyond the ramps + ramps
  Mesh deck_mesh;         // flat crossing decks, top flush with the rail head
  Mesh ramp_mesh;         // ramp surfaces on the road approaches
  Mesh platform_mesh;     // platform bodies and tops
  Mesh safety_line_mesh;  // white platform safety lines
  Mesh board_mesh;        // station name boards
  Mesh bridge_mesh;       // footbridges
  Mesh subway_mesh;       // subways
  std::vector<CrossingResult> crossings;
  std::vector<StationResult> stations;
  std::vector<std::array<double, 3>> lamp_marks;  // platform lamp heads, world (x, y, z)
  std::vector<std::string> diagnostics;
  std::string to_json() const;
  bool write_json(const std::string& path) const;
};

// Another track in the corridor: polyline plus the rail-top height at each point.
struct ExtraRail {
  std::vector<LatLon> points;
  std::vector<double> rail_y;
};

// Build crossings and stations from corridor data, the driven rail line and
// height functions. rail_top_at returns the rail head top elevation (metres
// above sea level) at a point; ground_at returns the ground surface elevation.
// extra_rails are the other tracks of the corridor (for their platforms).
LinesideScene build_lineside(const CorridorData& data, const Projection& proj,
                             const DrivenLine& line, HeightFn rail_top_at, HeightFn ground_at,
                             const LinesideOptions& opt = LinesideOptions(),
                             const std::vector<ExtraRail>& extra_rails = {});

void build_crossings(const CorridorData& data, const Projection& proj, const DrivenLine& line,
                     HeightFn rail_top_at, HeightFn ground_at, const LinesideOptions& opt,
                     LinesideScene& scene);
void build_stations(const CorridorData& data, const Projection& proj, const DrivenLine& line,
                    HeightFn rail_top_at, HeightFn ground_at, const LinesideOptions& opt,
                    LinesideScene& scene, const std::vector<ExtraRail>& extra_rails = {});

// Road width in metres from tags (0 if unknown).
double road_width_m(const Road& road);

// Station name key: lower case, punctuation and spacing ignored, and the
// words "railway", "station" and "halt" dropped at the end. So "Stirling",
// "STIRLING" and "Stirling Railway Station" share one key. The station plugin
// matcher in the game uses the same rule.
std::string normalize_station_name(const std::string& raw);

}  // namespace ow
