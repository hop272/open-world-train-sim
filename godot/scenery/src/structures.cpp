// Rail bridges (deck slab, parapets, abutments, wing walls, piers) and tunnels
// (dark bore, stone portal headwalls, track inside the bore). Rules follow the
// Rust Open World mode (builder.rs DECK_* / PARAPET_* / BORE_* / PORTAL_*).
#include "scenery_util.hpp"

#include <cmath>
#include <initializer_list>

namespace ow {
namespace sc {
namespace {

const Vec3 UP{0, 1, 0};

struct Frame {
  double s = 0;
  V2 p, t, r;  // point, unit tangent, unit right
  double y = 0;  // rail top
};
Frame frame_at(const Ctx& c, double s) {
  Frame f;
  f.s = s;
  c.frame(s, f.p, f.t, f.r);
  f.y = c.rail_y(s);
  return f;
}
Vec3 bpt(const Frame& f, double lat_right, double above_rail) {
  return W(f.p + f.r * lat_right, f.y + above_rail);
}

// Cross-section outline (Rust bore_outline): foot on the left, arch points from the left
// springing over the apex to the right springing, foot on the right.
const int kBoreN = 11;  // 1 foot + 9 arch points (steps 8) + 1 foot
int bore_outline(double half, double floor_drop, double arch_c, double radius, int steps, double* lat, double* up) {
  int k = 0;
  lat[k] = -half; up[k] = -floor_drop; ++k;
  for (int i = 0; i <= steps; ++i) {
    double a = 3.14159265358979 * (1.0 - (double)i / steps);
    lat[k] = radius * std::cos(a);
    up[k] = arch_c + radius * std::sin(a);
    ++k;
  }
  lat[k] = half; up[k] = -floor_drop; ++k;
  return k;
}

void tunnel_bore(Ctx& c, const RailSpan& sp) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  if (sp.s1 - sp.s0 < 1.0) return;
  int n = std::max(1, (int)std::ceil((sp.s1 - sp.s0) / 3.0));
  std::vector<Frame> rings;
  rings.reserve(n + 1);
  for (int i = 0; i <= n; ++i) rings.push_back(frame_at(c, sp.s0 + (sp.s1 - sp.s0) * i / n));
  double lat[kBoreN], up[kBoreN];
  int nn = bore_outline(scenery_const::kTunnelBoreHalfW, scenery_const::kTunnelFloorDrop, scenery_const::kTunnelArchC,
                        scenery_const::kTunnelArchR, 8, lat, up);
  (void)nn;

  auto strip = [&](const Frame& a, const Frame& b, double l0, double u0, double l1, double u1, Col col) {
    quad2(m, bpt(a, l0, u0), bpt(a, l1, u1), bpt(b, l1, u1), bpt(b, l0, u0), col);
  };
  const Col dark{0.16f, 0.16f, 0.17f};
  const Col lining{0.60f, 0.58f, 0.56f};
  const Col floor_c{0.12f, 0.12f, 0.125f};
  const Col ballast_c{0.34f, 0.32f, 0.30f};
  const Col rail_c{0.44f, 0.44f, 0.46f};
  for (size_t i = 0; i + 1 < rings.size(); ++i) {
    const Frame& a = rings[i];
    const Frame& b = rings[i + 1];
    double s_mid = 0.5 * (a.s + b.s);
    // Streamed tiles: every bore ring pair belongs to the tile that owns its midpoint.
    if (!c.owned(s_mid)) continue;
    bool near_end = (s_mid - sp.s0) <= 4.0 || (sp.s1 - s_mid) <= 4.0;
    Col wall = near_end ? lining : dark;
    // Walls and arch (the inside of the tube).
    for (int k = 0; k + 1 < kBoreN; ++k) strip(a, b, lat[k], up[k], lat[k + 1], up[k + 1], wall);
    // Floor across the feet, under the ballast.
    strip(a, b, -scenery_const::kTunnelBoreHalfW, -scenery_const::kTunnelFloorDrop, scenery_const::kTunnelBoreHalfW,
          -scenery_const::kTunnelFloorDrop, floor_c);
    // Track inside the bore: ballast prism and two rails (the open-air track stops at the portal).
    const double rh = 0.7175;  // half standard gauge (1.435 m)
    strip(a, b, -2.45, -0.67, -1.70, -0.24, ballast_c);
    strip(a, b, -1.70, -0.24, 1.70, -0.24, ballast_c);
    strip(a, b, 1.70, -0.24, 2.45, -0.67, ballast_c);
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      double rl = sgn * rh;
      strip(a, b, rl - 0.037, 0.0, rl + 0.037, 0.0, rail_c);
      strip(a, b, rl - 0.037, 0.0, rl - 0.037, -0.17, rail_c);
      strip(a, b, rl + 0.037, 0.0, rl + 0.037, -0.17, rail_c);
    }
  }
  if (c.owned(0.5 * (sp.s0 + sp.s1))) cnt.tunnels_placed++;
}

// Portal face at a tunnel end (Rust build_portal): a stone headwall ring between the bore
// outline and an outer outline that reaches the hill around the portal, an outer shell
// band and reveal into the hill, and a stone sill. The face stands 0.25 m outside the
// tunnel start so the cut terrain ends behind it and the opening is always clear.
void tunnel_portal(Ctx& c, const RailSpan& sp, bool at_start) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  const double inward = at_start ? 1.0 : -1.0;
  const double s_edge = at_start ? sp.s0 : sp.s1;
  const double s_face = s_edge - inward * 0.25;
  // Streamed tiles: the portal belongs to the tile that owns its face plane.
  if (!c.owned(s_face)) return;
  const double thick = 0.8;
  Frame ff = frame_at(c, s_face);
  // The outer headwall must reach the hill face around the portal: take the highest
  // ground near the face and keep the arch above it.
  const double outer_half = 5.0, outer_r = 5.0, outer_foot = 2.0;
  double hill_top = ff.y + scenery_const::kTunnelArchApex + 0.25;
  for (double ds : {0.0, 1.5, 3.5}) {
    Frame fs = frame_at(c, s_face + inward * ds);
    for (double lt : {-12.0, -8.0, -5.5, 0.0, 5.5, 8.0, 12.0}) {
      V2 q = fs.p + fs.r * lt;
      hill_top = std::max(hill_top, c.ground(q) + 0.25);
    }
  }
  const double min_outer_c = scenery_const::kTunnelArchC - (outer_r - scenery_const::kTunnelArchR - 0.3);
  const double outer_c = std::max((hill_top - ff.y) - outer_r, min_outer_c);
  double ilat[kBoreN], iup[kBoreN], olat[kBoreN], oup[kBoreN];
  bore_outline(scenery_const::kTunnelBoreHalfW, scenery_const::kTunnelFloorDrop, scenery_const::kTunnelArchC,
               scenery_const::kTunnelArchR, 8, ilat, iup);
  bore_outline(outer_half, outer_foot, outer_c, outer_r, 8, olat, oup);
  auto wp = [&](double lat_r, double above, double off) {
    return W(ff.p + ff.r * lat_r + ff.t * off, ff.y + above);
  };
  double var = 0.94 + 0.10 * hash01((long long)std::floor(s_face * 0.7), at_start ? 3 : 4, 271);
  const Col face_c = mul(Col{0.98f, 0.96f, 0.92f}, var);
  const Col shell_c = mul(Col{0.86f, 0.84f, 0.80f}, var);
  const Col soffit{0.32f, 0.31f, 0.30f};
  for (int j = 0; j + 1 < kBoreN; ++j) {
    double ix0 = ilat[j], iy0 = iup[j], ix1 = ilat[j + 1], iy1 = iup[j + 1];
    double ox0 = olat[j], oy0 = oup[j], ox1 = olat[j + 1], oy1 = oup[j + 1];
    // Headwall face around the opening.
    quad2(m, wp(ix0, iy0, 0.0), wp(ix1, iy1, 0.0), wp(ox1, oy1, 0.0), wp(ox0, oy0, 0.0), face_c);
    // Outer shell band into the hill.
    quad2(m, wp(ox0, oy0, 0.0), wp(ox1, oy1, 0.0), wp(ox1, oy1, inward * thick), wp(ox0, oy0, inward * thick), shell_c);
    // Reveal of the opening (the dark edge inside the portal).
    quad2(m, wp(ix0, iy0, 0.0), wp(ix1, iy1, 0.0), wp(ix1, iy1, inward * thick), wp(ix0, iy0, inward * thick), soffit);
  }
  // Sill under the opening: a stone threshold from the face into the bore.
  const double fd = -scenery_const::kTunnelFloorDrop;
  quad2(m, wp(-scenery_const::kTunnelBoreHalfW, fd, 0.0), wp(scenery_const::kTunnelBoreHalfW, fd, 0.0),
        wp(scenery_const::kTunnelBoreHalfW, fd, inward * thick), wp(-scenery_const::kTunnelBoreHalfW, fd, inward * thick), soffit);
  cnt.tunnel_portals++;
}

void rail_bridge(Ctx& c, const RailSpan& sp) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  const double slen = sp.s1 - sp.s0;
  if (slen < 2.0) return;
  const double dh = scenery_const::kDeckHalfW;        // 3.65
  const double drop = scenery_const::kDeckTopDrop;    // 0.72
  const double thick = scenery_const::kDeckThick;     // 0.9
  const double pt = 0.34, ph = 1.05, cope = 0.12, cope_ov = 0.045;
  const int n = std::max(1, (int)std::ceil(slen / 4.0));
  std::vector<Frame> rings;
  rings.reserve(n + 1);
  for (int i = 0; i <= n; ++i) rings.push_back(frame_at(c, sp.s0 + slen * i / n));

  Col deck_c{0.70f, 0.69f, 0.66f};
  Col deck_soffit{0.56f, 0.55f, 0.52f};
  Col par_c{0.78f, 0.76f, 0.72f};
  Col cope_c{0.84f, 0.82f, 0.78f};
  Col abut_c{0.68f, 0.67f, 0.63f};
  Col pier_c{0.66f, 0.64f, 0.61f};

  for (size_t i = 0; i + 1 < rings.size(); ++i) {
    const Frame& a = rings[i];
    const Frame& b = rings[i + 1];
    // Streamed tiles: every deck ring pair belongs to the tile that owns its midpoint.
    if (!c.owned(0.5 * (a.s + b.s))) continue;
    // Deck slab: soffit, top, and both edges.
    quad2(m, bpt(a, -dh, -drop - thick), bpt(a, dh, -drop - thick), bpt(b, dh, -drop - thick), bpt(b, -dh, -drop - thick), deck_soffit);
    quad2(m, bpt(a, -dh, -drop), bpt(a, dh, -drop), bpt(b, dh, -drop), bpt(b, -dh, -drop), deck_c);
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      double u = sgn * dh;
      quad2(m, bpt(a, u, -drop - thick), bpt(b, u, -drop - thick), bpt(b, u, -drop), bpt(a, u, -drop), deck_soffit);
      // Parapet: outer face, inner face, top, and the coping overhang.
      double ui = sgn * dh, uo = sgn * (dh + pt);
      double y0 = -drop, y1 = -drop + ph;
      quad2(m, bpt(a, uo, y0), bpt(b, uo, y0), bpt(b, uo, y1), bpt(a, uo, y1), par_c);
      quad2(m, bpt(a, ui, y0), bpt(b, ui, y0), bpt(b, ui, y1), bpt(a, ui, y1), par_c);
      quad2(m, bpt(a, ui, y1), bpt(b, ui, y1), bpt(b, uo, y1), bpt(a, uo, y1), mul(par_c, 0.9));
      // Coping.
      double ci = sgn * (dh - cope_ov), co = sgn * (dh + pt + cope_ov);
      quad2(m, bpt(a, ci, y1), bpt(b, ci, y1), bpt(b, ci, y1 + cope), bpt(a, ci, y1 + cope), cope_c);
      quad2(m, bpt(a, co, y1), bpt(b, co, y1), bpt(b, co, y1 + cope), bpt(a, co, y1 + cope), cope_c);
      quad2(m, bpt(a, ci, y1 + cope), bpt(b, ci, y1 + cope), bpt(b, co, y1 + cope), bpt(a, co, y1 + cope), cope_c);
    }
  }
  // End faces of the deck slab and parapets (mostly closed by the abutments).
  for (int e = 0; e < 2; ++e) {
    const Frame& f = rings[e == 0 ? 0 : rings.size() - 1];
    if (!c.owned(f.s)) continue;
    quad2(m, bpt(f, -dh, -drop - thick), bpt(f, dh, -drop - thick), bpt(f, dh, -drop), bpt(f, -dh, -drop), deck_soffit);
  }

  // Abutments with wing walls at both ends.
  for (int e = 0; e < 2; ++e) {
    double inward = e == 0 ? 1.0 : -1.0;
    double s_edge = e == 0 ? sp.s0 : sp.s1;
    double s_c = s_edge + inward * 0.75;
    if (!c.owned(s_c)) continue;
    Frame f = frame_at(c, s_c);
    double hw = dh + pt + 0.12;
    double half_len = 0.85;
    // Lowest ground over the abutment footprint.
    double gl = 1e30;
    for (int ia = -1; ia <= 1; ia += 2)
      for (int ib = -1; ib <= 1; ib += 2) {
        V2 q = f.p + f.t * (ia * half_len) + f.r * (ib * hw);
        gl = std::min(gl, c.ground(q));
      }
    double top = f.y - drop - thick + 0.05;
    double bot = std::min(gl, f.y - drop - thick) - 1.5;
    if (top > bot + 0.5) {
      box(m, W(f.p, 0.5 * (top + bot)), Wdir(f.r), UP, Wdir(f.t), hw, 0.5 * (top - bot), half_len, abut_c);
      cnt.bridge_abutments++;
    }
    // Wing walls running 4.8 m outward along the line from the abutment corners.
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      if (!c.owned(s_edge - inward * 2.4)) continue;  // whole wall in the owner tile
      double lat = sgn * (hw - 0.22);
      double s0 = s_edge, s1 = s_edge - inward * 4.8;  // outward
      V2 pa = c.pos_right(s0, lat), pb = c.pos_right(s1, lat);
      Frame fa = frame_at(c, s0), fbm = frame_at(c, s1);
      double gmin = std::min(c.ground(pa), c.ground(pb));
      double wtop = std::max(fa.y, fbm.y) - drop - 0.15;
      double wbot = gmin - 1.0;
      if (wtop > wbot + 0.3) {
        V2 dir = norm(pb - pa);
        box(m, W((pa + pb) * 0.5, 0.5 * (wtop + wbot)), Wdir(perp_left(dir)), UP, Wdir(dir), 0.23, 0.5 * (wtop - wbot),
            0.5 * len(pb - pa), abut_c);
      }
    }
  }

  // Piers.
  double max_h = 0;
  for (const Frame& f : rings) {
    max_h = std::max(max_h, f.y - c.ground(f.p));
  }
  double target = max_h > 18.0 ? 26.0 : 18.0;
  int np = std::max(1, (int)std::lround(slen / target));
  for (int k = 0; k < np; ++k) {
    double s = sp.s0 + slen * (k + 0.5) / np;
    if (!c.owned(s)) continue;
    Frame f = frame_at(c, s);
    double gl = 1e30;
    for (int ia = -1; ia <= 1; ia += 2)
      for (int ib = -1; ib <= 1; ib += 2) {
        V2 q = f.p + f.t * (ia * 0.9) + f.r * (ib * 3.2);
        gl = std::min(gl, c.ground(q));
      }
    gl = std::min(gl, c.ground(f.p));
    double under = f.y - drop - thick;
    if (under - gl < 0.7) continue;
    double top = under + 0.02;
    double bot = gl - 1.5;
    // Stem and cap.
    box(m, W(f.p, 0.5 * (top - 0.7 + bot)), Wdir(f.r), UP, Wdir(f.t), 2.9, 0.5 * (top - 0.7 - bot), 0.85, pier_c);
    box(m, W(f.p, top - 0.35), Wdir(f.r), UP, Wdir(f.t), 3.5, 0.35, 1.25, mul(pier_c, 1.04));
    cnt.bridge_piers++;
  }
  if (c.owned(0.5 * (sp.s0 + sp.s1))) cnt.bridges_placed++;
}

}  // namespace

void build_structures(Ctx& c) {
  for (const RailSpan& sp : c.bridges) rail_bridge(c, sp);
  for (const RailSpan& sp : c.tunnels) {
    tunnel_bore(c, sp);
    tunnel_portal(c, sp, true);
    tunnel_portal(c, sp, false);
  }
}

}  // namespace sc
}  // namespace ow
