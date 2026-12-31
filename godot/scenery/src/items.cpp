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

  const double messenger_h = 6.5, contact_h = 5.3;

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
    // Mapped side when the node is clearly off the centre line, else the right.
    int side = 1;
    if (h.offset >= 0.8) side = -1;
    else if (h.offset <= -0.8) side = 1;
    bool placed = false;
    double used_lat = 0;
    for (double l = clearance + 0.55; l <= 13.7 && !placed; l += 0.25) {
      for (int k = 0; k < 2 && !placed; ++k) {
        int sd = k == 0 ? side : -side;
        V2 cand = c.pos_right(h.s, sd * l);
        if (c.track_dist(cand) < clearance + 0.15) continue;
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
        side = sd;
        used_lat = l;
      }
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
    c.check_clearance(base, 0.12, "signal");
    c.sc->signal_marks.push_back({base.x, gy, -base.y});
    c.placed_signals.push_back(base);
    cnt.signals_placed++;
  }

  // ---------------------------------------------------------------- catenary
  bool electrified = false;
  if (c.electrified_override >= 0) {
    // Streamed tiles: the corridor-wide flag from the full rail list.
    electrified = c.electrified_override != 0;
  } else if (!c.data->rail_ways.empty()) {
    for (const LineFeature& lf : c.data->rail_ways) {
      if (lf.kind != "railway:rail" && lf.kind != "railway:light_rail") continue;
      std::string el = lf.tags.get("electrified");
      if (el.empty() || el == "no") continue;
      // Must run near the driven line.
      for (const LatLon& ll : lf.points) {
        LocalPoint lp = c.proj->to_local(ll);
        DrivenLine::Hit h = c.line->project(lp);
        if (h.dist < 20.0 && h.s >= c.s_min && h.s <= c.s_max) { electrified = true; break; }
      }
      if (electrified) break;
    }
  }
  if (electrified) {
    // Mapped masts.
    std::vector<double> mapped_s;
    for (const ItemFeature& it : c.data->items) {
      if (it.kind != "catenary_mast") continue;
      LocalPoint lp = c.proj->to_local(it.pos);
      DrivenLine::Hit h = c.line->project(lp);
      if (h.dist > 14.0 || h.s < c.s_min || h.s > c.s_max) continue;
      // Every tile keeps the full mapped list (synthetic masts stay clear of it);
      // only the owner tile builds the mast itself.
      mapped_s.push_back(h.s);
      if (!c.owned(h.s)) continue;
      bool in_tunnel_mast = false;
      for (const RailSpan& t : c.tunnels)
        if (h.s > t.s0 - 2.0 && h.s < t.s1 + 2.0) in_tunnel_mast = true;
      if (in_tunnel_mast) continue;
      cnt.masts_osm++;
      // Same footing/mast/arm as the synthetic masts, at the mapped position.
      int side = h.offset >= 0 ? -1 : 1;  // node left of track -> negative right coordinate
      bool ok = false;
      double lat = 3.7;
      for (double l = 3.7; l <= 5.9 && !ok; l += 0.35) {
        V2 cand = c.pos_right(h.s, side * l);
        if (c.track_dist(cand) >= clearance + 0.35 && !c.building_grid.inside(cand) && !c.water_grid.inside(cand) && c.road_grid.nearest(cand) >= 0.5) { ok = true; lat = l; }
      }
      if (!ok) { cnt.signals_skipped++; continue; }
      V2 base = c.pos_right(h.s, side * lat);
      double gy = c.ground(base), ry = c.rail_y(h.s);
      double top = ry + messenger_h + 0.55;
      double H = clampd(top - gy, 4.0, 12.0);
      V2 tp, tan, rt;
      c.frame(h.s, tp, tan, rt);
      Vec3 u = Wdir(rt), w = Wdir(tan);
      box(sm, W(base, gy + 0.12), u, UP, w, 0.28, 0.42, 0.28, Col{0.60f, 0.59f, 0.56f});
      double y0 = gy - 0.3, y1 = gy + H;
      box(sm, W(base, 0.5 * (y0 + y1)), u, UP, w, 0.13, 0.5 * (y1 - y0), 0.13, Col{0.60f, 0.63f, 0.66f});
      for (double wh : {messenger_h, contact_h}) {
        double arm_len = lat;
        V2 arm_mid = (base + tp) * 0.5;
        box(sm, W(arm_mid, ry + wh + 0.05), Wdir(rt * (side * 1.0)), UP, w, arm_len * 0.5, 0.045, 0.045, Col{0.42f, 0.44f, 0.46f});
      }
      cnt.masts_placed++;
    }
    std::sort(mapped_s.begin(), mapped_s.end());

    // Synthetic masts every 55 m (alternating sides) on an absolute route grid:
    // the spacing and side do not restart at tile or window edges, so masts stay
    // clear of the track and no two masts share a seam. Tunnels and mapped mast
    // positions are skipped.
    std::vector<double> mast_s;    // synthetic masts built by this tile
    std::vector<double> mast_all;  // synthetic mast positions this tile needs for its wires
    const double step = 55.0;
    long long gi0 = (long long)std::ceil((c.s_min + 6.0 - 12.0) / step);
    long long gi1 = (long long)std::floor((c.s_max - 6.0 - 12.0) / step);
    for (long long gi = gi0; gi <= gi1; ++gi) {
      double s = 12.0 + (double)gi * step;
      bool near_mapped = false;
      for (double ms : mapped_s)
        if (std::fabs(ms - s) < 27.0) { near_mapped = true; break; }
      if (near_mapped) continue;
      bool in_tunnel = false;
      for (const RailSpan& t : c.tunnels)
        if (s > t.s0 - 4.0 && s < t.s1 + 4.0) in_tunnel = true;
      if (in_tunnel) continue;
      // Streamed tiles: decide every mast near this tile (the same decision in
      // every tile, so wire spans join across a seam), but build only owned ones.
      bool build = c.owned(s);
      if (!build && (s < c.tile_s0 - 165.0 || s > c.tile_s1 + 165.0)) continue;
      int side = ((gi & 1LL) == 0) ? 1 : -1;
      bool ok = false;
      double lat = 3.5;
      for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
        int sd = attempt == 0 ? side : -side;
        for (double l = 3.7; l <= 5.9; l += 0.35) {
          V2 cand = c.pos_right(s, sd * l);
          // Keep the mast off all tracks, roads (a crossing carriageway), water and buildings.
          if (c.track_dist(cand) >= clearance + 0.35 && !c.building_grid.inside(cand) && !c.water_grid.inside(cand) && c.road_grid.nearest(cand) >= 0.5) {
            ok = true;
            side = sd;
            lat = l;
            break;
          }
        }
      }
      if (!ok) continue;
      mast_all.push_back(s);
      if (!build) continue;
      V2 base = c.pos_right(s, side * lat);
      double gy = c.ground(base), ry = c.rail_y(s);
      double top = ry + messenger_h + 0.55;
      double H = clampd(top - gy, 4.0, 12.0);
      V2 tp, tan, rt;
      c.frame(s, tp, tan, rt);
      Vec3 u = Wdir(rt), w = Wdir(tan);
      box(sm, W(base, gy + 0.12), u, UP, w, 0.28, 0.42, 0.28, Col{0.60f, 0.59f, 0.56f});
      double y0 = gy - 0.3, y1 = gy + H;
      box(sm, W(base, 0.5 * (y0 + y1)), u, UP, w, 0.13, 0.5 * (y1 - y0), 0.13, Col{0.60f, 0.63f, 0.66f});
      for (double wh : {messenger_h, contact_h}) {
        V2 arm_mid = (base + tp) * 0.5;
        box(sm, W(arm_mid, ry + wh + 0.05), Wdir(rt), UP, w, lat * 0.5, 0.045, 0.045, Col{0.42f, 0.44f, 0.46f});
      }
      c.check_clearance(base, 0.2, "catenary mast");
      mast_s.push_back(s);
      cnt.masts_synthetic++;
      cnt.masts_placed++;
    }

    // Wires: contact and messenger wire between masts, outside tunnels.
    // Streamed tiles: every wire span belongs to the tile that owns its midpoint.
    std::vector<double> all_s = mast_all;
    for (double ms : mapped_s) all_s.push_back(ms);
    std::sort(all_s.begin(), all_s.end());
    Col wire_c{0.29f, 0.31f, 0.34f};
    for (size_t i = 0; i + 1 < all_s.size(); ++i) {
      double a = all_s[i], b = all_s[i + 1];
      if (b - a < 1.0 || b - a > 160.0) continue;
      // Split the span at tunnel portals; no wire inside a tunnel bore.
      std::vector<double> cuts{a, b};
      for (const RailSpan& t : c.tunnels) {
        if (t.s0 > a && t.s0 < b) cuts.push_back(t.s0);
        if (t.s1 > a && t.s1 < b) cuts.push_back(t.s1);
      }
      std::sort(cuts.begin(), cuts.end());
      for (size_t k = 0; k + 1 < cuts.size(); ++k) {
        double s0 = cuts[k], s1 = cuts[k + 1];
        if (s1 - s0 < 0.5) continue;
        double s_mid = 0.5 * (s0 + s1);
        if (!c.owned(s_mid)) continue;
        bool in_tun = false;
        for (const RailSpan& t : c.tunnels)
          if (s_mid > t.s0 && s_mid < t.s1) in_tun = true;
        if (in_tun) continue;
        V2 pa = c.pos_right(s0, 0.0), pb = c.pos_right(s1, 0.0);
        V2 tp, tan, rt;
        c.frame(s_mid, tp, tan, rt);
        Vec3 u = Wdir(norm(pb - pa)), w = Wdir(perp_left(norm(pb - pa)));
        double ya = c.rail_y(s0), yb = c.rail_y(s1), ym = 0.5 * (ya + yb);
        double ym_m = ym + messenger_h, ym_c = ym + contact_h;
        // Messenger wire with a slight sag between supports.
        double sag = 0.35 * std::min(1.0, (s1 - s0) / 55.0);
        V2 m0 = (pa + pb) * 0.5;
        Vec3 a_m = W(pa, (ya + yb) * 0.5 + messenger_h), b_m = W(pb, (ya + yb) * 0.5 + messenger_h);
        double L = len(pb - pa);
        double tilt = std::atan2(yb - ya, L);
        Vec3 u_t = u * std::cos(tilt) + UP * std::sin(tilt);
        Vec3 up_t = UP * std::cos(tilt) - u * std::sin(tilt);
        box(sm, (a_m + b_m) * 0.5 - up_t * (sag * 0.5), u_t, up_t, w, 0.5 * std::sqrt(L * L + (yb - ya) * (yb - ya)), 0.011, 0.013, wire_c);
        Vec3 a_c = W(pa, (ya + yb) * 0.5 + contact_h), b_c = W(pb, (ya + yb) * 0.5 + contact_h);
        box(sm, (a_c + b_c) * 0.5, u_t, up_t, w, 0.5 * std::sqrt(L * L + (yb - ya) * (yb - ya)), 0.009, 0.009, wire_c);
        (void)ym_m; (void)ym_c; (void)m0;
        cnt.mast_wire_spans++;
      }
    }
  }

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
