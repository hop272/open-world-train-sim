// Open World Train Sim - data layer (C++ core).
//
// Real data sources, the same ones the Rust game uses:
//   * OpenStreetMap Overpass API: rail ways, stations, platforms, crossings
//     and roads. Replies are cached as zstd-compressed JSON.
//   * Copernicus DEM GLO-30: ground heights from Cloud Optimised GeoTIFF
//     tiles on AWS Open Data. Only the header and the sub-tiles that touch
//     the corridor are read; sub-tiles are cached zstd compressed.
//   * Network Rail Track Model zip (localdata/nwr): Railway Links and
//     Railway Nodes shapefiles, read in place, never unpacked to disk.
//
// World coordinates follow Godot: x = east metres, y = up metres, z = north
// metres negated (so -Z is north). Horizontal projection uses PROJ
// (EPSG:4326 -> local transverse Mercator through the origin).
//
// C++ API, stable. A C ABI is in data_c_api.h.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ow {

struct LatLon {
  double lat = 0.0;
  double lon = 0.0;
};

struct Bbox {
  double south = 0.0;
  double west = 0.0;
  double north = 0.0;
  double east = 0.0;
  Bbox() = default;
  Bbox(double s, double w, double n, double e) : south(s), west(w), north(n), east(e) {}
  bool contains(LatLon p) const;
  bool valid() const { return north > south && east > west; }
  Bbox expanded(double deg) const;
  static Bbox around(LatLon p, double half_m);
};

// World position: x = east, y = up, z = -north (metres).
struct Vec3 {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

// Local plane position: x = east, z = north (metres, from PROJ).
struct LocalPoint {
  double x = 0.0;
  double north = 0.0;
};

double haversine_m(LatLon a, LatLon b);

// ---------------------------------------------------------------------------
// Projection (PROJ)
// ---------------------------------------------------------------------------
// Local transverse Mercator centred on the origin, WGS84, metres. Through
// the origin the scale is exact; 30 km away the error is a few metres.
class Projection {
 public:
  explicit Projection(LatLon origin);
  ~Projection();
  Projection(const Projection&) = delete;
  Projection& operator=(const Projection&) = delete;

  bool ok() const;
  const std::string& error() const;
  LatLon origin() const { return origin_; }

  // lat/lon -> east/north metres from the origin (PROJ).
  LocalPoint to_local(LatLon p) const;
  // east/north metres -> lat/lon (PROJ, inverse).
  LatLon from_local(LocalPoint p) const;
  // lat/lon + height -> Godot world (east, height, -north).
  Vec3 to_world(LatLon p, double height_m = 0.0) const;
  Vec3 to_world(LocalPoint p, double height_m = 0.0) const;
  // Height is absolute metres above sea level from DEM unless the caller
  // subtracts its own base elevation.

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  LatLon origin_;
  bool ok_ = false;
  std::string error_;
};

// ---------------------------------------------------------------------------
// OSM data types
// ---------------------------------------------------------------------------
struct Tags {
  std::map<std::string, std::string> kv;
  bool has(const std::string& key) const;
  std::string get(const std::string& key, const std::string& def = "") const;
  double number(const std::string& key, double def = 0.0) const;
};

struct RailWay {
  long long id = 0;            // OSM way id, or negative for a Track Model link
  std::string railway;         // rail, light_rail, narrow_gauge, tram, ...
  std::string name;
  std::string usage;           // main, branch, industrial, ...
  std::string service;         // siding, spur, yard, ...
  std::string ref;
  std::string gauge;           // raw OSM tag
  std::string electrified;
  std::string maxspeed;
  bool bridge = false;
  bool tunnel = false;
  int layer = 0;
  bool from_nwr = false;
  std::vector<LatLon> points;
  Tags tags;
};

struct Road {
  long long id = 0;
  std::string highway;         // motorway, residential, footway, cycleway, ...
  std::string name;
  std::string surface;
  std::string tracktype;
  bool bridge = false;
  bool tunnel = false;
  bool covered = false;
  bool is_footway = false;     // footway, path, steps, cycleway, bridleway, pedestrian
  bool is_drivable = false;
  bool oneway = false;
  int layer = 0;
  double width_m = 0.0;        // 0 = tag missing
  double lanes = 0.0;
  std::vector<LatLon> points;
  Tags tags;
};

struct Platform {
  long long id = 0;
  std::string name;
  std::string ref;
  std::vector<LatLon> points;
  bool area = false;           // closed way
  Tags tags;
};

struct Station {
  long long id = 0;
  std::string name;
  std::string ref;
  std::string kind;            // station, halt, tram_stop
  LatLon pos;
  bool from_node = false;
  Tags tags;
};

struct RailNode {
  long long id = 0;
  LatLon pos;
  std::string kind;            // level_crossing, crossing, signal, switch, ...
  std::string name;
  Tags tags;
};

struct CorridorData {
  Bbox bbox;
  std::string osm_timestamp;
  std::string source;          // "overpass", "cache", "nwr+osm", ...
  std::vector<RailWay> rail_ways;
  std::vector<Road> roads;
  std::vector<Platform> platforms;
  std::vector<Station> stations;
  std::vector<RailNode> rail_nodes;
  std::vector<std::string> notes;

  void merge_from(const CorridorData& other);
  const RailWay* rail_way(long long id) const;
  std::string summary() const;
};

// ---------------------------------------------------------------------------
// Configuration and cache paths
// ---------------------------------------------------------------------------
struct CacheConfig {
  // Root for downloaded caches: corridor JSON and DEM sub-tiles.
  // Empty = $LINUX_TRAINSIM_OPENWORLD_DIR if set, else
  // $XDG_CACHE_HOME/linux-trainsim/openworld, else ~/.cache/linux-trainsim/openworld.
  std::string cache_dir;
  // Folder holding the Network Rail Track Model .zip(s).
  // Empty = localdata/nwr (when run from the repo) else <cache_dir>/nwr.
  std::string nwr_dir;
  bool offline = false;        // never touch the network; cache only
  std::vector<std::string> overpass_endpoints;  // empty = built-in mirrors
  int connect_timeout_s = 5;
  int request_timeout_s = 90;
};

std::string default_cache_dir();
std::string default_nwr_dir();
CacheConfig default_cache_config();

// ---------------------------------------------------------------------------
// Network (libcurl)
// ---------------------------------------------------------------------------
struct HttpResponse {
  long status = 0;
  std::string body;
  std::string error;
  bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

HttpResponse http_get(const std::string& url, const std::string& user_agent, int timeout_s);
HttpResponse http_post(const std::string& url, const std::string& body,
                       const std::string& content_type, const std::string& user_agent,
                       int connect_timeout_s, int timeout_s);
// HTTP range read [start, end] inclusive. Returns false on error.
bool http_range(const std::string& url, std::uint64_t start, std::uint64_t end,
                const std::string& user_agent, std::vector<std::uint8_t>& out,
                std::string& error, int timeout_s = 20);

// zstd helpers (used for caches).
bool zstd_compress(const void* data, std::size_t size, std::vector<std::uint8_t>& out);
bool zstd_decompress(const void* data, std::size_t size, std::vector<std::uint8_t>& out);

// Read and write a whole file.
bool read_file(const std::string& path, std::vector<std::uint8_t>& out);
bool write_file_atomic(const std::string& path, const void* data, std::size_t size);
bool ensure_dir(const std::string& path);
std::string join_path(const std::string& a, const std::string& b);

// ---------------------------------------------------------------------------
// OSM corridor store (Overpass, cached)
// ---------------------------------------------------------------------------
std::string corridor_query(const Bbox& bbox);
CorridorData parse_overpass_corridor(const std::string& json, const Bbox& bbox,
                                     std::string* error = nullptr);

class CorridorStore {
 public:
  explicit CorridorStore(CacheConfig cfg = default_cache_config());
  const CacheConfig& config() const { return cfg_; }

  // Load a corridor box. Uses the zstd cache when present. When the cache
  // misses and offline is false, fetches from the Overpass mirrors in turn,
  // writes the cache, and parses the reply.
  CorridorData load(const Bbox& bbox);
  // Fetch a small rail-only window (route extension). Same cache rules.
  CorridorData load_rail(const Bbox& bbox);
  // Last error text from load().
  const std::string& last_error() const { return last_error_; }
  std::string cache_file(const Bbox& bbox) const;
  int fetch_count() const { return fetch_count_; }
  int cache_hits() const { return cache_hits_; }

 private:
  CorridorData load_impl(const Bbox& bbox, bool rail_only);
  CacheConfig cfg_;
  std::string last_error_;
  int fetch_count_ = 0;
  int cache_hits_ = 0;
};

// ---------------------------------------------------------------------------
// Copernicus DEM GLO-30
// ---------------------------------------------------------------------------
std::string dem_tile_name(int north, int west);
std::string dem_tile_url(int north, int west);

class DemCache {
 public:
  explicit DemCache(CacheConfig cfg = default_cache_config());
  ~DemCache();

  // Bilinear ground height in metres at a latitude and longitude. Downloads
  // the needed sub-tile on first use (unless offline) and caches it zstd
  // compressed under <cache_dir>/dem/<tile>/.
  bool height(LatLon p, double* out_m, std::string* error = nullptr);
  // Download and cache every sub-tile that touches the box.
  bool warm_bbox(const Bbox& bbox, std::string* error = nullptr);
  // Drop open tiles outside the box (streaming memory control).
  void retain_bbox(const Bbox& bbox);
  int open_tiles() const;
  const CacheConfig& config() const { return cfg_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  CacheConfig cfg_;
};

// ---------------------------------------------------------------------------
// Network Rail Track Model (zip of shapefiles)
// ---------------------------------------------------------------------------
struct NwrNode {
  long long id = 0;
  LatLon pos;
  int degree = 0;       // number of links at the node
  std::string kind;     // plain, switch, diamond
};

struct NwrModel {
  struct Link {
    long long id = 0;
    std::string name;
    std::string elr;
    std::string track_id;
    std::vector<LatLon> points;
  };
  std::vector<Link> links;
  std::vector<NwrNode> nodes;
  std::string source_zip;
  int links_scanned = 0;
  int links_invalid = 0;
  bool empty() const { return links.empty(); }
  std::string summary() const;
};

// Find the first Track Model zip in dir (searched recursively).
std::string find_nwr_zip(const std::string& dir);
// Read Railway Links and Railway Nodes from a Track Model zip.
bool load_nwr_zip(const std::string& zip_path, NwrModel& out, std::string& error);
bool load_nwr_dir(const std::string& dir, NwrModel& out, std::string& error);

// ---------------------------------------------------------------------------
// Corridor streamer: load tiles around the train and ahead of it.
// ---------------------------------------------------------------------------
struct StreamTile {
  int tx = 0;
  int ty = 0;
  Bbox bbox;
  CorridorData data;
  std::uint64_t last_needed = 0;
};

class CorridorStreamer {
 public:
  // origin: world origin. tile_m: tile size in metres (default 2000).
  // radius_m: how far around the train to keep loaded. ahead_m: how far
  // ahead along the heading to stream. half_width_m: corridor width.
  CorridorStreamer(CacheConfig cfg, LatLon origin, double tile_m = 2000.0,
                   double radius_m = 3000.0, double ahead_m = 4000.0,
                   double half_width_m = 600.0);
  ~CorridorStreamer();

  // Call when the train moves. Loads new tiles that touch the window around
  // the train and ahead along heading_rad (0 = north, clockwise), unloads
  // tiles farther than radius + tile diagonal behind. allow_network=false
  // reads cache only. Returns true when the active tile set changed.
  bool update(LatLon train_pos, double heading_rad, bool allow_network = true);
  // Load everything within the radius around a start point.
  bool load_around(LatLon start, bool allow_network = true);
  const std::vector<StreamTile>& tiles() const;
  int tiles_loaded() const;
  int tiles_unloaded() const;
  // Union of the active tiles (deduplicated by way id).
  CorridorData merged() const;
  const std::string& last_error() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// ---------------------------------------------------------------------------
// Full data facade for the world builder.
// ---------------------------------------------------------------------------
class DataWorld {
 public:
  DataWorld(CacheConfig cfg, LatLon origin, double tile_m = 2000.0, double radius_m = 3000.0,
            double ahead_m = 4000.0, double half_width_m = 600.0);
  ~DataWorld();

  Projection& projection();
  CorridorStore& corridors();
  DemCache& dem();
  CorridorStreamer& streamer();
  const NwrModel& nwr() const;
  // True when a Network Rail Track Model zip was found and parsed.
  bool has_nwr() const;
  const std::string& nwr_error() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// C ABI version string, for build checks from Godot.
extern "C" const char* ow_data_version();

}  // namespace ow
