// Water areas and rivers/canals, and OSM roads outside the level crossings.
// Rules follow the Rust Open World mode (builder.rs water + roads).
#include "scenery_util.hpp"

#include <cctype>
#include <cmath>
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
      if (s >= sp.s0 && s <= sp.s1 && std::fabs(off) < 7.5) return true;
    return false;
  };
  auto under_tunnel = [&](double s) -> bool {
    for (const RailSpan& sp : c.tunnels)
      if (s >= sp.s0 - 0.5 && s <= sp.s1 + 0.5) return true;
    return false;
  };

  // ================================================================ water areas
  const Col water_c{0.10f, 0.17f, 0.22f};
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
    // Streamed tiles: the water area belongs to the tile that owns its centre and
    // is built whole there (the per-triangle corridor filter below still applies).
    if (c.tile_partition && (std::fabs(off_c) > c.t_max || !c.owned(s_c))) continue;
    std::vector<std::vector<V2>> holes;
    for (const auto& h : a.holes) {
      std::vector<V2> hv;
      for (const LatLon& ll : h) {
        LocalPoint lp = c.proj->to_local(ll);
        hv.push_back({lp.x, lp.north});
      }
      if (hv.size() >= 3) holes.push_back(std::move(hv));
    }
    // Still water level: lowest tenth of filtered DEM samples inside the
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
    // Clamp the water level at each vertex: never above the bank ground.
    std::vector<V2> flat;
    std::vector<Tri> tris = triangulate(outer, holes, &flat);
    if (tris.empty()) continue;
    // The bed is carved below the level inside the outline, so the water
    // surface is the flat level itself. Near a track at grade the triangle is
    // left out below instead of pulling the surface under the carved bed.
    auto wy = [&](V2 p) {
      (void)p;
      return level;
    };
    bool water_any = false;
    for (const Tri& t : tris) {
      const V2& a0 = flat[t.a];
      const V2& b0 = flat[t.b];
      const V2& c0 = flat[t.c];
      // Keep water inside the loaded ground window (per triangle).
      V2 m = (a0 + b0 + c0) / 3.0;
      double ms = 0, moff = 0;
      if (!c.reach(m, 0.0, &ms, &moff)) continue;
      if (std::fabs(moff) > c.t_max - 2.0) continue;
      if (c.track_dist(m) < clearance + 0.5 && !bridge_over(ms, moff)) continue;
      // A self-touching riverbank outline can make an ear triangle centre
      // fall outside the outline; skip it so water never shows under land.
      if (!point_in_poly(m, outer)) continue;
      bool in_hole = false;
      for (const auto& h : holes) if (point_in_poly(m, h)) { in_hole = true; break; }
      if (in_hole) continue;
      // Hide only water that the finished ground already covers (a lake edge
      // under a bridge or bank). Visible water sits in its carved bed.
      if (c.ground(m) > level - 0.06) continue;
      tri_y(wm, W(a0, wy(a0)), W(b0, wy(b0)), W(c0, wy(c0)), water_c);
      water_any = true;
    }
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
        return c.opt->natural_at ? c.natural(p) - 0.05 : gy + 0.06;
      };
      Vec3 aL = W(a.p + n * hw, surf(a.p + n * hw)), aR = W(a.p - n * hw, surf(a.p - n * hw));
      Vec3 bL = W(b.p + n * hw, surf(b.p + n * hw)), bR = W(b.p - n * hw, surf(b.p - n * hw));
      // Emit each ribbon triangle only when the finished ground is below it;
      // water that the ground sheet covers is not drawn.
      auto emit_tri = [&](Vec3 A, Vec3 B, Vec3 C) {
        V2 cm{(A.x + B.x + C.x) / 3.0, -(A.z + B.z + C.z) / 3.0};
        double yavg = (A.y + B.y + C.y) / 3.0;
        if (c.ground(cm) > yavg - 0.06) return;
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
  for (const LineFeature& lf : c.data->roads) {
    if (lf.bridge || lf.tunnel || lf.covered || lf.layer != 0) continue;
    if (lf.points.size() < 2) continue;
    int sur = 0;
    bool path = false;
    double w = road_width_m_for(lf.tags, lf.sub, &sur, &path);
    double hw = 0.5 * w;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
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

    // Resample every <= 3 m (keep bends; positions are global, the same in every tile).
    std::vector<Sample> samples;
    samples.push_back(Sample{pts[0], 0, 0, false});
    double carry = 0.0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a = pts[i], b = pts[i + 1];
      double L = len(b - a);
      if (L < 1e-6) continue;
      int n = std::max(1, (int)std::ceil(L / 1.5));
      for (int k = 1; k <= n; ++k) samples.push_back(Sample{a + (b - a) * ((double)k / n), 0, 0, false});
    }
    double lift = path ? 0.10 : 0.12;
    bool clipped = false;
    double acc = 0.0;
    for (size_t i = 0; i < samples.size(); ++i) {
      if (i > 0) acc += len(samples[i].p - samples[i - 1].p);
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
          if (s > t.s0 - 3.0 && s < t.s1 + 3.0 && std::fabs(off) < 7.0) { ok = false; clipped = true; }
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
    if (sur == 1) base = Col{0.55f, 0.51f, 0.45f};       // gravel
    else if (sur == 2) base = Col{0.50f, 0.44f, 0.37f};  // dirt
    else if (sur == 3) base = Col{0.47f, 0.46f, 0.44f};  // footway / path surface
    else base = Col{0.34f, 0.34f, 0.36f};                // asphalt
    Col rc = mul(base, 0.94 + 0.12 * hash01(lf.id, 5, 99));
    Col kerb{0.60f, 0.60f, 0.58f};
    Col skirt{0.38f, 0.37f, 0.35f};
    Col dash{0.82f, 0.82f, 0.80f};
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
    double run = 0.0;
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      Sample& a = samples[i];
      Sample& b = samples[i + 1];
      if (!a.valid || !b.valid || !has_n[i] || !has_n[i + 1]) { run = 0.0; continue; }
      // Streamed tiles: the road piece belongs to the tile that owns its midpoint;
      // the run distance keeps counting so the centre dashes stay the same.
      if (!c.owned(0.5 * (a.s + b.s))) { run += len(b.p - a.p); continue; }
      V2 na = nrm[i], nb = nrm[i + 1];
      V2 am = a.p + na * hw, bm = b.p + nb * hw;
      double seg = len(b.p - a.p);
      // Road surface
      Vec3 aL = W(a.p + na * hw, a.y), aR = W(a.p - na * hw, a.y);
      Vec3 bL = W(b.p + nb * hw, b.y), bR = W(b.p - nb * hw, b.y);
      quad_y(rm, aR, aL, bL, bR, rc);
      // Kerb lips (roads with kerbs: not dirt tracks/paths).
      if (!path && sur != 2) {
        V2 aLo = a.p + na * (hw + 0.16), bLo = b.p + nb * (hw + 0.16);
        V2 aRo = a.p - na * (hw + 0.16), bRo = b.p - nb * (hw + 0.16);
        quad_y(rm, W(a.p - na * hw, a.y + 0.02), W(a.p - na * (hw + 0.16), a.y + 0.10), W(b.p - nb * (hw + 0.16), b.y + 0.10),
               W(b.p - nb * hw, b.y + 0.02), kerb);
        quad_y(rm, W(a.p + na * hw, a.y + 0.02), W(a.p + na * (hw + 0.16), a.y + 0.10), W(b.p + nb * (hw + 0.16), b.y + 0.10),
               W(b.p + nb * hw, b.y + 0.02), kerb);
        // Side skirt down into the ground so the road edge never floats.
        Vec3 aLg = W(aLo, c.ground(aLo) - 0.25), bLg = W(bLo, c.ground(bLo) - 0.25);
        quad2(rm, W(aLo, a.y + 0.10), aLg, bLg, W(bLo, b.y + 0.10), skirt);
        Vec3 aRg = W(aRo, c.ground(aRo) - 0.25), bRg = W(bRo, c.ground(bRo) - 0.25);
        quad2(rm, W(aRo, a.y + 0.10), aRg, bRg, W(bRo, b.y + 0.10), skirt);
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
      if (!path && sur == 0 && hw >= 2.4 && lf.sub != "service") {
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
      run += seg;
      any = true;
      (void)am; (void)bm;
    }
    if (any && count_way) cnt.roads_placed++;
  }
}

}  // namespace sc
}  // namespace ow
