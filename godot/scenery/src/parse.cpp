// Parse scenery layers from a cached Overpass reply (ways with geometry, nodes,
// relations with member geometry). Same data the Rust Open World mode reads.
#include "ow/scenery.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

namespace ow {
namespace {

bool in_list(const std::string& v, std::initializer_list<const char*> list) {
  for (const char* s : list)
    if (v == s) return true;
  return false;
}
std::string lower_str(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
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
double tag_len(const Tags& t, const std::string& key) {
  std::string s = lower_str(t.get(key));
  if (s.empty()) return 0.0;
  // "12", "12.5 m", "12m", "45 ft"
  char* end = nullptr;
  double v = std::strtod(s.c_str(), &end);
  if (end == s.c_str() || !(v > 0.0)) return 0.0;
  std::string rest(end);
  if (rest.find("ft") != std::string::npos || rest.find('\'') != std::string::npos) v *= 0.3048;
  return v;
}
int parse_layer(const Tags& tags) {
  std::string l = tags.get("layer");
  if (l.empty()) return 0;
  try {
    return (int)std::lround(std::stod(l));
  } catch (...) {
    return 0;
  }
}
bool is_yes(const Tags& tags, const std::string& key) {
  std::string v = lower_str(tags.get(key));
  return !v.empty() && v != "no" && v != "false" && v != "0";
}
std::vector<LatLon> read_geometry(const nlohmann::json& el) {
  std::vector<LatLon> pts;
  auto g = el.find("geometry");
  if (g == el.end() || !g->is_array()) return pts;
  pts.reserve(g->size());
  for (auto& p : *g) {
    if (p.is_object() && p.contains("lat") && p.contains("lon"))
      pts.push_back({p["lat"].get<double>(), p["lon"].get<double>()});
  }
  return pts;
}
bool nearly_closed(const std::vector<LatLon>& pts) {
  if (pts.size() < 4) return false;
  const LatLon& a = pts.front();
  const LatLon& b = pts.back();
  return std::fabs(a.lat - b.lat) < 1e-6 && std::fabs(a.lon - b.lon) < 1e-6;
}
// Remove the closing duplicate point; returns false if too few points.
bool open_ring(const std::vector<LatLon>& in, std::vector<LatLon>& out) {
  out = in;
  if (out.size() >= 2) {
    const LatLon& a = out.front();
    const LatLon& b = out.back();
    if (std::fabs(a.lat - b.lat) < 1e-6 && std::fabs(a.lon - b.lon) < 1e-6) out.pop_back();
  }
  // Collapse consecutive duplicates.
  std::vector<LatLon> clean;
  clean.reserve(out.size());
  for (const LatLon& p : out) {
    if (!clean.empty() && std::fabs(clean.back().lat - p.lat) < 1e-8 && std::fabs(clean.back().lon - p.lon) < 1e-8)
      continue;
    clean.push_back(p);
  }
  out.swap(clean);
  return out.size() >= 3;
}
bool pt_in_ring(const LatLon& p, const std::vector<LatLon>& ring) {
  bool in = false;
  const size_t n = ring.size();
  for (size_t i = 0, j = n - 1; i < n; j = i++) {
    const LatLon& a = ring[i];
    const LatLon& b = ring[j];
    if (((a.lat > p.lat) != (b.lat > p.lat)) &&
        (p.lon < (b.lon - a.lon) * (p.lat - a.lat) / ((b.lat - a.lat) + 1e-30) + a.lon))
      in = !in;
  }
  return in;
}

// Classification of an area way/relation by its tags.
std::string area_kind(const Tags& t) {
  const std::string natural = lower_str(t.get("natural"));
  const std::string landuse = lower_str(t.get("landuse"));
  const std::string leisure = lower_str(t.get("leisure"));
  const std::string waterway = lower_str(t.get("waterway"));
  if (natural == "water" || landuse == "reservoir" || waterway == "riverbank" || waterway == "dock" ||
      natural == "bay" || natural == "strait")
    return "water";
  if (natural == "bare_rock" || natural == "scree" || natural == "rock") return "rock";
  if (natural == "sand" || natural == "beach" || natural == "shingle") return "sand";
  if (natural == "wetland") return "wetland";
  if (natural == "wood" || landuse == "forest") return "wood";
  if (natural == "scrub" || natural == "heath" || natural == "grassland") return "scrub";
  if (landuse == "brownfield" || landuse == "greenfield" || landuse == "construction" || landuse == "railway" ||
      landuse == "quarry" || landuse == "landfill")
    return "waste";
  if (landuse == "farmland" || landuse == "farmyard" || landuse == "orchard" || landuse == "allotments")
    return "farmland";
  if (leisure == "park" || leisure == "garden" || leisure == "nature_reserve" || leisure == "common" ||
      leisure == "golf_course" || leisure == "pitch" || leisure == "playing_fields" || leisure == "recreation_ground" ||
      landuse == "recreation_ground" || landuse == "village_green" || landuse == "cemetery" || landuse == "grass" ||
      landuse == "meadow" || natural == "fell" || natural == "moor")
    return "green";
  return "";
}
std::string barrier_kind(const Tags& t) {
  const std::string b = lower_str(t.get("barrier"));
  if (b.empty() || b == "no") return "";
  return "barrier:" + b;
}

void add_area(SceneryData& out, long long id, const std::string& kind, std::vector<LatLon> outer,
              std::vector<std::vector<LatLon>> holes, const Tags& tags, bool require_closed) {
  std::vector<LatLon> ring;
  if (require_closed && !nearly_closed(outer)) return;
  if (!open_ring(outer, ring)) return;
  std::vector<std::vector<LatLon>> hs;
  for (const auto& h : holes) {
    std::vector<LatLon> hr;
    if (nearly_closed(h) && open_ring(h, hr)) hs.push_back(std::move(hr));
  }
  AreaFeature a;
  a.id = id;
  a.kind = kind;
  a.outer = std::move(ring);
  a.holes = std::move(hs);
  a.tags = tags;
  out.areas.push_back(std::move(a));
}

void parse_relation(const nlohmann::json& el, long long id, const Tags& tags, SceneryData& out) {
  std::string type = lower_str(tags.get("type"));
  if (type != "multipolygon" && type != "boundary") return;
  // Collect outer and inner rings from member geometry.
  std::vector<std::vector<LatLon>> outers, inners;
  auto mit = el.find("members");
  if (mit == el.end() || !mit->is_array()) return;
  for (auto& m : *mit) {
    if (!m.is_object()) continue;
    if (m.value("type", std::string()) != "way") continue;
    std::string role = lower_str(m.value("role", std::string()));
    std::vector<LatLon> g = read_geometry(m);
    if (g.size() < 3) continue;
    if (role == "inner") {
      inners.push_back(std::move(g));
    } else if (role == "outer" || role.empty()) {
      outers.push_back(std::move(g));
    }
  }
  if (outers.empty()) return;

  const std::string b = tags.get("building");
  const std::string bp = tags.get("building:part");
  const bool is_building = (!b.empty() && lower_str(b) != "no") || (!bp.empty() && lower_str(bp) != "no");
  if (is_building) {
    for (auto& o : outers) {
      std::vector<LatLon> ring;
      if (!open_ring(o, ring)) continue;
      BuildingOutline bo;
      bo.id = id;
      bo.part = (b.empty() || lower_str(b) == "no") && !bp.empty();
      bo.outer = ring;
      for (auto& in : inners) {
        std::vector<LatLon> hr;
        if (!open_ring(in, hr)) continue;
        if (pt_in_ring(hr.front(), ring)) bo.holes.push_back(std::move(hr));
      }
      bo.tags = tags;
      out.buildings.push_back(std::move(bo));
    }
    return;
  }
  const std::string kind = area_kind(tags);
  if (!kind.empty()) {
    for (auto& o : outers) {
      std::vector<LatLon> ring;
      if (!open_ring(o, ring)) continue;
      std::vector<std::vector<LatLon>> hs;
      for (auto& in : inners) {
        std::vector<LatLon> hr;
        if (!open_ring(in, hr)) continue;
        if (pt_in_ring(hr.front(), ring)) hs.push_back(std::move(hr));
      }
      add_area(out, id, kind, o, hs, tags, false);
    }
  }
}

}  // namespace

void parse_scenery_layers(const std::string& json, SceneryData& out) {
  out = SceneryData();
  auto root = nlohmann::json::parse(json, nullptr, false);
  if (root.is_discarded() || !root.is_object() || !root.contains("elements") || !root["elements"].is_array())
    return;
  for (const auto& el : root["elements"]) {
    if (!el.is_object()) continue;
    std::string type = el.value("type", std::string());
    long long id = 0;
    if (el.contains("id") && el["id"].is_number_integer()) id = el["id"].get<long long>();
    Tags tags = read_tags(el);
    if (tags.kv.empty()) continue;

    if (type == "node") {
      LatLon pos{el.value("lat", 0.0), el.value("lon", 0.0)};
      if (std::fabs(pos.lat) < 1e-9 && std::fabs(pos.lon) < 1e-9) continue;
      const std::string natural = lower_str(tags.get("natural"));
      if (natural == "tree") {
        TreeFeature t;
        t.id = id;
        t.pos = pos;
        t.tags = tags;
        t.height = tag_len(tags, "height");
        // Species: leaf_type / genus / species / kind, combined into one key string.
        std::string sp = lower_str(tags.get("species"));
        if (sp.empty()) sp = lower_str(tags.get("genus"));
        if (sp.empty()) sp = lower_str(tags.get("taxon"));
        std::string kind = sp;
        if (!kind.empty()) kind += "|";
        kind += lower_str(tags.get("leaf_type"));
        t.species = kind;
        out.trees.push_back(std::move(t));
        continue;
      }
      ItemFeature it;
      it.id = id;
      it.pos = pos;
      it.tags = tags;
      const std::string railway = lower_str(tags.get("railway"));
      const std::string highway = lower_str(tags.get("highway"));
      const std::string amenity = lower_str(tags.get("amenity"));
      const std::string man_made = lower_str(tags.get("man_made"));
      const std::string power = lower_str(tags.get("power"));
      if (railway == "signal") it.kind = "signal";
      else if (railway == "catenary_mast" || power == "catenary_mast" || power == "portal") it.kind = "catenary_mast";
      else if (highway == "street_lamp") it.kind = "lamp";
      else if (highway == "traffic_signals") it.kind = "traffic_signals";
      else if (man_made == "gantry") it.kind = "gantry";
      else if (in_list(amenity, {"bench", "waste_basket", "bins", "shelter", "shelters", "bicycle_parking", "post_box",
                                 "fountain", "drinking_water", "recycling", "clock", "telephone"}))
        it.kind = "amenity:" + amenity;
      if (!it.kind.empty()) out.items.push_back(std::move(it));
      continue;
    }

    if (type == "relation") {
      parse_relation(el, id, tags, out);
      continue;
    }
    if (type != "way") continue;

    std::vector<LatLon> pts = read_geometry(el);
    if (pts.size() < 2) continue;

    // --- building outline ------------------------------------------------
    const std::string b = tags.get("building");
    const std::string bp = tags.get("building:part");
    const bool has_b = !b.empty() && lower_str(b) != "no";
    const bool has_bp = !bp.empty() && lower_str(bp) != "no";
    if (has_b || has_bp) {
      std::vector<LatLon> ring;
      if (nearly_closed(pts) && open_ring(pts, ring)) {
        BuildingOutline bo;
        bo.id = id;
        bo.part = !has_b;
        bo.outer = std::move(ring);
        bo.tags = tags;
        out.buildings.push_back(std::move(bo));
      }
      // A building way can also carry other tags (rare); stop here.
      continue;
    }

    // --- railway ways (only bridge / tunnel tagged ones are needed) -------
    const std::string railway = lower_str(tags.get("railway"));
    if (in_list(railway, {"rail", "light_rail", "narrow_gauge", "tram", "subway", "preserved", "disused",
                          "abandoned", "construction", "proposed"})) {
      LineFeature lf;
      lf.id = id;
      lf.kind = "railway:" + railway;
      lf.bridge = is_yes(tags, "bridge");
      lf.layer = parse_layer(tags);
      // A tunnel is a tunnel tag, a covered way, or a way below layer 0.
      // An explicit tunnel=no wins over the layer hint.
      const bool tunnel_no = tags.has("tunnel") && !is_yes(tags, "tunnel");
      lf.tunnel = !tunnel_no && (is_yes(tags, "tunnel") || lower_str(tags.get("covered")) == "yes" || lf.layer < 0);
      lf.points = pts;
      lf.tags = tags;
      // All live rail ways are kept (the electrified tag decides overhead wires;
      // only bridge / tunnel tagged ones become structures).
      if (railway == "rail" || railway == "light_rail" || lf.bridge || lf.tunnel)
        out.rail_ways.push_back(std::move(lf));
      continue;
    }

    // --- highways ----------------------------------------------------------
    const std::string highway = lower_str(tags.get("highway"));
    if (!highway.empty() && highway != "bus_stop" && highway != "elevator" && highway != "via_ferrata") {
      LineFeature lf;
      lf.id = id;
      lf.kind = "highway:" + highway;
      lf.sub = highway;
      lf.bridge = is_yes(tags, "bridge");
      lf.layer = parse_layer(tags);
      const bool tunnel_no = tags.has("tunnel") && !is_yes(tags, "tunnel");
      lf.tunnel = !tunnel_no && (is_yes(tags, "tunnel") || lower_str(tags.get("covered")) == "yes" || lf.layer < 0);
      lf.covered = lower_str(tags.get("covered")) == "yes";
      lf.points = pts;
      lf.tags = tags;
      out.roads.push_back(std::move(lf));
      // Roads may also be barriers rarely; nothing else to collect.
      continue;
    }

    // --- waterways ----------------------------------------------------------
    const std::string waterway = lower_str(tags.get("waterway"));
    if (!waterway.empty()) {
      const bool river_area = (waterway == "river" || waterway == "canal") && nearly_closed(pts) &&
                              lower_str(tags.get("natural")) == "water";
      if (waterway == "riverbank" || waterway == "dock" || river_area) {
        add_area(out, id, "water", pts, {}, tags, true);
      } else if (in_list(waterway, {"river", "canal", "stream", "brook", "drain", "ditch", "tidal_channel", "rapids",
                                    "waterfall", "weir", "dam", "lock_gate"})) {
        if (waterway == "river" || waterway == "canal" || waterway == "stream" || waterway == "brook" ||
            waterway == "tidal_channel") {
          LineFeature lf;
          lf.id = id;
          lf.kind = "waterway";
          lf.sub = waterway;
          lf.tunnel = is_yes(tags, "tunnel") || lower_str(tags.get("covered")) == "yes";
          lf.points = pts;
          lf.tags = tags;
          out.water_lines.push_back(std::move(lf));
        }
      }
      continue;
    }

    // --- barriers / hedges / tree rows ------------------------------------
    std::string bk = barrier_kind(tags);
    if (bk.empty() && lower_str(tags.get("natural")) == "tree_row") bk = "tree_row";
    if (!bk.empty()) {
      LineFeature lf;
      lf.id = id;
      lf.kind = bk;
      lf.closed = nearly_closed(pts);
      lf.points = pts;
      lf.tags = tags;
      out.barriers.push_back(std::move(lf));
      continue;
    }

    // --- areas ----------------------------------------------------------------
    const std::string kind = area_kind(tags);
    if (!kind.empty() && nearly_closed(pts)) add_area(out, id, kind, pts, {}, tags, true);
  }
}

}  // namespace ow
