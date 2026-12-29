// Level crossings: drivable roads that meet the driven rail line at grade.
#include "ow/lineside.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

#include "internal.hpp"

namespace ow {

namespace {

struct L2 {
  double x = 0, n = 0;
};
L2 operator+(L2 a, L2 b) { return {a.x + b.x, a.n + b.n}; }
L2 operator-(L2 a, L2 b) { return {a.x - b.x, a.n - b.n}; }
L2 operator*(L2 a, double s) { return {a.x * s, a.n * s}; }
double dot(L2 a, L2 b) { return a.x * b.x + a.n * b.n; }
double cross2(L2 a, L2 b) { return a.x * b.n - a.n * b.x; }
double len2d(L2 a) { return std::sqrt(a.x * a.x + a.n * a.n); }
L2 unit(L2 a) {
  double l = len2d(a);
  return l > 1e-12 ? L2{a.x / l, a.n / l} : L2{0, 0};
}
L2 to_l2(const Projection& proj, LatLon p) {
  LocalPoint lp = proj.to_local(p);
  return {lp.x, lp.north};
}
LatLon to_ll(const Projection& proj, L2 p) { return proj.from_local({p.x, p.n}); }
Vec3 world(const Projection& proj, L2 p, double y) { return {p.x, y, -p.n}; }
Vec3 world_vec(double ex, double en, double y = 0) { return {ex, y, -en}; }

bool seg_intersect(L2 a, L2 b, L2 c, L2 d, double* t, double* u, L2* out) {
  L2 r = b - a, s = d - c;
  double den = cross2(r, s);
  if (std::fabs(den) < 1e-9) return false;
  L2 qp = c - a;
  double tt = cross2(qp, s) / den;
  double uu = cross2(qp, r) / den;
  if (tt < -1e-9 || tt > 1 + 1e-9 || uu < -1e-9 || uu > 1 + 1e-9) return false;
  if (t) *t = tt;
  if (u) *u = uu;
  if (out) *out = a + r * tt;
  return true;
}

double dist_point_seg(L2 p, L2 a, L2 b) {
  L2 d = b - a;
  double l2 = dot(d, d);
  double t = l2 > 1e-12 ? std::clamp(dot(p - a, d) / l2, 0.0, 1.0) : 0.0;
  return len2d(p - (a + d * t));
}

double dist_point_polyline(L2 p, const std::vector<L2>& pts) {
  double best = 1e30;
  for (std::size_t i = 0; i + 1 < pts.size(); ++i)
    best = std::min(best, dist_point_seg(p, pts[i], pts[i + 1]));
  return best;
}

std::vector<L2> to_local_poly(const Projection& proj, const std::vector<LatLon>& pts) {
  std::vector<L2> out;
  out.reserve(pts.size());
  for (auto& p : pts) out.push_back(to_l2(proj, p));
  return out;
}

bool is_active_rail(const RailWay& w) {
  return w.railway == "rail" || w.railway == "light_rail" || w.railway == "narrow_gauge" ||
         w.railway == "tram";
}

bool road_excluded(const Road& r) {
  if (!r.is_drivable) return true;
  if (r.is_footway) return true;
  if (r.bridge || r.tunnel || r.covered) return true;
  return false;
}

struct ArcPoint {
  L2 p;
  L2 tangent;
  double y = 0;
};
// Point at road arc length s, extending straight past either end.
ArcPoint road_at(const std::vector<L2>& pts, const std::vector<double>& cum, double s) {
  ArcPoint out;
  out.tangent = {1, 0};
  if (pts.size() < 2) return out;
  double total = cum.back();
  if (s < 0) {
    L2 t = unit(pts[1] - pts[0]);
    out.tangent = t;
    out.p = pts[0] + t * s;
    return out;
  }
  if (s > total) {
    L2 t = unit(pts.back() - pts[pts.size() - 2]);
    out.tangent = t;
    out.p = pts.back() + t * (s - total);
    return out;
  }
  auto it = std::upper_bound(cum.begin(), cum.end(), s);
  std::size_t i = it == cum.begin() ? 0 : static_cast<std::size_t>(it - cum.begin() - 1);
  if (i + 1 >= pts.size()) i = pts.size() - 2;
  double seg = cum[i + 1] - cum[i];
  double t = seg > 1e-9 ? (s - cum[i]) / seg : 0.0;
  out.tangent = unit(pts[i + 1] - pts[i]);
  out.p = pts[i] + (pts[i + 1] - pts[i]) * t;
  return out;
}

std::vector<double> cumulative(const std::vector<L2>& pts) {
  std::vector<double> c(pts.size(), 0.0);
  for (std::size_t i = 1; i < pts.size(); ++i) c[i] = c[i - 1] + len2d(pts[i] - pts[i - 1]);
  return c;
}

// A road already projected to the local plane (built once per corridor).
struct RoadLocal {
  const Road* r = nullptr;
  std::vector<L2> pts;
};

// Join a road with other drivable ways that continue from its ends at a
// shared endpoint (OSM splits roads at level crossing nodes). `locals` holds
// every non-excluded road in data order; `ep_grid` maps 2 m cells to the
// (road, end) pairs whose endpoint falls in that cell, so only roads with an
// endpoint within 1.2 m of a tip are ever considered.
std::vector<LatLon> chain_road_with(const Road& road, const std::vector<RoadLocal>& locals,
                                    size_t self_idx,
                                    const std::map<long long, std::vector<std::pair<size_t, int>>>& ep_grid,
                                    const std::function<long long(double, double)>& key_of,
                                    const Projection& proj) {
  std::vector<L2> pts = locals[self_idx].pts;
  std::vector<char> used(locals.size(), 0);
  auto cand_near = [&](const L2& tip) {
    std::vector<std::pair<size_t, int>> c;
    long long ix = (long long)std::floor(tip.x / 2.0), iz = (long long)std::floor(tip.n / 2.0);
    for (long long a = -2; a <= 2; ++a)
      for (long long b = -2; b <= 2; ++b) {
        auto it = ep_grid.find(key_of((double)(ix + a), (double)(iz + b)));
        if (it == ep_grid.end()) continue;
        c.insert(c.end(), it->second.begin(), it->second.end());
      }
    std::sort(c.begin(), c.end());
    c.erase(std::unique(c.begin(), c.end()), c.end());
    return c;
  };
  for (int end = 0; end < 2; ++end) {
    for (int hop = 0; hop < 3; ++hop) {
      if (pts.size() < 2) break;
      L2 tip = end == 1 ? pts.back() : pts.front();
      L2 dir_in = end == 1 ? unit(pts.back() - pts[pts.size() - 2]) : unit(pts[0] - pts[1]);
      int best = -1;
      double best_align = 0.55;  // must continue within ~57 degrees
      bool best_flip = false;
      for (auto& cand : cand_near(tip)) {
        size_t k = cand.first;
        int which = cand.second;
        if (k == self_idx || used[k]) continue;
        const Road& o = *locals[k].r;
        if (road_excluded(o)) continue;
        if (o.id == road.id) continue;
        auto& op = locals[k].pts;
        if (op.size() < 2) continue;
        L2 ep = which == 0 ? op.front() : op.back();
        if (len2d(ep - tip) > 1.2) continue;
        L2 odir = which == 0 ? unit(op[1] - op[0]) : unit(op[op.size() - 2] - op.back());
        double al = dot(dir_in, odir);
        if (al > best_align) {
          best_align = al;
          best = (int)k;
          best_flip = which == 1;  // walking from tip into op: if ep is op.back, reverse op
        }
      }
      if (best < 0) break;
      used[best] = 1;
      std::vector<L2> add = locals[best].pts;
      if (best_flip) std::reverse(add.begin(), add.end());
      if (end == 1) {
        for (std::size_t i = 1; i < add.size(); ++i) pts.push_back(add[i]);
      } else {
        std::vector<L2> np;
        for (std::size_t i = add.size() - 1; i-- > 0;) np.push_back(add[i]);
        np.insert(np.end(), pts.begin(), pts.end());
        pts = std::move(np);
      }
    }
  }
  std::vector<LatLon> out;
  out.reserve(pts.size());
  for (auto& p : pts) out.push_back(to_ll(proj, p));
  return out;
}

std::vector<LatLon> chain_road(const Road& road, const CorridorData& data, const Projection& proj) {
  std::vector<RoadLocal> locals;
  size_t self = 0;
  std::map<long long, std::vector<std::pair<size_t, int>>> ep_grid;
  auto key_of = [](double ix, double iz) -> long long {
    return ((long long)ix << 32) ^ ((long long)iz & 0xffffffffLL);
  };
  for (auto& o : data.roads) {
    if (road_excluded(o) || o.points.size() < 2) continue;
    if (&o == &road) self = locals.size();
    locals.push_back({&o, to_local_poly(proj, o.points)});
    size_t li = locals.size() - 1;
    const auto& lp = locals[li].pts;
    L2 ends[2] = {lp.front(), lp.back()};
    for (int e = 0; e < 2; ++e) {
      long long ix = (long long)std::floor(ends[e].x / 2.0), iz = (long long)std::floor(ends[e].n / 2.0);
      ep_grid[key_of((double)ix, (double)iz)].push_back({li, e});
    }
  }
  if (locals.empty()) return road.points;
  return chain_road_with(road, locals, self, ep_grid, key_of, proj);
}

struct HitOnRoad {
  double road_s = 0;
  L2 p;
  L2 rail_tangent;
  long long rail_id = 0;
  double driven_s = 0;
  double angle_deg = 0;
};

}  // namespace

double road_width_m(const Road& r) {
  if (r.width_m > 0.5) return std::clamp(r.width_m, 2.5, 14.0);
  if (r.lanes > 0.0) return std::clamp(r.lanes * 3.2 + 0.6, 3.0, 14.0);
  if (r.highway == "motorway" || r.highway == "trunk" || r.highway == "motorway_link")
    return 8.0;
  if (r.highway == "primary" || r.highway == "secondary" || r.highway == "tertiary" ||
      r.highway == "primary_link" || r.highway == "secondary_link" ||
      r.highway == "tertiary_link")
    return 7.0;
  if (r.highway == "residential" || r.highway == "unclassified" || r.highway == "living_street" ||
      r.highway == "road")
    return 5.2;
  if (r.highway == "service") return 4.2;
  if (r.highway == "track") return 3.6;
  return 5.0;
}

void build_crossings(const CorridorData& data, const Projection& proj, const DrivenLine& line,
                     HeightFn rail_top_at, HeightFn ground_at, const LinesideOptions& opt,
                     LinesideScene& scene) {
  if (!line.valid()) return;
  const auto& dpts = line.points();
  std::vector<L2> dlocal;
  dlocal.reserve(dpts.size());
  for (auto& p : dpts) dlocal.push_back({p.x, p.north});
  std::vector<double> dcum;
  dcum.push_back(0.0);
  for (std::size_t i = 1; i < dlocal.size(); ++i)
    dcum.push_back(dcum.back() + len2d(dlocal[i] - dlocal[i - 1]));

  // All rail ways in the corridor, local.
  struct RailPoly {
    long long id;
    std::vector<L2> pts;
    bool at_grade;
    bool active;
  };
  std::vector<RailPoly> rails;
  std::vector<const RailWay*> all_rail_way;         // every rail way with 2+ points
  std::vector<std::vector<L2>> all_rail_local;      // its local polyline, same order
  for (auto& w : data.rail_ways) {
    if (w.points.size() < 2) continue;
    all_rail_way.push_back(&w);
    all_rail_local.push_back(to_local_poly(proj, w.points));
    if (w.bridge || w.tunnel) continue;
    rails.push_back({w.id, all_rail_local.back(), true, is_active_rail(w)});
  }

  // Local road polylines for every non-excluded road, built once, plus a
  // grid of road endpoints so chain_road is only run where a neighbour exists.
  std::vector<RoadLocal> locals;
  locals.reserve(data.roads.size());
  std::vector<size_t> local_of_road(data.roads.size(), SIZE_MAX);
  for (size_t i = 0; i < data.roads.size(); ++i) {
    auto& o = data.roads[i];
    if (road_excluded(o) || o.points.size() < 2) continue;
    local_of_road[i] = locals.size();
    locals.push_back({&o, to_local_poly(proj, o.points)});
  }
  const double ep_cell = 2.0;
  auto ep_key = [](long long ix, long long iz) { return (ix << 32) ^ (iz & 0xffffffffLL); };
  auto key_of = [](double ix, double iz) -> long long {
    return ((long long)ix << 32) ^ ((long long)iz & 0xffffffffLL);
  };
  std::map<long long, std::vector<std::pair<size_t, int>>> ep_grid;
  for (size_t li = 0; li < locals.size(); ++li) {
    const auto& lp = locals[li].pts;
    if (lp.size() < 2) continue;
    for (int e = 0; e < 2; ++e) {
      const L2& pt = e == 0 ? lp.front() : lp.back();
      long long ix = (long long)std::floor(pt.x / ep_cell), iz = (long long)std::floor(pt.n / ep_cell);
      ep_grid[ep_key(ix, iz)].push_back({li, e});
    }
  }
  auto has_neighbour_endpoint = [&](size_t li) {
    const auto& lp = locals[li].pts;
    for (const L2& tip : {lp.front(), lp.back()}) {
      long long ix = (long long)std::floor(tip.x / ep_cell), iz = (long long)std::floor(tip.n / ep_cell);
      for (long long a = -2; a <= 2; ++a)
        for (long long b = -2; b <= 2; ++b) {
          auto it = ep_grid.find(ep_key(ix + a, iz + b));
          if (it == ep_grid.end()) continue;
          for (auto& ke : it->second) {
            size_t k = ke.first;
            if (k == li) continue;
            const auto& op = locals[k].pts;
            if (op.size() < 2) continue;
            if (len2d(op.front() - tip) <= 1.2 || len2d(op.back() - tip) <= 1.2) return true;
          }
        }
    }
    return false;
  };

  // Grid of driven-line segments: a road segment can only cross segments in
  // the cells its bounding box touches.
  const double dl_cell = 32.0;
  std::map<long long, std::vector<size_t>> dl_grid;
  for (size_t di = 0; di + 1 < dlocal.size(); ++di) {
    const L2& a = dlocal[di];
    const L2& b = dlocal[di + 1];
    long long x0 = (long long)std::floor(std::min(a.x, b.x) / dl_cell);
    long long x1 = (long long)std::floor(std::max(a.x, b.x) / dl_cell);
    long long z0 = (long long)std::floor(std::min(a.n, b.n) / dl_cell);
    long long z1 = (long long)std::floor(std::max(a.n, b.n) / dl_cell);
    for (long long ix = x0; ix <= x1; ++ix)
      for (long long iz = z0; iz <= z1; ++iz) dl_grid[ep_key(ix, iz)].push_back(di);
  }
  std::vector<size_t> cand_di;

  std::vector<L2> crossed_centres;

  for (size_t road_i = 0; road_i < data.roads.size(); ++road_i) {
    auto& road_ref = data.roads[road_i];
    if (road_excluded(road_ref)) continue;
    size_t li = local_of_road[road_i];
    if (li == SIZE_MAX) continue;
    // Use the chained road centreline so split OSM ways are one road.
    std::vector<L2> rpts;
    if (has_neighbour_endpoint(li))
      rpts = to_local_poly(proj, chain_road_with(road_ref, locals, li, ep_grid, key_of, proj));
    else
      rpts = locals[li].pts;
    if (rpts.size() < 2) continue;
    std::vector<double> rcum = cumulative(rpts);

    std::vector<HitOnRoad> hits;
    for (std::size_t ri = 0; ri + 1 < rpts.size(); ++ri) {
      L2 ra = rpts[ri], rb = rpts[ri + 1];
      double seg_len = len2d(rb - ra);
      if (seg_len < 1e-6) continue;
      L2 rt = unit(rb - ra);
      cand_di.clear();
      {
        long long x0 = (long long)std::floor(std::min(ra.x, rb.x) / dl_cell);
        long long x1 = (long long)std::floor(std::max(ra.x, rb.x) / dl_cell);
        long long z0 = (long long)std::floor(std::min(ra.n, rb.n) / dl_cell);
        long long z1 = (long long)std::floor(std::max(ra.n, rb.n) / dl_cell);
        for (long long ix = x0; ix <= x1; ++ix)
          for (long long iz = z0; iz <= z1; ++iz) {
            auto it = dl_grid.find(ep_key(ix, iz));
            if (it == dl_grid.end()) continue;
            cand_di.insert(cand_di.end(), it->second.begin(), it->second.end());
          }
        std::sort(cand_di.begin(), cand_di.end());
        cand_di.erase(std::unique(cand_di.begin(), cand_di.end()), cand_di.end());
      }
      for (std::size_t di : cand_di) {
        if (di + 1 >= dlocal.size()) continue;
        double t = 0, u = 0;
        L2 ip;
        if (!seg_intersect(ra, rb, dlocal[di], dlocal[di + 1], &t, &u, &ip)) continue;
        L2 ut = unit(dlocal[di + 1] - dlocal[di]);
        double ang = std::acos(std::clamp(std::fabs(dot(rt, ut)), 0.0, 1.0)) * 180.0 / M_PI;
        if (ang < opt.crossing_min_angle_deg) continue;
        // Rail at grade here? Nearest rail way to the driven point must not
        // carry a bridge or tunnel tag, and must be an active railway.
        L2 dp = ip;
        double best_d = 1e30;
        const RailWay* nearest = nullptr;
        for (size_t wi = 0; wi < all_rail_way.size(); ++wi) {
          auto& w = *all_rail_way[wi];
          double d = dist_point_polyline(dp, all_rail_local[wi]);
          if (d < best_d) {
            best_d = d;
            nearest = &w;
          }
        }
        if (nearest && best_d <= 12.0) {
          if (nearest->bridge || nearest->tunnel) continue;
          if (!is_active_rail(*nearest)) continue;
          if ((nearest->service == "siding" || nearest->service == "spur" ||
               nearest->service == "yard") &&
              best_d > 3.0)
            continue;
        }
        HitOnRoad h;
        h.road_s = rcum[ri] + seg_len * t;
        h.p = ip;
        h.rail_tangent = ut;
        h.rail_id = nearest && best_d <= 12.0 ? nearest->id : 0;
        h.driven_s = dcum[di] + len2d(dlocal[di + 1] - dlocal[di]) * u;
        h.angle_deg = ang;
        hits.push_back(h);
      }
    }
    if (hits.empty()) continue;
    std::sort(hits.begin(), hits.end(),
              [](const HitOnRoad& a, const HitOnRoad& b) { return a.road_s < b.road_s; });

    // Cluster hits on the same road (several tracks at one crossing).
    std::vector<std::vector<HitOnRoad>> clusters;
    for (auto& h : hits) {
      if (clusters.empty() || h.road_s - clusters.back().back().road_s > 15.0)
        clusters.push_back({h});
      else
        clusters.back().push_back(h);
    }

    for (auto& cl : clusters) {
      // Cluster centre = mean point, road arc midpoint.
      double s_lo = cl.front().road_s, s_hi = cl.back().road_s;
      double cl_s = 0.5 * (s_lo + s_hi);
      L2 cl_point = road_at(rpts, rcum, cl_s).p;
      bool duplicate = false;
      for (auto& c : crossed_centres)
        if (len2d(c - cl_point) < 5.0) duplicate = true;
      if (duplicate) continue;
      ArcPoint cl_arc = road_at(rpts, rcum, cl_s);
      L2 rt = cl_arc.tangent;      // road direction
      L2 rperp = {-rt.n, rt.x};    // road left normal
      double w_road = road_width_m(road_ref);
      double deck_w = w_road + 2.0 * std::min(opt.crossing_shoulder_m, 0.4);

      // Find every rail way (at grade, not on a bridge/tunnel) that crosses
      // the road near this cluster, and measure the deck span along the road.
      double deck_s_min = 1e30, deck_s_max = -1e30;
      std::vector<long long> rail_ids;
      int tracks = 0;
      for (auto& rp : rails) {
        bool used = false;
        for (std::size_t i = 0; i + 1 < rp.pts.size(); ++i) {
          // intersect rail segment with the chained road polyline
          for (std::size_t ri = 0; ri + 1 < rpts.size(); ++ri) {
            double t = 0, u = 0;
            L2 ip;
            if (!seg_intersect(rp.pts[i], rp.pts[i + 1], rpts[ri], rpts[ri + 1], &t, &u, &ip))
              continue;
            double rs = rcum[ri] + len2d(rpts[ri + 1] - rpts[ri]) * u;
            if (std::fabs(rs - cl_s) > 35.0) continue;
            L2 u_rail = unit(rp.pts[i + 1] - rp.pts[i]);
            // Road-arc span where this rail crosses the road corridor edges.
            double along_min = rs, along_max = rs;
            double denom = dot(u_rail, rperp);
            if (std::fabs(denom) > 1e-6) {
              double s_edge_vals[2];
              for (int e = 0; e < 2; ++e) {
                double off = (e == 0 ? 1.0 : -1.0) * deck_w * 0.5;
                double base = dot(ip - cl_point, rperp);
                double alpha = (off - base) / denom;
                s_edge_vals[e] = rs + dot(u_rail * alpha, rt);
              }
              along_min = std::min(s_edge_vals[0], s_edge_vals[1]);
              along_max = std::max(s_edge_vals[0], s_edge_vals[1]);
            }
            // The deck must also clear the rail gauge either side along the rail,
            // which extends the road-arc footprint by gauge/2 / sin(angle).
            double sin_ang = std::max(0.2, std::fabs(cross2(rt, u_rail)));
            double gauge_arc = (opt.rail_gauge_m * 0.5) / sin_ang;
            along_min -= gauge_arc;
            along_max += gauge_arc;
            deck_s_min = std::min(deck_s_min, along_min);
            deck_s_max = std::max(deck_s_max, along_max);
            if (!used) {
              used = true;
              ++tracks;
              rail_ids.push_back(rp.id);
            }
          }
        }
      }
      // The driven line itself is always a track on the deck.
      if (tracks == 0) {
        double gc = opt.rail_gauge_m * 0.5 + opt.crossing_margin_m;
        deck_s_min = std::min(deck_s_min, s_lo - gc);
        deck_s_max = std::max(deck_s_max, s_hi + gc);
        tracks = 1;
      }
      if (deck_s_min > 1e29) {
        deck_s_min = s_lo - 3.0;
        deck_s_max = s_hi + 3.0;
      }
      deck_s_min -= opt.crossing_margin_m;
      deck_s_max += opt.crossing_margin_m;
      // Clamp the deck to a sane size around the cluster.
      deck_s_min = std::max(deck_s_min, cl_s - 60.0);
      deck_s_max = std::min(deck_s_max, cl_s + 60.0);
      if (deck_s_max - deck_s_min < 4.0) {
        double mid = 0.5 * (deck_s_min + deck_s_max);
        deck_s_min = mid - 2.0;
        deck_s_max = mid + 2.0;
      }
      double deck_len = deck_s_max - deck_s_min;
      ArcPoint deck_mid = road_at(rpts, rcum, 0.5 * (deck_s_min + deck_s_max));
      LatLon cl_ll = to_ll(proj, deck_mid.p);
      double ds_avg = 0.0;
      for (auto& h : cl) ds_avg += h.driven_s;
      ds_avg /= std::max<std::size_t>(1, cl.size());
      double rt_y = line.rail_top_at_s(ds_avg);
      double deck_top = rt_y;  // flush with the rail head
      double thickness = 0.30;
      // Deck ribbon along the road arc from deck_s_min to deck_s_max: the top face
      // is at the rail head, and it follows the road exactly so the ramps join it
      // with no gap even where the road bends at the crossing.
      {
        double hw = deck_w * 0.5;
        int nd = std::max(2, (int)std::ceil(deck_len / 1.5));
        std::vector<L2> dl;
        dl.reserve(nd + 1);
        for (int k = 0; k <= nd; ++k) dl.push_back(road_at(rpts, rcum, deck_s_min + deck_len * k / nd).p);
        for (int k = 0; k < nd; ++k) {
          L2 a = dl[k], b = dl[k + 1];
          L2 ta = unit(b - a);
          L2 na = {-ta.n, ta.x};
          auto P = [&](L2 p, double off, double y) { return world(proj, p + na * off, y); };
          scene.deck_mesh.add_quad_double(P(a, hw, deck_top), P(a, -hw, deck_top), P(b, -hw, deck_top),
                                          P(b, hw, deck_top), 0.46f, 0.46f, 0.44f);
          scene.deck_mesh.add_quad_double(P(a, hw, deck_top - thickness), P(b, hw, deck_top - thickness),
                                          P(b, hw, deck_top), P(a, hw, deck_top), 0.40f, 0.40f, 0.38f);
          scene.deck_mesh.add_quad_double(P(a, -hw, deck_top - thickness), P(b, -hw, deck_top - thickness),
                                          P(b, -hw, deck_top), P(a, -hw, deck_top), 0.40f, 0.40f, 0.38f);
        }
        for (int e = 0; e < 2; ++e) {
          ArcPoint ep = road_at(rpts, rcum, e == 0 ? deck_s_min : deck_s_max);
          L2 tp = ep.tangent;
          L2 np = {-tp.n, tp.x};
          scene.deck_mesh.add_box(world(proj, ep.p, deck_top - thickness * 0.5), world_vec(tp.x, tp.n),
                                  world_vec(np.x, np.n), {0, 1, 0}, 0.05, hw, thickness * 0.5, 0.40f,
                                  0.40f, 0.38f);
        }
        // Rail heads across the deck: two steel strips at rail-head level so
        // the train has rails through the crossing (flush with the deck).
        if (!cl.empty()) {
          L2 ip = cl.front().p;
          L2 ut = cl.front().rail_tangent;
          L2 un = {-ut.n, ut.x};
          double half_along = 0.5 * deck_len * std::max(0.3, std::fabs(dot(ut, rt))) + 0.2;
          double hg = opt.rail_gauge_m * 0.5;
          double rlw = 0.037;
          double ry = deck_top + 0.004;
          for (int sgn = -1; sgn <= 1; sgn += 2) {
            double oc = sgn * hg;
            L2 c0 = ip - ut * half_along, c1 = ip + ut * half_along;
            Vec3 aL = world(proj, c0 + un * (oc - rlw), ry), aR = world(proj, c0 + un * (oc + rlw), ry);
            Vec3 bL = world(proj, c1 + un * (oc - rlw), ry), bR = world(proj, c1 + un * (oc + rlw), ry);
            scene.deck_mesh.add_quad_double(aL, aR, bR, bL, 0.56f, 0.56f, 0.58f);
          }
        }
      }

      // --- Approaches on both sides -------------------------------------
      double ramp_len[2] = {0.0, 0.0};
      double ramp_grade[2] = {0.0, 0.0};
      bool joined[2] = {false, false};
      const double road_total = rcum.back();
      const double min_ramp = 2.0;
      struct Side {
        int dir;       // -1 = before the deck, +1 = after the deck
        double edge_s; // deck edge arc position
        double limit_s; // mapped road end
      };
      Side sides[2] = {{-1, deck_s_min, 0.0}, {+1, deck_s_max, road_total}};
      std::vector<ArcPoint> side_pts[2];
      for (int si = 0; si < 2; ++si) {
        Side sd = sides[si];
        double mapped_avail = std::fabs(sd.limit_s - sd.edge_s);
        joined[si] = mapped_avail > 0.75;
        // Ramp from the deck edge down (or up) to the ground over a short run:
        // L is the run needed for the height difference at the 1 in 25 limit,
        // measured at 3 m from the deck edge and capped so a hillside never
        // makes the ramp chase the terrain. Beyond L the road follows the
        // graded ground. The ramp surface is never below the ground, so the
        // terrain cannot bury it.
        double gy_near = ground_at(to_ll(proj, road_at(rpts, rcum, sd.edge_s + sd.dir * 3.0).p)) + 0.12;
        double L = std::clamp(std::fabs(gy_near - deck_top) / std::max(1e-4, opt.ramp_max_grade), min_ramp, 14.0);
        double end_y = ground_at(to_ll(proj, road_at(rpts, rcum, sd.edge_s + sd.dir * L).p)) + 0.12;
        double need = std::fabs(end_y - deck_top) / std::max(1e-4, opt.ramp_max_grade);
        if (need > L) {
          L = std::min(need, 30.0);
          end_y = ground_at(to_ll(proj, road_at(rpts, rcum, sd.edge_s + sd.dir * L).p)) + 0.12;
        }
        ramp_len[si] = L;
        ramp_grade[si] = L > 1e-6 ? std::fabs(end_y - deck_top) / L : 0.0;

        // Strip from the deck edge through the ramp and along the mapped road
        // up to its mapped end (or the ramp end when the road is not mapped
        // beyond the crossing: no stub of road past the mapped road).
        double span = joined[si] ? std::max(L, mapped_avail) : L;
        double step = 2.0;
        const double hw = w_road * 0.5;
        // Ground height under the road at arc position sa: the highest of
        // three points across the road width, so the strip never sinks under
        // the terrain triangles between grid columns.
        auto road_ground = [&](double sa) {
          double g = -1e30;
          // Sample along the road too (sa +- 0.8 m): a convex ground crease
          // (cut crest) between two samples must not push through the strip.
          for (double dsa : {-0.8, 0.0, 0.8}) {
            double sb = std::max(0.0, sa + dsa);
            ArcPoint ap = road_at(rpts, rcum, sd.edge_s + sd.dir * sb);
            L2 nn = {-ap.tangent.n, ap.tangent.x};
            for (double off : {-hw, 0.0, hw}) {
              L2 q = ap.p + nn * off;
              g = std::max(g, ground_at(to_ll(proj, q)));
            }
          }
          return g + 0.12;  // road surface sits just above the ground
        };
        std::vector<std::pair<double, double>> prof;  // (distance, y)
        int nr = std::max(1, (int)std::ceil(L / step));
        for (int k = 0; k <= nr; ++k) {
          double dd = L * k / nr;
          double gy = road_ground(dd);
          double y;
          if (k == 0)
            y = deck_top;
          else {
            double chord = deck_top + (end_y - deck_top) * (dd / L);
            y = std::max(chord, gy);  // never below the ground
          }
          prof.push_back({dd, y});
        }
        if (span > L + 0.05) {
          int nm = std::max(1, (int)std::ceil((span - L) / step));
          for (int k = 1; k <= nm; ++k) {
            double dd = L + (span - L) * k / nm;
            prof.push_back({dd, road_ground(dd)});  // follows the graded ground
          }
        }
        // Seam y at d = L (end of ramp) so ramp and road meet exactly.
        end_y = std::max(end_y, prof[nr].second);
        for (int k = 0; k <= nr; ++k) {
          double dd = L * k / nr;
          if (k == 0) prof[k].second = deck_top;
          else prof[k].second = std::max(deck_top + (end_y - deck_top) * (dd / L), prof[k].second);
        }
        std::vector<ArcPoint> strip;
        for (auto& pr : prof) {
          ArcPoint ap = road_at(rpts, rcum, sd.edge_s + sd.dir * pr.first);
          ap.y = pr.second;
          strip.push_back(ap);
        }
        side_pts[si] = strip;

        // Mitered left normals at every strip sample so neighbouring quads
        // share their corner points exactly (no wedge gaps at road bends).
        std::vector<L2> mit(strip.size());
        for (std::size_t k = 0; k < strip.size(); ++k) {
          L2 n_prev{0, 0}, n_next{0, 0};
          if (k > 0) { L2 t = unit(strip[k].p - strip[k - 1].p); n_prev = {-t.n, t.x}; }
          if (k + 1 < strip.size()) { L2 t = unit(strip[k + 1].p - strip[k].p); n_next = {-t.n, t.x}; }
          L2 m = n_prev + n_next;
          double ml = len2d(m);
          L2 ref = k + 1 < strip.size() ? n_next : n_prev;
          if (ml < 0.05) { mit[k] = ref; continue; }
          L2 mu = m * (1.0 / ml);
          mit[k] = mu * (1.0 / std::max(0.55, dot(mu, ref)));
        }
        // Build quads. Ramp part (d <= L) goes to ramp_mesh, rest to road_mesh.
        double acc = 0.0;
        for (std::size_t k = 0; k + 1 < strip.size(); ++k) {
          auto& a = strip[k];
          auto& b = strip[k + 1];
          L2 na = mit[k];
          L2 nb = mit[k + 1];
          double hw = w_road * 0.5;
          Vec3 aL = world(proj, a.p + na * hw, a.y);
          Vec3 aR = world(proj, a.p - na * hw, a.y);
          Vec3 bL = world(proj, b.p + nb * hw, b.y);
          Vec3 bR = world(proj, b.p - nb * hw, b.y);
          double seg = len2d(b.p - a.p);
          double dm = acc + 0.5 * seg;
          acc += seg;
          bool is_ramp = dm <= L + 0.01;
          Mesh& m = is_ramp ? scene.ramp_mesh : scene.road_mesh;
          float col = is_ramp ? 0.38f : 0.31f;
          m.add_quad_double(aR, aL, bL, bR, col, col, col + 0.02f);
          // Low kerb walls either side so the road approach reads as a road.
          L2 aLo = a.p + na * (hw + 0.18), bLo = b.p + nb * (hw + 0.18);
          L2 aRo = a.p - na * (hw + 0.18), bRo = b.p - nb * (hw + 0.18);
          Vec3 aLl = world(proj, aLo, a.y + 0.12);
          Vec3 bLl = world(proj, bLo, b.y + 0.12);
          Vec3 aRl = world(proj, aRo, a.y + 0.12);
          Vec3 bRl = world(proj, bRo, b.y + 0.12);
          m.add_quad_double(aL, aLl, bLl, bL, 0.60f, 0.60f, 0.58f);
          m.add_quad_double(aRl, aR, bR, bRl, 0.60f, 0.60f, 0.58f);
          // Side skirt from the kerb down into the ground so the road edge is always closed
          // (the road never floats and no terrain triangle pokes through it).
          Vec3 aLg = world(proj, aLo, ground_at(to_ll(proj, aLo)) - 0.05);
          Vec3 bLg = world(proj, bLo, ground_at(to_ll(proj, bLo)) - 0.05);
          m.add_quad_double(aLl, aLg, bLg, bLl, 0.40f, 0.39f, 0.36f);
          Vec3 aRg = world(proj, aRo, ground_at(to_ll(proj, aRo)) - 0.05);
          Vec3 bRg = world(proj, bRo, ground_at(to_ll(proj, bRo)) - 0.05);
          m.add_quad_double(aRg, aRl, bRl, bRg, 0.40f, 0.39f, 0.36f);
        }
      }

      // Joined centre line through the crossing (side A reversed, deck, side B).
      std::vector<Vec3> centre_world;
      for (int k = static_cast<int>(side_pts[0].size()) - 1; k >= 0; --k) {
        auto& a = side_pts[0][k];
        centre_world.push_back(world(proj, a.p, a.y));
      }
      centre_world.push_back(world(proj, cl_arc.p, deck_top));
      for (auto& b : side_pts[1]) centre_world.push_back(world(proj, b.p, b.y));

      CrossingResult cr;
      cr.road_id = road_ref.id;
      cr.rail_id = cl.front().rail_id;
      cr.road_name = road_ref.name;
      cr.road_kind = road_ref.highway;
      cr.pos = cl_ll;
      cr.world = world(proj, deck_mid.p, deck_top);
      cr.rail_ids = rail_ids;
      if (cr.rail_id != 0 &&
          std::find(cr.rail_ids.begin(), cr.rail_ids.end(), cr.rail_id) == cr.rail_ids.end())
        cr.rail_ids.push_back(cr.rail_id);
      cr.track_count = tracks;
      cr.rail_top_y = rt_y;
      cr.deck_top_y = deck_top;
      cr.flush_error_m = std::fabs(deck_top - rt_y);
      cr.deck_length_m = deck_len;
      cr.deck_width_m = deck_w;
      cr.ramp_length_a_m = ramp_len[0];
      cr.ramp_length_b_m = ramp_len[1];
      cr.max_ramp_grade = std::max(ramp_grade[0], ramp_grade[1]);
      cr.road_joined_both_sides = joined[0] && joined[1];
      cr.crossing_angle_deg = cl.front().angle_deg;
      cr.road_dir = world_vec(rt.x, rt.n);
      cr.road_centre_world = centre_world;
      cr.road_centre.reserve(centre_world.size());
      // Back to lat/lon is not needed for every sample; store crossing pos.
      crossed_centres.push_back(cl_point);

      char buf[320];
      std::snprintf(buf, sizeof(buf),
                    "crossing road=%lld '%s' (%s) at %.6f,%.6f tracks=%d deck=%.2fx%.2f m "
                    "flush_err=%.4f m rampA=%.1f m (%.2f%%) rampB=%.1f m (%.2f%%) "
                    "joined_both_sides=%s angle=%.1f deg",
                    cr.road_id, cr.road_name.c_str(), cr.road_kind.c_str(), cr.pos.lat, cr.pos.lon,
                    cr.track_count, cr.deck_length_m, cr.deck_width_m, cr.flush_error_m,
                    cr.ramp_length_a_m, cr.max_ramp_grade * 100.0, cr.ramp_length_b_m,
                    cr.max_ramp_grade * 100.0, cr.road_joined_both_sides ? "yes" : "no",
                    cr.crossing_angle_deg);
      scene.diagnostics.push_back(buf);
      if (cr.max_ramp_grade > opt.ramp_max_grade + 1e-4)
        scene.diagnostics.push_back("WARNING: crossing ramp steeper than 1 in 25");
      scene.crossings.push_back(std::move(cr));
    }
  }
}

}  // namespace ow
