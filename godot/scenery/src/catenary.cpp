// Overhead line equipment (OLE) for every electrified railway way in the
// loaded corridor. Real OSM electrified tags select the lines; OLE is built on
// their own geometry, not only on the driven route.
#include "scenery_util.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ow {
namespace sc {
namespace {

const Vec3 UP{0, 1, 0};

inline Vec3 V3(V2 p, double y) { return Vec3{p.x, y, -p.y}; }
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 mul(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross3(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double len3(Vec3 a) { return std::sqrt(dot3(a, a)); }
inline Vec3 norm3(Vec3 a) {
  double l = len3(a);
  return l > 1e-12 ? mul(a, 1.0 / l) : Vec3{0, 1, 0};
}

std::string lower_trim(std::string s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  std::string t = s.substr(a, b - a);
  for (char& ch : t) ch = (char)std::tolower((unsigned char)ch);
  return t;
}

bool tag_number_positive(const Tags& tags, const char* key) {
  std::string v = lower_trim(tags.get(key));
  if (v.empty()) return false;
  char* end = nullptr;
  double x = std::strtod(v.c_str(), &end);
  return end != v.c_str() && x > 0.0;
}

// OSM electrification tags: electrified=yes / contact_line / rail / 4th_rail,
// or a positive voltage when electrified is not explicitly off.
bool way_electrified(const LineFeature& lf) {
  if (lf.kind != "railway:rail" && lf.kind != "railway:light_rail") return false;
  if (lf.tags.has("electrified")) {
    std::string e = lower_trim(lf.tags.get("electrified"));
    if (e.empty() || e == "no" || e == "none" || e == "false" || e == "0") return false;
    return true;
  }
  return tag_number_positive(lf.tags, "voltage") || tag_number_positive(lf.tags, "frequency");
}

// Thin straight box between two world points. Width is horizontal, height is
// vertical (used for wires, tubes, droppers and beams).
void beam(Mesh& m, Vec3 a, Vec3 b, double width, double height, Col cc, Vec3 up_hint = UP) {
  Vec3 d = sub(b, a);
  double L = len3(d);
  if (L < 1e-6) return;
  Vec3 u = mul(d, 1.0 / L);
  Vec3 w = cross3(u, up_hint);
  if (len3(w) < 1e-4) w = cross3(u, Vec3{1, 0, 0});
  w = norm3(w);
  Vec3 v = norm3(cross3(w, u));
  box(m, mul(add(a, b), 0.5), u, v, w, 0.5 * L, 0.5 * height, 0.5 * width, cc);
}

struct TrackSegY {
  V2 a, b;
  double ya = 0, yb = 0;
};

// Small spatial hash of corridor track segments with rail-top heights. Used to
// put OLE wires at the real rail height of the line they belong to.
struct TrackYGrid {
  double cell = 16.0;
  std::vector<TrackSegY> segs;
  std::unordered_map<long long, std::vector<int>> cells;

  static long long key(int x, int y) {
    return ((long long)x << 32) ^ (long long)(unsigned int)y;
  }
  void add(V2 a, V2 b, double ya, double yb) {
    int idx = (int)segs.size();
    segs.push_back({a, b, ya, yb});
    int x0 = (int)std::floor((std::min(a.x, b.x) - 1.0) / cell);
    int x1 = (int)std::floor((std::max(a.x, b.x) + 1.0) / cell);
    int y0 = (int)std::floor((std::min(a.y, b.y) - 1.0) / cell);
    int y1 = (int)std::floor((std::max(a.y, b.y) + 1.0) / cell);
    for (int ix = x0; ix <= x1; ++ix)
      for (int iy = y0; iy <= y1; ++iy) cells[key(ix, iy)].push_back(idx);
  }
  bool nearest(V2 p, double max_d, double* out_y) const {
    int cx = (int)std::floor(p.x / cell), cy = (int)std::floor(p.y / cell);
    double best = max_d * max_d, by = 0.0;
    bool ok = false;
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy) {
        auto it = cells.find(key(cx + dx, cy + dy));
        if (it == cells.end()) continue;
        for (int si : it->second) {
          const TrackSegY& s = segs[(size_t)si];
          V2 ab = s.b - s.a;
          double l2 = len2(ab);
          double t = l2 > 1e-12 ? clampd(dot(p - s.a, ab) / l2, 0.0, 1.0) : 0.0;
          V2 q = s.a + ab * t;
          double d2 = len2(p - q);
          if (d2 < best || !ok) {
            if (d2 <= max_d * max_d) {
              best = d2;
              by = s.ya + (s.yb - s.ya) * t;
              ok = true;
            }
          }
        }
      }
    if (ok && out_y) *out_y = by;
    return ok;
  }
};

struct OleWay {
  const LineFeature* lf = nullptr;
  std::vector<V2> pts;
  bool tunnel = false;
  bool bridge = false;
  long long id = 0;
};

struct OleRun {
  std::vector<V2> pts;
  std::vector<double> arc;
  std::vector<char> seg_tunnel;
  std::vector<char> seg_bridge;
  std::vector<long long> way_ids;
  double len = 0.0;
};

V2 run_pos(const OleRun& r, double s, V2* out_tangent = nullptr) {
  if (r.pts.size() < 2) return r.pts.empty() ? V2{0, 0} : r.pts[0];
  s = clampd(s, 0.0, r.len);
  auto it = std::upper_bound(r.arc.begin(), r.arc.end(), s);
  size_t i = it == r.arc.begin() ? 0 : (size_t)(it - r.arc.begin() - 1);
  if (i + 1 >= r.pts.size()) i = r.pts.size() - 2;
  double a = r.arc[i], b = r.arc[i + 1];
  double t = b > a ? clampd((s - a) / (b - a), 0.0, 1.0) : 0.0;
  V2 d = r.pts[i + 1] - r.pts[i];
  if (out_tangent) *out_tangent = norm(d);
  return r.pts[i] + d * t;
}

char run_flag_at(const OleRun& r, double s, bool tunnel) {
  if (r.pts.size() < 2 || r.seg_tunnel.empty()) return 0;
  s = clampd(s, 0.0, r.len);
  auto it = std::upper_bound(r.arc.begin(), r.arc.end(), s);
  size_t i = it == r.arc.begin() ? 0 : (size_t)(it - r.arc.begin() - 1);
  if (i + 1 >= r.pts.size()) i = r.pts.size() - 2;
  const std::vector<char>& fl = tunnel ? r.seg_tunnel : r.seg_bridge;
  return i < fl.size() ? fl[i] : 0;
}

struct NearestRunPoint {
  double dist = 1e30;
  double s = 0.0;
  V2 p{0, 0};
  V2 tangent{1, 0};
};

NearestRunPoint nearest_on_run(const OleRun& r, V2 q) {
  NearestRunPoint best;
  best.dist = 1e30;
  for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
    V2 a = r.pts[i], b = r.pts[i + 1];
    V2 ab = b - a;
    double l2 = len2(ab);
    double t = l2 > 1e-12 ? clampd(dot(q - a, ab) / l2, 0.0, 1.0) : 0.0;
    V2 p = a + ab * t;
    double d2 = len2(q - p);
    if (d2 < best.dist * best.dist || best.dist > 1e20) {
      best.dist = std::sqrt(d2);
      best.s = r.arc[i] + (r.arc[i + 1] - r.arc[i]) * t;
      best.p = p;
      best.tangent = norm(ab);
    }
  }
  return best;
}

std::vector<double> station_arclens(double len) {
  std::vector<double> out;
  if (len < 1.0) return out;
  if (len <= 8.0) {
    out.push_back(0.5 * len);
    return out;
  }
  double s = 2.0;
  while (s <= len - 2.0) {
    out.push_back(s);
    s += 55.0;
  }
  double last = len - 2.0;
  double gap_thresh = len < 55.0 ? 4.0 : 20.0;
  if (out.empty() || last - out.back() > gap_thresh) out.push_back(last);
  return out;
}

bool in_corridor(const Ctx& c, V2 p, double margin) {
  DrivenLine::Hit h = c.line->project(LocalPoint{p.x, p.y});
  return h.s >= c.s_min - margin && h.s <= c.s_max + margin && h.dist <= c.t_max + margin;
}

bool point_in_tunnel_span(const Ctx& c, V2 p) {
  DrivenLine::Hit h = c.line->project(LocalPoint{p.x, p.y});
  for (const RailSpan& t : c.tunnels) {
    if (h.s < t.s0 - 1.5 || h.s > t.s1 + 1.5) continue;
    if (h.dist <= scenery_const::tunnelHalf(t.half_w) + 0.8) return true;
  }
  return false;
}

bool point_in_bridge_span(const Ctx& c, V2 p) {
  DrivenLine::Hit h = c.line->project(LocalPoint{p.x, p.y});
  for (const RailSpan& b : c.bridges) {
    if (h.s < b.s0 - 1.0 || h.s > b.s1 + 1.0) continue;
    double hw = b.half_w > 0.0 ? b.half_w : scenery_const::kDeckHalfW;
    if (h.dist <= hw + 0.8) return true;
  }
  return false;
}

// A support cross-section: one track of the group at this station.
struct TrackSec {
  int run = -1;
  double s = 0.0;
  V2 pos{0, 0};
  V2 tangent{1, 0};
  double lat = 0.0;
  double y = 0.0;
  bool tunnel = false;
  bool bridge = false;
  bool terminal = false;
  double stagger = 0.22;
};

struct SupportPoint {
  double s = 0.0;
  V2 pos{0, 0};
  double y = 0.0;
  double stagger = 0.22;
  bool handled = false;
};

struct SupportCounts {
  int masts = 0;
  int portals = 0;
  int twin = 0;
  int tunnel_supports = 0;
  int spans = 0;
};

bool mast_ok(const Ctx& c, V2 base) {
  if (!std::isfinite(base.x) || !std::isfinite(base.y)) return false;
  if (!c.in_win(base, 0.0)) return false;
  if (c.track_dist(base) < c.opt->clearance_half_m + 0.32) return false;
  if (c.building_grid.inside(base) || c.water_grid.inside(base)) return false;
  if (c.road_grid.nearest(base) < 0.5) return false;
  if (c.on_platform(base)) return false;
  if (point_in_tunnel_span(c, base) || point_in_bridge_span(c, base)) return false;
  return true;
}

// H-section steel mast on a concrete footing, from ground to top.
void add_mast(Mesh& m, V2 base, double gy, double top, double& out_ry) {
  Col steel{0.58f, 0.61f, 0.64f};
  Col steel_d{0.47f, 0.50f, 0.53f};
  Col conc{0.59f, 0.58f, 0.55f};
  double H = clampd(top - gy, 3.0, 13.0);
  Vec3 u{1, 0, 0}, w{0, 0, 1};
  Vec3 c = V3(base, gy + 0.05);
  box(m, c, u, UP, w, 0.20, 0.36, 0.20, conc);
  box(m, V3(base, gy + 0.45), u, UP, w, 0.17, 0.045, 0.17, steel_d);
  double y0 = gy - 0.25, y1 = gy + H;
  double mid = 0.5 * (y0 + y1), half = 0.5 * (y1 - y0);
  // Two flanges along the track and a web between them make the H section.
  box(m, V3(base + V2{0.075, 0}, mid), u, UP, w, 0.020, half, 0.085, steel);
  box(m, V3(base + V2{-0.075, 0}, mid), u, UP, w, 0.020, half, 0.085, steel);
  box(m, V3(base, mid), u, UP, w, 0.075, half, 0.018, steel_d);
  // Cap plate.
  box(m, V3(base, gy + H + 0.025), u, UP, w, 0.10, 0.025, 0.10, steel_d);
  out_ry = gy + H;
}

void add_insulator(Mesh& m, Vec3 p, Vec3 axis, double len = 0.24) {
  Col ins{0.42f, 0.23f, 0.15f};
  Vec3 u = norm3(axis);
  Vec3 w = cross3(u, UP);
  if (len3(w) < 1e-4) w = Vec3{1, 0, 0};
  w = norm3(w);
  Vec3 v = norm3(cross3(w, u));
  box(m, p, u, v, w, len * 0.5, 0.075, 0.075, ins);
}

// Registration arm, cantilever tubes and insulators from a mast base to one
// track's messenger and contact wire points.
void add_cantilever_set(Mesh& m, V2 base, double gy, double mast_top, V2 track_pos, double track_y, V2 side_dir,
                        double stagger, bool terminal) {
  (void)gy;
  Col tube{0.44f, 0.47f, 0.50f};
  Col tube_d{0.34f, 0.37f, 0.40f};
  V2 right = perp_right(norm(track_pos - base));
  (void)side_dir;
  double contact_h = 5.3, messenger_h = 6.5;
  V2 contact_p = track_pos + right * stagger;
  V2 messenger_p = track_pos;
  double y_top = std::min(mast_top, track_y + 7.35);
  // Top tube from the mast to the messenger clamp above the track.
  Vec3 mast_top_pt = V3(base + norm(track_pos - base) * 0.10, y_top);
  Vec3 mess_pt = V3(messenger_p, track_y + messenger_h);
  beam(m, mast_top_pt, mess_pt, 0.055, 0.065, tube, UP);
  add_insulator(m, add(mast_top_pt, mul(sub(mess_pt, mast_top_pt), 0.16)), sub(mess_pt, mast_top_pt), 0.26);
  // Diagonal stay from lower on the mast to the outer third of the top tube.
  Vec3 stay_mast = V3(base + norm(track_pos - base) * 0.10, track_y + 5.55);
  Vec3 stay_in = add(mast_top_pt, mul(sub(mess_pt, mast_top_pt), 0.55));
  beam(m, stay_mast, stay_in, 0.045, 0.050, tube_d, UP);
  add_insulator(m, add(stay_mast, mul(sub(stay_in, stay_mast), 0.20)), sub(stay_in, stay_mast), 0.22);
  // Registration arm from the messenger clamp down to the contact wire point.
  Vec3 bracket = V3(messenger_p - right * (stagger >= 0.0 ? 0.05 : -0.05), track_y + messenger_h - 0.10);
  Vec3 contact_pt = V3(contact_p, track_y + contact_h);
  beam(m, bracket, contact_pt, 0.032, 0.036, tube, UP);
  add_insulator(m, add(bracket, mul(sub(contact_pt, bracket), 0.25)), sub(contact_pt, bracket), 0.18);
  // Steady arm gives the contact wire its support triangle.
  Vec3 steady_mast = add(bracket, Vec3{0, -0.35, 0});
  beam(m, steady_mast, add(contact_pt, Vec3{0, 0.04, 0}), 0.025, 0.030, tube_d, UP);
  if (terminal) {
    // Auto-tensioning balance weights hanging beside the mast.
    V2 outward = norm(base - track_pos);
    V2 wp = base + outward * 0.42;
    double wtop = track_y + 2.65, wbot = track_y + 0.85;
    beam(m, V3(base, wtop + 0.55), V3(wp, wtop + 0.35), 0.06, 0.07, tube_d, UP);
    box(m, V3(wp, 0.5 * (wtop + wbot)), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.028, 0.5 * (wtop - wbot), 0.028,
        Col{0.26f, 0.28f, 0.30f});
    Col weight{0.37f, 0.39f, 0.41f};
    for (int k = 0; k < 5; ++k) {
      double y = wbot + 0.16 + 0.26 * k;
      box(m, V3(wp, y), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.19, 0.085, 0.14, weight);
    }
    box(m, V3(wp, wtop + 0.08), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.16, 0.03, 0.12, Col{0.30f, 0.32f, 0.34f});
  }
}

void add_roof_support(Mesh& m, const TrackSec& t, double stagger) {
  // Fixed roof support inside a real electrified tunnel: a short bracket from
  // the arch down to the messenger and a registration arm to the contact wire.
  Col tube{0.38f, 0.41f, 0.44f};
  V2 right = perp_right(t.tangent);
  double roof_y = t.y + 6.85;
  V2 mess_p = t.pos;
  V2 contact_p = t.pos + right * stagger;
  Vec3 roof_pt = V3(mess_p, roof_y);
  Vec3 mess_pt = V3(mess_p, t.y + 6.45);
  beam(m, roof_pt, mess_pt, 0.055, 0.065, tube, UP);
  add_insulator(m, add(roof_pt, mul(sub(mess_pt, roof_pt), 0.30)), sub(mess_pt, roof_pt), 0.20);
  Vec3 contact_pt = V3(contact_p, t.y + 5.3);
  beam(m, add(mess_pt, Vec3{0, -0.08, 0}), contact_pt, 0.030, 0.034, tube, UP);
  // Small roof anchor plate visible against the dark lining.
  box(m, V3(mess_p, roof_y + 0.02), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.16, 0.035, 0.12, Col{0.30f, 0.32f, 0.34f});
}

void add_portal(Mesh& m, V2 left_base, V2 right_base, double gy_l, double gy_r, const std::vector<TrackSec>& tracks,
                bool terminal) {
  double max_y = -1e30;
  for (const TrackSec& t : tracks) max_y = std::max(max_y, t.y);
  double beam_y = max_y + 7.15;
  double ry_l = 0, ry_r = 0;
  add_mast(m, left_base, gy_l, beam_y + 0.35, ry_l);
  add_mast(m, right_base, gy_r, beam_y + 0.35, ry_r);
  (void)ry_l;
  (void)ry_r;
  Col beam_c{0.46f, 0.49f, 0.52f};
  Col tube{0.40f, 0.43f, 0.46f};
  Vec3 A = V3(left_base, beam_y), B = V3(right_base, beam_y);
  beam(m, A, B, 0.16, 0.26, beam_c, UP);
  // Lattice chords and end plates make the portal beam read as a built truss.
  beam(m, add(A, Vec3{0, 0.15, 0}), add(B, Vec3{0, 0.15, 0}), 0.20, 0.055, beam_c, UP);
  beam(m, add(A, Vec3{0, -0.15, 0}), add(B, Vec3{0, -0.15, 0}), 0.20, 0.055, beam_c, UP);
  V2 span_v = right_base - left_base;
  double span_l = len(span_v);
  int bays = std::max(2, (int)std::round(span_l / 2.6));
  V2 dir = norm(span_v);
  for (int k = 1; k < bays; ++k) {
    V2 q = left_base + dir * (span_l * (double)k / (double)bays);
    box(m, V3(q, beam_y), Vec3{dir.x, 0, -dir.y}, UP, Vec3{-dir.y, 0, -dir.x}, 0.035, 0.14, 0.05,
        Col{0.40f, 0.43f, 0.46f});
  }
  for (const TrackSec& t : tracks) {
    V2 right = perp_right(t.tangent);
    double stagger = t.stagger;
    V2 mess_p = t.pos;
    V2 contact_p = t.pos + right * stagger;
    Vec3 beam_pt = V3(mess_p, beam_y - 0.16);
    Vec3 mess_pt = V3(mess_p, t.y + 6.5);
    beam(m, beam_pt, mess_pt, 0.055, 0.065, tube, UP);
    add_insulator(m, add(beam_pt, mul(sub(mess_pt, beam_pt), 0.22)), sub(mess_pt, beam_pt), 0.24);
    Vec3 bracket = V3(mess_p, t.y + 6.38);
    Vec3 contact_pt = V3(contact_p, t.y + 5.3);
    beam(m, bracket, contact_pt, 0.032, 0.036, tube, UP);
    add_insulator(m, add(bracket, mul(sub(contact_pt, bracket), 0.22)), sub(contact_pt, bracket), 0.18);
    beam(m, V3(mess_p, t.y + 6.05), contact_pt, 0.026, 0.030, tube, UP);
    if (terminal) {
      // Tensioning weights on the nearest portal leg for terminal supports.
      V2 near_base = (std::fabs(t.pos.x - left_base.x) + std::fabs(t.pos.y - left_base.y) <
                      std::fabs(t.pos.x - right_base.x) + std::fabs(t.pos.y - right_base.y))
                         ? left_base
                         : right_base;
      V2 outward = norm(near_base - t.pos);
      V2 wp = near_base + outward * 0.42;
      double wtop = t.y + 2.65, wbot = t.y + 0.85;
      beam(m, V3(near_base, wtop + 0.55), V3(wp, wtop + 0.35), 0.06, 0.07, Col{0.34f, 0.37f, 0.40f}, UP);
      box(m, V3(wp, 0.5 * (wtop + wbot)), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.028, 0.5 * (wtop - wbot), 0.028,
          Col{0.26f, 0.28f, 0.30f});
      for (int k = 0; k < 5; ++k) {
        double y = wbot + 0.16 + 0.26 * k;
        box(m, V3(wp, y), Vec3{1, 0, 0}, UP, Vec3{0, 0, 1}, 0.19, 0.085, 0.14, Col{0.37f, 0.39f, 0.41f});
      }
    }
  }
}

void add_support(Ctx& c, Mesh& sm, const std::vector<TrackSec>& secs_in, bool owned, SupportCounts& sc) {
  if (secs_in.empty()) return;
  std::vector<TrackSec> normal, tunnels;
  for (const TrackSec& t : secs_in) {
    if (t.tunnel) tunnels.push_back(t);
    else if (!t.bridge) normal.push_back(t);
  }
  if (owned) {
    for (const TrackSec& t : tunnels) {
      add_roof_support(sm, t, t.stagger);
      sc.tunnel_supports++;
    }
  }
  if (normal.empty()) return;
  std::sort(normal.begin(), normal.end(), [](const TrackSec& a, const TrackSec& b) { return a.lat < b.lat; });
  const V2 spine_t = normal[0].tangent;  // all tracks in a station are near parallel
  V2 r0 = perp_right(spine_t);
  double clearance = c.opt->clearance_half_m;
  bool terminal = false;
  for (const TrackSec& t : normal) terminal = terminal || t.terminal;

  if (normal.size() == 1) {
    const TrackSec& t = normal[0];
    double best_l = 0;
    V2 best_base{0, 0};
    bool found = false;
    // Alternate the mast side along the line, then fall back to the other side.
    static const int sides[2] = {-1, 1};
    int first = ((sc.masts + sc.twin) & 1) ? 1 : 0;
    for (int attempt = 0; attempt < 2 && !found; ++attempt) {
      int side = sides[(first + attempt) & 1];
      for (double l = clearance + 0.35; l <= clearance + 3.9; l += 0.35) {
        V2 cand = t.pos + r0 * (side * l);
        if (mast_ok(c, cand)) {
          found = true;
          best_l = l;
          best_base = cand;
          break;
        }
      }
    }
    if (!found) return;
    if (!owned) return;
    double gy = c.ground(best_base);
    double top = t.y + 7.8;
    double mast_top = 0;
    add_mast(sm, best_base, gy, top, mast_top);
    add_cantilever_set(sm, best_base, gy, mast_top, t.pos, t.y, norm(t.pos - best_base), t.stagger, terminal);
    c.check_clearance(best_base, 0.20, "catenary mast");
    sc.masts++;
    (void)best_l;
    return;
  }

  // Two or more parallel tracks: portal across all tracks, or twin cantilevers
  // for a double track when one side has no room for a mast.
  const TrackSec& left = normal.front();
  const TrackSec& right = normal.back();
  double l_left = 0, l_right = 0;
  V2 base_left{0, 0}, base_right{0, 0};
  bool ok_left = false, ok_right = false;
  for (double l = clearance + 0.35; l <= clearance + 4.8 && !ok_left; l += 0.35) {
    V2 cand = left.pos - r0 * l;
    if (mast_ok(c, cand)) { ok_left = true; l_left = l; base_left = cand; }
  }
  // Try the right side of the rightmost track.
  for (double l = clearance + 0.35; l <= clearance + 4.8 && !ok_right; l += 0.35) {
    V2 cand = right.pos + r0 * l;
    if (mast_ok(c, cand)) { ok_right = true; l_right = l; base_right = cand; }
  }
  (void)l_left;
  (void)l_right;
  if (ok_left && ok_right) {
    if (!owned) return;
    // Portal: both masts and a beam across every track.
    double gy_l = c.ground(base_left), gy_r = c.ground(base_right);
    add_portal(sm, base_left, base_right, gy_l, gy_r, normal, terminal);
    c.check_clearance(base_left, 0.20, "catenary mast");
    c.check_clearance(base_right, 0.20, "catenary mast");
    sc.masts += 2;
    sc.portals++;
    return;
  }
  if (normal.size() != 2) return;
  // Twin cantilever from one side for a two-track line.
  bool use_left = ok_left;
  V2 mast_base = use_left ? base_left : base_right;
  if (!ok_left && !ok_right) return;
  if (!owned) return;
  double gy = c.ground(mast_base);
  double top = std::max(left.y, right.y) + 7.8;
  double mast_top = 0;
  add_mast(sm, mast_base, gy, top, mast_top);
  for (const TrackSec& t : normal) {
    double d = len(t.pos - mast_base);
    if (d > 12.0) continue;
    add_cantilever_set(sm, mast_base, gy, mast_top, t.pos, t.y, norm(t.pos - mast_base), t.stagger, terminal);
  }
  c.check_clearance(mast_base, 0.20, "catenary mast");
  sc.masts++;
  sc.twin++;
}

}  // namespace

void build_catenary(Ctx& c) {
  SceneryCounts& cnt = c.sc->counts;
  Mesh& sm = c.sc->signal_mesh;
  const std::vector<LineFeature>& rail_ways = c.all_rail_ways ? *c.all_rail_ways : c.data->rail_ways;

  // ------------------------------------------------------------ OSM ways
  std::vector<OleWay> ways;
  for (const LineFeature& lf : rail_ways) {
    if (!way_electrified(lf)) continue;
    if (lf.points.size() < 2) continue;
    OleWay w;
    w.lf = &lf;
    w.id = lf.id;
    w.tunnel = lf.tunnel;
    w.bridge = lf.bridge;
    w.pts.reserve(lf.points.size());
    for (const LatLon& ll : lf.points) {
      LocalPoint lp = c.proj->to_local(ll);
      w.pts.push_back({lp.x, lp.north});
    }
    // Collapse duplicate consecutive points.
    std::vector<V2> u;
    for (const V2& p : w.pts)
      if (u.empty() || len2(p - u.back()) > 1e-4) u.push_back(p);
    w.pts = std::move(u);
    if (w.pts.size() < 2) continue;
    ways.push_back(std::move(w));
  }

  // Count electrified ways that touch the loaded corridor. Each way belongs to
  // the tile that owns the route-s of its first point, so the sum is one per way.
  std::vector<int> way_run(ways.size(), -1);
  std::vector<char> way_touches(ways.size(), 0);
  {
    for (size_t wi = 0; wi < ways.size(); ++wi) {
      const OleWay& w = ways[wi];
      bool touches = false;
      for (size_t i = 0; i + 1 < w.pts.size() && !touches; ++i) {
        V2 mid = (w.pts[i] + w.pts[i + 1]) * 0.5;
        if (in_corridor(c, w.pts[i], 0.0) || in_corridor(c, mid, 0.0)) touches = true;
      }
      if (!touches) continue;
      way_touches[wi] = 1;
      DrivenLine::Hit h = c.line->project(LocalPoint{w.pts[0].x, w.pts[0].y});
      double ref = c.count_s(h.s);
      if (c.owned(ref)) cnt.electrified_ways++;
    }
  }

  if (ways.empty()) return;

  // ------------------------------------------------------------ merge runs
  const size_t nw = ways.size();
  // Endpoint buckets with 2 m cells; OSM node positions are shared exactly, a
  // small tolerance joins ways that were split by nearby nodes.
  std::unordered_map<long long, std::vector<std::pair<int, int>>> ebc;
  auto ekey = [](V2 p) {
    int x = (int)std::floor(p.x / 2.0), y = (int)std::floor(p.y / 2.0);
    return ((long long)x << 32) ^ (long long)(unsigned int)y;
  };
  auto add_end = [&](int wi, int end) {
    ebc[ekey(ways[(size_t)wi].pts[end == 0 ? 0 : ways[(size_t)wi].pts.size() - 1])].push_back({wi, end});
  };
  for (size_t wi = 0; wi < nw; ++wi) {
    add_end((int)wi, 0);
    add_end((int)wi, 1);
  }
  auto neighbours = [&](int wi, int end) {
    std::vector<std::pair<int, int>> out;
    const std::vector<V2>& p = ways[(size_t)wi].pts;
    V2 q = p[end == 0 ? 0 : p.size() - 1];
    int bx = (int)std::floor(q.x / 2.0), by = (int)std::floor(q.y / 2.0);
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy) {
        auto it = ebc.find(((long long)(bx + dx) << 32) ^ (long long)(unsigned int)(by + dy));
        if (it == ebc.end()) continue;
        for (const auto& e : it->second) {
          if (e.first == wi) continue;
          const std::vector<V2>& op = ways[(size_t)e.first].pts;
          V2 oq = op[e.second == 0 ? 0 : op.size() - 1];
          if (len(q - oq) <= 1.7) out.push_back(e);
        }
      }
    return out;
  };

  std::vector<char> visited(nw, 0);
  std::vector<OleRun> runs;

  auto append_way = [&](OleRun& r, int wi, int start_end) {
    const OleWay& w = ways[(size_t)wi];
    bool rev = start_end != 0;
    size_t n = w.pts.size();
    auto P = [&](size_t k) { return rev ? w.pts[n - 1 - k] : w.pts[k]; };
    for (size_t k = 0; k < n; ++k) {
      V2 p = P(k);
      if (r.pts.empty()) {
        r.pts.push_back(p);
      } else if (len2(p - r.pts.back()) > 1e-4) {
        r.seg_tunnel.push_back(w.tunnel ? 1 : 0);
        r.seg_bridge.push_back(w.bridge ? 1 : 0);
        r.pts.push_back(p);
      }
      if (k == 0 && r.pts.size() == 1) {}  // first point added
    }
    r.way_ids.push_back(w.id);
  };

  auto follow = [&](int wi, int start_end) {
    OleRun r;
    int cur_w = wi, cur_end = start_end;
    while (cur_w >= 0 && !visited[(size_t)cur_w]) {
      visited[(size_t)cur_w] = 1;
      append_way(r, cur_w, cur_end);
      const OleWay& w = ways[(size_t)cur_w];
      int other = 1 - cur_end;
      const std::vector<V2>& p = w.pts;
      V2 pe = p[other == 0 ? 0 : p.size() - 1];
      V2 pin = p[other == 0 ? 1 : p.size() - 2];
      V2 incoming = norm(pe - pin);
      auto cand = neighbours(cur_w, other);
      int next_w = -1, next_end = 0;
      double best_dot = 0.72;  // allow a bend up to about 44 degrees
      for (const auto& e : cand) {
        if (visited[(size_t)e.first]) continue;
        const std::vector<V2>& op = ways[(size_t)e.first].pts;
        V2 op_end = op[e.second == 0 ? 0 : op.size() - 1];
        V2 op_in = op[e.second == 0 ? 1 : op.size() - 2];
        V2 out_dir = norm(op_in - op_end);  // into the candidate way
        double d = dot(incoming, out_dir);
        if (len(op_end - pe) <= 1.7 && d > best_dot) {
          best_dot = d;
          next_w = e.first;
          next_end = e.second;
        }
      }
      cur_w = next_w;
      cur_end = next_end;
    }
    if (r.pts.size() >= 2) runs.push_back(std::move(r));
  };

  // Open chains first (degree one endpoints), then loops and leftovers.
  for (size_t wi = 0; wi < nw; ++wi) {
    if (visited[wi]) continue;
    const OleWay& w = ways[wi];
    bool closed = len2(w.pts.front() - w.pts.back()) < 1.0;
    if (closed) continue;
    for (int e = 0; e < 2; ++e) {
      if (visited[wi]) break;
      if (neighbours((int)wi, e).empty()) follow((int)wi, e);
    }
  }
  for (size_t wi = 0; wi < nw; ++wi) {
    if (!visited[wi]) follow((int)wi, 0);
  }

  // Arclengths and corridors.
  auto compute_arc = [&](OleRun& r) {
    r.arc.assign(r.pts.size(), 0.0);
    for (size_t i = 1; i < r.pts.size(); ++i) r.arc[i] = r.arc[i - 1] + len(r.pts[i] - r.pts[i - 1]);
    r.len = r.arc.empty() ? 0.0 : r.arc.back();
  };
  for (OleRun& r : runs) compute_arc(r);

  // Keep runs that touch the corridor. Also record which run each way ended in
  // (for the covered-way counter below): map way id to run index.
  std::vector<OleRun> active;
  active.reserve(runs.size());
  std::unordered_map<long long, int> way_to_run;
  for (OleRun& r : runs) {
    bool touches = false;
    for (size_t i = 0; i + 1 < r.pts.size() && !touches; ++i) {
      V2 mid = (r.pts[i] + r.pts[i + 1]) * 0.5;
      if (in_corridor(c, r.pts[i], 0.0) || in_corridor(c, mid, 0.0)) touches = true;
    }
    if (!touches) continue;
    int idx = (int)active.size();
    for (long long wid : r.way_ids) way_to_run[wid] = idx;
    active.push_back(std::move(r));
  }
  for (size_t wi = 0; wi < ways.size(); ++wi) {
    auto it = way_to_run.find(ways[wi].id);
    if (it != way_to_run.end()) way_run[wi] = it->second;
  }

  // ------------------------------------------------------------ track heights
  TrackYGrid tgrid;
  for (size_t ti = 0; ti < c.tracks.size(); ++ti) {
    if (ti >= c.track_y.size()) continue;
    const std::vector<V2>& tr = c.tracks[ti];
    const std::vector<double>& ty = c.track_y[ti];
    if (tr.size() < 2 || ty.size() != tr.size()) continue;
    for (size_t i = 0; i + 1 < tr.size(); ++i) tgrid.add(tr[i], tr[i + 1], ty[i], ty[i + 1]);
  }

  auto rail_y_at = [&](const OleRun& r, double s, V2* out_pos = nullptr, V2* out_tan = nullptr) {
    V2 p = run_pos(r, s, out_tan);
    if (out_pos) *out_pos = p;
    double y = 0.0;
    if (tgrid.nearest(p, 13.0, &y)) return y;
    DrivenLine::Hit h = c.line->project(LocalPoint{p.x, p.y});
    if (h.dist <= 30.0) return c.rail_y(clampd(h.s, 0.0, c.line->length()));
    return c.ground(p) + 0.5;
  };

  // ------------------------------------------------------------ groups
  const int na = (int)active.size();
  std::vector<int> parent((size_t)na);
  for (int i = 0; i < na; ++i) parent[(size_t)i] = i;
  auto findp = [&](int x) {
    while (parent[(size_t)x] != x) {
      parent[(size_t)x] = parent[(size_t)parent[(size_t)x]];
      x = parent[(size_t)x];
    }
    return x;
  };
  auto unit = [&](int a, int b) {
    a = findp(a);
    b = findp(b);
    if (a != b) parent[(size_t)b] = a;
  };

  auto bbox_of = [](const OleRun& r, V2& lo, V2& hi) {
    lo = {1e30, 1e30};
    hi = {-1e30, -1e30};
    for (const V2& p : r.pts) {
      lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
      hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
    }
  };
  auto parallel_close = [&](const OleRun& a, const OleRun& b) {
    if (std::min(a.len, b.len) < 18.0) return false;
    const OleRun& shortr = a.len <= b.len ? a : b;
    const OleRun& longr = a.len <= b.len ? b : a;
    double step = std::max(8.0, shortr.len / 80.0);
    int ns = std::min(100, std::max(4, (int)std::ceil(shortr.len / step)));
    double close_len = 0.0;
    double ds = shortr.len / (double)ns;
    for (int k = 0; k <= ns; ++k) {
      double s = shortr.len * (double)k / (double)ns;
      V2 p = run_pos(shortr, s);
      NearestRunPoint q = nearest_on_run(longr, p);
      if (q.dist >= 1.8 && q.dist <= 9.5) {
        V2 tan_a;
        run_pos(shortr, s, &tan_a);
        if (std::fabs(dot(tan_a, q.tangent)) >= 0.78) close_len += ds;
      }
    }
    return close_len >= 28.0 && close_len >= 0.22 * std::min(a.len, b.len);
  };

  std::vector<V2> rlo(active.size()), rhi(active.size());
  for (int i = 0; i < na; ++i) bbox_of(active[(size_t)i], rlo[(size_t)i], rhi[(size_t)i]);
  for (int i = 0; i < na; ++i) {
    for (int j = i + 1; j < na; ++j) {
      if (rlo[(size_t)i].x > rhi[(size_t)j].x + 10.0 || rhi[(size_t)i].x < rlo[(size_t)j].x - 10.0 ||
          rlo[(size_t)i].y > rhi[(size_t)j].y + 10.0 || rhi[(size_t)i].y < rlo[(size_t)j].y - 10.0)
        continue;
      if (parallel_close(active[(size_t)i], active[(size_t)j])) unit(i, j);
    }
  }
  std::unordered_map<int, std::vector<int>> groups;
  for (int i = 0; i < na; ++i) groups[findp(i)].push_back(i);

  // Per-run wire support points, collected from every tile-visible group
  // station; the tile that owns a mast builds it, and the tile that owns a span
  // midpoint builds the wires.
  std::vector<std::vector<SupportPoint>> supports((size_t)na);
  SupportCounts sc;

  auto add_support_point = [&](int run, double s, bool handled) {
    if (run < 0 || (size_t)run >= active.size()) return;
    V2 p, tan;
    double y = rail_y_at(active[(size_t)run], s, &p, &tan);
    SupportPoint sp;
    sp.s = s;
    sp.pos = p;
    sp.y = y;
    sp.stagger = ((long long)std::floor(s / 55.0) & 1LL) ? 0.22 : -0.22;
    sp.handled = handled;
    supports[(size_t)run].push_back(sp);
  };

  for (auto& g : groups) {
    std::vector<int>& mem = g.second;
    // Longest run is the spine, so its station grid covers the whole group.
    int spine = mem[0];
    for (int m : mem)
      if (active[(size_t)m].len > active[(size_t)spine].len) spine = m;
    const OleRun& sr = active[(size_t)spine];
    std::vector<double> sts = station_arclens(sr.len);
    for (double ss : sts) {
      V2 ps, ts;
      run_pos(sr, ss, &ts);
      ps = run_pos(sr, ss);
      V2 r0 = perp_right(ts);
      std::vector<TrackSec> secs;
      auto add_sec = [&](int ri, double s, V2 p, V2 tan, double lat, bool terminal) {
        TrackSec t;
        t.run = ri;
        t.s = s;
        t.pos = p;
        t.tangent = tan;
        t.lat = lat;
        t.y = rail_y_at(active[(size_t)ri], s);
        t.tunnel = run_flag_at(active[(size_t)ri], s, true) != 0 || point_in_tunnel_span(c, p);
        t.bridge = run_flag_at(active[(size_t)ri], s, false) != 0 || point_in_bridge_span(c, p);
        t.terminal = terminal;
        t.stagger = ((long long)std::floor(s / 55.0) & 1LL) ? 0.22 : -0.22;
        secs.push_back(t);
      };
      {
        double sl = active[(size_t)spine].len;
        add_sec(spine, ss, ps, ts, 0.0, ss <= 9.0 || ss >= sl - 9.0);
      }
      for (int m : mem) {
        if (m == spine) continue;
        NearestRunPoint np = nearest_on_run(active[(size_t)m], ps);
        if (np.dist > 21.0) continue;
        V2 off = np.p - ps;
        double lat = dot(off, r0);
        double lng = dot(off, ts);
        if (std::fabs(lat) > 19.0 || std::fabs(lng) > 3.5) continue;
        if (std::fabs(lat) < 1.5) continue;  // duplicate geometry on the same track
        if (std::fabs(dot(np.tangent, ts)) < 0.68) continue;
        double ml = active[(size_t)m].len;
        add_sec(m, np.s, np.p, np.tangent, lat, np.s <= 9.0 || np.s >= ml - 9.0);
      }
      // Skip stations where even the tracks are outside the loaded ground.
      bool any_corr = false;
      for (const TrackSec& t : secs)
        if (in_corridor(c, t.pos, 8.0)) { any_corr = true; break; }
      if (!any_corr) continue;
      // Keep a support point on every track in or near the corridor.
      for (const TrackSec& t : secs) {
        if (in_corridor(c, t.pos, 45.0)) add_support_point(t.run, t.s, true);
      }
      DrivenLine::Hit h = c.line->project(LocalPoint{ps.x, ps.y});
      double hs = c.count_s(h.s);
      bool owned = c.owned(hs) && h.dist <= c.t_max + 8.0;
      if (owned) {
        std::vector<TrackSec> build_secs;
        for (const TrackSec& t : secs)
          if (in_corridor(c, t.pos, 2.0)) build_secs.push_back(t);
        add_support(c, sm, build_secs, true, sc);
      }
    }
  }

  // Let a group member that sticks out past the spine get its own supports,
  // and make sure every active run has supports if it is inside the corridor.
  // Support lists must be identical in every tile so wires cross tile seams
  // without gaps; only the tile that owns a support builds its mast.
  for (int ri = 0; ri < na; ++ri) {
    OleRun& r = active[(size_t)ri];
    auto& sp = supports[(size_t)ri];
    auto sort_dedup = [&]() {
      std::sort(sp.begin(), sp.end(), [](const SupportPoint& a, const SupportPoint& b) { return a.s < b.s; });
      std::vector<SupportPoint> out;
      for (const SupportPoint& p : sp) {
        if (out.empty() || (p.s - out.back().s) > 2.5) {
          out.push_back(p);
        } else if (out.back().handled == false && p.handled) {
          // Same post already handled by a group station.
          double keep_stagger = out.back().stagger;
          out.back() = p;
          out.back().stagger = keep_stagger;
        }
      }
      sp.swap(out);
    };
    sort_dedup();
    bool in_start = in_corridor(c, run_pos(r, 0.0), 2.0);
    bool in_end = in_corridor(c, run_pos(r, r.len), 2.0);
    auto has_near = [&](double s, double tol) {
      for (const SupportPoint& p : sp)
        if (std::fabs(p.s - s) <= tol) return true;
      return false;
    };
    if (sp.empty()) {
      if (in_start || in_end || in_corridor(c, run_pos(r, 0.5 * r.len), 2.0)) {
        for (double s : station_arclens(r.len)) add_support_point(ri, s, false);
      }
    } else {
      if (in_start && !has_near(2.0, 14.0)) {
        double s = sp.front().s;
        while (s - 55.0 >= 2.0) { s -= 55.0; add_support_point(ri, s, false); }
        if (!has_near(2.0, 6.0)) add_support_point(ri, 2.0, false);
      }
      if (in_end && !has_near(r.len - 2.0, 14.0)) {
        double s = sp.back().s;
        while (s + 55.0 <= r.len - 2.0) { s += 55.0; add_support_point(ri, s, false); }
        if (!has_near(r.len - 2.0, 6.0)) add_support_point(ri, r.len - 2.0, false);
      }
    }
    sort_dedup();
  }

  // Build tail and endpoint anchor supports that no group station handled, as
  // single-track masts in the tile that owns them. The support point itself
  // stays in every tile's list so wires are continuous across tile seams.
  for (int ri = 0; ri < na; ++ri) {
    OleRun& r = active[(size_t)ri];
    for (SupportPoint& sp : supports[(size_t)ri]) {
      if (sp.handled) continue;
      if (!in_corridor(c, sp.pos, 2.0)) continue;
      DrivenLine::Hit h = c.line->project(LocalPoint{sp.pos.x, sp.pos.y});
      if (!c.owned(c.count_s(h.s))) continue;
      TrackSec t;
      t.run = ri;
      t.s = sp.s;
      t.pos = sp.pos;
      V2 tan;
      run_pos(r, sp.s, &tan);
      t.tangent = tan;
      t.lat = 0.0;
      t.y = sp.y;
      t.tunnel = run_flag_at(r, sp.s, true) != 0 || point_in_tunnel_span(c, sp.pos);
      t.bridge = run_flag_at(r, sp.s, false) != 0 || point_in_bridge_span(c, sp.pos);
      t.terminal = sp.s <= 9.0 || sp.s >= r.len - 9.0;
      t.stagger = sp.stagger;
      std::vector<TrackSec> one;
      one.push_back(t);
      add_support(c, sm, one, true, sc);
      sp.handled = true;
    }
  }

  // ------------------------------------------------------------ wires
  Col wire_c{0.13f, 0.14f, 0.16f};
  Col drop_c{0.22f, 0.24f, 0.26f};
  const double contact_h = 5.3, messenger_h = 6.5, stagger_a = 0.22;

  for (int ri = 0; ri < na; ++ri) {
    std::vector<SupportPoint>& sp = supports[(size_t)ri];
    if (sp.size() < 2) continue;
    const OleRun& r = active[(size_t)ri];
    (void)stagger_a;
    for (size_t i = 0; i + 1 < sp.size(); ++i) {
      double s0 = sp[i].s, s1 = sp[i + 1].s;
      double span = s1 - s0;
      if (span < 1.0 || span > 240.0) continue;
      V2 pmid = run_pos(r, 0.5 * (s0 + s1));
      DrivenLine::Hit hm = c.line->project(LocalPoint{pmid.x, pmid.y});
      if (hm.s < c.s_min || hm.s > c.s_max || hm.dist > c.t_max + 8.0) continue;
      if (!c.owned(hm.s)) continue;
      int nseg = std::max(2, (int)std::ceil(span / 8.0) + 1);
      std::vector<Vec3> cpts, mpts;
      cpts.reserve((size_t)nseg + 1);
      mpts.reserve((size_t)nseg + 1);
      double sag = 0.38 * std::min(1.0, span / 55.0);
      for (int k = 0; k <= nseg; ++k) {
        double t = (double)k / (double)nseg;
        double s = s0 + span * t;
        V2 p, tan;
        double y = rail_y_at(r, s, &p, &tan);
        V2 right = perp_right(tan);
        double lat_c = sp[i].stagger * (1.0 - t) + sp[i + 1].stagger * t;
        V2 cp = p + right * lat_c;
        cpts.push_back(V3(cp, y + contact_h));
        double my = y + messenger_h - sag * 4.0 * t * (1.0 - t);
        mpts.push_back(V3(p, my));
      }
      for (size_t k = 0; k + 1 < cpts.size(); ++k) {
        beam(sm, cpts[k], cpts[k + 1], 0.022, 0.022, wire_c, UP);
        beam(sm, mpts[k], mpts[k + 1], 0.024, 0.024, wire_c, UP);
      }
      // Droppers between messenger and contact wire.
      int nd = std::max(1, (int)std::floor(span / 9.0));
      for (int d = 1; d <= nd; ++d) {
        double t = (double)d / (double)(nd + 1);
        double s = s0 + span * t;
        V2 p, tan;
        double y = rail_y_at(r, s, &p, &tan);
        V2 right = perp_right(tan);
        double lat_c = sp[i].stagger * (1.0 - t) + sp[i + 1].stagger * t;
        double my = y + messenger_h - sag * 4.0 * t * (1.0 - t);
        double cy = y + contact_h;
        beam(sm, V3(p + right * lat_c, cy), V3(p + right * lat_c, my), 0.014, 0.014, drop_c, UP);
      }
      sc.spans++;
      cnt.ole_spans++;
      cnt.mast_wire_spans++;
    }
  }

  // Electrified ways that got OLE inside the corridor (counted once per way).
  std::vector<char> run_has_ole((size_t)na, 0);
  for (int ri = 0; ri < na; ++ri)
    if (!supports[(size_t)ri].empty()) run_has_ole[(size_t)ri] = 1;
  for (size_t wi = 0; wi < ways.size(); ++wi) {
    if (!way_touches[wi]) continue;
    int ri = way_run[wi];
    if (ri < 0 || !run_has_ole[(size_t)ri]) continue;
    const OleWay& w = ways[wi];
    DrivenLine::Hit h = c.line->project(LocalPoint{w.pts[0].x, w.pts[0].y});
    if (c.owned(c.count_s(h.s))) cnt.electrified_ways_ole++;
  }
  cnt.ole_masts += sc.masts;
  cnt.masts_placed += sc.masts;
  cnt.masts_synthetic += sc.masts;
  cnt.ole_portals += sc.portals;
  cnt.ole_twin_cantilevers += sc.twin;
  cnt.ole_tunnel_supports += sc.tunnel_supports;
}

}  // namespace sc
}  // namespace ow
