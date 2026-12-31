#include "ow/lineside.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "internal.hpp"

namespace ow {

namespace {

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalize(const Vec3& a) {
  double l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
  if (l < 1e-12) return {0, 1, 0};
  return {a.x / l, a.y / l, a.z / l};
}

}  // namespace

void Mesh::clear() {
  positions.clear();
  normals.clear();
  colors.clear();
  indices.clear();
}

std::uint32_t Mesh::add_vertex(const Vec3& p, const Vec3& n, float r, float g, float b, float a) {
  std::uint32_t i = static_cast<std::uint32_t>(positions.size() / 3);
  positions.push_back(static_cast<float>(p.x));
  positions.push_back(static_cast<float>(p.y));
  positions.push_back(static_cast<float>(p.z));
  normals.push_back(static_cast<float>(n.x));
  normals.push_back(static_cast<float>(n.y));
  normals.push_back(static_cast<float>(n.z));
  colors.push_back(r);
  colors.push_back(g);
  colors.push_back(b);
  colors.push_back(a);
  return i;
}

void Mesh::add_tri(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
  indices.push_back(a);
  indices.push_back(b);
  indices.push_back(c);
}

void Mesh::add_quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float cr, float cg,
                    float cb, float ca) {
  Vec3 n = normalize(cross(sub(b, a), sub(c, a)));
  std::uint32_t ia = add_vertex(a, n, cr, cg, cb, ca);
  std::uint32_t ib = add_vertex(b, n, cr, cg, cb, ca);
  std::uint32_t ic = add_vertex(c, n, cr, cg, cb, ca);
  std::uint32_t id = add_vertex(d, n, cr, cg, cb, ca);
  add_tri(ia, ib, ic);
  add_tri(ia, ic, id);
}

void Mesh::add_quad_double(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, float cr,
                           float cg, float cb) {
  add_quad(a, b, c, d, cr, cg, cb);
  add_quad(d, c, b, a, cr, cg, cb);
}

void Mesh::add_box(const Vec3& center, const Vec3& u, const Vec3& v, const Vec3& w, double hu,
                   double hv, double hw, float r, float g, float bl) {
  auto corner = [&](double su, double sv, double sw) {
    return Vec3{center.x + u.x * hu * su + v.x * hv * sv + w.x * hw * sw,
                center.y + u.y * hu * su + v.y * hv * sv + w.y * hw * sw,
                center.z + u.z * hu * su + v.z * hv * sv + w.z * hw * sw};
  };
  Vec3 p000 = corner(-1, -1, -1), p100 = corner(1, -1, -1), p010 = corner(-1, 1, -1),
       p110 = corner(1, 1, -1);
  Vec3 p001 = corner(-1, -1, 1), p101 = corner(1, -1, 1), p011 = corner(-1, 1, 1),
       p111 = corner(1, 1, 1);
  add_quad(p000, p100, p110, p010, r, g, bl);  // -w
  add_quad(p001, p011, p111, p101, r, g, bl);  // +w
  add_quad(p000, p010, p011, p001, r, g, bl);  // -u
  add_quad(p100, p101, p111, p110, r, g, bl);  // +u
  add_quad(p000, p001, p101, p100, r, g, bl);  // -v
  add_quad(p010, p110, p111, p011, r, g, bl);  // +v
}

void Mesh::append(const Mesh& o) {
  std::uint32_t base = static_cast<std::uint32_t>(positions.size() / 3);
  positions.insert(positions.end(), o.positions.begin(), o.positions.end());
  normals.insert(normals.end(), o.normals.begin(), o.normals.end());
  colors.insert(colors.end(), o.colors.begin(), o.colors.end());
  for (std::uint32_t i : o.indices) indices.push_back(base + i);
}

// --- DrivenLine -------------------------------------------------------------
DrivenLine::DrivenLine(std::vector<LatLon> points, const Projection& proj, HeightFn rail_top_at)
    : latlons_(std::move(points)), proj_(&proj), rail_top_at_(std::move(rail_top_at)) {
  pts_.reserve(latlons_.size());
  cum_.reserve(latlons_.size());
  double acc = 0.0;
  for (std::size_t i = 0; i < latlons_.size(); ++i) {
    LocalPoint p = proj.to_local(latlons_[i]);
    if (i > 0) {
      double dx = p.x - pts_.back().x, dy = p.north - pts_.back().north;
      acc += std::sqrt(dx * dx + dy * dy);
    }
    pts_.push_back(p);
    cum_.push_back(acc);
  }
  total_ = acc;
  // Rail top profile at the line's own vertices, smoothed once so DEM noise
  // does not make the rail (and the platforms) bumpy.
  top_.assign(latlons_.size(), 0.0);
  if (rail_top_at_) {
    for (std::size_t i = 0; i < latlons_.size(); ++i) top_[i] = rail_top_at_(latlons_[i]);
    if (latlons_.size() >= 3) {
      std::vector<double> raw = top_;
      for (std::size_t i = 1; i + 1 < raw.size(); ++i)
        top_[i] = 0.25 * raw[i - 1] + 0.5 * raw[i] + 0.25 * raw[i + 1];
    }
  }
  // Hint grid: the segment nearest to each cell centre of the line's bounding
  // box (padded by one cell). project() starts from the hint and walks out.
  if (pts_.size() >= 2) {
    double minx = pts_[0].x, maxx = pts_[0].x, miny = pts_[0].north, maxy = pts_[0].north;
    for (const LocalPoint& p : pts_) {
      minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
      miny = std::min(miny, p.north); maxy = std::max(maxy, p.north);
    }
    gx0_ = minx - gc_;
    gy0_ = miny - gc_;
    gnx_ = std::max(1, (int)std::ceil((maxx - minx) / gc_) + 3);
    gny_ = std::max(1, (int)std::ceil((maxy - miny) / gc_) + 3);
    const long long ncells = (long long)gnx_ * (long long)gny_;
    if (ncells <= 12000000LL) {
      // Fast hint grid (O(cells + segments), not cells x segments): seed the
      // cells near the line with the truly nearest segment, then spread the
      // hint over the rest of the box with a BFS so project() still starts
      // near the line for any point in the bounding box.
      ghint_.assign((size_t)ncells, 0);
      std::vector<float> best((size_t)ncells, -1.0f);
      const double seed_r = 0.75 * gc_;
      for (std::size_t i = 0; i + 1 < pts_.size(); ++i) {
        double ax = pts_[i].x, ay = pts_[i].north, bx = pts_[i + 1].x, by = pts_[i + 1].north;
        int x0 = std::clamp((int)std::floor((std::min(ax, bx) - seed_r - gx0_) / gc_), 0, gnx_ - 1);
        int x1 = std::clamp((int)std::floor((std::max(ax, bx) + seed_r - gx0_) / gc_), 0, gnx_ - 1);
        int y0 = std::clamp((int)std::floor((std::min(ay, by) - seed_r - gy0_) / gc_), 0, gny_ - 1);
        int y1 = std::clamp((int)std::floor((std::max(ay, by) + seed_r - gy0_) / gc_), 0, gny_ - 1);
        double dx = bx - ax, dy = by - ay;
        double len2 = dx * dx + dy * dy;
        for (int cy = y0; cy <= y1; ++cy) {
          for (int cx = x0; cx <= x1; ++cx) {
            double qx = gx0_ + (cx + 0.5) * gc_, qy = gy0_ + (cy + 0.5) * gc_;
            double t = len2 > 1e-12 ? std::clamp(((qx - ax) * dx + (qy - ay) * dy) / len2, 0.0, 1.0) : 0.0;
            double ddx = qx - (ax + dx * t), ddy = qy - (ay + dy * t);
            double d2 = ddx * ddx + ddy * ddy;
            size_t ci = (size_t)cy * (size_t)gnx_ + (size_t)cx;
            if (d2 <= seed_r * seed_r && (best[ci] < 0.0f || d2 < (double)best[ci])) {
              best[ci] = (float)d2;
              ghint_[ci] = (int)i;
            }
          }
        }
      }
      std::vector<int> queue;
      queue.reserve((size_t)ncells);
      for (size_t ci = 0; ci < (size_t)ncells; ++ci)
        if (best[ci] >= 0.0f) queue.push_back((int)ci);
      size_t head = 0;
      while (head < queue.size()) {
        int ci = queue[head++];
        int h = ghint_[(size_t)ci];
        int cx = ci % gnx_, cy = ci / gnx_;
        auto try_push = [&](int nx, int ny) {
          if (nx < 0 || ny < 0 || nx >= gnx_ || ny >= gny_) return;
          size_t ni = (size_t)ny * (size_t)gnx_ + (size_t)nx;
          if (best[ni] >= 0.0f) return;
          best[ni] = 0.0f;
          ghint_[ni] = h;
          queue.push_back((int)ni);
        };
        try_push(cx - 1, cy);
        try_push(cx + 1, cy);
        try_push(cx, cy - 1);
        try_push(cx, cy + 1);
      }
      if (queue.empty()) ghint_.assign((size_t)ncells, 0);
    } else {
      gnx_ = 0;
      gny_ = 0;
      ghint_.clear();
    }
  }
}

DrivenLine::Hit DrivenLine::project(LocalPoint p) const {
  Hit best;
  double best_d2 = 1e30;
  auto test_seg = [&](int i) {
    double ax = pts_[i].x, ay = pts_[i].north;
    double bx = pts_[i + 1].x, by = pts_[i + 1].north;
    double dx = bx - ax, dy = by - ay;
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) return;
    double t = std::clamp(((p.x - ax) * dx + (p.north - ay) * dy) / len2, 0.0, 1.0);
    double fx = ax + dx * t, fy = ay + dy * t;
    double ddx = p.x - fx, ddy = p.north - fy;
    double d2 = ddx * ddx + ddy * ddy;
    if (d2 < best_d2) {
      best_d2 = d2;
      double len = std::sqrt(len2);
      double tx = dx / len, ty = dy / len;
      best.s = cum_[i] + len * t;
      best.foot = {fx, fy};
      best.tx = tx;
      best.ty = ty;
      best.offset = tx * ddy - ty * ddx;  // + = left of travel
      best.dist = std::sqrt(d2);
      best.ok = true;
    }
  };
  const int nseg = (int)pts_.size() - 1;
  if (nseg <= 0) return best;
  int i0 = 0;
  if (gnx_ > 0 && gny_ > 0 && !ghint_.empty()) {
    int cx = std::clamp((int)std::floor((p.x - gx0_) / gc_), 0, gnx_ - 1);
    int cy = std::clamp((int)std::floor((p.north - gy0_) / gc_), 0, gny_ - 1);
    i0 = std::clamp(ghint_[(size_t)cy * gnx_ + cx], 0, nseg - 1);
  }
  test_seg(i0);
  // Walk out along the line on both sides of the hint. A segment whose arc
  // distance from the best foot is more than 2.2 * best.dist + 30 m cannot hold
  // a nearer point: the chord of a railway curve is never much shorter than
  // its arc, and this keeps loops (yards, balloon curves) safe.
  for (int dir = -1; dir <= 1; dir += 2) {
    for (int i = i0 + dir; i >= 0 && i < nseg; i += dir) {
      double sa = cum_[i], sb = cum_[i + 1];
      double gap = 0.0;
      if (sa > best.s) gap = sa - best.s;
      else if (sb < best.s) gap = best.s - sb;
      if (gap > 2.2 * best.dist + 30.0) break;
      test_seg(i);
    }
  }
  return best;
}

LocalPoint DrivenLine::at(double s, double* tx, double* ty) const {
  if (pts_.empty()) return {0, 0};
  if (pts_.size() == 1) return pts_[0];
  s = std::clamp(s, 0.0, total_);
  auto it = std::upper_bound(cum_.begin(), cum_.end(), s);
  std::size_t i = it == cum_.begin() ? 0 : static_cast<std::size_t>(it - cum_.begin() - 1);
  if (i + 1 >= pts_.size()) i = pts_.size() - 2;
  double seg = cum_[i + 1] - cum_[i];
  double t = seg > 1e-9 ? (s - cum_[i]) / seg : 0.0;
  double dx = pts_[i + 1].x - pts_[i].x, dy = pts_[i + 1].north - pts_[i].north;
  double len = std::sqrt(dx * dx + dy * dy);
  if (tx) *tx = len > 1e-9 ? dx / len : 1.0;
  if (ty) *ty = len > 1e-9 ? dy / len : 0.0;
  return {pts_[i].x + dx * t, pts_[i].north + dy * t};
}

double DrivenLine::rail_top_at_s(double s) const {
  if (top_.empty()) return 0.0;
  if (top_.size() == 1) return top_[0];
  s = std::clamp(s, 0.0, total_);
  auto it = std::upper_bound(cum_.begin(), cum_.end(), s);
  std::size_t i = it == cum_.begin() ? 0 : static_cast<std::size_t>(it - cum_.begin() - 1);
  if (i + 1 >= cum_.size()) i = cum_.size() - 2;
  double seg = cum_[i + 1] - cum_[i];
  double t = seg > 1e-9 ? (s - cum_[i]) / seg : 0.0;
  return top_[i] + (top_[i + 1] - top_[i]) * t;
}

double DrivenLine::heading_at(double s) const {
  double tx = 0, ty = 0;
  at(s, &tx, &ty);
  return std::atan2(tx, ty);
}

// --- JSON -------------------------------------------------------------------
static void mesh_json(nlohmann::json& j, const Mesh& m) {
  auto round = [](const std::vector<float>& v, int decimals) {
    nlohmann::json a = nlohmann::json::array();
    for (float f : v) {
      if (decimals == 0)
        a.push_back(f);
      else
        a.push_back(std::round(static_cast<double>(f) * 100.0) / 100.0);
    }
    return a;
  };
  j["positions"] = round(m.positions, 1);
  j["normals"] = round(m.normals, 1);
  j["colors"] = round(m.colors, 2);
  j["indices"] = m.indices;
}

std::string LinesideScene::to_json() const {
  nlohmann::json j;
  nlohmann::json cj = nlohmann::json::array();
  for (auto& c : crossings) {
    nlohmann::json o;
    o["road_id"] = c.road_id;
    o["rail_id"] = c.rail_id;
    o["road_name"] = c.road_name;
    o["road_kind"] = c.road_kind;
    o["lat"] = c.pos.lat;
    o["lon"] = c.pos.lon;
    o["world"] = {c.world.x, c.world.y, c.world.z};
    o["rail_ids"] = c.rail_ids;
    o["track_count"] = c.track_count;
    o["rail_top_y"] = c.rail_top_y;
    o["deck_top_y"] = c.deck_top_y;
    o["flush_error_m"] = c.flush_error_m;
    o["deck_length_m"] = c.deck_length_m;
    o["deck_width_m"] = c.deck_width_m;
    o["max_ramp_grade"] = c.max_ramp_grade;
    o["ramp_length_a_m"] = c.ramp_length_a_m;
    o["ramp_length_b_m"] = c.ramp_length_b_m;
    o["road_joined_both_sides"] = c.road_joined_both_sides;
    o["angle_deg"] = c.crossing_angle_deg;
    o["road_dir"] = {c.road_dir.x, c.road_dir.y, c.road_dir.z};
    nlohmann::json rc = nlohmann::json::array();
    for (auto& p : c.road_centre_world) rc.push_back({p.x, p.y, p.z});
    o["road_centre_world"] = rc;
    cj.push_back(o);
  }
  j["crossings"] = cj;
  nlohmann::json sj = nlohmann::json::array();
  for (auto& s : stations) {
    nlohmann::json o;
    o["station_id"] = s.station_id;
    o["name"] = s.name;
    o["lat"] = s.pos.lat;
    o["lon"] = s.pos.lon;
    o["world"] = {s.world.x, s.world.y, s.world.z};
    o["board_count"] = s.board_count;
    o["board_world"] = {s.board_world.x, s.board_world.y, s.board_world.z};
    o["board_facing"] = {s.board_facing.x, s.board_facing.y, s.board_facing.z};
    o["board_name"] = s.board_name;
    o["footbridges"] = s.footbridges;
    o["subways"] = s.subways;
    o["notes"] = s.notes;
    nlohmann::json pj = nlohmann::json::array();
    for (auto& p : s.platforms) {
      pj.push_back({{"osm_id", p.osm_id},
                    {"s0", p.s0},
                    {"s1", p.s1},
                    {"side", p.side},
                    {"width_m", p.width_m},
                    {"edge_m", p.edge_m},
                    {"top_y_min", p.top_y_min},
                    {"top_y_max", p.top_y_max},
                    {"mapped_offset_m", p.mapped_offset_m},
                    {"mapped_width_m", p.mapped_width_m},
                    {"carrier", p.carrier}});
    }
    o["platforms"] = pj;
    sj.push_back(o);
  }
  j["stations"] = sj;
  nlohmann::json mj;
  mesh_json(mj["road"], road_mesh);
  mesh_json(mj["deck"], deck_mesh);
  mesh_json(mj["ramp"], ramp_mesh);
  mesh_json(mj["platform"], platform_mesh);
  mesh_json(mj["safety_line"], safety_line_mesh);
  mesh_json(mj["board"], board_mesh);
  mesh_json(mj["bridge"], bridge_mesh);
  mesh_json(mj["subway"], subway_mesh);
  j["meshes"] = mj;
  j["diagnostics"] = diagnostics;
  return j.dump();
}

bool LinesideScene::write_json(const std::string& path) const {
  std::string s = to_json();
  return write_file_atomic(path, s.data(), s.size());
}

}  // namespace ow
