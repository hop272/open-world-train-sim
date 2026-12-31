#include "ow/data.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

#include "internal.hpp"

namespace ow {

namespace {

const char* kUserAgent =
    "OpenWorldTrainSim/0.6.0 (Open World Mode C++ data layer; "
    "https://github.com/hop272/open-world-train-sim)";

const char* kOverpassEndpoints[] = {
    "https://overpass.osm.lat/api/interpreter",
    "https://maps.vk.com/osm/tools/overpass/api/interpreter",
    "https://maps.mail.ru/osm/tools/overpass/api/interpreter",
    "https://z.overpass-api.de/api/interpreter",
    "https://overpass-api.de/api/interpreter",
    "https://overpass.openstreetmap.fr/api/interpreter",
    "https://overpass.atownsend.org.uk/api/interpreter",
    "https://overpass.private.coffee/api/interpreter",
    "https://lz4.overpass-api.de/api/interpreter",
    "https://overpass.osm.ch/api/interpreter",
};

bool in_list(const std::string& v, std::initializer_list<const char*> list) {
  for (const char* s : list)
    if (v == s) return true;
  return false;
}

[[maybe_unused]] bool is_active_rail_kind(const std::string& k) {
  return k == "rail" || k == "light_rail" || k == "narrow_gauge" || k == "tram";
}

bool is_footway_highway(const std::string& h) {
  return in_list(h, {"footway", "path", "steps", "cycleway", "bridleway", "pedestrian",
                     "corridor", "raceway", "bus_guideway"});
}

bool is_drivable_highway(const std::string& h) {
  return in_list(h, {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified",
                     "residential", "living_street", "service", "motorway_link", "trunk_link",
                     "primary_link", "secondary_link", "tertiary_link", "road", "track"});
}

std::string fmt_bbox(const Bbox& b) {
  char buf[160];
  std::snprintf(buf, sizeof(buf), "%.5f,%.5f,%.5f,%.5f", b.south, b.west, b.north, b.east);
  return buf;
}

int parse_layer(const Tags& tags) {
  std::string l = tags.get("layer");
  if (l.empty()) return 0;
  try {
    return static_cast<int>(std::lround(std::stod(l)));
  } catch (...) {
    return 0;
  }
}

bool bridge_tag(const Tags& tags) {
  std::string b = lower(tags.get("bridge"));
  return !b.empty() && b != "no" && b != "false" && b != "0";
}

bool tunnel_tag(const Tags& tags) {
  std::string t = lower(tags.get("tunnel"));
  if (!t.empty() && t != "no" && t != "false" && t != "0") return true;
  std::string c = lower(tags.get("covered"));
  return c == "yes" || c == "true" || c == "1";
}

Tags read_tags(const nlohmann::json& el) {
  Tags tags;
  auto it = el.find("tags");
  if (it != el.end() && it->is_object()) {
    for (auto& [k, v] : it->items()) {
      if (v.is_string())
        tags.kv[k] = v.get<std::string>();
      else if (v.is_number())
        tags.kv[k] = v.dump();
      else if (v.is_boolean())
        tags.kv[k] = v.get<bool>() ? "yes" : "no";
    }
  }
  return tags;
}

std::vector<LatLon> read_geometry(const nlohmann::json& el) {
  std::vector<LatLon> pts;
  auto g = el.find("geometry");
  if (g == el.end() || !g->is_array()) return pts;
  pts.reserve(g->size());
  for (auto& p : *g) {
    if (p.is_object() && p.contains("lat") && p.contains("lon")) {
      pts.push_back({p["lat"].get<double>(), p["lon"].get<double>()});
    }
  }
  return pts;
}

std::string json_str(const nlohmann::json& el, const char* key) {
  auto it = el.find(key);
  if (it != el.end() && it->is_string()) return it->get<std::string>();
  return "";
}

double json_num(const nlohmann::json& el, const char* key, double def = 0.0) {
  auto it = el.find(key);
  if (it != el.end() && it->is_number()) return it->get<double>();
  return def;
}

}  // namespace

// --- Tags -------------------------------------------------------------------
bool Tags::has(const std::string& key) const { return kv.find(key) != kv.end(); }

std::string Tags::get(const std::string& key, const std::string& def) const {
  auto it = kv.find(key);
  return it == kv.end() ? def : it->second;
}

double Tags::number(const std::string& key, double def) const {
  auto it = kv.find(key);
  if (it == kv.end()) return def;
  try {
    return std::stod(it->second);
  } catch (...) {
    return def;
  }
}

// --- Bbox / LatLon ----------------------------------------------------------
bool Bbox::contains(LatLon p) const {
  return p.lat >= south && p.lat <= north && p.lon >= west && p.lon <= east;
}

Bbox Bbox::expanded(double deg) const {
  return Bbox(south - deg, west - deg, north + deg, east + deg);
}

double haversine_m(LatLon a, LatLon b) {
  const double R = 6371000.0;
  const double p1 = a.lat * M_PI / 180.0, p2 = b.lat * M_PI / 180.0;
  const double dp = (b.lat - a.lat) * M_PI / 180.0, dl = (b.lon - a.lon) * M_PI / 180.0;
  double s = std::sin(dp / 2) * std::sin(dp / 2) +
             std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
  return 2.0 * R * std::asin(std::min(1.0, std::sqrt(s)));
}

Bbox Bbox::around(LatLon p, double half_m) {
  double dlat = half_m / 110574.0;
  double dlon = half_m / (111320.0 * std::max(0.05, std::cos(p.lat * M_PI / 180.0)));
  return Bbox(p.lat - dlat, p.lon - dlon, p.lat + dlat, p.lon + dlon);
}

void CorridorData::merge_from(const CorridorData& other) {
  if (osm_timestamp.empty()) osm_timestamp = other.osm_timestamp;
  if (bbox.south == 0 && bbox.north == 0 && bbox.west == 0 && bbox.east == 0) {
    bbox = other.bbox;
  } else if (other.bbox.valid()) {
    bbox = Bbox(std::min(bbox.south, other.bbox.south), std::min(bbox.west, other.bbox.west),
                std::max(bbox.north, other.bbox.north), std::max(bbox.east, other.bbox.east));
  }
  std::set<long long> rail_ids;
  for (auto& w : rail_ways) rail_ids.insert(w.id);
  for (auto& w : other.rail_ways)
    if (!rail_ids.count(w.id)) {
      rail_ways.push_back(w);
      rail_ids.insert(w.id);
    }
  std::set<long long> road_ids;
  for (auto& r : roads) road_ids.insert(r.id);
  for (auto& r : other.roads)
    if (!road_ids.count(r.id)) {
      roads.push_back(r);
      road_ids.insert(r.id);
    }
  std::set<long long> plat_ids;
  for (auto& p : platforms) plat_ids.insert(p.id);
  for (auto& p : other.platforms)
    if (!plat_ids.count(p.id)) {
      platforms.push_back(p);
      plat_ids.insert(p.id);
    }
  for (auto& s : other.stations) {
    bool dup = false;
    for (auto& e : stations) {
      if (e.name == s.name && std::fabs(e.pos.lat - s.pos.lat) < 1e-6 &&
          std::fabs(e.pos.lon - s.pos.lon) < 1e-6) {
        dup = true;
        break;
      }
    }
    if (!dup) stations.push_back(s);
  }
  for (auto& n : other.rail_nodes) {
    bool dup = false;
    for (auto& e : rail_nodes) {
      if (e.kind == n.kind && std::fabs(e.pos.lat - n.pos.lat) < 1e-7 &&
          std::fabs(e.pos.lon - n.pos.lon) < 1e-7) {
        dup = true;
        break;
      }
    }
    if (!dup) rail_nodes.push_back(n);
  }
  for (auto& n : other.notes)
    if (std::find(notes.begin(), notes.end(), n) == notes.end()) notes.push_back(n);
}

const RailWay* CorridorData::rail_way(long long id) const {
  for (auto& w : rail_ways)
    if (w.id == id) return &w;
  return nullptr;
}

std::string CorridorData::summary() const {
  char buf[512];
  std::snprintf(buf, sizeof(buf),
                "corridor %.5f,%.5f..%.5f,%.5f source=%s rail_ways=%zu roads=%zu "
                "platforms=%zu stations=%zu nodes=%zu osm_base=%s",
                bbox.south, bbox.west, bbox.north, bbox.east, source.c_str(), rail_ways.size(),
                roads.size(), platforms.size(), stations.size(), rail_nodes.size(),
                osm_timestamp.empty() ? "?" : osm_timestamp.c_str());
  return buf;
}

// --- Config / cache dir -----------------------------------------------------
std::string default_cache_dir() {
  const char* env = std::getenv("LINUX_TRAINSIM_OPENWORLD_DIR");
  if (env && *env) return env;
  const char* xdg = std::getenv("XDG_CACHE_HOME");
  if (xdg && *xdg) return join_path(xdg, "linux-trainsim/openworld");
  const char* home = std::getenv("HOME");
  if (home && *home) return join_path(home, ".cache/linux-trainsim/openworld");
  return ".cache/linux-trainsim/openworld";
}

std::string default_nwr_dir() {
  std::vector<std::uint8_t> dummy;
  if (read_file("localdata/nwr/.keep", dummy)) return "localdata/nwr";
  // Repository root detection: AGENTS.md beside godot/.
  if (read_file("AGENTS.md", dummy)) return "localdata/nwr";
  if (read_file("../AGENTS.md", dummy)) return "../localdata/nwr";
  if (read_file("../../AGENTS.md", dummy)) return "../../localdata/nwr";
  return join_path(default_cache_dir(), "nwr");
}

CacheConfig default_cache_config() {
  CacheConfig c;
  c.cache_dir = default_cache_dir();
  c.nwr_dir = default_nwr_dir();
  return c;
}

// --- Overpass query ---------------------------------------------------------
std::string corridor_query(const Bbox& bbox) {
  const std::string b = fmt_bbox(bbox);
  std::ostringstream q;
  // Corridor query layers: rail,
  // stations, platforms, rail nodes, buildings, roads, water, land use,
  // barriers, trees, lamps and small street furniture.
  q << "[out:json][timeout:90];("
    << "way[\"railway\"~\"^(rail|light_rail|narrow_gauge|tram|subway|disused|abandoned|"
       "dismantled|razed|preserved|construction)$\"]]("
    << b << ");"
    << "way[\"railway\"=\"platform\"](" << b << ");"
    << "way[\"railway\"~\"^(station|halt)$\"]](" << b << ");"
    << "way[\"public_transport\"~\"^(station|platform)$\"]](" << b << ");"
    << "node[\"railway\"~\"^(station|halt|platform|signal|catenary_mast|buffer_stop|crossing|"
       "level_crossing|switch|derail|milestone|signal_box|trainee_signal)$\"]]("
    << b << ");"
    << "node[\"public_transport\"~\"^(station|platform)$\"]](" << b << ");"
    << "way[\"building\"]](" << b << ");"
    << "way[\"building:part\"]](" << b << ");"
    << "relation[\"building\"]](" << b << ");"
    << "relation[\"building:part\"]](" << b << ");"
    << "way[\"highway\"]](" << b << ");"
    << "way[\"waterway\"]](" << b << ");"
    << "way[\"natural\"=\"water\"]](" << b << ");"
    << "way[\"landuse\"=\"reservoir\"]](" << b << ");"
    << "way[\"natural\"~\"^(wood|scrub|heath|grassland|wetland|tree_row|sand|beach|bare_rock|"
       "scree|shingle)$\"]]("
    << b << ");"
    << "way[\"barrier\"~\"^(hedge|fence|wall|retaining_wall|guard_rail|city_wall|hedge_bank|"
       "ditch)$\"]]("
    << b << ");"
    << "way[\"man_made\"=\"gantry\"]](" << b << ");"
    << "way[\"landuse\"~\"^(forest|grass|meadow|farmland|farmyard|residential|industrial|"
       "commercial|retail|recreation_ground|orchard|vineyard|village_green|cemetery|quarry|"
       "brownfield|greenfield|railway|allotments|construction|landfill)$\"]]("
    << b << ");"
    << "way[\"leisure\"~\"^(park|garden|pitch|golf_course|nature_reserve|common)$\"]](" << b << ");"
    << "node[\"natural\"=\"tree\"]](" << b << ");"
    << "node[\"highway\"~\"^(street_lamp|traffic_signals)$\"]](" << b << ");"
    << "node[\"power\"=\"catenary_mast\"]](" << b << ");"
    << "node[\"amenity\"~\"^(bench|waste_basket|bins|shelter|shelters|bicycle_parking|post_box|"
       "fountain|drinking_water)$\"]]("
    << b << ");"
    << "node[\"shop\"]](" << b << ");"
    << ");out tags geom;";
  return q.str();
}

static std::string rail_query(const Bbox& bbox) {
  const std::string b = fmt_bbox(bbox);
  std::ostringstream q;
  q << "[out:json][timeout:30];("
    << "way[\"railway\"~\"^(rail|light_rail|narrow_gauge|tram|subway|disused|abandoned|"
       "dismantled|razed|preserved|construction|proposed)$\"]("
    << b << ");"
    << "way[\"railway\"=\"platform\"](" << b << ");"
    << "node[\"railway\"~\"^(station|halt|tram_stop|level_crossing|crossing|switch|platform)$\"]("
    << b << ");"
    << ");out tags geom;";
  return q.str();
}

// --- Parser -----------------------------------------------------------------
CorridorData parse_overpass_corridor(const std::string& json_text, const Bbox& bbox,
                                     std::string* error) {
  CorridorData data;
  data.bbox = bbox;
  try {
    auto root = nlohmann::json::parse(json_text);
    if (!root.is_object() || !root.contains("elements") || !root["elements"].is_array()) {
      if (error) *error = "Overpass reply has no elements";
      return data;
    }
    if (root.contains("osm3s") && root["osm3s"].is_object()) {
      auto& o = root["osm3s"];
      if (o.contains("timestamp_osm_base") && o["timestamp_osm_base"].is_string())
        data.osm_timestamp = o["timestamp_osm_base"].get<std::string>();
    }
    const auto& elements = root["elements"];
    if (elements.empty()) {
      if (error) *error = "empty Overpass reply";
      return data;
    }
    for (const auto& el : elements) {
      std::string type = json_str(el, "type");
      long long id = 0;
      if (el.contains("id") && el["id"].is_number_integer()) id = el["id"].get<long long>();
      Tags tags = read_tags(el);
      if (tags.kv.empty()) continue;

      if (type == "node") {
        LatLon pos{json_num(el, "lat"), json_num(el, "lon")};
        std::string railway = tags.get("railway");
        if (railway == "station" || railway == "halt" || railway == "tram_stop") {
          Station s;
          s.id = id;
          s.name = tags.get("name");
          s.ref = tags.get("ref");
          s.kind = railway;
          s.pos = pos;
          s.from_node = true;
          s.tags = tags;
          data.stations.push_back(s);
        }
        if (!railway.empty() || tags.has("public_transport")) {
          RailNode n;
          n.id = id;
          n.pos = pos;
          n.kind = railway.empty() ? tags.get("public_transport") : railway;
          n.name = tags.get("name");
          n.tags = tags;
          data.rail_nodes.push_back(n);
        }
        continue;
      }
      if (type == "way") {
        std::vector<LatLon> pts = read_geometry(el);
        if (pts.size() < 2) continue;
        std::string railway = tags.get("railway");
        if (railway == "platform" ||
            (tags.get("public_transport") == "platform" &&
             (tags.has("railway") || tags.get("train") == "yes"))) {
          Platform p;
          p.id = id;
          p.name = tags.get("name");
          p.ref = tags.get("ref");
          p.points = pts;
          p.area = pts.size() >= 4 && std::fabs(pts.front().lat - pts.back().lat) < 1e-7 &&
                   std::fabs(pts.front().lon - pts.back().lon) < 1e-7;
          p.tags = tags;
          data.platforms.push_back(p);
          continue;
        }
        if (railway == "station" || railway == "halt") {
          Station s;
          s.id = id;
          s.name = tags.get("name");
          s.ref = tags.get("ref");
          s.kind = railway;
          double lat = 0, lon = 0;
          for (auto& p : pts) {
            lat += p.lat;
            lon += p.lon;
          }
          s.pos = {lat / pts.size(), lon / pts.size()};
          s.from_node = false;
          s.tags = tags;
          data.stations.push_back(s);
          continue;
        }
        if (in_list(railway, {"rail", "light_rail", "narrow_gauge", "tram", "subway", "disused",
                              "abandoned", "dismantled", "razed", "preserved", "construction",
                              "proposed", "funicular"})) {
          RailWay w;
          w.id = id;
          w.railway = railway;
          w.name = tags.get("name");
          w.usage = tags.get("usage");
          w.service = tags.get("service");
          w.ref = tags.get("ref");
          w.gauge = tags.get("gauge");
          w.electrified = tags.get("electrified");
          w.maxspeed = tags.get("maxspeed");
          w.bridge = bridge_tag(tags);
          w.tunnel = tunnel_tag(tags);
          w.layer = parse_layer(tags);
          w.points = pts;
          w.tags = tags;
          data.rail_ways.push_back(w);
          continue;
        }
        std::string highway = tags.get("highway");
        if (!highway.empty()) {
          Road r;
          r.id = id;
          r.highway = highway;
          r.name = tags.get("name");
          r.surface = tags.get("surface");
          r.tracktype = tags.get("tracktype");
          r.bridge = bridge_tag(tags);
          r.tunnel = tunnel_tag(tags);
          r.covered = lower(tags.get("covered")) == "yes";
          r.is_footway = is_footway_highway(highway);
          r.is_drivable = is_drivable_highway(highway);
          std::string oneway = tags.get("oneway");
          r.oneway = oneway == "yes" || oneway == "1" || oneway == "-1" || oneway == "true";
          std::string access = lower(tags.get("access"));
          std::string motor = lower(tags.get("motor_vehicle"));
          if (motor == "no" || motor == "private") r.is_drivable = false;
          if (r.is_drivable && (access == "no" || access == "foot" || access == "bicycle"))
            r.is_drivable = false;
          r.layer = parse_layer(tags);
          r.width_m = tags.number("width", 0.0);
          r.lanes = tags.number("lanes", 0.0);
          r.points = pts;
          r.tags = tags;
          data.roads.push_back(r);
        }
        continue;
      }
    }
    if (error) error->clear();
  } catch (const std::exception& e) {
    if (error) *error = std::string("bad Overpass JSON: ") + e.what();
    return CorridorData();
  }
  return data;
}

// --- Store ------------------------------------------------------------------
CorridorStore::CorridorStore(CacheConfig cfg) : cfg_(std::move(cfg)) {
  if (cfg_.cache_dir.empty()) cfg_.cache_dir = default_cache_dir();
  if (cfg_.nwr_dir.empty()) cfg_.nwr_dir = default_nwr_dir();
}

std::string CorridorStore::cache_file(const Bbox& bbox) const {
  char name[160];
  std::snprintf(name, sizeof(name), "corridor_%.4f_%.4f_%.4f_%.4f.json.zst", bbox.south,
                bbox.west, bbox.north, bbox.east);
  return join_path(join_path(cfg_.cache_dir, "corridor"), name);
}

CorridorData CorridorStore::load(const Bbox& bbox) { return load_impl(bbox, false); }

CorridorData CorridorStore::load_rail(const Bbox& bbox) { return load_impl(bbox, true); }

CorridorData CorridorStore::load_impl(const Bbox& bbox, bool rail_only) {
  last_error_.clear();
  std::string file = cache_file(bbox);
  if (rail_only) file = file.substr(0, file.size() - 8) + ".rail.json.zst";
  std::vector<std::uint8_t> raw;
  std::string json_text;
  std::string cache_problem;
  FILE* probe = std::fopen(file.c_str(), "rb");
  const bool file_exists = probe != nullptr;
  if (probe) std::fclose(probe);
  if (read_file(file, raw)) {
    if (raw.empty()) {
      cache_problem = "is empty";
    } else {
      std::vector<std::uint8_t> plain;
      if (zstd_decompress(raw.data(), raw.size(), plain)) {
        json_text.assign(plain.begin(), plain.end());
        ++cache_hits_;
      } else {
        cache_problem = "is cut short or not valid zstd data";
      }
    }
  } else if (file_exists) {
    cache_problem = "cannot be read";
  }
  if (!cache_problem.empty()) {
    std::fprintf(stderr, "[ow] corridor cache %s %s; %s\n", file.c_str(), cache_problem.c_str(),
                 cfg_.offline ? "running without cached map data" : "fetching it again");
  }
  std::string source = "cache";
  if (json_text.empty()) {
    if (cfg_.offline) {
      last_error_ = cache_problem.empty() ? ("offline and no cache at " + file)
                                          : ("offline and cached map data " + cache_problem + " at " + file);
      return CorridorData();
    }
    std::string query = rail_only ? rail_query(bbox) : corridor_query(bbox);
    std::vector<std::string> endpoints = cfg_.overpass_endpoints;
    if (endpoints.empty())
      for (const char* e : kOverpassEndpoints) endpoints.push_back(e);
    std::string last;
    for (auto& url : endpoints) {
      HttpResponse r = http_post(url, "data=" + [&] {
        // Percent-encode the query for application/x-www-form-urlencoded.
        static const char* hex = "0123456789ABCDEF";
        std::string enc;
        enc.reserve(query.size() * 3);
        for (unsigned char c : query) {
          if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == '.' || c == '~')
            enc.push_back(static_cast<char>(c));
          else {
            enc.push_back('%');
            enc.push_back(hex[c >> 4]);
            enc.push_back(hex[c & 15]);
          }
        }
        return enc;
      }(), "application/x-www-form-urlencoded", kUserAgent, cfg_.connect_timeout_s,
        cfg_.request_timeout_s);
      if (!r.ok()) {
        last = url + ": " + (r.error.empty() ? "HTTP " + std::to_string(r.status) : r.error);
        continue;
      }
      // Quick sanity check: valid JSON with an elements array.
      if (r.body.find("\"elements\"") == std::string::npos) {
        last = url + ": reply is not Overpass JSON";
        continue;
      }
      std::string err;
      CorridorData tmp = parse_overpass_corridor(r.body, bbox, &err);
      if (!err.empty()) {
        last = url + ": " + err;
        continue;
      }
      json_text = r.body;
      source = "overpass";
      ++fetch_count_;
      std::vector<std::uint8_t> packed;
      if (zstd_compress(json_text.data(), json_text.size(), packed)) {
        ensure_dir(join_path(cfg_.cache_dir, "corridor"));
        write_file_atomic(file, packed.data(), packed.size());
      }
      break;
    }
    if (json_text.empty()) {
      last_error_ = "Overpass fetch failed: " + last;
      return CorridorData();
    }
  }
  std::string err;
  CorridorData data = parse_overpass_corridor(json_text, bbox, &err);
  if (!err.empty()) {
    last_error_ = err;
    return CorridorData();
  }
  data.source = source;
  return data;
}

}  // namespace ow
