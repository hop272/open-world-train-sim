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

// Bore cross-section profile (lateral right, above rail top).
const int kBoreN = 14;
void bore_profile(double* lat, double* up) {
  const double hw = scenery_const::kTunnelBoreHalfW;  // 3.2
  const double c = 3.7;                               // arch springing above rail top
  const double fl = -scenery_const::kTunnelFloorDrop;
  int k = 0;
  lat[k] = -hw; up[k] = fl; ++k;
  lat[k] = -hw; up[k] = c; ++k;
  for (int i = 0; i <= 10; ++i) {
    double a = 3.14159265358979 * (1.0 - i / 10.0);
    lat[k] = hw * std::cos(a);
    up[k] = c + hw * std::sin(a);
    ++k;
  }
  lat[k] = hw; up[k] = fl; ++k;
  (void)k;
}

// Portal outline helpers: outer and inner profiles at angle parameter.
// Inner opening: bore walls at +-3.2 up to 3.7, semicircle radius 3.2 to apex 6.9,
// down to the foot at -2.0. Outer: walls at +-5.0 up to 3.7, semicircle radius 5.0.
const double kFoot = -2.0;

void tunnel_bore(Ctx& c, const RailSpan& sp) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  if (sp.s1 - sp.s0 < 1.0) return;
  int n = std::max(1, (int)std::ceil((sp.s1 - sp.s0) / 4.0));
  std::vector<Frame> rings;
  rings.reserve(n + 1);
  for (int i = 0; i <= n; ++i) rings.push_back(frame_at(c, sp.s0 + (sp.s1 - sp.s0) * i / n));
  double lat[kBoreN], up[kBoreN];
  bore_profile(lat, up);

  auto strip = [&](const Frame& a, const Frame& b, double l0, double u0, double l1, double u1, Col col) {
    quad2(m, bpt(a, l0, u0), bpt(a, l1, u1), bpt(b, l1, u1), bpt(b, l0, u0), col);
  };
  const Col dark{0.13f, 0.13f, 0.14f};
  const Col lining{0.42f, 0.41f, 0.39f};
  const Col floor_c{0.10f, 0.10f, 0.11f};
  const Col ballast_c{0.34f, 0.32f, 0.30f};
  const Col rail_c{0.44f, 0.44f, 0.46f};
  for (size_t i = 0; i + 1 < rings.size(); ++i) {
    const Frame& a = rings[i];
    const Frame& b = rings[i + 1];
    double s_mid = 0.5 * (a.s + b.s);
    double near_end = std::min(s_mid - sp.s0, sp.s1 - s_mid);
    Col wall = near_end < 4.0 ? lining : dark;
    // Walls and arch (inward faces of the tube).
    for (int k = 0; k + 1 < kBoreN; ++k) strip(a, b, lat[k], up[k], lat[k + 1], up[k + 1], wall);
    // Floor of the bore.
    strip(a, b, -3.2, -1.25, 3.2, -1.25, floor_c);
    // Ballast prism inside the bore.
    const double rh = 0.7175;  // half standard gauge (1.435 m)
    strip(a, b, -2.45, -0.67, -1.70, -0.24, ballast_c);
    strip(a, b, -1.70, -0.24, 1.70, -0.24, ballast_c);
    strip(a, b, 1.70, -0.24, 2.45, -0.67, ballast_c);
    // Two rails.
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      double rl = sgn * rh;
      strip(a, b, rl - 0.037, 0.0, rl + 0.037, 0.0, rail_c);
      strip(a, b, rl - 0.037, 0.0, rl - 0.037, -0.17, rail_c);
      strip(a, b, rl + 0.037, 0.0, rl + 0.037, -0.17, rail_c);
    }
  }
  cnt.tunnels_placed++;
}

void tunnel_portal(Ctx& c, const RailSpan& sp, bool at_start) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  const double inward = at_start ? 1.0 : -1.0;  // direction into the tunnel
  const double s_edge = at_start ? sp.s0 : sp.s1;
  const double s_face = s_edge - inward * 0.25;  // face 0.25 m outside the tunnel start
  const double s_back = s_face + inward * 0.8;   // 0.8 m thick headwall
  Frame ff = frame_at(c, s_face);
  Frame fb = frame_at(c, s_back);
  // Stone colours.
  Col face_c{0.74f, 0.72f, 0.68f};
  Col dark_face{0.64f, 0.62f, 0.58f};
  Col shell_c{0.58f, 0.56f, 0.53f};
  Col soffit{0.24f, 0.23f, 0.22f};
  // Random stone variation per block side.
  double var = 0.94 + 0.12 * hash01((long long)std::floor(s_face * 0.7), at_start ? 3 : 4, 271);
  Col fc = mul(face_c, var);
  Col fcd = mul(dark_face, var);

  // Front ring between two lateral/vertical profiles (outer minus inner via quads).
  // 1. Side piers: |u| from 3.2 to 5.0, from -2.0 to 3.7.
  for (int sgn = -1; sgn <= 1; sgn += 2) {
    double u0 = sgn * 3.2, u1 = sgn * 5.0;
    quad2(m, bpt(ff, u0, kFoot), bpt(ff, u1, kFoot), bpt(ff, u1, 3.7), bpt(ff, u0, 3.7), fc);
    // Outer side wall of the headwall block.
    quad2(m, bpt(ff, u1, kFoot), bpt(fb, u1, kFoot), bpt(fb, u1, 3.7), bpt(ff, u1, 3.7), shell_c);
    // Reveal (the jamb facing into the mouth).
    quad2(m, bpt(ff, u0, kFoot), bpt(fb, u0, kFoot), bpt(fb, u0, 3.7), bpt(ff, u0, 3.7), soffit);
    // Top of the pier block is covered by the arch ring; no cap needed.
  }
  // 2. Arch ring and extrados/intrados.
  const int N = 10;
  const double spr = 3.7;
  for (int i = 0; i < N; ++i) {
    double a0 = 3.14159265358979 * (1.0 - (double)i / N), a1 = 3.14159265358979 * (1.0 - (double)(i + 1) / N);
    double in0x = 3.2 * std::cos(a0), in0y = spr + 3.2 * std::sin(a0);
    double in1x = 3.2 * std::cos(a1), in1y = spr + 3.2 * std::sin(a1);
    double out0x = 5.0 * std::cos(a0), out0y = spr + 5.0 * std::sin(a0);
    double out1x = 5.0 * std::cos(a1), out1y = spr + 5.0 * std::sin(a1);
    Col stone = (i % 2 == 0) ? fc : fcd;
    // Face voussoirs (between inner and outer arch).
    quad2(m, bpt(ff, out0x, out0y), bpt(ff, in0x, in0y), bpt(ff, in1x, in1y), bpt(ff, out1x, out1y), stone);
    // Intrados (soffit) of the arch.
    quad2(m, bpt(ff, in0x, in0y), bpt(fb, in0x, in0y), bpt(fb, in1x, in1y), bpt(ff, in1x, in1y), soffit);
    // Extrados (outer shell of the headwall above the arch).
    quad2(m, bpt(ff, out0x, out0y), bpt(fb, out0x, out0y), bpt(fb, out1x, out1y), bpt(ff, out1x, out1y), shell_c);
  }
  // 3. Back ring face (visible from inside the mouth only as the bore lining).
  //    Not needed: the bore lining walls start at s_edge behind the portal back.
  // 4. Plinth course along the foot (darker stone strip at the base of the face).
  for (int sgn = -1; sgn <= 1; sgn += 2) {
    double u0 = sgn * 3.2, u1 = sgn * 5.06;
    quad2(m, bpt(ff, u0, kFoot - 0.35), bpt(ff, u1, kFoot - 0.35), bpt(ff, u1, kFoot + 0.15), bpt(ff, u0, kFoot + 0.15), fcd);
  }
  // 5. Coping slab on top of the headwall (a slight cap that reads as stone coping).
  //    The extrados apex is at rail + 8.7; a small cap box along it.
  Vec3 cap_c = W(ff.p + ff.r * 0.0, ff.y + 3.7 + 5.0 + 0.08);
  box(m, cap_c, Wdir(ff.r), UP, Wdir(ff.t), 5.1, 0.12, 0.46, mul(fc, 1.05));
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
    quad2(m, bpt(f, -dh, -drop - thick), bpt(f, dh, -drop - thick), bpt(f, dh, -drop), bpt(f, -dh, -drop), deck_soffit);
  }

  // Abutments with wing walls at both ends.
  for (int e = 0; e < 2; ++e) {
    double inward = e == 0 ? 1.0 : -1.0;
    double s_edge = e == 0 ? sp.s0 : sp.s1;
    double s_c = s_edge + inward * 0.75;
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
  cnt.bridges_placed++;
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
