// Corridor streamer and the DataWorld facade.

#include "ow/data.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "internal.hpp"

namespace ow {

struct CorridorStreamer::Impl {
  CacheConfig cfg;
  LatLon origin;
  Projection proj;
  double tile_m = 2000.0, radius_m = 3000.0, ahead_m = 4000.0, half_width_m = 600.0;
  CorridorStore store;
  std::map<std::pair<int, int>, StreamTile> tiles;
  std::vector<StreamTile> view;
  std::uint64_t frame = 0;
  int loaded = 0, unloaded = 0;
  std::string last_error;

  Impl(CacheConfig c, LatLon o, double tm, double r, double a, double hw)
      : cfg(c), origin(o), proj(o), tile_m(tm), radius_m(r), ahead_m(a), half_width_m(hw), store(c) {}

  Bbox tile_bbox(int tx, int ty) const {
    double x0 = tx * tile_m, x1 = (tx + 1) * tile_m;
    double n0 = ty * tile_m, n1 = (ty + 1) * tile_m;
    LatLon a = proj.from_local({x0, n0});
    LatLon b = proj.from_local({x1, n1});
    return Bbox(std::min(a.lat, b.lat), std::min(a.lon, b.lon), std::max(a.lat, b.lat),
                std::max(a.lon, b.lon));
  }

  bool drain(int* removed) {
    if (removed) *removed = 0;
    return false;
  }

  bool update(LatLon train_pos, double heading_rad, bool allow_network, bool around_only,
              int* changed) {
    ++frame;
    LocalPoint p = proj.to_local(train_pos);
    // Needed region in local metres: square around the train for the keep
    // radius, plus a corridor strip ahead along the heading.
    double min_x = p.x - radius_m, max_x = p.x + radius_m;
    double min_n = p.north - radius_m, max_n = p.north + radius_m;
    if (!around_only) {
      double fx = std::sin(heading_rad), fn = std::cos(heading_rad);
      // Lateral unit vector.
      double lx = fn, ln = -fx;
      for (double along : {0.0, ahead_m}) {
        double cx = p.x + fx * along, cn = p.north + fn * along;
        min_x = std::min(min_x, cx - std::fabs(lx) * half_width_m - 1.0);
        max_x = std::max(max_x, cx + std::fabs(lx) * half_width_m + 1.0);
        min_n = std::min(min_n, cn - std::fabs(ln) * half_width_m - 1.0);
        max_n = std::max(max_n, cn + std::fabs(ln) * half_width_m + 1.0);
      }
      // Also cover the strip between the train and the ahead point.
      min_x = std::min(min_x, p.x - half_width_m);
      max_x = std::max(max_x, p.x + ahead_m + half_width_m);
      min_n = std::min(min_n, p.north - half_width_m);
      max_n = std::max(max_n, p.north + ahead_m + half_width_m);
    }
    // Extend by the tile diagonal so a tile that only partly overlaps counts.
    double pad = tile_m * 0.75;
    LatLon sw = proj.from_local({min_x - pad, min_n - pad});
    LatLon ne = proj.from_local({max_x + pad, max_n + pad});
    Bbox window(std::min(sw.lat, ne.lat), std::min(sw.lon, ne.lon), std::max(sw.lat, ne.lat),
                std::max(sw.lon, ne.lon));

    int tx0 = static_cast<int>(std::floor((min_x - 1.0) / tile_m));
    int tx1 = static_cast<int>(std::floor((max_x + 1.0) / tile_m));
    int ty0 = static_cast<int>(std::floor((min_n - 1.0) / tile_m));
    int ty1 = static_cast<int>(std::floor((max_n + 1.0) / tile_m));
    std::set<std::pair<int, int>> needed;
    for (int ty = ty0; ty <= ty1; ++ty)
      for (int tx = tx0; tx <= tx1; ++tx) needed.insert({tx, ty});

    bool any_change = false;
    for (auto it = tiles.begin(); it != tiles.end();) {
      if (!needed.count(it->first)) {
        it = tiles.erase(it);
        ++unloaded;
        any_change = true;
      } else {
        it->second.last_needed = frame;
        ++it;
      }
    }
    for (auto& key : needed) {
      if (tiles.count(key)) continue;
      StreamTile t;
      t.tx = key.first;
      t.ty = key.second;
      t.bbox = tile_bbox(t.tx, t.ty);
      t.last_needed = frame;
      CacheConfig c = cfg;
      c.offline = cfg.offline || !allow_network;
      CorridorStore local_store(c);
      t.data = local_store.load(t.bbox);
      if (t.data.rail_ways.empty() && t.data.roads.empty()) {
        last_error = local_store.last_error();
        // Keep the empty tile in the map so we do not refetch it every frame.
      }
      tiles.emplace(key, std::move(t));
      ++loaded;
      any_change = true;
    }
    (void)window;
    view.clear();
    for (auto& [k, t] : tiles) view.push_back(t);
    if (changed) *changed = any_change ? 1 : 0;
    return any_change;
  }
};

CorridorStreamer::CorridorStreamer(CacheConfig cfg, LatLon origin, double tile_m, double radius_m,
                                   double ahead_m, double half_width_m)
    : impl_(std::make_unique<Impl>(cfg, origin, tile_m, radius_m, ahead_m, half_width_m)) {
  if (impl_->cfg.cache_dir.empty()) impl_->cfg.cache_dir = default_cache_dir();
  if (impl_->cfg.nwr_dir.empty()) impl_->cfg.nwr_dir = default_nwr_dir();
  impl_->store = CorridorStore(impl_->cfg);
}

CorridorStreamer::~CorridorStreamer() = default;

bool CorridorStreamer::update(LatLon train_pos, double heading_rad, bool allow_network) {
  return impl_->update(train_pos, heading_rad, allow_network, false, nullptr);
}

bool CorridorStreamer::load_around(LatLon start, bool allow_network) {
  return impl_->update(start, 0.0, allow_network, true, nullptr);
}

const std::vector<StreamTile>& CorridorStreamer::tiles() const { return impl_->view; }

int CorridorStreamer::tiles_loaded() const { return impl_->loaded; }
int CorridorStreamer::tiles_unloaded() const { return impl_->unloaded; }
const std::string& CorridorStreamer::last_error() const { return impl_->last_error; }

CorridorData CorridorStreamer::merged() const {
  CorridorData out;
  for (auto& [k, t] : impl_->tiles) {
    if (out.rail_ways.empty() && out.roads.empty()) {
      out = t.data;
    } else {
      out.merge_from(t.data);
    }
  }
  return out;
}

// --- DataWorld --------------------------------------------------------------
struct DataWorld::Impl {
  CacheConfig cfg;
  std::unique_ptr<Projection> projection;
  std::unique_ptr<CorridorStore> corridors;
  std::unique_ptr<DemCache> dem;
  std::unique_ptr<CorridorStreamer> streamer;
  NwrModel nwr;
  bool has_nwr = false;
  std::string nwr_error;

  explicit Impl(CacheConfig c, LatLon origin) : cfg(std::move(c)) {
    if (cfg.cache_dir.empty()) cfg.cache_dir = default_cache_dir();
    if (cfg.nwr_dir.empty()) cfg.nwr_dir = default_nwr_dir();
    projection = std::make_unique<Projection>(origin);
    corridors = std::make_unique<CorridorStore>(cfg);
    dem = std::make_unique<DemCache>(cfg);
    streamer = std::make_unique<CorridorStreamer>(cfg, origin);
    if (load_nwr_dir(cfg.nwr_dir, nwr, nwr_error)) has_nwr = true;
  }
};

DataWorld::DataWorld(CacheConfig cfg, LatLon origin, double tile_m, double radius_m,
                     double ahead_m, double half_width_m)
    : impl_(std::make_unique<Impl>(cfg, origin)) {
  impl_->streamer = std::make_unique<CorridorStreamer>(impl_->cfg, origin, tile_m, radius_m,
                                                       ahead_m, half_width_m);
}

DataWorld::~DataWorld() = default;
Projection& DataWorld::projection() { return *impl_->projection; }
CorridorStore& DataWorld::corridors() { return *impl_->corridors; }
DemCache& DataWorld::dem() { return *impl_->dem; }
CorridorStreamer& DataWorld::streamer() { return *impl_->streamer; }
const NwrModel& DataWorld::nwr() const { return impl_->nwr; }
bool DataWorld::has_nwr() const { return impl_->has_nwr; }
const std::string& DataWorld::nwr_error() const { return impl_->nwr_error; }

extern "C" const char* ow_data_version() { return "0.6.0-cpp"; }

}  // namespace ow
