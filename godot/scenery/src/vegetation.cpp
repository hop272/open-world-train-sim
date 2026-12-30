// Trees, bushes, hedges, scrub and woodland from OSM data, all clear of the track.
// Rules follow the Rust Open World mode (world.rs tree species + builder.rs vegetation).
#include "scenery_util.hpp"

#include <cctype>
#include <cmath>
#include <string>

namespace ow {
namespace sc {
namespace {

enum class Sp { Oak, Ash, Beech, Birch, ScotsPine, Willow, Sycamore, OtherConifer, UnknownConifer, OtherBroad, Unknown };

bool has(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

Sp resolve_species(const std::string& key) {
  // key = "<species or genus>|<leaf_type>", lower case.
  std::string sp = key, leaf;
  auto bar = key.find('|');
  if (bar != std::string::npos) {
    sp = key.substr(0, bar);
    leaf = key.substr(bar + 1);
  }
  if (has(sp, "quercus") || has(sp, "oak")) return Sp::Oak;
  if (has(sp, "fraxinus") || has(sp, "ash")) return Sp::Ash;
  if (has(sp, "fagus") || has(sp, "beech")) return Sp::Beech;
  if (has(sp, "betula") || has(sp, "birch")) return Sp::Birch;
  if (has(sp, "pinus sylvestris") || has(sp, "scots pine") || has(sp, "scots_pine")) return Sp::ScotsPine;
  if (has(sp, "salix") || has(sp, "willow")) return Sp::Willow;
  if (has(sp, "acer pseudoplatanus") || has(sp, "sycamore") || has(sp, "acer")) return Sp::Sycamore;
  if (has(sp, "picea") || has(sp, "abies") || has(sp, "larix") || has(sp, "pinus") || has(sp, "cedrus") ||
      has(sp, "cupressus") || has(sp, "taxus") || has(sp, "tsuga") || has(sp, "pseudotsuga") || has(sp, "conifer"))
    return Sp::OtherConifer;
  if (leaf == "needleleaved" || leaf == "needleleaf") return Sp::UnknownConifer;
  if (!sp.empty()) return Sp::OtherBroad;
  if (leaf == "broadleaved" || leaf == "broadleaf") return Sp::OtherBroad;
  return Sp::Unknown;
}

struct SpeciesInfo {
  double lo = 9, hi = 16;    // height range (m) when no height tag
  double width_ratio = 0.62; // crown diameter / height
  bool conifer = false;
  Col leaf{0.48f, 0.62f, 0.32f};
};

SpeciesInfo species_info(Sp s) {
  SpeciesInfo i;
  switch (s) {
    case Sp::Oak: i.lo = 13; i.hi = 20; i.width_ratio = 0.78; i.leaf = Col{0.45f, 0.60f, 0.30f}; break;
    case Sp::Ash: i.lo = 14; i.hi = 22; i.width_ratio = 0.50; i.leaf = Col{0.51f, 0.65f, 0.34f}; break;
    case Sp::Beech: i.lo = 15; i.hi = 24; i.width_ratio = 0.66; i.leaf = Col{0.48f, 0.62f, 0.31f}; break;
    case Sp::Birch: i.lo = 8; i.hi = 14; i.width_ratio = 0.38; i.leaf = Col{0.57f, 0.69f, 0.37f}; break;
    case Sp::ScotsPine: i.lo = 13; i.hi = 20; i.width_ratio = 0.58; i.conifer = true; i.leaf = Col{0.34f, 0.50f, 0.32f}; break;
    case Sp::Willow: i.lo = 7; i.hi = 13; i.width_ratio = 0.84; i.leaf = Col{0.53f, 0.65f, 0.37f}; break;
    case Sp::Sycamore: i.lo = 14; i.hi = 22; i.width_ratio = 0.76; i.leaf = Col{0.46f, 0.60f, 0.30f}; break;
    case Sp::OtherConifer: i.lo = 12; i.hi = 21; i.width_ratio = 0.44; i.conifer = true; i.leaf = Col{0.30f, 0.46f, 0.30f}; break;
    case Sp::UnknownConifer: i.lo = 13; i.hi = 21; i.width_ratio = 0.44; i.conifer = true; i.leaf = Col{0.32f, 0.48f, 0.32f}; break;
    case Sp::OtherBroad: i.lo = 9; i.hi = 16; i.width_ratio = 0.62; i.leaf = Col{0.48f, 0.62f, 0.32f}; break;
    default: i.lo = 9; i.hi = 16; i.width_ratio = 0.62; i.leaf = Col{0.48f, 0.62f, 0.32f}; break;
  }
  return i;
}

// Triangle with its own face normal.
void tri_auto(Mesh& m, Vec3 a, Vec3 b, Vec3 c, Col col) {
  Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z};
  Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
  double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  if (l < 1e-12) { n = {0, 1, 0}; l = 1; }
  n = {n.x / l, n.y / l, n.z / l};
  std::uint32_t ia = m.add_vertex(a, n, col.r, col.g, col.b);
  std::uint32_t ib = m.add_vertex(b, n, col.r, col.g, col.b);
  std::uint32_t ic = m.add_vertex(c, n, col.r, col.g, col.b);
  m.add_tri(ia, ib, ic);
}

// Low-poly foliage clump: hexagonal bipyramid with a rounded top and bottom.
void add_blob(Mesh& m, V2 p, double cy, double r, double up_k, double down_k, Col col, double ang, int sides = 6) {
  Vec3 top = W(p, cy + r * up_k), bot = W(p, cy - r * down_k);
  Vec3 ring[8];
  for (int k = 0; k < sides; ++k) {
    double a = ang + k * 2.0 * 3.14159265358979 / sides;
    ring[k] = W(p + V2{std::cos(a), std::sin(a)} * r, cy);
  }
  for (int k = 0; k < sides; ++k) {
    Vec3 a = ring[k], b = ring[(k + 1) % sides];
    Col c = col;
    tri_auto(m, a, b, top, mul(c, 1.08));
    tri_auto(m, b, a, bot, mul(c, 0.78));
  }
}

void add_cone(Mesh& m, V2 p, double y0, double y1, double r, Col col, double ang, bool cap_bottom, int sides = 6) {
  Vec3 apex = W(p, y1);
  Vec3 ring[8];
  for (int k = 0; k < sides; ++k) {
    double a = ang + k * 2.0 * 3.14159265358979 / sides;
    ring[k] = W(p + V2{std::cos(a), std::sin(a)} * r, y0);
  }
  for (int k = 0; k < sides; ++k) {
    Vec3 a = ring[k], b = ring[(k + 1) % sides];
    tri_auto(m, a, b, apex, mul(col, 1.05));
    if (cap_bottom) tri_auto(m, b, a, W(p, y0 - 0.02 * r), mul(col, 0.72));
  }
}

void add_trunk(Mesh& m, V2 p, double y0, double y1, double r, Col bark, double ang, int sides = 5) {
  Vec3 top = W(p, y1), bot = W(p, y0);
  Vec3 ring[8];
  for (int k = 0; k < sides; ++k) {
    double a = ang + k * 2.0 * 3.14159265358979 / sides;
    ring[k] = W(p + V2{std::cos(a), std::sin(a)} * r, y1);
  }
  Vec3 ring0[8];
  for (int k = 0; k < sides; ++k) ring0[k] = Vec3{ring[k].x, y0, ring[k].z};
  for (int k = 0; k < sides; ++k) {
    Vec3 a = ring0[k], b = ring0[(k + 1) % sides], c = ring[(k + 1) % sides], d = ring[k];
    Col c1 = mul(bark, 0.85 + 0.25 * (double)(k % 2));
    tri_auto(m, a, b, c, c1);
    tri_auto(m, a, c, d, c1);
  }
  (void)top; (void)bot;
}

Col bark_colour(std::uint32_t seed) {
  double v = 0.85 + 0.3 * hash01(seed, 5, 11);
  if (seed % 5 == 0) return mul(Col{0.62f, 0.60f, 0.55f}, v);  // birch bark
  return mul(Col{0.36f, 0.29f, 0.22f}, v);
}

void add_tree(Mesh& m, V2 p, double gy, double H, double W, Sp sp, std::uint32_t seed) {
  SpeciesInfo si = species_info(sp);
  double ang = hash01(seed, 1, 7) * 6.2831853;
  // Per-tree colour: brightness, a warm/cool hue shift and a little yellowing
  // so a stand of the same species does not read as one flat green mass.
  Col leaf = si.leaf;
  double v = 0.84 + 0.32 * hash01(seed, 2, 7);
  leaf.r = (float)((double)leaf.r * v * (0.86 + 0.30 * hash01(seed, 6, 7)));
  leaf.g = (float)((double)leaf.g * v * (0.88 + 0.24 * hash01(seed, 7, 7)));
  leaf.b = (float)((double)leaf.b * v * (0.80 + 0.26 * hash01(seed, 8, 7)));
  Col bark = bark_colour(seed);
  if (si.conifer) {
    double r0 = std::min(0.48 * W, 0.30 * H);
    add_trunk(m, p, gy - 0.35, gy + 0.36 * H, clampd(0.028 * H, 0.07, 0.32), bark, ang);
    // Four overlapping skirts down to a pointed leader: a layered low-poly fir.
    add_cone(m, p, gy + 0.16 * H, gy + 0.56 * H, r0 * 1.24, mul(leaf, 0.82), ang, true, 7);
    add_cone(m, p, gy + 0.36 * H, gy + 0.74 * H, r0 * 1.02, mul(leaf, 0.94), ang + 0.45, true, 7);
    add_cone(m, p, gy + 0.56 * H, gy + 0.90 * H, r0 * 0.78, mul(leaf, 1.04), ang + 0.9, true, 6);
    add_cone(m, p, gy + 0.76 * H, gy + 1.02 * H, r0 * 0.48, mul(leaf, 1.14), ang + 1.3, true, 6);
  } else {
    double rk = clampd(0.032 * H, 0.08, 0.42);
    add_trunk(m, p, gy - 0.35, gy + 0.58 * H, rk, bark, ang);
    // A rounded crown built from a main clump plus uneven side and top lobes,
    // each with its own size, height and light/shade variation.
    double r1 = 0.90 + 0.24 * hash01(seed, 11, 7);
    double r2 = 0.86 + 0.30 * hash01(seed, 12, 7);
    add_blob(m, p + V2{std::cos(ang), std::sin(ang)} * (0.05 * W), gy + 0.64 * H, 0.50 * W, 0.86, 0.62, leaf, ang, 7);
    for (int k = 0; k < 4; ++k) {
      double a = ang + 1.15 + k * 1.57 + 0.35 * (hash01(seed, 20 + k, 7) - 0.5);
      double rad = (0.22 + 0.10 * hash01(seed, 30 + k, 7)) * W;
      double cy = gy + (0.46 + 0.24 * hash01(seed, 40 + k, 7)) * H;
      double br = (0.28 + 0.10 * hash01(seed, 50 + k, 7)) * W;
      Col lc = mul(leaf, 0.82 + 0.34 * hash01(seed, 60 + k, 7));
      V2 off{std::cos(a), std::sin(a)};
      add_blob(m, p + off * rad, cy, br * r1, 0.82, 0.70, lc, a, 6);
    }
    double ta = ang + 2.4;
    add_blob(m, p + V2{std::cos(ta), std::sin(ta)} * (0.06 * W), gy + 0.84 * H, 0.30 * W * r2, 0.80, 0.62, mul(leaf, 1.14), ta + 0.4, 6);
  }
}

void add_bush(Mesh& m, V2 p, double gy, double size, std::uint32_t seed) {
  Col leaf = mul(Col{0.38f, 0.53f, 0.27f}, 0.86 + 0.28 * hash01(seed, 3, 13));
  double ang = hash01(seed, 4, 13) * 6.2831853;
  add_blob(m, p, gy + 0.42 * size, 0.52 * size, 0.62, 0.95, leaf, ang);
  if (size > 1.5) {
    V2 d{std::cos(ang + 1.0), std::sin(ang + 1.0)};
    add_blob(m, p + d * (0.26 * size), gy + 0.36 * size, 0.38 * size, 0.6, 0.9, mul(leaf, 0.9), ang + 0.8);
  }
}

double seg_dist(V2 p, V2 a, V2 b, V2* foot = nullptr) {
  V2 ab = b - a;
  double l2 = len2(ab);
  double t = l2 > 1e-12 ? clampd(dot(p - a, ab) / l2, 0.0, 1.0) : 0.0;
  V2 q = a + ab * t;
  if (foot) *foot = q;
  return len(p - q);
}

}  // namespace

void build_vegetation(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& tm = c.sc->tree_mesh;
  Mesh& bm = c.sc->bush_mesh;
  const double clearance = c.opt->clearance_half_m;
  const double dens = clampd(c.opt->vegetation_density, 0.2, 1.2);

  // Blocked = building, water, road carriageway + 1 m, or too near a bridge / tunnel.
  auto blocked = [&](V2 p, double s, double off, double radius) -> bool {
    if (c.building_grid.inside(p)) return true;
    if (c.water_grid.inside(p)) return true;
    if (c.water_line_grid.nearest(p) < 2.0 + 0.3 * radius) return true;
    if (c.road_grid.nearest(p) < 1.0 + 0.15 * radius) return true;
    for (const RailSpan& sp : c.spans) {
      if (s < sp.s0 - 1.0 || s > sp.s1 + 1.0) continue;
      double lat = sp.kind == 0 ? scenery_const::kDeckHalfW + 0.34 + 1.0 : 5.0 + 1.0;
      if (std::fabs(off) < lat + radius) return true;
    }
    return false;
  };
  auto clear_of_tracks = [&](V2 p, double radius) { return c.track_dist(p) > clearance + radius + 0.08; };

  // ---------------------------------------------------------------- mapped trees
  for (const TreeFeature& t : c.data->trees) {
    LocalPoint lp = c.proj->to_local(t.pos);
    V2 p{lp.x, lp.north};
    double s = 0, off = 0;
    if (!c.reach(p, 0.0, &s, &off)) continue;
    if (!c.owned(s)) continue;  // streamed tiles: the tile that owns the tree builds it
    cnt.trees_osm++;
    Sp sp = resolve_species(t.species);
    SpeciesInfo si = species_info(sp);
    std::uint32_t seed = seed_of(t.species) ^ (std::uint32_t)(t.id * 2654435761u);
    double H = t.height;
    if (H < 2.0 || H > 45.0) H = si.lo + (si.hi - si.lo) * hash01(t.id, 3, 41);
    double W = H * si.width_ratio * (0.90 + 0.20 * hash01(t.id, 5, 43));
    double radius = 0.5 * W;
    if (blocked(p, s, off, radius)) continue;
    if (!clear_of_tracks(p, radius)) continue;
    double gy = c.ground(p);
    add_tree(tm, p, gy, H, W, sp, seed);
    c.check_clearance(p, radius, "mapped tree");
    cnt.trees_placed++;
  }

  // ---------------------------------------------------------------- hedges and tree rows
  for (const LineFeature& lf : c.data->barriers) {
    const bool hedge = lf.kind == "barrier:hedge";
    const bool row = lf.kind == "tree_row";
    if (!hedge && !row) continue;
    if (lf.points.size() < 2) continue;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    // Way-level count belongs to the tile that owns the start of the way.
    bool count_way = !c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{pts[0].x, pts[0].y}).s));
    // Streamed tiles: skip ways wholly outside this tile's corridor box (never
    // skip the way that carries this way's count).
    if (c.has_win && !(c.tile_partition && count_way)) {
      V2 lo, hi;
      poly_bbox(pts, lo, hi);
      if (hi.x < c.win_lo.x || lo.x > c.win_hi.x || hi.y < c.win_lo.y || lo.y > c.win_hi.y) continue;
    }
    double step = hedge ? 1.25 : 7.5;
    double carry = step * 0.5;
    double along = 0;
    if (hedge && count_way) cnt.hedges_osm++;
    std::uint32_t seed = (std::uint32_t)(lf.id * 40503u) + 17u;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a = pts[i], b = pts[i + 1];
      double L = len(b - a);
      if (L < 1e-6) continue;
      V2 dir = (b - a) / L;
      double pos = carry;
      while (pos < L) {
        V2 p = a + dir * pos;
        double s = 0, off = 0;
        double h = hash01((long long)std::floor((a.x + dir.x * pos) * 0.5), (long long)std::floor((a.y + dir.y * pos) * 0.5), seed);
        if (c.in_win(p) && c.reach(p, 0.0, &s, &off) && c.owned(s)) {
          if (hedge) {
            double size = 1.25 + 0.85 * h;
            double radius = 0.5 * size;
            if (!blocked(p, s, off, radius * 0.6) && clear_of_tracks(p, radius * 0.85)) {
              add_bush(bm, p + V2{-dir.y, dir.x} * ((h - 0.5) * 0.3), c.ground(p), size, seed + (std::uint32_t)(along * 13));
              cnt.bushes_hedge++;
            }
          } else {
            double H = 9.0 + 5.0 * h;
            bool con = h > 0.86;
            Sp sp = con ? Sp::OtherConifer : (h < 0.3 ? Sp::Ash : (h < 0.55 ? Sp::Oak : (h < 0.7 ? Sp::Sycamore : Sp::Beech)));
            SpeciesInfo si = species_info(sp);
            double W = H * si.width_ratio * (0.9 + 0.2 * hash01((long long)along, 9, seed));
            double radius = 0.5 * W;
            if (!blocked(p, s, off, radius) && clear_of_tracks(p, radius)) {
              add_tree(tm, p, c.ground(p), H, W, sp, seed + (std::uint32_t)(along * 31));
              cnt.trees_placed++;
            }
          }
        }
        pos += step;
        along += step;
      }
      carry = pos - L;
    }
  }

  // ---------------------------------------------------------------- scrub areas
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "scrub") continue;
    std::vector<V2> poly;
    poly.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      poly.push_back({lp.x, lp.north});
    }
    V2 lo, hi;
    poly_bbox(poly, lo, hi);
    double a_half = 0.5 * len(hi - lo), a_sc = 0.0, a_oc = 0.0;
    if (!c.reach((lo + hi) * 0.5, a_half, &a_sc, &a_oc)) continue;
    // Streamed tiles: skip areas that cannot touch this tile's window.
    if (c.tile_partition && (a_sc + a_half + 60.0 < c.tile_s0 || a_sc - a_half - 60.0 > c.tile_s1)) continue;
    if (!c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{poly[0].x, poly[0].y}).s))) cnt.scrub_areas++;
    const double step = 6.5;
    int ix0 = (int)std::floor(lo.x / step), ix1 = (int)std::floor(hi.x / step);
    int iy0 = (int)std::floor(lo.y / step), iy1 = (int)std::floor(hi.y / step);
    if (c.has_win) {
      ix0 = std::max(ix0, (int)std::floor(c.win_lo.x / step) - 1);
      ix1 = std::min(ix1, (int)std::floor(c.win_hi.x / step) + 1);
      iy0 = std::max(iy0, (int)std::floor(c.win_lo.y / step) - 1);
      iy1 = std::min(iy1, (int)std::floor(c.win_hi.y / step) + 1);
    }
    for (int ix = ix0; ix <= ix1; ++ix)
      for (int iy = iy0; iy <= iy1; ++iy) {
        V2 p{ix * step + step * (0.2 + 0.6 * hash01(ix, iy, 201)), iy * step + step * (0.2 + 0.6 * hash01(ix, iy, 202))};
        if (!point_in_poly(p, poly)) continue;
        double r = hash01(ix, iy, 203), r2 = hash01(ix, iy, 204);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        bool do_tree = r > 0.94 && r2 < dens;
        bool do_bush = r > 0.70 && r <= 0.94 && r2 < dens;
        if (do_tree) {
          double H = 6.5 + 7.0 * hash01(ix, iy, 205);
          bool con = hash01(ix, iy, 206) > 0.78;
          Sp sp = con ? Sp::OtherConifer : (hash01(ix, iy, 207) > 0.5 ? Sp::Birch : Sp::Oak);
          SpeciesInfo si = species_info(sp);
          double W = H * si.width_ratio * (0.9 + 0.2 * hash01(ix, iy, 208));
          double radius = 0.5 * W;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_tree(tm, p, c.ground(p), H, W, sp, (std::uint32_t)(ix * 73856093) ^ (std::uint32_t)(iy * 19349663));
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 0.55 + 0.65 * hash01(ix, iy, 209);
          double radius = 0.5 * size;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush(bm, p, c.ground(p), size, (std::uint32_t)(ix * 83492791) ^ (std::uint32_t)(iy * 297121507));
          cnt.bushes_scrub++;
        }
      }
  }

  // ---------------------------------------------------------------- woodland scatter
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "wood") continue;
    std::vector<V2> poly;
    poly.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      poly.push_back({lp.x, lp.north});
    }
    V2 lo, hi;
    poly_bbox(poly, lo, hi);
    double a_half = 0.5 * len(hi - lo), a_sc = 0.0, a_oc = 0.0;
    if (!c.reach((lo + hi) * 0.5, a_half, &a_sc, &a_oc)) continue;
    // Streamed tiles: skip areas that cannot touch this tile's window.
    if (c.tile_partition && (a_sc + a_half + 60.0 < c.tile_s0 || a_sc - a_half - 60.0 > c.tile_s1)) continue;
    if (!c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{poly[0].x, poly[0].y}).s))) cnt.wood_areas++;
    const double step = 8.0;
    int ix0 = (int)std::floor(lo.x / step), ix1 = (int)std::floor(hi.x / step);
    int iy0 = (int)std::floor(lo.y / step), iy1 = (int)std::floor(hi.y / step);
    if (c.has_win) {
      ix0 = std::max(ix0, (int)std::floor(c.win_lo.x / step) - 1);
      ix1 = std::min(ix1, (int)std::floor(c.win_hi.x / step) + 1);
      iy0 = std::max(iy0, (int)std::floor(c.win_lo.y / step) - 1);
      iy1 = std::min(iy1, (int)std::floor(c.win_hi.y / step) + 1);
    }
    for (int ix = ix0; ix <= ix1; ++ix)
      for (int iy = iy0; iy <= iy1; ++iy) {
        V2 p{ix * step + step * (0.15 + 0.7 * hash01(ix, iy, 301)), iy * step + step * (0.15 + 0.7 * hash01(ix, iy, 302))};
        if (!point_in_poly(p, poly)) continue;
        double r = hash01(ix, iy, 303), r2 = hash01(ix, iy, 304);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        bool do_tree = r >= 1.0 - 0.82 * dens;
        bool do_bush = !do_tree && r < 0.18 * dens && r2 > 0.55;
        if (do_tree) {
          double h1 = hash01(ix, iy, 305), h2 = hash01(ix, iy, 306);
          bool con = h1 > 0.76;
          Sp sp = con ? (h2 > 0.5 ? Sp::OtherConifer : Sp::ScotsPine)
                      : (h2 < 0.3 ? Sp::Oak : (h2 < 0.55 ? Sp::Ash : (h2 < 0.8 ? Sp::Sycamore : Sp::Birch)));
          SpeciesInfo si = species_info(sp);
          double H = 9.0 + 9.0 * hash01(ix, iy, 307);
          double W = H * si.width_ratio * (0.90 + 0.20 * hash01(ix, iy, 308));
          double radius = 0.5 * W;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_tree(tm, p, c.ground(p), H, W, sp, (std::uint32_t)(ix * 73856093) ^ (std::uint32_t)(iy * 19349663) ^ 0x5bd1e995u);
          c.check_clearance(p, radius, "mapped tree");
          cnt.trees_woodland++;
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 1.0 + 1.1 * hash01(ix, iy, 309);
          double radius = 0.5 * size;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush(bm, p, c.ground(p), size, (std::uint32_t)(ix * 83492791) ^ (std::uint32_t)(iy * 297121507) ^ 0x1b873593u);
          cnt.bushes_woodland++;
        }
      }
  }

  // ---------------------------------------------------------------- field hedges (farmland boundaries)
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "farmland") continue;
    std::vector<V2> poly;
    poly.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      poly.push_back({lp.x, lp.north});
    }
    V2 lo, hi;
    poly_bbox(poly, lo, hi);
    double a_half = 0.5 * len(hi - lo), a_sc = 0.0, a_oc = 0.0;
    if (!c.reach((lo + hi) * 0.5, a_half, &a_sc, &a_oc)) continue;
    // Streamed tiles: skip areas that cannot touch this tile's window.
    if (c.tile_partition && (a_sc + a_half + 60.0 < c.tile_s0 || a_sc - a_half - 60.0 > c.tile_s1)) continue;
    if (!c.tile_partition || c.owned(c.count_s(c.line->project(LocalPoint{poly[0].x, poly[0].y}).s))) cnt.farmland_areas++;
    const double step = 4.2;
    std::uint32_t seed = (std::uint32_t)(a.id * 2654435761u) + 7u;
    double along = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
      V2 pa = poly[i], pb = poly[(i + 1) % poly.size()];
      double L = len(pb - pa);
      if (L < 1e-6) continue;
      V2 dir = (pb - pa) / L;
      V2 perp = perp_left(dir);
      // Streamed tiles: advance `along` exactly as the full loop would, but skip
      // edge stretches wholly outside this tile's corridor box.
      if (c.has_win) {
        V2 slo{std::min(pa.x, pb.x), std::min(pa.y, pb.y)};
        V2 shi{std::max(pa.x, pb.x), std::max(pa.y, pb.y)};
        if (shi.x < c.win_lo.x - 2 || slo.x > c.win_hi.x + 2 || shi.y < c.win_lo.y - 2 || slo.y > c.win_hi.y + 2) {
          for (double d = step * 0.5; d < L; d += step) along += step;
          continue;
        }
      }
      for (double d = step * 0.5; d < L; d += step) {
        V2 p0 = pa + dir * d;
        double h1 = hash01((long long)std::floor(along * 0.37), 11, seed);
        double h2 = hash01((long long)std::floor(along * 0.37), 12, seed);
        along += step;
        if (h1 < 0.24) continue;  // gaps (gates, ditches)
        if (h2 > 0.35 + 0.65 * dens) continue;
        V2 p = p0 + perp * ((h1 - 0.5) * 0.9);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        double size = 1.1 + 0.9 * hash01((long long)std::floor(along), 13, seed);
        double radius = 0.5 * size;
        if (blocked(p, s, off, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        add_bush(bm, p, c.ground(p), size, seed + (std::uint32_t)(along * 7));
        cnt.bushes_field++;
      }
    }
  }

  // ---------------------------------------------------------------- lineside scrub (seeded, off the track)
  {
    // Global lattice every 5.5 m: the same scatter in every tile.
    const double step = 5.5;
    double ls0 = c.s_min, ls1 = c.s_max;
    if (c.tile_partition) {
      // Streamed tiles: only lattice points that can be owned by this tile.
      ls0 = std::max(ls0, c.tile_s0 - 2.0 * step);
      ls1 = std::min(ls1, c.tile_s1 + 2.0 * step);
    }
    long long si0 = (long long)std::floor(ls0 / step);
    long long si1 = (long long)std::ceil(ls1 / step);
    for (long long si = si0; si <= si1; ++si) {
      double s = (double)si * step;
      for (int k = 0; k < 3; ++k) {
        long long key = si * 3 + k;
        double h1 = hash01(key, 1, 501), h2 = hash01(key, 2, 502), h3 = hash01(key, 3, 503);
        double lateral = 5.9 + 70.0 * std::pow(h1, 1.7);
        double side = h2 > 0.5 ? 1.0 : -1.0;
        V2 p = c.pos_right(s + h3 * 5.5, side * lateral);
        double ps = 0, poff = 0;
        if (!c.reach(p, 0.0, &ps, &poff)) continue;
        if (!c.owned(ps)) continue;
        bool do_tree = h3 > 0.955 && h2 < dens;
        bool do_bush = h3 > 0.86 && h3 <= 0.955 && h2 < dens;
        if (do_tree) {
          double H = 6.0 + 8.0 * h1;
          Sp sp = h2 > 0.5 ? Sp::Oak : Sp::Ash;
          if (hash01(key, 4, 504) > 0.9) sp = Sp::OtherConifer;
          SpeciesInfo inf = species_info(sp);
          double W = H * inf.width_ratio * (0.9 + 0.2 * h3);
          double radius = 0.5 * W;
          if (blocked(p, ps, poff, radius) || !clear_of_tracks(p, radius)) continue;
          add_tree(tm, p, c.ground(p), H, W, sp, (std::uint32_t)(key * 2654435761u));
          c.check_clearance(p, radius, "mapped tree");
          cnt.trees_lineside++;
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 0.6 + 0.8 * h1;
          double radius = 0.5 * size;
          if (blocked(p, ps, poff, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush(bm, p, c.ground(p), size, (std::uint32_t)(key * 40503u) + 3u);
          cnt.bushes_lineside++;
        }
      }
    }
  }
  cnt.bushes_placed = cnt.bushes_hedge + cnt.bushes_scrub + cnt.bushes_woodland + cnt.bushes_lineside + cnt.bushes_field;
}

}  // namespace sc
}  // namespace ow
