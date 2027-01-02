// Open World Train Sim - scenery builder.
//
// Lineside items from real OpenStreetMap data, beyond the level crossings and
// station platforms of godot/lineside:
//   * buildings (houses, sheds, halls, churches ...) with roofs, chimneys and
//     windows, standing on the built ground;
//   * signals, catenary masts and wires;
//   * trees, bushes, hedges, scrub and woodland;
//   * walls, fences, guard rails, street lamps, traffic signals, furniture;
//   * water areas and rivers/canals;
//   * roads (asphalt, gravel, dirt, footpaths) outside the level crossings;
//   * rail bridges (deck, parapets, abutments, piers) and tunnels (dark bore,
//     stone portal headwalls, track inside the bore).
//
// All geometry is in Godot world metres: x = east, y = up, z = -north.
// Rules follow the Rust Open World mode (main-rc): real data only, nothing on
// the track, nothing floating.

#pragma once

#include "ow/data.hpp"
#include "ow/lineside.hpp"
#include "ow/scenery_consts.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ow {


// A bridge or tunnel span on the driven line, arc length in metres along the DrivenLine.
struct RailSpan {
  int kind = 0;  // 0 = bridge, 1 = tunnel
  double s0 = 0.0, s1 = 0.0;
  std::string name;
  int tracks = 1;      // tracks carried by the bridge (measured from the corridor tracks)
  double half_w = 0.0; // deck half width in metres (0 = the single-track default)
};

// ----------------------------------------------------------------- raw layers

struct BuildingOutline {
  long long id = 0;
  bool part = false;  // building:part (not a whole building)
  std::vector<LatLon> outer;
  std::vector<std::vector<LatLon>> holes;
  Tags tags;
};

struct AreaFeature {          // water, woodland, scrub, farmland, park, ...
  long long id = 0;
  std::string kind;           // natural=water, landuse=forest, leisure=park, ...
  std::vector<LatLon> outer;
  std::vector<std::vector<LatLon>> holes;
  Tags tags;
};

struct LineFeature {          // barrier, waterway, highway, railway way
  long long id = 0;
  std::string kind;           // barrier=wall, waterway=river, highway=residential, railway=rail
  std::string sub;            // second tag of interest (bridge/tunnel flag text, surface, ...)
  bool closed = false;
  bool bridge = false, tunnel = false, covered = false;
  int layer = 0;
  std::vector<LatLon> points;
  Tags tags;
};

struct TreeFeature {
  long long id = 0;
  LatLon pos;
  std::string species;        // leaf_type / genus / species / kind from tags
  double height = 0.0;        // tagged height (0 = unknown)
  Tags tags;
};

struct ItemFeature {          // lamps, traffic signals, furniture, gantries, masts
  long long id = 0;
  LatLon pos;
  std::string kind;
  Tags tags;
};

struct SceneryData {
  std::vector<BuildingOutline> buildings;
  std::vector<AreaFeature> areas;
  std::vector<LineFeature> water_lines, barriers, roads, rail_ways;
  std::vector<TreeFeature> trees;
  std::vector<ItemFeature> items;
};

// Streamed tiles: per-feature route s ranges and the corridor electrification
// flag, computed once from the full data so each tile can skip features that
// cannot touch its window. Indexes align with the SceneryData lists; extra_rails
// aligns with the extra rail list passed to build_scenery().
struct SceneryIndex {
  std::array<float, 2> none{0.0f, 0.0f};
  std::vector<std::array<float, 2>> buildings, areas, water_lines, barriers, roads, rail_ways, trees, items,
      extra_rails;
  bool electrified = false;
};
void build_scenery_index(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                         const std::vector<ExtraRail>& extra_rails, SceneryIndex& out);

// Parse the scenery layers from a cached Overpass reply (ways with geometry, nodes,
// relations with member geometry). Missing layers give empty lists.
void parse_scenery_layers(const std::string& json, SceneryData& out);

// ----------------------------------------------------------------- options

struct CrossingExclusion {
  double x = 0.0, z = 0.0;  // world (east, -north)
  double radius = 12.0;
};

// A station whose normal station building is replaced by a station plugin: OSM
// buildings of station kind within radius of (x, z) are not drawn.
struct StationExclusion {
  double x = 0.0, z = 0.0;  // world (east, -north)
  double radius = 150.0;
};

// A convex station platform footprint patch in world local coordinates (x east, y north),
// corners in order. Every track's platforms are passed so signals and masts stay off them.
struct SceneryPlatform {
  double x[4] = {0, 0, 0, 0};
  double y[4] = {0, 0, 0, 0};
};

struct SceneryOptions {
  double clearance_half_m = scenery_const::kClearanceHalf;
  double s_min = 0.0, s_max = 1e12;  // corridor range along the driven line (metres)
  double t_max = 420.0;              // placement range each side of the line (metres)
  // Streamed tiles: when true, every piece of scenery is built by exactly one tile
  // window [tile_s0, tile_s1) in DrivenLine s (half open); s_min/s_max stay the
  // corridor limits. Whole items (buildings, water areas, point items) belong to
  // the tile that owns their centre; continuous pieces (road and stream quads,
  // wires, bridge and tunnel rings) belong to the tile that owns their midpoint,
  // so neighbouring tiles join with identical vertices.
  bool tile_partition = false;
  double tile_s0 = 0.0, tile_s1 = 1e12;
  double vegetation_density = 0.75;  // 1 = Rust High density
  // Natural (filtered DEM) height at a lat/lon point. Water uses it to find a
  // still-water level and to drape rivers on the valley floor.
  HeightFn natural_at;
  // Roads within this radius of a level crossing are already drawn by the lineside
  // builder (deck, ramps and approaches), so the scenery roads skip them.
  std::vector<CrossingExclusion> crossing_exclusions;
  std::vector<StationExclusion> station_exclusions;  // skip normal station buildings here
  std::vector<SceneryPlatform> platforms;  // keep signals and masts off platform tops
  // Running side: -1 = left-hand running (Great Britain), +1 = right-hand.
  // Signals stand on the driver's side of the driven line.
  int running_side = 1;
  bool build_buildings = true;
  bool build_signals = true;
  bool build_vegetation = true;
  bool build_barriers = true;
  bool build_water = true;
  bool build_roads = true;
  bool build_structures = true;
};

// Counts per source dataset (OSM tags seen in reach) and items placed.
struct SceneryCounts {
  int buildings_osm = 0, buildings_placed = 0, buildings_flat = 0, buildings_pitched = 0;
  int buildings_lod_full = 0, buildings_lod_mid = 0, buildings_lod_far = 0, buildings_street_facing = 0;
  int buildings_skipped_track = 0, buildings_skipped_road = 0, buildings_skipped_bounds = 0;
  int buildings_skipped_platform = 0, buildings_skipped_water = 0, buildings_skipped_broken = 0;
  int buildings_skipped_station = 0;  // normal station buildings replaced by a plugin
  int signals_osm = 0, signals_placed = 0, signals_skipped = 0;
  int masts_osm = 0, masts_placed = 0, masts_synthetic = 0, mast_wire_spans = 0;
  // Overhead line equipment over every electrified way in the loaded corridor.
  int electrified_ways = 0, electrified_ways_ole = 0;
  int ole_masts = 0, ole_spans = 0, ole_portals = 0, ole_twin_cantilevers = 0, ole_tunnel_supports = 0;
  int trees_osm = 0, trees_placed = 0, trees_woodland = 0, trees_lineside = 0;
  int bushes_placed = 0, bushes_hedge = 0, bushes_scrub = 0, bushes_woodland = 0, bushes_lineside = 0,
      bushes_field = 0, bushes_embankment = 0, bushes_fence = 0, bushes_edge = 0, bushes_waste = 0;
  int grass_placed = 0, grass_lineside = 0, grass_field = 0;
  int barriers_osm = 0, wall_panels = 0, wall_metres = 0, fence_posts = 0, fence_metres = 0,
      guard_posts = 0, guard_metres = 0, barriers_skipped_track = 0;
  int hedges_osm = 0;
  int water_areas_osm = 0, water_areas_placed = 0, water_lines_osm = 0, water_lines_placed = 0;
  int roads_osm = 0, roads_placed = 0, roads_skipped_structure = 0, roads_clipped_track = 0;
  int roads_clipped_platform = 0, roads_clipped_building = 0, roads_clipped_water = 0;
  int roads_build_ms = 0;
  // Road surface self-check: every emitted carriageway vertex against the
  // ground height the terrain mesh draws at that point. Off-ground means
  // |vertex height - ground| > road_ground_tol (metres). Grade change is the
  // change of lengthwise grade between two adjacent segments (m/m); step is
  // the height jump at a sample shared by two adjacent segments (metres).
  int road_surface_verts = 0, road_off_ground = 0, road_off_02 = 0;
  double road_ground_tol = 0.35;
  double road_worst_height_err = 0.0, road_worst_gap = 0.0;
  double road_worst_height_x = 0.0, road_worst_height_z = 0.0, road_worst_height_s = 0.0;
  double road_worst_grade = 0.0, road_worst_grade_change = 0.0;
  double road_worst_grade_x = 0.0, road_worst_grade_z = 0.0, road_worst_grade_s = 0.0;
  double road_worst_step = 0.0;
  double road_worst_step_x = 0.0, road_worst_step_z = 0.0, road_worst_step_s = 0.0;
  // Road ways built per highway class (links have their own counter; paths are
  // footways, cycleways and the like).
  int road_class_motorway = 0, road_class_trunk = 0, road_class_primary = 0, road_class_secondary = 0,
      road_class_tertiary = 0, road_class_residential = 0, road_class_unclassified = 0,
      road_class_service = 0, road_class_track = 0, road_class_living_street = 0, road_class_link = 0,
      road_class_path = 0;
  int bridges_placed = 0, bridge_piers = 0, bridge_abutments = 0, tunnels_placed = 0, tunnel_portals = 0;
  int bridge_wide = 0, bridge_tracks_max = 0;
  int road_bridges = 0, road_bridge_piers = 0, road_bridge_abutments = 0;
  int lamps_osm = 0, lamps_placed = 0;
  int traffic_signals_osm = 0, traffic_signals_placed = 0;
  int furniture_osm = 0, furniture_placed = 0;
  int gantries_placed = 0, gantries_osm = 0;
  int wood_areas = 0, scrub_areas = 0, farmland_areas = 0, water_areas_for_veg = 0;
  int clearances_violations = 0;  // self-check: placed items found inside the track clearance
};

// One placed tree, drawn by instancing. x/y/z is the trunk base (world metres),
// yaw turns the prototype around the vertical axis, height and width are the
// full tree height and crown width in metres, r/g/b multiply the baked foliage
// texture and seed varies the shape of one tree against its neighbours.
struct TreeInstance {
  float x = 0.0f, y = 0.0f, z = 0.0f;
  float yaw = 0.0f;
  float height = 10.0f, width = 6.0f;
  float r = 1.0f, g = 1.0f, b = 1.0f;
  float seed = 0.0f;
  int proto = 0;  // 0 = broadleaf, 1 = conifer
};

struct SceneryScene {
  Mesh building_mesh;   // walls, roofs, chimneys, windows, doors
  Mesh signal_mesh;     // signal posts + heads, catenary masts, wires
  std::vector<TreeInstance> tree_instances;  // placed trees (instanced, not baked)
  double tree_tris = 0.0;                    // full-detail triangle budget of the placed trees
  // Bushes and grass tufts, drawn by instancing with the same prototype shader
  // as the trees. proto: bushes 0 = leafy shrub, 1 = gorse, 2 = bramble clump;
  // grass 0 = tuft, 1 = clump.
  std::vector<TreeInstance> bush_instances;
  std::vector<TreeInstance> grass_instances;
  double bush_tris = 0.0;   // full-detail triangle budget of the placed bushes
  double grass_tris = 0.0;  // full-detail triangle budget of the placed grass
  Mesh bush_mesh;       // legacy baked bush mesh (now empty; bushes are instanced)
  Mesh barrier_mesh;    // walls, fences, guard rails, lamps, traffic signals, furniture
  Mesh water_mesh;
  Mesh road_mesh;       // roads outside the level crossings
  Mesh structure_mesh;  // rail bridge decks, abutments and tunnel portals
  Mesh tunnel_mesh;     // unshaded dark tunnel lining, floor and track inside the bore
  SceneryCounts counts;
  std::vector<std::string> diagnoses;
  // World positions (x, y, z) of placed signals and of placed buildings (centre, eaves height).
  std::vector<std::array<double, 3>> signal_marks, building_marks;
};

// Find rail bridges and tunnels on the driven line from the tagged rail ways
// (bridge tags and tunnel / covered tags; a lower layer alone is not a tunnel;
// valley cover).
std::vector<RailSpan> find_rail_spans(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                                      const std::function<double(LatLon)>& natural_at);

// Build the lineside scenery. rail_top_at / ground_at give rail head and ground
// elevation at a lat/lon point; extra_rails are all other tracks of the corridor;
// spans are the bridge/tunnel spans (used to keep items off structures).
SceneryScene build_scenery(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                           HeightFn rail_top_at, HeightFn ground_at,
                           const std::vector<ExtraRail>& extra_rails, const std::vector<RailSpan>& spans,
                           const SceneryOptions& opt = SceneryOptions(), const SceneryIndex* index = nullptr);

}  // namespace ow
