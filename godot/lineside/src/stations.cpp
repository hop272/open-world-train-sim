// Stations from map tags: platforms 0.9 m above rail top, edge 1.60 m from
// the track centre line, white safety line, one name board per station,
// tagged footbridges and subways that clear the loading gauge.
#include "ow/lineside.hpp"

#include <cstdlib>
#include <cctype>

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

// Station name key: lower case, punctuation and spacing ignored, and the
// words "railway", "station" and "halt" dropped at the end. So "Stirling",
// "STIRLING" and "Stirling Railway Station" share one key.
static std::string station_norm_name(const std::string& raw) {
  std::vector<std::string> words;
  std::string cur;
  for (char ch : raw) {
    unsigned char c = (unsigned char)ch;
    if (std::isalnum(c)) {
      cur.push_back((char)std::tolower(c));
    } else if (!cur.empty()) {
      words.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty()) words.push_back(cur);
  while (!words.empty()) {
    const std::string& w = words.back();
    if (w == "station" || w == "halt" || w == "railway") words.pop_back();
    else break;
  }
  std::string out;
  for (size_t i = 0; i < words.size(); ++i) {
    if (i) out.push_back(' ');
    out += words[i];
  }
  return out;
}

}  // namespace

std::string normalize_station_name(const std::string& raw) { return station_norm_name(raw); }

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

  // A carrier line optionally joined to the track that goes straight on from
  // its end (OSM ways often break at a junction node in the middle of a
  // platform), so a platform longer than one OSM way is built in full.
  struct ChainLine {
    const DrivenLine* a = nullptr;
    const DrivenLine* b = nullptr;
    double alen = 0.0;
    double length() const { return b ? alen + b->length() : alen; }
    LocalPoint at(double s, double* tx = nullptr, double* ty = nullptr) const {
      if (b && s >= alen) return b->at(s - alen, tx, ty);
      return a->at(s, tx, ty);
    }
    double rail_top_at_s(double s) const {
      if (b && s >= alen) return b->rail_top_at_s(s - alen);
      return a->rail_top_at_s(s);
    }
    DrivenLine::Hit project(const L2& p) const {
      DrivenLine::Hit ha = a->project({p.x, p.n});
      if (!b) return ha;
      DrivenLine::Hit hb = b->project({p.x, p.n});
      bool ina = ha.s >= -1.0 && ha.s <= alen + 1.0;
      bool inb = hb.s >= -1.0 && hb.s <= b->length() + 1.0;
      DrivenLine::Hit r = ha;
      if (inb && (!ina || hb.dist < ha.dist)) {
        r = hb;
        r.s = alen + hb.s;
      }
      return r;
    }
  };
  if (std::getenv("OW_DEBUG_PLATS")) {
    for (int i = 0; i < static_cast<int>(carriers.size()); ++i) {
      const DrivenLine& Li = *carriers[i].line;
      LocalPoint p0 = Li.at(0.0), p1 = Li.at(Li.length());
      auto tc = [](LocalPoint p) {
        return std::pair<double, double>{p.x * -0.55 + p.north * -0.835, p.x * 0.835 + p.north * -0.55};
      };
      auto a = tc(p0), b2 = tc(p1);
      std::fprintf(stderr, "[plat] carrier %d len=%.1f t=[%.0f,%.0f] c=[%.1f,%.1f] n=%zu\n", i, Li.length(), a.first, b2.first,
                   a.second, b2.second, carriers[i].poly.size());
    }
  }
  std::vector<ChainLine> chains(carriers.size());
  for (int i = 0; i < static_cast<int>(carriers.size()); ++i) {
    chains[i].a = carriers[i].line;
    chains[i].alen = carriers[i].line->length();
    if (i == 0 || !carriers[i].line->valid()) continue;  // the driven line is one chain already
    double tx = 0, ty = 0;
    LocalPoint e = chains[i].a->at(chains[i].alen, &tx, &ty);
    double topE = chains[i].a->rail_top_at_s(chains[i].alen);
    int bestj = -1;
    double bestd = 1.2;
    for (int j = 1; j < static_cast<int>(carriers.size()); ++j) {
      if (j == i || !carriers[j].line->valid()) continue;
      const DrivenLine& Lj = *carriers[j].line;
      LocalPoint p0 = Lj.at(0.0);
      double d = len2d(L2{p0.x - e.x, p0.north - e.north});
      if (d >= bestd) continue;
      LocalPoint p1 = Lj.at(std::min(20.0, Lj.length()));
      L2 dirj = unit(L2{p1.x - p0.x, p1.north - p0.north});
      if (dirj.x * tx + dirj.n * ty < 0.90) continue;  // must go on forward
      if (std::fabs(Lj.rail_top_at_s(0.0) - topE) > 0.25) continue;  // same rail height
      bestd = d;
      bestj = j;
    }
    if (bestj >= 0) chains[i].b = carriers[bestj].line;
    if (std::getenv("OW_DEBUG_PLATS"))
      std::fprintf(stderr, "[plat] chain %d alen=%.1f b=%d blen=%.1f\n", i, chains[i].alen, bestj,
                   bestj >= 0 ? carriers[bestj].line->length() : 0.0);
  }

  // One station record per real station: station records with the same or a
  // near-same name (case, punctuation and Station / Halt / Railway Station
  // suffixes ignored) within 150 m of each other are the same station. Keep
  // the OSM station point (node) for the name and centre when there is one.
  struct StationNode {
    const Station* st;
    L2 local;
    std::string norm;
  };
  std::vector<StationNode> station_nodes;
  for (auto& s : data.stations) {
    L2 lp = to_l2(proj, s.pos);
    std::string norm = station_norm_name(s.name);
    int merged = -1;
    if (!norm.empty()) {
      for (int i = 0; i < static_cast<int>(station_nodes.size()); ++i) {
        if (station_nodes[i].norm == norm && len2d(station_nodes[i].local - lp) <= 150.0) {
          merged = i;
          break;
        }
      }
    }
    if (merged < 0) {
      station_nodes.push_back({&s, lp, norm});
      continue;
    }
    StationNode& cur = station_nodes[merged];
    bool prefer_new = false;
    if (s.from_node && !cur.st->from_node) prefer_new = true;
    else if (cur.st->name.empty() && !s.name.empty()) prefer_new = true;
    if (prefer_new) {
      cur.st = &s;
      cur.local = lp;
      cur.norm = norm;
    }
  }

  std::map<long long, PendingStation> pending;

  for (auto& plat : data.platforms) {
    if (plat.points.size() < 2) continue;
    auto lp = to_local_poly(proj, plat.points);
    L2 centre{0, 0};
    for (auto& p : lp) centre = centre + p;
    centre = centre * (1.0 / lp.size());

    // Carrier track: try the tracks nearest to the platform centroid first
    // and take the first one that fits: the platform must lie on one side of
    // it (not straddle it), reach its rail, and run along it (most of the
    // polygon inside the track's own length), so a long platform is not
    // pinned to the short end of a bay track or to a way that stops halfway.
    std::vector<int> order;
    double best_track = 1e30;
    for (int c = 0; c < static_cast<int>(carriers.size()); ++c) {
      if (!carriers[c].line->valid()) continue;
      double dc = dist_point_polyline(centre, carriers[c].poly);
      best_track = std::min(best_track, dc);
      if (dc <= opt.platform_reach_m + 6.0) order.push_back(c);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      return dist_point_polyline(centre, carriers[a].poly) <
             dist_point_polyline(centre, carriers[b].poly);
    });
    const bool dbg_plat = std::getenv("OW_DEBUG_PLATS") != nullptr;
    // Try the carriers in order (nearest to the centroid first) and take the
    // first one where the platform lies on one side of the track, reaches
    // it, and has clear width between other lines and roads.
    int ci = -1;
    double side = 1.0, s0 = 0.0, s1 = 0.0, width = 0.0;
    double mapped_offset = 0.0, mapped_width = 0.0;
    for (int c : order) {
      const ChainLine& L = chains[c];
      int n_left = 0, n_right = 0;
      for (auto& p : lp) {
        auto h = L.project(p);
        if (!h.ok) continue;
        if (h.offset >= 0)
          ++n_left;
        else
          ++n_right;
      }
      if (n_left + n_right == 0) continue;
      double sd = (n_left >= n_right) ? 1.0 : -1.0;
      bool straddle = false;
      if (n_left > 0 && n_right > 0) {
        double maj = std::max(n_left, n_right), mino = std::min(n_left, n_right);
        straddle = mino > maj * 0.25;  // straddles the track
      }
      double s_min = 1e30, s_max = -1e30, min_abs = 1e30, max_abs = 0;
      for (auto& p : lp) {
        auto h = L.project(p);
        if (!h.ok) continue;
        double off = h.offset * sd;
        if (off < -0.2) continue;
        double a = std::fabs(h.offset);
        min_abs = std::min(min_abs, a);
        max_abs = std::max(max_abs, a);
        s_min = std::min(s_min, h.s);
        s_max = std::max(s_max, h.s);
      }
      if (dbg_plat) {
        std::fprintf(stderr, "[plat] %lld cand %d len=%.1f dc=%.1f nl=%d nr=%d mn=%.2f s=[%.1f,%.1f] straddle=%d\n",
                     plat.id, c, L.length(), dist_point_polyline(centre, carriers[c].poly), n_left, n_right,
                     min_abs, s_min, s_max, straddle ? 1 : 0);
      }
      if (straddle || s_min > 1e29 || min_abs > opt.platform_reach_m) continue;
      // Rails the platform must stay clear of: every rail except the carrier
      // and the track the carrier is chained to.
      std::vector<const std::vector<L2>*> blockers;
      for (auto* rp : carriers[c].other_rails) {
        int near = 0;
        for (auto& p : *rp) {
          auto h = L.project(p);
          if (h.ok && std::fabs(h.offset) < 2.5) ++near;
        }
        if (near * 2 >= static_cast<int>(rp->size())) continue;
        blockers.push_back(rp);
      }
      double mo = 0.5 * (min_abs + max_abs);
      double mw = max_abs - min_abs;
      if (mw < 1.0) mw = opt.platform_default_width_m;
      mw = std::clamp(mw, opt.platform_min_width_m, opt.platform_max_width_m);
      double b0 = std::clamp(s_min, 0.0, L.length());
      double b1 = std::clamp(s_max, 0.0, L.length());
      if (b1 - b0 < 4.0) continue;
      // Shrink width until clear of other tracks, OSM rails and roads.
      double w = mw;
      bool okc = false;
      for (; w >= opt.platform_min_width_m - 1e-6; w -= 0.25) {
        bool ok = true;
        for (double s = b0; ok && s <= b1 + 1e-6; s += 2.0) {
          double tx = 0, ty = 0;
          LocalPoint cp = L.at(s, &tx, &ty);
          L2 nrm = left_normal({tx, ty});
          for (double off = opt.platform_edge_m; ok && off <= opt.platform_edge_m + w + 1e-6;
               off += 0.5) {
            L2 p = L2{cp.x, cp.north} + nrm * (sd * off);
            for (auto* rp : blockers) {
              if (dist_point_polyline(p, *rp) < opt.platform_clearance_m - 1e-6) {
                ok = false;
                break;
              }
            }
            if (!ok) break;
            for (auto& road : road_polys) {
              if (dist_point_polyline(p, road.pts) < 0.45) {
                ok = false;
                break;
              }
            }
          }
        }
        if (ok) {
          okc = true;
          break;
        }
      }
      if (!okc) continue;
      ci = c;
      side = sd;
      s0 = b0;
      s1 = b1;
      width = std::max(w, opt.platform_min_width_m);
      mapped_offset = mo;
      mapped_width = mw;
      break;
    }
    if (dbg_plat) std::fprintf(stderr, "[plat] %lld -> carrier %d\n", plat.id, ci);
    if (ci < 0) {
      char buf[220];
      std::snprintf(buf, sizeof(buf),
                    "platform %lld skipped: no clear platform beside any track (nearest track %.1f m from centroid)",
                    plat.id, best_track);
      scene.diagnostics.push_back(buf);
      continue;
    }

    // Find the station: matching name/ref first, else nearest within 150 m.
    const Station* best_st = nullptr;
    double best_score = 1e30;
    for (auto& sn : station_nodes) {
      double d = len2d(sn.local - centre);
      if (d > 150.0) continue;
      std::string pnorm = station_norm_name(plat.name);
      bool name_match = !plat.name.empty() && (lower(sn.st->name) == lower(plat.name) ||
                        (!pnorm.empty() && pnorm == sn.norm));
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
      const ChainLine& line = chains[p.carrier];  // platform of its own track (chained)
      int side = p.side;
      double w = p.width_m;
      // Placement anchor for station plugins: track centre at the platform
      // midpoint, at platform top height, with the local track frame.
      {
        const double sm = 0.5 * (p.s0 + p.s1);
        double ctx = 0.0, cty = 0.0;
        LocalPoint acp = line.at(sm, &ctx, &cty);
        double tl = std::sqrt(ctx * ctx + cty * cty);
        if (tl > 1e-12) { ctx /= tl; cty /= tl; }
        L2 anrm = left_normal({ctx, cty});
        p.anchor_world = {acp.x, line.rail_top_at_s(sm) + opt.platform_height_m, -acp.north};
        p.tangent_world = {ctx, 0.0, -cty};
        p.lateral_world = {anrm.x * (double)p.side, 0.0, -anrm.n * (double)p.side};
      }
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
                                            at_pt(sB, e, tB), 0.60f, 0.59f, 0.56f);
        // Front wall towards the track.
        scene.platform_mesh.add_quad_double(at_pt(sA, e, baseA), at_pt(sB, e, baseB),
                                            at_pt(sB, e, tB), at_pt(sA, e, tA), 0.49f, 0.48f,
                                            0.46f);
        // Back wall.
        scene.platform_mesh.add_quad_double(at_pt(sA, o, baseA), at_pt(sB, o, baseB),
                                            at_pt(sB, o, tB), at_pt(sA, o, tA), 0.49f, 0.48f,
                                            0.46f);
        // White safety line along the edge.
        double l0 = e + opt.safety_line_inset_m;
        double l1 = l0 + opt.safety_line_width_m;
        scene.safety_line_mesh.add_quad_double(at_pt(sA, l0, tA + 0.008),
                                               at_pt(sA, l1, tA + 0.008),
                                               at_pt(sB, l1, tB + 0.008),
                                               at_pt(sB, l0, tB + 0.008), 0.98f, 0.98f, 0.95f);
        // Concrete coping / edging strip, chamfered nosing and a darker top seam.
        double c1 = e + 0.34;
        scene.platform_mesh.add_quad_double(at_pt(sA, e, tA + 0.014), at_pt(sA, c1, tA + 0.014),
                                            at_pt(sB, c1, tB + 0.014), at_pt(sB, e, tB + 0.014),
                                            0.72f, 0.71f, 0.68f);
        scene.platform_mesh.add_quad_double(at_pt(sA, e - 0.025, tA - 0.045), at_pt(sB, e - 0.025, tB - 0.045),
                                            at_pt(sB, e - 0.025, tB + 0.010), at_pt(sA, e - 0.025, tA + 0.010),
                                            0.62f, 0.61f, 0.58f);
        // Yellow tactile strip with raised ribs.
        double ta0 = e + 0.46, ta1 = e + 0.84;
        scene.platform_mesh.add_quad_double(at_pt(sA, ta0, tA + 0.018), at_pt(sA, ta1, tA + 0.018),
                                            at_pt(sB, ta1, tB + 0.018), at_pt(sB, ta0, tB + 0.018),
                                            0.83f, 0.66f, 0.12f);
        for (int rb = 0; rb < 4; ++rb) {
            double fr = 0.12 + 0.25 * (double)rb;
            double ysA = tA + (tB - tA) * fr;
            double ysB = ysA + (tB - tA) * 0.05;
            double rsA = sA + (sB - sA) * fr, rsB = sA + (sB - sA) * (fr + 0.05);
            scene.platform_mesh.add_quad_double(at_pt(rsA, ta0 + 0.035, ysA + 0.030), at_pt(rsA, ta1 - 0.035, ysA + 0.030),
                                                at_pt(rsB, ta1 - 0.035, ysB + 0.030), at_pt(rsB, ta0 + 0.035, ysB + 0.030),
                                                0.95f, 0.80f, 0.23f);
        }
        // Ambient occlusion in the crease under the platform edge and at its foot.
        scene.platform_mesh.add_quad_double(at_pt(sA, e - 0.004, tA - 0.22), at_pt(sB, e - 0.004, tB - 0.22),
                                            at_pt(sB, e - 0.004, tB + 0.004), at_pt(sA, e - 0.004, tA + 0.004),
                                            0.24f, 0.23f, 0.22f);
        scene.platform_mesh.add_quad_double(at_pt(sA, e - 0.004, tA - 0.48), at_pt(sB, e - 0.004, tB - 0.48),
                                            at_pt(sB, e - 0.004, tB - 0.22), at_pt(sA, e - 0.004, tA - 0.22),
                                            0.36f, 0.35f, 0.33f);
        scene.platform_mesh.add_quad_double(at_pt(sA, e - 0.004, baseA), at_pt(sB, e - 0.004, baseB),
                                            at_pt(sB, e - 0.004, baseB + 0.18), at_pt(sA, e - 0.004, baseA + 0.18),
                                            0.24f, 0.23f, 0.22f);
        // Concrete cable trough along the back of the platform, in 1.5 m lids.
        if (w >= 1.6) {
            double tr0 = o - 0.50, tr1 = o - 0.18, th = 0.16;
            scene.platform_mesh.add_quad_double(at_pt(sA, tr0, tA + th), at_pt(sA, tr1, tA + th),
                                                at_pt(sB, tr1, tB + th), at_pt(sB, tr0, tB + th),
                                                0.42f, 0.41f, 0.39f);
            scene.platform_mesh.add_quad_double(at_pt(sA, tr0, tA), at_pt(sB, tr0, tB),
                                                at_pt(sB, tr0, tB + th), at_pt(sA, tr0, tA + th),
                                                0.34f, 0.34f, 0.32f);
            scene.platform_mesh.add_quad_double(at_pt(sA + 0.04 * (sB - sA), tr0, tA + th + 0.004),
                                                at_pt(sA + 0.08 * (sB - sA), tr0, tA + th + 0.004),
                                                at_pt(sA + 0.08 * (sB - sA), tr1, tA + th + 0.004),
                                                at_pt(sA + 0.04 * (sB - sA), tr1, tA + th + 0.004),
                                                0.16f, 0.16f, 0.15f);
        }
      }
      // End caps.
      for (double se : {p.s0, p.s1}) {
        double r = line.rail_top_at_s(se);
        double t = r + opt.platform_height_m;
        double base = r - 0.35;
        scene.platform_mesh.add_quad_double(at_pt(se, p.edge_m, base), at_pt(se, p.edge_m + w, base),
                                            at_pt(se, p.edge_m + w, t), at_pt(se, p.edge_m, t),
                                            0.47f, 0.46f, 0.44f);
      }
      // Station furniture: benches, bins and lamp posts on long platforms.
      double plen = p.s1 - p.s0;
      if (plen >= 18.0 && w >= 1.8) {
        Vec3 UP{0, 1, 0};
        double e = p.edge_m, o = p.edge_m + w;
        double tr_front = o - 0.50;
        double boff = e + std::min(w - 1.05, std::max(0.95, w * 0.56));
        if (boff + 0.34 > tr_front - 0.35) boff = e + 0.90;
        int bi = 0;
        for (double bs = p.s0 + 8.0; bs < p.s1 - 6.0; bs += 26.0, ++bi) {
          double tx = 0, ty = 0;
          LocalPoint cp = line.at(bs, &tx, &ty);
          L2 td{tx, ty};
          L2 nrm = left_normal(td);
          double ty0 = line.rail_top_at_s(bs) + opt.platform_height_m;
          auto at2 = [&](double along, double off) {
            L2 q = L2{cp.x, cp.north} + td * along + nrm * (p.side * off);
            return world(q, ty0);
          };
          auto wbox = [&](double along, double off, double y, double ha, double ho, double hy, double cr, double cg, double cb) {
            Vec3 u = world_vec(td.x, td.n), v = world_vec(nrm.x, nrm.n);
            Vec3 q = at2(along, off);
            q.y = y;
            scene.platform_mesh.add_box(q, u, v, UP, ha, ho, hy, cr, cg, cb);
          };
          // Bench: three timber seat slats, two back slats, dark cast legs.
          for (int sl = -1; sl <= 1; ++sl)
            wbox(0.0, boff + (double)sl * 0.16, ty0 + 0.45, 0.85, 0.055, 0.030, 0.46, 0.33, 0.21);
          wbox(0.0, boff + 0.24, ty0 + 0.68, 0.85, 0.030, 0.065, 0.44, 0.31, 0.20);
          wbox(0.0, boff + 0.24, ty0 + 0.84, 0.85, 0.030, 0.065, 0.44, 0.31, 0.20);
          for (double ls : {-0.66, 0.66})
            wbox(ls, boff + 0.02, ty0 + 0.23, 0.045, 0.22, 0.23, 0.15, 0.17, 0.18);
          // Litter bin a little way along the platform.
          wbox(1.85, boff + 0.24, ty0 + 0.43, 0.21, 0.21, 0.43, 0.16, 0.27, 0.20);
          wbox(1.85, boff + 0.24, ty0 + 0.64, 0.218, 0.218, 0.030, 0.09, 0.10, 0.10);
          wbox(1.85, boff + 0.24, ty0 + 0.88, 0.24, 0.24, 0.035, 0.12, 0.22, 0.16);
          // Lamp post every second bay, at the back of the platform.
          if ((bi % 2) == 0 && w >= 2.0) {
            double loff = o - 0.68;
            wbox(0.0, loff, ty0 + 0.16, 0.150, 0.150, 0.16, 0.20, 0.21, 0.22);
            wbox(0.0, loff, ty0 + 2.35, 0.070, 0.070, 2.12, 0.22, 0.24, 0.26);
            wbox(0.0, loff, ty0 + 4.52, 0.095, 0.095, 0.10, 0.16, 0.18, 0.20);
            wbox(0.0, loff, ty0 + 4.70, 0.170, 0.170, 0.095, 0.20, 0.22, 0.24);
            wbox(0.0, loff, ty0 + 4.60, 0.135, 0.135, 0.055, 0.96, 0.88, 0.66);
            Vec3 lp = at2(0.0, loff);
            lp.y = ty0 + 4.56;
            scene.lamp_marks.push_back({lp.x, lp.y, lp.z});
          }
        }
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
      const ChainLine& line = chains[p.carrier];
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
        // Solid stone steps: every tread goes down to the ground (or the
        // platform top when the flight lands on a platform), so the flight
        // stands on the ground and has no floating treads.
        for (int k = 0; k < steps; ++k) {
          double f1 = static_cast<double>(k + 1) / steps;
          double f0 = static_cast<double>(k) / steps;
          double tread_top = deck_top + rise * f1;
          L2 c0 = end + dunit * (tread * (k + 0.5));
          double g0 = ground_at(to_ll(proj, end + dunit * (tread * k)));
          double g1 = ground_at(to_ll(proj, end + dunit * (tread * (k + 1))));
          double base = std::max({std::min(g0, g1), ty_final, deck_top + rise * f0 - 0.9}) - 0.25;
          if (base > tread_top - 0.22) base = tread_top - 0.22;
          scene.bridge_mesh.add_box(world(c0, 0.5 * (base + tread_top)),
                                    world_vec(dunit.x, dunit.n), world_vec(dperp.x, dperp.n), wup,
                                    tread * 0.5, tw, 0.5 * (tread_top - base), 0.52f, 0.53f, 0.55f);
        }
        // Sloped handrail on each side of the flight, with posts.
        if (run > 0.3) {
          Vec3 a3{dvec.x, rise, -dvec.n};
          double al = std::sqrt(a3.x * a3.x + a3.y * a3.y + a3.z * a3.z);
          if (al > 1e-6) {
            Vec3 u3{a3.x / al, a3.y / al, a3.z / al};
            Vec3 v3{dperp.x, 0, -dperp.n};
            Vec3 w3{u3.y * v3.z - u3.z * v3.y, u3.z * v3.x - u3.x * v3.z,
                    u3.x * v3.y - u3.y * v3.x};
            if (w3.y < 0) { w3.x = -w3.x; w3.y = -w3.y; w3.z = -w3.z; }
            Vec3 mid{end.x + dvec.x * 0.5, deck_top + rise * 0.5 + 0.95,
                     -(end.n + dvec.n * 0.5)};
            for (double sd : {-1.0, 1.0}) {
              double vo = sd * (tw + 0.04);
              Vec3 c{mid.x + v3.x * vo, mid.y + v3.y * vo, mid.z + v3.z * vo};
              scene.bridge_mesh.add_box(c, u3, v3, w3, 0.5 * al, 0.035, 0.04, 0.30f, 0.32f, 0.35f);
            }
            int nposts = std::max(1, static_cast<int>(std::ceil(run / 1.6)));
            for (int k = 0; k <= nposts; ++k) {
              double f = static_cast<double>(k) / nposts;
              L2 cp = end + dvec * f;
              double top_rail = deck_top + rise * f + 0.95;
              double bot = deck_top + rise * f - 0.03;
              for (double sd : {-1.0, 1.0}) {
                L2 cw = cp + dperp * (sd * (tw + 0.04));
                scene.bridge_mesh.add_box(world(cw, 0.5 * (bot + top_rail)),
                                          world_vec(dunit.x, dunit.n), world_vec(dperp.x, dperp.n),
                                          wup, 0.035, 0.035, 0.5 * (top_rail - bot), 0.30f, 0.32f,
                                          0.35f);
              }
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
