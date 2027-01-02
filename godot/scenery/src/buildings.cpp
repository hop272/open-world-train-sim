// Buildings from OSM footprints: walls down to the lowest ground, pitched or
// flat roofs, chimneys, windows and doors. Rules follow the Rust Open World
// mode (world.rs OwBuilding + builder.rs add_building).
//
// Everything here comes from the footprint and its tags:
//  * height from height / building:levels, else a class default blended with a
//    footprint-area guess;
//  * roof shape from roof:shape, or from the class and footprint: houses get a
//    pitched or hipped roof with ridge, overhang and gable ends, while large
//    retail, industrial and modern blocks stay flat (parapet, roof plant);
//  * real window rows and doors are cut into the wall (holes in the wall face
//    with reveals, recessed glass, frames and sills), with the main door and
//    shopfront on the wall that faces a road;
//  * three simple detail levels by distance from the driven line: near walls
//    carry full openings and frames, middle walls carry simple recessed
//    openings, far walls and roofs keep the silhouette only.
// One shared material set (sc_building) serves every building type: the vertex
// colours and alpha pick the wall finish and roof finish.
#include "scenery_util.hpp"

#include <cctype>
#include <cmath>
#include <initializer_list>

namespace ow {
namespace sc {
namespace {

std::string lower_str(std::string s) {
  for (char& ch : s) ch = (char)std::tolower((unsigned char)ch);
  return s;
}
bool in_set(const std::string& v, std::initializer_list<const char*> l) {
  for (const char* s : l)
    if (v == s) return true;
  return false;
}
bool is_house(const std::string& k) {
  return in_set(k, {"house", "detached", "semidetached_house", "bungalow", "terrace", "farmhouse", "residential"});
}
bool is_commercial(const std::string& k) {
  return in_set(k, {"commercial", "retail", "office", "supermarket", "school", "university", "college", "hospital"});
}
bool is_flat_roof_kind(const std::string& k) {
  return in_set(k, {"industrial", "warehouse", "factory", "hangar", "commercial", "retail", "office", "supermarket",
                    "garage", "garages", "shed", "carport", "greenhouse", "glasshouse", "roof", "station",
                    "train_station", "transportation", "school", "university", "college", "hospital"});
}

// Footprint-area height guess per class, in metres. Small houses read as one
// or two storeys; wide sheds and halls gain a little height with area, but the
// area never turns a warehouse into a tower.
double area_height_guess(const std::string& kind, double area) {
  if (in_set(kind, {"industrial", "warehouse", "factory", "hangar"}))
    return 8.0 + clampd(std::log2(std::max(area, 250.0) / 300.0), 0.0, 3.0) * 1.8;
  if (in_set(kind, {"commercial", "retail", "office", "supermarket", "school", "university", "college", "hospital",
                    "station", "train_station", "transportation"}))
    return 4.2 + 3.1 * clampd(std::round(area / 420.0), 1.0, 5.0);
  if (in_set(kind, {"apartments", "residential", "dormitory"}))
    return 3.4 + 3.0 * clampd(std::round(area / 260.0), 1.0, 6.0);
  if (kind == "bungalow") return 4.0 + 1.2 * clampd(area / 160.0, 0.0, 1.0);
  if (in_set(kind, {"garage", "garages", "shed", "hut", "carport"}))
    return 2.8 + clampd(area / 40.0, 0.0, 1.5);
  if (in_set(kind, {"greenhouse", "glasshouse"})) return 3.2 + clampd(area / 500.0, 0.0, 2.0);
  if (in_set(kind, {"church", "cathedral", "chapel"})) return 10.0 + clampd(area / 500.0, 0.0, 5.0);
  if (is_house(kind) || kind.empty())
    return 4.8 + 2.7 * clampd(std::round(area / 95.0), 1.0, 3.0);
  return 5.5 + 2.8 * clampd(std::round(area / 140.0), 1.0, 4.0);
}

// Best height estimate in metres. Explicit tags win; otherwise a class default
// blended with the footprint-area guess (Rust corridor.rs Building::estimated_height_m
// gives the class defaults).
double estimated_height(const Tags& t, const std::string& kind, double area) {
  double h = 0;
  if (t.has("height")) h = t.number("height", 0.0);
  if (h > 0.0) {
    std::string raw = lower_str(t.get("height"));
    if (raw.find("ft") != std::string::npos) h *= 0.3048;
    return clampd(h, 2.0, 300.0);
  }
  if (t.has("building:levels")) {
    double lv = t.number("building:levels", 0.0);
    if (lv > 0.0) return clampd(lv * 3.1 + 0.6, 2.0, 300.0);
  }
  double class_h = 8.0;
  if (in_set(kind, {"house", "detached", "semidetached_house", "bungalow", "terrace"})) class_h = 7.0;
  else if (in_set(kind, {"apartments", "residential", "dormitory"})) class_h = 12.0;
  else if (in_set(kind, {"church", "cathedral", "chapel"})) class_h = 14.0;
  else if (in_set(kind, {"station", "train_station", "transportation"})) class_h = 9.0;
  else if (in_set(kind, {"industrial", "warehouse", "factory", "hangar"})) class_h = 10.0;
  else if (in_set(kind, {"commercial", "retail", "office", "supermarket"})) class_h = 9.0;
  else if (in_set(kind, {"school", "university", "college", "hospital"})) class_h = 11.0;
  else if (in_set(kind, {"garage", "garages", "shed", "hut", "roof", "carport"})) class_h = 3.2;
  else if (in_set(kind, {"greenhouse", "glasshouse"})) class_h = 4.0;
  double area_h = area_height_guess(kind, area);
  double mix = kind.empty() ? 1.0 : 0.35;
  return clampd(class_h * (1.0 - mix) + area_h * mix, 2.0, 300.0);
}

// Large retail, industrial and modern blocks keep flat roofs. Data tags decide:
// explicit roof:shape=flat wins everywhere; large commercial/retail/office/
// school/hospital footprints and multi-storey offices are flat; houses,
// cottages and low-rise residential always get pitched roofs.
bool is_flat_block(const std::string& kind, double area, double levels, const Tags& t) {
  if (in_set(kind, {"industrial", "warehouse", "factory", "hangar", "garage", "garages", "shed", "carport",
                    "greenhouse", "glasshouse", "roof"}))
    return true;
  if (in_set(kind, {"retail", "supermarket", "commercial", "office", "station", "train_station", "transportation",
                    "school", "university", "college", "hospital"}))
    return area >= 180.0 || levels >= 3.0;
  if (in_set(kind, {"apartments", "residential", "dormitory"})) {
    if (t.has("building:architecture") &&
        lower_str(t.get("building:architecture")).find("modern") != std::string::npos)
      return true;
    return false;
  }
  return false;
}

// Fallback pitched roof shape when OSM has no roof:shape tag (builder.rs).
std::string fallback_roof_shape(const std::string& kind, double r) {
  if (kind == "bungalow") return r < 0.30 ? "gabled" : "hipped";
  if (is_house(kind) || kind == "apartments" || kind == "dormitory" || kind == "yes") {
    if (r < 0.50) return "gabled";
    if (r < 0.76) return "hipped";
    if (r < 0.91) return "half-hipped";
    return "gabled";
  }
  if (kind.empty()) return r < 0.72 ? "gabled" : "hipped";
  return "gabled";
}

Col roof_colour_of(double h_roof, double r) {
  double v = 0.92 + 0.16 * r;
  if (h_roof < 0.66) return mul(Col{0.30f, 0.32f, 0.37f}, v);   // slate
  if (h_roof < 0.92) return mul(Col{0.56f, 0.34f, 0.26f}, v);   // tile
  return mul(Col{0.50f, 0.38f, 0.31f}, v);                      // rust cladding
}

inline double dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// One window, shop window or door opening, in wall coordinates: t along the
// wall from its start, y above that wall's local ground.
struct Opening {
  double t0 = 0, t1 = 0, y0 = 0, y1 = 0;
  int kind = 0;       // 0 window, 1 shop window, 2 door
  bool sill = false;
  double glass_k = 1.0;
};

// Cut-in opening: the wall face already has the hole. This adds the reveal
// sides down to the recessed pane, the pane (or door leaf), and, at the full
// detail level, the frame, glazing bars, stone sill and door step.
void add_opening(Mesh& m, Vec3 pa, Vec3 dir, Vec3 out, const Opening& o, int detail, long long seed, int idx) {
  auto at = [&](double t, double y, double push) { return pa + dir * t + Vec3{0, y, 0} + out * push; };
  // Emit a quad facing the given normal from either winding.
  auto qt = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc, Vec3 n) {
    if (dot3(face_normal(a, b, c), n) < 0.0) std::swap(b, d);
    std::uint32_t i0 = m.add_vertex(a, n, cc.r, cc.g, cc.b, 1.0f);
    std::uint32_t i1 = m.add_vertex(b, n, cc.r, cc.g, cc.b, 1.0f);
    std::uint32_t i2 = m.add_vertex(c, n, cc.r, cc.g, cc.b, 1.0f);
    std::uint32_t i3 = m.add_vertex(d, n, cc.r, cc.g, cc.b, 1.0f);
    m.add_tri(i0, i1, i2);
    m.add_tri(i0, i2, i3);
  };
  const Col frame_c{0.62f, 0.60f, 0.56f};
  const Col reveal_c{0.47f, 0.46f, 0.43f};
  const double depth = o.kind == 2 ? 0.19 : 0.14;
  const Vec3 up{0, 1, 0};
  const Vec3 n_out = out, n_in = out * -1.0;
  // Reveal sides, from the wall face back to the pane.
  qt(at(o.t0, o.y0, 0.0), at(o.t0, o.y0, -depth), at(o.t0, o.y1, -depth), at(o.t0, o.y1, 0.0), reveal_c, dir);
  qt(at(o.t1, o.y0, 0.0), at(o.t1, o.y0, -depth), at(o.t1, o.y1, -depth), at(o.t1, o.y1, 0.0), mul(reveal_c, 0.78), dir * -1.0);
  qt(at(o.t0, o.y1, 0.0), at(o.t1, o.y1, 0.0), at(o.t1, o.y1, -depth), at(o.t0, o.y1, -depth), mul(reveal_c, 0.64), up * -1.0);
  qt(at(o.t0, o.y0, 0.0), at(o.t1, o.y0, 0.0), at(o.t1, o.y0, -depth), at(o.t0, o.y0, -depth), mul(reveal_c, 0.92), up);
  // Pane or door leaf, set at the back of the reveal.
  Col pane;
  if (o.kind == 2) {
    pane = hash01(seed, 7, 5 + idx) > 0.6 ? Col{0.16f, 0.27f, 0.20f} : Col{0.20f, 0.20f, 0.24f};
  } else {
    pane = mul(Col{0.075f, 0.10f, 0.135f}, o.glass_k);
  }
  qt(at(o.t0, o.y0, -depth), at(o.t1, o.y0, -depth), at(o.t1, o.y1, -depth), at(o.t0, o.y1, -depth), pane, n_out);
  // Frames and trim: only at the full detail level (near buildings). Middle
  // and far buildings keep the recessed pane and reveal.
  if (detail > 0) return;
  const double pf = -0.035;   // frame face, just behind the wall face
  const double fw = o.kind == 2 ? 0.085 : 0.075;
  auto bar = [&](double a0, double a1, double b0, double b1, double push, Col cc) {
    qt(at(a0, b0, push), at(a1, b0, push), at(a1, b1, push), at(a0, b1, push), cc, n_out);
  };
  // Frame border fills the outer edge of the opening.
  bar(o.t0, o.t1, o.y1 - fw, o.y1, pf, frame_c);
  bar(o.t0, o.t1, o.y0, o.y0 + fw, pf, mul(frame_c, 0.86));
  bar(o.t0, o.t0 + fw, o.y0, o.y1, pf, mul(frame_c, 0.94));
  bar(o.t1 - fw, o.t1, o.y0, o.y1, pf, mul(frame_c, 0.88));
  // Inner sides of the frame back to the pane so the frame has depth.
  auto side = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc, Vec3 n) { qt(a, b, c, d, cc, n); };
  side(at(o.t0 + fw, o.y0 + fw, pf), at(o.t0 + fw, o.y1 - fw, pf), at(o.t0 + fw, o.y1 - fw, -depth), at(o.t0 + fw, o.y0 + fw, -depth),
       mul(frame_c, 0.72), dir);
  side(at(o.t1 - fw, o.y0 + fw, pf), at(o.t1 - fw, o.y1 - fw, pf), at(o.t1 - fw, o.y1 - fw, -depth), at(o.t1 - fw, o.y0 + fw, -depth),
       mul(frame_c, 0.68), dir * -1.0);
  if (o.kind != 2 && o.t1 - o.t0 > 0.55 && o.y1 - o.y0 > 0.60) {
    // Glazing bars: a vertical mullion and a transom.
    double tm = 0.5 * (o.t0 + o.t1), mw = 0.030, pm = pf - 0.012;
    bar(tm - mw, tm + mw, o.y0 + fw, o.y1 - fw, pm, frame_c);
    double yt = o.y0 + (o.y1 - o.y0) * 0.58;
    bar(o.t0 + fw, o.t1 - fw, yt - 0.026, yt + 0.026, pm, frame_c);
  }
  if (o.kind != 2 && o.sill) {
    // Stone sill: a projecting slab under the opening.
    const Col sc{0.72f, 0.70f, 0.66f};
    double s0 = o.t0 - 0.12, s1 = o.t1 + 0.12;
    double yt = o.y0 - 0.02, yb = yt - 0.08, sp = 0.16;
    qt(at(s0, yt, 0.0), at(s1, yt, 0.0), at(s1, yt, sp), at(s0, yt, sp), mul(sc, 0.92), up);
    qt(at(s0, yt, sp), at(s1, yt, sp), at(s1, yb, sp), at(s0, yb, sp), mul(sc, 0.90), n_out);
    qt(at(s0, yb, 0.0), at(s1, yb, 0.0), at(s1, yb, sp), at(s0, yb, sp), mul(sc, 0.66), up * -1.0);
    qt(at(s0, yb, 0.0), at(s0, yt, 0.0), at(s0, yt, sp), at(s0, yb, sp), mul(sc, 0.80), dir * -1.0);
    qt(at(s1, yb, 0.0), at(s1, yt, 0.0), at(s1, yt, sp), at(s1, yb, sp), mul(sc, 0.76), dir);
  }
  if (o.kind == 2) {
    // Stone lintel and doorstep.
    const Col sc{0.70f, 0.68f, 0.64f};
    bar(o.t0 - 0.12, o.t1 + 0.12, o.y1 + 0.01, o.y1 + 0.15, 0.05, mul(sc, 0.94));
    double ystep = 0.055;
    qt(at(o.t0 - 0.16, ystep, 0.0), at(o.t1 + 0.16, ystep, 0.0), at(o.t1 + 0.16, ystep, 0.30), at(o.t0 - 0.16, ystep, 0.30),
       mul(sc, 0.90), up);
    qt(at(o.t0 - 0.16, ystep, 0.30), at(o.t1 + 0.16, ystep, 0.30), at(o.t1 + 0.16, 0.0, 0.30), at(o.t0 - 0.16, 0.0, 0.30),
       mul(sc, 0.80), n_out);
  }
}

// True when a road runs in front of this wall (within 16 m, measured from the
// wall midpoint line to the road edge). No road names or lists: the road grid
// built from the map data answers the question.
bool wall_faces_street(const Ctx& c, V2 a, V2 dir, V2 out, double L) {
  if (L < 1.0) return false;
  for (double t : {0.2, 0.4, 0.6, 0.8}) {
    V2 p = a + dir * (L * t);
    V2 foot, rdir;
    double d = c.road_grid.nearest_dir(p, &foot, &rdir);
    if (d < 16.0) {
      V2 to = foot - p;
      double l = len(to);
      if (l > 0.02 && dot(to, out) > 0.15 * l) return true;
    }
  }
  return false;
}

bool segs_cross(V2 a, V2 b, V2 c, V2 d) {
  auto sgn = [](double v) { return v > 1e-9 ? 1 : (v < -1e-9 ? -1 : 0); };
  int o1 = sgn(cross(b - a, c - a)), o2 = sgn(cross(b - a, d - a));
  int o3 = sgn(cross(d - c, a - c)), o4 = sgn(cross(d - c, b - c));
  return o1 != o2 && o3 != o4;
}

// A broken footprint must not stop the rest of the town: reject non-finite
// points and self-crossing rings, skip only that building.
bool poly_simple(const std::vector<V2>& p) {
  const int n = (int)p.size();
  if (n < 3) return false;
  for (const V2& q : p)
    if (!std::isfinite(q.x) || !std::isfinite(q.y)) return false;
  for (int i = 0; i < n; ++i)
    for (int j = i + 2; j < n; ++j) {
      if (i == 0 && j == n - 1) continue;
      if (segs_cross(p[i], p[(i + 1) % n], p[j], p[(j + 1) % n])) return false;
    }
  return true;
}

}  // namespace

void build_buildings(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& m = c.sc->building_mesh;
  const SceneryOptions& opt = *c.opt;
  const double clearance = opt.clearance_half_m;

  for (const BuildingOutline& b : c.data->buildings) {
    std::vector<V2> poly;
    poly.reserve(b.outer.size());
    for (const LatLon& ll : b.outer) {
      if (!std::isfinite(ll.lat) || !std::isfinite(ll.lon)) { poly.clear(); break; }
      LocalPoint lp = c.proj->to_local(ll);
      poly.push_back({lp.x, lp.north});
    }
    if (poly.size() < 3) continue;
    if (!poly_simple(poly)) {
      cnt.buildings_skipped_broken++;
      continue;
    }
    double wind = poly_area(poly);  // signed: > 0 = counter-clockwise in (east, north)
    double area = std::fabs(wind);
    if (area < 4.0) {
      cnt.buildings_skipped_broken++;
      continue;
    }
    V2 cen = poly_centroid(poly);
    Obb bb = oriented_rect(poly);
    double R = std::sqrt(bb.hu * bb.hu + bb.hv * bb.hv);

    double s_c = 0, off_c = 0;
    if (!c.reach(cen, R, &s_c, &off_c)) continue;
    if (c.tile_partition) {
      // Streamed tiles: the building belongs to the tile that owns its centre and
      // is built whole there, even when a corner reaches over the tile boundary.
      if (std::fabs(off_c) > c.t_max) continue;
      if (!c.owned(s_c)) continue;
    } else if (std::fabs(off_c) + R > c.t_max || s_c - R < c.s_min || s_c + R > c.s_max) {
      cnt.buildings_skipped_bounds++;
      continue;
    }
    cnt.buildings_osm++;
    std::string kind = lower_str(b.tags.has("building") && lower_str(b.tags.get("building")) != "yes"
                                     ? b.tags.get("building")
                                     : (b.part ? b.tags.get("building:part") : b.tags.get("building")));
    if (kind == "yes" || kind == "no") kind = "";
    if (b.part && (!b.tags.has("building") || lower_str(b.tags.get("building")) == "yes")) {
      std::string bp = lower_str(b.tags.get("building:part"));
      if (!bp.empty()) kind = bp;
    }

    // --- station plugins: the normal station building of a covered station is
    // not drawn; the plugin model takes its place.
    if (in_set(kind, {"station", "train_station", "transportation"}) && !opt.station_exclusions.empty()) {
      bool replaced = false;
      for (const StationExclusion& ex : opt.station_exclusions) {
        double dx = cen.x - ex.x, dz = -cen.y - ex.z;
        if (dx * dx + dz * dz <= ex.radius * ex.radius) { replaced = true; break; }
      }
      if (replaced) {
        cnt.buildings_skipped_station++;
        continue;
      }
    }

    // --- track clearance: a building that touches the clearance zone is left out.
    bool blocked_track = false;
    double near_lim = R + clearance + 1.0;
    if (c.track_dist(cen) < near_lim) {
      V2 lo, hi;
      poly_bbox(poly, lo, hi);
      lo = lo - V2{near_lim, near_lim};
      hi = hi + V2{near_lim, near_lim};
      for (const auto& tr : c.tracks) {
        if (tr.size() < 2) continue;
        bool hit = false;
        for (size_t i = 0; i + 1 < tr.size() && !hit; ++i) {
          V2 a = tr[i], d = tr[i + 1] - tr[i];
          if (std::max(a.x, tr[i + 1].x) < lo.x || std::min(a.x, tr[i + 1].x) > hi.x ||
              std::max(a.y, tr[i + 1].y) < lo.y || std::min(a.y, tr[i + 1].y) > hi.y)
            continue;
          double L = len(d);
          int steps = std::max(1, (int)std::ceil(L / 1.5));
          for (int k = 0; k <= steps && !hit; ++k) {
            V2 p = a + d * ((double)k / steps);
            if (point_in_poly(p, poly)) { hit = true; break; }
            // distance to polygon edges
            double best = 1e30;
            for (size_t e = 0; e < poly.size(); ++e) {
              best = std::min(best, point_seg_dist2(p, poly[e], poly[(e + 1) % poly.size()]));
              if (best < (clearance + 0.5) * (clearance + 0.5)) break;
            }
            if (std::sqrt(best) < clearance + 0.5) hit = true;
          }
        }
        if (hit) { blocked_track = true; break; }
      }
    }
    // --- bridge / tunnel spans: keep clear of the deck and the portal zone.
    if (!blocked_track) {
      for (const RailSpan& sp : c.spans) {
        if (s_c + R < sp.s0 - 1.0 || s_c - R > sp.s1 + 1.0) continue;
        double need = (sp.kind == 0 ? c.span_half(sp) + 0.34 + 1.2
                                   : scenery_const::tunnelPortalOuterHalf(sp.half_w) + 1.2);
        if (std::fabs(off_c) - R < need) { blocked_track = true; break; }
      }
    }
    if (blocked_track) {
      cnt.buildings_skipped_track++;
      continue;
    }

    // --- road carriageway: corners and edge midpoints must stay off the road.
    bool blocked_road = false;
    // --- platforms and water: keep the footprint clear of platform tops and
    // water areas / river ribbons too.
    bool blocked_platform = false;
    bool blocked_water = false;
    auto check_point = [&](V2 p) {
      if (c.road_grid.nearest(p) < 0.15) blocked_road = true;
      if (c.on_platform(p)) blocked_platform = true;
      if (c.water_grid.inside(p) || c.water_line_grid.nearest(p) < 0.75) blocked_water = true;
    };
    check_point(cen);
    for (size_t i = 0; i < poly.size(); ++i) {
      V2 a = poly[i], e = poly[(i + 1) % poly.size()];
      check_point(a);
      check_point((a + e) * 0.5);
    }
    if (blocked_road) {
      cnt.buildings_skipped_road++;
      continue;
    }
    if (blocked_platform) {
      cnt.buildings_skipped_platform++;
      continue;
    }
    if (blocked_water) {
      cnt.buildings_skipped_water++;
      continue;
    }

    // --- heights and roof
    Tags tags = b.tags;
    if (tags.has("building:levels")) tags.kv["building:levels"] = b.tags.get("building:levels");
    double height = estimated_height(tags, kind, area);
    if (b.part && kind != "" && (b.tags.has("height") || b.tags.has("building:levels")))
      height = std::max(estimated_height(tags, kind, area), 2.5);
    const std::string tagged_shape = lower_str(b.tags.get("roof:shape"));
    const bool shape_flat = tagged_shape == "flat";
    const bool shape_pitched = in_set(tagged_shape, {"gabled", "hipped", "pyramidal", "half-hipped", "skillion", "gambrel", "mansard"});
    long long seed = (long long)std::floor(cen.x * 13.0) + (long long)std::floor(cen.y * 7.0) * 31;
    double fallback_roof = 2.4;
    if (kind == "bungalow")
      fallback_roof = 1.8 + 0.5 * hash01(seed, 3, 41);
    else if (in_set(kind, {"garage", "garages", "shed", "hut"}))
      fallback_roof = 1.2 + 0.4 * hash01(seed, 3, 42);
    else if (!is_flat_roof_kind(kind))
      fallback_roof = 2.0 + 0.9 * hash01(seed, 3, 43);
    double roof_tag = b.tags.has("roof:height") ? b.tags.number("roof:height", 0.0) : -1.0;
    double rect_area = std::max(4.0 * bb.hu * bb.hv, 0.01);
    bool irregular = area < rect_area * 0.80;
    double levels = b.tags.has("building:levels") ? b.tags.number("building:levels", 1.0) : 0.0;
    if (levels <= 0.0) levels = std::max(1.0, std::floor(std::max(height - fallback_roof, 2.6) / 3.0));
    levels = clampd(levels, 1.0, 20.0);
    // Roof class rule: flat block classes stay flat unless the map tags a
    // pitched shape; houses and the rest get a pitched roof from the class or
    // the roof:shape tag. Small shops under 180 m2 still take a shallow roof.
    const bool flat_block = is_flat_block(kind, area, levels, b.tags);
    double roof;
    if (shape_flat) {
      roof = 0.0;
    } else if (roof_tag >= 0.0) {
      roof = clampd(roof_tag, 0.0, 8.0);
    } else if (shape_pitched) {
      roof = clampd(fallback_roof, 0.0, 8.0);
    } else if (flat_block) {
      roof = 0.0;
    } else {
      roof = clampd(fallback_roof, 0.0, 8.0);
    }
    bool flat = shape_flat || roof <= 0.6;
    bool pitched = roof > 0.6;
    double roof_rise = (pitched && !irregular) ? std::min(roof, std::max(height - 2.2, 0.4)) : 0.0;
    if (roof_rise < 0.45) { roof_rise = 0.0; flat = true; pitched = false; }
    double roof_used = pitched ? roof_rise : 0.0;

    // --- ground: walls run from the pad (highest ground) down below the lowest ground.
    double g_low = 1e30, g_high = -1e30;
    for (size_t i = 0; i < poly.size(); ++i) {
      V2 a = poly[i], e = poly[(i + 1) % poly.size()];
      V2 mid = (a + e) * 0.5;
      g_low = std::min(g_low, std::min(c.ground(a), c.ground(mid)));
      g_high = std::max(g_high, std::max(c.ground(a), c.ground(mid)));
    }
    g_low = std::min(g_low, c.ground(cen));
    g_high = std::max(g_high, c.ground(cen));
    double pad_y = g_high;
    double base_y = g_low - 0.45;
    double eaves = pad_y + height - roof_used;

    // --- detail level from the distance to the driven line: nearby buildings
    // get full openings and trim, middle-distance simple recessed openings,
    // far buildings only walls, roof, gable ends and chimney.
    const double lat_dist = std::fabs(off_c);
    int detail = 0;
    if (lat_dist > 350.0) detail = 2;
    else if (lat_dist > 180.0) detail = 1;
    if (detail == 0) cnt.buildings_lod_full++;
    else if (detail == 1) cnt.buildings_lod_mid++;
    else cnt.buildings_lod_far++;

    // --- colours
    double h_wall = hash01((long long)std::floor(cen.x * 3.1), (long long)std::floor(cen.y * 1.7), 91);
    // Wall finish class in the vertex alpha: 0 red brick, 0.5 stone, 1 render.
    // The tint multiplies the photo texture (albedo), so it stays near white and
    // only shifts the hue/tone: cream sandstone, red-brown stone, red brick,
    // grey render, white harl or dark stone, picked from a fixed seed.
    float wall_class = 0.5f;
    Col wall_tint{0.94f, 0.91f, 0.84f};
    {
      double hp = hash01((long long)std::floor(cen.x * 2.3), (long long)std::floor(cen.y * 3.7), 97);
      if (hp < 0.15) { wall_tint = Col{0.98f, 0.95f, 0.86f}; wall_class = 0.5f; }        // cream sandstone
      else if (hp < 0.29) { wall_tint = Col{0.95f, 0.79f, 0.66f}; wall_class = 0.5f; }  // red-brown stone
      else if (hp < 0.45) { wall_tint = Col{1.00f, 0.93f, 0.89f}; wall_class = 0.0f; }  // red brick
      else if (hp < 0.60) { wall_tint = Col{0.86f, 0.89f, 0.93f}; wall_class = 1.0f; }  // grey render
      else if (hp < 0.74) { wall_tint = Col{1.00f, 0.99f, 0.96f}; wall_class = 1.0f; }  // white harl
      else if (hp < 0.88) { wall_tint = Col{0.60f, 0.58f, 0.55f}; wall_class = 0.5f; }  // dark stone
      else { wall_tint = Col{0.90f, 0.82f, 0.70f}; wall_class = 0.5f; }                 // honey sandstone
      if (in_set(kind, {"industrial", "warehouse", "factory", "hangar"})) {
        wall_tint = Col{0.80f, 0.84f, 0.88f}; wall_class = 1.0f;   // grey cladding / render
      } else if (in_set(kind, {"commercial", "retail", "office", "supermarket", "school", "university", "college", "hospital"})) {
        wall_tint = Col{0.86f, 0.82f, 0.74f}; wall_class = hp < 0.5 ? 1.0f : 0.5f;
      }
      double tv = 0.88 + 0.20 * h_wall;   // per-building tone
      wall_tint = Col{(float)clampd(wall_tint.r * tv, 0.0, 1.0), (float)clampd(wall_tint.g * tv, 0.0, 1.0), (float)clampd(wall_tint.b * tv, 0.0, 1.0)};
    }
    double h_roof = hash01((long long)std::floor(cen.x * 5.3), (long long)std::floor(cen.y * 2.9), 92);
    // Roof finish class: 0 slate, 1 clay tile. A roof:material tag can pick it.
    float roof_class = (pitched && !irregular && h_roof >= 0.66) ? 1.0f : 0.0f;
    {
      std::string rmat = lower_str(b.tags.get("roof:material"));
      if (rmat.find("slate") != std::string::npos) roof_class = 0.0f;
      else if (rmat.find("tile") != std::string::npos || rmat.find("clay") != std::string::npos) roof_class = 1.0f;
    }
    Col roof_tint = (!pitched || irregular) ? mul(Col{0.62f, 0.62f, 0.62f}, 0.86 + 0.24 * h_roof) : roof_colour_of(h_roof, h_roof);
    // Photo textures carry the roof colour; the tint stays close to white.
    if (pitched && !irregular)
      roof_tint = roof_class < 0.5f ? Col{0.86f, 0.90f, 1.00f} : Col{1.00f, 0.90f, 0.82f};
    Col flat_roof_c = mul(Col{0.72f, 0.72f, 0.70f}, 0.86 + 0.24 * h_roof);

    // --- walls with damp foot, cut openings.
    const int n = (int)poly.size();
    const double plinth_h = 0.55;
    bool shop = b.tags.has("shop") || b.tags.has("amenity") || b.tags.has("office") || b.tags.has("tourism");
    bool commercial_ground = is_commercial(kind) || kind == "station" || kind == "train_station";
    bool shopfront = shop || commercial_ground;

    // Street-facing walls decide where the door and shopfront go.
    std::vector<bool> street_wall(n, false);
    int primary_wall = -1;
    double best_street = -1.0, best_any = -1.0;
    int longest_wall = 0;
    for (int i = 0; i < n; ++i) {
      V2 a = poly[i], e = poly[(i + 1) % n];
      V2 ed = e - a;
      double L = len(ed);
      if (L < 0.05) continue;
      V2 dir = ed / L;
      double sgn = wind > 0 ? -1.0 : 1.0;  // outward normal (left of a CCW edge points inward)
      V2 out = perp_left(dir) * sgn;
      if (L > best_any) { best_any = L; longest_wall = i; }
      bool sf = wall_faces_street(c, a, dir, out, L);
      street_wall[i] = sf;
      if (sf && L > best_street) { best_street = L; primary_wall = i; }
    }
    if (primary_wall < 0) primary_wall = longest_wall;
    if (detail == 0 && best_street > 0.0) cnt.buildings_street_facing++;

    for (int i = 0; i < n; ++i) {
      V2 a = poly[i], e = poly[(i + 1) % n];
      V2 ed = e - a;
      double L = len(ed);
      if (L < 0.05) continue;
      V2 dir = ed / L;
      double sgn = wind > 0 ? -1.0 : 1.0;  // outward normal (left of a CCW edge points inward)
      V2 out = perp_left(dir) * sgn;
      Vec3 nrm = Wdir(out);
      Vec3 pa = W(a, c.ground(a));
      Vec3 dir3 = Wdir(dir), out3 = Wdir(out);
      double ga = c.ground(a);
      double damp = 0.64 + 0.14 * hash01((long long)std::floor(a.x * 3.3), (long long)std::floor(e.y * 2.3), 334);
      Col foot = Col{wall_tint.r * (float)(damp * 0.96), wall_tint.g * (float)(damp * 1.03), wall_tint.b * (float)(damp * 0.86)};
      Col clean = mul(wall_tint, 0.90);
      double y_foot = std::min(eaves, std::max(ga, base_y + 0.3) + plinth_h);
      double y_mid = std::min(eaves, y_foot + 0.35);
      double y0 = std::max(base_y, y_foot - plinth_h - 2.5);  // buried skirt
      auto wall_col_at = [&](double y) {
        if (y <= y_foot) return foot;
        if (y <= y_mid) return mixc(foot, clean, clampd((y - y_foot) / std::max(y_mid - y_foot, 1e-3), 0.0, 1.0));
        return mixc(clean, wall_tint, clampd((y - y_mid) / std::max(eaves - y_mid, 1e-3), 0.0, 1.0));
      };
      // Godot front faces are the ones whose geometric normal points along the
      // outward normal; the shader flips the vertex normal on back faces.
      auto wall_quad = [&](Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1, Col ca, Col cb) {
        std::uint32_t i0 = m.add_vertex(a0, nrm, ca.r, ca.g, ca.b, wall_class);
        std::uint32_t i1 = m.add_vertex(b0, nrm, cb.r, cb.g, cb.b, wall_class);
        std::uint32_t i2 = m.add_vertex(b1, nrm, cb.r, cb.g, cb.b, wall_class);
        std::uint32_t i3 = m.add_vertex(a1, nrm, ca.r, ca.g, ca.b, wall_class);
        Vec3 fn = face_normal(a0, b0, b1);
        if (fn.x * nrm.x + fn.y * nrm.y + fn.z * nrm.z > 0.0) {
          m.add_tri(i0, i1, i2);
          m.add_tri(i0, i2, i3);
        } else {
          m.add_tri(i0, i2, i1);
          m.add_tri(i0, i3, i2);
        }
      };

      // --- openings layout for this wall
      std::vector<Opening> ops;
      double wall_rise = std::max(eaves - ga, 2.0);
      if (detail <= 1 && L >= 1.8 && wall_rise >= 2.3) {
        int storeys = (int)clampd(levels, 1.0, 12.0);
        // A tall box tagged "1 level" still has upper floors to look at.
        if (storeys == 1 && wall_rise > 6.2)
          storeys = (int)clampd(std::floor(wall_rise / 3.2), 1.0, 12.0);
        double storey_h = std::max(wall_rise / storeys, 2.15);
        double bay_step = shopfront ? 3.6 : 3.05 + 0.55 * hash01(seed, 13, 31);
        int bays = std::max(1, (int)std::floor(L / bay_step));
        bool primary = (i == primary_wall);
        bool street = street_wall[i];
        auto add_op = [&](double t0, double t1, double oy0, double oy1, int okind, bool sill, double gk) {
          if (t0 < 0.22 || t1 > L - 0.22 || t1 - t0 < 0.35) return;
          if (oy0 < -0.02 || oy1 > wall_rise - 0.16 || oy1 - oy0 < 0.4) return;
          oy0 = std::max(oy0, 0.0);
          for (const Opening& o : ops)
            if (!(t1 <= o.t0 + 0.06 || t0 >= o.t1 - 0.06 || oy1 <= o.y0 + 0.06 || oy0 >= o.y1 - 0.06)) return;
          Opening o;
          o.t0 = t0; o.t1 = t1; o.y0 = oy0; o.y1 = oy1; o.kind = okind; o.sill = sill; o.glass_k = gk;
          ops.push_back(o);
        };
        for (int storey = 0; storey < storeys; ++storey) {
          double floor_base = storey * storey_h;
          double top_limit = storey_h * (storey + 1.0) - 0.36;
          if (storey == 0) {
            // Front door on the street-facing (or longest) wall. Garages, sheds
            // and carports get a wider vehicle door.
            if (primary && wall_rise > 2.45) {
              bool wide_door = in_set(kind, {"garage", "garages", "shed", "carport"});
              double door_w = wide_door ? 2.35 : 1.02;
              double door_h = wide_door ? 2.12 : 2.28;
              double td = L * 0.5;
              add_op(td - door_w * 0.5, td + door_w * 0.5, 0.0, std::min(door_h, wall_rise - 0.2), 2, false, 1.0);
            }
            // Shopfront: large display windows on the street wall in every bay
            // that the door does not use.
            if (shopfront && street && storey_h > 2.25) {
              double shop_top = clampd(std::min(2.55, storey_h - 0.30), 1.95, 3.0);
              double pier = 0.40;
              double bw = L / bays;
              for (int bay = 0; bay < bays; ++bay) {
                double t0 = bay * bw + pier * 0.5, t1 = (bay + 1) * bw - pier * 0.5;
                if (t1 - t0 < 1.15) continue;
                if (primary) {
                  double dt0 = L * 0.5 - 0.75, dt1 = L * 0.5 + 0.75;
                  if (!(t1 <= dt0 - 0.15 || t0 >= dt1 + 0.15)) continue;
                }
                double gk = 0.8 + 0.5 * hash01(seed, 61, (long long)(i * 17 + bay));
                add_op(t0, t1, 0.68, shop_top, 1, false, gk);
              }
            }
          }
          // Standard window rows on every wall, except the ground storey that
          // the big shopfront already fills.
          bool skip_row = shopfront && street && storey == 0;
          if (!skip_row) {
            for (int bay = 0; bay < bays; ++bay) {
              double bw = L / bays;
              double tc = bw * (bay + 0.5);
              if (tc < 0.95 || L - tc < 0.95) continue;
              if (primary && storey == 0 && std::fabs(tc - L * 0.5) < 1.05) continue;
              double v_hash = hash01(seed, 29 + storey, (long long)(bay + i * 53));
              double w, hgt;
              bool sill;
              if (commercial_ground && !shopfront) {
                w = 1.05 + 0.15 * v_hash;
                hgt = 1.25 + 0.15 * v_hash;
                sill = true;
              } else {
                w = 0.88 + 0.22 * v_hash;
                hgt = clampd(std::min(1.20 + 0.18 * v_hash, storey_h - 0.52), 0.9, 3.0);
                sill = storey > 0 || hash01(seed, 31, (long long)(bay + i * 53)) > 0.35;
              }
              double top_lim = std::min(top_limit, wall_rise - 0.24);
              double yy0 = storey == 0 ? clampd(std::min(floor_base + 0.86, top_lim - hgt), floor_base + 0.25, top_lim)
                                       : clampd(std::min(floor_base + 0.76, top_lim - hgt), floor_base + 0.25, top_lim);
              if (yy0 + hgt > wall_rise - 0.16) continue;
              double gk = 0.75 + 0.75 * hash01(seed, 43 + storey, (long long)(bay + i * 53));
              if (hash01(seed, 57 + storey, (long long)(bay + i * 53)) > 0.86) gk = 2.3;  // sky sheen
              add_op(tc - w * 0.5, tc + w * 0.5, yy0, yy0 + hgt, 0, sill, gk);
            }
          }
        }
      }

      // --- wall face: simple bands at far LOD or without openings, otherwise a
      // triangulated face with rectangular holes for every opening.
      bool holes_drawn = false;
      if (detail <= 1 && !ops.empty()) {
        std::vector<double> ys = {base_y, clampd(y_foot, base_y, eaves), clampd(y_mid, base_y, eaves), eaves};
        std::sort(ys.begin(), ys.end());
        ys.erase(std::unique(ys.begin(), ys.end(), [](double u, double v) { return std::fabs(u - v) < 1e-4; }), ys.end());
        std::vector<V2> outer2;
        for (double yy : ys) outer2.push_back({0.0, yy});
        for (int k = (int)ys.size() - 1; k >= 0; --k) outer2.push_back({L, ys[k]});
        std::vector<Opening> valid_ops;
        std::vector<std::vector<V2>> holes2;
        for (const Opening& o : ops) {
          double ya = ga + o.y0, yb = ga + o.y1;
          if (ya <= base_y + 0.02 || yb >= eaves - 0.02) continue;
          valid_ops.push_back(o);
          holes2.push_back({{o.t0, ya}, {o.t1, ya}, {o.t1, yb}, {o.t0, yb}});
        }
        std::vector<V2> flat;
        std::vector<Tri> tris = triangulate(outer2, holes2, &flat);
        if (!tris.empty()) {
          for (const Tri& t : tris) {
            const V2& qa = flat[(size_t)t.a];
            const V2& qb = flat[(size_t)t.b];
            const V2& qc = flat[(size_t)t.c];
            Vec3 p0 = W(a + dir * qa.x, qa.y), p1 = W(a + dir * qb.x, qb.y), p2 = W(a + dir * qc.x, qc.y);
            Col c0 = wall_col_at(qa.y), c1 = wall_col_at(qb.y), c2 = wall_col_at(qc.y);
            if (dot3(face_normal(p0, p1, p2), nrm) < 0.0) {
              std::swap(p1, p2);
              std::swap(c1, c2);
            }
            std::uint32_t i0 = m.add_vertex(p0, nrm, c0.r, c0.g, c0.b, wall_class);
            std::uint32_t i1 = m.add_vertex(p1, nrm, c1.r, c1.g, c1.b, wall_class);
            std::uint32_t i2 = m.add_vertex(p2, nrm, c2.r, c2.g, c2.b, wall_class);
            m.add_tri(i0, i1, i2);
          }
          holes_drawn = true;
          for (size_t k = 0; k < valid_ops.size(); ++k)
            add_opening(m, pa, dir3, out3, valid_ops[k], detail, seed, (int)(i * 101 + k));
        }
      }
      if (!holes_drawn) {
        // Simple wall bands (far LOD or a wall without openings).
        Vec3 Fa = W(a, y_foot), Fb = W(e, y_foot);
        Vec3 La = W(a, y0), Lb = W(e, y0);
        Vec3 Ma = W(a, y_mid), Mb = W(e, y_mid);
        Vec3 D = W(a, eaves), C2 = W(e, eaves);
        wall_quad(La, Lb, Fa, Fb, foot, foot);
        wall_quad(Fa, Fb, Ma, Mb, foot, clean);
        wall_quad(Ma, Mb, D, C2, clean, wall_tint);
      }
      // Ambient occlusion down both corners of the near walls.
      if (detail == 0) {
        for (int cs = 0; cs < 2; ++cs) {
          for (int band = 0; band < 2; ++band) {
            double wb = band == 0 ? 0.12 : 0.18;
            double t0 = cs == 0 ? (band == 0 ? 0.0 : 0.12) : (band == 0 ? L - 0.12 : L - 0.30);
            double t1 = t0 + wb;
            Col ac = mul(wall_tint, band == 0 ? 0.76 : 0.87);
            Vec3 q0 = W(a + dir * t0, y0) + nrm * 0.004;
            Vec3 q1 = W(a + dir * t0, eaves) + nrm * 0.004;
            Vec3 q2 = W(a + dir * t1, eaves) + nrm * 0.004;
            Vec3 q3 = W(a + dir * t1, y0) + nrm * 0.004;
            quad_na(m, q0, q1, q2, q3, ac, wall_class, nrm);
          }
        }
      }
    }

    // --- roofs
    Vec3 ax_u = Wdir(bb.u), ax_v = Wdir(bb.v);
    Vec3 ax_c = W(bb.c, 0.0);
    auto rp = [&](double a, double b, double y) { return ax_c + ax_u * a + ax_v * b + Vec3{0, y, 0}; };
    const double ov = 0.38;
    const double eu = bb.hu + ov, ev = bb.hv + ov;
    const double slope = bb.hv > 0.2 ? roof_used / bb.hv : 0.0;
    const double y_e = eaves - ov * slope;
    const double y_r = eaves + roof_used;
    const double thick = 0.16;

    if (flat || roof_used <= 0.0) {
      // Flat roof: felt/gravel top (slate class, grey tint).
      {
        std::vector<V2> flat_pts;
        std::vector<Tri> tris = triangulate(poly, {}, &flat_pts);
        for (const Tri& t : tris) tri_a(m, W(flat_pts[t.a], eaves), W(flat_pts[t.b], eaves), W(flat_pts[t.c], eaves), flat_roof_c, 0.0f);
      }
      auto qw = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc, Vec3 n) {
        Vec3 fn = face_normal(a, b, c);
        if (fn.x * n.x + fn.y * n.y + fn.z * n.z < 0.0) std::swap(b, d);
        quad2a(m, a, b, c, d, cc, wall_class);
      };
      // Parapet lip around the outline.
      for (int i = 0; i < n; ++i) {
        V2 a = poly[i], e = poly[(i + 1) % n];
        V2 ed = e - a;
        double L = len(ed);
        if (L < 0.3) continue;
        V2 dir = ed / L;
        double sgn = wind > 0 ? -1.0 : 1.0;
        V2 in = perp_left(dir) * sgn * -1.0;
        Vec3 n_out = Wdir(perp_left(dir) * sgn);
        const double ph = 0.26, pt = 0.16;
        Vec3 o0 = W(a, eaves), o1 = W(e, eaves), t0 = W(a, eaves + ph), t1 = W(e, eaves + ph);
        Vec3 i0 = W(a + in * pt, eaves + ph), i1 = W(e + in * pt, eaves + ph);
        Vec3 k0 = W(a + in * pt, eaves), k1 = W(e + in * pt, eaves);
        Col pc = mul(wall_tint, 1.06);
        qw(o0, o1, t1, t0, pc, n_out);
        qw(t0, t1, i1, i0, mul(pc, 0.92), Vec3{0, 1, 0});
        qw(k0, k1, i1, i0, mul(pc, 0.8), n_out * -1.0);
      }
      // Cornice band under the parapet: full-detail walls only.
      if (detail == 0) {
        for (int i = 0; i < n; ++i) {
          V2 a = poly[i], e = poly[(i + 1) % n];
          V2 ed = e - a;
          double L = len(ed);
          if (L < 0.3) continue;
          V2 dir = ed / L;
          double sgn = wind > 0 ? -1.0 : 1.0;
          V2 out = perp_left(dir) * sgn;
          Vec3 nrm = Wdir(out);
          const double ch = 0.24, cp = 0.07;
          Col cor = mul(wall_tint, 1.10);
          Vec3 c0 = W(a, eaves - ch) + nrm * cp, c1 = W(e, eaves - ch) + nrm * cp;
          Vec3 c2 = W(e, eaves) + nrm * cp, c3 = W(a, eaves) + nrm * cp;
          qw(c0, c1, c2, c3, cor, nrm);
          qw(c3, c2, W(e, eaves), W(a, eaves), mul(cor, 1.04), Vec3{0, 1, 0});
          qw(c0, c1, W(e, eaves - ch), W(a, eaves - ch), mul(cor, 0.72), nrm * -1.0);
        }
      }
      // Older flat-roofed houses keep chimney stacks; large retail, industrial
      // and modern blocks get roof plant instead.
      if (bb.hu > 1.8 && bb.hv > 1.8) {
        bool flat_house = !flat_block && !in_set(kind, {"garage", "garages", "shed", "carport", "greenhouse", "glasshouse", "roof"});
        if (flat_house) {
          int nch = hash01(seed, 81, 5) > 0.55 ? 2 : 1;
          for (int k = 0; k < nch; ++k) {
            double uo = (hash01(seed, 83, k) - 0.5) * bb.hu * 1.1;
            double vo = (k == 0 ? 0.32 : -0.32) * bb.hv * (0.6 + 0.5 * hash01(seed, 84, k));
            double sh = 0.85 + 0.55 * hash01(seed, 85, k);
            Col chim = hash01(seed, 87, k) > 0.5 ? Col{0.52f, 0.42f, 0.35f} : mul(wall_tint, 0.80);
            Vec3 base = rp(uo, vo, eaves - 0.05);
            box(m, Vec3{base.x, eaves + sh * 0.5, base.z}, ax_u, Vec3{0, 1, 0}, ax_v, 0.34, sh * 0.5 + 0.06, 0.34, chim);
            box(m, Vec3{base.x, eaves + sh + 0.07, base.z}, ax_u, Vec3{0, 1, 0}, ax_v, 0.42, 0.07, 0.42, mul(chim, 0.78));
            if (detail == 0) {
              for (int p = 0; p < 2; ++p) {
                Vec3 pc{base.x + ax_u.x * (p ? 0.15 : -0.15), eaves + sh + 0.30, base.z + ax_u.z * (p ? 0.15 : -0.15)};
                box(m, pc, ax_u, Vec3{0, 1, 0}, ax_v, 0.09, 0.17, 0.09, Col{0.56f, 0.34f, 0.24f});
              }
            }
          }
        }
        if (rect_area > 60.0 && (flat_block || hash01(seed, 89, 5) > 0.30) && detail <= 1) {
          double pu = (hash01(seed, 91, 5) - 0.5) * bb.hu * 0.9;
          double pv = (hash01(seed, 93, 5) - 0.5) * bb.hv * 0.8;
          Vec3 pb = rp(pu, pv, eaves);
          double pw = 0.7 + 0.5 * hash01(seed, 95, 5);
          double ph = 0.55 + 0.45 * hash01(seed, 96, 5);
          box(m, Vec3{pb.x, eaves + ph * 0.5, pb.z}, ax_u, Vec3{0, 1, 0}, ax_v, pw, ph * 0.5, pw * 0.75, Col{0.46f, 0.48f, 0.50f});
          if (detail == 0)
            box(m, Vec3{pb.x, eaves + ph + 0.04, pb.z}, ax_u, Vec3{0, 1, 0}, ax_v, pw + 0.06, 0.05, pw * 0.75 + 0.06, Col{0.34f, 0.36f, 0.38f});
        }
      }
      cnt.buildings_flat++;
      cnt.buildings_placed++;
      c.sc->building_marks.push_back({cen.x, eaves, -cen.y});
      c.building_grid.add(poly);
      continue;
    }

    std::string shape = tagged_shape.empty() ? fallback_roof_shape(kind, hash01(seed, 23, 41)) : tagged_shape;
    if (shape == "gambrel" || shape == "mansard") shape = "gabled";
    if (shape != "hipped" && shape != "pyramidal" && shape != "half-hipped" && shape != "skillion") shape = "gabled";
    Col roof_c = roof_tint;
    Col gable_c = wall_tint;
    auto qr = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc) { quad2a(m, a, b, c, d, cc, roof_class); };
    auto qg = [&](Vec3 a, Vec3 b, Vec3 c, Col cc) { quad2a(m, a, b, c, c, cc, wall_class); quad2a(m, c, b, a, a, cc, wall_class); };
    auto qgd = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Col cc) { quad2a(m, a, b, c, d, cc, wall_class); quad2a(m, d, c, b, a, cc, wall_class); };

    Vec3 v0 = rp(-eu, -ev, y_e), v1 = rp(eu, -ev, y_e), v2 = rp(eu, ev, y_e), v3 = rp(-eu, ev, y_e);
    auto down = [&](Vec3 p) { return p - Vec3{0, thick, 0}; };
    // Both faces of each roof plane are emitted (top with the roof finish, underside
    // with the same finish darkened), so the overhang never shows sky from below.
    auto top_quad = [&](Vec3 a, Vec3 b, Vec3 c2, Vec3 d) {
      qr(a, b, c2, d, roof_c);
      qr(down(d), down(c2), down(b), down(a), mul(roof_c, 0.62));
    };
    auto top_tri = [&](Vec3 a, Vec3 b, Vec3 c2) {
      qr(a, b, c2, c2, roof_c);
      qr(down(c2), down(b), down(a), down(a), mul(roof_c, 0.62));
    };
    auto fascia = [&](Vec3 a, Vec3 b, Col cc) {
      quad2a(m, a, b, down(b), down(a), cc, roof_class);
      quad2a(m, down(a), down(b), b, a, cc, roof_class);
    };
    Col eave_c = mul(roof_c, 0.70);

    double ridge_half = 0.0;
    if (shape == "skillion") {
      double y_low = y_e, y_high = eaves + roof_used + ov * slope;
      Vec3 w0 = rp(-eu, -ev, y_low), w1 = rp(eu, -ev, y_low), w2 = rp(eu, ev, y_high), w3 = rp(-eu, ev, y_high);
      top_quad(w0, w1, w2, w3);
      fascia(w0, w1, eave_c);
      fascia(w3, w2, eave_c);
      // gable end walls (both faces)
      qg(rp(-bb.hu, -bb.hv, eaves), rp(-bb.hu, bb.hv, eaves + roof_used), rp(-bb.hu, 0, eaves + roof_used * 0.5), gable_c);
      qg(rp(bb.hu, bb.hv, eaves + roof_used), rp(bb.hu, -bb.hv, eaves), rp(bb.hu, 0, eaves + roof_used * 0.5), gable_c);
    } else if (shape == "hipped" || shape == "pyramidal" || shape == "half-hipped") {
      double hip_frac = shape == "half-hipped" ? 0.30 : 1.0;
      double rl = eu - ev * hip_frac;
      if (shape == "pyramidal") rl = 0.0;
      if (rl <= 0.08) {
        Vec3 A = rp(0, 0, y_r);
        top_tri(v0, v1, A);
        top_tri(v1, v2, A);
        top_tri(v2, v3, A);
        top_tri(v3, v0, A);
        fascia(v0, v1, eave_c);
        fascia(v1, v2, eave_c);
        fascia(v2, v3, eave_c);
        fascia(v3, v0, eave_c);
        ridge_half = 0.0;
      } else {
        Vec3 R0 = rp(-rl, 0, y_r), R1 = rp(rl, 0, y_r);
        top_quad(v0, v1, R1, R0);
        top_quad(v2, v3, R0, R1);
        top_tri(v1, v2, R1);
        top_tri(v3, v0, R0);
        fascia(v0, v1, eave_c);
        fascia(v1, v2, eave_c);
        fascia(v2, v3, eave_c);
        fascia(v3, v0, eave_c);
        if (shape == "half-hipped") {
          // Small clipped gables above the hips.
          qgd(rp(-bb.hu, -bb.hv, eaves), rp(-bb.hu, 0, eaves + roof_used * hip_frac), rp(-bb.hu, 0, y_r - 0.2),
              rp(-bb.hu, -bb.hv, eaves), gable_c);
          qgd(rp(bb.hu, bb.hv, eaves), rp(bb.hu, 0, eaves + roof_used * hip_frac), rp(bb.hu, 0, y_r - 0.2),
              rp(bb.hu, bb.hv, eaves), gable_c);
        }
        ridge_half = rl;
      }
    } else {
      // Gabled: ridge along the long axis.
      Vec3 R0 = rp(-eu, 0, y_r), R1 = rp(eu, 0, y_r);
      top_quad(v0, v1, R1, R0);
      top_quad(v2, v3, R0, R1);
      fascia(v0, v1, eave_c);
      fascia(v2, v3, eave_c);
      // Gable end walls (at the wall plane, not the overhang), both faces.
      Vec3 g0 = rp(-bb.hu, -bb.hv, eaves), g1 = rp(-bb.hu, bb.hv, eaves), g2 = rp(-bb.hu, 0, eaves + roof_used);
      qg(g0, g1, g2, gable_c);
      Vec3 h0 = rp(bb.hu, -bb.hv, eaves), h1 = rp(bb.hu, bb.hv, eaves), h2 = rp(bb.hu, 0, eaves + roof_used);
      qg(h0, h1, h2, gable_c);
      ridge_half = eu;
    }

    // Ridge cap tiles along the top of every pitched roof (dark capping roll).
    if (shape != "skillion" && ridge_half > 0.15) {
      Col ridge_c = mul(roof_c, 0.70);
      box(m, rp(0, 0, y_r + 0.035), ax_u, Vec3{0, 1, 0}, ax_v, ridge_half + 0.05, 0.060, 0.085, ridge_c);
      if (detail == 0)
        box(m, rp(0, 0, y_r + 0.115), ax_u, Vec3{0, 1, 0}, ax_v, ridge_half + 0.05, 0.040, 0.045, mul(ridge_c, 1.12));
    }

    // Chimney on pitched roofs (one or two stacks on the ridge).
    if (ridge_half > 0.9 && !in_set(kind, {"greenhouse", "glasshouse", "carport"})) {
      int nch = (ridge_half > 5.0 && hash01(seed, 71, 7) > 0.45) ? 2 : 1;
      if (hash01(seed, 73, 7) < 0.92) {
        for (int k = 0; k < nch; ++k) {
          double off = nch == 1 ? (hash01(seed, 75, 3) - 0.5) * ridge_half * 1.1
                                : (k == 0 ? -0.55 : 0.55) * ridge_half * 0.8;
          Vec3 base = rp(off, 0, y_r - 0.35);
          double top = y_r + 1.20 + 0.40 * hash01(seed, 77, k);
          Vec3 cc{base.x, (base.y + top) * 0.5, base.z};
          Col chim{0.50f, 0.42f, 0.36f};
          if (hash01(seed, 79, k) > 0.55) chim = mul(wall_tint, 0.82);
          box(m, cc, ax_u, Vec3{0, 1, 0}, ax_v, 0.34, 0.5 * (top - base.y), 0.34, chim);
          // Mid band and projecting cap stone.
          if (detail == 0)
            box(m, Vec3{cc.x, y_r + 0.62, cc.z}, ax_u, Vec3{0, 1, 0}, ax_v, 0.38, 0.055, 0.38, mul(chim, 1.10));
          box(m, Vec3{cc.x, top + 0.07, cc.z}, ax_u, Vec3{0, 1, 0}, ax_v, 0.41, 0.07, 0.41, mul(chim, 0.78));
          // Pots (full detail only).
          if (detail == 0) {
            for (int p = 0; p < 2; ++p) {
              Vec3 pc{cc.x + ax_u.x * (p ? 0.15 : -0.15), top + 0.30, cc.z + ax_u.z * (p ? 0.15 : -0.15)};
              box(m, pc, Vec3{ax_u.x, 0, ax_u.z}, Vec3{0, 1, 0}, Vec3{ax_v.x, 0, ax_v.z}, 0.09, 0.17, 0.09, Col{0.56f, 0.34f, 0.24f});
            }
          }
        }
      }
    }

    cnt.buildings_pitched++;
    cnt.buildings_placed++;
    c.sc->building_marks.push_back({cen.x, eaves, -cen.y});
    c.building_grid.add(poly);
  }
}

}  // namespace sc
}  // namespace ow
