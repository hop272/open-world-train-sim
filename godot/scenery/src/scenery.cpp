// Scenery builder: shared geometry helpers, spatial grids, rail structure spans,
// and the build_scenery() orchestrator.
#include "scenery_util.hpp"

#include <earcut/earcut.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ow {
namespace sc {

// ------------------------------------------------------------------ basic geometry

double point_seg_dist2(V2 p, V2 a, V2 b) {
  V2 ab = b - a;
  double l2 = len2(ab);
  double t = l2 > 1e-12 ? clampd(dot(p - a, ab) / l2, 0.0, 1.0) : 0.0;
  V2 q = a + ab * t;
  return len2(p - q);
}

bool point_in_poly(V2 p, const std::vector<V2>& poly) {
  bool in = false;
  const size_t n = poly.size();
  for (size_t i = 0, j = n ? n - 1 : 0; i < n; j = i++) {
    const V2& a = poly[i];
    const V2& b = poly[j];
    if (((a.y > p.y) != (b.y > p.y)) && (p.x < (b.x - a.x) * (p.y - a.y) / ((b.y - a.y) + 1e-30) + a.x)) in = !in;
  }
  return in;
}

std::vector<Tri> triangulate(const std::vector<V2>& outer, const std::vector<std::vector<V2>>& holes,
                             std::vector<V2>* flat) {
  std::vector<Tri> out;
  if (outer.size() < 3) return out;
  std::vector<std::vector<std::array<double, 2>>> poly;
  poly.emplace_back();
  std::vector<V2> pts;
  auto push_ring = [&](const std::vector<V2>& ring, size_t at) {
    poly[at].reserve(ring.size());
    for (const V2& p : ring) {
      poly[at].push_back({p.x, p.y});
      pts.push_back(p);
    }
  };
  push_ring(outer, 0);
  for (const auto& h : holes) {
    if (h.size() < 3) continue;
    poly.emplace_back();
    push_ring(h, poly.size() - 1);
  }
  std::vector<std::uint32_t> idx = mapbox::earcut<std::uint32_t>(poly);
  for (size_t i = 0; i + 2 < idx.size(); i += 3) out.push_back(Tri{(int)idx[i], (int)idx[i + 1], (int)idx[i + 2]});
  if (flat) *flat = pts;
  return out;
}

void add_flat_poly(Mesh& m, const std::vector<V2>& outer, const std::vector<std::vector<V2>>& holes, double y, Col cc) {
  std::vector<V2> flat;
  std::vector<Tri> tris = triangulate(outer, holes, &flat);
  for (const Tri& t : tris) tri_up(m, W(flat[t.a], y), W(flat[t.b], y), W(flat[t.c], y), cc);
}

double poly_area(const std::vector<V2>& p) {
  double a = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    const V2& q = p[(i + 1) % p.size()];
    a += p[i].x * q.y - q.x * p[i].y;
  }
  return 0.5 * a;
}
V2 poly_centroid(const std::vector<V2>& p) {
  V2 c{0, 0};
  double a = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    const V2& q = p[(i + 1) % p.size()];
    double cr = p[i].x * q.y - q.x * p[i].y;
    a += cr;
    c.x += (p[i].x + q.x) * cr;
    c.y += (p[i].y + q.y) * cr;
  }
  if (std::fabs(a) < 1e-9) {
    for (const V2& q : p) c = c + q;
    return p.empty() ? c : c / (double)p.size();
  }
  return c / (3.0 * a);
}
void poly_bbox(const std::vector<V2>& p, V2& lo, V2& hi) {
  lo = {1e30, 1e30};
  hi = {-1e30, -1e30};
  for (const V2& q : p) {
    lo.x = std::min(lo.x, q.x);
    lo.y = std::min(lo.y, q.y);
    hi.x = std::max(hi.x, q.x);
    hi.y = std::max(hi.y, q.y);
  }
}

Obb oriented_rect(const std::vector<V2>& pts) {
  Obb best;
  if (pts.empty()) return best;
  // Convex hull (monotone chain).
  std::vector<V2> p = pts;
  std::sort(p.begin(), p.end(), [](V2 a, V2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
  std::vector<V2> h;
  auto cr = [](V2 o, V2 a, V2 b) { return cross(a - o, b - o); };
  for (const V2& q : p) {
    while (h.size() >= 2 && cr(h[h.size() - 2], h.back(), q) <= 0) h.pop_back();
    h.push_back(q);
  }
  size_t lower = h.size();
  for (size_t i = p.size() - 1; i-- > 0;) {
    const V2& q = p[i];
    while (h.size() > lower && cr(h[h.size() - 2], h.back(), q) <= 0) h.pop_back();
    h.push_back(q);
  }
  if (h.size() > 1) h.pop_back();
  double best_area = 1e300;
  auto try_dir = [&](V2 u) {
    u = norm(u);
    if (len(u) < 0.5) return;
    V2 v = perp_left(u);
    double umin = 1e30, umax = -1e30, vmin = 1e30, vmax = -1e30;
    for (const V2& q : pts) {
      double a = dot(q, u), b = dot(q, v);
      umin = std::min(umin, a); umax = std::max(umax, a);
      vmin = std::min(vmin, b); vmax = std::max(vmax, b);
    }
    double area = (umax - umin) * (vmax - vmin);
    if (area < best_area) {
      best_area = area;
      best.u = u;
      best.v = v;
      best.hu = 0.5 * (umax - umin);
      best.hv = 0.5 * (vmax - vmin);
      best.c = u * (0.5 * (umin + umax)) + v * (0.5 * (vmin + vmax));
    }
  };
  if (h.size() < 2) {
    for (size_t i = 0; i < pts.size(); ++i) try_dir(pts[(i + 1) % pts.size()] - pts[i]);
  } else {
    for (size_t i = 0; i < h.size(); ++i) try_dir(h[(i + 1) % h.size()] - h[i]);
  }
  if (best.hu < best.hv) {
    std::swap(best.u, best.v);
    std::swap(best.hu, best.hv);
  }
  return best;
}

// ------------------------------------------------------------------ grids

int SegGrid::add(V2 a, V2 b, double hw_, int tag_) {
  int idx = (int)segs.size();
  segs.push_back(Seg{a, b, hw_, tag_});
  int ix0 = (int)std::floor((std::min(a.x, b.x) - hw_ - 1.0) / cell);
  int ix1 = (int)std::floor((std::max(a.x, b.x) + hw_ + 1.0) / cell);
  int iy0 = (int)std::floor((std::min(a.y, b.y) - hw_ - 1.0) / cell);
  int iy1 = (int)std::floor((std::max(a.y, b.y) + hw_ + 1.0) / cell);
  for (int ix = ix0; ix <= ix1; ++ix)
    for (int iy = iy0; iy <= iy1; ++iy) cells[key(ix, iy)].push_back(idx);
  return idx;
}
void SegGrid::insert(int idx) {
  const Seg& s = segs[idx];
  int ix0 = (int)std::floor((std::min(s.a.x, s.b.x) - s.hw - 1.0) / cell);
  int ix1 = (int)std::floor((std::max(s.a.x, s.b.x) + s.hw + 1.0) / cell);
  int iy0 = (int)std::floor((std::min(s.a.y, s.b.y) - s.hw - 1.0) / cell);
  int iy1 = (int)std::floor((std::max(s.a.y, s.b.y) + s.hw + 1.0) / cell);
  for (int ix = ix0; ix <= ix1; ++ix)
    for (int iy = iy0; iy <= iy1; ++iy) cells[key(ix, iy)].push_back(idx);
}
double SegGrid::nearest(V2 p, int tagmask, double* out_tag) const {
  double best = 1e9;
  int ix = (int)std::floor(p.x / cell), iy = (int)std::floor(p.y / cell);
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy) {
      auto it = cells.find(key(ix + dx, iy + dy));
      if (it == cells.end()) continue;
      for (int si : it->second) {
        const Seg& s = segs[si];
        if (!(tagmask & (1 << s.tag))) continue;
        double d = std::sqrt(point_seg_dist2(p, s.a, s.b)) - s.hw;
        if (d < best) {
          best = d;
          if (out_tag) *out_tag = (double)s.tag;
        }
      }
    }
  return best;
}

double SegGrid::nearest_dir(V2 p, V2* foot, V2* dir, int tagmask) const {
  double best = 1e9;
  int ix = (int)std::floor(p.x / cell), iy = (int)std::floor(p.y / cell);
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy) {
      auto it = cells.find(key(ix + dx, iy + dy));
      if (it == cells.end()) continue;
      for (int si : it->second) {
        const Seg& s = segs[si];
        if (!(tagmask & (1 << s.tag))) continue;
        V2 ab = s.b - s.a;
        double l2 = len2(ab);
        double t = l2 > 1e-12 ? clampd(dot(p - s.a, ab) / l2, 0.0, 1.0) : 0.0;
        V2 q = s.a + ab * t;
        double d = len(p - q) - s.hw;
        if (d < best) {
          best = d;
          if (foot) *foot = q;
          if (dir) *dir = norm(ab);
        }
      }
    }
  return best;
}

void PolyGrid::add(const std::vector<V2>& poly, const std::vector<std::vector<V2>>& holes) {
  if (poly.size() < 3) return;
  int idx = (int)polys.size();
  polys.push_back(poly);
  poly_holes.push_back(holes);
  V2 lo, hi;
  poly_bbox(poly, lo, hi);
  int ax = (int)std::floor(lo.x / cell), bx = (int)std::floor(hi.x / cell);
  int ay = (int)std::floor(lo.y / cell), by = (int)std::floor(hi.y / cell);
  for (int ix = ax; ix <= bx; ++ix)
    for (int iy = ay; iy <= by; ++iy) cells[key(ix, iy)].push_back(idx);
}
bool PolyGrid::inside(V2 p) const {
  int ix = (int)std::floor(p.x / cell), iy = (int)std::floor(p.y / cell);
  auto it = cells.find(key(ix, iy));
  if (it == cells.end()) return false;
  for (int pi : it->second) {
    if (!point_in_poly(p, polys[pi])) continue;
    bool in_hole = false;
    for (const auto& h : poly_holes[pi])
      if (point_in_poly(p, h)) { in_hole = true; break; }
    if (!in_hole) return true;
  }
  return false;
}

// ------------------------------------------------------------------ context

double Ctx::ground(V2 p) const {
  if (!ground_at) return 0.0;
  return ground_at(proj->from_local(LocalPoint{p.x, p.y}));
}
double Ctx::natural(V2 p) const {
  if (natural_at) return natural_at(proj->from_local(LocalPoint{p.x, p.y}));
  return ground(p);
}
V2 Ctx::pos_right(double s, double lateral_right) const {
  double tx = 0, ty = 0;
  LocalPoint lp = line->at(s, &tx, &ty);
  return V2{lp.x + ty * lateral_right, lp.north + (-tx) * lateral_right};
}
void Ctx::frame(double s, V2& p, V2& t, V2& r) const {
  double tx = 0, ty = 0;
  LocalPoint lp = line->at(s, &tx, &ty);
  p = V2{lp.x, lp.north};
  t = V2{tx, ty};
  r = V2{ty, -tx};
}
bool Ctx::reach(V2 p, double margin, double* out_s, double* out_off) const {
  DrivenLine::Hit h = line->project(LocalPoint{p.x, p.y});
  if (out_s) *out_s = h.s;
  if (out_off) *out_off = h.offset;
  return h.s >= s_min - margin && h.s <= s_max + margin && h.dist <= t_max + margin;
}
const RailSpan* Ctx::bridge_at(double s) const {
  for (const RailSpan& r : bridges)
    if (s >= r.s0 && s <= r.s1) return &r;
  return nullptr;
}
const RailSpan* Ctx::tunnel_at(double s) const {
  for (const RailSpan& r : tunnels)
    if (s >= r.s0 && s <= r.s1) return &r;
  return nullptr;
}

// ------------------------------------------------------------------ base grids

void prepare_base_grids(Ctx& c) {
  c.road_grid.cell = 24.0;
  c.water_grid.cell = 48.0;
  c.water_line_grid.cell = 24.0;
  for (const LineFeature& lf : c.data->roads) {
    if (!road_buildable(lf)) continue;
    if (lf.bridge || lf.tunnel || lf.covered || lf.layer != 0) continue;
    if (lf.points.size() < 2) continue;
    int surf = 0;
    bool path = false;
    double w = road_width_m_for(lf.tags, lf.sub, &surf, &path);
    double hw = 0.5 * w;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    V2 lo{1e30, 1e30}, hi{-1e30, -1e30};
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
      lo.x = std::min(lo.x, lp.x); lo.y = std::min(lo.y, lp.north);
      hi.x = std::max(hi.x, lp.x); hi.y = std::max(hi.y, lp.north);
    }
    // Skip roads entirely outside the loaded ground.
    if (hi.x < -c.t_max - 80 || lo.x > c.t_max + 80) { /* corridor runs ~north; keep anyway */ }
    for (size_t i = 0; i + 1 < pts.size(); ++i) c.road_grid.add(pts[i], pts[i + 1], hw, 0);
  }
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "water" && a.kind != "wetland") continue;
    std::vector<V2> outer;
    outer.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      outer.push_back({lp.x, lp.north});
    }
    std::vector<std::vector<V2>> holes;
    for (const auto& h : a.holes) {
      std::vector<V2> hv;
      for (const LatLon& ll : h) {
        LocalPoint lp = c.proj->to_local(ll);
        hv.push_back({lp.x, lp.north});
      }
      holes.push_back(std::move(hv));
    }
    c.water_grid.add(outer, holes);
  }
  for (const LineFeature& lf : c.data->water_lines) {
    if (lf.sub != "river" && lf.sub != "canal") continue;
    if (lf.tunnel) continue;
    double hw = lf.sub == "canal" ? 3.0 : 5.0;
    if (lf.tags.has("width")) {
      double w = lf.tags.number("width", 0.0);
      if (w > 1.0 && w < 200.0) hw = 0.5 * w;
    }
    std::vector<V2> pts;
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    for (size_t i = 0; i + 1 < pts.size(); ++i) c.water_line_grid.add(pts[i], pts[i + 1], hw, 0);
  }
}

}  // namespace sc

using namespace sc;

// ------------------------------------------------------------------ rail spans

std::vector<RailSpan> find_rail_spans(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                                      const std::function<double(LatLon)>& natural_at) {
  std::vector<RailSpan> out;
  if (!line.valid()) return out;
  struct Cand {
    int kind = 0;  // 0 bridge, 1 tunnel
    int layer = 0;
    std::vector<V2> pts;
    std::string name;
  };
  std::vector<Cand> cands;
  for (const LineFeature& lf : data.rail_ways) {
    if (lf.kind != "railway:rail" && lf.kind != "railway:light_rail") continue;
    if (!lf.bridge && !lf.tunnel) continue;
    if (lf.points.size() < 2) continue;
    std::string gauge = lf.tags.get("gauge");
    if (!gauge.empty() && gauge != "1435" && gauge != "1.435" && gauge != "4 ft 8.5 in") continue;
    Cand c;
    c.kind = lf.tunnel ? 1 : 0;
    c.layer = lf.layer;
    c.name = lf.tags.get("name");
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = proj.to_local(ll);
      c.pts.push_back({lp.x, lp.north});
    }
    cands.push_back(std::move(c));
  }
  if (cands.empty()) return out;
  const std::vector<LocalPoint>& rp = line.points();
  const int n = (int)rp.size();
  std::vector<int> assign(n, -1);
  std::vector<char> tun_hit(n, 0);
  std::vector<char> tun_cand_hit(cands.size(), 0);
  std::vector<double> ss(n, 0.0);
  const double match_m = 14.0;
  for (int i = 0; i < n; ++i) {
    V2 p{rp[i].x, rp[i].north};
    ss[i] = line.project(rp[i]).s;
    V2 rt{0.0, 0.0};
    if (i > 0) { V2 b{rp[i].x - rp[i - 1].x, rp[i].north - rp[i - 1].north}; rt = rt + b; }
    if (i + 1 < n) { V2 b{rp[i + 1].x - rp[i].x, rp[i + 1].north - rp[i].north}; rt = len(rt) > 1e-9 ? norm(rt + b) : b; }
    double best = match_m * match_m;
    int bi = -1;
    for (size_t k = 0; k < cands.size(); ++k) {
      const Cand& cd = cands[k];
      double d2 = 1e30;
      int near_seg = -1;
      // Quick reject by bbox.
      double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
      for (const V2& q : cd.pts) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
      if (p.x < x0 - match_m || p.x > x1 + match_m || p.y < y0 - match_m || p.y > y1 + match_m) continue;
      for (size_t j = 0; j + 1 < cd.pts.size(); ++j) {
        double dj = point_seg_dist2(p, cd.pts[j], cd.pts[j + 1]);
        if (dj < d2) { d2 = dj; near_seg = (int)j; }
      }
      // A tunnel way must run along this track. A way that crosses the route
      // (another line, a road-side structure) is not a tunnel on this track.
      bool aligned = false;
      if (near_seg >= 0) {
        V2 td = cd.pts[(size_t)near_seg + 1] - cd.pts[(size_t)near_seg];
        if (len(td) > 1e-9 && len(rt) > 1e-9) aligned = std::fabs(dot(norm(td), norm(rt))) >= 0.5;
      }
      // Tunnels win ties: a tunnel-tagged way is preferred within the same radius.
      if (cd.kind == 1 && std::sqrt(d2) <= match_m && aligned) {
        tun_hit[i] = 1;
        tun_cand_hit[k] = 1;
      }
      double score = d2 + (cd.kind == 1 ? 0.0 : 2.0);
      if (std::sqrt(d2) <= match_m && score < best) {
        best = score;
        bi = (int)k;
      }
    }
    assign[i] = bi;
  }
  // A tunnel is the stretch of route that lies along a tunnel-tagged way. Its
  // ends are the projections of the way's own ends, so the bore and portals
  // start and stop where the map data says. Parallel OSM tunnel ways (one per
  // track, opposite directions) overlap on the same route stretch and merge
  // into one tunnel.
  for (int k = 0; k < n; ++k)
    if (tun_hit[k] && assign[k] >= 0 && cands[(size_t)assign[k]].kind == 0) assign[k] = -1;
  {
    struct TunInt { double s0, s1; std::string name; };
    std::vector<TunInt> ivs;
    for (size_t k = 0; k < cands.size(); ++k) {
      const Cand& cd = cands[k];
      if (cd.kind != 1 || !tun_cand_hit[k]) continue;
      double lo = 1e30, hi = -1e30;
      for (const V2& q : cd.pts) {
        DrivenLine::Hit h = line.project(LocalPoint{q.x, q.y});
        if (h.dist > match_m) continue;
        lo = std::min(lo, h.s);
        hi = std::max(hi, h.s);
      }
      if (hi - lo >= 6.0) ivs.push_back(TunInt{lo, hi, cd.name});
    }
    std::sort(ivs.begin(), ivs.end(), [](const TunInt& a, const TunInt& b) { return a.s0 < b.s0; });
    for (size_t k = 0; k < ivs.size();) {
      double t0 = ivs[k].s0, t1 = ivs[k].s1;
      std::string nm = ivs[k].name;
      size_t m = k + 1;
      while (m < ivs.size() && ivs[m].s0 <= t1 + 1.0) {
        t1 = std::max(t1, ivs[m].s1);
        if (nm.empty()) nm = ivs[m].name;
        ++m;
      }
      t0 = clampd(t0, 0.0, line.length());
      t1 = clampd(t1, 0.0, line.length());
      if (t1 - t0 >= 6.0) out.push_back(RailSpan{1, t0, t1, nm});
      k = m;
    }
  }
  int i = 0;
  while (i < n) {
    if (assign[i] < 0) { ++i; continue; }
    int a = i;
    while (i + 1 < n && assign[i + 1] == assign[a]) ++i;
    int b = i;
    ++i;
    if (b - a < 1) continue;
    const Cand& cd = cands[assign[a]];
    if (cd.kind != 0) continue;  // tunnels were emitted above
    const double s0 = ss[a], s1 = ss[b];
    {
      if (s1 - s0 < 8.0) continue;
      // Which side is really above at a road crossing on this bridge? If the
      // road way is tagged above the rail (higher layer, or road bridge over a
      // lower rail layer), the road spans the railway: no rail deck here.
      bool road_over = false;
      for (const LineFeature& r : data.roads) {
        if (r.points.size() < 2) continue;
        if (!(r.bridge || r.layer != 0)) continue;
        double lo = 1e30, hi = -1e30;
        for (const LatLon& ll : r.points) {
          DrivenLine::Hit h = line.project(proj.to_local(ll));
          if (h.s < s0 - 25.0 || h.s > s1 + 25.0 || h.dist > 40.0) continue;
          lo = std::min(lo, h.offset);
          hi = std::max(hi, h.offset);
        }
        if (lo > -1.5 || hi < 1.5) continue;  // does not cross the line here
        if (decide_crossing_above(true, cd.layer, false, r.bridge, r.layer, r.tunnel || r.covered, r.sub) == 2) {
          road_over = true;
          break;
        }
      }
      if (road_over) continue;
      std::vector<double> hts;
      hts.reserve(b - a + 1);
      for (int k = a; k <= b; ++k) {
        LatLon ll = proj.from_local(rp[k]);
        double nat = natural_at ? natural_at(ll) : 0.0;
        hts.push_back(line.rail_top_at_s(ss[k]) - nat);
      }
      std::sort(hts.begin(), hts.end());
      double med = hts[hts.size() / 2];
      if (med < 2.5) continue;  // an embankment or a culvert, not a bridge deck
      out.push_back(RailSpan{0, s0, s1, cd.name});
    }
  }
  return out;
}

// ------------------------------------------------------------------ index

static std::array<float, 2> s_range_of(const Projection& proj, const DrivenLine& line, const std::vector<LatLon>& pts) {
  if (pts.empty()) return {0.0f, 0.0f};
  double lo = 1e30, hi = -1e30;
  for (const LatLon& ll : pts) {
    double s = line.project(proj.to_local(ll)).s;
    lo = std::min(lo, s);
    hi = std::max(hi, s);
  }
  return {(float)lo, (float)hi};
}
static std::array<float, 2> s_range_one(const Projection& proj, const DrivenLine& line, LatLon ll) {
  float s = (float)line.project(proj.to_local(ll)).s;
  return {s, s};
}

void build_scenery_index(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                         const std::vector<ExtraRail>& extra_rails, SceneryIndex& out) {
  out = SceneryIndex();
  out.buildings.reserve(data.buildings.size());
  for (const BuildingOutline& b : data.buildings) out.buildings.push_back(s_range_of(proj, line, b.outer));
  out.areas.reserve(data.areas.size());
  for (const AreaFeature& a : data.areas) out.areas.push_back(s_range_of(proj, line, a.outer));
  out.water_lines.reserve(data.water_lines.size());
  for (const LineFeature& l : data.water_lines) out.water_lines.push_back(s_range_of(proj, line, l.points));
  out.barriers.reserve(data.barriers.size());
  for (const LineFeature& l : data.barriers) out.barriers.push_back(s_range_of(proj, line, l.points));
  out.roads.reserve(data.roads.size());
  for (const LineFeature& l : data.roads) out.roads.push_back(s_range_of(proj, line, l.points));
  out.rail_ways.reserve(data.rail_ways.size());
  for (const LineFeature& l : data.rail_ways) out.rail_ways.push_back(s_range_of(proj, line, l.points));
  out.trees.reserve(data.trees.size());
  for (const TreeFeature& t : data.trees) out.trees.push_back(s_range_one(proj, line, t.pos));
  out.items.reserve(data.items.size());
  for (const ItemFeature& t : data.items) out.items.push_back(s_range_one(proj, line, t.pos));
  out.extra_rails.reserve(extra_rails.size());
  for (const ExtraRail& er : extra_rails) out.extra_rails.push_back(s_range_of(proj, line, er.points));
  // Corridor electrification from the full rail list (every tile needs the same flag).
  for (const LineFeature& lf : data.rail_ways) {
    if (lf.kind != "railway:rail" && lf.kind != "railway:light_rail") continue;
    std::string el = lf.tags.get("electrified");
    if (el.empty() || el == "no") continue;
    for (const LatLon& ll : lf.points) {
      DrivenLine::Hit h = line.project(proj.to_local(ll));
      if (h.dist < 20.0 && h.s >= 0.0 && h.s <= line.length()) {
        out.electrified = true;
        break;
      }
    }
    if (out.electrified) break;
  }
}

// ------------------------------------------------------------------ orchestrator

SceneryScene build_scenery(const SceneryData& data, const Projection& proj, const DrivenLine& line,
                           HeightFn rail_top_at, HeightFn ground_at, const std::vector<ExtraRail>& extra_rails,
                           const std::vector<RailSpan>& spans, const SceneryOptions& opt, const SceneryIndex* index) {
  SceneryScene sc;
  // Streamed tiles: keep only the features whose route s range can touch this
  // tile window (>= 320 m pad). Everything outside is rejected by the builders
  // anyway, so the tile sees exactly the same data for its own stretch.
  SceneryData local;
  if (opt.tile_partition && index) {
    const double PAD = 320.0;
    const double w0 = opt.tile_s0 - PAD, w1 = opt.tile_s1 + PAD;
    auto keep = [&](const std::vector<std::array<float, 2>>& r, size_t i) {
      if (i >= r.size()) return true;
      return (double)r[i][1] >= w0 && (double)r[i][0] <= w1;
    };
    for (size_t i = 0; i < data.buildings.size(); ++i) if (keep(index->buildings, i)) local.buildings.push_back(data.buildings[i]);
    for (size_t i = 0; i < data.areas.size(); ++i) if (keep(index->areas, i)) local.areas.push_back(data.areas[i]);
    for (size_t i = 0; i < data.water_lines.size(); ++i) if (keep(index->water_lines, i)) local.water_lines.push_back(data.water_lines[i]);
    for (size_t i = 0; i < data.barriers.size(); ++i) if (keep(index->barriers, i)) local.barriers.push_back(data.barriers[i]);
    for (size_t i = 0; i < data.roads.size(); ++i) if (keep(index->roads, i)) local.roads.push_back(data.roads[i]);
    for (size_t i = 0; i < data.rail_ways.size(); ++i) if (keep(index->rail_ways, i)) local.rail_ways.push_back(data.rail_ways[i]);
    for (size_t i = 0; i < data.trees.size(); ++i) if (keep(index->trees, i)) local.trees.push_back(data.trees[i]);
    for (size_t i = 0; i < data.items.size(); ++i) if (keep(index->items, i)) local.items.push_back(data.items[i]);
  }
  Ctx c;
  c.data = (opt.tile_partition && index) ? &local : &data;
  c.all_rail_ways = &data.rail_ways;
  c.proj = &proj;
  c.line = &line;
  c.opt = &opt;
  c.rail_top_at = rail_top_at;
  c.ground_at = ground_at;
  c.natural_at = opt.natural_at;
  c.sc = &sc;
  c.spans = spans;
  for (const RailSpan& r : spans) {
    if (r.kind == 0) c.bridges.push_back(r);
    else c.tunnels.push_back(r);
  }
  c.running_side = opt.running_side < 0 ? -1 : 1;
  c.s_min = std::max(0.0, opt.s_min);
  c.s_max = std::min(line.length(), opt.s_max);
  c.t_max = opt.t_max;
  c.extra_reach = opt.t_max;
  c.tile_partition = opt.tile_partition;
  c.tile_s0 = opt.tile_s0;
  c.tile_s1 = opt.tile_s1;
  if (opt.tile_partition && index) c.electrified_override = index->electrified ? 1 : 0;
  if (c.s_max <= c.s_min) return sc;
  if (c.tile_partition) {
    // Local-plane box around this tile's corridor stretch: samples along the
    // driven line plus t_max + 40 m each side.
    double a = std::max(c.s_min, std::max(0.0, c.tile_s0));
    double b = std::min(c.s_max, std::min(c.tile_s1, line.length()));
    if (b < a) b = a;
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    const double ds = 25.0;
    for (double s = a;; s += ds) {
      double ss = std::min(s, b);
      V2 p = c.pos_right(ss, 0.0);
      x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
      y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
      if (ss >= b) break;
    }
    double pad = c.t_max + 40.0;
    c.win_lo = {x0 - pad, y0 - pad};
    c.win_hi = {x1 + pad, y1 + pad};
    c.has_win = true;
  }

  // Tracks in the local plane: driven line + extra rails, all in the clearance grid.
  c.track_grid.cell = 24.0;
  auto add_track = [&](const std::vector<V2>& pts) {
    for (size_t i = 0; i + 1 < pts.size(); ++i) c.track_grid.add(pts[i], pts[i + 1], 0.0, 0);
    c.tracks.push_back(pts);
  };
  {
    std::vector<V2> dl;
    dl.reserve(line.points().size());
    double run = 0.0;
    for (size_t k = 0; k < line.points().size(); ++k) {
      const LocalPoint& lp = line.points()[k];
      if (k > 0) run += len(V2{lp.x, lp.north} - dl.back());
      dl.push_back({lp.x, lp.north});
    }
    add_track(dl);
    std::vector<double> dys(dl.size(), 0.0);
    run = 0.0;
    for (size_t k = 0; k < dl.size(); ++k) {
      if (k > 0) run += len(dl[k] - dl[k - 1]);
      dys[k] = line.rail_top_at_s(std::min(run, line.length()));
    }
    c.track_y.push_back(std::move(dys));
  }
  for (size_t ei = 0; ei < extra_rails.size(); ++ei) {
    const ExtraRail& er = extra_rails[ei];
    if (er.points.size() < 2) continue;
    if (c.tile_partition && index && ei < index->extra_rails.size()) {
      const std::array<float, 2>& r = index->extra_rails[ei];
      if ((double)r[1] < opt.tile_s0 - 320.0 || (double)r[0] > opt.tile_s1 + 320.0) continue;
    }
    std::vector<V2> pts;
    pts.reserve(er.points.size());
    for (const LatLon& ll : er.points) {
      LocalPoint lp = proj.to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    add_track(pts);
    std::vector<double> dys(pts.size(), 0.0);
    if (er.rail_y.size() == pts.size()) {
      dys = er.rail_y;
    } else {
      for (size_t k = 0; k < pts.size(); ++k) {
        DrivenLine::Hit h = line.project(LocalPoint{pts[k].x, pts[k].y});
        dys[k] = line.rail_top_at_s(clampd(h.s, 0.0, line.length()));
      }
    }
    c.track_y.push_back(std::move(dys));
  }
  // Bridge deck width follows the tracks that cross on the same structure: a
  // parallel track at the bridge rail height sits on the same deck, so the
  // deck, parapets, abutments and piers widen to cover it.
  for (RailSpan& sp : c.bridges) {
    double max_off = 0.0;
    std::vector<double> offsets;
    for (size_t ti = 0; ti < c.tracks.size(); ++ti) {
      const std::vector<V2>& tr = c.tracks[ti];
      if (tr.size() < 2) continue;
      const std::vector<double>& ty = ti < c.track_y.size() ? c.track_y[ti] : std::vector<double>();
      bool on = false;
      double off_here = 0.0, off_signed = 0.0;
      for (size_t k = 0; k + 1 < tr.size(); ++k) {
        double L = len(tr[k + 1] - tr[k]);
        int ns = std::max(1, (int)std::ceil(L / 2.0));
        for (int q = 0; q <= ns; ++q) {
          V2 p = tr[k] + (tr[k + 1] - tr[k]) * ((double)q / ns);
          double y = 0.0;
          if (ty.size() == tr.size())
            y = ty[k] + (ty[k + 1] - ty[k]) * ((double)q / ns);
          else
            y = line.rail_top_at_s(clampd(line.project(LocalPoint{p.x, p.y}).s, 0.0, line.length()));
          DrivenLine::Hit h = line.project(LocalPoint{p.x, p.y});
          if (h.s < sp.s0 - 1.0 || h.s > sp.s1 + 1.0) continue;
          if (std::fabs(h.offset) > 12.0) continue;
          if (std::fabs(y - line.rail_top_at_s(clampd(h.s, 0.0, line.length()))) > 1.2) continue;
          // Only a track that is itself carried above the ground shares the
          // bridge; a ground-level line beside the bridge does not.
          if (y - c.natural(p) < 2.0) continue;
          on = true;
          if (std::fabs(h.offset) > off_here) { off_here = std::fabs(h.offset); off_signed = h.offset; }
        }
      }
      if (on) {
        offsets.push_back(off_signed);
        max_off = std::max(max_off, off_here);
      }
    }
    // Several corridor tracks can run on the same pair of rails (route + OSM
    // way + NWR links): count each distinct lateral position once.
    std::sort(offsets.begin(), offsets.end());
    int tracks_on = 0;
    double last_off = -1e9;
    for (double o : offsets) {
      if (o - last_off > 0.7) { ++tracks_on; last_off = o; }
    }
    sp.tracks = std::max(1, tracks_on);
    sp.half_w = std::max(scenery_const::kDeckHalfW, max_off + scenery_const::kDeckHalfW);
    if (sp.half_w > 18.0) sp.half_w = 18.0;
  }
  // Tunnel bore width follows the tracks that run through it too: every track
  // at the bore rail level inside the span keeps the full wall clearance, so a
  // two-track or larger tunnel gets a wider bore and a wider arch. The world
  // core measures this first (it needs the width for the hill cover); scenery
  // measures it again when it is called on its own.
  for (RailSpan& sp : c.tunnels) {
    if (sp.half_w > 0.0) {
      sp.half_w = std::min(std::max(sp.half_w, scenery_const::kTunnelBoreHalfW), 14.0);
      continue;
    }
    double max_off = 0.0;
    std::vector<double> offsets;
    for (size_t ti = 0; ti < c.tracks.size(); ++ti) {
      const std::vector<V2>& tr = c.tracks[ti];
      if (tr.size() < 2) continue;
      const std::vector<double>& ty = ti < c.track_y.size() ? c.track_y[ti] : std::vector<double>();
      bool on = false;
      double off_here = 0.0, off_signed = 0.0;
      int inside = 0;
      for (size_t k = 0; k + 1 < tr.size(); ++k) {
        double L = len(tr[k + 1] - tr[k]);
        int ns = std::max(1, (int)std::ceil(L / 2.0));
        for (int q = 0; q <= ns; ++q) {
          V2 p = tr[k] + (tr[k + 1] - tr[k]) * ((double)q / ns);
          DrivenLine::Hit h = line.project(LocalPoint{p.x, p.y});
          if (h.s < sp.s0 - 1.0 || h.s > sp.s1 + 1.0) continue;
          if (std::fabs(h.offset) > 12.0) continue;
          double y = 0.0;
          if (ty.size() == tr.size())
            y = ty[k] + (ty[k + 1] - ty[k]) * ((double)q / ns);
          else
            y = line.rail_top_at_s(clampd(h.s, 0.0, line.length()));
          if (std::fabs(y - line.rail_top_at_s(clampd(h.s, 0.0, line.length()))) > 1.6) continue;
          on = true;
          ++inside;
          if (std::fabs(h.offset) > off_here) { off_here = std::fabs(h.offset); off_signed = h.offset; }
        }
      }
      if (on && inside >= 2) {
        offsets.push_back(off_signed);
        max_off = std::max(max_off, off_here);
      }
    }
    std::sort(offsets.begin(), offsets.end());
    int tracks_on = 0;
    double last_off = -1e9;
    for (double o : offsets) {
      if (o - last_off > 0.7) { ++tracks_on; last_off = o; }
    }
    sp.tracks = std::max(1, tracks_on);
    sp.half_w = std::min(std::max(scenery_const::kTunnelBoreHalfW, max_off + scenery_const::kTunnelBoreHalfW), 14.0);
  }
  const bool tm_on = std::getenv("OW_TIMING") != nullptr;
  auto nowms = []() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
  };
  double ta = tm_on ? nowms() : 0.0;
  prepare_base_grids(c);
  // Streamed tiles: the clearance checks of this tile must also see the buildings
  // that belong to a neighbouring tile (their centre is outside this window but
  // their footprint reaches into it). Add those to the building grid up front; the
  // owned buildings are added again by build_buildings().
  if (c.tile_partition && opt.build_buildings) {
    const double margin = 220.0;
    for (const BuildingOutline& b : c.data->buildings) {
      if (b.outer.size() < 3) continue;
      std::vector<V2> poly;
      poly.reserve(b.outer.size());
      for (const LatLon& ll : b.outer) {
        LocalPoint lp = proj.to_local(ll);
        poly.push_back({lp.x, lp.north});
      }
      V2 cen = poly_centroid(poly);
      DrivenLine::Hit h = line.project(LocalPoint{cen.x, cen.y});
      if (c.owned(h.s)) continue;  // added by build_buildings()
      if (h.s < c.tile_s0 - margin || h.s > c.tile_s1 + margin) continue;
      c.building_grid.add(poly);
    }
  }
  double t0 = tm_on ? nowms() : 0.0;
  if (opt.build_buildings) build_buildings(c);
  double t1 = tm_on ? nowms() : 0.0;
  if (opt.build_vegetation) build_vegetation(c);
  double t2 = tm_on ? nowms() : 0.0;
  if (opt.build_signals) build_items(c);
  double t3 = tm_on ? nowms() : 0.0;
  build_water_roads(c);
  build_roads(c);
  double t4 = tm_on ? nowms() : 0.0;
  if (opt.build_structures) build_structures(c);
  double t5 = tm_on ? nowms() : 0.0;
  if (tm_on)
    std::fprintf(stderr, "[sc_timing] s=[%.0f,%.0f) grid=%.1f bld=%.0f veg=%.0f items=%.0f wroad=%.0f struct=%.1f total=%.0f ms\n",
                 opt.tile_s0, opt.tile_s1, t0 - ta, t1 - t0, t2 - t1, t3 - t2, t4 - t3, t5 - t4, t5 - ta);
  return sc;
}

}  // namespace ow
