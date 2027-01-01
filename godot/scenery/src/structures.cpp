// Rail bridges (deck slab, parapets, abutments, wing walls, piers) and tunnels
// (dark bore, stone portal headwalls, track inside the bore). Rules follow the
// Rust Open World mode (builder.rs DECK_* / PARAPET_* / BORE_* / PORTAL_*).
#include "scenery_util.hpp"

#include <cctype>
#include <chrono>
#include <cmath>
#include <initializer_list>

namespace ow {
namespace sc {
namespace {

const Vec3 UP{0, 1, 0};

std::string lower_str(std::string s) {
  for (char& ch : s) ch = (char)std::tolower((unsigned char)ch);
  return s;
}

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

// Distinct track centre offsets that run through a tunnel, in the frame of the
// driven line (+ = right of travel in this file's bpt convention; c.line offset
// sign is + = left, so we negate it for geometry). Always includes the driven
// line itself.
std::vector<double> tunnel_track_offsets(const Ctx& c, const RailSpan& sp) {
  const double span_len = sp.s1 - sp.s0;
  std::vector<double> cands;
  cands.push_back(0.0);
  for (size_t ti = 0; ti < c.tracks.size(); ++ti) {
    const std::vector<V2>& tr = c.tracks[ti];
    if (tr.size() < 2) continue;
    const std::vector<double>& ty = ti < c.track_y.size() ? c.track_y[ti] : std::vector<double>();
    std::vector<double> os;
    double s_lo = 1e30, s_hi = -1e30;
    for (size_t k = 0; k + 1 < tr.size(); ++k) {
      double L = len(tr[k + 1] - tr[k]);
      int ns = std::max(1, (int)std::ceil(L / 3.0));
      for (int q = 0; q <= ns; ++q) {
        V2 p = tr[k] + (tr[k + 1] - tr[k]) * ((double)q / ns);
        DrivenLine::Hit h = c.line->project(LocalPoint{p.x, p.y});
        if (h.s < sp.s0 + 0.5 || h.s > sp.s1 - 0.5) continue;
        if (std::fabs(h.offset) > 12.0) continue;
        double y = 0.0;
        if (ty.size() == tr.size())
          y = ty[k] + (ty[k + 1] - ty[k]) * ((double)q / ns);
        else
          y = c.rail_y(clampd(h.s, 0.0, c.line->length()));
        if (std::fabs(y - c.rail_y(clampd(h.s, 0.0, c.line->length()))) > 1.6) continue;
        os.push_back(-h.offset);  // right-positive for bpt
        s_lo = std::min(s_lo, h.s);
        s_hi = std::max(s_hi, h.s);
      }
    }
    if (os.size() < 2) continue;
    if (s_hi - s_lo < std::min(span_len * 0.5, 16.0)) continue;
    std::sort(os.begin(), os.end());
    cands.push_back(os[os.size() / 2]);
  }
  std::sort(cands.begin(), cands.end());
  std::vector<double> out;
  double last = -1e9;
  double lim = scenery_const::tunnelHalf(sp.half_w) - 0.85;
  for (double o : cands) {
    o = clampd(o, -lim, lim);
    if (o - last > 0.75) {
      out.push_back(o);
      last = o;
    }
  }
  if (out.empty()) out.push_back(0.0);
  return out;
}

void tunnel_bore(Ctx& c, const RailSpan& sp) {
  Mesh& m = c.sc->tunnel_mesh;
  SceneryCounts& cnt = c.sc->counts;
  if (sp.s1 - sp.s0 < 1.0) return;
  const double half = scenery_const::tunnelHalf(sp.half_w);
  const double arch_r = scenery_const::tunnelArchRadius(sp.half_w);
  const double floor_drop = scenery_const::kTunnelFloorDrop;
  const double arch_c = scenery_const::kTunnelArchC;
  double lat[kBoreN], up[kBoreN];
  int nn = bore_outline(half, floor_drop, arch_c, arch_r, 8, lat, up);
  (void)nn;

  auto strip = [&](const Frame& a, const Frame& b, double l0, double u0, double l1, double u1, Col col) {
    quad2(m, bpt(a, l0, u0), bpt(a, l1, u1), bpt(b, l1, u1), bpt(b, l0, u0), col);
  };
  const Col wall_c{0.105f, 0.11f, 0.12f};
  const Col roof_c{0.075f, 0.08f, 0.09f};
  const Col end_c{0.15f, 0.15f, 0.16f};
  const Col floor_c{0.042f, 0.045f, 0.05f};
  const Col ballast_c{0.135f, 0.128f, 0.12f};
  const Col rail_c{0.23f, 0.235f, 0.25f};
  const Col slp_c{0.075f, 0.07f, 0.065f};

  // Lining tube: dark unshaded surface from just behind the portal reveal to the
  // far reveal, so sun and ambient light never brighten the inside.
  const double lin_s0 = sp.s0 + 0.55;
  const double lin_s1 = sp.s1 - 0.55;
  if (lin_s1 - lin_s0 > 0.2) {
    int n = std::max(1, (int)std::ceil((lin_s1 - lin_s0) / 3.0));
    std::vector<Frame> rings;
    rings.reserve(n + 1);
    for (int i = 0; i <= n; ++i) rings.push_back(frame_at(c, lin_s0 + (lin_s1 - lin_s0) * i / n));
    for (size_t i = 0; i + 1 < rings.size(); ++i) {
      const Frame& a = rings[i];
      const Frame& b = rings[i + 1];
      double s_mid = 0.5 * (a.s + b.s);
      if (!c.owned(s_mid)) continue;
      bool near_end = (s_mid - sp.s0) <= 5.0 || (sp.s1 - s_mid) <= 5.0;
      for (int k = 0; k + 1 < kBoreN; ++k) {
        double um = 0.5 * (up[k] + up[k + 1]);
        Col col = um < 1.8 ? wall_c : roof_c;
        if (near_end) col = mixc(col, end_c, 0.45);
        strip(a, b, lat[k], up[k], lat[k + 1], up[k + 1], col);
      }
      // Floor across the feet, under the ballast.
      strip(a, b, -half, -floor_drop, half, -floor_drop, floor_c);
    }
  }

  // Track inside the bore: floor, continuous ballast bed, sleepers and rails for
  // every track that runs through the tunnel.
  {
    int n = std::max(1, (int)std::ceil((sp.s1 - sp.s0) / 3.0));
    std::vector<Frame> rings;
    rings.reserve(n + 1);
    for (int i = 0; i <= n; ++i) rings.push_back(frame_at(c, sp.s0 + (sp.s1 - sp.s0) * i / n));
    std::vector<double> offs = tunnel_track_offsets(c, sp);
    double left = offs.front() - 2.45, right = offs.back() + 2.45;
    left = std::max(left, -half + 0.15);
    right = std::min(right, half - 0.15);
    for (size_t i = 0; i + 1 < rings.size(); ++i) {
      const Frame& a = rings[i];
      const Frame& b = rings[i + 1];
      double s_mid = 0.5 * (a.s + b.s);
      if (!c.owned(s_mid)) continue;
      // Floor across the whole bore width, under the track.
      strip(a, b, -half, -floor_drop, half, -floor_drop, floor_c);
      // Ballast bed from wall side to wall side, top at the sleeper seat.
      strip(a, b, left, -floor_drop, left, -0.24, ballast_c);
      strip(a, b, left, -0.24, right, -0.24, ballast_c);
      strip(a, b, right, -0.24, right, -floor_drop, ballast_c);
      // Rails, one pair per track centre.
      const double rh = 0.7175;  // half standard gauge (1.435 m)
      for (double off : offs) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
          double rl = off + sgn * rh;
          strip(a, b, rl - 0.037, 0.0, rl + 0.037, 0.0, rail_c);
          strip(a, b, rl - 0.037, 0.0, rl - 0.037, -0.17, rail_c);
          strip(a, b, rl + 0.037, 0.0, rl + 0.037, -0.17, rail_c);
        }
      }
    }
    // Sleepers: dark boxes every 0.65 m, owned by the tile that holds their centre.
    for (double s = sp.s0 + 0.35; s < sp.s1 - 0.2; s += 0.65) {
      if (!c.owned(s)) continue;
      Frame f = frame_at(c, s);
      Vec3 u = Wdir(f.r), w = Wdir(f.t);
      for (double off : offs) {
        Vec3 cen = W(f.p + f.r * off, f.y - 0.25);
        box(m, cen, u, UP, w, 1.25, 0.08, 0.12, slp_c);
      }
    }
  }
  if (c.owned(0.5 * (sp.s0 + sp.s1))) cnt.tunnels_placed++;
}

// Portal face at a tunnel end: a stone headwall ring between the bore outline
// and an outer outline that reaches the hill around the portal, a projecting
// stone arch ring with a keystone, a projecting coping course around the outer
// headwall edge, outer shell and reveal bands into the hill, a stone sill, and
// splayed wing walls with coping along the cutting each side. The face stands
// 0.25 m outside the tunnel start so the cut terrain ends behind it and the
// opening is always clear.
void tunnel_portal(Ctx& c, const RailSpan& sp, bool at_start) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  const double inward = at_start ? 1.0 : -1.0;
  const double s_edge = at_start ? sp.s0 : sp.s1;
  const double s_face = s_edge - inward * 0.25;
  // Streamed tiles: the portal belongs to the tile that owns its face plane.
  if (!c.owned(s_face)) return;
  const double half = scenery_const::tunnelHalf(sp.half_w);
  const double arch_r = scenery_const::tunnelArchRadius(sp.half_w);
  const double arch_c = scenery_const::kTunnelArchC;
  const double thick = 0.8;
  Frame ff = frame_at(c, s_face);
  // The outer headwall must reach the hill face around the portal: take the highest
  // ground near the face and keep the arch above it.
  const double outer_half = scenery_const::tunnelPortalOuterHalf(sp.half_w);
  const double outer_r = outer_half, outer_foot = 2.0;
  double hill_top = ff.y + scenery_const::tunnelArchApex(sp.half_w) + 0.25;
  for (double ds : {0.0, 1.5, 3.5}) {
    Frame fs = frame_at(c, s_face + inward * ds);
    for (double lt : {-outer_half - 6.0, -outer_half - 2.5, -outer_half, 0.0, outer_half, outer_half + 2.5, outer_half + 6.0}) {
      V2 q = fs.p + fs.r * lt;
      hill_top = std::max(hill_top, c.ground(q) + 0.25);
    }
  }
  const double min_outer_c = arch_c - (outer_r - arch_r - 0.3);
  const double outer_c = std::max((hill_top - ff.y) - outer_r, min_outer_c);
  double ilat[kBoreN], iup[kBoreN], olat[kBoreN], oup[kBoreN];
  bore_outline(half, scenery_const::kTunnelFloorDrop, arch_c, arch_r, 8, ilat, iup);
  bore_outline(outer_half, outer_foot, outer_c, outer_r, 8, olat, oup);
  auto wp = [&](double lat_r, double above, double off) {
    return W(ff.p + ff.r * lat_r + ff.t * off, ff.y + above);
  };
  double var = 0.94 + 0.10 * hash01((long long)std::floor(s_face * 0.7), at_start ? 3 : 4, 271);
  const Col face_c = mul(Col{0.98f, 0.96f, 0.92f}, var);
  const Col shell_c = mul(Col{0.86f, 0.84f, 0.80f}, var);
  const Col ring_c = mul(Col{1.03f, 0.99f, 0.92f}, var);
  const Col ring_dark = mul(Col{0.90f, 0.87f, 0.80f}, var);
  const Col cope_c = mul(Col{1.06f, 1.02f, 0.94f}, var);
  const Col cope_dark = mul(Col{0.88f, 0.85f, 0.78f}, var);
  const Col soffit{0.32f, 0.31f, 0.30f};
  // Headwall face, outer shell band into the hill and reveal of the opening.
  for (int j = 0; j + 1 < kBoreN; ++j) {
    double ix0 = ilat[j], iy0 = iup[j], ix1 = ilat[j + 1], iy1 = iup[j + 1];
    double ox0 = olat[j], oy0 = oup[j], ox1 = olat[j + 1], oy1 = oup[j + 1];
    // Headwall face around the opening, in alternating stone courses.
    Col fc = mul(face_c, (j % 2) ? 0.985 : 1.0);
    quad2(m, wp(ix0, iy0, 0.0), wp(ix1, iy1, 0.0), wp(ox1, oy1, 0.0), wp(ox0, oy0, 0.0), fc);
    // Outer shell band into the hill.
    quad2(m, wp(ox0, oy0, 0.0), wp(ox1, oy1, 0.0), wp(ox1, oy1, inward * thick), wp(ox0, oy0, inward * thick), shell_c);
    // Reveal of the opening (the dark edge inside the portal).
    quad2(m, wp(ix0, iy0, 0.0), wp(ix1, iy1, 0.0), wp(ix1, iy1, inward * thick), wp(ix0, iy0, inward * thick), soffit);
  }
  // Projecting stone arch ring around the mouth (voussoir band) and its returns.
  {
    const double rt = 0.44;
    const double proj = -inward * 0.12;
    double rlat[kBoreN], rup[kBoreN];
    bore_outline(half + rt, scenery_const::kTunnelFloorDrop, arch_c, arch_r + rt, 8, rlat, rup);
    for (int j = 0; j + 1 < kBoreN; ++j) {
      Col rc = mul(ring_c, 0.94 + 0.10 * hash01((long long)j, at_start ? 5 : 6, 277));
      quad2(m, wp(ilat[j], iup[j], proj), wp(ilat[j + 1], iup[j + 1], proj), wp(rlat[j + 1], rup[j + 1], proj),
            wp(rlat[j], rup[j], proj), rc);
      // outer return back to the headwall face
      quad2(m, wp(rlat[j], rup[j], proj), wp(rlat[j + 1], rup[j + 1], proj), wp(rlat[j + 1], rup[j + 1], 0.0),
            wp(rlat[j], rup[j], 0.0), ring_dark);
      // inner return into the mouth
      quad2(m, wp(ilat[j], iup[j], proj), wp(ilat[j + 1], iup[j + 1], proj), wp(ilat[j + 1], iup[j + 1], 0.0),
            wp(ilat[j], iup[j], 0.0), ring_dark);
    }
    // Keystone at the crown of the arch.
    Vec3 kc = wp(0.0, arch_c + arch_r + rt * 0.5 - 0.02, -inward * 0.11);
    box(m, kc, Wdir(ff.r), UP, Wdir(ff.t), 0.34, 0.45, 0.16, mul(ring_c, 1.04));
  }
  // Coping course around the outer edge of the headwall: a projecting stone hood.
  {
    const double ct = 0.34;
    const double proj = -inward * 0.17;
    double clat[kBoreN], cup[kBoreN];
    bore_outline(outer_half + ct, outer_foot, outer_c, outer_r + ct, 8, clat, cup);
    for (int j = 0; j + 1 < kBoreN; ++j) {
      Col cc = mul(cope_c, (j % 2) ? 0.97 : 1.0);
      quad2(m, wp(olat[j], oup[j], proj), wp(olat[j + 1], oup[j + 1], proj), wp(clat[j + 1], cup[j + 1], proj),
            wp(clat[j], cup[j], proj), cc);
      // outer return to the face
      quad2(m, wp(clat[j], cup[j], proj), wp(clat[j + 1], cup[j + 1], proj), wp(clat[j + 1], cup[j + 1], 0.0),
            wp(clat[j], cup[j], 0.0), cope_dark);
    }
  }
  // Wing walls each side: splayed retaining walls following the cutting out from
  // the headwall, with a projecting coping course on top.
  {
    const int NW = 4;
    const double th = 0.24;
    const double top0 = ff.y + arch_c + 0.35;
    for (int side = -1; side <= 1; side += 2) {
      std::vector<V2> q(NW + 1);
      std::vector<double> top(NW + 1), bot(NW + 1);
      for (int k = 0; k <= NW; ++k) {
        double u = (double)k / (double)NW;
        double latk = (double)side * (outer_half - 0.30 + 3.0 * u);
        q[k] = ff.p + ff.r * latk + ff.t * (-inward * 6.0 * u);
        double g = c.ground(q[k]);
        double tline = top0 + ((ff.y + 0.65) - top0) * std::pow(u, 1.15);
        top[k] = std::max(g + 0.45, tline);
        bot[k] = std::min(g, top[k] - 0.6) - 0.9;
        if (k == 0) bot[k] = std::min(bot[k], ff.y - outer_foot + 0.1);
      }
      Col wc = mul(Col{0.93f, 0.89f, 0.82f}, var);
      for (int k = 0; k < NW; ++k) {
        V2 d = norm(q[k + 1] - q[k]);
        V2 nr = perp_right(d);
        V2 r0 = q[k] + nr * th, l0 = q[k] - nr * th;
        V2 r1 = q[k + 1] + nr * th, l1 = q[k + 1] - nr * th;
        Col wc0 = mul(wc, 0.94 + 0.10 * hash01((long long)k, side > 0 ? 7 : 8, 281));
        // Both faces of the slab.
        quad2(m, W(r0, bot[k]), W(r1, bot[k + 1]), W(r1, top[k + 1]), W(r0, top[k]), wc0);
        quad2(m, W(l0, bot[k]), W(l1, bot[k + 1]), W(l1, top[k + 1]), W(l0, top[k]), mul(wc0, 0.97));
        // Coping slab on top: overhangs each face by 0.10 m.
        const double cw = th + 0.11;
        V2 cr0 = q[k] + nr * cw, cl0 = q[k] - nr * cw;
        V2 cr1 = q[k + 1] + nr * cw, cl1 = q[k + 1] - nr * cw;
        double cb0 = top[k] + 0.02, ct0 = top[k] + 0.17;
        double cb1 = top[k + 1] + 0.02, ct1 = top[k + 1] + 0.17;
        quad2(m, W(cr0, ct0), W(cr1, ct1), W(cl1, ct1), W(cl0, ct0), cope_c);
        quad2(m, W(cr0, cb0), W(cr1, cb1), W(cr1, ct1), W(cr0, ct0), cope_dark);
        quad2(m, W(cl0, cb0), W(cl1, cb1), W(cl1, ct1), W(cl0, ct0), cope_dark);
        if (k == NW - 1) {
          // End face of the wall and coping where it meets the ground.
          quad2(m, W(r1, bot[k + 1]), W(l1, bot[k + 1]), W(l1, top[k + 1]), W(r1, top[k + 1]), wc0);
          quad2(m, W(cr1, cb1), W(cl1, cb1), W(cl1, ct1), W(cr1, ct1), cope_c);
        }
      }
    }
  }
  // Sill under the opening: a stone threshold from the face into the bore.
  const double fd = -scenery_const::kTunnelFloorDrop;
  quad2(m, wp(-half, fd, 0.0), wp(half, fd, 0.0), wp(half, fd, inward * thick), wp(-half, fd, inward * thick), soffit);
  cnt.tunnel_portals++;
}

void rail_bridge(Ctx& c, const RailSpan& sp) {
  Mesh& m = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;
  const double slen = sp.s1 - sp.s0;
  if (slen < 2.0) return;
  const double dh = c.span_half(sp);                  // 3.65 single track, wider for 2+ tracks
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
    double pier_lat = std::max(0.8, dh - 0.45);
    for (int ia = -1; ia <= 1; ia += 2)
      for (int ib = -1; ib <= 1; ib += 2) {
        V2 q = f.p + f.t * (ia * 0.9) + f.r * (ib * pier_lat);
        gl = std::min(gl, c.ground(q));
      }
    gl = std::min(gl, c.ground(f.p));
    double under = f.y - drop - thick;
    if (under - gl < 0.7) continue;
    double top = under + 0.02;
    double bot = gl - 1.5;
    // Stem and cap, widened with the deck.
    double stem_half = std::max(1.4, dh - 0.75);
    double cap_half = std::max(1.8, dh - 0.15);
    box(m, W(f.p, 0.5 * (top - 0.7 + bot)), Wdir(f.r), UP, Wdir(f.t), stem_half, 0.5 * (top - 0.7 - bot), 0.85, pier_c);
    box(m, W(f.p, top - 0.35), Wdir(f.r), UP, Wdir(f.t), cap_half, 0.35, 1.25, mul(pier_c, 1.04));
    cnt.bridge_piers++;
  }
  if (c.owned(0.5 * (sp.s0 + sp.s1))) {
    cnt.bridges_placed++;
    if (sp.half_w > scenery_const::kDeckHalfW + 0.05) cnt.bridge_wide++;
    cnt.bridge_tracks_max = std::max(cnt.bridge_tracks_max, sp.tracks);
  }
}

// ---------------------------------------------------------------- road bridges
// A road way that bridges the railway (bridge tag or a higher layer than the
// rail way under it, with the road class as the tiebreak when both say bridge).
// The deck follows the road way, the parapets, abutments and piers match the
// rail bridge look, and ramps run down to the ground along the road ways that
// continue at both ends.

struct RdSec {
  V2 p, n;
  double arc = 0.0;
  double s = -1.0;
  bool ok = false;
};

bool rail_active_kind(const std::string& kind) {
  return kind == "railway:rail" || kind == "railway:light_rail" || kind == "railway:narrow_gauge" ||
         kind == "railway:tram" || kind == "railway:subway" || kind == "railway:preserved";
}

double seg_dist_to_poly(V2 q, const std::vector<V2>& p) {
  double best = 1e30;
  for (size_t i = 0; i + 1 < p.size(); ++i) best = std::min(best, point_seg_dist2(q, p[i], p[i + 1]));
  return std::sqrt(best);
}

std::vector<V2> densify_poly(const std::vector<V2>& pts, double step) {
  std::vector<V2> out;
  if (pts.empty()) return out;
  out.push_back(pts[0]);
  for (size_t i = 0; i + 1 < pts.size(); ++i) {
    V2 a = pts[i], b = pts[i + 1];
    double L = len(b - a);
    if (L < 1e-6) continue;
    int k = std::max(1, (int)std::ceil(L / step));
    for (int j = 1; j <= k; ++j) out.push_back(a + (b - a) * ((double)j / k));
  }
  return out;
}

template <typename S>
void miter_normals(std::vector<S>& secs) {
  for (size_t k = 0; k < secs.size(); ++k) {
    V2 np{0, 0}, nn{0, 0};
    if (k > 0) { V2 t = norm(secs[k].p - secs[k - 1].p); np = perp_left(t); }
    if (k + 1 < secs.size()) { V2 t = norm(secs[k + 1].p - secs[k].p); nn = perp_left(t); }
    V2 m = np + nn;
    double l = len(m);
    V2 ref = (k + 1 < secs.size()) ? nn : np;
    if (l < 0.05) { secs[k].n = ref; continue; }
    V2 mu = m / l;
    secs[k].n = mu * (1.0 / std::max(0.55, dot(mu, ref)));
  }
}

// Nearest point on every corridor track to q: distance and rail-top height.
double nearest_track_y(const Ctx& c, V2 q, double* out_dist) {
  double best = 1e30, best_y = 0.0;
  for (size_t ti = 0; ti < c.tracks.size(); ++ti) {
    const std::vector<V2>& tr = c.tracks[ti];
    if (tr.size() < 2) continue;
    const std::vector<double>& ty = ti < c.track_y.size() ? c.track_y[ti] : std::vector<double>();
    for (size_t k = 0; k + 1 < tr.size(); ++k) {
      V2 a = tr[k], b = tr[k + 1];
      V2 ab = b - a;
      double l2 = len2(ab);
      double tt = l2 > 1e-12 ? clampd(dot(q - a, ab) / l2, 0.0, 1.0) : 0.0;
      V2 f = a + ab * tt;
      double d = len(q - f);
      if (d < best) {
        best = d;
        if (ty.size() == tr.size())
          best_y = ty[k] + (ty[k + 1] - ty[k]) * tt;
        else
          best_y = c.rail_y(clampd(c.line->project(LocalPoint{f.x, f.y}).s, 0.0, c.line->length()));
      }
    }
  }
  if (out_dist) *out_dist = best;
  return best_y;
}

void road_bridge(Ctx& c, const LineFeature& lf) {
  Mesh& m_road = c.sc->road_mesh;
  Mesh& m_st = c.sc->structure_mesh;
  SceneryCounts& cnt = c.sc->counts;

  int surf = 0;
  bool is_path = false;
  const double w_road = road_width_m_for(lf.tags, lf.sub, &surf, &is_path);
  if (is_path || !road_buildable(lf)) return;
  if (lf.tunnel || lf.covered) return;
  if (!lf.bridge && lf.layer <= 0) return;
  if (lf.points.size() < 2) return;

  std::vector<V2> pts;
  pts.reserve(lf.points.size());
  for (const LatLon& ll : lf.points) {
    LocalPoint lp = c.proj->to_local(ll);
    pts.push_back({lp.x, lp.north});
  }
  bool any_reach = false;
  for (const V2& p : pts) {
    double s = 0, off = 0;
    if (c.reach(p, 25.0, &s, &off)) { any_reach = true; break; }
  }
  if (!any_reach) return;
  if (c.has_win) {
    bool inw = false;
    for (const V2& p : pts)
      if (c.in_win(p, 200.0)) { inw = true; break; }
    if (!inw) return;
  }

  // The rail way under the road, and which one is on top from the tags.
  const LineFeature* rail = nullptr;
  double best_d = 8.0;
  const std::vector<V2> road_samples = densify_poly(pts, 1.5);
  for (const LineFeature& rw : c.data->rail_ways) {
    if (rw.points.size() < 2 || !rail_active_kind(rw.kind)) continue;
    std::vector<V2> rp;
    rp.reserve(rw.points.size());
    for (const LatLon& ll : rw.points) {
      LocalPoint lp = c.proj->to_local(ll);
      rp.push_back({lp.x, lp.north});
    }
    double dm = 1e30;
    for (const V2& p : road_samples) dm = std::min(dm, seg_dist_to_poly(p, rp));
    for (const V2& p : densify_poly(rp, 3.0)) dm = std::min(dm, seg_dist_to_poly(p, pts));
    if (dm < best_d) { best_d = dm; rail = &rw; }
  }
  const bool rail_crossing = rail && best_d <= 5.0 &&
                             decide_crossing_above(rail->bridge, rail->layer, rail->tunnel, lf.bridge, lf.layer,
                                                   lf.tunnel || lf.covered, lf.sub) == 2;
  if (!rail_crossing) {
    // A road bridge that does not cross the railway (a river, a valley or
    // another road): a deck from bank to bank that runs straight between the
    // ground heights at its two ends, with fascia beams, parapets and abutments.
    // Water and roads below pass underneath it.
    std::vector<V2> gp = densify_poly(pts, 2.0);
    if (gp.size() < 2) return;
    std::vector<double> gc(gp.size(), 0.0);
    for (size_t i = 1; i < gp.size(); ++i) gc[i] = gc[i - 1] + len(gp[i] - gp[i - 1]);
    const double glen = gc.back();
    if (glen < 0.5) return;
    const double y_start = c.ground(gp.front()) + 0.12;
    const double y_end = c.ground(gp.back()) + 0.12;
    auto deck_y = [&](double arc) { return y_start + (y_end - y_start) * (glen > 1e-6 ? arc / glen : 0.0); };
    std::vector<V2> gn(gp.size());
    for (size_t i = 0; i < gp.size(); ++i) {
      V2 t{1, 0};
      if (i > 0) t = norm(gp[i] - gp[i - 1]);
      else if (gp.size() > 1) t = norm(gp[1] - gp[0]);
      if (i > 0 && i + 1 < gp.size()) {
        V2 a = norm(gp[i] - gp[i - 1]), b = norm(gp[i + 1] - gp[i]);
        if (len(a + b) > 1e-6) t = norm(a + b);
      }
      gn[i] = perp_left(t);
    }
    Col road_c{0.35f, 0.36f, 0.38f};
    if (surf == 1) road_c = Col{0.62f, 0.56f, 0.46f};
    else if (surf == 2) road_c = Col{0.49f, 0.41f, 0.31f};
    Col slab_c{0.46f, 0.45f, 0.42f};
    Col par_c{0.64f, 0.63f, 0.60f};
    Col abut_c{0.58f, 0.57f, 0.54f};
    Col dash_c{0.90f, 0.90f, 0.86f};
    const double road_hw = 0.5 * w_road;
    const double pt = 0.22, ph = 0.85, thick = 0.65;
    const std::string hb = road_base_class(lower_str(lf.sub));
    auto owned_xy = [&](V2 q) {
      DrivenLine::Hit h = c.line->project(LocalPoint{q.x, q.y});
      return c.owned(h.s);
    };
    bool any = false;
    for (size_t i = 0; i + 1 < gp.size(); ++i) {
      const V2 pa = gp[i], pb = gp[i + 1], na = gn[i], nb = gn[i + 1];
      const double ya = deck_y(gc[i]), yb = deck_y(gc[i + 1]);
      if (!owned_xy((pa + pb) * 0.5)) continue;
      Vec3 aL = W(pa + na * road_hw, ya), aR = W(pa - na * road_hw, ya);
      Vec3 bL = W(pb + nb * road_hw, yb), bR = W(pb - nb * road_hw, yb);
      quad_y(m_road, aR, aL, bL, bR, road_c);
      // Underside, fascia beams and low parapets.
      quad2(m_st, W(pa - na * road_hw, ya - thick), W(pa + na * road_hw, ya - thick),
            W(pb + nb * road_hw, yb - thick), W(pb - nb * road_hw, yb - thick), slab_c);
      for (int sgn = -1; sgn <= 1; sgn += 2) {
        const double l0 = sgn * road_hw, l1 = sgn * (road_hw + pt);
        quad2(m_st, W(pa + na * l0, ya), W(pa + na * l0, ya - thick), W(pb + nb * l0, yb - thick), W(pb + nb * l0, yb), slab_c);
        quad2(m_st, W(pa + na * l0, ya), W(pa + na * l0, ya + ph), W(pb + nb * l0, yb + ph), W(pb + nb * l0, yb), par_c);
        quad2(m_st, W(pa + na * l1, ya), W(pa + na * l1, ya + ph), W(pb + nb * l1, yb + ph), W(pb + nb * l1, yb), par_c);
        quad2(m_st, W(pa + na * l0, ya + ph), W(pa + na * l1, ya + ph), W(pb + nb * l1, yb + ph), W(pb + nb * l0, yb + ph), mul(par_c, 0.92));
      }
      if (surf == 0 && road_hw >= 3.0 &&
          (hb == "motorway" || hb == "trunk" || hb == "primary" || hb == "secondary" || hb == "tertiary")) {
        const double period = (hb == "motorway" || hb == "trunk") ? 12.0 : 6.0;
        const double on = (hb == "motorway" || hb == "trunk") ? 3.0 : 1.5;
        const double seg = std::max(gc[i + 1] - gc[i], 1e-6);
        double pos = std::ceil(gc[i] / period) * period;
        while (pos < gc[i + 1]) {
          double t0 = clampd((pos - gc[i]) / seg, 0.0, 1.0);
          double t1 = clampd((pos + on - gc[i]) / seg, 0.0, 1.0);
          if (t1 > t0 + 0.05) {
            V2 p0 = pa + (pb - pa) * t0, p1 = pa + (pb - pa) * t1;
            double y0 = ya + (yb - ya) * t0 + 0.02, y1 = ya + (yb - ya) * t1 + 0.02;
            quad_y(m_road, W(p0 - na * 0.07, y0), W(p0 + na * 0.07, y0), W(p1 + nb * 0.07, y1), W(p1 - nb * 0.07, y1), dash_c);
          }
          pos += period;
        }
      }
      any = true;
    }
    // End faces and abutments at both banks.
    for (int e = 0; e < 2; ++e) {
      const size_t i = e == 0 ? 0 : gp.size() - 1;
      const V2 tip = gp[i];
      const V2 inward = e == 0 ? norm(gp[1] - gp[0]) : norm(gp[gp.size() - 2] - gp.back());
      const V2 n = e == 0 ? gn[0] : gn.back();
      const double ytop = deck_y(gc[i]);
      if (!owned_xy(tip + inward * 0.8)) continue;
      quad2(m_st, W(tip - n * road_hw, ytop), W(tip + n * road_hw, ytop),
            W(tip + n * road_hw, ytop - thick), W(tip - n * road_hw, ytop - thick), slab_c);
      V2 ac = tip + inward * 1.0;
      double gl = 1e30;
      for (int ia = -1; ia <= 1; ia += 2)
        for (int ib = -1; ib <= 1; ib += 2) gl = std::min(gl, c.ground(ac + inward * (ia * 1.0) + n * (ib * (road_hw + 0.3))));
      const double top = ytop - thick + 0.05;
      const double bot = std::min(gl, top) - 1.2;
      if (top > bot + 0.4)
        box(m_st, W(ac, 0.5 * (top + bot)), Wdir(n), UP, Wdir(inward), road_hw + 0.3, 0.5 * (top - bot), 1.2, abut_c);
    }
    if (any) {
      const V2 mid = gp[gp.size() / 2];
      if (owned_xy(mid)) {
        cnt.road_bridges++;
        cnt.roads_osm++;
        count_road_class(cnt, lf.sub);
      }
    }
    return;
  }

  // Highest rail top under the deck; the deck must clear the contact wire.
  const double thick = 0.85;
  const double clearance = 5.8;  // contact wire is 5.3 m above rail top
  double max_rail = -1e30;
  for (const V2& q : densify_poly(pts, 1.5)) {
    double d = 0;
    double y = nearest_track_y(c, q, &d);
    if (d <= 10.0) max_rail = std::max(max_rail, y);
  }
  if (max_rail < -1e20) return;
  double deck_top = max_rail + clearance + thick;
  deck_top = std::max(deck_top, std::max(c.ground(pts.front()), c.ground(pts.back())) + 0.5);

  const double pt = 0.34, ph = 1.05, cope = 0.12, cope_ov = 0.045;
  const double road_hw = 0.5 * w_road;
  const double dh = road_hw + 1.0;  // carriageway + kerb / walkway strip
  Col road_c{0.35f, 0.36f, 0.38f};
  Col par_c{0.78f, 0.76f, 0.72f};
  Col cope_c{0.84f, 0.82f, 0.78f};
  Col slab_c{0.60f, 0.59f, 0.56f};
  Col abut_c{0.68f, 0.67f, 0.63f};
  Col pier_c{0.66f, 0.64f, 0.61f};
  Col dash_c{0.93f, 0.93f, 0.90f};

  std::vector<RdSec> secs;
  {
    double acc = 0.0;
    std::vector<V2> dense = densify_poly(pts, 2.0);
    for (size_t i = 0; i < dense.size(); ++i) {
      RdSec s;
      s.p = dense[i];
      if (i > 0) acc += len(dense[i] - dense[i - 1]);
      s.arc = acc;
      double sv = 0, off = 0;
      if (c.reach(dense[i], 0.0, &sv, &off) && std::fabs(off) <= c.t_max + 8.0) {
        s.s = sv;
        s.ok = true;
      }
      secs.push_back(s);
    }
  }
  if (secs.size() < 2) return;
  miter_normals(secs);
  const double deck_len = secs.back().arc;
  auto D = [&](const RdSec& s, double lat, double up) { return W(s.p + s.n * lat, deck_top + up); };
  auto owned_xy = [&](V2 q) {
    DrivenLine::Hit h = c.line->project(LocalPoint{q.x, q.y});
    return c.owned(h.s);
  };

  for (size_t i = 0; i + 1 < secs.size(); ++i) {
    const RdSec& a = secs[i];
    const RdSec& b = secs[i + 1];
    if (!a.ok || !b.ok) continue;
    if (!owned_xy((a.p + b.p) * 0.5)) continue;
    // Asphalt top, concrete soffit and slab edge.
    quad_y(m_road, D(a, -dh, 0), D(a, dh, 0), D(b, dh, 0), D(b, -dh, 0), road_c);
    quad2(m_st, D(a, -dh, -thick), D(a, dh, -thick), D(b, dh, -thick), D(b, -dh, -thick), slab_c);
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      double u = sgn * dh;
      quad2(m_st, D(a, u, -thick), D(b, u, -thick), D(b, u, 0), D(a, u, 0), slab_c);
      double ui = sgn * dh, uo = sgn * (dh + pt);
      double y0 = 0.0, y1 = ph;
      quad2(m_st, D(a, uo, y0), D(b, uo, y0), D(b, uo, y1), D(a, uo, y1), par_c);
      quad2(m_st, D(a, ui, y0), D(b, ui, y0), D(b, ui, y1), D(a, ui, y1), par_c);
      quad2(m_st, D(a, ui, y1), D(b, ui, y1), D(b, uo, y1), D(a, uo, y1), mul(par_c, 0.9));
      double ci = sgn * (dh - cope_ov), co = sgn * (dh + pt + cope_ov);
      quad2(m_st, D(a, ci, y1), D(b, ci, y1), D(b, ci, y1 + cope), D(a, ci, y1 + cope), cope_c);
      quad2(m_st, D(a, co, y1), D(b, co, y1), D(b, co, y1 + cope), D(a, co, y1 + cope), cope_c);
      quad2(m_st, D(a, ci, y1 + cope), D(b, ci, y1 + cope), D(b, co, y1 + cope), D(a, co, y1 + cope), cope_c);
    }
    // Centre line dashes on carriageways, same rule as the ground roads.
    if (surf == 0 && road_hw >= 2.4 && lf.sub != "service") {
      const double period = 6.0, on = 1.5;
      double pos = std::ceil(a.arc / period) * period;
      double seg = std::max(b.arc - a.arc, 1e-6);
      while (pos < b.arc) {
        double t0 = clampd((pos - a.arc) / seg, 0.0, 1.0);
        double t1 = clampd((pos + on - a.arc) / seg, 0.0, 1.0);
        if (t1 > t0 + 0.05) {
          V2 p0 = a.p + (b.p - a.p) * t0, p1 = a.p + (b.p - a.p) * t1;
          V2 n0 = norm(a.n + b.n);
          quad_y(m_road, W(p0 - n0 * 0.06, deck_top + 0.018), W(p0 + n0 * 0.06, deck_top + 0.018),
                 W(p1 + n0 * 0.06, deck_top + 0.018), W(p1 - n0 * 0.06, deck_top + 0.018), dash_c);
        }
        pos += period;
      }
    }
  }
  // End faces of the deck slab.
  for (int e = 0; e < 2; ++e) {
    const RdSec& f = secs[e == 0 ? 0 : secs.size() - 1];
    if (!f.ok || !c.owned(f.s)) continue;
    quad2(m_st, D(f, -dh, -thick), D(f, dh, -thick), D(f, dh, 0), D(f, -dh, 0), slab_c);
  }

  // Abutments with wing walls at both ends.
  for (int e = 0; e < 2; ++e) {
    const RdSec& fs = secs[e == 0 ? 0 : secs.size() - 1];
    if (!fs.ok) continue;
    const RdSec& ns = secs[e == 0 ? 1 : secs.size() - 2];
    V2 inward = norm(ns.p - fs.p);  // from the end back toward the middle of the deck
    V2 ac = fs.p + inward * 0.75;
    if (!owned_xy(ac)) continue;
    double hw = dh + pt + 0.12;
    double half_len = 0.85;
    double gl = 1e30;
    for (int ia = -1; ia <= 1; ia += 2)
      for (int ib = -1; ib <= 1; ib += 2)
        gl = std::min(gl, c.ground(ac + inward * (ia * half_len) + fs.n * (ib * hw)));
    double top = deck_top - thick + 0.05;
    double bot = std::min(gl, deck_top - thick) - 1.5;
    if (top > bot + 0.5) {
      box(m_st, W(ac, 0.5 * (top + bot)), Wdir(fs.n), UP, Wdir(inward), hw, 0.5 * (top - bot), half_len, abut_c);
      cnt.road_bridge_abutments++;
    }
    // Wing walls running outward along the road from the abutment corners.
    for (int sgn = -1; sgn <= 1; sgn += 2) {
      double lat = sgn * (hw - 0.22);
      V2 pa = fs.p + fs.n * lat;
      V2 pb = pa - inward * 4.8;
      if (!owned_xy((pa + pb) * 0.5)) continue;
      double gmin = std::min(c.ground(pa), c.ground(pb));
      double wtop = deck_top - 0.15;
      double wbot = gmin - 1.0;
      if (wtop > wbot + 0.3) {
        V2 dir = norm(pb - pa);
        box(m_st, W((pa + pb) * 0.5, 0.5 * (wtop + wbot)), Wdir(perp_left(dir)), UP, Wdir(dir), 0.23,
            0.5 * (wtop - wbot), 0.5 * len(pb - pa), abut_c);
      }
    }
  }

  // Piers, kept clear of the track corridor under the bridge.
  {
    double max_h = 0;
    for (const RdSec& s : secs) max_h = std::max(max_h, deck_top - c.ground(s.p));
    double target = max_h > 18.0 ? 26.0 : 18.0;
    int np = std::max(1, (int)std::lround(deck_len / target));
    double stem_half = std::max(1.2, dh - 0.75);
    double cap_half = std::max(1.6, dh - 0.15);
    for (int k = 0; k < np; ++k) {
      double s_arc = deck_len * (k + 0.5) / np;
      size_t i = 0;
      while (i + 2 < secs.size() && secs[i + 1].arc < s_arc) ++i;
      double seg = secs[i + 1].arc - secs[i].arc;
      double f = seg > 1e-9 ? (s_arc - secs[i].arc) / seg : 0.0;
      V2 p = secs[i].p + (secs[i + 1].p - secs[i].p) * f;
      if (!owned_xy(p)) continue;
      if (c.track_dist(p) < cap_half + 4.5) continue;
      V2 nrm = norm(secs[i].n + secs[i + 1].n);
      V2 tan = norm(secs[i + 1].p - secs[i].p);
      double gl = 1e30;
      double pier_lat = std::max(0.8, dh - 0.45);
      for (int ia = -1; ia <= 1; ia += 2)
        for (int ib = -1; ib <= 1; ib += 2)
          gl = std::min(gl, c.ground(p + tan * (ia * 0.9) + nrm * (ib * pier_lat)));
      gl = std::min(gl, c.ground(p));
      double under = deck_top - thick;
      if (under - gl < 0.7) continue;
      double top = under + 0.02;
      double bot = gl - 1.5;
      box(m_st, W(p, 0.5 * (top - 0.7 + bot)), Wdir(nrm), UP, Wdir(tan), stem_half, 0.5 * (top - 0.7 - bot), 0.85, pier_c);
      box(m_st, W(p, top - 0.35), Wdir(nrm), UP, Wdir(tan), cap_half, 0.35, 1.25, mul(pier_c, 1.04));
      cnt.road_bridge_piers++;
    }
  }

  // Ramps from both deck ends down to the ground along the continuing road.
  for (int e = 0; e < 2; ++e) {
    const RdSec& es = secs[e == 0 ? 0 : secs.size() - 1];
    const RdSec& ns = secs[e == 0 ? 1 : secs.size() - 2];
    if (!es.ok) continue;
    V2 out_dir = norm(es.p - ns.p);  // outward along the road
    V2 tip = es.p;
    // Find the road way that continues outward from this end.
    std::vector<V2> poly;
    poly.push_back(tip);
    double best_al = 0.35;
    std::vector<V2> best_pts;
    for (const LineFeature& r : c.data->roads) {
      if (&r == &lf) continue;
      if (r.bridge || r.tunnel || r.covered || r.points.size() < 2) continue;
      std::vector<V2> p;
      p.reserve(r.points.size());
      for (const LatLon& ll : r.points) {
        LocalPoint lp = c.proj->to_local(ll);
        p.push_back({lp.x, lp.north});
      }
      for (int en = 0; en < 2; ++en) {
        V2 ep = en == 0 ? p.front() : p.back();
        if (len(ep - tip) > 3.0) continue;
        V2 dir = en == 0 ? norm(p[1] - p[0]) : norm(p[p.size() - 2] - p.back());
        double al = dot(dir, out_dir);
        if (al > best_al) {
          best_al = al;
          best_pts = p;
          if (en == 1) std::reverse(best_pts.begin(), best_pts.end());
        }
      }
    }
    if (best_pts.size() >= 2) {
      for (size_t i = 1; i < best_pts.size(); ++i) {
        V2 a = poly.back(), b = best_pts[i];
        double L = len(b - a);
        if (L < 1e-6) continue;
        int k = std::max(1, (int)std::ceil(L / 2.0));
        for (int j = 1; j <= k; ++j) poly.push_back(a + (b - a) * ((double)j / k));
      }
    } else {
      poly.push_back(tip + out_dir * 10.0);
    }
    // Extend straight beyond the mapped road so the ramp can reach the ground.
    const double max_ramp = 150.0;
    auto poly_len = [&](const std::vector<V2>& p) {
      double L = 0;
      for (size_t i = 1; i < p.size(); ++i) L += len(p[i] - p[i - 1]);
      return L;
    };
    int guard = 0;
    while (poly_len(poly) < max_ramp && guard++ < 40) {
      V2 t = norm(poly.back() - poly[poly.size() - 2]);
      poly.push_back(poly.back() + t * 10.0);
    }
    // Cumulative lengths along the ramp path and a point lookup.
    std::vector<double> cum(poly.size(), 0.0);
    for (size_t i = 1; i < poly.size(); ++i) cum[i] = cum[i - 1] + len(poly[i] - poly[i - 1]);
    double total = cum.back();
    auto point_at = [&](double d) {
      V2 q = poly.back();
      if (d <= 0) return poly.front();
      for (size_t i = 1; i < poly.size(); ++i) {
        if (cum[i] < d) continue;
        double seg = cum[i] - cum[i - 1];
        double f = seg > 1e-9 ? (d - cum[i - 1]) / seg : 0.0;
        return poly[i - 1] + (poly[i] - poly[i - 1]) * f;
      }
      return q;
    };
    // Where the 8 % ramp meets the ground.
    double L = std::min(max_ramp, total);
    for (double d = 4.0; d <= std::min(max_ramp, total) + 1e-6; d += 2.0) {
      double chord = deck_top - 0.08 * d;
      if (chord <= c.ground(point_at(d)) + 0.1) { L = d; break; }
    }
    if (L < 3.0) continue;
    double end_y = c.ground(point_at(L)) + 0.1;
    // Ramp sections, 2 m apart.
    struct RSec {
      V2 p, n;
      double d = 0, yl = 0, yc = 0, yr = 0;
      bool ok = false;
    };
    std::vector<RSec> rs;
    int nsec = std::max(2, (int)std::ceil(L / 2.0));
    for (int k = 0; k <= nsec; ++k) {
      double d = L * k / nsec;
      RSec r;
      r.d = d;
      r.p = point_at(d);
      double sv = 0, off = 0;
      r.ok = c.reach(r.p, 0.0, &sv, &off) && std::fabs(off) <= c.t_max + 8.0;
      rs.push_back(r);
    }
    if (rs.size() < 2) continue;
    miter_normals(rs);
    for (size_t k = 0; k < rs.size(); ++k) {
      RSec& r = rs[k];
      double chord = r.d <= 1e-6 ? deck_top : deck_top + (end_y - deck_top) * (r.d / L);
      double offs[3] = {road_hw, 0.0, -road_hw};
      double lift[3] = {0.06, 0.075, 0.06};
      double yv[3] = {chord, chord, chord};
      for (int oc = 0; oc < 3; ++oc) {
        V2 q = r.p + r.n * offs[oc];
        double g = c.ground(q);
        if (k + 1 < rs.size()) g = std::max(g, c.ground((q + rs[k + 1].p + rs[k + 1].n * offs[oc]) * 0.5));
        if (k > 0) g = std::max(g, c.ground((q + rs[k - 1].p + rs[k - 1].n * offs[oc]) * 0.5));
        yv[oc] = std::max(chord, g + lift[oc]);
      }
      r.yl = yv[0];
      r.yc = yv[1];
      r.yr = yv[2];
      if (r.d <= 1e-6) r.yl = r.yc = r.yr = deck_top;
    }
    for (size_t k = 0; k + 1 < rs.size(); ++k) {
      const RSec& a = rs[k];
      const RSec& b = rs[k + 1];
      if (!a.ok || !b.ok) continue;
      if (!owned_xy((a.p + b.p) * 0.5)) continue;
      Vec3 aL = W(a.p + a.n * road_hw, a.yl), aC = W(a.p, a.yc), aR = W(a.p - a.n * road_hw, a.yr);
      Vec3 bL = W(b.p + b.n * road_hw, b.yl), bC = W(b.p, b.yc), bR = W(b.p - b.n * road_hw, b.yr);
      quad_y(m_road, aC, aL, bL, bC, road_c);
      quad_y(m_road, aR, aC, bC, bR, road_c);
      double aLb = std::min(c.ground(a.p + a.n * road_hw), a.yl - 0.04) - 0.08;
      double bLb = std::min(c.ground(b.p + b.n * road_hw), b.yl - 0.04) - 0.08;
      double aRb = std::min(c.ground(a.p - a.n * road_hw), a.yr - 0.04) - 0.08;
      double bRb = std::min(c.ground(b.p - b.n * road_hw), b.yr - 0.04) - 0.08;
      quad2(m_road, W(a.p + a.n * road_hw, aLb), aL, bL, W(b.p + b.n * road_hw, bLb), slab_c);
      quad2(m_road, W(a.p - a.n * road_hw, aRb), aR, bR, W(b.p - b.n * road_hw, bRb), slab_c);
    }
  }

  {
    const RdSec& mid = secs[secs.size() / 2];
    if (mid.ok && c.owned(mid.s)) cnt.road_bridges++;
  }
}

}  // namespace

void build_structures(Ctx& c) {
  for (const RailSpan& sp : c.bridges) rail_bridge(c, sp);
  const auto t_rb0 = std::chrono::steady_clock::now();
  for (const LineFeature& lf : c.data->roads) road_bridge(c, lf);
  const double rb_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_rb0).count();
  c.sc->counts.roads_build_ms += (int)std::llround(rb_ms);
  for (const RailSpan& sp : c.tunnels) {
    tunnel_bore(c, sp);
    tunnel_portal(c, sp, true);
    tunnel_portal(c, sp, false);
  }
}

}  // namespace sc
}  // namespace ow
