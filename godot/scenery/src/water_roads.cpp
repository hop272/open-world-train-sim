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

void build_water_roads(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& wm = c.sc->water_mesh;
  Mesh& rm = c.sc->road_mesh;
  const double clearance = c.opt->clearance_half_m;

  auto bridge_over = [&](double s, double off) -> bool {
    for (const RailSpan& sp : c.bridges)
      if (s >= sp.s0 && s <= sp.s1 && std::fabs(off) < c.span_half(sp) + 0.6) return true;
    return false;
  };
  // A road way that passes under a railway bridge. OSM often tags such an
  // underpass road as tunnel=yes or layer=-1: it is still a road on the ground
  // under the bridge, not a tunnel, so draw it there.
  auto road_under_bridge = [&](const std::vector<V2>& pts) -> bool {
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a = pts[i], b = pts[i + 1];
      double L = len(b - a);
      int n = std::max(1, (int)std::ceil(L / 4.0));
      for (int k = 0; k <= n; ++k) {
        V2 p = a + (b - a) * ((double)k / n);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        for (const RailSpan& sp : c.bridges)
          if (s >= sp.s0 - 0.5 && s <= sp.s1 + 0.5 && std::fabs(off) <= c.span_half(sp) + 1.5) return true;
        // A road tunnel way that lies over a rail tunnel at surface level is
        // still a road on the hill top, not a tunnel inside the bore.
        for (const RailSpan& sp : c.tunnels)
          if (s >= sp.s0 && s <= sp.s1 && std::fabs(off) <= scenery_const::tunnelCoverHalf(sp.half_w) + 2.0) return true;
      }
    }
    return false;
  };
  auto under_tunnel = [&](double s) -> bool {
    for (const RailSpan& sp : c.tunnels)
      if (s >= sp.s0 - 0.5 && s <= sp.s1 + 0.5) return true;
    return false;
  };
  // True when a point is inside the tunnel bore footprint (span s and within the
  // bore half width). Water is kept out of the bore; roads over the tunnel stay
  // on the hill surface above it.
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
        if (count_way) cnt.roads_clipped_track++;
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

  // ================================================================ roads
  // Junction points: every road end and vertex in this tile, with its half
  // width, so a road that meets another one stops at the other carriageway
  // edge instead of laying an overlapping strip across it.
  struct JPoint {
    V2 p;
    double hw = 0.0;
    bool kerbed = false;
    int way = -1;
  };
  std::vector<JPoint> jpts;
  {
    auto add_pts = [&](const LineFeature& lf, int way, double hw, bool kerbed) {
      if (lf.points.size() < 2) return;
      for (const LatLon& ll : lf.points) {
        LocalPoint lp = c.proj->to_local(ll);
        V2 p{lp.x, lp.north};
        if (c.has_win && (p.x < c.win_lo.x || p.x > c.win_hi.x || p.y < c.win_lo.y || p.y > c.win_hi.y)) continue;
        if (c.tile_partition) {
          double s = 0, off = 0;
          if (!c.reach(p, 0.0, &s, &off)) continue;
        }
        jpts.push_back(JPoint{p, hw, kerbed, way});
      }
    };
    for (size_t wi = 0; wi < c.data->roads.size(); ++wi) {
      const LineFeature& lf = c.data->roads[wi];
      if (lf.bridge) continue;
      if (lf.tunnel || lf.covered || lf.layer != 0) {
        std::vector<V2> lp;
        lp.reserve(lf.points.size());
        for (const LatLon& ll : lf.points) {
          LocalPoint q = c.proj->to_local(ll);
          lp.push_back({q.x, q.north});
        }
        if (!road_under_bridge(lp)) continue;
      }
      int jsur = 0;
      bool jpath = false;
      double jw = road_width_m_for(lf.tags, lf.sub, &jsur, &jpath);
      add_pts(lf, (int)wi, 0.5 * jw, !jpath && jsur != 2);
    }
  }
  // Nearest OTHER way's fit at a point: max half width (plus kerb) of a road
  // that passes within 0.8 m of p, and its arc. Used for junction trims and to
  // drop kerbs and centre dashes across a junction mouth.
  auto junction_at = [&](V2 p, int own_way, double* out_hw) -> bool {
    double best = 0.0;
    for (const JPoint& j : jpts) {
      if (j.way == own_way) continue;
      double dx = j.p.x - p.x, dy = j.p.y - p.y;
      if (std::fabs(dx) > 0.8 || std::fabs(dy) > 0.8) continue;
      if (dx * dx + dy * dy > 0.8 * 0.8) continue;
      double w = j.hw + (j.kerbed ? 0.16 : 0.0);
      if (w > best) best = w;
    }
    if (best > 0.0) {
      if (out_hw) *out_hw = best;
      return true;
    }
    return false;
  };

  for (size_t wi = 0; wi < c.data->roads.size(); ++wi) {
    const LineFeature& lf = c.data->roads[wi];
    const int own_way = (int)wi;
    if (lf.bridge) continue;  // road bridges over the railway are built in structures.cpp
    if (lf.points.size() < 2) continue;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    if ((lf.tunnel || lf.covered || lf.layer != 0) && !road_under_bridge(pts)) continue;
    const std::string hw_class = lower_str(lf.sub);
    int sur = 0;
    bool path = false;
    double w = road_width_m_for(lf.tags, lf.sub, &sur, &path);
    double hw = 0.5 * w;
    V2 lo, hi;
    poly_bbox(pts, lo, hi);
    V2 cen = (lo + hi) * 0.5;
    double r_half = 0.5 * len(hi - lo) + 4.0, r_sc = 0.0, r_oc = 0.0;
    if (!c.reach(cen, r_half, &r_sc, &r_oc)) continue;
    // Streamed tiles: skip ways that cannot touch this tile's window.
    if (c.tile_partition && (r_sc + r_half + 60.0 < c.tile_s0 || r_sc - r_half - 60.0 > c.tile_s1)) continue;
    // Way-level counts belong to the tile that owns the start of the way.
    bool count_way = !c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{pts[0].x, pts[0].y}).s));
    if (c.has_win && !(c.tile_partition && count_way)) {
      if (hi.x < c.win_lo.x || lo.x > c.win_hi.x || hi.y < c.win_lo.y || lo.y > c.win_hi.y) continue;
    }
    // Roads at level crossings are drawn by the lineside builder.
    bool at_crossing = false;
    for (const CrossingExclusion& ce : c.opt->crossing_exclusions) {
      // ce.x east, ce.z = -north
      V2 cp{ce.x, -ce.z};
      if (cp.x >= lo.x - ce.radius && cp.x <= hi.x + ce.radius && cp.y >= lo.y - ce.radius && cp.y <= hi.y + ce.radius) {
        // Distance from the crossing centre to the road polyline.
        for (size_t i = 0; i + 1 < pts.size(); ++i)
          if (point_seg_dist2(cp, pts[i], pts[i + 1]) < ce.radius * ce.radius) { at_crossing = true; break; }
      }
      if (at_crossing) break;
    }
    if (at_crossing) continue;
    // Skip the deck part of a road that carries a bridge/tunnel way nearby? (ways are split in OSM)
    if (count_way) cnt.roads_osm++;

    // Arc length along the way.
    std::vector<double> cum(pts.size(), 0.0);
    for (size_t i = 1; i < pts.size(); ++i) cum[i] = cum[i - 1] + len(pts[i] - pts[i - 1]);
    double total = cum.back();
    if (total < 0.5) continue;
    auto point_at = [&](double d, V2& out) {
      d = clampd(d, 0.0, total);
      size_t k = (size_t)(std::upper_bound(cum.begin(), cum.end(), d) - cum.begin());
      k = std::min(k, cum.size() - 1);
      if (k == 0) { out = pts[0]; return; }
      double seg = cum[k] - cum[k - 1];
      double f = seg > 1e-9 ? (d - cum[k - 1]) / seg : 0.0;
      out = pts[k - 1] + (pts[k] - pts[k - 1]) * f;
    };
    // Junction trims: a way end that touches another road stops at the other
    // carriageway edge, so two ribbons meet instead of overlapping.
    double trim0 = 0.0, trim1 = 0.0;
    double other0 = 0.0, other1 = 0.0;
    bool j0 = junction_at(pts.front(), own_way, &other0);
    bool j1 = junction_at(pts.back(), own_way, &other1);
    if (j0) trim0 = std::min(other0, 14.0);
    if (j1) trim1 = std::min(other1, 14.0);
    if (trim0 + trim1 > total - 1.0) continue;

    // Resampled points: every polyline vertex kept (bends), gaps filled at <= 1.5 m,
    // from arc trim0 to arc total - trim1.
    std::vector<Sample> samples;
    {
      std::vector<double> arcs;
      arcs.push_back(clampd(trim0, 0.0, total));
      for (size_t i = 1; i + 1 < pts.size(); ++i)
        if (cum[i] > trim0 + 0.05 && cum[i] < total - trim1 - 0.05) arcs.push_back(cum[i]);
      arcs.push_back(clampd(total - trim1, 0.0, total));
      std::vector<double> dense;
      dense.push_back(arcs[0]);
      for (size_t i = 0; i + 1 < arcs.size(); ++i) {
        double a = arcs[i], b = arcs[i + 1];
        int n = std::max(1, (int)std::ceil((b - a) / 1.5));
        for (int k = 1; k <= n; ++k) dense.push_back(a + (b - a) * ((double)k / n));
      }
      samples.reserve(dense.size());
      for (double d : dense) {
        V2 p;
        point_at(d, p);
        Sample sm;
        sm.p = p;
        sm.acc = d;
        samples.push_back(sm);
      }
    }
    // Arc positions on this way where another road joins (junction mouths).
    std::vector<double> jarc;
    {
      double d = 0.0;
      for (size_t i = 0; i < pts.size(); ++i) {
        if (i > 0) d += len(pts[i] - pts[i - 1]);
        if (junction_at(pts[i], own_way, nullptr)) jarc.push_back(d);
      }
    }
    auto near_junction = [&](double a, double b) {
      for (double j : jarc)
        if (b >= j - hw - 0.4 && a <= j + hw + 0.4) return true;
      return false;
    };
    // Which classes have a raised pavement each side of the kerb.
    bool has_pavement = !path && sur != 2 && in_list(hw_class, {"residential", "living_street", "unclassified", "tertiary", "tertiary_link",
                                                                "secondary", "secondary_link", "primary", "primary_link"});
    const double pav_w = 1.35;

    double lift = path ? 0.10 : 0.10;
    bool clipped = false;
    for (size_t i = 0; i < samples.size(); ++i) {
      Sample& sp = samples[i];
      if (!c.in_win(sp.p)) { sp.valid = false; continue; }
      double s = 0, off = 0;
      bool in = c.reach(sp.p, 0.0, &s, &off);
      if (!in) { sp.valid = false; continue; }
      if (std::fabs(off) > c.t_max - 2.0) { sp.valid = false; continue; }
      sp.s = s;
      sp.y = c.ground(sp.p) + lift;
      bool ok = true;
      bool on_bridge = bridge_over(s, off);
      bool in_tunnel = under_tunnel(s);
      if (!on_bridge && !in_tunnel && c.track_dist(sp.p) < clearance + 0.30) { ok = false; clipped = true; }
      // A road at grade that crosses the driven line is a level crossing handled by the
      // lineside builder; never lay a road ribbon across the rails.
      if (!on_bridge && !in_tunnel) {
        // Also keep clear of a tunnel mouth / portal zone.
        for (const RailSpan& t : c.tunnels)
          if (s > t.s0 - 3.5 && s < t.s1 + 3.5 &&
              std::fabs(off) < scenery_const::tunnelPortalOuterHalf(t.half_w) + 2.0) { ok = false; clipped = true; }
      }
      sp.valid = ok;
    }
    // Keep every road chord above the terrain between its samples (crests and kerb steps).
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      Sample& a = samples[i];
      Sample& b = samples[i + 1];
      if (!a.valid || !b.valid) continue;
      for (double f : {0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875}) {
        double gm = c.ground(a.p + (b.p - a.p) * f) + lift;
        double chord = a.y + (b.y - a.y) * f;
        double need = gm - chord + 0.04;
        if (need > 0.0) {
          a.y += need;
          b.y += need;
        }
      }
    }
    if (clipped && count_way) cnt.roads_clipped_track++;

    Col base;
    if (sur == 1) base = Col{0.90f, 0.86f, 0.78f};       // gravel
    else if (sur == 2) base = Col{0.80f, 0.72f, 0.62f};  // dirt
    else if (sur == 3) base = Col{0.86f, 0.86f, 0.84f};  // footway / path surface
    else base = Col{0.86f, 0.86f, 0.88f};                // asphalt (tinted photo texture)
    Col rc = mul(base, 0.94 + 0.12 * hash01(lf.id, 5, 99));
    Col kerb{0.74f, 0.73f, 0.70f};
    Col pavement{0.80f, 0.79f, 0.75f};
    Col skirt{0.62f, 0.60f, 0.56f};
    Col dash{0.93f, 0.93f, 0.90f};
    // Mitered normals at every sample (from valid neighbours inside the run).
    std::vector<V2> nrm(samples.size());
    std::vector<char> has_n(samples.size(), 0);
    for (size_t i = 0; i < samples.size(); ++i) {
      if (!samples[i].valid) continue;
      V2 n_prev{0, 0}, n_next{0, 0};
      bool hp = i > 0 && samples[i - 1].valid, hn = i + 1 < samples.size() && samples[i + 1].valid;
      if (hp) n_prev = perp_left(norm(samples[i].p - samples[i - 1].p));
      if (hn) n_next = perp_left(norm(samples[i + 1].p - samples[i].p));
      V2 n = n_prev + n_next;
      double l = len(n);
      V2 ref = hn ? n_next : n_prev;
      if (l < 0.05) { nrm[i] = ref; has_n[i] = (hp || hn); continue; }
      V2 nu = n / l;
      double k = 1.0 / std::max(0.55, dot(nu, ref));
      nrm[i] = nu * k;
      has_n[i] = 1;
    }
    bool any = false;
    double run = trim0;
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      Sample& a = samples[i];
      Sample& b = samples[i + 1];
      if (!a.valid || !b.valid || !has_n[i] || !has_n[i + 1]) { run = b.acc; continue; }
      // Streamed tiles: the road piece belongs to the tile that owns its midpoint;
      // the run distance keeps counting so the centre dashes stay the same.
      if (!c.owned(0.5 * (a.s + b.s))) { run = b.acc; continue; }
      V2 na = nrm[i], nb = nrm[i + 1];
      double seg = len(b.p - a.p);
      if (seg < 1e-4) { run = b.acc; continue; }
      // Road surface
      Vec3 aL = W(a.p + na * hw, a.y), aR = W(a.p - na * hw, a.y);
      Vec3 bL = W(b.p + nb * hw, b.y), bR = W(b.p - nb * hw, b.y);
      quad_y(rm, aR, aL, bL, bR, rc);
      bool mouth = near_junction(a.acc, b.acc);
      // Kerb lips (roads with kerbs: not dirt tracks/paths).
      if (!path && sur != 2) {
        V2 aLo = a.p + na * (hw + 0.16), bLo = b.p + nb * (hw + 0.16);
        V2 aRo = a.p - na * (hw + 0.16), bRo = b.p - nb * (hw + 0.16);
        if (!mouth) {
          quad_y(rm, W(a.p - na * hw, a.y + 0.02), W(a.p - na * (hw + 0.16), a.y + 0.11), W(b.p - nb * (hw + 0.16), b.y + 0.11),
                 W(b.p - nb * hw, b.y + 0.02), kerb);
          quad_y(rm, W(a.p + na * hw, a.y + 0.02), W(a.p + na * (hw + 0.16), a.y + 0.11), W(b.p + nb * (hw + 0.16), b.y + 0.11),
                 W(b.p + nb * hw, b.y + 0.02), kerb);
        }
        if (has_pavement && !mouth) {
          // Raised pavement strip beyond the kerb, outer edge dropped to the ground.
          V2 aLi = a.p + na * (hw + 0.16), bLi = b.p + nb * (hw + 0.16);
          V2 aL2 = a.p + na * (hw + 0.16 + pav_w), bL2 = b.p + nb * (hw + 0.16 + pav_w);
          V2 aRi = a.p - na * (hw + 0.16), bRi = b.p - nb * (hw + 0.16);
          V2 aR2 = a.p - na * (hw + 0.16 + pav_w), bR2 = b.p - nb * (hw + 0.16 + pav_w);
          double aLy = std::max(c.ground(aL2) + 0.05, a.y + 0.11), bLy = std::max(c.ground(bL2) + 0.05, b.y + 0.11);
          double aRy = std::max(c.ground(aR2) + 0.05, a.y + 0.11), bRy = std::max(c.ground(bR2) + 0.05, b.y + 0.11);
          quad_y(rm, W(aLi, a.y + 0.11), W(aL2, aLy), W(bL2, bLy), W(bLi, b.y + 0.11), pavement);
          quad_y(rm, W(aRi, a.y + 0.11), W(aR2, aRy), W(bR2, bRy), W(bRi, b.y + 0.11), pavement);
          // Outer skirt down into the ground so the pavement edge never floats.
          Vec3 aLg = W(aL2, c.ground(aL2) - 0.25), bLg = W(bL2, c.ground(bL2) - 0.25);
          quad2(rm, W(aL2, aLy), aLg, bLg, W(bL2, bLy), skirt);
          Vec3 aRg = W(aR2, c.ground(aR2) - 0.25), bRg = W(bR2, c.ground(bR2) - 0.25);
          quad2(rm, W(aR2, aRy), aRg, bRg, W(bR2, bRy), skirt);
        } else if (!has_pavement) {
          // Side skirt down into the ground so the road edge never floats.
          Vec3 aLg = W(aLo, c.ground(aLo) - 0.25), bLg = W(bLo, c.ground(bLo) - 0.25);
          quad2(rm, W(aLo, a.y + 0.11), aLg, bLg, W(bLo, b.y + 0.11), skirt);
          Vec3 aRg = W(aRo, c.ground(aRo) - 0.25), bRg = W(bRo, c.ground(bRo) - 0.25);
          quad2(rm, W(aRo, a.y + 0.11), aRg, bRg, W(bRo, b.y + 0.11), skirt);
        }
      } else {
        // Soft shoulder for tracks and paths.
        Vec3 aLg = W(a.p + na * (hw + 0.35), c.ground(a.p + na * (hw + 0.35)) - 0.2);
        Vec3 bLg = W(b.p + nb * (hw + 0.35), c.ground(b.p + nb * (hw + 0.35)) - 0.2);
        quad2(rm, aL, aLg, bLg, bL, skirt);
        Vec3 aRg = W(a.p - na * (hw + 0.35), c.ground(a.p - na * (hw + 0.35)) - 0.2);
        Vec3 bRg = W(b.p - nb * (hw + 0.35), c.ground(b.p - nb * (hw + 0.35)) - 0.2);
        quad2(rm, aR, aRg, bRg, bR, skirt);
      }
      // Centre line dashes on carriageways (not on paths, tracks, service lanes).
      if (!path && sur == 0 && hw >= 2.4 && lf.sub != "service" && !mouth) {
        double period = 6.0, on = 1.5;
        double d0 = run, d1 = run + seg;
        // Position dashes by distance along the run.
        double pos = std::ceil(d0 / period) * period;
        while (pos < d1) {
          double t0 = (pos - d0) / seg, t1 = ((pos + on) - d0) / seg;
          t0 = clampd(t0, 0.0, 1.0);
          t1 = clampd(t1, 0.0, 1.0);
          if (t1 > t0 + 0.05) {
            V2 p0 = a.p + (b.p - a.p) * t0, p1 = a.p + (b.p - a.p) * t1;
            double y0 = a.y + (b.y - a.y) * t0 + 0.018, y1 = a.y + (b.y - a.y) * t1 + 0.018;
            V2 dd = norm(b.p - a.p);
            V2 dn = perp_left(dd);
            double wv = 0.06;
            quad_y(rm, W(p0 - dn * wv, y0), W(p0 + dn * wv, y0), W(p1 + dn * wv, y1), W(p1 - dn * wv, y1), dash);
          }
          pos += period;
        }
      }
      run = b.acc;
      any = true;
    }
    if (any && count_way) cnt.roads_placed++;
  }

}

}  // namespace sc
}  // namespace ow
