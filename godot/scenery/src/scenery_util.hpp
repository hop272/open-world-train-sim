// Internal helpers for the scenery builder (pure C++, no Godot types).
#pragma once

#include "ow/scenery.hpp"

#include <map>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <vector>

namespace ow {
namespace sc {

struct V2 {
  double x = 0, y = 0;  // x = east, y = north (local plane, metres)
};
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, double s) { return {a.x * s, a.y * s}; }
inline V2 operator/(V2 a, double s) { return {a.x / s, a.y / s}; }
inline double dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline double cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
inline double len(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline double len2(V2 a) { return a.x * a.x + a.y * a.y; }
inline V2 norm(V2 a) {
  double l = len(a);
  return l > 1e-12 ? V2{a.x / l, a.y / l} : V2{1, 0};
}
inline V2 perp_left(V2 a) { return {-a.y, a.x}; }   // left of travel
inline V2 perp_right(V2 a) { return {a.y, -a.x}; }  // right of travel

inline double clampd(double v, double a, double b) { return v < a ? a : (v > b ? b : v); }

inline Vec3 W(V2 p, double y) { return Vec3{p.x, y, -p.y}; }
inline Vec3 Wdir(V2 d) { return Vec3{d.x, 0, -d.y}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(double s, Vec3 a) { return {a.x * s, a.y * s, a.z * s}; }

struct Col {
  float r = 0.5f, g = 0.5f, b = 0.5f;
};
inline Col col(float r, float g, float b) { return Col{r, g, b}; }
inline Col mul(Col c, double k) {
  return Col{(float)clampd(c.r * k, 0.0, 1.0), (float)clampd(c.g * k, 0.0, 1.0), (float)clampd(c.b * k, 0.0, 1.0)};
}
inline Col mixc(Col a, Col b, double t) {
  return Col{(float)(a.r + (b.r - a.r) * t), (float)(a.g + (b.g - a.g) * t), (float)(a.b + (b.b - a.b) * t)};
}

// Deterministic integer hash (own code, splitmix-style mixing).
inline std::uint32_t mix32(std::uint32_t h) {
  h ^= h >> 16;
  h *= 0x85EBCA77u;
  h ^= h >> 13;
  h *= 0x2C1B3C6Du;
  h ^= h >> 16;
  return h;
}
inline double hash01(long long a, long long b, std::uint32_t seed) {
  std::uint32_t h = (std::uint32_t)(a * 0x9E3779B1LL) ^ mix32((std::uint32_t)(b * 0x85EBCA77LL) ^ (seed * 0x297A2D39u));
  return (double)(mix32(h) >> 8) * (1.0 / 16777216.0);
}
inline double hash01ll(long long a, std::uint32_t seed) { return hash01(a, (long long)(seed * 7919u + 17u), seed); }
inline std::uint32_t seed_of(const std::string& s) {
  std::uint32_t h = 2166136261u;
  for (unsigned char c : s) { h ^= c; h *= 16777619u; }
  return h ? h : 1u;
}

// ------------------------------------------------------------------ mesh helpers

inline void quad_up(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc) {
  m.add_quad(a, b, c, d, cc.r, cc.g, cc.b);
}
// Two-sided card: one quad is enough (the material is CULL_DISABLED and the normal
// follows the winding, so Godot flips it on the back face and lights both sides).
inline void quad2(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc) {
  m.add_quad(a, b, c, d, cc.r, cc.g, cc.b);
}
inline void box(Mesh& m, Vec3 c, Vec3 u, Vec3 v, Vec3 w, double hu, double hv, double hw, Col cc) {
  m.add_box(c, u, v, w, hu, hv, hw, cc.r, cc.g, cc.b);
}
// Triangles and quads take their normal from the winding (like ow::Mesh::add_quad):
// Godot's lit material flips the normal on back faces, so auto normals light both sides.
inline Vec3 face_normal(Vec3 a, Vec3 b, Vec3 c) {
  Vec3 u = b - a, v = c - a;
  Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
  double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  return l > 1e-12 ? Vec3{n.x / l, n.y / l, n.z / l} : Vec3{0, 1, 0};
}
// Quad with a surface class in the vertex alpha (0 brick, 0.5 stone, 1 render
// on walls; 0 slate, 1 tile on roofs).
inline void quad2a(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc, float al) {
  Vec3 n = face_normal(a, b, c);
  std::uint32_t ia = m.add_vertex(a, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ib = m.add_vertex(b, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ic = m.add_vertex(c, n, cc.r, cc.g, cc.b, al);
  std::uint32_t id = m.add_vertex(d, n, cc.r, cc.g, cc.b, al);
  m.add_tri(ia, ib, ic);
  m.add_tri(ia, ic, id);
}
// Quad with an explicit vertex normal. The winding is aligned with that normal
// so the face is a front face when seen from the normal's side, like quad2a.
inline void quad_na(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc, float al, Vec3 n) {
  Vec3 fn = face_normal(a, b, c);
  if (fn.x * n.x + fn.y * n.y + fn.z * n.z < 0.0) std::swap(b, d);
  std::uint32_t ia = m.add_vertex(a, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ib = m.add_vertex(b, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ic = m.add_vertex(c, n, cc.r, cc.g, cc.b, al);
  std::uint32_t id = m.add_vertex(d, n, cc.r, cc.g, cc.b, al);
  m.add_tri(ia, ib, ic);
  m.add_tri(ia, ic, id);
}
inline void tri_up(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Col cc) {
  Vec3 n = face_normal(a, b, c);
  std::uint32_t ia = m.add_vertex(a, n, cc.r, cc.g, cc.b);
  std::uint32_t ib = m.add_vertex(b, n, cc.r, cc.g, cc.b);
  std::uint32_t ic = m.add_vertex(c, n, cc.r, cc.g, cc.b);
  m.add_tri(ia, ib, ic);
}
inline void tri_a(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Col cc, float al) {
  Vec3 n = face_normal(a, b, c);
  std::uint32_t ia = m.add_vertex(a, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ib = m.add_vertex(b, n, cc.r, cc.g, cc.b, al);
  std::uint32_t ic = m.add_vertex(c, n, cc.r, cc.g, cc.b, al);
  m.add_tri(ia, ib, ic);
}
inline void quad_y(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc) {
  m.add_quad(a, b, c, d, cc.r, cc.g, cc.b);
}
inline void tri_y(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Col cc) { tri_up(m, a, b, c, cc); }

// ------------------------------------------------------------------ polygons

double point_seg_dist2(V2 p, V2 a, V2 b);
bool point_in_poly(V2 p, const std::vector<V2>& poly);

struct Tri {
  int a = 0, b = 0, c = 0;
};
// Ear clipping (vendored mapbox earcut). Indexes refer to the concatenation
// outer followed by the holes, in the order returned in flat.
std::vector<Tri> triangulate(const std::vector<V2>& outer, const std::vector<std::vector<V2>>& holes,
                             std::vector<V2>* flat = nullptr);

// Flat (horizontal) polygon at height y, up-facing, with holes.
void add_flat_poly(Mesh& m, const std::vector<V2>& outer, const std::vector<std::vector<V2>>& holes,
                   double y, Col cc);

double poly_area(const std::vector<V2>& p);
V2 poly_centroid(const std::vector<V2>& p);
void poly_bbox(const std::vector<V2>& p, V2& lo, V2& hi);

// Oriented bounding rectangle: centre, unit axes (u = long axis, v = short axis),
// half extents hu >= hv. Own implementation: best of the hull edge directions.
struct Obb {
  V2 c;
  V2 u{1, 0}, v{0, 1};
  double hu = 0, hv = 0;
};
Obb oriented_rect(const std::vector<V2>& pts);

// ------------------------------------------------------------------ spatial grid

class SegGrid {
 public:
  struct Seg {
    V2 a, b;
    double hw = 0;
    int tag = 0;
  };
  double cell = 24.0;
  std::vector<Seg> segs;
  std::unordered_map<long long, std::vector<int>> cells;

  static long long key(int ix, int iz) { return ((long long)ix << 32) ^ (long long)(unsigned)iz; }
  int add(V2 a, V2 b, double hw = 0, int tag = 0);
  void insert(int idx);
  // Minimum of (distance to segment - hw) over segments in the 3x3 cell block
  // around p, restricted to segments whose tag is in tagmask (bit test).
  double nearest(V2 p, int tagmask = -1, double* out_tag = nullptr) const;
  // As nearest(), and also returns the closest point on that feature and its unit direction.
  double nearest_dir(V2 p, V2* foot, V2* dir, int tagmask = -1) const;
};

class PolyGrid {
 public:
  double cell = 32.0;
  std::vector<std::vector<V2>> polys;
  std::vector<std::vector<std::vector<V2>>> poly_holes;
  std::unordered_map<long long, std::vector<int>> cells;
  static long long key(int ix, int iz) { return ((long long)ix << 32) ^ (long long)(unsigned)iz; }
  void add(const std::vector<V2>& poly, const std::vector<std::vector<V2>>& holes = {});
  bool inside(V2 p) const;  // true if p is inside any polygon (holes honoured)
};

// Road width (metres) from tags and highway kind; surface_kind: 0 asphalt,
// 1 gravel, 2 dirt, 3 light footpath surface. is_path = footway/cycleway/...
double road_width_m_for(const Tags& tags, const std::string& highway, int* surface_kind = nullptr,
                        bool* is_path = nullptr);

// Road class rules from the map data. base = class without a _link suffix.
std::string road_base_class(const std::string& highway);
bool road_is_path_class(const std::string& highway);
bool road_is_vehicle_class(const std::string& highway);
// True when the highway way is a road surface the builder should draw: every
// vehicle road class and its links, highway=track only when it is open to
// vehicles (no motor_vehicle=no / motorcar=no / vehicle=no), and the path
// classes (footway, cycleway, ...). Other highway values are skipped.
bool road_buildable(const LineFeature& lf);
// 0 motorway .. 8 path; -1 when the class is not a road.
int road_priority(const std::string& highway);
// Count one placed road way in its highway class and in roads_placed.
void count_road_class(SceneryCounts& cnt, const std::string& highway);

// Which of two crossing ways is above the other, from the map data:
// bridge / tunnel / covered tags first, then layer tags, then the road class
// when both are tagged bridge at the same level. 1 = rail over road,
// 2 = road over rail, 0 = at grade. Used for rail bridges and road bridges so
// both agree on every crossing.
inline bool major_road_class(const std::string& highway) {
  return highway == "motorway" || highway == "trunk" || highway == "primary" || highway == "secondary" ||
         highway == "tertiary" || highway == "motorway_link" || highway == "trunk_link" ||
         highway == "primary_link" || highway == "secondary_link" || highway == "tertiary_link";
}
inline int decide_crossing_above(bool rail_bridge, int rail_layer, bool rail_tunnel, bool road_bridge,
                                 int road_layer, bool road_tunnel, const std::string& highway) {
  const double zr = (double)rail_layer + (rail_bridge ? 0.5 : 0.0) - (rail_tunnel ? 0.5 : 0.0);
  const double zd = (double)road_layer + (road_bridge ? 0.5 : 0.0) - (road_tunnel ? 0.5 : 0.0);
  if (zr > zd + 1e-6) return 1;
  if (zd > zr + 1e-6) return 2;
  if (rail_bridge && !road_bridge) return 1;
  if (road_bridge && !rail_bridge) return 2;
  if (rail_bridge && road_bridge) return major_road_class(highway) ? 2 : 1;
  return 0;
}

// ------------------------------------------------------------------ context

struct Ctx {
  const SceneryData* data = nullptr;
  const std::vector<LineFeature>* all_rail_ways = nullptr;  // full corridor ways for tile-safe OLE
  const Projection* proj = nullptr;
  const DrivenLine* line = nullptr;
  const SceneryOptions* opt = nullptr;
  HeightFn rail_top_at, ground_at, natural_at;
  std::vector<RailSpan> spans, bridges, tunnels;
  SceneryScene* sc = nullptr;

  // Local-plane geometry of every track in the corridor (driven line + extra rails),
  // with the rail-top height of each point in track_y (same order).
  std::vector<std::vector<V2>> tracks;
  std::vector<std::vector<double>> track_y;
  SegGrid track_grid;          // hw = 0, all tracks
  SegGrid road_grid;           // road carriageways (hw = half width)
  SegGrid water_line_grid;     // river / canal ribbons (hw = half width)
  PolyGrid water_grid;         // still water areas
  PolyGrid building_grid;      // building footprints
  double extra_reach = 0;      // lateral reach of the placement area (t_max)

  // Placement bounds in world s (world s = driven-line s + s_world0).
  double s_min = 0, s_max = 1e12, t_max = 420;
  // Streamed tiles: this tile owns DrivenLine s in [tile_s0, tile_s1).
  bool tile_partition = false;
  double tile_s0 = 0.0, tile_s1 = 1e12;
  // Local-plane box around the tile window's corridor (line span +- t_max + 40 m).
  // Features and scatter cells outside it cannot be owned or seen by this tile.
  bool has_win = false;
  V2 win_lo{0, 0}, win_hi{0, 0};
  bool in_win(V2 p, double margin = 0.0) const {
    return !has_win || (p.x >= win_lo.x - margin && p.x <= win_hi.x + margin && p.y >= win_lo.y - margin &&
                        p.y <= win_hi.y + margin);
  }
  // -1 = detect from data, 0 = not electrified, 1 = electrified (from SceneryIndex).
  int electrified_override = -1;
  // Driver's side of the running line: -1 = left (Great Britain), +1 = right.
  int running_side = 1;
  bool owned(double s) const { return !tile_partition || (s >= tile_s0 && s < tile_s1); }
  // Reference s of a way or area for the per-corridor counts, clamped inside the
  // corridor so exactly one tile counts it.
  double count_s(double s) const { return clampd(s, s_min + 1e-6, s_max - 1e-6); }

  double rail_y(double s) const { return line->rail_top_at_s(s); }
  double ground(V2 p) const;
  double natural(V2 p) const;
  V2 pos_right(double s, double lateral_right) const;  // + = right of travel
  void frame(double s, V2& p, V2& t, V2& r) const;
  // Project a point: s along the line, off (+ = left of travel).
  bool reach(V2 p, double margin, double* out_s = nullptr, double* out_off = nullptr) const;
  const RailSpan* bridge_at(double s) const;
  const RailSpan* tunnel_at(double s) const;
  double track_dist(V2 p) const { return track_grid.nearest(p); }
  double span_half(const RailSpan& sp) const {
    return sp.half_w > 0.0 ? sp.half_w : scenery_const::kDeckHalfW;
  }
  // True when p is on (or within 0.8 m of) a station platform top.
  bool on_platform(V2 p) const {
    for (const SceneryPlatform& q : opt->platforms) {
      V2 c{(q.x[0] + q.x[1] + q.x[2] + q.x[3]) * 0.25, (q.y[0] + q.y[1] + q.y[2] + q.y[3]) * 0.25};
      V2 k[4];
      for (int i = 0; i < 4; ++i) {
        V2 v{q.x[i], q.y[i]};
        double l = len(v - c);
        k[i] = c + (v - c) * (1.0 + (l > 1.0 ? 0.8 / l : 0.8));
      }
      bool neg = false, pos = false;
      for (int i = 0; i < 4; ++i) {
        double cr = cross(k[(i + 1) & 3] - k[i], p - k[i]);
        if (cr < 0) neg = true;
        else pos = true;
      }
      if (!(neg && pos)) return true;
    }
    return false;
  }

  std::vector<V2> placed_signals;
  double s_of(V2 p) const {
    double s = 0, off = 0;
    reach(p, 0.0, &s, &off);
    return s;
  }

  // Self-check helper: an placed item must keep its radius off the track clearance zone.
  void check_clearance(V2 p, double radius, const char* what = "item") const {
    double d = track_dist(p);
    if (d - radius < opt->clearance_half_m - 0.02) {
      sc->counts.clearances_violations++;
      if (sc->diagnoses.size() < 12) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "scenery: clearance check: %s at (%.1f, %.1f) track %.2f m radius %.2f m", what, p.x,
                      p.y, d, radius);
        sc->diagnoses.push_back(buf);
      }
    }
  }
};

void prepare_base_grids(Ctx& c);

// Builders (each in its own source file).
void build_buildings(Ctx& c);
void build_vegetation(Ctx& c);
void build_items(Ctx& c);      // signals, barriers, lamps, furniture
void build_catenary(Ctx& c);   // overhead line equipment on every electrified way
void build_water_roads(Ctx& c);
void build_roads(Ctx& c);
void build_structures(Ctx& c);

}  // namespace sc
}  // namespace ow
