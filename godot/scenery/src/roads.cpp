// Road surfaces from the loaded map data: one ground-draped ribbon per road
// way at every road class (motorway, trunk, primary, secondary, tertiary,
// residential, living street, unclassified, service, vehicle tracks, links,
// and the path classes). The ribbon is sampled across its width on the same
// ground height function the track and scenery use, so it never floats or
// sinks on a cross-slope. Kerbs, pavements, edge lines and centre dashes are
// crisp geometry; surfaces carry a plain sharp colour per class.
#include "scenery_util.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <unordered_map>
#include <vector>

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

struct Sample {
  V2 p;
  V2 n0{1, 0};     // rough left normal (clearance checks, first/last cap)
  double y = 0.0;  // centre height
  double s = 0.0;  // driven-line s of the sample (tile ownership)
  double acc = 0.0;  // arc length along the way
  bool valid = false;
};

struct JPoint {
  V2 p;
  V2 dir{1, 0};
  double hw = 0.0;
  int way = -1;
};

struct JMouth {
  double arc = 0.0;
  double other_hw = 0.0;
};

struct RoadLook {
  Col surface{0.39f, 0.40f, 0.42f};
  Col kerb{0.86f, 0.84f, 0.78f};
  Col pavement{0.84f, 0.82f, 0.76f};
  Col skirt{0.62f, 0.60f, 0.54f};
  Col edge_line{0.98f, 0.98f, 0.96f};
  Col centre_line{0.97f, 0.97f, 0.93f};
  bool kerbed = false;
  bool has_pavement = false;
  bool edge_lines = false;
  bool centre_dash = false;
  double dash_period = 6.0, dash_on = 1.5, dash_half = 0.06;
};

RoadLook road_look_for(const std::string& highway, int surf, bool path, double road_w) {
  RoadLook L;
  const std::string base = road_base_class(highway);
  if (surf == 1) L.surface = Col{0.90f, 0.86f, 0.78f};       // gravel
  else if (surf == 2) L.surface = Col{0.82f, 0.74f, 0.64f};  // dirt
  else if (surf == 3 || path) L.surface = Col{0.88f, 0.87f, 0.84f};
  else if (base == "motorway") L.surface = Col{0.72f, 0.73f, 0.75f};
  else if (base == "trunk") L.surface = Col{0.74f, 0.75f, 0.77f};
  else if (base == "primary") L.surface = Col{0.78f, 0.79f, 0.81f};
  else if (base == "secondary") L.surface = Col{0.80f, 0.81f, 0.83f};
  else if (base == "tertiary") L.surface = Col{0.82f, 0.83f, 0.85f};
  else if (base == "residential") L.surface = Col{0.84f, 0.85f, 0.87f};
  else if (base == "living_street") L.surface = Col{0.86f, 0.86f, 0.87f};
  else if (base == "unclassified" || base == "road") L.surface = Col{0.84f, 0.85f, 0.87f};
  else if (base == "service") L.surface = Col{0.86f, 0.86f, 0.87f};
  else L.surface = Col{0.84f, 0.85f, 0.87f};

  const bool paved = (surf == 0 && !path);
  const bool kerb_class = in_list(base, {"primary", "secondary", "tertiary", "residential", "living_street",
                                         "unclassified", "road"});
  L.kerbed = paved && kerb_class;
  L.has_pavement = L.kerbed;
  L.edge_lines = paved && road_w >= 3.0 && in_list(base, {"motorway", "trunk", "primary", "secondary"});
  L.centre_dash = paved && road_w >= 3.0 &&
                  in_list(base, {"motorway", "trunk", "primary", "secondary", "tertiary"});
  if (base == "motorway" || base == "trunk") {
    L.dash_period = 12.0;
    L.dash_on = 3.0;
    L.dash_half = 0.09;
  } else if (base == "primary" || base == "secondary") {
    L.dash_period = 6.0;
    L.dash_on = 2.0;
    L.dash_half = 0.06;
  } else {
    L.dash_period = 6.0;
    L.dash_on = 1.5;
    L.dash_half = 0.06;
  }
  return L;
}

}  // namespace

void build_roads(Ctx& c) {
  const auto t_start = std::chrono::steady_clock::now();
  SceneryCounts& cnt = c.sc->counts;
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

  // ---------------- junction points of every ground road in this tile
  // Every road vertex and intermediate point (<= 2.5 m apart) with its half
  // width, in a small spatial grid. A way endpoint or interior vertex that
  // meets another road at an angle is a junction mouth.
  std::vector<JPoint> jpts;
  std::unordered_map<long long, std::vector<int>> jgrid;
  const double JCELL = 4.0;
  auto jkey = [](int ix, int iy) { return ((long long)ix << 32) ^ (long long)(unsigned)iy; };
  auto add_jp = [&](V2 p, V2 dir, double hw, int way) {
    if (c.has_win && (p.x < c.win_lo.x || p.x > c.win_hi.x || p.y < c.win_lo.y || p.y > c.win_hi.y)) return;
    if (c.tile_partition) {
      double s = 0, off = 0;
      if (!c.reach(p, 0.0, &s, &off)) return;
    }
    const int idx = (int)jpts.size();
    jpts.push_back(JPoint{p, dir, hw, way});
    jgrid[jkey((int)std::floor(p.x / JCELL), (int)std::floor(p.y / JCELL))].push_back(idx);
  };
  auto vertex_dir = [](const std::vector<V2>& lp, size_t i) -> V2 {
    V2 t{1, 0};
    if (i > 0) t = norm(lp[i] - lp[i - 1]);
    else if (lp.size() > 1) t = norm(lp[1] - lp[0]);
    if (i > 0 && i + 1 < lp.size()) {
      V2 a = norm(lp[i] - lp[i - 1]), b = norm(lp[i + 1] - lp[i]);
      V2 sum = a + b;
      if (len(sum) > 1e-6) t = norm(sum);
    }
    return t;
  };
  for (size_t wi = 0; wi < c.data->roads.size(); ++wi) {
    const LineFeature& lf = c.data->roads[wi];
    if (!road_buildable(lf) || lf.bridge || lf.points.size() < 2) continue;
    int jsur = 0;
    bool jpath = false;
    const double jhw = 0.5 * road_width_m_for(lf.tags, lf.sub, &jsur, &jpath);
    std::vector<V2> lp;
    lp.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint q = c.proj->to_local(ll);
      lp.push_back({q.x, q.north});
    }
    if ((lf.tunnel || lf.covered || lf.layer != 0) && !road_under_bridge(lp)) continue;
    for (size_t i = 0; i < lp.size(); ++i) {
      add_jp(lp[i], vertex_dir(lp, i), jhw, (int)wi);
      if (i + 1 < lp.size()) {
        const double L = len(lp[i + 1] - lp[i]);
        const int n = (int)std::floor(L / 2.5);
        const V2 sd = norm(lp[i + 1] - lp[i]);
        for (int k = 1; k <= n; ++k)
          add_jp(lp[i] + (lp[i + 1] - lp[i]) * ((double)k / (n + 1)), sd, jhw, (int)wi);
      }
    }
  }
  auto junction_at = [&](V2 p, V2 own_dir, int own_way, double* out_hw) -> bool {
    double best = 0.0;
    const int ix = (int)std::floor(p.x / JCELL), iy = (int)std::floor(p.y / JCELL);
    for (int dx = -1; dx <= 1; ++dx) {
      for (int dy = -1; dy <= 1; ++dy) {
        auto it = jgrid.find(jkey(ix + dx, iy + dy));
        if (it == jgrid.end()) continue;
        for (int idx : it->second) {
          const JPoint& j = jpts[(size_t)idx];
          if (j.way == own_way) continue;
          const double ddx = j.p.x - p.x, ddy = j.p.y - p.y;
          if (ddx * ddx + ddy * ddy > 1.2 * 1.2) continue;
          // A parallel road running beside this one is not a junction: ways
          // meet at an angle (a collinear split of the same street is not a mouth).
          if (len(own_dir) > 0.1 && len(j.dir) > 0.1 && std::fabs(dot(own_dir, j.dir)) > 0.94) continue;
          if (j.hw > best) best = j.hw;
        }
      }
    }
    if (best > 0.0) {
      if (out_hw) *out_hw = best;
      return true;
    }
    return false;
  };

  const double LAT[5] = {1.0, 0.5, 0.0, -0.5, -1.0};  // fractions of hw, left (+lat) to right
  const double pav_w = 1.35;

  for (size_t wi = 0; wi < c.data->roads.size(); ++wi) {
    const LineFeature& lf = c.data->roads[wi];
    const int own_way = (int)wi;
    if (!road_buildable(lf)) continue;
    if (lf.bridge) continue;  // road bridges are built in structures.cpp
    if (lf.points.size() < 2) continue;
    std::string hw_class = lower_str(lf.sub);
    if (hw_class.empty()) hw_class = lower_str(lf.tags.get("highway"));
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    if ((lf.tunnel || lf.covered || lf.layer != 0) && !road_under_bridge(pts)) continue;
    V2 lo, hi;
    poly_bbox(pts, lo, hi);
    V2 cen = (lo + hi) * 0.5;
    const double r_half = 0.5 * len(hi - lo) + 4.0;
    double r_sc = 0.0, r_oc = 0.0;
    if (!c.reach(cen, r_half, &r_sc, &r_oc)) continue;
    // Streamed tiles: skip ways that cannot touch this tile's window.
    if (c.tile_partition && (r_sc + r_half + 60.0 < c.tile_s0 || r_sc - r_half - 60.0 > c.tile_s1)) continue;
    // Way-level counts belong to the tile that owns the start of the way.
    const bool count_way = !c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{pts[0].x, pts[0].y}).s));
    if (c.has_win && !(c.tile_partition && count_way)) {
      if (hi.x < c.win_lo.x || lo.x > c.win_hi.x || hi.y < c.win_lo.y || lo.y > c.win_hi.y) continue;
    }
    // Roads at level crossings are drawn by the lineside builder.
    bool at_crossing = false;
    for (const CrossingExclusion& ce : c.opt->crossing_exclusions) {
      V2 cp{ce.x, -ce.z};
      if (cp.x >= lo.x - ce.radius && cp.x <= hi.x + ce.radius && cp.y >= lo.y - ce.radius && cp.y <= hi.y + ce.radius) {
        for (size_t i = 0; i + 1 < pts.size(); ++i)
          if (point_seg_dist2(cp, pts[i], pts[i + 1]) < ce.radius * ce.radius) { at_crossing = true; break; }
      }
      if (at_crossing) break;
    }
    if (at_crossing) continue;
    if (count_way) cnt.roads_osm++;

    // Arc length along the way.
    std::vector<double> cum(pts.size(), 0.0);
    for (size_t i = 1; i < pts.size(); ++i) cum[i] = cum[i - 1] + len(pts[i] - pts[i - 1]);
    const double total = cum.back();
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

    // Junction mouths along this way: every vertex that meets another way.
    std::vector<JMouth> jarc;
    for (size_t i = 0; i < pts.size(); ++i) {
      double ohw = 0.0;
      if (junction_at(pts[i], vertex_dir(pts, i), own_way, &ohw)) jarc.push_back(JMouth{cum[i], ohw});
    }
    auto near_junction = [&](double a, double b) {
      for (const JMouth& j : jarc)
        if (b >= j.arc - j.other_hw - 0.4 && a <= j.arc + j.other_hw + 0.4) return true;
      return false;
    };

    // Resampled points: every polyline vertex kept (bends), gaps filled at <= 1.5 m,
    // from the start to the end of the way (junction ends overlap the other way).
    std::vector<Sample> samples;
    {
      std::vector<double> arcs;
      arcs.push_back(0.0);
      for (size_t i = 1; i + 1 < pts.size(); ++i)
        if (cum[i] > 0.05 && cum[i] < total - 0.05) arcs.push_back(cum[i]);
      arcs.push_back(total);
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
    // Rough left normal of each sample (for clearance checks and end caps).
    for (size_t i = 0; i < samples.size(); ++i) {
      V2 prev = i > 0 ? samples[i - 1].p : samples[i].p;
      V2 next = i + 1 < samples.size() ? samples[i + 1].p : samples[i].p;
      V2 t = next - prev;
      if (len(t) < 1e-9 && i > 0) t = samples[i].p - samples[i - 1].p;
      if (len(t) < 1e-9 && i + 1 < samples.size()) t = samples[i + 1].p - samples[i].p;
      samples[i].n0 = perp_left(len(t) > 1e-9 ? norm(t) : V2{1, 0});
    }

    int sur = 0;
    bool path = false;
    const double w = road_width_m_for(lf.tags, lf.sub, &sur, &path);
    const double hw = 0.5 * w;
    const RoadLook look = road_look_for(hw_class, sur, path, w);
    const int prio = std::max(0, road_priority(hw_class));
    // Height lift above the ground: major roads sit on top at junctions, a
    // deterministic per-way jitter keeps two overlapping ribbons apart.
    const double lift = 0.07 + 0.012 * (8 - prio) +
                        0.005 * (double)(mix32((std::uint32_t)(lf.id & 0xffffffffu)) % 3u);
    const double w_out = hw + (look.kerbed ? 0.16 + (look.has_pavement ? pav_w : 0.0) : 0.32);
    const Col rc = mul(look.surface, 0.97 + 0.06 * hash01(lf.id, 7, 31));

    bool clipped_track = false, clipped_platform = false, clipped_building = false, clipped_water = false;
    for (size_t i = 0; i < samples.size(); ++i) {
      Sample& sp = samples[i];
      if (!c.in_win(sp.p)) { sp.valid = false; continue; }
      double s = 0, off = 0;
      if (!c.reach(sp.p, 0.0, &s, &off)) { sp.valid = false; continue; }
      if (std::fabs(off) > c.t_max - 2.0) { sp.valid = false; continue; }
      sp.s = s;
      sp.y = c.ground(sp.p) + lift;
      bool ok = true;
      const bool on_bridge = bridge_over(s, off);
      const bool in_tunnel = under_tunnel(s);
      if (!on_bridge && !in_tunnel) {
        // Keep the whole carriageway clear of every track; a road at grade
        // that crosses the driven line is a level crossing handled by the
        // lineside builder, never a ribbon laid across the rails.
        bool hit_track = false;
        for (double f : {-1.0, 0.0, 1.0}) {
          V2 q = sp.p + sp.n0 * (f * hw);
          if (c.track_dist(q) < clearance + 0.30) { hit_track = true; break; }
        }
        if (hit_track) { ok = false; clipped_track = true; }
        for (const RailSpan& t : c.tunnels)
          if (s > t.s0 - 3.5 && s < t.s1 + 3.5 &&
              std::fabs(off) < scenery_const::tunnelPortalOuterHalf(t.half_w) + 2.0) { ok = false; clipped_track = true; }
      }
      // Platforms, buildings and water: the full road cross-section keeps
      // clear of them where the map data puts them there.
      for (double f : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
        V2 q = sp.p + sp.n0 * (f * w_out);
        if (c.on_platform(q)) { ok = false; clipped_platform = true; }
        if (c.water_grid.inside(q) || c.water_line_grid.nearest(q) < 0.05) { ok = false; clipped_water = true; }
      }
      // Buildings keep clear of the carriageway itself (kerb and pavement may
      // run along a frontage wall, but the road surface never enters a house).
      for (double f : {-1.0, 0.0, 1.0}) {
        V2 q = sp.p + sp.n0 * (f * hw);
        if (c.building_grid.inside(q)) { ok = false; clipped_building = true; }
      }
      sp.valid = ok;
    }
    if (clipped_track && count_way) cnt.roads_clipped_track++;
    if (clipped_platform && count_way) cnt.roads_clipped_platform++;
    if (clipped_building && count_way) cnt.roads_clipped_building++;
    if (clipped_water && count_way) cnt.roads_clipped_water++;

    // Mitered normals at every sample (from valid neighbours inside the run).
    // A capped miter (at most 1.43 x the half width) keeps sharp bends from
    // throwing the road edge far outside its bed.
    std::vector<V2> nrm(samples.size());
    std::vector<char> has_n(samples.size(), 0);
    for (size_t i = 0; i < samples.size(); ++i) {
      if (!samples[i].valid) continue;
      V2 n_prev{0, 0}, n_next{0, 0};
      const bool hp = i > 0 && samples[i - 1].valid, hn = i + 1 < samples.size() && samples[i + 1].valid;
      if (hp) n_prev = perp_left(norm(samples[i].p - samples[i - 1].p));
      if (hn) n_next = perp_left(norm(samples[i + 1].p - samples[i].p));
      V2 n = n_prev + n_next;
      double l = len(n);
      V2 ref = hn ? n_next : n_prev;
      if (l < 0.05) { nrm[i] = ref; has_n[i] = (hp || hn); continue; }
      V2 nu = n / l;
      double k = 1.0 / std::max(0.70, dot(nu, ref));
      nrm[i] = nu * k;
      has_n[i] = 1;
    }

    // Ground-draped cross-section: one height per lateral station per sample,
    // taken exactly from the terrain the mesh draws, plus the small per-way
    // lift. Neighbouring segments share these heights, so they cannot step or
    // tear at a sample, and no point is raised away from the ground.
    std::vector<std::array<double, 5>> lat_yv(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
      if (!samples[i].valid) continue;
      const V2 n = has_n[i] ? nrm[i] : samples[i].n0;
      for (int j = 0; j < 5; ++j) lat_yv[i][(size_t)j] = c.ground(samples[i].p + n * (LAT[j] * hw)) + lift;
    }
    auto lat_y = [&](const double y[5], double latval) -> double {
      if (hw < 1e-6) return y[2];
      double u = (hw - latval) / (0.5 * hw);
      if (u <= 0.0) return y[0];
      if (u >= 4.0) return y[4];
      int j = std::min(3, (int)u);
      double f = u - (double)j;
      return y[j] + (y[j + 1] - y[j]) * f;
    };

    bool any = false;
    bool prev_seg = false;
    V2 prev_b_p{0, 0};
    double prev_slope = 0.0, prev_end_y = 0.0;
    // A ribbon follows real ground of any continuous grade, but a terrain
    // seam (folded cell or hole) makes a short, near-vertical step. Do not
    // build a road piece up such a step.
    const double kMaxRoadGrade = 0.35;
    const double kMaxGroundSeam = 1.0;
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      Sample& a = samples[i];
      Sample& b = samples[i + 1];
      if (!a.valid || !b.valid || !has_n[i] || !has_n[i + 1]) continue;
      // Streamed tiles: the road piece belongs to the tile that owns its midpoint.
      if (!c.owned(0.5 * (a.s + b.s))) continue;
      const V2 na = nrm[i], nb = nrm[i + 1];
      const double seg = len(b.p - a.p);
      if (seg < 1e-4) continue;
      double ya[5], yb[5];
      for (int j = 0; j < 5; ++j) {
        ya[j] = lat_yv[i][(size_t)j];
        yb[j] = lat_yv[i + 1][(size_t)j];
      }
      const double slope = (yb[2] - ya[2]) / seg;
      if (std::fabs(slope) > kMaxRoadGrade) {
        const V2 dir = (b.p - a.p) * (1.0 / seg);
        double prev_h = ya[2] - lift;
        double worst_step = 0.0;
        for (int k = 1; k <= 4; ++k) {
          const double h = k == 4 ? (yb[2] - lift) : c.ground(a.p + dir * (seg * (double)k / 4.0));
          worst_step = std::max(worst_step, std::fabs(h - prev_h) / (seg / 4.0));
          prev_h = h;
        }
        if (worst_step > kMaxGroundSeam) {
          prev_seg = false;
          continue;
        }
      }

      // Surface self-check (measurement only, geometry is unchanged): each
      // carriageway vertex against the ground the terrain mesh draws there,
      // and the lengthwise grade against the previous segment of this way.
      for (int end = 0; end < 2; ++end) {
        const V2& pp = end == 0 ? a.p : b.p;
        const V2& nn = end == 0 ? na : nb;
        const double* yy = end == 0 ? ya : yb;
        const double ss = end == 0 ? a.s : b.s;
        for (int j = 0; j < 5; ++j) {
          V2 q = pp + nn * (LAT[j] * hw);
          const double gap = yy[j] - c.ground(q);
          const double err = std::fabs(gap);
          cnt.road_surface_verts++;
          if (err > cnt.road_ground_tol) cnt.road_off_ground++;
          if (err > 0.20) cnt.road_off_02++;
          if (err > cnt.road_worst_height_err) {
            cnt.road_worst_height_err = err;
            cnt.road_worst_gap = gap;
            cnt.road_worst_height_x = q.x;
            cnt.road_worst_height_z = -q.y;
            cnt.road_worst_height_s = ss;
          }
        }
      }
      if (std::fabs(slope) > cnt.road_worst_grade) {
        cnt.road_worst_grade = std::fabs(slope);
        cnt.road_worst_grade_x = a.p.x;
        cnt.road_worst_grade_z = -a.p.y;
        cnt.road_worst_grade_s = a.s;
      }
      if (prev_seg && len(a.p - prev_b_p) < 0.05) {
        const double change = std::fabs(slope - prev_slope);
        if (change > cnt.road_worst_grade_change) {
          cnt.road_worst_grade_change = change;
          cnt.road_worst_grade_x = a.p.x;
          cnt.road_worst_grade_z = -a.p.y;
          cnt.road_worst_grade_s = a.s;
        }
        const double step = std::fabs(ya[2] - prev_end_y);
        if (step > cnt.road_worst_step) {
          cnt.road_worst_step = step;
          cnt.road_worst_step_x = a.p.x;
          cnt.road_worst_step_z = -a.p.y;
          cnt.road_worst_step_s = a.s;
        }
      }
      prev_seg = true;
      prev_b_p = b.p;
      prev_slope = slope;
      prev_end_y = yb[2];

      // Road surface: four lateral cells across the carriageway.
      for (int j = 0; j < 4; ++j) {
        Vec3 aL = W(a.p + na * (LAT[j] * hw), ya[j]);
        Vec3 aR = W(a.p + na * (LAT[j + 1] * hw), ya[j + 1]);
        Vec3 bL = W(b.p + nb * (LAT[j] * hw), yb[j]);
        Vec3 bR = W(b.p + nb * (LAT[j + 1] * hw), yb[j + 1]);
        quad_y(rm, aR, aL, bL, bR, rc);
      }
      const bool mouth = near_junction(a.acc, b.acc);
      auto side_emit = [&](int sgn) {
        const double el_a = sgn > 0 ? ya[0] : ya[4];
        const double el_b = sgn > 0 ? yb[0] : yb[4];
        V2 ae = a.p + na * (sgn * hw);
        V2 be = b.p + nb * (sgn * hw);
        V2 ako = a.p + na * (sgn * (hw + 0.16));
        V2 bko = b.p + nb * (sgn * (hw + 0.16));
        const double top_a = el_a + 0.11, top_b = el_b + 0.11;
        if (look.kerbed && !mouth) {
          quad_y(rm, W(ae, el_a + 0.02), W(ako, top_a), W(bko, top_b), W(be, el_b + 0.02), look.kerb);
          if (look.has_pavement) {
            V2 ami = a.p + na * (sgn * (hw + 0.16 + 0.5 * pav_w));
            V2 bmi = b.p + nb * (sgn * (hw + 0.16 + 0.5 * pav_w));
            V2 aou = a.p + na * (sgn * (hw + 0.16 + pav_w));
            V2 bou = b.p + nb * (sgn * (hw + 0.16 + pav_w));
            double aou_y = std::max(c.ground(aou) + 0.05, top_a - 0.14);
            double bou_y = std::max(c.ground(bou) + 0.05, top_b - 0.14);
            double amid_g = c.ground((ako + aou) * 0.5) + 0.04;
            if (amid_g > 0.5 * (top_a + aou_y)) aou_y += amid_g - 0.5 * (top_a + aou_y);
            double bmid_g = c.ground((bko + bou) * 0.5) + 0.04;
            if (bmid_g > 0.5 * (top_b + bou_y)) bou_y += bmid_g - 0.5 * (top_b + bou_y);
            double ami_y = std::max(c.ground(ami) + 0.05, 0.5 * (top_a + aou_y));
            double bmi_y = std::max(c.ground(bmi) + 0.05, 0.5 * (top_b + bou_y));
            quad_y(rm, W(ako, top_a), W(ami, ami_y), W(bmi, bmi_y), W(bko, top_b), look.pavement);
            quad_y(rm, W(ami, ami_y), W(aou, aou_y), W(bou, bou_y), W(bmi, bmi_y), look.pavement);
            // Outer skirt down into the ground so the pavement never floats.
            quad2(rm, W(aou, aou_y), W(aou, c.ground(aou) - 0.25), W(bou, c.ground(bou) - 0.25), W(bou, bou_y), look.skirt);
          } else {
            quad2(rm, W(ako, top_a), W(ako, c.ground(ako) - 0.25), W(bko, c.ground(bko) - 0.25), W(bko, top_b), look.skirt);
          }
        } else {
          // Seal the road edge to the ground: soft shoulder for unkerbed roads,
          // and the dropped kerb line at a junction mouth.
          const double sw = look.kerbed ? 0.16 : 0.32;
          V2 alo = a.p + na * (sgn * (hw + sw));
          V2 blo = b.p + nb * (sgn * (hw + sw));
          quad2(rm, W(ae, el_a), W(alo, c.ground(alo) - 0.25), W(blo, c.ground(blo) - 0.25), W(be, el_b), look.skirt);
        }
      };
      side_emit(1);
      side_emit(-1);

      // Lighter edge lines on the classes that warrant them.
      if (look.edge_lines && !mouth && hw >= 3.0) {
        const double lc = hw - 0.30;
        for (int sgn = -1; sgn <= 1; sgn += 2) {
          const double l1 = sgn * lc + 0.08;
          const double l2 = sgn * lc - 0.08;
          quad_y(rm,
                 W(a.p + na * l2, lat_y(ya, l2) + 0.05),
                 W(a.p + na * l1, lat_y(ya, l1) + 0.05),
                 W(b.p + nb * l1, lat_y(yb, l1) + 0.05),
                 W(b.p + nb * l2, lat_y(yb, l2) + 0.05),
                 look.edge_line);
        }
      }
      // Dashed centre line on the carriageways that warrant one.
      if (look.centre_dash && !mouth) {
        const double period = look.dash_period, on = look.dash_on, wv = look.dash_half;
        const double d0 = a.acc, d1 = b.acc;
        double pos = std::ceil(d0 / period) * period;
        while (pos < d1) {
          double t0 = (pos - d0) / seg, t1 = ((pos + on) - d0) / seg;
          t0 = clampd(t0, 0.0, 1.0);
          t1 = clampd(t1, 0.0, 1.0);
          if (t1 > t0 + 0.05) {
            V2 p0 = a.p + (b.p - a.p) * t0, p1 = a.p + (b.p - a.p) * t1;
            V2 dd = norm(b.p - a.p);
            V2 dn = perp_left(dd);
            const double ya_c = lat_y(ya, 0.0), yb_c = lat_y(yb, 0.0);
            double y0 = ya_c + (yb_c - ya_c) * t0 + 0.05;
            double y1 = ya_c + (yb_c - ya_c) * t1 + 0.05;
            quad_y(rm, W(p0 - dn * wv, y0), W(p0 + dn * wv, y0), W(p1 + dn * wv, y1), W(p1 - dn * wv, y1),
                   look.centre_line);
          }
          pos += period;
        }
      }
      any = true;
    }

    // End caps where a valid run starts or ends (way ends and clipped gaps),
    // sealing the carriageway down into the ground.
    for (size_t i = 0; i < samples.size(); ++i) {
      if (!samples[i].valid) continue;
      const bool start = (i == 0 || !samples[i - 1].valid);
      const bool end = (i + 1 == samples.size() || !samples[i + 1].valid);
      if (!start && !end) continue;
      if (!c.owned(samples[i].s)) continue;
      const V2 n = has_n[i] ? nrm[i] : samples[i].n0;
      const double* y = lat_yv[i].data();
      for (int j = 0; j < 4; ++j) {
        V2 pL = samples[i].p + n * (LAT[j] * hw);
        V2 pR = samples[i].p + n * (LAT[j + 1] * hw);
        quad2(rm, W(pR, y[j + 1]), W(pL, y[j]), W(pL, c.ground(pL) - 0.25), W(pR, c.ground(pR) - 0.25), look.skirt);
      }
    }
    if (any && count_way) count_road_class(cnt, hw_class);
  }

  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_start).count();
  cnt.roads_build_ms += (int)std::llround(ms);
}

}  // namespace sc
}  // namespace ow
