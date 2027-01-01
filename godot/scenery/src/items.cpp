// Signals, catenary masts and wires, barriers (walls, fences, guard rails),
// street lamps, traffic signals, street furniture and gantries.
// Rules follow the Rust Open World mode (builder.rs signals, masts, barriers,
// street furniture).
#include "scenery_util.hpp"

#include <cmath>
#include <string>

namespace ow {
namespace sc {
namespace {

const Vec3 UP{0, 1, 0};

// Wooden rail fence along one short piece (a -> b) at ground heights ga, gb.
void add_fence_piece(Mesh& m, V2 a, V2 b, double ga, double gb) {
  V2 e = b - a;
  double L = len(e);
  if (L < 0.05) return;
  V2 dir = e / L, nrm = perp_left(dir);
  Vec3 u = Wdir(dir), w = Wdir(nrm);
  double shade = 0.86 + 0.22 * hash01((long long)std::floor(a.x * 7.0), (long long)std::floor(a.y * 5.0), 713);
  Col wood{0.50f * (float)shade, 0.42f * (float)shade, 0.32f * (float)shade};
  Col wood_d{0.39f * (float)shade, 0.32f * (float)shade, 0.24f * (float)shade};
  double gm = 0.5 * (ga + gb);
  // Weathered post with cap and dark foot, plus two split rails.
  box(m, W(a, ga + 0.07), u, UP, w, 0.085, 0.10, 0.085, mul(wood_d, 0.82));
  box(m, W(a, ga + 0.58), u, UP, w, 0.065, 0.92, 0.065, wood_d);
  box(m, W(a, ga + 1.53), u, UP, w, 0.085, 0.035, 0.085, mul(wood, 0.82));
  box(m, W(a, ga + 0.94), u, UP, w, 0.070, 0.045, 0.070, mul(wood_d, 0.9));
  box(m, W((a + b) * 0.5, gm + 0.46), u, UP, w, L * 0.5 + 0.075, 0.048, 0.028, wood);
  box(m, W((a + b) * 0.5, gm + 0.95), u, UP, w, L * 0.5 + 0.075, 0.050, 0.028, mul(wood, 0.94));
}

void add_guard_piece(Mesh& m, V2 a, V2 b, double ga, double gb) {
  V2 e = b - a;
  double L = len(e);
  if (L < 0.05) return;
  V2 dir = e / L, nrm = perp_left(dir);
  Vec3 u = Wdir(dir), w = Wdir(nrm);
  Col steel{0.36f, 0.38f, 0.40f};
  Col post{0.25f, 0.27f, 0.29f};
  double gm = 0.5 * (ga + gb);
  box(m, W(a, ga + 0.16), u, UP, w, 0.055, 0.66, 0.055, post);
  box(m, W((a + b) * 0.5, gm + 0.48), u, UP, w, L * 0.5 + 0.03, 0.15, 0.045, steel);
}

enum class WallKind { Brick, Retaining, City };

void add_wall_piece(Mesh& m, V2 a, V2 b, double ga, double gb, WallKind wk) {
  V2 e = b - a;
  double L = len(e);
  if (L < 0.05) return;
  V2 dir = e / L, nrm = perp_left(dir);
  Vec3 u = Wdir(dir), w = Wdir(nrm);
  double h = 1.15, thick = 0.24;
  Col c{0.56f, 0.36f, 0.28f};
  if (wk == WallKind::Retaining) { h = 2.3; thick = 0.30; c = Col{0.70f, 0.70f, 0.68f}; }
  if (wk == WallKind::City) { h = 2.4; thick = 0.42; c = Col{0.64f, 0.63f, 0.60f}; }
  double base = std::min(ga, gb) - 0.6;
  double top = std::max(ga, gb) + h;
  double v = 0.92 + 0.14 * hash01((long long)std::floor(a.x * 1.7), (long long)std::floor(a.y * 1.3), 811);
  Col cc = mul(c, v);
  box(m, W((a + b) * 0.5, 0.5 * (base + top)), u, UP, w, L * 0.5 + 0.015, 0.5 * (top - base), 0.5 * thick, cc);
  // Coping stones on top.
  box(m, W((a + b) * 0.5, top + 0.06), u, UP, w, L * 0.5 + 0.015, 0.06, 0.5 * thick + 0.045, mul(cc, 0.86));
}

}  // namespace

void build_items(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& sm = c.sc->signal_mesh;
  Mesh& bm = c.sc->barrier_mesh;
  const double clearance = c.opt->clearance_half_m;

  // ---------------------------------------------------------------- signals
  for (const ItemFeature& it : c.data->items) {
    if (it.kind != "signal") continue;
    LocalPoint lp = c.proj->to_local(it.pos);
    V2 p{lp.x, lp.north};
    DrivenLine::Hit h = c.line->project(lp);
    if (h.s < c.s_min || h.s > c.s_max) continue;
    if (h.dist > 9.0) continue;
    if (!c.owned(h.s)) continue;  // streamed tiles: the tile that owns the signal builds it
    bool in_tunnel_sig = false;
    for (const RailSpan& t : c.tunnels)
      if (h.s > t.s0 - 1.0 && h.s < t.s1 + 1.0) in_tunnel_sig = true;
    if (in_tunnel_sig) continue;
    cnt.signals_osm++;
    // Several OSM nodes (aspects / repeaters on one post) can sit on the same spot: one signal.
    bool dup = false;
    for (const V2& q : c.placed_signals)
      if (len2(q - p) < 2.0 * 2.0 && std::fabs(c.s_of(p) - c.s_of(q)) < 2.5) dup = true;
    if (dup) { cnt.signals_skipped++; continue; }
    // Signals stand on the driver's side of the running line: left in Great
    // Britain (left-hand running), right in every other country. A node mapped
    // clearly on the other side of the line belongs to the other running line,
    // so it is not built on this one. A node on the centre line takes the
    // driver's side.
    const int driver_side = c.running_side < 0 ? -1 : 1;  // pos_right sign: + = right
    int mapped = 0;
    if (h.offset >= 0.8) mapped = -1;       // mapped left of travel
    else if (h.offset <= -0.8) mapped = 1;  // mapped right of travel
    if (mapped != 0 && mapped != driver_side) {
      cnt.signals_skipped++;
      continue;
    }
    int side = driver_side;
    bool placed = false;
    double used_lat = 0;
    // Widest part of the signal that faces the line (lamp housing 0.235 m, footing
    // and cabinet 0.20 m). The whole model, not just the post, must stay outside
    // the clearance zone of every track.
    const double model_half = 0.24;
    // Do not walk across another track on the driver's side: stop at the keep-out
    // band of the first other track met along the lateral ray, so a signal can
    // never end up in the six-foot, between rails or beyond a loop line.
    double max_lat = 13.7;
    for (double t = clearance; t <= 13.7; t += 0.1) {
      V2 q = c.pos_right(h.s, driver_side * t);
      double dq = c.track_dist(q);
      if (dq < t - 0.1 && dq < clearance + model_half + 0.5) {
        max_lat = std::max(clearance + 0.55, t - 0.1);
        break;
      }
    }
    for (double l = clearance + 0.55; l <= max_lat && !placed; l += 0.25) {
      V2 cand = c.pos_right(h.s, driver_side * l);
      if (c.track_dist(cand) < clearance + model_half) continue;
      if (c.building_grid.inside(cand)) continue;
      if (c.water_grid.inside(cand)) continue;
      if (c.road_grid.nearest(cand) < 0.25) continue;
      if (c.on_platform(cand)) continue;
      bool in_struct = false;
      for (const RailSpan& sp : c.spans) {
        if (sp.kind == 0) {
          if (h.s >= sp.s0 && h.s <= sp.s1 && l < 5.6) in_struct = true;
        } else if (h.s >= sp.s0 - 4.0 && h.s <= sp.s1 + 4.0 &&
                   l < scenery_const::tunnelPortalOuterHalf(sp.half_w) + 0.4) {
          in_struct = true;
        }
      }
      if (in_struct) continue;
      placed = true;
      used_lat = l;
    }
    if (!placed) {
      cnt.signals_skipped++;
      continue;
    }
    V2 base = c.pos_right(h.s, side * used_lat);
    double gy = c.ground(base);
    V2 tp, tan, rt;
    c.frame(h.s, tp, tan, rt);
    Vec3 u = Wdir(rt), w = Wdir(tan);
    // Real signal assembly: concrete footing, steel post with ladder rungs,
    // relay cabinet, three-aspect lamp housing with hoods and round lenses.
    Col steel{0.20f, 0.22f, 0.24f};
    Col housing{0.075f, 0.080f, 0.088f};
    Col hood{0.045f, 0.048f, 0.054f};
    box(sm, W(base, gy + 0.10), u, UP, w, 0.20, 0.10, 0.20, Col{0.50f, 0.49f, 0.47f});
    box(sm, W(base, gy + 1.95), u, UP, w, 0.070, 1.95, 0.070, steel);
    box(sm, W(base, gy + 0.55) - u * 0.20, u, UP, w, 0.22, 0.50, 0.15, Col{0.30f, 0.32f, 0.31f});
    box(sm, W(base, gy + 1.07) - u * 0.20, u, UP, w, 0.24, 0.035, 0.17, Col{0.22f, 0.24f, 0.23f});
    // Ladder rungs up the far side of the post.
    for (int r = 0; r < 8; ++r)
      box(sm, W(base, gy + 1.05 + 0.34 * r) + u * 0.09, u, UP, w, 0.11, 0.016, 0.016, steel);
    // Mounting bracket and head.
    box(sm, W(base, gy + 3.58), u, UP, w, 0.10, 0.10, 0.10, steel);
    box(sm, W(base, gy + 4.34), u, UP, w, 0.235, 0.56, 0.155, housing);
    box(sm, W(base, gy + 4.93), u, UP, w, 0.265, 0.045, 0.185, housing);
    box(sm, W(base, gy + 3.76), u, UP, w, 0.245, 0.035, 0.170, housing);
    // Three lamp lenses on both track-facing faces, with deep hoods above them.
    const Col lens[3] = {Col{0.98f, 0.075f, 0.045f}, Col{0.36f, 0.19f, 0.035f}, Col{0.035f, 0.30f, 0.11f}};
    for (int face = -1; face <= 1; face += 2) {
      Vec3 fo = w * (face * 0.162);
      Vec3 ho = w * (face * 0.245);
      for (int k = 0; k < 3; ++k) {
        double ly = gy + 4.66 - 0.28 * k;
        box(sm, W(base, ly) + fo, u, UP, w, 0.072, 0.082, 0.022, lens[k]);
        // Dark rim and projecting hood.
        box(sm, W(base, ly) + fo, u, UP, w, 0.090, 0.100, 0.010, Col{0.035f, 0.038f, 0.042f});
        box(sm, W(base, ly + 0.115) + ho, u, UP, w, 0.105, 0.022, 0.070, hood);
      }
    }
    // Small white number plate under the head, visible from the track.
    box(sm, W(base, gy + 3.43), u, UP, w, 0.13, 0.10, 0.03, Col{0.86f, 0.86f, 0.84f});
    box(sm, W(base, gy + 3.43) + w * 0.022, u, UP, w, 0.10, 0.075, 0.012, Col{0.06f, 0.07f, 0.08f});
    c.check_clearance(base, model_half, "signal");
    c.sc->signal_marks.push_back({base.x, gy, -base.y});
    c.placed_signals.push_back(base);
    cnt.signals_placed++;
  }

  // ---------------------------------------------------------------- catenary
  build_catenary(c);

  // ---------------------------------------------------------------- barriers
  for (const LineFeature& lf : c.data->barriers) {
    const std::string& k = lf.kind;
    int type = -1;  // 0 wall, 1 retaining, 2 city wall, 3 fence, 4 guard rail
    if (k == "barrier:wall") type = 0;
    else if (k == "barrier:retaining_wall") type = 1;
    else if (k == "barrier:city_wall") type = 2;
    else if (k == "barrier:fence") type = 3;
    else if (k == "barrier:guard_rail") type = 4;
    if (type < 0 || lf.points.size() < 2) continue;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    bool any = false;
    const double piece = 2.5;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a0 = pts[i], b0 = pts[i + 1];
      double L = len(b0 - a0);
      if (L < 1e-6) continue;
      int pieces = std::max(1, (int)std::ceil(L / piece));
      for (int q = 0; q < pieces; ++q) {
        V2 a = a0 + (b0 - a0) * ((double)q / pieces);
        V2 b = a0 + (b0 - a0) * ((double)(q + 1) / pieces);
        V2 mid = (a + b) * 0.5;
        if (!c.in_win(mid)) continue;  // streamed tiles: outside this tile's corridor box
        double s = 0, off = 0;
        if (!c.reach(mid, 0.0, &s, &off)) continue;
        if (!any) {
          any = true;
          // Way-level count belongs to the tile that owns the start of the way.
          if (!c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{pts[0].x, pts[0].y}).s))) cnt.barriers_osm++;
        }
        // Streamed tiles: every 2.5 m piece is a separate box set; the tile that
        // owns its midpoint builds it whole.
        if (!c.owned(s)) continue;
        // Gaps at roads and water.
        if (c.road_grid.nearest(mid) < 0.35) continue;
        if (c.water_grid.inside(mid) || c.water_grid.inside(a) || c.water_grid.inside(b)) continue;
        if (c.water_line_grid.nearest(mid) < 0.5) continue;
        // Off the track clearance zone.
        if (c.track_dist(mid) < clearance + 0.2 || c.track_dist(a) < clearance + 0.1 || c.track_dist(b) < clearance + 0.1) {
          cnt.barriers_skipped_track++;
          continue;
        }
        // Not across a bridge deck / tunnel mouth zone.
        bool in_struct = false;
        for (const RailSpan& sp : c.spans) {
          if (s < sp.s0 - 0.5 || s > sp.s1 + 0.5) continue;
          double lat = sp.kind == 0 ? c.span_half(sp) + 0.34
                                    : scenery_const::tunnelPortalOuterHalf(sp.half_w);
          if (std::fabs(off) < lat + 0.4) in_struct = true;
        }
        if (in_struct) continue;
        // Inside a building: drop.
        if (c.building_grid.inside(a) || c.building_grid.inside(b)) continue;
        double ga = c.ground(a), gb = c.ground(b);
        double Lp = len(b - a);
        if (type <= 2) {
          add_wall_piece(bm, a, b, ga, gb, type == 0 ? WallKind::Brick : (type == 1 ? WallKind::Retaining : WallKind::City));
          cnt.wall_panels++;
          cnt.wall_metres += (int)std::lround(Lp);
        } else if (type == 3) {
          add_fence_piece(bm, a, b, ga, gb);
          cnt.fence_posts++;
          cnt.fence_metres += (int)std::lround(Lp);
        } else {
          add_guard_piece(bm, a, b, ga, gb);
          cnt.guard_posts++;
          cnt.guard_metres += (int)std::lround(Lp);
        }
      }
    }
  }

  // ---------------------------------------------------------------- street lamps
  for (const ItemFeature& it : c.data->items) {
    if (it.kind != "lamp") continue;
    LocalPoint lp = c.proj->to_local(it.pos);
    V2 p{lp.x, lp.north};
    double s = 0, off = 0;
    if (!c.reach(p, 0.0, &s, &off)) continue;
    if (!c.owned(s)) continue;
    cnt.lamps_osm++;
    if (c.track_dist(p) < clearance + 0.7) continue;
    if (c.building_grid.inside(p) || c.water_grid.inside(p)) continue;
    double gy = c.ground(p);
    // Arm points to the nearest road if one is close, else along the route.
    V2 foot, rdir{1, 0};
    double rd = c.road_grid.nearest_dir(p, &foot, &rdir);
    V2 arm_dir{0, 0};
    if (rd < 14.0) arm_dir = norm(foot - p);
    if (len(arm_dir) < 0.5) arm_dir = perp_left(rdir);
    V2 side = perp_left(arm_dir);
    Vec3 u = Wdir(arm_dir), w = Wdir(side);
    const double H = 7.2;
    Col steel{0.52f, 0.54f, 0.56f};
    box(bm, W(p, gy + 0.25), u, UP, w, 0.16, 0.5, 0.16, Col{0.50f, 0.50f, 0.48f});
    box(bm, W(p, gy + H * 0.5 - 0.15), u, UP, w, 0.085, H * 0.5 + 0.15, 0.085, steel);
    V2 arm_end = p + arm_dir * 1.7;
    box(bm, W((p + arm_end) * 0.5, gy + H - 0.05), u, UP, w, 0.85, 0.045, 0.045, steel);
    box(bm, W(arm_end, gy + H - 0.08), u, UP, w, 0.30, 0.075, 0.15, Col{0.28f, 0.30f, 0.32f});
    cnt.lamps_placed++;
  }

  // ---------------------------------------------------------------- traffic signals
  for (const ItemFeature& it : c.data->items) {
    if (it.kind != "traffic_signals") continue;
    LocalPoint lp = c.proj->to_local(it.pos);
    V2 p{lp.x, lp.north};
    double s = 0, off = 0;
    if (!c.reach(p, 0.0, &s, &off)) continue;
    if (!c.owned(s)) continue;
    cnt.traffic_signals_osm++;
    if (c.track_dist(p) < clearance + 0.8) continue;
    if (c.building_grid.inside(p) || c.water_grid.inside(p)) continue;
    double gy = c.ground(p);
    V2 foot, rdir{1, 0};
    double rd = c.road_grid.nearest_dir(p, &foot, &rdir);
    if (rd > 20.0) rdir = V2{1, 0};
    V2 side = perp_left(rdir);
    Vec3 u = Wdir(rdir), w = Wdir(side);
    box(bm, W(p, gy + 1.65), u, UP, w, 0.06, 1.85, 0.06, Col{0.22f, 0.24f, 0.26f});
    box(bm, W(p, gy + 3.15), u, UP, w, 0.15, 0.44, 0.12, Col{0.10f, 0.11f, 0.12f});
    // Three lenses on both faces of the head.
    for (int face = -1; face <= 1; face += 2) {
      const Col lens[3] = {Col{0.70f, 0.12f, 0.10f}, Col{0.76f, 0.56f, 0.12f}, Col{0.12f, 0.56f, 0.22f}};
      for (int k = 0; k < 3; ++k) {
        Vec3 lc = W(p, gy + 3.15 + (1 - k) * 0.26) + w * (face * 0.125);
        box(bm, lc, u, UP, w, 0.085, 0.085, 0.018, lens[k]);
      }
    }
    cnt.traffic_signals_placed++;
  }

  // ---------------------------------------------------------------- street furniture
  for (const ItemFeature& it : c.data->items) {
    if (it.kind.rfind("amenity:", 0) != 0) continue;
    std::string what = it.kind.substr(8);
    LocalPoint lp = c.proj->to_local(it.pos);
    V2 p{lp.x, lp.north};
    double s = 0, off = 0;
    if (!c.reach(p, 0.0, &s, &off)) continue;
    if (!c.owned(s)) continue;
    cnt.furniture_osm++;
    if (c.track_dist(p) < clearance + 0.6) continue;
    if (c.building_grid.inside(p) || c.water_grid.inside(p)) continue;
    double gy = c.ground(p);
    V2 foot, rdir{1, 0};
    double rd = c.road_grid.nearest_dir(p, &foot, &rdir);
    if (rd > 20.0) {
      V2 tp, tan, rt;
      c.frame(s, tp, tan, rt);
      rdir = tan;
    }
    V2 side = perp_left(rdir);
    Vec3 u = Wdir(rdir), w = Wdir(side);
    bool ok = true;
    if (what == "bench") {
      Col wood{0.44f, 0.34f, 0.24f};
      box(bm, W(p, gy + 0.40), u, UP, w, 0.85, 0.035, 0.22, wood);
      box(bm, W(p, gy + 0.65) - w * 0.20, u, UP, w, 0.85, 0.22, 0.035, wood);
      box(bm, W(p - rdir * 0.7, gy + 0.20), u, UP, w, 0.04, 0.20, 0.20, Col{0.22f, 0.24f, 0.26f});
      box(bm, W(p + rdir * 0.7, gy + 0.20), u, UP, w, 0.04, 0.20, 0.20, Col{0.22f, 0.24f, 0.26f});
    } else if (what == "waste_basket" || what == "bins" || what == "recycling") {
      box(bm, W(p, gy + 0.45), u, UP, w, 0.22, 0.45, 0.22, Col{0.20f, 0.30f, 0.22f});
      box(bm, W(p, gy + 0.93), u, UP, w, 0.25, 0.04, 0.25, Col{0.16f, 0.24f, 0.18f});
    } else if (what == "post_box") {
      box(bm, W(p, gy + 0.65), u, UP, w, 0.22, 0.62, 0.22, Col{0.72f, 0.10f, 0.08f});
      box(bm, W(p, gy + 1.32), u, UP, w, 0.25, 0.06, 0.25, Col{0.60f, 0.08f, 0.07f});
    } else if (what == "fountain" || what == "drinking_water") {
      box(bm, W(p, gy + 0.42), u, UP, w, 0.42, 0.42, 0.42, Col{0.66f, 0.65f, 0.62f});
      box(bm, W(p, gy + 0.88), u, UP, w, 0.48, 0.05, 0.48, Col{0.58f, 0.57f, 0.54f});
    } else if (what == "shelter" || what == "shelters") {
      Col fr{0.26f, 0.28f, 0.30f};
      for (int k = -1; k <= 1; k += 2)
        for (int q = -1; q <= 1; q += 2)
          box(bm, W(p + rdir * (k * 1.5) + side * (q * 0.65), gy + 1.15), u, UP, w, 0.05, 1.15, 0.05, fr);
      box(bm, W(p, gy + 2.35), u, UP, w, 1.65, 0.07, 0.85, Col{0.60f, 0.66f, 0.70f});
      box(bm, W(p - side * 0.68, gy + 1.35), u, UP, w, 1.5, 0.9, 0.025, Col{0.48f, 0.56f, 0.62f});
    } else if (what == "bicycle_parking") {
      Col fr{0.34f, 0.36f, 0.38f};
      for (int k = -1; k <= 1; ++k) box(bm, W(p + rdir * (k * 0.6), gy + 0.40), u, UP, w, 0.03, 0.40, 0.30, fr);
    } else if (what == "telephone") {
      box(bm, W(p, gy + 1.10), u, UP, w, 0.38, 1.10, 0.38, Col{0.20f, 0.22f, 0.26f});
      box(bm, W(p, gy + 2.24), u, UP, w, 0.42, 0.06, 0.42, Col{0.50f, 0.10f, 0.08f});
    } else if (what == "clock") {
      box(bm, W(p, gy + 1.9), u, UP, w, 0.06, 1.9, 0.06, Col{0.20f, 0.22f, 0.24f});
      box(bm, W(p, gy + 3.95), u, UP, w, 0.34, 0.34, 0.10, Col{0.86f, 0.85f, 0.80f});
    } else {
      ok = false;
    }
    if (ok) cnt.furniture_placed++;
  }

  // ---------------------------------------------------------------- gantries
  for (const ItemFeature& it : c.data->items) {
    if (it.kind != "gantry") continue;
    LocalPoint lp = c.proj->to_local(it.pos);
    DrivenLine::Hit h = c.line->project(lp);
    if (h.dist > 16.0 || h.s < c.s_min || h.s > c.s_max) continue;
    if (!c.owned(h.s)) continue;
    cnt.gantries_osm++;
    bool in_tunnel = false;
    for (const RailSpan& t : c.tunnels)
      if (h.s > t.s0 - 1.0 && h.s < t.s1 + 1.0) in_tunnel = true;
    if (in_tunnel) continue;
    V2 tp, tan, rt;
    c.frame(h.s, tp, tan, rt);
    Vec3 u = Wdir(rt), w = Wdir(tan);
    double ry = c.rail_y(h.s);
    double yTop = ry + 7.0;
    double lat = clearance + 0.55;
    V2 left = c.pos_right(h.s, -lat), right = c.pos_right(h.s, lat);
    double gl = c.ground(left), gr = c.ground(right);
    Col steel{0.46f, 0.48f, 0.50f};
    box(bm, W(left, 0.5 * (gl - 0.3 + std::max(gl + 0.3, yTop))), u, UP, w, 0.11, 0.5 * (std::max(gl + 0.3, yTop) - (gl - 0.3)), 0.11, steel);
    box(bm, W(right, 0.5 * (gr - 0.3 + std::max(gr + 0.3, yTop))), u, UP, w, 0.11, 0.5 * (std::max(gr + 0.3, yTop) - (gr - 0.3)), 0.11, steel);
    box(bm, W(tp, yTop), u, UP, w, lat, 0.10, 0.10, steel);
    box(bm, W(tp, yTop - 0.35), u, UP, w, lat * 0.8, 0.08, 0.06, mul(steel, 0.8));
    cnt.gantries_placed++;
  }
}

}  // namespace sc
}  // namespace ow
