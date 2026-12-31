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

// Full-detail (LOD0) triangles of one prototype: trees [0] broadleaf,
// [1] conifer; bushes [0] shrub, [1] gorse, [2] bramble; grass [0] tuft,
// [1] clump. The prototype meshes are built in godot/core/tree_mesh.gd; keep
// these numbers in step with the counts that script prints at startup. They are
// only used for triangle statistics, because the plants are drawn by instancing
// and no plant geometry is baked into the tile mesh. Grass prototypes also carry
// two cheaper distance levels; these numbers are the near (detail) level.
const double kTreeTris[2] = {440.0, 210.0};
const double kBushTris[3] = {290.0, 344.0, 280.0};
const double kGrassTris[2] = {10.0, 22.0};

// Add one placed tree. The look (trunk, branches, leaf cards, LODs) comes from
// the shared prototype mesh; this only records where it stands, its size, turn,
// colour tint and shape seed. Placement rules are unchanged.
void add_tree(Ctx& c, V2 p, double gy, double H, double W, Sp sp, std::uint32_t seed) {
  SpeciesInfo si = species_info(sp);
  // Per-tree colour: brightness, a warm/cool hue shift and a little yellowing
  // so a stand of the same species does not read as one flat green mass.
  Col leaf = si.leaf;
  double v = 0.84 + 0.32 * hash01(seed, 2, 7);
  leaf.r = (float)((double)leaf.r * v * (0.86 + 0.30 * hash01(seed, 6, 7)));
  leaf.g = (float)((double)leaf.g * v * (0.88 + 0.24 * hash01(seed, 7, 7)));
  leaf.b = (float)((double)leaf.b * v * (0.80 + 0.26 * hash01(seed, 8, 7)));
  // Tint = leaf colour / prototype base leaf colour, so the species palette
  // still sets the colour and the baked leaf texture supplies leaf shape only.
  Col ref = si.conifer ? Col{0.31f, 0.47f, 0.31f} : Col{0.48f, 0.62f, 0.32f};
  TreeInstance t;
  t.x = (float)p.x;
  // Sink the trunk base a little into the ground so no gap shows on a slope.
  t.y = (float)(gy - 0.035 * H);
  t.z = (float)(-p.y);
  t.yaw = (float)(hash01(seed, 1, 7) * 6.2831853);
  t.height = (float)H;
  t.width = (float)W;
  t.r = (float)clampd(leaf.r / ref.r, 0.55, 1.40);
  t.g = (float)clampd(leaf.g / ref.g, 0.55, 1.40);
  t.b = (float)clampd(leaf.b / ref.b, 0.55, 1.40);
  t.seed = (float)hash01(seed, 9, 11);
  t.proto = si.conifer ? 1 : 0;
  c.sc->tree_instances.push_back(t);
  c.sc->tree_tris += kTreeTris[t.proto];
}

// One placed bush or shrub, drawn by instancing the shared bush prototypes
// (0 leafy shrub, 1 gorse, 2 bramble clump) with the tree shader, so lighting,
// colour tint and alpha cut are the same as the trees. `size` is the old bush
// diameter in metres; the prototype carries the woody stems, twigs and leaf
// cards. proto < 0 picks the kind from the seed.
void add_bush_inst(Ctx& c, V2 p, double gy, double size, std::uint32_t seed, int proto = -1) {
  static const Col breed[3] = {{0.42f, 0.56f, 0.29f}, {0.52f, 0.58f, 0.27f}, {0.33f, 0.48f, 0.25f}};
  if (proto < 0) {
    double r = hash01(seed, 5, 17);
    proto = r < 0.56 ? 0 : (r < 0.78 ? 1 : 2);
  }
  if (proto < 0 || proto > 2) proto = 0;
  Col leaf = breed[proto];
  double v = 0.84 + 0.32 * hash01(seed, 2, 19);
  leaf.r = (float)((double)leaf.r * v * (0.84 + 0.32 * hash01(seed, 6, 19)));
  leaf.g = (float)((double)leaf.g * v * (0.86 + 0.26 * hash01(seed, 7, 19)));
  leaf.b = (float)((double)leaf.b * v * (0.78 + 0.30 * hash01(seed, 8, 19)));
  Col ref = breed[proto];
  TreeInstance t;
  double H = size * (proto == 0 ? 0.88 : (proto == 1 ? 0.82 : 0.68));
  double W = size * (proto == 0 ? 1.15 : (proto == 1 ? 1.05 : 1.45));
  t.x = (float)p.x;
  t.y = (float)(gy - 0.04 * H);
  t.z = (float)(-p.y);
  t.yaw = (float)(hash01(seed, 1, 19) * 6.2831853);
  t.height = (float)H;
  t.width = (float)W;
  t.r = (float)clampd(leaf.r / ref.r, 0.55, 1.40);
  t.g = (float)clampd(leaf.g / ref.g, 0.55, 1.40);
  t.b = (float)clampd(leaf.b / ref.b, 0.55, 1.40);
  t.seed = (float)hash01(seed, 9, 11);
  t.proto = proto;
  c.sc->bush_instances.push_back(t);
  c.sc->bush_tris += kBushTris[proto];
}

// One placed grass tuft or clump, drawn by instancing the shared grass
// prototypes (0 tuft, 1 clump) with the same shader as the trees. The shader
// shrinks it into the ground between the material fade distances, so the
// ground texture takes over with no hard pop.
void add_grass_inst(Ctx& c, V2 p, double gy, double h, std::uint32_t seed, int proto) {
  if (proto < 0 || proto > 1) proto = 0;
  double v = 0.82 + 0.38 * hash01(seed, 2, 23);
  Col base{0.55f, 0.68f, 0.32f};
  double rr = (double)base.r * v * (0.82 + 0.34 * hash01(seed, 6, 23));
  double gg = (double)base.g * v * (0.86 + 0.26 * hash01(seed, 7, 23));
  double bb = (double)base.b * v * (0.76 + 0.30 * hash01(seed, 8, 23));
  TreeInstance t;
  t.x = (float)p.x;
  t.y = (float)(gy - 0.008 * h);
  t.z = (float)(-p.y);
  t.yaw = (float)(hash01(seed, 1, 23) * 6.2831853);
  t.height = (float)h;
  t.width = (float)(h * (proto == 1 ? 2.4 + 0.7 * hash01(seed, 4, 23) : 1.8 + 0.6 * hash01(seed, 4, 23)));
  t.r = (float)clampd(rr / (double)base.r, 0.62, 1.30);
  t.g = (float)clampd(gg / (double)base.g, 0.62, 1.30);
  t.b = (float)clampd(bb / (double)base.b, 0.62, 1.30);
  t.seed = (float)hash01(seed, 9, 11);
  t.proto = proto;
  c.sc->grass_instances.push_back(t);
  c.sc->grass_tris += kGrassTris[proto];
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
  const double clearance = c.opt->clearance_half_m;
  const double dens = clampd(c.opt->vegetation_density, 0.2, 1.2);

  // Blocked = building, station platform, water, road carriageway + 1 m, or too near a bridge / tunnel.
  auto blocked = [&](V2 p, double s, double off, double radius) -> bool {
    if (c.building_grid.inside(p)) return true;
    if (c.on_platform(p)) return true;
    if (c.water_grid.inside(p)) return true;
    if (c.water_line_grid.nearest(p) < 2.0 + 0.3 * radius) return true;
    if (c.road_grid.nearest(p) < 1.0 + 0.15 * radius) return true;
    for (const RailSpan& sp : c.spans) {
      if (s < sp.s0 - 1.0 || s > sp.s1 + 1.0) continue;
      double lat = sp.kind == 0 ? c.span_half(sp) + 0.34 + 1.0
                                : scenery_const::tunnelPortalOuterHalf(sp.half_w) + 1.0;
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
    add_tree(c, p, gy, H, W, sp, seed);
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
            double size = 1.30 + 0.90 * h;
            double radius = 0.5 * size;
            if (!blocked(p, s, off, radius * 0.6) && clear_of_tracks(p, radius * 0.85)) {
              add_bush_inst(c, p + V2{-dir.y, dir.x} * ((h - 0.5) * 0.3), c.ground(p), size, seed + (std::uint32_t)(along * 13));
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
              add_tree(c, p, c.ground(p), H, W, sp, seed + (std::uint32_t)(along * 31));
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
          add_tree(c, p, c.ground(p), H, W, sp, (std::uint32_t)(ix * 73856093) ^ (std::uint32_t)(iy * 19349663));
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 0.75 + 0.85 * hash01(ix, iy, 209);
          double radius = 0.5 * size;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush_inst(c, p, c.ground(p), size, (std::uint32_t)(ix * 83492791) ^ (std::uint32_t)(iy * 297121507));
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
          add_tree(c, p, c.ground(p), H, W, sp, (std::uint32_t)(ix * 73856093) ^ (std::uint32_t)(iy * 19349663) ^ 0x5bd1e995u);
          c.check_clearance(p, radius, "mapped tree");
          cnt.trees_woodland++;
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 1.05 + 1.15 * hash01(ix, iy, 309);
          double radius = 0.5 * size;
          if (blocked(p, s, off, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush_inst(c, p, c.ground(p), size, (std::uint32_t)(ix * 83492791) ^ (std::uint32_t)(iy * 297121507) ^ 0x1b873593u);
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
        double size = 1.20 + 1.00 * hash01((long long)std::floor(along), 13, seed);
        double radius = 0.5 * size;
        if (blocked(p, s, off, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        add_bush_inst(c, p, c.ground(p), size, seed + (std::uint32_t)(along * 7));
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
          add_tree(c, p, c.ground(p), H, W, sp, (std::uint32_t)(key * 2654435761u));
          c.check_clearance(p, radius, "mapped tree");
          cnt.trees_lineside++;
          cnt.trees_placed++;
        } else if (do_bush) {
          double size = 0.85 + 0.95 * h1;
          double radius = 0.5 * size;
          if (blocked(p, ps, poff, radius) || !clear_of_tracks(p, radius)) continue;
          add_bush_inst(c, p, c.ground(p), size, (std::uint32_t)(key * 40503u) + 3u);
          cnt.bushes_lineside++;
        }
      }
    }
  }
  // ---------------------------------------------------------------- fence-line bushes
  // Low scrub grows along field and garden fences, just off the fence line.
  for (const LineFeature& lf : c.data->barriers) {
    if (lf.kind != "barrier:fence") continue;
    if (lf.points.size() < 2) continue;
    std::vector<V2> pts;
    pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      pts.push_back({lp.x, lp.north});
    }
    if (c.has_win) {
      V2 lo, hi;
      poly_bbox(pts, lo, hi);
      if (hi.x < c.win_lo.x || lo.x > c.win_hi.x || hi.y < c.win_lo.y || lo.y > c.win_hi.y) continue;
    }
    const double step = 6.5;
    std::uint32_t seed = (std::uint32_t)(lf.id * 40503u) + 41u;
    double along = 0.0;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      V2 a = pts[i], b = pts[i + 1];
      double L = len(b - a);
      if (L < 1e-6) continue;
      V2 dir = (b - a) / L;
      for (double d = step * 0.5; d < L; d += step) {
        along += step;
        double h1 = hash01ll((long long)std::floor(along * 0.61), seed);
        double h2 = hash01ll((long long)std::floor(along * 0.61), seed + 1u);
        if (h1 > 0.24 * dens) continue;
        V2 side{-dir.y, dir.x};
        if (h2 < 0.5) side = side * -1.0;
        V2 p = a + dir * d + side * (0.55 + 0.55 * h2);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        double size = 0.90 + 1.00 * hash01ll((long long)std::floor(along), seed + 2u);
        double radius = 0.5 * size;
        if (blocked(p, s, off, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        int proto = h2 < 0.6 ? 2 : 0;
        add_bush_inst(c, p, c.ground(p), size, seed + (std::uint32_t)(along * 11), proto);
        cnt.bushes_fence++;
      }
    }
  }

  // ---------------------------------------------------------------- steep embankments
  // Bushes and gorse on the cut and fill slopes beside the line, where the
  // ground has been graded away from the natural hillside.
  {
    const double step = 3.2;
    double es0 = c.s_min, es1 = c.s_max;
    if (c.tile_partition) {
      es0 = std::max(es0, c.tile_s0 - step);
      es1 = std::min(es1, c.tile_s1 + step);
    }
    long long si0 = (long long)std::floor(es0 / step);
    long long si1 = (long long)std::ceil(es1 / step);
    for (long long si = si0; si <= si1; ++si) {
      double s = (double)si * step;
      for (int k = 0; k < 4; ++k) {
        long long key = si * 7 + k * 13;
        double h1 = hash01(key, 1, 601), h2 = hash01(key, 2, 602), h3 = hash01(key, 3, 603);
        if (h3 > 0.35 * dens) continue;
        double side = (k & 1) ? 1.0 : -1.0;
        double lateral = clearance + 1.2 + 8.5 * h1;
        V2 p = c.pos_right(s + h2 * 3.0, side * lateral);
        double ps = 0, poff = 0;
        if (!c.reach(p, 0.0, &ps, &poff)) continue;
        if (!c.owned(ps)) continue;
        double gy = c.ground(p);
        double dy = gy - c.natural(p);
        if (std::fabs(dy) < 0.35 || std::fabs(dy) > 6.0) continue;
        double size = 0.85 + 1.00 * hash01(key, 4, 604);
        double radius = 0.5 * size;
        if (blocked(p, ps, poff, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        int proto = h2 < 0.45 ? 1 : (h2 < 0.75 ? 2 : 0);
        add_bush_inst(c, p, gy, size, (std::uint32_t)(key * 2654435761u) ^ 0x9e3779b9u, proto);
        cnt.bushes_embankment++;
      }
    }
  }

  // ---------------------------------------------------------------- woodland edges
  // A ragged scrub fringe along the edge of each wood, half in and half out.
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "wood") continue;
    std::vector<V2> poly;
    poly.reserve(a.outer.size());
    for (const LatLon& ll : a.outer) {
      LocalPoint lp = c.proj->to_local(ll);
      poly.push_back({lp.x, lp.north});
    }
    if (poly.size() < 3) continue;
    V2 lo, hi;
    poly_bbox(poly, lo, hi);
    if (c.has_win && (hi.x < c.win_lo.x - 4 || lo.x > c.win_hi.x + 4 || hi.y < c.win_lo.y - 4 || lo.y > c.win_hi.y + 4))
      continue;
    const double step = 2.8;
    std::uint32_t seed = (std::uint32_t)(a.id * 40503u) + 73u;
    double along = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
      V2 pa = poly[i], pb = poly[(i + 1) % poly.size()];
      double L = len(pb - pa);
      if (L < 1e-6) continue;
      V2 dir = (pb - pa) / L;
      V2 perp = perp_left(dir);
      for (double d = step * 0.5; d < L; d += step) {
        along += step;
        double h1 = hash01ll((long long)std::floor(along * 0.43), seed);
        double h2 = hash01ll((long long)std::floor(along * 0.43), seed + 1u);
        if (h1 > 0.22 * dens) continue;
        V2 p = pa + dir * d + perp * ((h2 - 0.5) * 3.2);
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        double size = 0.90 + 1.05 * hash01ll((long long)std::floor(along * 0.7), seed + 3u);
        double radius = 0.5 * size;
        if (blocked(p, s, off, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        int proto = h2 < 0.45 ? 2 : (h2 < 0.75 ? 0 : 1);
        add_bush_inst(c, p, c.ground(p), size, seed + (std::uint32_t)(along * 17), proto);
        cnt.bushes_edge++;
      }
    }
  }

  // ---------------------------------------------------------------- waste ground
  // Brownfield, railway land and rough ground: loose scrub and pioneer bushes.
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "waste") continue;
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
    if (c.tile_partition && (a_sc + a_half + 60.0 < c.tile_s0 || a_sc - a_half - 60.0 > c.tile_s1)) continue;
    const double step = 5.0;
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
        V2 p{ix * step + step * (0.2 + 0.6 * hash01(ix, iy, 501)), iy * step + step * (0.2 + 0.6 * hash01(ix, iy, 502))};
        if (!point_in_poly(p, poly)) continue;
        double r = hash01(ix, iy, 503), r2 = hash01(ix, iy, 504);
        if (r2 > 0.32 * dens || r > 0.55) continue;
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        if (!c.owned(s)) continue;
        double size = 0.85 + 1.15 * hash01(ix, iy, 505);
        double radius = 0.5 * size;
        if (blocked(p, s, off, radius * 0.6) || !clear_of_tracks(p, radius * 0.85)) continue;
        int proto = hash01(ix, iy, 506) < 0.5 ? 2 : (hash01(ix, iy, 507) < 0.5 ? 1 : 0);
        add_bush_inst(c, p, c.ground(p), size, (std::uint32_t)(ix * 83492791) ^ (std::uint32_t)(iy * 297121507) ^ 0x7f4a7c15u, proto);
        cnt.bushes_waste++;
      }
  }
  cnt.bushes_placed = cnt.bushes_hedge + cnt.bushes_scrub + cnt.bushes_woodland + cnt.bushes_lineside + cnt.bushes_field +
                      cnt.bushes_embankment + cnt.bushes_fence + cnt.bushes_edge + cnt.bushes_waste;

  // ---------------------------------------------------------------- grass tufts
  // Short alpha-tested grass tufts and clumps: dense just off the ballast
  // shoulder, then spread out in steps on both sides of the line and across
  // open mapped ground out to 220 m. They stay off the rails and ballast (track
  // clearance), platforms, roads, water, buildings and bridge/tunnel spans.
  // The shader cross-fades three levels (detailed near cards, simpler mid
  // cards, one billboard far card) and fades the far level into the ground
  // texture before the mapped placement ends, so no ring is visible.
  auto grass_blocked = [&](V2 p, double s, double off, double radius) -> bool {
    if (c.building_grid.inside(p)) return true;
    if (c.water_grid.inside(p)) return true;
    if (c.water_line_grid.nearest(p) < 0.8 + radius) return true;
    if (c.road_grid.nearest(p) < 0.25 + radius) return true;
    if (c.on_platform(p)) return true;
    if (c.track_dist(p) < clearance + 0.25 + radius) return true;
    for (const RailSpan& sp : c.spans) {
      if (s < sp.s0 - 0.5 || s > sp.s1 + 0.5) continue;
      if (sp.kind == 1) return true;  // inside a tunnel
      if (std::fabs(off) < c.span_half(sp) + 0.5 + radius) return true;  // on or under a bridge deck
    }
    return false;
  };
  {
    const double step = 0.90;
    double gs0 = c.s_min, gs1 = c.s_max;
    if (c.tile_partition) {
      gs0 = std::max(gs0, c.tile_s0 - step);
      gs1 = std::min(gs1, c.tile_s1 + step);
    }
    long long si0 = (long long)std::floor(gs0 / step);
    long long si1 = (long long)std::ceil(gs1 / step);
    // Six lateral rows per side: dense just past the ballast shoulder, then
    // sparser out to about 110 m. Multi-track stretches are wide, so the outer
    // rows carry the grass where the nearest-track clearance leaves a wide gap
    // beside the line.
    for (long long si = si0; si <= si1; ++si) {
      double s = (double)si * step;
      for (int side_i = 0; side_i < 2; ++side_i) {
        double side = side_i == 0 ? 1.0 : -1.0;
        for (int row = 0; row < 6; ++row) {
          long long key = si * 64 + side_i * 32 + row * 2;
          double h1 = hash01(key, 1, 701), h2 = hash01(key, 2, 702), h3 = hash01(key, 3, 703);
          double prob = row == 0 ? 0.94 : (row == 1 ? 0.90 : (row == 2 ? 0.42 : (row == 3 ? 0.20 : (row == 4 ? 0.24 : 0.14))));
          if (h3 >= prob * dens) continue;
          double lat;
          if (row == 0) lat = clearance + 0.40 + 3.6 * h1;
          else if (row == 1) lat = clearance + 3.4 + 5.0 * h1;
          else if (row == 2) lat = clearance + 7.4 + 13.0 * h1;
          else if (row == 3) lat = clearance + 20.4 + 22.0 * h1;
          else if (row == 4) lat = clearance + 42.4 + 32.0 * h1;
          else lat = clearance + 72.4 + 40.0 * h1;
          V2 p = c.pos_right(s + h2 * step, side * lat);
          double ps = 0, poff = 0;
          if (!c.reach(p, 0.0, &ps, &poff) || !c.owned(ps)) continue;
          double hh = 0.32 + 0.32 * hash01(key, 5, 705);
          if (grass_blocked(p, ps, poff, 0.12)) continue;
          int proto = hash01(key, 6, 706) < 0.62 ? 0 : 1;
          add_grass_inst(c, p, c.ground(p), hh, (std::uint32_t)(key * 40503u) + 11u, proto);
          cnt.grass_lineside++;
        }
      }
    }
  }
  // Grass in fields and open green ground near the line. The density steps down
  // with distance: 0..70 m dense, 70..140 m thinner, 140..220 m sparse far cards.
  for (const AreaFeature& a : c.data->areas) {
    if (a.kind != "farmland" && a.kind != "green" && a.kind != "waste") continue;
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
    if (c.tile_partition && (a_sc + a_half + 60.0 < c.tile_s0 || a_sc - a_half - 60.0 > c.tile_s1)) continue;
    const double step = 3.4;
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
        V2 p{ix * step + step * (0.15 + 0.7 * hash01(ix, iy, 801)), iy * step + step * (0.15 + 0.7 * hash01(ix, iy, 802))};
        if (!point_in_poly(p, poly)) continue;
        double s = 0, off = 0;
        if (!c.reach(p, 0.0, &s, &off)) continue;
        double aoff = std::fabs(off);
        if (aoff > 220.0) continue;
        if (!c.owned(s)) continue;
        double r = hash01(ix, iy, 803);
        double p_field = aoff <= 70.0 ? 0.40 : (aoff <= 140.0 ? 0.24 : 0.11);
        if (r > p_field * dens) continue;
        double hh = 0.32 + 0.32 * hash01(ix, iy, 804);
        if (grass_blocked(p, s, off, 0.12)) continue;
        int proto = hash01(ix, iy, 805) < 0.45 ? 0 : 1;
        add_grass_inst(c, p, c.ground(p), hh, (std::uint32_t)(ix * 73856093) ^ (std::uint32_t)(iy * 19349663) ^ 0x51ed270bu, proto);
        cnt.grass_field++;
      }
  }
  cnt.grass_placed = cnt.grass_lineside + cnt.grass_field;
}


}  // namespace sc
}  // namespace ow
