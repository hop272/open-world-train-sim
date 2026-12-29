// Stations from map tags: platforms 0.9 m above rail top, edge 1.60 m from
// the track centre line, white safety line, one name board per station,
// tagged footbridges and subways that clear the loading gauge.
#include "ow/lineside.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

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
L2 left_normal(L2 t) { return {-t.n, t.x}; }
L2 to_l2(const Projection& proj, LatLon p) {
  LocalPoint lp = proj.to_local(p);
  return {lp.x, lp.north};
}
LatLon to_ll(const Projection& proj, L2 p) { return proj.from_local({p.x, p.n}); }
Vec3 world(L2 p, double y) { return {p.x, y, -p.n}; }
Vec3 world_vec(double ex, double en, double y = 0) { return {ex, y, -en}; }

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

struct PendingStation {
  StationResult res;
  bool has_node = false;
  L2 node_local;
};

}  // namespace

void build_stations(const CorridorData& data, const Projection& proj, const DrivenLine& line,
                    HeightFn /*rail_top_at*/, HeightFn ground_at, const LinesideOptions& opt,
                    LinesideScene& scene, const std::vector<ExtraRail>& extra_rails) {
  if (!line.valid()) return;

  struct Box2 {
    double x0 = 1e30, x1 = -1e30, n0 = 1e30, n1 = -1e30;
    void add(const L2& p) {
      x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
      n0 = std::min(n0, p.n); n1 = std::max(n1, p.n);
    }
    bool overlaps(const Box2& o, double pad) const {
      return x0 - pad <= o.x1 && x1 + pad >= o.x0 && n0 - pad <= o.n1 && n1 + pad >= o.n0;
    }
  };
  struct RailPoly {
    long long id;
    std::vector<L2> pts;
    Box2 box;
  };
  std::vector<RailPoly> rails;
  for (auto& w : data.rail_ways) {
    if (w.points.size() < 2) continue;
    RailPoly rp{w.id, to_local_poly(proj, w.points), Box2()};
    for (auto& p : rp.pts) rp.box.add(p);
    rails.push_back(std::move(rp));
  }
  struct RoadPoly {
    std::vector<L2> pts;
    Box2 box;
  };
  std::vector<RoadPoly> road_polys;
  std::vector<std::vector<L2>> footway_polys;
  for (auto& r : data.roads) {
    if (r.points.size() < 2) continue;
    auto lp = to_local_poly(proj, r.points);
    if (r.is_footway) {
      if (r.bridge || r.tunnel) footway_polys.push_back(lp);
    } else {
      RoadPoly rp{lp, Box2()};
      for (auto& p : lp) rp.box.add(p);
      road_polys.push_back(std::move(rp));
    }
  }

  // Carrier tracks: 0 = the driven line, 1.. = every other track in the corridor.
  // A platform is built along the track nearest to its centroid, so platforms of
  // every track in the corridor are built at their own rail height and offset.
  struct Carrier {
    std::vector<L2> poly;
    Box2 box;
    std::unique_ptr<DrivenLine> owned;
    const DrivenLine* line = nullptr;
    std::vector<const std::vector<L2>*> other_rails;  // OSM rails that are not this track
  };
  std::vector<Carrier> carriers;
  {
    Carrier c;
    for (auto& p : line.latlons()) c.poly.push_back(to_l2(proj, p));
    for (auto& p : c.poly) c.box.add(p);
    c.line = &line;
    carriers.push_back(std::move(c));
  }
  for (auto& er : extra_rails) {
    if (er.points.size() < 2 || er.rail_y.size() != er.points.size()) continue;
    Carrier c;
    c.poly = to_local_poly(proj, er.points);
    for (auto& p : c.poly) c.box.add(p);
    std::vector<L2> lp = c.poly;
    std::vector<double> top = er.rail_y;
    auto fn = [lp, top, &proj](LatLon p) -> double {
      L2 q = to_l2(proj, p);
      double best = 1e30, y = top.empty() ? 0.0 : top[0];
      for (std::size_t i = 0; i + 1 < lp.size(); ++i) {
        L2 d = lp[i + 1] - lp[i];
        double l2 = dot(d, d);
        double t = l2 > 1e-12 ? std::clamp(dot(q - lp[i], d) / l2, 0.0, 1.0) : 0.0;
        L2 f = lp[i] + d * t;
        double dd = len2d(q - f);
        if (dd < best) {
          best = dd;
          y = top[i] + (top[i + 1] - top[i]) * t;
        }
      }
      return y;
    };
    c.owned = std::make_unique<DrivenLine>(er.points, proj, fn);
    c.line = c.owned.get();
    carriers.push_back(std::move(c));
  }
  for (auto& c : carriers) {
    for (auto& rp : rails) {
      // Only rail ways within 2.5 m of this carrier can have a point with
      // |offset| < 2.5; skip the rest without projecting every point.
      if (!c.box.overlaps(rp.box, 3.0)) {
        c.other_rails.push_back(&rp.pts);
        continue;
      }
      int near = 0, tot = 0;
      for (auto& p : rp.pts) {
        ++tot;
        auto h = c.line->project({p.x, p.n});
        if (h.ok && std::fabs(h.offset) < 2.5) ++near;
      }
      if (tot == 0 || near * 2 >= tot) continue;  // this OSM way is the carrier itself
      c.other_rails.push_back(&rp.pts);
    }
  }

  struct StationNode {
    const Station* st;
    L2 local;
  };
  std::vector<StationNode> station_nodes;
  for (auto& s : data.stations) station_nodes.push_back({&s, to_l2(proj, s.pos)});

  std::map<long long, PendingStation> pending;

  for (auto& plat : data.platforms) {
    if (plat.points.size() < 2) continue;
    auto lp = to_local_poly(proj, plat.points);
    L2 centre{0, 0};
    for (auto& p : lp) centre = centre + p;
    centre = centre * (1.0 / lp.size());

    // Nearest carrier track to the platform centroid.
    int ci = -1;
    double best_track = 1e30;
    for (int c = 0; c < static_cast<int>(carriers.size()); ++c) {
      double d = dist_point_polyline(centre, carriers[c].poly);
      if (d < best_track - 0.05) {
        best_track = d;
        ci = c;
      }
    }
    if (ci < 0 || best_track > opt.platform_reach_m + 6.0) {
      char buf[220];
      std::snprintf(buf, sizeof(buf),
                    "platform %lld skipped: no track near it (nearest track %.1f m from centroid)",
                    plat.id, best_track);
      scene.diagnostics.push_back(buf);
      continue;
    }
    const DrivenLine& L = *carriers[ci].line;
    if (!L.valid()) continue;

    double sum_off = 0;
    int n_left = 0, n_right = 0;
    for (auto& p : lp) {
      auto h = L.project({p.x, p.n});
      if (!h.ok) continue;
      sum_off += h.offset;
      if (h.offset >= 0) ++n_left; else ++n_right;
    }
    if (n_left + n_right == 0) continue;
    double side = (n_left >= n_right) ? 1.0 : -1.0;
    if (n_left > 0 && n_right > 0) {
      double maj = std::max(n_left, n_right), mino = std::min(n_left, n_right);
      if (mino > maj * 0.25) continue;  // straddles the track
    }
    double s_min = 1e30, s_max = -1e30, min_abs = 1e30, max_abs = 0;
    for (auto& p : lp) {
      auto h = L.project({p.x, p.n});
      if (!h.ok) continue;
      double off = h.offset * side;
      if (off < -0.2) continue;
      double a = std::fabs(h.offset);
      min_abs = std::min(min_abs, a);
      max_abs = std::max(max_abs, a);
      s_min = std::min(s_min, h.s);
      s_max = std::max(s_max, h.s);
    }
    if (s_min > 1e29 || min_abs > opt.platform_reach_m) {
      char buf[200];
      std::snprintf(buf, sizeof(buf),
                    "platform %lld skipped: %.1f m from its track (reach %.1f m)", plat.id,
                    min_abs, opt.platform_reach_m);
      scene.diagnostics.push_back(buf);
      continue;
    }
    double mapped_offset = 0.5 * (min_abs + max_abs);
    double mapped_width = max_abs - min_abs;
    if (mapped_width < 1.0) mapped_width = opt.platform_default_width_m;
    mapped_width = std::clamp(mapped_width, opt.platform_min_width_m, opt.platform_max_width_m);

    double s0 = std::clamp(s_min, 0.0, L.length());
    double s1 = std::clamp(s_max, 0.0, L.length());
    if (s1 - s0 < 4.0) continue;

    // Roads near this platform only: the clearance test points lie within
    // platform_edge + width (<= 9.6 m) of the carrier between s0 and s1, so a
    // road whose bounding box is farther away can never fail the 0.45 m test.
    Box2 plat_box;
    {
      double tx = 0, ty = 0;
      for (double s = s0; s <= s1 + 1e-6; s += 2.0) {
        LocalPoint c = L.at(s, &tx, &ty);
        plat_box.add({c.x, c.north});
      }
      LocalPoint ce = L.at(s1, &tx, &ty);
      plat_box.add({ce.x, ce.north});
    }
    std::vector<const std::vector<L2>*> near_roads;
    for (auto& rp : road_polys)
      if (rp.box.overlaps(plat_box, 12.0)) near_roads.push_back(&rp.pts);

    // Shrink width until clear of other tracks, OSM rails and roads.
    double width = mapped_width;
    bool fits = false;
    for (; width >= opt.platform_min_width_m - 0.25 - 1e-6 && width >= opt.platform_min_width_m - 1e-6; width -= 0.25) {
      bool ok = true;
      for (double s = s0; ok && s <= s1 + 1e-6; s += 2.0) {
        double tx = 0, ty = 0;
        LocalPoint c = L.at(s, &tx, &ty);
        L2 nrm = left_normal({tx, ty});
        for (double off = opt.platform_edge_m; ok && off <= opt.platform_edge_m + width + 1e-6;
             off += 0.5) {
          L2 p = L2{c.x, c.north} + nrm * (side * off);
          for (auto* rp : carriers[ci].other_rails) {
            if (dist_point_polyline(p, *rp) < opt.platform_clearance_m - 1e-6) {
              ok = false;
              break;
            }
          }
          if (!ok) break;
          for (const auto* road : near_roads) {
            if (dist_point_polyline(p, *road) < 0.45) {
              ok = false;
              break;
            }
          }
        }
      }
      if (ok) {
        fits = true;
        break;
      }
    }
    if (!fits) {
      char buf[200];
      std::snprintf(buf, sizeof(buf),
                    "platform %lld skipped: no clear width between other lines and roads",
                    plat.id);
      scene.diagnostics.push_back(buf);
      continue;
    }
    width = std::max(width, opt.platform_min_width_m);

    // Find the station: matching name/ref first, else nearest within 150 m.
    const Station* best_st = nullptr;
    double best_score = 1e30;
    for (auto& sn : station_nodes) {
      double d = len2d(sn.local - centre);
      if (d > 150.0) continue;
      bool name_match = !plat.name.empty() && lower(sn.st->name) == lower(plat.name);
      bool ref_match = !plat.tags.get("ref").empty() &&
                       plat.tags.get("ref") == sn.st->tags.get("ref");
      double score = d + (name_match || ref_match ? -1000.0 : 0.0);
      if (score < best_score) {
        best_score = score;
        best_st = sn.st;
      }
    }
    std::string st_name = best_st ? best_st->name : plat.name;
    long long key = best_st ? best_st->id : 0;
    if (!st_name.empty()) {
      bool have = false;
      for (auto& kv : pending)
        if (kv.first == key) have = true;
      if (!have) {
        // One station per name: merge with any pending station of this name nearby.
        for (auto& kv : pending) {
          if (lower(kv.second.res.name) != lower(st_name)) continue;
          if (kv.first < 0 || len2d(kv.second.node_local - centre) < 400.0) {
            key = kv.first;
            break;
          }
        }
      }
    }
    if (key == 0) key = -plat.id - 1;
    auto it = pending.find(key);
    if (it == pending.end()) {
      PendingStation ps;
      ps.res.station_id = best_st ? best_st->id : key;
      ps.res.name = st_name;
      ps.res.pos = best_st ? best_st->pos : to_ll(proj, centre);
      ps.has_node = best_st != nullptr;
      ps.node_local = best_st ? to_l2(proj, best_st->pos) : centre;
      it = pending.emplace(key, ps).first;
    }
    PlatformResult pr;
    pr.osm_id = plat.id;
    pr.s0 = s0;
    pr.s1 = s1;
    pr.side = side > 0 ? 1 : -1;
    pr.width_m = width;
    pr.edge_m = opt.platform_edge_m;
    pr.mapped_offset_m = mapped_offset;
    pr.mapped_width_m = mapped_width;
    pr.carrier = ci;
    it->second.res.platforms.push_back(pr);
  }

  // Build platform geometry and one name board per station.
  for (auto& kv : pending) {
    PendingStation& ps = kv.second;
    if (ps.res.platforms.empty()) continue;
    int longest = -1;
    double best_len = -1;
    for (std::size_t pi = 0; pi < ps.res.platforms.size(); ++pi) {
      auto& p = ps.res.platforms[pi];
      const DrivenLine& line = *carriers[p.carrier].line;  // platform of its own track
      int side = p.side;
      double w = p.width_m;
      double top_min = 1e30, top_max = -1e30;
      const double step = 1.5;
      int n = std::max(2, static_cast<int>(std::ceil((p.s1 - p.s0) / step)) + 1);
      std::vector<double> ss;
      for (int k = 0; k < n; ++k)
        ss.push_back(p.s0 + (p.s1 - p.s0) * static_cast<double>(k) / (n - 1));

      auto at_pt = [&](double s, double off, double y) {
        double tx = 0, ty = 0;
        LocalPoint c = line.at(s, &tx, &ty);
        L2 nrm = left_normal({tx, ty});
        L2 q = L2{c.x, c.north} + nrm * (side * off);
        return world(q, y);
      };
      for (int k = 0; k + 1 < n; ++k) {
        double sA = ss[k], sB = ss[k + 1];
        double rA = line.rail_top_at_s(sA), rB = line.rail_top_at_s(sB);
        double tA = rA + opt.platform_height_m, tB = rB + opt.platform_height_m;
        top_min = std::min({top_min, tA, tB});
        top_max = std::max({top_max, tA, tB});
        double e = p.edge_m, o = p.edge_m + w;
        double baseA = rA - 0.35, baseB = rB - 0.35;
        // Top surface (looks up, both sides for safety).
        scene.platform_mesh.add_quad_double(at_pt(sA, e, tA), at_pt(sA, o, tA), at_pt(sB, o, tB),
                                            at_pt(sB, e, tB), 0.70f, 0.68f, 0.63f);
        // Front wall towards the track.
        scene.platform_mesh.add_quad_double(at_pt(sA, e, baseA), at_pt(sB, e, baseB),
                                            at_pt(sB, e, tB), at_pt(sA, e, tA), 0.58f, 0.56f,
                                            0.52f);
        // Back wall.
        scene.platform_mesh.add_quad_double(at_pt(sA, o, baseA), at_pt(sB, o, baseB),
                                            at_pt(sB, o, tB), at_pt(sA, o, tA), 0.58f, 0.56f,
                                            0.52f);
        // White safety line along the edge.
        double l0 = e + opt.safety_line_inset_m;
        double l1 = l0 + opt.safety_line_width_m;
        scene.safety_line_mesh.add_quad_double(at_pt(sA, l0, tA + 0.008),
                                               at_pt(sA, l1, tA + 0.008),
                                               at_pt(sB, l1, tB + 0.008),
                                               at_pt(sB, l0, tB + 0.008), 0.98f, 0.98f, 0.95f);
      }
      // End caps.
      for (double se : {p.s0, p.s1}) {
        double r = line.rail_top_at_s(se);
        double t = r + opt.platform_height_m;
        double base = r - 0.35;
        scene.platform_mesh.add_quad_double(at_pt(se, p.edge_m, base), at_pt(se, p.edge_m + w, base),
                                            at_pt(se, p.edge_m + w, t), at_pt(se, p.edge_m, t),
                                            0.55f, 0.53f, 0.50f);
      }
      p.top_y_min = top_min;
      p.top_y_max = top_max;
      if (p.s1 - p.s0 > best_len) {
        best_len = p.s1 - p.s0;
        longest = static_cast<int>(pi);
      }
    }

    // One name board per station, on the longest platform (along its own track).
    if (longest >= 0) {
      auto& p = ps.res.platforms[longest];
      const DrivenLine& line = *carriers[p.carrier].line;
      double sm = 0.5 * (p.s0 + p.s1);
      // Prefer the station node's along-track position when it is on the platform.
      if (ps.has_node) {
        auto hn = line.project({ps.node_local.x, ps.node_local.n});
        if (hn.s > p.s0 + 1.0 && hn.s < p.s1 - 1.0) sm = hn.s;
      }
      double r = line.rail_top_at_s(sm);
      double top = r + opt.platform_height_m;
      double tx = 0, ty = 0;
      LocalPoint c = line.at(sm, &tx, &ty);
      L2 t{tx, ty};
      L2 nrm = left_normal(t);               // + = left of travel
      int side = p.side;
      double board_off = p.edge_m + std::min(1.6, std::max(0.8, p.width_m * 0.5));
      L2 bp = L2{c.x, c.north} + nrm * (side * board_off);
      L2 facing_l2 = nrm * (-side);           // towards the track
      Vec3 facing = world_vec(facing_l2.x, facing_l2.n);
      L2 panel_axis = unit(L2{-facing_l2.n, facing_l2.x});  // along the panel
      // Posts.
      for (double k : {-0.95, 0.95}) {
        L2 pp = bp + panel_axis * k;
        scene.board_mesh.add_box(world(pp, top + 1.1), world_vec(t.x, t.n), world_vec(nrm.x, nrm.n),
                                 {0, 1, 0}, 0.05, 0.05, 1.1, 0.16f, 0.18f, 0.20f);
      }
      // Panel (2.2 m x 0.6 m) at 1.5 m to 2.1 m above the platform.
      scene.board_mesh.add_box(world(bp, top + 1.8), world_vec(panel_axis.x, panel_axis.n),
                               world_vec(facing_l2.x, facing_l2.n), {0, 1, 0}, 1.1, 0.03, 0.30,
                               0.96f, 0.96f, 0.94f);
      // Dark blue header strip on the panel.
      scene.board_mesh.add_box(world(bp, top + 2.08), world_vec(panel_axis.x, panel_axis.n),
                               world_vec(facing_l2.x, facing_l2.n), {0, 1, 0}, 1.1, 0.035, 0.04,
                               0.08f, 0.25f, 0.48f);
      ps.res.board_count = 1;
      ps.res.board_world = world(bp, top + 1.8);
      ps.res.board_facing = facing;
      ps.res.board_name = ps.res.name;
    }
    const DrivenLine& line0 = *carriers[0].line;
    ps.res.world = world(ps.node_local, line0.rail_top_at_s(line0.project({ps.node_local.x, ps.node_local.n}).s) + opt.platform_height_m);
    if (ps.res.name.empty()) ps.res.name = "Station";
    scene.stations.push_back(ps.res);
  }

  // --- Footbridges and subways from tagged ways -----------------------------
  // Only ways that carry bridge=yes or tunnel=yes are used. Ways that do not
  // cross the driven line are ignored.
  struct StationSpan {
    double s0, s1, top_y;
    int side;
    double edge, width;
    L2 centre;
  };
  std::vector<StationSpan> spans;
  bool any_driven_platform = false;
  for (auto& st : scene.stations) {
    for (auto& p : st.platforms) {
      if (p.carrier != 0) continue;  // spans and ramps are laid out on the driven line
      any_driven_platform = true;
      spans.push_back({p.s0, p.s1, 0.5 * (p.top_y_min + p.top_y_max), p.side, p.edge_m,
                       p.width_m, to_l2(proj, st.pos)});
    }
  }
  if (spans.empty() || !any_driven_platform) return;

  auto near_station = [&](double s) {
    for (auto& sp : spans)
      if (s >= sp.s0 - opt.footbridge_reach_m && s <= sp.s1 + opt.footbridge_reach_m) return true;
    return false;
  };
  auto platform_at = [&](double s, int side, L2* out, double* out_top) {
    double best = 1e30;
    bool found = false;
    for (auto& sp : spans) {
      if (s < sp.s0 - 5.0 || s > sp.s1 + 5.0) continue;
      if (sp.side != side) continue;
      double d = s < sp.s0 ? sp.s0 - s : (s > sp.s1 ? s - sp.s1 : 0.0);
      if (d < best) {
        best = d;
        found = true;
        double sc = std::clamp(s, sp.s0, sp.s1);
        (void)sc;
        *out = sp.centre;
        *out_top = sp.top_y;
      }
    }
    return found;
  };

  for (std::size_t wi = 0; wi < data.roads.size(); ++wi) {
    auto& r = data.roads[wi];
    if (!r.is_footway || r.points.size() < 2) continue;
    if (!(r.bridge || r.tunnel)) continue;
    auto lp = to_local_poly(proj, r.points);
    // Intersections with the driven line.
    std::vector<std::pair<double, L2>> cross;
    for (std::size_t i = 0; i + 1 < lp.size(); ++i) {
      for (std::size_t s = 0; s + 1 < line.points().size(); ++s) {
        LocalPoint a = line.points()[s], b = line.points()[s + 1];
        double t = 0, u = 0;
        L2 ip;
        if (!seg_intersect(lp[i], lp[i + 1], {a.x, a.north}, {b.x, b.north}, &t, &u, &ip)) continue;
        double ls = line.project({ip.x, ip.n}).s;
        cross.push_back({ls, ip});
      }
    }
    if (cross.empty()) continue;
    double cs = cross.front().first;
    if (!near_station(cs)) continue;
    L2 cp = cross.front().second;
    double rail_y = line.rail_top_at_s(cs);

    // Direction along the tagged way at the crossing.
    L2 way_dir{1, 0};
    double best_d = 1e30;
    for (std::size_t i = 0; i + 1 < lp.size(); ++i) {
      L2 mid = (lp[i] + lp[i + 1]) * 0.5;
      double d = len2d(mid - cp);
      if (d < best_d && len2d(lp[i + 1] - lp[i]) > 0.2) {
        best_d = d;
        way_dir = unit(lp[i + 1] - lp[i]);
      }
    }
    L2 perp = left_normal(way_dir);

    if (r.bridge) {
      // Underside must clear the loading gauge above the rail top.
      double underside = rail_y + opt.loading_gauge_m;
      double deck_mid_y = underside + opt.footbridge_thickness_m * 0.5;
      double deck_top = underside + opt.footbridge_thickness_m;
      double hw = opt.footbridge_width_m * 0.5;
      Vec3 u = world_vec(way_dir.x, way_dir.n), v = world_vec(perp.x, perp.n), wup = {0, 1, 0};
      // Deck ends: over the platform on that side when a platform exists at
      // this bridge (the stairs then run along the platform), else a fixed
      // span clear of the tracks.
      L2 ends[2];
      int plat_of[2] = {-1, -1};
      for (int ei = 0; ei < 2; ++ei) {
        double sd = (ei == 0 ? -1.0 : 1.0);
        double lat = 8.0;
        int best = -1;
        double best_out = 0.0;
        for (std::size_t spi = 0; spi < spans.size(); ++spi) {
          auto& sp = spans[spi];
          if (cs < sp.s0 - 2.0 || cs > sp.s1 + 2.0) continue;
          // Platforms are reached along the bridge axis (way_dir), across the tracks.
          double side_d = dot(sp.centre - cp, way_dir);
          if (side_d * sd <= 0.0) continue;  // platform is on the other side
          double outer = std::fabs(side_d) + sp.width * 0.5;
          if (outer > best_out) { best_out = outer; best = (int)spi; }
        }
        if (best >= 0) {
          lat = std::min(best_out - 0.2, opt.footbridge_reach_m + 6.0);
          plat_of[ei] = best;
        }
        ends[ei] = cp + way_dir * (sd * lat);
      }
      L2 dmid = (ends[0] + ends[1]) * 0.5;
      double half_span = 0.5 * len2d(ends[1] - ends[0]);
      if (half_span < 1.0) continue;
      // Deck.
      scene.bridge_mesh.add_box(world(dmid, deck_mid_y), u, v, wup, half_span, hw,
                                opt.footbridge_thickness_m * 0.5, 0.50f, 0.52f, 0.54f);
      // Parapets both sides.
      for (double sd : {-1.0, 1.0}) {
        L2 pp = dmid + perp * (sd * (hw - 0.07));
        scene.bridge_mesh.add_box(world(pp, deck_top + opt.footbridge_parapet_m * 0.5), u, v, wup,
                                  half_span, 0.07, opt.footbridge_parapet_m * 0.5, 0.62f, 0.64f,
                                  0.67f);
      }
      // Piers at ends that are not over a platform and stand clear of the rails.
      for (int ei = 0; ei < 2; ++ei) {
        if (plat_of[ei] >= 0) continue;
        L2 end = ends[ei];
        double d_rail = 1e30;
        for (auto& rp : rails) d_rail = std::min(d_rail, dist_point_polyline(end, rp.pts));
        double ground = ground_at(to_ll(proj, end));
        if (d_rail < 2.6) continue;  // do not put a pier inside the gauge
        if (ground < underside - 0.2) {
          scene.bridge_mesh.add_box(world(end, 0.5 * (ground + underside)), u, v, wup, 0.4, hw,
                                    0.5 * (underside - ground), 0.50f, 0.48f, 0.44f);
        }
      }
      // Stairs from both bridge ends: along the platform when the end is over
      // one, else down to the ground along the way direction.
      for (int ei = 0; ei < 2; ++ei) {
        L2 end = ends[ei];
        double dirn = (ei == 0 ? -1.0 : 1.0);
        L2 tgt{0, 0};
        double ty_final = 0.0;
        bool ok = false;
        if (plat_of[ei] >= 0) {
          auto& p = spans[plat_of[ei]];
          double s_end = line.project({end.x, end.n}).s;
          double avail = dirn > 0 ? (p.s1 - 1.0 - s_end) : (s_end - (p.s0 + 1.0));
          double rise = deck_top - p.top_y;
          double run = std::clamp(std::fabs(rise) * 1.75, 2.0, 14.0);
          if (avail > 2.0) run = std::min(run, avail);
          if (run >= 1.5) {
            tgt = end + way_dir * (dirn * run);
            ty_final = p.top_y;
            ok = true;
          }
        }
        if (!ok) {
          L2 near_out = end + way_dir * (dirn * 3.0);
          double gy0 = ground_at(to_ll(proj, near_out));
          double reach = std::clamp(std::fabs(deck_top - gy0) * 1.7, 2.0, 14.0);
          tgt = end + way_dir * (dirn * reach);
          ty_final = ground_at(to_ll(proj, tgt));
          ok = true;
        }
        L2 dvec = tgt - end;
        double run = len2d(dvec);
        double rise = ty_final - deck_top;
        if (run < 0.4) continue;
        L2 dunit = unit(dvec);
        L2 dperp = left_normal(dunit);
        int steps = std::max(2, static_cast<int>(std::ceil(std::fabs(rise) / 0.18)));
        double tread = run / steps;  // horizontal run per step
        double tw = hw * 0.86;
        for (int k = 0; k < steps; ++k) {
          double f1 = static_cast<double>(k + 1) / steps;
          double tread_top = deck_top + rise * f1;
          L2 c0 = end + dunit * (tread * (k + 0.5));
          double thick = 0.24;
          // Tread and riser.
          scene.bridge_mesh.add_box(world(c0, tread_top - thick * 0.5), world_vec(dunit.x, dunit.n),
                                    world_vec(dperp.x, dperp.n), wup, tread * 0.5, tw, thick * 0.5,
                                    0.52f, 0.54f, 0.56f);
          // Open railing on each side: handrail segment per step, and a post
          // every second step down to the tread.
          for (double sd : {-1.0, 1.0}) {
            L2 cw = c0 + dperp * (sd * (tw + 0.05));
            scene.bridge_mesh.add_box(world(cw, tread_top + 0.95), world_vec(dunit.x, dunit.n),
                                      world_vec(dperp.x, dperp.n), wup, tread * 0.5 + 0.01, 0.035, 0.035,
                                      0.30f, 0.32f, 0.35f);
            if (k % 2 == 0) {
              scene.bridge_mesh.add_box(world(cw, tread_top + 0.46), world_vec(dunit.x, dunit.n),
                                        world_vec(dperp.x, dperp.n), wup, 0.03, 0.03, 0.46,
                                        0.30f, 0.32f, 0.35f);
            }
          }
        }
      }
      // Count this bridge once, on the nearest station within its reach.
      {
        int best_wi = -1;
        double best_d = 1e30;
        for (std::size_t si = 0; si < scene.stations.size(); ++si) {
          double d = std::fabs(line.project(proj.to_local(scene.stations[si].pos)).s - cs);
          if (d < best_d) { best_d = d; best_wi = (int)si; }
        }
        if (best_wi >= 0 && best_d <= opt.footbridge_reach_m + half_span) {
          scene.stations[best_wi].footbridges += 1;
          scene.stations[best_wi].footbridge_world.push_back(world(cp, deck_top));
        }
      }
      std::string note = "footbridge way " + std::to_string(r.id) + " at s=" +
                         std::to_string(static_cast<int>(cs)) + " m: underside " +
                         std::to_string(opt.loading_gauge_m) + " m above rail top (clearance " +
                         std::to_string(underside - rail_y) + " m)";
      scene.diagnostics.push_back(note);
    } else if (r.tunnel) {
      // Subway: crown below the track foundation, headroom >= subway_clearance.
      double crown = rail_y - opt.subway_cover_m;
      double floor_y = crown - opt.subway_clearance_m;
      double half_span = 9.0;
      L2 pa = cp - way_dir * half_span, pb = cp + way_dir * half_span;
      Vec3 u = world_vec(way_dir.x, way_dir.n), v = world_vec(perp.x, perp.n), wup = {0, 1, 0};
      double hw = opt.footbridge_width_m * 0.5;
      double mid_y = 0.5 * (crown + floor_y);
      double hh = 0.5 * (crown - floor_y);
      // Floor slab.
      scene.subway_mesh.add_box(world(cp, floor_y - 0.08), u, v, wup, half_span, hw, 0.08, 0.45f,
                                0.44f, 0.42f);
      // Ceiling slab.
      scene.subway_mesh.add_box(world(cp, crown + 0.08), u, v, wup, half_span, hw, 0.08, 0.45f,
                                0.44f, 0.42f);
      // Side walls.
      for (double sd : {-1.0, 1.0}) {
        L2 wp = cp + perp * (sd * hw);
        scene.subway_mesh.add_box(world(wp, mid_y), u, v, wup, half_span, 0.10, hh, 0.52f, 0.50f,
                                  0.47f);
      }
      // Access ramps from both ends up to platform height or ground.
      for (int ei = 0; ei < 2; ++ei) {
        L2 end = ei == 0 ? pa : pb;
        double ex = line.project({end.x, end.n}).s;
        L2 tgt = end;
        double ty2 = ground_at(to_ll(proj, end));
        bool on_platform = false;
        for (auto& st : scene.stations)
          for (auto& p : st.platforms) {
            if (ex < p.s0 - 2.0 || ex > p.s1 + 2.0) continue;
            double tx3 = 0, ty3 = 0;
            LocalPoint c3 = line.at(ex, &tx3, &ty3);
            L2 n3 = left_normal({tx3, ty3});
            tgt = L2{c3.x, c3.north} + n3 * (p.side * (p.edge_m + 1.5));
            ty2 = p.top_y_max;
            on_platform = true;
          }
        L2 dvec = tgt - end;
        double run = len2d(dvec);
        if (run < 0.5) continue;
        L2 dunit = unit(dvec);
        L2 dperp = left_normal(dunit);
        double slope_len = std::sqrt(run * run + (ty2 - floor_y) * (ty2 - floor_y));
        L2 mid = (end + tgt) * 0.5;
        scene.subway_mesh.add_box(world(mid, 0.5 * (floor_y + ty2)), world_vec(dunit.x, dunit.n),
                                  world_vec(dperp.x, dperp.n), wup, slope_len * 0.5, hw * 0.7, 0.10,
                                  0.44f, 0.43f, 0.41f);
      }
      for (auto& st : scene.stations) {
        double d = std::fabs(line.project(proj.to_local(st.pos)).s - cs);
        if (d < 40.0) st.subways += 1;
      }
      scene.diagnostics.push_back("subway way " + std::to_string(r.id) + " at s=" +
                                  std::to_string(static_cast<int>(cs)) + " m: crown " +
                                  std::to_string(opt.subway_cover_m) + " m below rail top, headroom " +
                                  std::to_string(opt.subway_clearance_m) + " m");
    }
  }
}

}  // namespace ow
