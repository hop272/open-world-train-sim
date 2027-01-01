// Water areas and rivers/canals, and OSM roads outside the level crossings.
// Rules follow the Rust Open World mode (builder.rs water + roads).
#include "scenery_util.hpp"

#include <cctype>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <string>

namespace ow {
namespace sc {
namespace {

std::string lower_str(std::string s) {
  for (char& ch : s) ch = (char)std::tolower((unsigned char)ch);
  return s;
}
bool in_list(const std::string& v, std::initializer_list<const char*> l) {
  for (const char* s : l)
    if (v == s) return true;
  return false;
}

// Resampled polyline with per-sample validity (valid = within bounds & clear of the track).
struct Sample {
  V2 p;
  double y = 0.0;
  double s = 0.0;  // driven-line s of the sample (tile ownership)
  double acc = 0.0;  // arc length along the way
  bool valid = false;
};

}  // namespace

double road_width_m_for(const Tags& tags, const std::string& highway_in, int* surface_kind, bool* is_path) {
  std::string highway = lower_str(highway_in);
  bool path = in_list(highway, {"footway", "path", "cycleway", "steps", "pedestrian", "corridor", "bridleway"});
  double w = 3.0;
  if (in_list(highway, {"motorway", "trunk", "motorway_link", "trunk_link"})) w = 11.0;
  else if (in_list(highway, {"primary", "primary_link"})) w = 9.0;
  else if (in_list(highway, {"secondary", "secondary_link"})) w = 7.5;
  else if (in_list(highway, {"tertiary", "tertiary_link"})) w = 6.5;
  else if (in_list(highway, {"residential", "living_street", "unclassified", "road"})) w = 5.5;
  else if (highway == "service") w = 3.5;
  else if (highway == "track") w = 2.6;
  else if (path) w = 1.6;
  double tw = tags.number("width", 0.0);
  if (tw > 0.6) w = tw;
  else {
    double lanes = tags.number("lanes", 0.0);
    if (lanes >= 1.0 && !path && highway != "service" && highway != "track") w = std::max(w, lanes * 3.2);
  }
  w = clampd(w, 1.0, 30.0);
  // Surface class.
  std::string sf = lower_str(tags.get("surface"));
  std::string tt = lower_str(tags.get("tracktype"));
  int sur = 0;  // 0 asphalt, 1 gravel, 2 dirt, 3 light footway surface
  if (in_list(sf, {"gravel", "compacted", "fine_gravel", "pebblestone", "unpaved", "woodchips"})) sur = 1;
  else if (in_list(sf, {"dirt", "ground", "earth", "mud", "sand", "grass", "grass_paver"})) sur = 2;
  else if (in_list(sf, {"asphalt", "paved", "concrete", "paving_stones", "chipseal", "tarmac"})) sur = path ? 3 : 0;
  else if (highway == "track") sur = (tt == "grade1") ? 1 : 2;
  else sur = path ? 3 : 0;
  if (surface_kind) *surface_kind = sur;
  if (is_path) *is_path = path;
  return w;
}

std::string road_base_class(const std::string& highway_in) {
  std::string h = lower_str(highway_in);
  if (h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0) h.resize(h.size() - 5);
  return h;
}

bool road_is_path_class(const std::string& highway_in) {
  const std::string h = lower_str(highway_in);
  return in_list(h, {"footway", "path", "cycleway", "steps", "pedestrian", "corridor", "bridleway"});
}

bool road_is_vehicle_class(const std::string& highway_in) {
  const std::string h = lower_str(highway_in);
  const std::string b = road_base_class(h);
  const bool link = h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0;
  if (link)
    return in_list(b, {"motorway", "trunk", "primary", "secondary", "tertiary"});
  return in_list(h, {"motorway", "trunk", "primary", "secondary", "tertiary", "residential", "living_street",
                      "unclassified", "road", "service", "track"});
}

bool road_buildable(const LineFeature& lf) {
  std::string h = lower_str(lf.sub);
  if (h.empty()) h = lower_str(lf.tags.get("highway"));
  if (road_is_path_class(h)) return true;
  if (!road_is_vehicle_class(h)) return false;
  if (h == "track") {
    // highway=track is a vehicle road only when the data does not close it to vehicles.
    const std::string mv = lower_str(lf.tags.get("motor_vehicle"));
    if (mv == "no") return false;
    if (mv.empty()) {
      const std::string mc = lower_str(lf.tags.get("motorcar"));
      if (mc == "no") return false;
      if (mc.empty()) {
        const std::string v = lower_str(lf.tags.get("vehicle"));
        if (v == "no") return false;
      }
    }
  }
  return true;
}

int road_priority(const std::string& highway_in) {
  std::string h = lower_str(highway_in);
  if (h.empty()) return -1;
  const std::string b = road_base_class(h);
  if (b == "motorway") return 0;
  if (b == "trunk") return 1;
  if (b == "primary") return 2;
  if (b == "secondary") return 3;
  if (b == "tertiary") return 4;
  if (in_list(h, {"residential", "living_street", "unclassified", "road"})) return 5;
  if (h == "service") return 6;
  if (h == "track") return 7;
  if (road_is_path_class(h)) return 8;
  return -1;
}

void count_road_class(SceneryCounts& cnt, const std::string& highway_in) {
  const std::string h = lower_str(highway_in);
  if (h.empty()) return;
  cnt.roads_placed++;
  const bool link = h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0;
  if (link) { cnt.road_class_link++; return; }
  if (h == "motorway") cnt.road_class_motorway++;
  else if (h == "trunk") cnt.road_class_trunk++;
  else if (h == "primary") cnt.road_class_primary++;
  else if (h == "secondary") cnt.road_class_secondary++;
  else if (h == "tertiary") cnt.road_class_tertiary++;
  else if (h == "residential") cnt.road_class_residential++;
  else if (h == "living_street") cnt.road_class_living_street++;
  else if (h == "unclassified" || h == "road") cnt.road_class_unclassified++;
  else if (h == "service") cnt.road_class_service++;
  else if (h == "track") cnt.road_class_track++;
  else if (road_is_path_class(h)) cnt.road_class_path++;
}

void build_water_roads(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& wm = c.sc->water_mesh;
  const double clearance = c.opt->clearance_half_m;

  auto bridge_over = [&](double s, double off) -> bool {
    for (const RailSpan& sp : c.bridges)
      if (s >= sp.s0 && s <= sp.s1 && std::fabs(off) < c.span_half(sp) + 0.6) return true;
    return false;
  };
  // True when a point is inside the tunnel bore footprint (span s and within the
  // bore half width). Water is kept out of the bore.
  auto in_tunnel_bore = [&](double s, double off) -> bool {
    for (const RailSpan& sp : c.tunnels)
      if (s >= sp.s0 && s <= sp.s1 &&
          std::fabs(off) <= scenery_const::tunnelHalf(sp.half_w) + 0.5) return true;
    return false;
  };

  // ================================================================ water areas
  const Col water_c{0.10f, 0.17f, 0.22f};
  // Distance from a point to a closed ring (metres).
  auto ring_dist = [](V2 p, const std::vector<V2>& ring) {
    double best = 1e30;
    const size_t n = ring.size();
    for (size_t i = 0; i < n; ++i) best = std::min(best, point_seg_dist2(p, ring[i], ring[(i + 1) % n]));
    return std::sqrt(best);
  };
  // Inside the water body: inside the outer ring (or on its edge) and not
  // strictly inside a hole.
  auto in_water_body = [&](V2 p, const std::vector<V2>& outer, const std::vector<std::vector<V2>>& holes) {
    if (!point_in_poly(p, outer) && ring_dist(p, outer) > 0.05) return false;
    for (const auto& h : holes)
      if (point_in_poly(p, h) && ring_dist(p, h) > 0.05) return false;
    return true;
  };
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "water") continue;
    std::vector<V2> outer;
    outer.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      outer.push_back({lp.x, lp.north});
    }
    if (outer.size() < 3) continue;
    V2 cen = poly_centroid(outer);
    V2 lo, hi;
    poly_bbox(outer, lo, hi);
    double R = 0.5 * len(hi - lo);
    double s_c = 0, off_c = 0;
    if (!c.reach(cen, R, &s_c, &off_c)) continue;
    // Streamed tiles: a water body is split between tiles by its triangles, not
    // by its centre. A long river that spans several tiles (or whose centre lies
    // outside the corridor) is built in every tile that it reaches, and each
    // triangle is emitted by the tile that owns its own s.
    std::vector<std::vector<V2>> holes;
    for (const auto& h : a.holes) {
      std::vector<V2> hv;
      for (const LatLon& ll : h) {
        LocalPoint lp = c.proj->to_local(ll);
        hv.push_back({lp.x, lp.north});
      }
      if (hv.size() >= 3) holes.push_back(std::move(hv));
    }
    // Mapped water level (metres above sea level) when the data gives one:
    // water_level=* on an area, or ele=* (surveyed elevation).
    double mapped_level = NAN;
    for (const char* key : {"water_level", "ele"}) {
      if (!a.tags.has(key)) continue;
      double v = a.tags.number(key, NAN);
      if (std::isfinite(v) && v > -500.0 && v < 9000.0) { mapped_level = v; break; }
    }
    // Still water nominal level: lowest tenth of filtered DEM samples inside the
    // outline, 0.17 m below (the same rule the C++ ground carve uses). The
    // fallback is the old bank rule for a missing natural callback.
    double level = 1e30;
    if (c.opt->natural_at) {
      V2 lo, hi;
      poly_bbox(outer, lo, hi);
      std::vector<double> hs;
      const int N = 16;
      for (int iy = 0; iy <= N; ++iy)
        for (int ix = 0; ix <= N; ++ix) {
          V2 q{lo.x + (hi.x - lo.x) * ix / N, lo.y + (hi.y - lo.y) * iy / N};
          if (!point_in_poly(q, outer)) continue;
          bool in_hole = false;
          for (const auto& h : holes)
            if (point_in_poly(q, h)) { in_hole = true; break; }
          if (in_hole) continue;
          hs.push_back(c.natural(q));
        }
      if (hs.size() < 3)
        for (const V2& p : outer) hs.push_back(c.natural(p));
      if (!hs.empty()) {
        std::sort(hs.begin(), hs.end());
        int take = std::max(1, (int)(hs.size() / 10));
        double sum = 0.0;
        for (int i = 0; i < take; ++i) sum += hs[i];
        level = sum / (double)take - 0.17;
      }
    }
    if (level > 1e20) {
      for (const V2& p : outer) {
        double g = c.ground(p);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        double y = g - 0.30;
        if (c.track_dist(p) < clearance + 1.0 && !bridge_over(s, off)) y = g - 0.9;
        level = std::min(level, y);
      }
    }
    if (level > 1e20) level = c.ground(cen) - 0.30;
    // Does the built ground have a carved bed under this outline? Sample the
    // built ground against the nominal level inside it. With a carved bed the
    // water sits flat at the mapped (or nominal) level and stops where the bank
    // rises above it. Without one (NWR-only ground) a flat sheet would float or
    // flood, so the surface follows the ground it fills instead.
    bool carved = false;
    if (c.opt->natural_at && level < 1e20) {
      const int N = 12;
      int below = 0, total = 0;
      for (int iy = 0; iy <= N; ++iy)
        for (int ix = 0; ix <= N; ++ix) {
          V2 q{lo.x + (hi.x - lo.x) * ix / N, lo.y + (hi.y - lo.y) * iy / N};
          if (!in_water_body(q, outer, holes)) continue;
          ++total;
          if (c.ground(q) < level - 0.35) ++below;
        }
      carved = total > 0 && below * 2 >= total;
    }
    const bool mapped = std::isfinite(mapped_level);
    const bool fixed_level = mapped || carved;
    if (mapped) level = mapped_level;
    std::vector<V2> flat;
    std::vector<Tri> tris = triangulate(outer, holes, &flat);
    if (tris.empty()) continue;
    // Surface height: the flat mapped/carved level, or the ground it fills plus
    // a small stand-off so the sheet shows and never floats.
    auto surf_y = [&](V2 p) {
      if (fixed_level) return level;
      return c.ground(p) + 0.06;
    };
    // Emit one triangle tree: bisect until the edges are short, keep only parts
    // that are inside the outline and clear of the track, so the water follows
    // the ground and never extends past the water body's own outline.
    const double max_edge = 9.0;
    bool water_any = false;
    std::function<void(V2, V2, V2, int)> emit = [&](V2 A, V2 B, V2 C, int depth) {
      V2 m = (A + B + C) / 3.0;
      V2 ab = (A + B) * 0.5, bc = (B + C) * 0.5, ca = (C + A) * 0.5;
      bool ok = in_water_body(m, outer, holes) && in_water_body(ab, outer, holes) &&
                in_water_body(bc, outer, holes) && in_water_body(ca, outer, holes);
      double eab = len(B - A), ebc = len(C - B), eca = len(A - C);
      double emax = std::max(eab, std::max(ebc, eca));
      if (!ok) {
        if (emax < 1.0 || depth > 12) return;  // a leaked sliver: drop it
      } else if (emax <= max_edge) {
        // Keep water inside the loaded ground window and off the track, except
        // on a bridge. A fixed level is cut off where the bank rises above it.
        double ms = 0, moff = 0;
        if (!c.reach(m, 0.0, &ms, &moff)) return;
        if (std::fabs(moff) > c.t_max - 2.0) return;
        if (c.tile_partition && !c.owned(ms)) return;
        if (c.track_dist(m) < clearance + 0.5 && !bridge_over(ms, moff)) return;
        if (in_tunnel_bore(ms, moff)) return;
        if (fixed_level && c.ground(m) > level + (mapped ? 0.30 : -0.06)) return;
        tri_y(wm, W(A, surf_y(A)), W(B, surf_y(B)), W(C, surf_y(C)), water_c);
        water_any = true;
        return;
      }
      if (depth > 14) return;
      // Longest-edge bisection: keeps a legal triangulation and short edges.
      if (eab >= ebc && eab >= eca) { emit(A, ab, C, depth + 1); emit(ab, B, C, depth + 1); }
      else if (ebc >= eca) { emit(A, B, bc, depth + 1); emit(A, bc, C, depth + 1); }
      else { emit(A, B, ca, depth + 1); emit(ca, B, C, depth + 1); }
    };
    for (const Tri& t : tris) emit(flat[t.a], flat[t.b], flat[t.c], 0);
    if (water_any) {
      cnt.water_areas_osm++;
      cnt.water_areas_placed++;
    }
  }

  // ================================================================ rivers and canals
  for (const LineFeature& lf : c.data->water_lines) {
    if (lf.sub != "river" && lf.sub != "canal") continue;
    if (lf.tunnel || lf.points.size() < 2) continue;
    double hw = lf.sub == "canal" ? 3.0 : 5.0;
    if (lf.tags.has("width")) {
      double w = lf.tags.number("width", 0.0);
      if (w > 1.0 && w < 200.0) hw = 0.5 * w;
    }
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    V2 lo, hi;
    poly_bbox(pts, lo, hi);
    double w_half = 0.5 * len(hi - lo) + 20.0, w_sc = 0.0, w_oc = 0.0;
    if (!c.reach((lo + hi) * 0.5, w_half, &w_sc, &w_oc)) continue;
    // Streamed tiles: skip ways that cannot touch this tile's window.
    if (c.tile_partition && (w_sc + w_half + 60.0 < c.tile_s0 || w_sc - w_half - 60.0 > c.tile_s1)) continue;
    // Way-level counts belong to the tile that owns the start of the way.
    bool count_way = !c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{pts[0].x, pts[0].y}).s));
    if (c.has_win && !(c.tile_partition && count_way)) {
      if (hi.x < c.win_lo.x || lo.x > c.win_hi.x || hi.y < c.win_lo.y || lo.y > c.win_hi.y) continue;
    }
    if (count_way) cnt.water_lines_osm++;
    // Resample every 4 m (positions are global: the same in every tile).
    std::vector<Sample> samples;
    double carry = 0.0;
    samples.push_back(Sample{pts[0], 0, 0, false});
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a = pts[i], b = pts[i + 1];
      double L = len(b - a);
      if (L < 1e-6) continue;
      double d = carry;
      while (d < L) {
        samples.push_back(Sample{a + (b - a) * (d / L), 0, 0, false});
        d += 4.0;
      }
      carry = d - L;
    }
    samples.push_back(Sample{pts.back(), 0, 0, false});
    for (Sample& sp : samples) {
      if (!c.in_win(sp.p)) continue;  // stays invalid, like a failed reach
      double s = 0, off = 0;
      if (!c.reach(sp.p, 0.0, &s, &off)) continue;
      sp.s = s;
      sp.y = c.ground(sp.p) - 0.12;
      bool ok = true;
      if (!bridge_over(s, off) && c.track_dist(sp.p) < clearance + 0.6) {
        ok = false;
      }
      if (c.building_grid.inside(sp.p)) ok = false;
      sp.valid = ok;
    }
    Col wc = mul(water_c, 0.94 + 0.12 * hash01(lf.id, 3, 77));
    bool any = false;
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      Sample& a = samples[i];
      Sample& b = samples[i + 1];
      if (!a.valid || !b.valid) continue;
      // Streamed tiles: the ribbon quad belongs to the tile that owns its midpoint.
      if (!c.owned(0.5 * (a.s + b.s))) continue;
      V2 dir = norm(b.p - a.p);
      if (len(b.p - a.p) < 1e-4) continue;
      V2 n = perp_left(dir);
      double ya = a.y, yb = b.y;
      // Drape the ribbon on the valley floor: the natural (filtered DEM)
      // surface just below the banks. The ground bed is carved under it, so
      // the water sits inside its channel instead of floating above it.
      (void)ya; (void)yb;
      auto surf = [&](V2 p) {
        double gy = c.ground(p);
        // Carved channel: sit on the valley floor just under the banks. Ground
        // without a carved bed: follow the ground it fills, a little above it.
        if (c.opt->natural_at && gy < c.natural(p) - 0.25) return c.natural(p) - 0.05;
        return gy + 0.06;
      };
      Vec3 aL = W(a.p + n * hw, surf(a.p + n * hw)), aR = W(a.p - n * hw, surf(a.p - n * hw));
      Vec3 bL = W(b.p + n * hw, surf(b.p + n * hw)), bR = W(b.p - n * hw, surf(b.p - n * hw));
      auto emit_tri = [&](Vec3 A, Vec3 B, Vec3 C) {
        V2 cm{(A.x + B.x + C.x) / 3.0, -(A.z + B.z + C.z) / 3.0};
        double cs = 0, coff = 0;
        if (c.reach(cm, 0.0, &cs, &coff) && in_tunnel_bore(cs, coff)) return;
        tri_y(wm, A, B, C, wc);
      };
      emit_tri(aR, aL, bL);
      emit_tri(aR, bL, bR);
      any = true;
      cnt.water_lines_placed++;
    }
    (void)any;
  }

}

}  // namespace sc
}  // namespace ow
