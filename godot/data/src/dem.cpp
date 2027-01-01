// Copernicus DEM GLO-30 reader, cache and bilinear height lookup.
//
// Source: public Copernicus DEM GLO-30 Cloud Optimised GeoTIFF tiles on the
// AWS Open Data bucket copernicus-dem-30m. Only the TIFF header (64 KiB) and
// the 1024x1024 sub-tiles that touch the requested corridor are read with
// HTTP range requests. Sub-tiles are cached zstd compressed under
// <cache_dir>/dem/<tile>/tile_<n>.bin.zst.
//
// Data: (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH
// 2014-2018, provided under COPERNICUS by the European Union and ESA.

#include "ow/data.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

#include "miniz.h"

#include "internal.hpp"

namespace ow {

namespace {

const char* kDemBucket = "https://copernicus-dem-30m.s3.amazonaws.com";
const char* kDemUserAgent = "OpenWorldTrainSim/0.6.0 (Open World Mode DEM fetch)";
const std::uint64_t kHeadBytes = 65536;

std::uint16_t rd16(const std::uint8_t* d, std::size_t n, std::size_t at, bool le) {
  if (at + 2 > n) return 0;
  if (le) return static_cast<std::uint16_t>(d[at] | (d[at + 1] << 8));
  return static_cast<std::uint16_t>((d[at] << 8) | d[at + 1]);
}

std::uint32_t rd32(const std::uint8_t* d, std::size_t n, std::size_t at, bool le) {
  if (at + 4 > n) return 0;
  if (le)
    return static_cast<std::uint32_t>(d[at]) | (static_cast<std::uint32_t>(d[at + 1]) << 8) |
           (static_cast<std::uint32_t>(d[at + 2]) << 16) |
           (static_cast<std::uint32_t>(d[at + 3]) << 24);
  return (static_cast<std::uint32_t>(d[at]) << 24) |
         (static_cast<std::uint32_t>(d[at + 1]) << 16) |
         (static_cast<std::uint32_t>(d[at + 2]) << 8) | static_cast<std::uint32_t>(d[at + 3]);
}

std::uint64_t rd64(const std::uint8_t* d, std::size_t n, std::size_t at, bool le) {
  if (at + 8 > n) return 0;
  std::uint64_t v = 0;
  if (le)
    for (int i = 7; i >= 0; --i) v = (v << 8) | d[at + i];
  else
    for (int i = 0; i < 8; ++i) v = (v << 8) | d[at + i];
  return v;
}

double rd_f64(const std::uint8_t* d, std::size_t n, std::size_t at, bool le) {
  std::uint64_t bits = rd64(d, n, at, le);
  double v;
  std::memcpy(&v, &bits, 8);
  return v;
}

struct CogHeader {
  std::uint32_t width = 0, height = 0, tile_w = 0, tile_h = 0;
  std::uint16_t predictor = 1, compression = 1;
  double west = 0, north = 0, scale_x = 0, scale_y = 0;
  std::vector<std::uint64_t> offsets, counts;

  int tiles_x() const { return static_cast<int>((width + tile_w - 1) / tile_w); }
  int tiles_y() const { return static_cast<int>((height + tile_h - 1) / tile_h); }
  int tile_count() const { return tiles_x() * tiles_y(); }
};

bool parse_header(const std::vector<std::uint8_t>& head, CogHeader& h, std::string& error) {
  if (head.size() < 16) {
    error = "DEM header is too short";
    return false;
  }
  bool le;
  if (head[0] == 'I' && head[1] == 'I')
    le = true;
  else if (head[0] == 'M' && head[1] == 'M')
    le = false;
  else {
    error = "DEM is not a TIFF file";
    return false;
  }
  if (rd16(head.data(), head.size(), 2, le) != 42) {
    error = "DEM is not a classic TIFF file";
    return false;
  }
  std::size_t ifd = rd32(head.data(), head.size(), 4, le);
  std::size_t entries = rd16(head.data(), head.size(), ifd, le);
  for (std::size_t i = 0; i < entries; ++i) {
    std::size_t e = ifd + 2 + i * 12;
    if (e + 12 > head.size()) break;
    std::uint16_t tag = rd16(head.data(), head.size(), e, le);
    std::uint16_t typ = rd16(head.data(), head.size(), e + 2, le);
    std::uint32_t cnt = rd32(head.data(), head.size(), e + 4, le);
    std::size_t size = 1;
    switch (typ) {
      case 1: case 2: case 6: case 7: size = 1; break;
      case 3: case 8: size = 2; break;
      case 4: case 9: case 11: size = 4; break;
      case 5: case 10: case 12: case 16: case 17: case 18: size = 8; break;
      default: size = 1; break;
    }
    bool inline_data = static_cast<std::size_t>(cnt) * size <= 4;
    std::size_t data_at = inline_data ? e + 8 : rd32(head.data(), head.size(), e + 8, le);
    auto read_u64 = [&](std::size_t k) -> std::uint64_t {
      std::size_t at = data_at + k * size;
      if (typ == 4) return rd32(head.data(), head.size(), at, le);
      if (typ == 16) return rd64(head.data(), head.size(), at, le);
      return 0;
    };
    switch (tag) {
      case 256: h.width = rd32(head.data(), head.size(), data_at, le); break;
      case 257: h.height = rd32(head.data(), head.size(), data_at, le); break;
      case 259: h.compression = rd16(head.data(), head.size(), data_at, le); break;
      case 317: h.predictor = rd16(head.data(), head.size(), data_at, le); break;
      case 322: h.tile_w = rd32(head.data(), head.size(), data_at, le); break;
      case 323: h.tile_h = rd32(head.data(), head.size(), data_at, le); break;
      case 324:
        if (!inline_data && data_at + static_cast<std::size_t>(cnt) * size > head.size()) {
          error = "DEM tile offset table is outside the first header read";
          return false;
        }
        h.offsets.clear();
        for (std::uint32_t k = 0; k < cnt; ++k) h.offsets.push_back(read_u64(k));
        break;
      case 325:
        if (!inline_data && data_at + static_cast<std::size_t>(cnt) * size > head.size()) {
          error = "DEM tile count table is outside the first header read";
          return false;
        }
        h.counts.clear();
        for (std::uint32_t k = 0; k < cnt; ++k) h.counts.push_back(read_u64(k));
        break;
      case 33550:
        h.scale_x = rd_f64(head.data(), head.size(), data_at, le);
        h.scale_y = rd_f64(head.data(), head.size(), data_at + 8, le);
        break;
      case 33922:
        h.west = rd_f64(head.data(), head.size(), data_at + 24, le);
        h.north = rd_f64(head.data(), head.size(), data_at + 32, le);
        break;
      default: break;
    }
  }
  if (h.width == 0 || h.height == 0 || h.tile_w == 0 || h.tile_h == 0) {
    error = "DEM header has no raster size or tile size";
    return false;
  }
  if (h.offsets.size() != h.counts.size() || h.offsets.empty()) {
    error = "DEM header has no tile table";
    return false;
  }
  if (h.scale_x <= 0 || h.scale_y <= 0) {
    error = "DEM header has no pixel scale";
    return false;
  }
  return true;
}

bool decode_subtile(const std::vector<std::uint8_t>& bytes, int tile_w, int tile_h,
                    std::uint16_t predictor, std::vector<float>& out, std::string& error) {
  if (tile_w <= 0 || tile_h <= 0) {
    error = "DEM sub-tile has zero size";
    return false;
  }
  std::size_t stride = static_cast<std::size_t>(tile_w) * 4;
  std::size_t raw_len = stride * static_cast<std::size_t>(tile_h);
  std::vector<std::uint8_t> raw(raw_len);
  mz_ulong dest_len = static_cast<mz_ulong>(raw_len);
  int rc = mz_uncompress(raw.data(), &dest_len, bytes.data(), static_cast<mz_ulong>(bytes.size()));
  if (rc != MZ_OK || dest_len < raw_len) {
    error = "DEM sub-tile inflate failed";
    return false;
  }
  out.assign(static_cast<std::size_t>(tile_w) * static_cast<std::size_t>(tile_h), 0.0f);
  std::vector<std::uint8_t> row(stride);
  for (int r = 0; r < tile_h; ++r) {
    std::memcpy(row.data(), raw.data() + static_cast<std::size_t>(r) * stride, stride);
    if (predictor == 3) {
      for (std::size_t i = 1; i < stride; ++i)
        row[i] = static_cast<std::uint8_t>(row[i] + row[i - 1]);
      for (int x = 0; x < tile_w; ++x) {
        std::uint8_t b[4] = {row[x], row[tile_w + x], row[2 * tile_w + x], row[3 * tile_w + x]};
        std::uint32_t bits = (static_cast<std::uint32_t>(b[0]) << 24) |
                             (static_cast<std::uint32_t>(b[1]) << 16) |
                             (static_cast<std::uint32_t>(b[2]) << 8) | b[3];
        float v;
        std::memcpy(&v, &bits, 4);
        out[static_cast<std::size_t>(r) * tile_w + x] = v;
      }
    } else {
      for (int x = 0; x < tile_w; ++x) {
        std::uint32_t bits = (static_cast<std::uint32_t>(row[x * 4]) << 24) |
                             (static_cast<std::uint32_t>(row[x * 4 + 1]) << 16) |
                             (static_cast<std::uint32_t>(row[x * 4 + 2]) << 8) |
                             row[x * 4 + 3];
        float v;
        std::memcpy(&v, &bits, 4);
        out[static_cast<std::size_t>(r) * tile_w + x] = v;
      }
    }
  }
  return true;
}

struct DemTile {
  int north = 0, west = 0;
  CogHeader header;
  std::string cache_dir;
  std::string url;
  std::vector<std::vector<float>> loaded;
  std::vector<bool> has;
  std::vector<bool> failed;
};

}  // namespace

std::string dem_tile_name(int north, int west) {
  char ns = north >= 0 ? 'N' : 'S';
  char ew = west >= 0 ? 'E' : 'W';
  char buf[96];
  std::snprintf(buf, sizeof(buf), "Copernicus_DSM_COG_10_%c%02d_00_%c%03d_00_DEM", ns,
                std::abs(north), ew, std::abs(west));
  return buf;
}

std::string dem_tile_url(int north, int west) {
  std::string name = dem_tile_name(north, west);
  return std::string(kDemBucket) + "/" + name + "/" + name + ".tif";
}

struct DemCache::Impl {
  CacheConfig cfg;
  std::map<std::pair<int, int>, DemTile> tiles;
  std::map<std::pair<int, int>, std::string> failed_tiles;

  DemTile* open_tile(int north, int west, std::string* error) {
    auto key = std::make_pair(north, west);
    auto it = tiles.find(key);
    if (it != tiles.end()) return &it->second;
    auto fit = failed_tiles.find(key);
    if (fit != failed_tiles.end()) {
      if (error) *error = fit->second;
      return nullptr;
    }
    DemTile t;
    t.north = north;
    t.west = west;
    std::string name = dem_tile_name(north, west);
    t.cache_dir = join_path(join_path(cfg.cache_dir, "dem"), name);
    t.url = dem_tile_url(north, west);
    ensure_dir(t.cache_dir);
    std::string head_path = join_path(t.cache_dir, "head.bin");
    std::vector<std::uint8_t> head;
    std::string err;
    FILE* probe = std::fopen(head_path.c_str(), "rb");
    const bool head_exists = probe != nullptr;
    if (probe) std::fclose(probe);
    bool head_ok = read_file(head_path, head);
    if (head_ok) {
      if (head.empty()) {
        head_ok = false;
        err = "header file is empty";
      } else if (!parse_header(head, t.header, err)) {
        head_ok = false;
      }
      if (!head_ok && err.empty()) err = "header is not a usable TIFF";
    } else if (head_exists) {
      err = "header file cannot be read";
    } else {
      err = "no cached header";
    }
    if (!head_ok) {
      if (head_exists && !head.empty() && !cfg.offline) {
        std::fprintf(stderr, "[ow] DEM cache %s is bad (%s); downloading the header again\n",
                     head_path.c_str(), err.c_str());
      }
      if (cfg.offline) {
        std::string e = head_exists ? ("offline and cached DEM header is bad: " + head_path + " (" + err + ")")
                                    : ("offline and no DEM header cached for " + t.url);
        failed_tiles[key] = e;
        if (error) *error = e;
        return nullptr;
      }
      if (!http_range(t.url, 0, kHeadBytes - 1, kDemUserAgent, head, err)) {
        failed_tiles[key] = err;
        if (error) *error = err;
        return nullptr;
      }
      write_file_atomic(head_path, head.data(), head.size());
      if (!parse_header(head, t.header, err)) {
        std::string e = "Copernicus DEM tile " + t.url + " is not usable: " + err;
        failed_tiles[key] = e;
        if (error) *error = e;
        return nullptr;
      }
    }
    int count = t.header.tile_count();
    t.loaded.resize(count);
    t.has.assign(count, false);
    t.failed.assign(count, false);
    auto res = tiles.emplace(key, std::move(t));
    return &res.first->second;
  }

  bool ensure_subtile(DemTile& t, int index, std::string* error) {
    if (index < 0 || index >= static_cast<int>(t.loaded.size())) {
      if (error) *error = "DEM sub-tile index out of range";
      return false;
    }
    if (t.has[index]) return true;
    if (t.failed[index]) {
      if (error) *error = "Copernicus DEM sub-tile " + std::to_string(index) +
                          " is not cached and the last download failed for " + t.url;
      return false;
    }
    std::string path = join_path(t.cache_dir, "tile_" + std::to_string(index) + ".bin.zst");
    std::vector<std::uint8_t> packed;
    std::vector<std::uint8_t> bytes;
    std::string cache_problem;
    FILE* probe = std::fopen(path.c_str(), "rb");
    const bool cache_exists = probe != nullptr;
    if (probe) std::fclose(probe);
    if (read_file(path, packed)) {
      if (packed.empty())
        cache_problem = "is empty";
      else if (!zstd_decompress(packed.data(), packed.size(), bytes))
        cache_problem = "is cut short or not valid zstd data";
    } else if (cache_exists) {
      cache_problem = "cannot be read";
    }
    if (!cache_problem.empty()) {
      std::fprintf(stderr, "[ow] DEM cache %s %s; %s\n", path.c_str(), cache_problem.c_str(),
                   cfg.offline ? "running without this elevation sub-tile" : "downloading it again");
      if (cfg.offline) {
        t.failed[index] = true;
        if (error)
          *error = "offline and DEM sub-tile " + cache_problem + " at " + path + " (" + t.url + ")";
        return false;
      }
    }
    if (bytes.empty()) {
      std::uint64_t off = t.header.offsets[index];
      std::uint64_t cnt = t.header.counts[index];
      if (cnt == 0) {
        t.failed[index] = true;
        if (error) *error = "DEM sub-tile has zero bytes: " + t.url;
        return false;
      }
      std::string err;
      if (!http_range(t.url, off, off + cnt - 1, kDemUserAgent, bytes, err)) {
        t.failed[index] = true;
        if (error) *error = err;
        return false;
      }
      std::vector<std::uint8_t> out;
      if (zstd_compress(bytes.data(), bytes.size(), out))
        write_file_atomic(path, out.data(), out.size());
      else
        write_file_atomic(path + ".raw", bytes.data(), bytes.size());
    }
    std::vector<float> values;
    std::string err;
    if (!decode_subtile(bytes, static_cast<int>(t.header.tile_w),
                        static_cast<int>(t.header.tile_h), t.header.predictor, values, err)) {
      t.failed[index] = true;
      if (error) *error = err;
      return false;
    }
    t.loaded[index] = std::move(values);
    t.has[index] = true;
    return true;
  }

  bool pixel(DemTile& t, long long px, long long py, float* out, std::string* error) {
    long long width = static_cast<long long>(t.header.width);
    long long height = static_cast<long long>(t.header.height);
    px = std::clamp<long long>(px, 0, width - 1);
    py = std::clamp<long long>(py, 0, height - 1);
    int tw = static_cast<int>(t.header.tile_w);
    int th = static_cast<int>(t.header.tile_h);
    int txs = t.header.tiles_x();
    int index = static_cast<int>(py / th) * txs + static_cast<int>(px / tw);
    int lx = static_cast<int>(px % tw);
    int ly = static_cast<int>(py % th);
    if (!ensure_subtile(t, index, error)) return false;
    *out = t.loaded[index][static_cast<std::size_t>(ly) * tw + lx];
    return true;
  }
};

DemCache::DemCache(CacheConfig cfg) : impl_(std::make_unique<Impl>()) {
  if (cfg.cache_dir.empty()) cfg.cache_dir = default_cache_dir();
  cfg_ = cfg;
  impl_->cfg = cfg;
}

DemCache::~DemCache() = default;

bool DemCache::height(LatLon p, double* out_m, std::string* error) {
  int north = static_cast<int>(std::floor(p.lat));
  int west = static_cast<int>(std::floor(p.lon));
  DemTile* t = impl_->open_tile(north, west, error);
  if (!t) return false;
  double fx = (p.lon - t->header.west) / t->header.scale_x - 0.5;
  double fy = (t->header.north - p.lat) / t->header.scale_y - 0.5;
  double x0d = std::floor(fx), y0d = std::floor(fy);
  float tx = static_cast<float>(fx - x0d);
  float ty = static_cast<float>(fy - y0d);
  long long x0 = static_cast<long long>(x0d), y0 = static_cast<long long>(y0d);
  float h00, h10, h01, h11;
  if (!impl_->pixel(*t, x0, y0, &h00, error)) return false;
  if (!impl_->pixel(*t, x0 + 1, y0, &h10, error)) return false;
  if (!impl_->pixel(*t, x0, y0 + 1, &h01, error)) return false;
  if (!impl_->pixel(*t, x0 + 1, y0 + 1, &h11, error)) return false;
  float top = h00 + (h10 - h00) * tx;
  float bottom = h01 + (h11 - h01) * tx;
  *out_m = static_cast<double>(top + (bottom - top) * ty);
  return true;
}

bool DemCache::warm_bbox(const Bbox& bbox, std::string* error) {
  int n0 = static_cast<int>(std::floor(bbox.north));
  int n1 = static_cast<int>(std::floor(bbox.south));
  int w0 = static_cast<int>(std::floor(bbox.west));
  int w1 = static_cast<int>(std::floor(bbox.east));
  for (int tn = std::min(n0, n1); tn <= std::max(n0, n1); ++tn) {
    for (int tw = std::min(w0, w1); tw <= std::max(w0, w1); ++tw) {
      DemTile* t = impl_->open_tile(tn, tw, error);
      if (!t) return false;
      auto x_of = [&](double lon) {
        return std::clamp((lon - t->header.west) / t->header.scale_x, 0.0,
                          static_cast<double>(t->header.width) - 1.0);
      };
      auto y_of = [&](double lat) {
        return std::clamp((t->header.north - lat) / t->header.scale_y, 0.0,
                          static_cast<double>(t->header.height) - 1.0);
      };
      int xa = static_cast<int>(x_of(bbox.west)) / static_cast<int>(t->header.tile_w);
      int xb = static_cast<int>(x_of(bbox.east)) / static_cast<int>(t->header.tile_w);
      int ya = static_cast<int>(y_of(bbox.north)) / static_cast<int>(t->header.tile_h);
      int yb = static_cast<int>(y_of(bbox.south)) / static_cast<int>(t->header.tile_h);
      int txs = t->header.tiles_x();
      for (int ty = std::min(ya, yb); ty <= std::max(ya, yb); ++ty) {
        for (int tx = std::min(xa, xb); tx <= std::max(xa, xb); ++tx) {
          int index = ty * txs + tx;
          if (index < t->header.tile_count()) {
            if (!impl_->ensure_subtile(*t, index, error)) return false;
          }
        }
      }
    }
  }
  return true;
}

void DemCache::retain_bbox(const Bbox& bbox) {
  for (auto it = impl_->tiles.begin(); it != impl_->tiles.end();) {
    double tile_north = it->first.first + 1.0;
    double tile_east = it->first.second + 1.0;
    if (!(tile_north > bbox.south && it->first.first < bbox.north && tile_east > bbox.west &&
          it->first.second < bbox.east)) {
      it = impl_->tiles.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& [key, t] : impl_->tiles) {
    auto x_of = [&](double lon) {
      return std::clamp((lon - t.header.west) / t.header.scale_x, 0.0,
                        static_cast<double>(t.header.width) - 1.0);
    };
    auto y_of = [&](double lat) {
      return std::clamp((t.header.north - lat) / t.header.scale_y, 0.0,
                        static_cast<double>(t.header.height) - 1.0);
    };
    int xa = static_cast<int>(x_of(bbox.west)) / static_cast<int>(t.header.tile_w);
    int xb = static_cast<int>(x_of(bbox.east)) / static_cast<int>(t.header.tile_w);
    int ya = static_cast<int>(y_of(bbox.north)) / static_cast<int>(t.header.tile_h);
    int yb = static_cast<int>(y_of(bbox.south)) / static_cast<int>(t.header.tile_h);
    int txs = t.header.tiles_x();
    for (int i = 0; i < static_cast<int>(t.loaded.size()); ++i) {
      int tx = i % txs, ty = i / txs;
      if (tx < std::min(xa, xb) || tx > std::max(xa, xb) || ty < std::min(ya, yb) ||
          ty > std::max(ya, yb)) {
        t.loaded[i].clear();
        t.loaded[i].shrink_to_fit();
        t.has[i] = false;
      }
    }
  }
}

int DemCache::open_tiles() const { return static_cast<int>(impl_->tiles.size()); }

}  // namespace ow
