// Open World map core implementation. See ow_map.hpp.
#include "ow_map.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>

#include "ow_json.hpp"
#include "miniz/miniz.h"

namespace owm {

static const double PI = 3.14159265358979323846;

static double rad(double d) { return d * PI / 180.0; }

// ---------------------------------------------------------------- Bbox

Bbox Bbox::around(LatLon a, LatLon b, double margin_deg) {
    Bbox r;
    r.south = std::min(a.lat, b.lat) - margin_deg;
    r.west = std::min(a.lon, b.lon) - margin_deg;
    r.north = std::max(a.lat, b.lat) + margin_deg;
    r.east = std::max(a.lon, b.lon) + margin_deg;
    return r;
}
Bbox Bbox::tile_at(double lat, double lon, double step) {
    Bbox r;
    r.south = std::floor(lat / step) * step;
    r.west = std::floor(lon / step) * step;
    r.north = r.south + step;
    r.east = r.west + step;
    return r;
}
Bbox Bbox::expand(double m) const { return Bbox{south - m, west - m, north + m, east + m}; }
Bbox Bbox::snap_out(double step) const {
    Bbox r;
    r.south = std::floor(south / step) * step;
    r.west = std::floor(west / step) * step;
    r.north = std::ceil(north / step) * step;
    r.east = std::ceil(east / step) * step;
    return r;
}
std::vector<Bbox> Bbox::tiles(double step) const {
    Bbox sn = snap_out(step);
    int nx = std::max(1, (int)std::lround((sn.east - sn.west) / step));
    int ny = std::max(1, (int)std::lround((sn.north - sn.south) / step));
    if (nx * ny > 9) return {sn};
    std::vector<Bbox> out;
    out.reserve((size_t)(nx * ny));
    for (int iy = 0; iy < ny; ++iy)
        for (int ix = 0; ix < nx; ++ix) {
            Bbox b;
            b.south = sn.south + iy * step;
            b.west = sn.west + ix * step;
            b.north = b.south + step;
            b.east = b.west + step;
            out.push_back(b);
        }
    return out;
}
bool Bbox::contains(LatLon p) const {
    return p.lat >= south && p.lat <= north && p.lon >= west && p.lon <= east;
}
bool Bbox::contains_box(const Bbox &o) const {
    return o.south >= south && o.north <= north && o.west >= west && o.east <= east;
}
bool Bbox::intersects(const Bbox &o) const {
    return !(o.south > north || o.north < south || o.west > east || o.east < west);
}

// ---------------------------------------------------------------- strings

static std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}
static std::string lower_ascii(std::string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}
static bool ieq(const std::string &a, const char *b) {
    return lower_ascii(a) == lower_ascii(b);
}
static bool starts_with(const std::string &s, const char *p) {
    size_t n = std::strlen(p);
    return s.size() >= n && s.compare(0, n, p) == 0;
}
static bool ends_with(const std::string &s, const char *p) {
    size_t n = std::strlen(p);
    return s.size() >= n && s.compare(s.size() - n, n, p) == 0;
}
static bool is_digits_dot(const std::string &s) {
    if (s.empty()) return false;
    bool digit = false;
    for (char c : s) {
        if (c >= '0' && c <= '9') digit = true;
        else if (c != '.') return false;
    }
    return digit;
}
static bool parse_double_strict(const std::string &s, double &out) {
    std::string t = trim(s);
    if (t.empty()) return false;
    char *end = nullptr;
    out = std::strtod(t.c_str(), &end);
    if (!end || *end != 0) return false;
    return std::isfinite(out);
}
static bool parse_int_strict(const std::string &s, int &out) {
    std::string t = trim(s);
    if (t.empty()) return false;
    char *end = nullptr;
    long v = std::strtol(t.c_str(), &end, 10);
    if (!end || *end != 0) return false;
    out = (int)v;
    return true;
}

std::string url_encode(const std::string &text) {
    static const char *hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() * 3);
    for (unsigned char b : text) {
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '-' ||
            b == '_' || b == '.' || b == '~') {
            out.push_back((char)b);
        } else {
            out.push_back('%');
            out.push_back(hex[b >> 4]);
            out.push_back(hex[b & 15]);
        }
    }
    return out;
}

std::string rail_query(const Bbox &bbox) {
    char b[128];
    std::snprintf(b, sizeof(b), "%.5f,%.5f,%.5f,%.5f", bbox.south, bbox.west, bbox.north, bbox.east);
    std::string q = "[out:json][timeout:12];(";
    q += "way[\"railway\"~\"^(rail|light_rail|narrow_gauge|tram|subway|disused|abandoned|dismantled|razed|preserved|construction)$\"](";
    q += b;
    q += ");way[\"railway\"~\"^(station|halt)$\"](";
    q += b;
    q += ");way[\"public_transport\"=\"station\"](";
    q += b;
    q += ");node[\"railway\"~\"^(station|halt)$\"](";
    q += b;
    q += ");node[\"public_transport\"=\"station\"](";
    q += b;
    q += ");node[\"place\"~\"^(city|town|village|suburb|hamlet)$\"](";
    q += b;
    q += "););out tags geom;";
    return q;
}

std::string corridor_query(const Bbox &bbox) {
    char b[128];
    std::snprintf(b, sizeof(b), "%.6f,%.6f,%.6f,%.6f", bbox.south, bbox.west, bbox.north, bbox.east);
    std::string q = "[out:json][timeout:90];(";
    const char *patterns[] = {
        "way[\"railway\"~\"^(rail|light_rail|narrow_gauge|tram|subway|disused|abandoned|dismantled|razed|preserved|construction)$\"](%s);",
        "way[\"railway\"=\"platform\"](%s);",
        "way[\"railway\"~\"^(station|halt)$\"](%s);",
        "way[\"public_transport\"~\"^(station|platform)$\"](%s);",
        "node[\"railway\"~\"^(station|halt|platform|signal|catenary_mast|buffer_stop|crossing|level_crossing|switch|derail|milestone|signal_box|trainee_signal)$\"](%s);",
        "node[\"public_transport\"~\"^(station|platform)$\"](%s);",
        "way[\"building\"](%s);",
        "way[\"building:part\"](%s);",
        "relation[\"building\"](%s);",
        "relation[\"building:part\"](%s);",
        "way[\"highway\"](%s);",
        "way[\"waterway\"](%s);",
        "way[\"natural\"=\"water\"](%s);",
        "way[\"landuse\"=\"reservoir\"](%s);",
        "way[\"natural\"~\"^(wood|scrub|heath|grassland|wetland|tree_row|sand|beach|bare_rock|scree|shingle)$\"](%s);",
        "way[\"barrier\"~\"^(hedge|fence|wall|retaining_wall|guard_rail|city_wall|hedge_bank|ditch)$\"](%s);",
        "way[\"man_made\"=\"gantry\"](%s);",
        "way[\"landuse\"~\"^(forest|grass|meadow|farmland|farmyard|residential|industrial|commercial|retail|recreation_ground|orchard|vineyard|village_green|cemetery|quarry|brownfield|greenfield|railway|allotments|construction|landfill)$\"](%s);",
        "way[\"leisure\"~\"^(park|garden|pitch|golf_course|nature_reserve|common)$\"](%s);",
        "node[\"natural\"=\"tree\"](%s);",
        "node[\"highway\"~\"^(street_lamp|traffic_signals)$\"](%s);",
        "node[\"power\"=\"catenary_mast\"](%s);",
        "node[\"amenity\"~\"^(bench|waste_basket|bins|shelter|shelters|bicycle_parking|post_box|fountain|drinking_water)$\"](%s);",
        "node[\"shop\"](%s);",
    };
    for (const char *p : patterns) {
        char buf[1024];
        std::snprintf(buf, sizeof(buf), p, b);
        q += buf;
    }
    q += ");out body geom;";
    return q;
}

std::string nominatim_url(const std::string &query) {
    return "https://nominatim.openstreetmap.org/search?format=jsonv2&limit=8&addressdetails=0&q=" +
           url_encode(trim(query));
}

std::string plain_map_error(const std::string &error) {
    std::string low = lower_ascii(error);
    if (low.find("no rail data") != std::string::npos || low.find("no railway data") != std::string::npos)
        return "no railway data for this area";
    if (low.find("timed out") != std::string::npos || low.find("timeout") != std::string::npos ||
        low.find("no mirror answered") != std::string::npos || low.find("all mirrors failed") != std::string::npos ||
        low.find("empty overpass") != std::string::npos || low.find("not overpass json") != std::string::npos ||
        low.find("http ") != std::string::npos || low.find("html") != std::string::npos)
        return "The map service did not answer. Check your internet connection, then click Retry.";
    if (low.find("network error") != std::string::npos || low.find("connect") != std::string::npos ||
        low.find("dns") != std::string::npos || low.find("refused") != std::string::npos)
        return "You are not connected to the internet. Check your connection, then click Retry.";
    return "The map service did not answer. Check your internet connection, then click Retry.";
}

// ---------------------------------------------------------------- rail tags

bool RailTags::is_drivable() const {
    bool kind_ok = railway == "rail" || railway == "light_rail";
    bool gauge_ok = !gauge_odd && (!has_gauge || std::fabs(gauge_mm - 1435.0) <= 15.0);
    return kind_ok && gauge_ok;
}
bool RailTags::is_live() const {
    return !(railway == "abandoned" || railway == "disused" || railway == "dismantled" || railway == "razed" ||
             railway == "removed" || railway == "lifted" || railway == "proposed" || railway == "construction") &&
           !(railway == "platform" || railway == "station" || railway == "halt");
}
bool RailTags::is_electrified() const {
    std::string e = lower_ascii(trim(electrified));
    return !(e.empty() || e == "no" || e == "none" || e == "false" || e == "0");
}
double RailTags::cost_penalty() const {
    double service_p = 1.0;
    if (service.empty() || service == "main" || service == "branch" || service == "passenger" || service == "freight")
        service_p = 1.0;
    else if (service == "spur" || service == "siding" || service == "yard" || service == "crossover")
        service_p = 4.0;
    else
        service_p = 2.0;
    double kind = railway == "light_rail" ? 1.3 : 1.0;
    return service_p * kind;
}

bool RailData::covers(const Bbox &b) const {
    for (const Bbox &x : boxes)
        if (x.contains_box(b)) return true;
    return false;
}

static void merge_duplicate_stations(std::vector<Station> &stations);

// Station name key: lower case, punctuation and spacing ignored, and the
// words "railway", "station" and "halt" dropped at the end. So "Stirling",
// "STIRLING" and "Stirling Railway Station" share one key.
static std::string station_norm_name(const std::string &raw) {
    std::string words;
    std::string cur;
    std::vector<std::string> list;
    for (unsigned char c : raw) {
        if (std::isalnum(c)) {
            cur.push_back((char)std::tolower(c));
        } else if (!cur.empty()) {
            list.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) list.push_back(cur);
    while (!list.empty()) {
        const std::string &w = list.back();
        if (w == "station" || w == "halt" || w == "railway") list.pop_back();
        else break;
    }
    for (size_t i = 0; i < list.size(); ++i) {
        if (i) words.push_back(' ');
        words += list[i];
    }
    return words;
}

static std::string station_key_str(const Station &s) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "|%lld|%lld", (long long)std::llround(s.pos.lat * 1e5),
                  (long long)std::llround(s.pos.lon * 1e5));
    return lower_ascii(trim(s.name)) + buf;
}

void RailData::merge(RailData &&other) {
    if (!other.boxes.empty()) {
        std::unordered_set<long long> fresh;
        for (const RailWay &w : other.ways) fresh.insert(w.tags.way_id);
        std::vector<RailWay> kept;
        kept.reserve(ways.size());
        for (RailWay &w : ways) {
            bool keep = fresh.count(w.tags.way_id) != 0;
            if (!keep) {
                bool in_box = false;
                for (const LatLon &p : w.points) {
                    for (const Bbox &b : other.boxes)
                        if (b.contains(p)) { in_box = true; break; }
                    if (in_box) break;
                }
                keep = !in_box;
            }
            if (keep) kept.push_back(std::move(w));
        }
        ways = std::move(kept);
    }
    std::unordered_map<long long, size_t> way_at;
    for (size_t i = 0; i < ways.size(); ++i) way_at[ways[i].tags.way_id] = i;
    for (RailWay &w : other.ways) {
        auto it = way_at.find(w.tags.way_id);
        if (it != way_at.end()) {
            ways[it->second] = std::move(w);
        } else {
            way_at[w.tags.way_id] = ways.size();
            ways.push_back(std::move(w));
        }
    }
    std::unordered_set<std::string> seen_st;
    for (const Station &s : stations) seen_st.insert(station_key_str(s));
    for (Station &s : other.stations) {
        if (seen_st.insert(station_key_str(s)).second) stations.push_back(std::move(s));
    }
    merge_duplicate_stations(stations);
    for (const Bbox &b : other.boxes) {
        bool have = false;
        for (const Bbox &x : boxes)
            if (x == b) { have = true; break; }
        if (!have) boxes.push_back(b);
    }
    auto place_key = [](const Place &p) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "|%lld|%lld", (long long)std::llround(p.pos.lat * 1e5),
                      (long long)std::llround(p.pos.lon * 1e5));
        return p.name + buf;
    };
    std::unordered_set<std::string> seen_pl;
    for (const Place &p : places) seen_pl.insert(place_key(p));
    for (Place &p : other.places)
        if (seen_pl.insert(place_key(p)).second) places.push_back(std::move(p));
}

// ---------------------------------------------------------------- geometry

double haversine_m(LatLon a, LatLon b) {
    const double R = 6371008.8;
    double p1 = rad(a.lat), p2 = rad(b.lat);
    double dp = p2 - p1, dl = rad(b.lon - a.lon);
    double h = std::sin(dp / 2) * std::sin(dp / 2) + std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    return 2.0 * R * std::asin(std::sqrt(h));
}

// One station record per real station: same or near-same name and within
// 150 m means the same station. Prefer the OSM station point for name and
// centre; keep a name that exists in the data.
static void merge_duplicate_stations(std::vector<Station> &stations) {
    std::vector<Station> out;
    out.reserve(stations.size());
    for (Station &s : stations) {
        std::string n = station_norm_name(s.name);
        int merged = -1;
        if (!n.empty()) {
            for (int i = 0; i < (int)out.size(); ++i) {
                if (station_norm_name(out[i].name) == n && haversine_m(out[i].pos, s.pos) <= 150.0) {
                    merged = i;
                    break;
                }
            }
        }
        if (merged < 0) {
            out.push_back(std::move(s));
            continue;
        }
        Station &cur = out[merged];
        bool prefer_new = false;
        if (s.from_node && !cur.from_node) prefer_new = true;
        else if (cur.name.empty() && !s.name.empty()) prefer_new = true;
        if (prefer_new) {
            std::string keep_name = !s.name.empty() ? s.name : cur.name;
            bool fn = s.from_node;
            LatLon pos = s.pos;
            std::string kind = !s.kind.empty() ? s.kind : cur.kind;
            cur.name = keep_name;
            cur.pos = pos;
            cur.kind = kind;
            cur.from_node = fn;
        } else if (cur.name.empty() && !s.name.empty()) {
            cur.name = s.name;
        }
    }
    stations = std::move(out);
}

double nearest_point_on_polyline_m(LatLon p, const std::vector<LatLon> &line, LatLon &out, double &t_out) {
    out = p;
    t_out = 0;
    if (line.empty()) return std::numeric_limits<double>::infinity();
    if (line.size() == 1) {
        out = line[0];
        return haversine_m(p, line[0]);
    }
    double lat0 = rad(p.lat);
    double mx = 111320.0 * std::cos(lat0);
    double my = 110574.0;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        LatLon a = line[i], b = line[i + 1];
        double ax = (a.lon - p.lon) * mx, ay = (a.lat - p.lat) * my;
        double bx = (b.lon - p.lon) * mx, by = (b.lat - p.lat) * my;
        double dx = bx - ax, dy = by - ay;
        double den = dx * dx + dy * dy;
        double t = den <= 0.0 ? 0.0 : std::max(0.0, std::min(1.0, -(ax * dx + ay * dy) / den));
        LatLon q;
        q.lat = a.lat + t * (b.lat - a.lat);
        q.lon = a.lon + t * (b.lon - a.lon);
        double d = haversine_m(p, q);
        if (d < best) {
            best = d;
            out = q;
            t_out = t;
        }
    }
    return best;
}

double distance_to_polyline_m(LatLon p, const std::vector<LatLon> &line) {
    LatLon q;
    double t;
    return nearest_point_on_polyline_m(p, line, q, t);
}

static bool near_lines_m(LatLon p, const std::vector<std::vector<LatLon>> &lines, double within_m) {
    for (const auto &l : lines)
        if (distance_to_polyline_m(p, l) <= within_m) return true;
    return false;
}
static bool near_rail_ways_m(LatLon p, const std::vector<RailWay> &ways, double within_m) {
    for (const RailWay &w : ways)
        if (distance_to_polyline_m(p, w.points) <= within_m) return true;
    return false;
}

// ---------------------------------------------------------------- OSM rail parse

static bool is_dead_rail_kind(const std::string &kind) {
    std::string k = trim(kind);
    return k == "abandoned" || k == "disused" || k == "dismantled" || k == "razed" || k == "removed" ||
           k == "lifted" || k == "proposed" || k == "construction";
}
static bool is_rail_line_kind(const std::string &kind) {
    std::string k = trim(kind);
    return k == "rail" || k == "light_rail" || k == "narrow_gauge" || k == "preserved" || k == "tram" ||
           k == "subway" || k == "funicular" || k == "miniature" || k == "monorail";
}

typedef std::vector<std::pair<std::string, std::string>> TagsVec;
static const std::string *tag_find(const TagsVec &t, const char *key) {
    for (const auto &kv : t)
        if (kv.first == key) return &kv.second;
    return nullptr;
}
static std::string tag_s(const TagsVec &t, const char *key, const char *def = "") {
    const std::string *v = tag_find(t, key);
    return v ? *v : std::string(def);
}
static bool tag_eq(const TagsVec &t, const char *key, const char *val) {
    const std::string *v = tag_find(t, key);
    return v && *v == val;
}
static bool has_dead_rail_key(const TagsVec &t) {
    static const char *keys[] = {"abandoned:railway", "disused:railway", "razed:railway", "construction:railway",
                                 "proposed:railway", "dismantled:railway", "removed:railway"};
    for (const char *k : keys) {
        const std::string *v = tag_find(t, k);
        if (v) {
            std::string s = trim(*v);
            if (!s.empty() && !ieq(s, "no")) return true;
        }
    }
    static const char *keys2[] = {"abandoned", "disused", "razed", "dismantled", "removed", "proposed", "construction"};
    for (const char *k : keys2) {
        const std::string *v = tag_find(t, k);
        if (v) {
            std::string s = trim(*v);
            if (s == "yes" || s == "rail" || s == "true" || s == "1") return true;
        }
    }
    return false;
}
static bool rail_feature_is_live(const TagsVec &t) {
    if (has_dead_rail_key(t)) return false;
    const std::string *kind = tag_find(t, "railway");
    if (!kind) return false;
    return !is_dead_rail_kind(*kind);
}
static bool is_rail_station_tags(const TagsVec &t) {
    if (has_dead_rail_key(t)) return false;
    const std::string *rw = tag_find(t, "railway");
    if (rw && is_dead_rail_kind(*rw)) return false;
    if (rw && (*rw == "station" || *rw == "halt")) return true;
    if (!tag_eq(t, "public_transport", "station")) return false;
    if (tag_eq(t, "amenity", "bus_station")) return false;
    if (tag_eq(t, "bus", "yes") || tag_eq(t, "bus", "designated")) return false;
    return true;
}
static bool is_bridge_tag(const std::string *v) {
    if (!v) return false;
    std::string s = lower_ascii(trim(*v));
    return s == "yes" || s == "viaduct" || s == "aqueduct" || s == "true" || s == "1";
}
static bool is_tunnel_tag(const std::string *v) {
    if (!v) return false;
    std::string s = lower_ascii(trim(*v));
    return s == "yes" || s == "building_passage" || s == "covered" || s == "culvert" || s == "true" || s == "1";
}
static bool is_yes_tag(const std::string *v) {
    if (!v) return false;
    return ieq(*v, "yes") || ieq(*v, "true") || *v == "1";
}
static void parse_gauge_mm(const std::string &text, bool &has_gauge, double &gauge_mm, bool &odd) {
    std::string t = lower_ascii(trim(text));
    has_gauge = false;
    gauge_mm = 0;
    odd = false;
    if (t.empty()) return;
    if (t.find("ft") != std::string::npos || t.find('\'') != std::string::npos ||
        (t.find("in") != std::string::npos && t.find('"') != std::string::npos)) {
        odd = true;
        return;
    }
    std::string cleaned;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == ',') continue;
        if (t[i] == 'm' && i + 1 < t.size() && t[i + 1] == 'm') { cleaned += ' '; ++i; continue; }
        cleaned.push_back(t[i]);
    }
    size_t i = 0;
    while (i < cleaned.size() && cleaned[i] == ' ') ++i;
    size_t j = i;
    while (j < cleaned.size() && cleaned[j] != ' ') ++j;
    std::string first = cleaned.substr(i, j - i);
    double v = 0;
    if (parse_double_strict(first, v) && v > 100.0) {
        has_gauge = true;
        gauge_mm = v;
    } else {
        odd = true;
    }
}
static bool parse_maxspeed_kmh(const std::string &text, double &out) {
    std::string t = lower_ascii(trim(text));
    if (t.empty()) return false;
    bool mph = t.find("mph") != std::string::npos;
    std::string num;
    for (char c : t) {
        if ((c >= '0' && c <= '9') || c == '.') num.push_back(c);
        else break;
    }
    double v = 0;
    if (!parse_double_strict(num, v) || v <= 0) return false;
    out = mph ? v * 1.609344 : v;
    return true;
}

static const ow::JValue *tag_val(const ow::JValue &tags, const char *key) {
    const ow::JValue *v = tags.get(key);
    return (v && v->type == ow::JValue::Str) ? v : nullptr;
}

bool parse_overpass_rail(const std::string &json, const Bbox &bbox, RailData &out, std::string &error) {
    error.clear();
    out = RailData();
    ow::JValue root;
    ow::JParser parser(json);
    if (!parser.parse(root)) {
        error = "bad Overpass JSON: parse error";
        return false;
    }
    const ow::JValue *els = root.get("elements");
    if (!els || els->type != ow::JValue::Arr) {
        error = "Overpass response has no elements";
        return false;
    }
    std::vector<std::vector<LatLon>> dead_lines;
    for (const ow::JValue &el : els->arr) {
        std::string kind = el.s("type");
        long long id = (long long)el.n("id", 0);
        const ow::JValue *tags_v = el.get("tags");
        if (!tags_v || tags_v->type != ow::JValue::Obj) continue;
        TagsVec tags;
        tags.reserve(tags_v->obj.size());
        for (const auto &kv : tags_v->obj) {
            if (kv.second.type == ow::JValue::Str) tags.emplace_back(kv.first, kv.second.str);
        }
        if (kind == "way") {
            bool station_way = is_rail_station_tags(tags);
            const std::string *rw = tag_find(tags, "railway");
            std::string railway = rw ? *rw : "";
            bool rail_line = rw && is_rail_line_kind(*rw);
            const ow::JValue *geom = el.get("geometry");
            if (!geom || geom->type != ow::JValue::Arr) {
                if (rail_line) std::fprintf(stderr, "[map] OSM rail way %lld: missing geometry; way skipped\n", id);
                continue;
            }
            std::vector<LatLon> points;
            points.reserve(geom->arr.size());
            bool broken = false;
            for (const ow::JValue &p : geom->arr) {
                if (p.type != ow::JValue::Obj) { broken = true; continue; }
                const ow::JValue *la = p.get("lat");
                const ow::JValue *lo = p.get("lon");
                if (!la || la->type != ow::JValue::Num || !lo || lo->type != ow::JValue::Num ||
                    !std::isfinite(la->num) || !std::isfinite(lo->num)) {
                    broken = true;
                    continue;
                }
                LatLon ll;
                ll.lat = la->num;
                ll.lon = lo->num;
                points.push_back(ll);
            }
            if (points.size() < 2 || broken) {
                if (rail_line) std::fprintf(stderr, "[map] OSM rail way %lld: broken geometry; way skipped\n", id);
                continue;
            }
            if (station_way) {
                std::string st_kind = tag_s(tags, "station");
                bool non_rail = st_kind == "subway" || st_kind == "tram" || st_kind == "monorail" || st_kind == "funicular" ||
                                tag_eq(tags, "subway", "yes");
                if (!non_rail) {
                    LatLon pos;
                    double slat = 0, slon = 0;
                    for (const LatLon &p : points) { slat += p.lat; slon += p.lon; }
                    pos.lat = slat / (double)points.size();
                    pos.lon = slon / (double)points.size();
                    std::string name = tag_s(tags, "name", "Station");
                    bool dup = false;
                    for (const Station &s : out.stations)
                        if (s.name == name && std::fabs(s.pos.lat - pos.lat) < 2e-4 &&
                            std::fabs(s.pos.lon - pos.lon) < 2e-4) { dup = true; break; }
                    if (!dup) {
                        Station st;
                        st.name = name;
                        st.pos = pos;
                        st.kind = rw ? *rw : "station";
                        st.from_node = false;
                        out.stations.push_back(st);
                    }
                }
                continue;
            }
            if (!rw) continue;
            if (!rail_feature_is_live(tags)) {
                dead_lines.push_back(points);
                continue;
            }
            if (!is_rail_line_kind(railway)) continue;
            RailTags rt;
            rt.railway = railway;
            rt.name = tag_s(tags, "name");
            if (const std::string *g = tag_find(tags, "gauge"))
                parse_gauge_mm(*g, rt.has_gauge, rt.gauge_mm, rt.gauge_odd);
            if (const std::string *tr = tag_find(tags, "tracks")) {
                std::string t = trim(*tr);
                size_t cut = t.find_first_of("; ");
                std::string first = cut == std::string::npos ? t : t.substr(0, cut);
                int v = 0;
                if (parse_int_strict(first, v) && v > 0) {
                    rt.has_tracks = true;
                    rt.tracks = v;
                }
            }
            if (const std::string *ms = tag_find(tags, "maxspeed"))
                rt.has_maxspeed = parse_maxspeed_kmh(*ms, rt.maxspeed_kmh);
            rt.electrified = tag_s(tags, "electrified");
            rt.usage = tag_s(tags, "usage");
            rt.service = tag_s(tags, "service");
            const std::string *bridge = tag_find(tags, "bridge");
            rt.bridge = is_bridge_tag(bridge) || tag_eq(tags, "man_made", "bridge");
            const std::string *tunnel = tag_find(tags, "tunnel");
            rt.tunnel = is_tunnel_tag(tunnel) || is_yes_tag(tag_find(tags, "covered"));
            if (const std::string *layer = tag_find(tags, "layer")) {
                int lv = 0;
                if (parse_int_strict(*layer, lv)) rt.layer = lv;
            }
            rt.way_id = id;
            RailWay way;
            way.tags = rt;
            way.points = std::move(points);
            out.ways.push_back(std::move(way));
        } else if (kind == "node") {
            const ow::JValue *la = el.get("lat");
            const ow::JValue *lo = el.get("lon");
            if (!la || la->type != ow::JValue::Num || !lo || lo->type != ow::JValue::Num) continue;
            LatLon pos;
            pos.lat = la->num;
            pos.lon = lo->num;
            if (is_rail_station_tags(tags)) {
                std::string st_kind = tag_s(tags, "station");
                bool non_rail = st_kind == "subway" || st_kind == "tram" || st_kind == "monorail" || st_kind == "funicular" ||
                                tag_eq(tags, "subway", "yes");
                if (!non_rail) {
                    std::string name = tag_s(tags, "name", "Station");
                    bool dup = false;
                    for (const Station &s : out.stations)
                        if (s.name == name && std::fabs(s.pos.lat - pos.lat) < 2e-4 &&
                            std::fabs(s.pos.lon - pos.lon) < 2e-4) { dup = true; break; }
                    if (!dup) {
                        Station st;
                        st.name = name;
                        st.pos = pos;
                        const std::string *rw = tag_find(tags, "railway");
                        st.kind = rw ? *rw : "station";
                        st.from_node = true;
                        out.stations.push_back(st);
                    }
                }
                continue;
            }
            if (tag_find(tags, "railway")) continue;
            if (const std::string *place = tag_find(tags, "place")) {
                int rank = -1;
                if (*place == "city") rank = 0;
                else if (*place == "town") rank = 1;
                else if (*place == "village" || *place == "suburb") rank = 2;
                else if (*place == "hamlet") rank = 3;
                if (rank < 0) continue;
                std::string name = trim(tag_s(tags, "name"));
                if (!name.empty()) {
                    Place p;
                    p.name = name;
                    p.pos = pos;
                    p.rank = rank;
                    out.places.push_back(p);
                }
            }
        }
    }
    if (!dead_lines.empty()) {
        std::vector<Station> kept;
        for (const Station &s : out.stations) {
            bool on_dead = near_lines_m(s.pos, dead_lines, 250.0) && !near_rail_ways_m(s.pos, out.ways, 250.0);
            if (!on_dead) kept.push_back(s);
        }
        out.stations = std::move(kept);
    }
    merge_duplicate_stations(out.stations);
    out.boxes = {bbox};
    return true;
}

bool parse_nominatim(const std::string &json, std::vector<SearchResult> &out, std::string &error) {
    out.clear();
    error.clear();
    ow::JValue root;
    ow::JParser parser(json);
    if (!parser.parse(root)) {
        error = "bad search JSON: parse error";
        return false;
    }
    if (root.type != ow::JValue::Arr) {
        error = "search response is not a list";
        return false;
    }
    for (const ow::JValue &item : root.arr) {
        if (item.type != ow::JValue::Obj) continue;
        double lat = 0, lon = 0;
        if (!parse_double_strict(item.s("lat"), lat) || !parse_double_strict(item.s("lon"), lon)) continue;
        std::string display_name = item.s("display_name");
        std::string name = item.s("name");
        if (trim(name).empty()) {
            size_t comma = display_name.find(',');
            name = trim(comma == std::string::npos ? display_name : display_name.substr(0, comma));
            if (name.empty()) name = "Place";
        }
        std::string kind = item.s("type");
        std::string kl = lower_ascii(kind);
        if (!(kl == "station" || kl == "halt" || kl == "train_station" || kl == "railway_station")) continue;
        SearchResult r;
        r.name = name;
        r.display_name = display_name;
        r.pos.lat = lat;
        r.pos.lon = lon;
        r.kind = kind;
        out.push_back(r);
    }
    return true;
}

// ---------------------------------------------------------------- rail index

static uint64_t cell_key(int x, int y) {
    return ((uint64_t)(uint32_t)x << 32) | (uint64_t)(uint32_t)y;
}
static int cell_of(double v, double c) { return (int)std::floor(v / c); }

bool RailIndex::matches(const RailData &rail) const {
    return built && key_ways == rail.ways.size() && key_stations == rail.stations.size() &&
           key_boxes == rail.boxes.size();
}

void RailIndex::rebuild(const RailData &rail) {
    stations.clear();
    ways.clear();
    large_ways.clear();
    cell = 0.02;
    const double c = cell;
    for (size_t i = 0; i < rail.stations.size(); ++i) {
        const Station &s = rail.stations[i];
        stations[cell_key(cell_of(s.pos.lon, c), cell_of(s.pos.lat, c))].push_back((int)i);
    }
    for (size_t i = 0; i < rail.ways.size(); ++i) {
        const RailWay &w = rail.ways[i];
        if (!w.tags.is_drivable() || w.points.empty()) continue;
        double min_lat = 1e30, max_lat = -1e30, min_lon = 1e30, max_lon = -1e30;
        for (const LatLon &p : w.points) {
            min_lat = std::min(min_lat, p.lat);
            max_lat = std::max(max_lat, p.lat);
            min_lon = std::min(min_lon, p.lon);
            max_lon = std::max(max_lon, p.lon);
        }
        int x0 = cell_of(min_lon, c), x1 = cell_of(max_lon, c);
        int y0 = cell_of(min_lat, c), y1 = cell_of(max_lat, c);
        long long cells = (long long)(x1 - x0 + 1) * (long long)(y1 - y0 + 1);
        if (cells < 0 || cells > 256) {
            large_ways.push_back((int)i);
            continue;
        }
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                ways[cell_key(x, y)].push_back((int)i);
    }
    key_ways = rail.ways.size();
    key_stations = rail.stations.size();
    key_boxes = rail.boxes.size();
    built = true;
}

bool RailIndex::nearest_station(const RailData &rail, LatLon p, double max_m, LatLon &pos, std::string &name,
                                double &dist) const {
    if (!built) return false;
    const double c = cell;
    double dlat = max_m / 110574.0;
    double dlon = max_m / (111320.0 * std::max(0.1, std::cos(rad(p.lat))));
    int y0 = cell_of(p.lat - dlat, c), y1 = cell_of(p.lat + dlat, c);
    int x0 = cell_of(p.lon - dlon, c), x1 = cell_of(p.lon + dlon, c);
    bool found = false;
    double best = max_m;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            auto it = stations.find(cell_key(x, y));
            if (it == stations.end()) continue;
            for (int i : it->second) {
                if (i < 0 || i >= (int)rail.stations.size()) continue;
                const Station &s = rail.stations[i];
                double d = haversine_m(p, s.pos);
                if (d <= max_m && (!found || d < best)) {
                    found = true;
                    best = d;
                    pos = s.pos;
                    name = s.name;
                }
            }
        }
    }
    if (found) dist = best;
    return found;
}

bool RailIndex::nearest_track(const RailData &rail, LatLon p, double max_m, LatLon &pos, double &dist) const {
    if (!built) return false;
    const double c = cell;
    double dlat = max_m / 110574.0;
    double dlon = max_m / (111320.0 * std::max(0.1, std::cos(rad(p.lat))));
    int y0 = cell_of(p.lat - dlat, c), y1 = cell_of(p.lat + dlat, c);
    int x0 = cell_of(p.lon - dlon, c), x1 = cell_of(p.lon + dlon, c);
    std::unordered_set<int> seen;
    bool found = false;
    double best = max_m;
    LatLon best_q = p;
    auto test = [&](int i) {
        if (!seen.insert(i).second) return;
        if (i < 0 || i >= (int)rail.ways.size()) return;
        LatLon q;
        double t;
        double d = nearest_point_on_polyline_m(p, rail.ways[i].points, q, t);
        if (d <= max_m && (!found || d < best)) {
            found = true;
            best = d;
            best_q = q;
        }
    };
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            auto it = ways.find(cell_key(x, y));
            if (it == ways.end()) continue;
            for (int i : it->second) test(i);
        }
    }
    for (int i : large_ways) test(i);
    if (found) {
        pos = best_q;
        dist = best;
    }
    return found;
}

// ---------------------------------------------------------------- route planner

std::string RouteError::message(const std::string &start_name, const std::string &end_name) const {
    char buf[512];
    switch (kind) {
        case TooClose:
            return "Start and end are on the same point of track. Pick two different stations.";
        case NoRailNearStart:
            if (nonstandard_only)
                return "No standard gauge railway near " + start_name +
                       ". The nearest railway is not standard gauge (1435 mm).";
            std::snprintf(buf, sizeof(buf), "No railway near %s. The nearest drivable rail is %.0f m away.",
                          start_name.c_str(), std::isfinite(nearest_m) ? nearest_m : 0.0);
            return buf;
        case NoRailNearEnd:
            if (nonstandard_only)
                return "No standard gauge railway near " + end_name +
                       ". The nearest railway is not standard gauge (1435 mm).";
            std::snprintf(buf, sizeof(buf), "No railway near %s. The nearest drivable rail is %.0f m away.",
                          end_name.c_str(), std::isfinite(nearest_m) ? nearest_m : 0.0);
            return buf;
        case NoPath:
            if (has_nearest_connected)
                return start_name + " and " + end_name + " are not connected by rail. The nearest station connected to " +
                       start_name + " is " + nearest_connected + ".";
            return start_name + " and " + end_name + " are not connected by rail.";
        case TooFarFromRail:
            std::snprintf(buf, sizeof(buf),
                          "The %s point is %.0f m from the nearest standard gauge track. To start driving, each end "
                          "must be within %.0f m of a track: click on the line or a station.",
                          start ? "start" : "end", nearest_m, limit_m);
            return buf;
        default:
            return "";
    }
}

struct VKey {
    long long a = 0, b = 0;
    bool operator==(const VKey &o) const { return a == o.a && b == o.b; }
};
struct VKeyHash {
    size_t operator()(const VKey &k) const {
        uint64_t h = (uint64_t)k.a * 0x9E3779B97F4A7C15ULL;
        h ^= (uint64_t)k.b + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
        return (size_t)h;
    }
};
static VKey vertex_key(LatLon p) {
    return VKey{(long long)std::llround(p.lat * 1e7), (long long)std::llround(p.lon * 1e7)};
}

struct GEdge {
    VKey a, b;
    std::vector<LatLon> points;
    int first = 0;
    double length_m = 0;
    int way_index = 0;
};
struct GSnap {
    VKey key;
    LatLon point;
    double dist_m = 0;
    int way_index = 0;
    int after = 0;
    double t = 0;
    bool at_vertex = false;
};

struct Graph {
    std::vector<GEdge> edges;
    std::vector<RailWay> ways;
    std::unordered_map<VKey, std::vector<int>, VKeyHash> adjacency;

    static double nearest_on_line(LatLon p, const std::vector<LatLon> &line, LatLon &out, int &seg, double &t_out) {
        out = p;
        seg = 0;
        t_out = 0;
        if (line.empty()) return std::numeric_limits<double>::infinity();
        if (line.size() == 1) {
            out = line[0];
            return haversine_m(p, line[0]);
        }
        double mx = 111320.0 * std::cos(rad(p.lat));
        double my = 110574.0;
        double best = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            LatLon a = line[i], b = line[i + 1];
            double ax = (a.lon - p.lon) * mx, ay = (a.lat - p.lat) * my;
            double bx = (b.lon - p.lon) * mx, by = (b.lat - p.lat) * my;
            double dx = bx - ax, dy = by - ay;
            double den = dx * dx + dy * dy;
            double t = den <= 0.0 ? 0.0 : std::max(0.0, std::min(1.0, -(ax * dx + ay * dy) / den));
            LatLon q;
            q.lat = a.lat + t * (b.lat - a.lat);
            q.lon = a.lon + t * (b.lon - a.lon);
            double d = haversine_m(p, q);
            if (d < best) {
                best = d;
                out = q;
                seg = (int)i;
                t_out = t;
            }
        }
        return best;
    }

    void build(const std::vector<RailWay> &src) {
        edges.clear();
        ways.clear();
        adjacency.clear();
        std::vector<int> drivable_idx;
        for (size_t i = 0; i < src.size(); ++i)
            if (src[i].tags.is_drivable() && src[i].points.size() >= 2) drivable_idx.push_back((int)i);
        for (int i : drivable_idx) ways.push_back(src[i]);
        std::unordered_map<VKey, int, VKeyHash> count;
        for (const RailWay &w : ways)
            for (const LatLon &p : w.points) count[vertex_key(p)]++;
        std::unordered_set<VKey, VKeyHash> junctions;
        for (const auto &kv : count)
            if (kv.second > 1) junctions.insert(kv.first);
        for (const RailWay &w : ways) {
            junctions.insert(vertex_key(w.points.front()));
            junctions.insert(vertex_key(w.points.back()));
        }
        for (size_t wi = 0; wi < ways.size(); ++wi) {
            const RailWay &w = ways[wi];
            size_t start = 0;
            for (size_t i = 1; i < w.points.size(); ++i) {
                VKey key = vertex_key(w.points[i]);
                bool is_end = i == w.points.size() - 1;
                if (is_end || junctions.count(key)) {
                    GEdge e;
                    e.points.assign(w.points.begin() + (long)start, w.points.begin() + (long)i + 1);
                    for (size_t k = 1; k < e.points.size(); ++k) e.length_m += haversine_m(e.points[k - 1], e.points[k]);
                    e.a = vertex_key(e.points.front());
                    e.b = key;
                    e.first = (int)start;
                    e.way_index = (int)wi;
                    edges.push_back(std::move(e));
                    start = i;
                }
            }
        }
        for (size_t ei = 0; ei < edges.size(); ++ei) {
            adjacency[edges[ei].a].push_back((int)ei);
            adjacency[edges[ei].b].push_back((int)ei);
        }
    }

    double edge_penalty(int ei) const {
        int wi = edges[ei].way_index;
        if (wi >= 0 && wi < (int)ways.size()) return ways[wi].tags.cost_penalty();
        return 1.0;
    }
    double path_cost(const std::vector<int> &path) const {
        double s = 0;
        for (int ei : path) s += edges[ei].length_m * edge_penalty(ei);
        return s;
    }

    std::vector<GSnap> snap_candidates(LatLon p, int max_count, double limit_m) const {
        std::vector<GSnap> all;
        for (const GEdge &e : edges) {
            LatLon point;
            int seg = 0;
            double t = 0;
            double dist_m = nearest_on_line(p, e.points, point, seg, t);
            if (dist_m > limit_m) continue;
            bool at_vertex = t <= 1e-6 || t >= 1.0 - 1e-6;
            VKey key = at_vertex ? vertex_key(t <= 0.5 ? e.points[(size_t)seg] : e.points[(size_t)seg + 1])
                                 : vertex_key(point);
            bool dup = false;
            for (const GSnap &c : all)
                if (c.key == key) { dup = true; break; }
            if (dup) continue;
            GSnap s;
            s.key = key;
            s.point = point;
            s.dist_m = dist_m;
            s.way_index = e.way_index;
            s.after = e.first + seg;
            s.t = t;
            s.at_vertex = at_vertex;
            all.push_back(s);
        }
        std::sort(all.begin(), all.end(), [](const GSnap &a, const GSnap &b) { return a.dist_m < b.dist_m; });
        if ((int)all.size() > max_count) all.resize((size_t)max_count);
        return all;
    }

    double nearest_distance(LatLon p) const {
        double best = std::numeric_limits<double>::infinity();
        for (const GEdge &e : edges) {
            double d = distance_to_polyline_m(p, e.points);
            if (d < best) best = d;
        }
        return best;
    }

    bool shortest_path(VKey from, VKey to, std::vector<int> &path) const {
        struct State {
            double cost;
            VKey node;
        };
        struct Cmp {
            bool operator()(const State &a, const State &b) const { return a.cost > b.cost; }
        };
        std::unordered_map<VKey, double, VKeyHash> dist;
        std::unordered_map<VKey, std::pair<VKey, int>, VKeyHash> prev;
        std::priority_queue<State, std::vector<State>, Cmp> heap;
        dist[from] = 0.0;
        heap.push(State{0.0, from});
        while (!heap.empty()) {
            State s = heap.top();
            heap.pop();
            if (s.node == to) break;
            auto dit = dist.find(s.node);
            if (dit != dist.end() && s.cost > dit->second) continue;
            auto ait = adjacency.find(s.node);
            if (ait == adjacency.end()) continue;
            for (int ei : ait->second) {
                const GEdge &e = edges[ei];
                VKey next = e.a == s.node ? e.b : e.a;
                double c = s.cost + e.length_m * edge_penalty(ei);
                auto nd = dist.find(next);
                if (nd == dist.end() || c < nd->second) {
                    dist[next] = c;
                    prev[next] = {s.node, ei};
                    heap.push(State{c, next});
                }
            }
        }
        if (!dist.count(to)) return false;
        path.clear();
        VKey cur = to;
        while (!(cur == from)) {
            auto it = prev.find(cur);
            if (it == prev.end()) return false;
            path.push_back(it->second.second);
            cur = it->second.first;
        }
        std::reverse(path.begin(), path.end());
        return true;
    }

    void component_map(std::unordered_map<VKey, int, VKeyHash> &ids, std::vector<int> &sizes) const {
        ids.clear();
        sizes.clear();
        for (const GEdge &e : edges) {
            if (ids.count(e.a)) continue;
            int id = (int)sizes.size();
            int size = 0;
            std::vector<VKey> stack;
            stack.push_back(e.a);
            ids[e.a] = id;
            while (!stack.empty()) {
                VKey n = stack.back();
                stack.pop_back();
                size++;
                auto it = adjacency.find(n);
                if (it == adjacency.end()) continue;
                for (int ei : it->second) {
                    const GEdge &ed = edges[ei];
                    VKey next = ed.a == n ? ed.b : ed.a;
                    if (!ids.count(next)) {
                        ids[next] = id;
                        stack.push_back(next);
                    }
                }
            }
            sizes.push_back(size);
        }
    }

    bool nearest_connected_station(const RailData &data, LatLon start, const std::string &start_name,
                                   const std::vector<VKey> &start_keys,
                                   const std::unordered_map<VKey, int, VKeyHash> &ids, double limit_m,
                                   std::string &out_name) const {
        std::unordered_set<int> comps;
        for (const VKey &k : start_keys) {
            auto it = ids.find(k);
            if (it != ids.end()) comps.insert(it->second);
        }
        if (comps.empty()) return false;
        bool found = false;
        double best_d = 0;
        for (const Station &s : data.stations) {
            if (s.kind == "platform" || trim(s.name).empty()) continue;
            if (ieq(trim(s.name), trim(start_name).c_str())) continue;
            bool attached = false;
            for (const GEdge &e : edges) {
                auto it = ids.find(e.a);
                if (it == ids.end() || !comps.count(it->second)) continue;
                double d = distance_to_polyline_m(s.pos, e.points);
                if (d <= limit_m) { attached = true; break; }
            }
            if (!attached) continue;
            double d = haversine_m(start, s.pos);
            if (!found || d < best_d) {
                found = true;
                best_d = d;
                out_name = s.name;
            }
        }
        return found;
    }
};

static double nearest_nonstandard_distance(const std::vector<RailWay> &ways, LatLon p) {
    double best = std::numeric_limits<double>::infinity();
    for (const RailWay &w : ways) {
        if (w.tags.railway == "rail" && w.tags.gauge_odd) {
            double d = distance_to_polyline_m(p, w.points);
            if (d < best) best = d;
        } else if (w.tags.has_gauge) {
            if (w.tags.railway == "rail" && std::fabs(w.tags.gauge_mm - 1435.0) > 15.0) {
                double d = distance_to_polyline_m(p, w.points);
                if (d < best) best = d;
            }
        }
    }
    return best;
}

bool plan_route(const RailData &data, LatLon start, LatLon end, const std::string &start_name,
                const std::string &end_name, RoutePlan &out, RouteError &err) {
    err = RouteError();
    out = RoutePlan();
    std::vector<RailWay> drivable;
    for (const RailWay &w : data.ways)
        if (w.tags.is_drivable() && w.points.size() >= 2) drivable.push_back(w);
    Graph dry;
    dry.build(drivable);
    if (dry.edges.empty()) {
        double ns_start = nearest_nonstandard_distance(data.ways, start);
        double ns_end = nearest_nonstandard_distance(data.ways, end);
        if (ns_start < 1000.0 && ns_start <= ns_end) {
            err.kind = RouteError::NoRailNearStart;
            err.nearest_m = ns_start;
            err.nonstandard_only = true;
        } else if (ns_end < 1000.0) {
            err.kind = RouteError::NoRailNearEnd;
            err.nearest_m = ns_end;
            err.nonstandard_only = true;
        } else {
            err.kind = RouteError::NoRailNearStart;
            err.nearest_m = std::numeric_limits<double>::infinity();
            err.nonstandard_only = false;
        }
        return false;
    }
    std::vector<GSnap> start_cand = dry.snap_candidates(start, 8, DRIVE_SNAP_STATION_M);
    if (start_cand.empty()) {
        err.kind = RouteError::TooFarFromRail;
        err.start = true;
        err.nearest_m = dry.nearest_distance(start);
        err.limit_m = DRIVE_SNAP_STATION_M;
        return false;
    }
    std::vector<GSnap> end_cand = dry.snap_candidates(end, 8, DRIVE_SNAP_STATION_M);
    if (end_cand.empty()) {
        err.kind = RouteError::TooFarFromRail;
        err.start = false;
        err.nearest_m = dry.nearest_distance(end);
        err.limit_m = DRIVE_SNAP_STATION_M;
        return false;
    }
    std::vector<RailWay> ways = drivable;
    std::vector<VKey> extra;
    auto add_extra = [&](const GSnap &s) {
        for (const VKey &k : extra)
            if (k == s.key) return;
        extra.push_back(s.key);
    };
    for (const GSnap &s : start_cand) add_extra(s);
    for (const GSnap &s : end_cand) add_extra(s);
    for (size_t wi = 0; wi < ways.size(); ++wi) {
        struct Ins { int after; double t; LatLon p; };
        std::vector<Ins> ins;
        for (const GSnap &c : start_cand)
            if (c.way_index == (int)wi && !c.at_vertex) ins.push_back(Ins{c.after, c.t, c.point});
        for (const GSnap &c : end_cand)
            if (c.way_index == (int)wi && !c.at_vertex) ins.push_back(Ins{c.after, c.t, c.point});
        if (ins.empty()) continue;
        std::sort(ins.begin(), ins.end(), [](const Ins &a, const Ins &b) {
            if (a.after != b.after) return a.after < b.after;
            return a.t < b.t;
        });
        const std::vector<LatLon> old = ways[wi].points;
        std::vector<LatLon> pts;
        pts.reserve(old.size() + ins.size());
        size_t next = 0;
        for (size_t i = 0; i < old.size(); ++i) {
            pts.push_back(old[i]);
            while (next < ins.size() && ins[next].after == (int)i) {
                VKey k1 = vertex_key(ins[next].p), k2 = vertex_key(old[i]);
                if (!(k1 == k2)) pts.push_back(ins[next].p);
                next++;
            }
        }
        ways[wi].points = std::move(pts);
    }
    Graph graph;
    graph.build(ways);
    // Extra junction keys must be in the rebuilt graph: rebuild adds all shared
    // vertices plus way ends; snap keys are either existing vertices or inserted
    // interior points, so rebuild must also split at every candidate key.
    {
        // Graph::build only splits at shared vertices and way ends. The inserted
        // snap points are unique vertices on one way, so split edges at them.
        std::unordered_set<VKey, VKeyHash> extra_set(extra.begin(), extra.end());
        std::vector<GEdge> split;
        for (const GEdge &e : graph.edges) {
            size_t start_i = 0;
            for (size_t i = 1; i < e.points.size(); ++i) {
                VKey k = vertex_key(e.points[i]);
                bool is_end = i == e.points.size() - 1;
                if (is_end || extra_set.count(k)) {
                    GEdge ne;
                    ne.points.assign(e.points.begin() + (long)start_i, e.points.begin() + (long)i + 1);
                    for (size_t q = 1; q < ne.points.size(); ++q)
                        ne.length_m += haversine_m(ne.points[q - 1], ne.points[q]);
                    ne.a = vertex_key(ne.points.front());
                    ne.b = k;
                    ne.first = e.first + (int)start_i;
                    ne.way_index = e.way_index;
                    split.push_back(std::move(ne));
                    start_i = i;
                }
            }
        }
        graph.edges = std::move(split);
        graph.adjacency.clear();
        for (size_t ei = 0; ei < graph.edges.size(); ++ei) {
            graph.adjacency[graph.edges[ei].a].push_back((int)ei);
            graph.adjacency[graph.edges[ei].b].push_back((int)ei);
        }
    }
    struct Pair { double sum; int i, j; };
    std::vector<Pair> order;
    for (size_t i = 0; i < start_cand.size(); ++i)
        for (size_t j = 0; j < end_cand.size(); ++j)
            order.push_back(Pair{start_cand[i].dist_m + end_cand[j].dist_m, (int)i, (int)j});
    std::sort(order.begin(), order.end(), [](const Pair &a, const Pair &b) { return a.sum < b.sum; });
    bool have_chosen = false;
    double chosen_score = 0;
    VKey key_a, key_b;
    LatLon snap_a, snap_b;
    std::vector<int> chosen_path;
    bool same_point = false;
    for (const Pair &pr : order) {
        if (have_chosen && pr.sum >= chosen_score) break;
        const GSnap &sc = start_cand[(size_t)pr.i];
        const GSnap &ec = end_cand[(size_t)pr.j];
        if (sc.key == ec.key) {
            same_point = true;
            continue;
        }
        std::vector<int> path;
        if (!graph.shortest_path(sc.key, ec.key, path)) continue;
        double score = pr.sum + 0.001 * graph.path_cost(path);
        if (!have_chosen || score < chosen_score) {
            have_chosen = true;
            chosen_score = score;
            key_a = sc.key;
            key_b = ec.key;
            snap_a = sc.point;
            snap_b = ec.point;
            chosen_path = std::move(path);
        }
    }
    if (!have_chosen) {
        if (same_point) {
            err.kind = RouteError::TooClose;
            return false;
        }
        std::unordered_map<VKey, int, VKeyHash> ids;
        std::vector<int> sizes;
        graph.component_map(ids, sizes);
        std::vector<VKey> start_keys;
        for (const GSnap &c : start_cand) start_keys.push_back(c.key);
        std::string nearest;
        bool has_nearest = graph.nearest_connected_station(data, start, start_name, start_keys, ids,
                                                           DRIVE_SNAP_STATION_M, nearest);
        err.kind = RouteError::NoPath;
        err.components = (int)sizes.size();
        err.has_nearest_connected = has_nearest;
        err.nearest_connected = nearest;
        return false;
    }
    double dist_a = haversine_m(start, snap_a);
    double dist_b = haversine_m(end, snap_b);
    std::vector<LatLon> points;
    VKey at = key_a;
    for (size_t i = 0; i < chosen_path.size(); ++i) {
        int ei = chosen_path[i];
        const GEdge &e = graph.edges[ei];
        bool forward = e.a == at;
        if (i == 0) {
            if (forward) points.insert(points.end(), e.points.begin(), e.points.end());
            else points.insert(points.end(), e.points.rbegin(), e.points.rend());
        } else {
            if (forward) {
                if (e.points.size() > 1) points.insert(points.end(), e.points.begin() + 1, e.points.end());
            } else {
                if (e.points.size() > 1) points.insert(points.end(), e.points.rbegin() + 1, e.points.rend());
            }
        }
        at = forward ? e.b : e.a;
    }
    {
        std::vector<LatLon> dedup;
        for (const LatLon &p : points) {
            if (!dedup.empty() && haversine_m(dedup.back(), p) < 1e-4) continue;
            dedup.push_back(p);
        }
        points = std::move(dedup);
    }
    const int trip_pts = (int)points.size();
    double length_m = 0;
    for (size_t i = 1; i < (size_t)trip_pts; ++i) length_m += haversine_m(points[i - 1], points[i]);
    // Overrun tail past the end point: follow the real line (the same rail
    // graph) so a train can run past the last station. The tail stops where
    // the mapped track ends, or at ROUTE_OVERRUN_M metres, whichever is first.
    double tail_m = 0.0;
    if (trip_pts >= 2 && !chosen_path.empty()) {
        auto dir_m = [](LatLon a, LatLon b, double &dx, double &dy) {
            double latm = 111132.92, lonm = 111412.84 * std::cos(a.lat * 3.14159265358979323846 / 180.0);
            dx = (b.lon - a.lon) * lonm; dy = (b.lat - a.lat) * latm;
        };
        VKey at = key_b;
        int prev_ei = chosen_path.back();
        int prev_way = graph.edges[(size_t)prev_ei].way_index;
        while (tail_m < ROUTE_OVERRUN_M - 0.01) {
            double ax = 0, ay = 0;
            for (int i = (int)points.size() - 2; i >= 0; --i) {
                double dx, dy;
                dir_m(points[(size_t)i], points.back(), dx, dy);
                double l = std::sqrt(dx * dx + dy * dy);
                if (l > 0.5) { ax = dx / l; ay = dy / l; break; }
            }
            if (ax == 0 && ay == 0) break;
            int best_ei = -1;
            bool best_from_a = true;
            double best_score = -1e9;
            for (int ei : graph.adjacency[at]) {
                if (ei == prev_ei) continue;
                const GEdge &e = graph.edges[(size_t)ei];
                bool from_a = e.a == at;
                double ux = 0, uy = 0;
                // Direction of the edge going away from the vertex `at`.
                const size_t n = e.points.size();
                for (size_t k = 1; k < n; ++k) {
                    double dx, dy;
                    if (from_a) dir_m(e.points[0], e.points[k], dx, dy);
                    else dir_m(e.points[n - 1], e.points[n - 1 - k], dx, dy);
                    double l = std::sqrt(dx * dx + dy * dy);
                    if (l > 0.5) { ux = dx / l; uy = dy / l; break; }
                }
                if (ux == 0 && uy == 0) continue;
                double dot = ax * ux + ay * uy;
                if (dot < 0.2) continue;  // no sharp turn and no reversal
                double score = dot + (e.way_index == prev_way ? 0.05 : 0.0);
                if (score > best_score) { best_score = score; best_ei = ei; best_from_a = from_a; }
            }
            if (best_ei < 0) break;
            const GEdge &e = graph.edges[(size_t)best_ei];
            std::vector<LatLon> seq;
            if (best_from_a) seq.assign(e.points.begin(), e.points.end());
            else seq.assign(e.points.rbegin(), e.points.rend());
            bool stop = false;
            for (size_t k = 1; k < seq.size(); ++k) {
                const LatLon &q = seq[k];
                double d = haversine_m(points.back(), q);
                if (d < 1e-6) continue;
                if (tail_m + d >= ROUTE_OVERRUN_M) {
                    double u = (ROUTE_OVERRUN_M - tail_m) / d;
                    LatLon c{points.back().lat + (q.lat - points.back().lat) * u,
                             points.back().lon + (q.lon - points.back().lon) * u};
                    if (haversine_m(points.back(), c) > 0.05) points.push_back(c);
                    tail_m = ROUTE_OVERRUN_M;
                    stop = true;
                    break;
                }
                if (d > 0.05) { points.push_back(q); tail_m += d; }
            }
            prev_ei = best_ei;
            prev_way = e.way_index;
            at = best_from_a ? e.b : e.a;
            if (stop) break;
        }
    }
    double electrified_len = 0;
    bool gauge_assumed = false;
    bool has_maxspeed = false;
    double maxspeed = 0;
    int tracks_max = 0;
    std::vector<std::string> warnings;
    std::vector<long long> used_ways;
    for (int ei : chosen_path) {
        const GEdge &e = graph.edges[ei];
        const RailTags &tags = graph.ways[(size_t)e.way_index].tags;
        if (tags.is_electrified()) electrified_len += e.length_m;
        gauge_assumed = gauge_assumed || tags.gauge_assumed();
        if (tags.has_maxspeed && (!has_maxspeed || tags.maxspeed_kmh > maxspeed)) {
            has_maxspeed = true;
            maxspeed = tags.maxspeed_kmh;
        }
        tracks_max = std::max(tracks_max, tags.has_tracks ? tags.tracks : 1);
        bool seen = false;
        for (long long id : used_ways)
            if (id == tags.way_id) { seen = true; break; }
        if (!seen) used_ways.push_back(tags.way_id);
    }
    if (gauge_assumed)
        warnings.push_back("Gauge was not tagged on part of this line: 1435 mm was assumed.");
    if (electrified_len + 1.0 < length_m) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Only %.0f%% of this line is tagged as electrified in OpenStreetMap.",
                      100.0 * electrified_len / std::max(1.0, length_m));
        warnings.push_back(buf);
    }
    struct Found { size_t idx; double d; std::string name; };
    std::vector<Found> found;
    for (const Station &s : data.stations) {
        if (s.kind == "platform") continue;
        size_t best_i = 0;
        double best_d = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < (size_t)trip_pts; ++i) {
            double d = haversine_m(points[i], s.pos);
            if (d < best_d) {
                best_d = d;
                best_i = i;
            }
        }
        if (best_d <= 250.0) {
            bool merged = false;
            for (Found &f : found) {
                if (f.name == s.name) {
                    if (best_i < f.idx) { f.idx = best_i; f.d = best_d; }
                    merged = true;
                    break;
                }
            }
            if (!merged) found.push_back(Found{best_i, best_d, s.name});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.idx < b.idx; });
    std::vector<std::string> station_names;
    for (const Found &f : found) station_names.push_back(f.name);
    if (station_names.empty())
        warnings.push_back("No station is tagged in OpenStreetMap within 250 m of this route.");
    out.start = snap_a;
    out.end = snap_b;
    out.points = std::move(points);
    out.trip_point_count = trip_pts;
    out.length_m = length_m;
    out.route_length_m = length_m + tail_m;
    out.overrun_m = tail_m;
    out.stations = std::move(station_names);
    out.start_snap_m = dist_a;
    out.end_snap_m = dist_b;
    out.electrified = electrified_len >= length_m - 1.0 && length_m > 0;
    out.electrified_fraction = std::max(0.0, std::min(1.0, electrified_len / std::max(1.0, length_m)));
    out.gauge_assumed = gauge_assumed;
    out.has_maxspeed = has_maxspeed;
    out.maxspeed_kmh = maxspeed;
    out.tracks_max = std::max(1, tracks_max);
    out.warnings = std::move(warnings);
    out.way_count = (int)used_ways.size();
    return true;
}

// ---------------------------------------------------------------- basemap

static bool rd_u32(const uint8_t *d, size_t len, size_t &pos, uint32_t &v) {
    if (pos + 4 > len) return false;
    v = (uint32_t)d[pos] | ((uint32_t)d[pos + 1] << 8) | ((uint32_t)d[pos + 2] << 16) | ((uint32_t)d[pos + 3] << 24);
    pos += 4;
    return true;
}
static void ring_bounds(const Basemap::Ring &r, float *b) {
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    for (size_t i = 0; i + 1 < r.lonlat.size(); i += 2) {
        minx = std::min(minx, r.lonlat[i]);
        maxx = std::max(maxx, r.lonlat[i]);
        miny = std::min(miny, r.lonlat[i + 1]);
        maxy = std::max(maxy, r.lonlat[i + 1]);
    }
    if (!(minx <= maxx)) { b[0] = b[1] = b[2] = b[3] = 0; return; }
    b[0] = minx; b[1] = miny; b[2] = maxx; b[3] = maxy;
}
static void poly_bounds(const Basemap::Poly &p, float *b) {
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    for (const Basemap::Ring &r : p.rings) {
        float rb[4];
        ring_bounds(r, rb);
        if (rb[2] < rb[0]) continue;
        minx = std::min(minx, rb[0]);
        miny = std::min(miny, rb[1]);
        maxx = std::max(maxx, rb[2]);
        maxy = std::max(maxy, rb[3]);
    }
    if (!(minx <= maxx)) { b[0] = b[1] = b[2] = b[3] = 0; return; }
    b[0] = minx; b[1] = miny; b[2] = maxx; b[3] = maxy;
}

bool Basemap::parse(const uint8_t *data, size_t len, std::string &error) {
    parsed_ = false;
    land.clear();
    lakes.clear();
    borders.clear();
    border_bounds.clear();
    if (len < 5 || std::memcmp(data, "LTBM1", 5) != 0) {
        error = "not an Open World Train Sim basemap file";
        return false;
    }
    size_t pos = 5;
    auto read_ring = [&](Ring &ring) -> bool {
        uint32_t n = 0;
        if (!rd_u32(data, len, pos, n)) return false;
        if (pos + (size_t)n * 8 > len) return false;
        ring.lonlat.reserve((size_t)n * 2);
        for (uint32_t i = 0; i < n; ++i) {
            int32_t lon, lat;
            std::memcpy(&lon, data + pos, 4);
            std::memcpy(&lat, data + pos + 4, 4);
            pos += 8;
            ring.lonlat.push_back((float)lon / 100000.0f);
            ring.lonlat.push_back((float)lat / 100000.0f);
        }
        return true;
    };
    auto read_polys = [&](std::vector<Poly> &out) -> bool {
        uint32_t count = 0;
        if (!rd_u32(data, len, pos, count)) return false;
        out.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t rings = 0;
            if (!rd_u32(data, len, pos, rings)) return false;
            Poly p;
            p.rings.resize(rings);
            for (uint32_t r = 0; r < rings; ++r)
                if (!read_ring(p.rings[r])) return false;
            poly_bounds(p, p.bounds);
            out.push_back(std::move(p));
        }
        return true;
    };
    if (!read_polys(land)) { error = "basemap ends early"; return false; }
    if (!read_polys(lakes)) { error = "basemap ends early"; return false; }
    uint32_t bc = 0;
    if (!rd_u32(data, len, pos, bc)) { error = "basemap ends early"; return false; }
    borders.resize(bc);
    border_bounds.resize((size_t)bc * 4);
    for (uint32_t i = 0; i < bc; ++i) {
        if (!read_ring(borders[i])) { error = "basemap ends early"; return false; }
        ring_bounds(borders[i], &border_bounds[(size_t)i * 4]);
    }
    parsed_ = true;
    return true;
}

// ---------------------------------------------------------------- view math

double zoom_to_span(double zoom) {
    double z = std::max(0.0, std::min(18.0, zoom));
    return std::min(1.0, 4.0 / std::pow(2.0, z));
}
double span_to_zoom(double span) {
    double z = std::log2(4.0 / std::max(1e-9, span));
    return std::max(0.0, std::min(18.0, z));
}
void lonlat_to_merc(double lon, double lat, double &x, double &y) {
    double la = std::max(-85.05112878, std::min(85.05112878, lat));
    x = (lon + 180.0) / 360.0;
    double s = std::sin(rad(la));
    y = 0.5 - std::log((1.0 + s) / (1.0 - s)) / (4.0 * PI);
}
void merc_to_lonlat(double x, double y, double &lon, double &lat) {
    lon = x * 360.0 - 180.0;
    double n = PI * (1.0 - 2.0 * y);
    lat = std::atan(std::sinh(n)) * 180.0 / PI;
}
void clamp_center(double &cx, double &cy, double span) {
    double half = std::min(span * 0.5, 0.5);
    cx = span >= 1.0 ? 0.5 : std::max(half, std::min(1.0 - half, cx));
    double hy = std::min(half, 0.5);
    cy = std::max(hy, std::min(1.0 - hy, cy));
}
void fit_lonlat(LatLon a, LatLon b, double &cx, double &cy, double &zoom) {
    double x0, y0, x1, y1;
    lonlat_to_merc(a.lon, a.lat, x0, y0);
    lonlat_to_merc(b.lon, b.lat, x1, y1);
    double aspect = (double)MAP_H / (double)MAP_W;
    double need_w = std::max(std::fabs(x1 - x0) * 1.20, 1e-6);
    double need_h = std::max(std::fabs(y1 - y0) * 1.20 / aspect, 1e-6);
    double span = std::max(std::max(need_w, need_h), zoom_to_span(13.0));
    zoom = std::max(7.5, std::min(13.0, span_to_zoom(span)));
    cx = (x0 + x1) * 0.5;
    cy = (y0 + y1) * 0.5;
    clamp_center(cx, cy, zoom_to_span(zoom));
}

// ---------------------------------------------------------------- painter

namespace {

struct Canvas {
    uint8_t *px;
    int w, h;
    inline void put(int x, int y, const uint8_t c[3], int alpha) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        size_t i = ((size_t)y * (size_t)w + (size_t)x) * 4;
        if (alpha >= 255) {
            px[i] = c[0];
            px[i + 1] = c[1];
            px[i + 2] = c[2];
        } else {
            unsigned a = (unsigned)alpha;
            for (int k = 0; k < 3; ++k)
                px[i + k] = (uint8_t)(((unsigned)px[i + k] * (255u - a) + (unsigned)c[k] * a) / 255u);
        }
        px[i + 3] = 255;
    }
    void stamp(float x, float y, const uint8_t c[3], float width) {
        float r = std::max(width * 0.5f, 0.5f);
        if (r < 0.8f) {
            put((int)std::lround(x), (int)std::lround(y), c, 255);
            return;
        }
        int ri = (int)std::ceil(r);
        int cx = (int)std::lround(x), cy = (int)std::lround(y);
        for (int oy = -ri; oy <= ri; ++oy)
            for (int ox = -ri; ox <= ri; ++ox) {
                float d = std::sqrt((float)(ox * ox + oy * oy));
                if (d <= r + 0.3f) {
                    int alpha = (int)(std::max(0.0f, std::min(1.0f, r + 0.5f - d)) * 255.0f);
                    put(cx + ox, cy + oy, c, alpha);
                }
            }
    }
    void line(float ax, float ay, float bx, float by, const uint8_t c[3], float width) {
        float dx = bx - ax, dy = by - ay;
        int steps = (int)std::ceil(std::max(std::fabs(dx), std::fabs(dy)));
        if (steps <= 0) {
            stamp(ax, ay, c, width);
            return;
        }
        if (steps > 4096) steps = 4096;
        float r = std::max(width * 0.5f, 0.5f);
        if (r < 0.8f) {
            float sx = dx / (float)steps, sy = dy / (float)steps;
            float x = ax, y = ay;
            for (int i = 0; i <= steps; ++i) {
                if (i == steps) { x = bx; y = by; }
                put((int)std::lround(x), (int)std::lround(y), c, 255);
                x += sx;
                y += sy;
            }
            return;
        }
        for (int i = 0; i <= steps; ++i) {
            float t = (float)i / (float)steps;
            stamp(ax + dx * t, ay + dy * t, c, width);
        }
    }
    void disc(float x, float y, float r, const uint8_t c[3], int alpha) {
        int ri = (int)std::ceil(r);
        int cx = (int)std::lround(x), cy = (int)std::lround(y);
        for (int oy = -ri; oy <= ri; ++oy)
            for (int ox = -ri; ox <= ri; ++ox)
                if ((float)(ox * ox + oy * oy) <= r * r) put(cx + ox, cy + oy, c, alpha);
    }
    void fill_polygon(const std::vector<std::vector<std::pair<float, float>>> &rings, const uint8_t c[3]) {
        struct E { float y0, y1, x0, k; };
        std::vector<E> edges;
        float ymin = 1e30f, ymax = -1e30f;
        for (const auto &ring : rings) {
            if (ring.size() < 2) continue;
            std::pair<float, float> prev = ring.back();
            for (const auto &p : ring) {
                std::pair<float, float> a = prev, b = p;
                prev = p;
                if (a.second == b.second) continue;
                float ya, xa, yb, xb;
                if (a.second < b.second) { ya = a.second; xa = a.first; yb = b.second; xb = b.first; }
                else { ya = b.second; xa = b.first; yb = a.second; xb = a.first; }
                ymin = std::min(ymin, ya);
                ymax = std::max(ymax, yb);
                edges.push_back(E{ya, yb, xa, (xb - xa) / (yb - ya)});
            }
        }
        if (edges.empty()) return;
        int y0 = (int)std::floor(std::max(0.0f, ymin));
        int y1 = (int)std::ceil(std::min((float)h, ymax));
        if (y0 >= y1) return;
        int rows = y1 - y0;
        std::vector<std::vector<uint32_t>> buckets((size_t)rows);
        for (size_t i = 0; i < edges.size(); ++i) {
            int start = (int)std::ceil(edges[i].y0 - 0.5f);
            int row = std::max(y0, std::min(y1, start));
            if (row < y1) buckets[(size_t)(row - y0)].push_back((uint32_t)i);
        }
        std::vector<uint32_t> active;
        std::vector<float> xs;
        for (int row = y0; row < y1; ++row) {
            float sy = (float)row + 0.5f;
            active.erase(std::remove_if(active.begin(), active.end(), [&](uint32_t i) { return edges[i].y1 <= sy; }),
                         active.end());
            for (uint32_t i : buckets[(size_t)(row - y0)])
                if (edges[i].y1 > sy) active.push_back(i);
            if (active.empty()) continue;
            xs.clear();
            for (uint32_t i : active) xs.push_back(edges[i].x0 + (sy - edges[i].y0) * edges[i].k);
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                int xa = (int)std::max(0.0f, std::ceil(xs[i]));
                int xb = (int)std::min((float)(w - 1), std::floor(xs[i + 1]));
                for (int x = xa; x <= xb; ++x) put(x, row, c, 255);
            }
        }
    }
};

void dashed_polyline(Canvas &c, const std::vector<std::pair<float, float>> &pts, const uint8_t col[3], float width,
                     float dash, float gap) {
    float period = std::max(dash + gap, 0.5f);
    float acc = 0.0f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        float ax = pts[i].first, ay = pts[i].second, bx = pts[i + 1].first, by = pts[i + 1].second;
        float dx = bx - ax, dy = by - ay;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.01f) continue;
        float t0 = 0.0f;
        while (t0 < len) {
            float phase = std::fmod(acc + t0, period);
            float t1;
            bool on;
            if (phase < dash) { t1 = std::min(len, t0 + (dash - phase)); on = true; }
            else { t1 = std::min(len, t0 + (period - phase)); on = false; }
            if (on) {
                float p0x = ax + dx * (t0 / len), p0y = ay + dy * (t0 / len);
                float p1x = ax + dx * (t1 / len), p1y = ay + dy * (t1 / len);
                c.line(p0x, p0y, p1x, p1y, col, width);
            }
            if (t1 <= t0) break;
            t0 = t1;
        }
        acc += len;
    }
}

struct Proj {
    double cx, cy, scale;
    Proj(double ccx, double ccy, double zoom) : cx(ccx), cy(ccy), scale((double)MAP_W / zoom_to_span(zoom)) {}
    void at(double lon, double lat, float &px, float &py) const {
        double la = std::max(-85.05112878, std::min(85.05112878, lat));
        double x = (lon + 180.0) / 360.0;
        double s = std::sin(rad(la));
        double y = 0.5 - std::log((1.0 + s) / (1.0 - s)) / (4.0 * PI);
        px = (float)((x - cx) * scale + MAP_W * 0.5);
        py = (float)((y - cy) * scale + MAP_H * 0.5);
    }
};

void simplify_screen_polyline(const std::vector<std::pair<float, float>> &pts, float tol,
                              std::vector<std::pair<float, float>> &out) {
    out.clear();
    if (pts.size() <= 2 || tol <= 0.0f) { out = pts; return; }
    size_t n = pts.size();
    std::vector<char> keep(n, 0);
    keep[0] = keep[n - 1] = 1;
    std::vector<std::pair<size_t, size_t>> stack;
    stack.push_back({0, n - 1});
    float tol2 = tol * tol;
    while (!stack.empty()) {
        auto pr = stack.back();
        stack.pop_back();
        size_t a = pr.first, b = pr.second;
        if (b <= a + 1) continue;
        float ax = pts[a].first, ay = pts[a].second, bx = pts[b].first, by = pts[b].second;
        float dx = bx - ax, dy = by - ay;
        float len2 = dx * dx + dy * dy;
        size_t best = n;
        float best_d2 = tol2;
        for (size_t i = a + 1; i < b; ++i) {
            float px = pts[i].first, py = pts[i].second;
            float t = len2 > 1e-12f ? std::max(0.0f, std::min(1.0f, ((px - ax) * dx + (py - ay) * dy) / len2)) : 0.0f;
            float ex = px - (ax + dx * t), ey = py - (ay + dy * t);
            float d2 = ex * ex + ey * ey;
            if (d2 > best_d2) { best_d2 = d2; best = i; }
        }
        if (best != n) {
            keep[best] = 1;
            stack.push_back({a, best});
            stack.push_back({best, b});
        }
    }
    for (size_t i = 0; i < n; ++i)
        if (keep[i]) out.push_back(pts[i]);
}

bool seg_on_canvas(float ax, float ay, float bx, float by, float margin) {
    float w = MAP_W + margin, h = MAP_H + margin;
    return !((ax < -margin && bx < -margin) || (ax > w && bx > w) || (ay < -margin && by < -margin) || (ay > h && by > h));
}

bool way_in_view(const RailWay &w, float west, float south, float east, float north) {
    double min_lon = 1e30, max_lon = -1e30, min_lat = 1e30, max_lat = -1e30;
    for (const LatLon &p : w.points) {
        min_lon = std::min(min_lon, p.lon);
        max_lon = std::max(max_lon, p.lon);
        min_lat = std::min(min_lat, p.lat);
        max_lat = std::max(max_lat, p.lat);
    }
    return !(max_lon < (double)west || min_lon > (double)east || max_lat < (double)south || min_lat > (double)north);
}

// 5x7 bitmap font (same glyphs as map.rs).
static bool glyph_rows(uint32_t cp, uint8_t out[7]) {
    // Map common accented Latin letters to their plain capital.
    if (cp >= 0xC0 && cp <= 0xFF) {
        switch (cp) {
            case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0xC4: case 0xC5:
            case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: cp = 'A'; break;
            case 0xC7: case 0xE7: cp = 'C'; break;
            case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xE8: case 0xE9: case 0xEA: case 0xEB: cp = 'E'; break;
            case 0xCC: case 0xCD: case 0xCE: case 0xCF: case 0xEC: case 0xED: case 0xEE: case 0xEF: cp = 'I'; break;
            case 0xD1: case 0xF1: cp = 'N'; break;
            case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xD6: case 0xD8:
            case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6: case 0xF8: cp = 'O'; break;
            case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xF9: case 0xFA: case 0xFB: case 0xFC: cp = 'U'; break;
            case 0xDD: case 0xDF: case 0xFD: case 0xFF: cp = 'Y'; break;
            default: break;
        }
    } else if (cp >= 0x100 && cp <= 0x17F) {
        // Latin Extended-A: Ž/ž, Š/š, Ł/ł and neighbours.
        switch (cp) {
            case 0x17D: case 0x17E: cp = 'Z'; break;
            case 0x160: case 0x161: cp = 'S'; break;
            case 0x141: case 0x142: cp = 'L'; break;
            case 0x10C: case 0x10D: cp = 'C'; break;
            case 0x118: case 0x119: cp = 'E'; break;
            case 0x116: case 0x117: cp = 'E'; break;
            case 0x12E: case 0x12F: cp = 'I'; break;
            case 0x143: case 0x144: cp = 'N'; break;
            case 0x152: case 0x153: cp = 'O'; break;
            case 0x158: case 0x159: cp = 'R'; break;
            case 0x15E: case 0x15F: cp = 'S'; break;
            case 0x162: case 0x163: cp = 'T'; break;
            case 0x16A: case 0x16B: cp = 'U'; break;
            case 0x179: case 0x17A: cp = 'Z'; break;
            case 0x17B: case 0x17C: cp = 'Z'; break;
            default: break;
        }
    }
    if (cp >= 'a' && cp <= 'z') cp = cp - 'a' + 'A';
    static const uint8_t g_space[7] = {0, 0, 0, 0, 0, 0, 0};
    switch (cp) {
        case 'A': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; std::memcpy(out,g,7); return true; }
        case 'B': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; std::memcpy(out,g,7); return true; }
        case 'C': { static const uint8_t g[7] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case 'D': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}; std::memcpy(out,g,7); return true; }
        case 'E': { static const uint8_t g[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; std::memcpy(out,g,7); return true; }
        case 'F': { static const uint8_t g[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; std::memcpy(out,g,7); return true; }
        case 'G': { static const uint8_t g[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}; std::memcpy(out,g,7); return true; }
        case 'H': { static const uint8_t g[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; std::memcpy(out,g,7); return true; }
        case 'I': { static const uint8_t g[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}; std::memcpy(out,g,7); return true; }
        case 'J': { static const uint8_t g[7] = {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}; std::memcpy(out,g,7); return true; }
        case 'K': { static const uint8_t g[7] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11}; std::memcpy(out,g,7); return true; }
        case 'L': { static const uint8_t g[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; std::memcpy(out,g,7); return true; }
        case 'M': { static const uint8_t g[7] = {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; std::memcpy(out,g,7); return true; }
        case 'N': { static const uint8_t g[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11}; std::memcpy(out,g,7); return true; }
        case 'O': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case 'P': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; std::memcpy(out,g,7); return true; }
        case 'Q': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}; std::memcpy(out,g,7); return true; }
        case 'R': { static const uint8_t g[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; std::memcpy(out,g,7); return true; }
        case 'S': { static const uint8_t g[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; std::memcpy(out,g,7); return true; }
        case 'T': { static const uint8_t g[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; std::memcpy(out,g,7); return true; }
        case 'U': { static const uint8_t g[7] = {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case 'V': { static const uint8_t g[7] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}; std::memcpy(out,g,7); return true; }
        case 'W': { static const uint8_t g[7] = {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}; std::memcpy(out,g,7); return true; }
        case 'X': { static const uint8_t g[7] = {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}; std::memcpy(out,g,7); return true; }
        case 'Y': { static const uint8_t g[7] = {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}; std::memcpy(out,g,7); return true; }
        case 'Z': { static const uint8_t g[7] = {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; std::memcpy(out,g,7); return true; }
        case '0': { static const uint8_t g[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case '1': { static const uint8_t g[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; std::memcpy(out,g,7); return true; }
        case '2': { static const uint8_t g[7] = {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}; std::memcpy(out,g,7); return true; }
        case '3': { static const uint8_t g[7] = {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}; std::memcpy(out,g,7); return true; }
        case '4': { static const uint8_t g[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; std::memcpy(out,g,7); return true; }
        case '5': { static const uint8_t g[7] = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case '6': { static const uint8_t g[7] = {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case '7': { static const uint8_t g[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; std::memcpy(out,g,7); return true; }
        case '8': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; std::memcpy(out,g,7); return true; }
        case '9': { static const uint8_t g[7] = {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}; std::memcpy(out,g,7); return true; }
        case '-': { static const uint8_t g[7] = {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; std::memcpy(out,g,7); return true; }
        case '.': { static const uint8_t g[7] = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}; std::memcpy(out,g,7); return true; }
        case ',': { static const uint8_t g[7] = {0x00,0x00,0x00,0x00,0x0C,0x04,0x08}; std::memcpy(out,g,7); return true; }
        case '\'': { static const uint8_t g[7] = {0x04,0x04,0x08,0x00,0x00,0x00,0x00}; std::memcpy(out,g,7); return true; }
        case '&': { static const uint8_t g[7] = {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}; std::memcpy(out,g,7); return true; }
        case '/': { static const uint8_t g[7] = {0x01,0x02,0x02,0x04,0x08,0x08,0x10}; std::memcpy(out,g,7); return true; }
        case '(': { static const uint8_t g[7] = {0x02,0x04,0x08,0x08,0x08,0x04,0x02}; std::memcpy(out,g,7); return true; }
        case ')': { static const uint8_t g[7] = {0x08,0x04,0x02,0x02,0x02,0x04,0x08}; std::memcpy(out,g,7); return true; }
        case ':': { static const uint8_t g[7] = {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}; std::memcpy(out,g,7); return true; }
        case ' ': std::memcpy(out, g_space, 7); return true;
        default: return false;
    }
}

static std::vector<uint32_t> utf8_codepoints(const std::string &s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < s.size() && out.size() < 48) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        size_t n = 1;
        if (c >= 0xF0 && i + 3 < s.size()) { cp = c & 0x07; n = 4; }
        else if (c >= 0xE0 && i + 2 < s.size()) { cp = c & 0x0F; n = 3; }
        else if (c >= 0xC0 && i + 1 < s.size()) { cp = c & 0x1F; n = 2; }
        for (size_t k = 1; k < n; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        out.push_back(cp);
        i += n;
    }
    return out;
}

static void text_size(const std::string &text, int scale, float &tw, float &th) {
    int n = (int)utf8_codepoints(text).size();
    tw = (float)(std::max(0, n * 6 - 1) * scale);
    th = (float)(7 * scale);
}

static void text_pixel(Canvas &c, float x, float y, int scale, const uint8_t col[3]) {
    for (int oy = 0; oy < scale; ++oy)
        for (int ox = 0; ox < scale; ++ox)
            c.put((int)x + ox, (int)y + oy, col, 235);
}

static void draw_text(Canvas &c, float x, float y, const std::string &text, const uint8_t col[3], int scale, bool halo) {
    static const uint8_t halo_col[3] = {8, 12, 18};
    float cx = x;
    for (uint32_t cp : utf8_codepoints(text)) {
        uint8_t rows[7];
        if (glyph_rows(cp, rows)) {
            for (int row = 0; row < 7; ++row) {
                for (int col_i = 0; col_i < 5; ++col_i) {
                    if (rows[row] & (0x10 >> col_i)) {
                        float px = cx + (float)(col_i * scale);
                        float py = y + (float)(row * scale);
                        if (halo) {
                            text_pixel(c, px - 1, py, scale, halo_col);
                            text_pixel(c, px + 1, py, scale, halo_col);
                            text_pixel(c, px, py - 1, scale, halo_col);
                            text_pixel(c, px, py + 1, scale, halo_col);
                        }
                        text_pixel(c, px, py, scale, col);
                    }
                }
            }
        }
        cx += (float)(6 * scale);
    }
}

} // namespace

void paint_map(const PaintInput &in, std::vector<uint8_t> &rgba) {
    static const uint8_t SEA[3] = {24, 52, 86};
    static const uint8_t LAND[3] = {36, 54, 50};
    static const uint8_t LAKE[3] = {30, 66, 104};
    static const uint8_t BORDER[3] = {92, 104, 112};
    static const uint8_t RAIL_MAIN[3] = {232, 196, 120};
    static const uint8_t RAIL_LIGHT[3] = {240, 150, 70};
    static const uint8_t RAIL_GREY[3] = {130, 138, 146};
    static const uint8_t RAIL_CASING[3] = {8, 14, 20};
    static const uint8_t RAIL_TUNNEL[3] = {52, 60, 74};
    static const uint8_t ROUTE[3] = {70, 210, 255};
    static const uint8_t ROUTE_HALO[3] = {8, 20, 30};
    static const uint8_t PIN_START[3] = {80, 230, 120};
    static const uint8_t PIN_END[3] = {255, 90, 80};
    static const uint8_t MARKER[3] = {255, 240, 120};
    const int w = MAP_W, h = MAP_H;
    rgba.resize((size_t)w * (size_t)h * 4);
    Canvas c{rgba.data(), w, h};
    for (int i = 0; i < w * h; ++i) {
        c.px[i * 4] = SEA[0];
        c.px[i * 4 + 1] = SEA[1];
        c.px[i * 4 + 2] = SEA[2];
        c.px[i * 4 + 3] = 255;
    }
    double span = zoom_to_span(in.zoom);
    double aspect = (double)h / (double)w;
    double x0 = in.center_x - span * 0.5, x1 = in.center_x + span * 0.5;
    double y0 = in.center_y - span * aspect * 0.5, y1 = in.center_y + span * aspect * 0.5;
    double wlon, nlat, elon, slat;
    merc_to_lonlat(x0, y0, wlon, nlat);
    merc_to_lonlat(x1, y1, elon, slat);
    Bbox vis;
    vis.south = slat; vis.west = wlon; vis.north = nlat; vis.east = elon;
    double margin_deg = std::max(std::fabs(vis.north - vis.south) * 0.03, 0.01);
    float west = (float)(vis.west - margin_deg);
    float south = (float)(vis.south - margin_deg);
    float east = (float)(vis.east + margin_deg);
    float north = (float)(vis.north + margin_deg);
    Proj proj(in.center_x, in.center_y, in.zoom);
    auto bounds_visible = [&](const float *b) {
        return !(b[2] < west || b[0] > east || b[3] < south || b[1] > north);
    };
    if (in.base && in.base->loaded()) {
        const Basemap &base = *in.base;
        auto draw_polys = [&](const std::vector<Basemap::Poly> &polys, const uint8_t col[3]) {
            std::vector<std::vector<std::pair<float, float>>> projected;
            for (const Basemap::Poly &poly : polys) {
                if (!bounds_visible(poly.bounds)) continue;
                projected.clear();
                projected.resize(poly.rings.size());
                for (size_t r = 0; r < poly.rings.size(); ++r) {
                    const auto &ll = poly.rings[r].lonlat;
                    auto &ring = projected[r];
                    ring.reserve(ll.size() / 2);
                    for (size_t k = 0; k + 1 < ll.size(); k += 2) {
                        float px, py;
                        proj.at(ll[k], ll[k + 1], px, py);
                        ring.push_back({px, py});
                    }
                }
                if (projected.empty()) continue;
                // Cull when the outer ring is off screen.
                float xmin = 1e30f, xmax = -1e30f, ymin = 1e30f, ymax = -1e30f;
                for (const auto &p : projected[0]) {
                    xmin = std::min(xmin, p.first); xmax = std::max(xmax, p.first);
                    ymin = std::min(ymin, p.second); ymax = std::max(ymax, p.second);
                }
                if (xmax < -8.0f || xmin > w + 8.0f || ymax < -8.0f || ymin > h + 8.0f) continue;
                c.fill_polygon(projected, col);
            }
        };
        draw_polys(base.land, LAND);
        draw_polys(base.lakes, LAKE);
        if (in.zoom >= 2.5) {
            for (size_t i = 0; i < base.borders.size(); ++i) {
                if (!bounds_visible(&base.border_bounds[i * 4])) continue;
                const auto &ll = base.borders[i].lonlat;
                std::vector<std::pair<float, float>> pts;
                pts.reserve(ll.size() / 2);
                for (size_t k = 0; k + 1 < ll.size(); k += 2) {
                    float px, py;
                    proj.at(ll[k], ll[k + 1], px, py);
                    pts.push_back({px, py});
                }
                for (size_t k = 0; k + 1 < pts.size(); ++k) {
                    auto a = pts[k], b = pts[k + 1];
                    if (std::fabs(a.first - b.first) > w && std::fabs(a.second - b.second) > h) continue;
                    if (!seg_on_canvas(a.first, a.second, b.first, b.second, 2.0f)) continue;
                    c.line(a.first, a.second, b.first, b.second, BORDER, 0.9f);
                }
            }
        }
    }
    // Railway overlay.
    if (in.zoom >= 4.0) {
        struct Seg { float ax, ay, bx, by; };
        std::vector<Seg> main_segs, light_segs, grey_segs, casing_segs;
        std::vector<std::pair<float, float>> pts;
        for (const RailWay &way : in.ways) {
            if (!way.tags.is_live()) continue;
            if (!way_in_view(way, west, south, east, north)) continue;
            pts.clear();
            pts.reserve(way.points.size());
            for (const LatLon &p : way.points) {
                float px, py;
                proj.at(p.lon, p.lat, px, py);
                pts.push_back({px, py});
            }
            int bucket = 2;
            if (way.tags.railway == "rail") {
                if (way.tags.service == "spur" || way.tags.service == "siding" || way.tags.service == "yard") bucket = 2;
                else if (way.tags.is_drivable()) bucket = 0;
                else bucket = 2;
            } else if (way.tags.railway == "light_rail") bucket = 1;
            float width = bucket == 0 ? 1.4f : (bucket == 1 ? 1.3f : 1.0f);
            if (way.tags.is_tunnel()) {
                dashed_polyline(c, pts, RAIL_TUNNEL, width, 6.0f, 4.0f);
                continue;
            }
            bool bridge = way.tags.is_bridge();
            std::vector<Seg> &target = bucket == 0 ? main_segs : (bucket == 1 ? light_segs : grey_segs);
            for (size_t k = 0; k + 1 < pts.size(); ++k) {
                auto a = pts[k], b = pts[k + 1];
                if (!seg_on_canvas(a.first, a.second, b.first, b.second, 6.0f)) continue;
                if (bridge) casing_segs.push_back(Seg{a.first, a.second, b.first, b.second});
                target.push_back(Seg{a.first, a.second, b.first, b.second});
            }
        }
        for (const Seg &s : casing_segs) c.line(s.ax, s.ay, s.bx, s.by, RAIL_CASING, 4.4f);
        for (const Seg &s : main_segs) c.line(s.ax, s.ay, s.bx, s.by, RAIL_MAIN, 1.4f);
        for (const Seg &s : light_segs) c.line(s.ax, s.ay, s.bx, s.by, RAIL_LIGHT, 1.3f);
        for (const Seg &s : grey_segs) c.line(s.ax, s.ay, s.bx, s.by, RAIL_GREY, 1.0f);
    }
    // Route preview.
    if (!in.route.empty()) {
        std::vector<std::pair<float, float>> screen_pts;
        screen_pts.reserve(in.route.size());
        for (const LatLon &p : in.route) {
            float px, py;
            proj.at(p.lon, p.lat, px, py);
            screen_pts.push_back({px, py});
        }
        std::vector<std::pair<float, float>> simp;
        simplify_screen_polyline(screen_pts, 0.05f, simp);
        for (size_t k = 0; k + 1 < simp.size(); ++k)
            if (seg_on_canvas(simp[k].first, simp[k].second, simp[k + 1].first, simp[k + 1].second, 8.0f))
                c.line(simp[k].first, simp[k].second, simp[k + 1].first, simp[k + 1].second, ROUTE_HALO, 6.0f);
        for (size_t k = 0; k + 1 < simp.size(); ++k)
            if (seg_on_canvas(simp[k].first, simp[k].second, simp[k + 1].first, simp[k + 1].second, 8.0f))
                c.line(simp[k].first, simp[k].second, simp[k + 1].first, simp[k + 1].second, ROUTE, 3.4f);
    }
    // Labels.
    struct Box { float x0, y0, x1, y1; };
    std::vector<Box> placed;
    auto overlaps = [&](float x, float y, float tw, float th) {
        for (const Box &b : placed)
            if (x < b.x1 + 7.0f && x + tw + 7.0f > b.x0 && y < b.y1 + 5.0f && y + th + 5.0f > b.y0) return true;
        return false;
    };
    double label_margin = margin_deg;
    if (in.zoom >= 9.0) {
        int st_scale = in.zoom >= 13.0 ? 3 : 2;
        for (const Station &s : in.stations) {
            if (s.pos.lon < vis.west - label_margin || s.pos.lon > vis.east + label_margin ||
                s.pos.lat < vis.south - label_margin || s.pos.lat > vis.north + label_margin) continue;
            float x, y;
            proj.at(s.pos.lon, s.pos.lat, x, y);
            if (x < -10.0f || y < -10.0f || x > w + 10.0f || y > h + 10.0f) continue;
            static const uint8_t st_ring[3] = {12, 20, 28};
            static const uint8_t st_dot[3] = {250, 250, 250};
            c.disc(x, y, 3.4f, st_ring, 230);
            c.disc(x, y, 2.3f, st_dot, 255);
            if (s.name.empty()) continue;
            float tw, th;
            text_size(s.name, st_scale, tw, th);
            float ly = y - th * 0.5f;
            float lx = x + 6.0f;
            if (overlaps(lx, ly, tw, th)) {
                lx = x - 6.0f - tw;
                if (overlaps(lx, ly, tw, th)) continue;
            }
            lx = std::max(3.0f, std::min(std::max(3.0f, w - tw - 3.0f), lx));
            ly = std::max(3.0f, std::min(std::max(3.0f, h - th - 3.0f), ly));
            if (overlaps(lx, ly, tw, th)) continue;
            placed.push_back(Box{lx, ly, lx + tw, ly + th});
            bool on_route = false;
            for (const std::string &n : in.route_stations)
                if (n == s.name) { on_route = true; break; }
            static const uint8_t st_route_col[3] = {255, 222, 128};
            static const uint8_t st_col[3] = {232, 237, 244};
            draw_text(c, lx, ly, s.name, on_route ? st_route_col : st_col, st_scale, true);
        }
    }
    if (in.zoom >= 6.5) {
        std::vector<const Place *> places;
        for (const Place &p : in.places) places.push_back(&p);
        std::stable_sort(places.begin(), places.end(), [](const Place *a, const Place *b) { return a->rank < b->rank; });
        for (const Place *pp : places) {
            const Place &p = *pp;
            double min_zoom = p.rank == 0 ? 6.5 : (p.rank == 1 ? 8.5 : (p.rank == 2 ? 11.0 : 13.0));
            if (in.zoom < min_zoom) continue;
            // The station label stands for the place when they share a name
            // and lie close together: draw one label, not two.
            {
                std::string pn = station_norm_name(p.name);
                bool covered = false;
                if (!pn.empty()) {
                    for (const Station &st : in.stations) {
                        if (station_norm_name(st.name) == pn && haversine_m(st.pos, p.pos) <= 300.0) {
                            covered = true;
                            break;
                        }
                    }
                }
                if (covered) continue;
            }
            if (p.pos.lon < vis.west - label_margin || p.pos.lon > vis.east + label_margin ||
                p.pos.lat < vis.south - label_margin || p.pos.lat > vis.north + label_margin) continue;
            float x, y;
            proj.at(p.pos.lon, p.pos.lat, x, y);
            int scale = p.rank == 0 ? 3 : 2;
            float tw, th;
            text_size(p.name, scale, tw, th);
            if (x < -tw || y < -th || x > w + tw || y > h + th) continue;
            float lx = std::max(3.0f, std::min(std::max(3.0f, w - tw - 3.0f), x - tw * 0.5f));
            float ly = std::max(3.0f, std::min(std::max(3.0f, h - th - 3.0f), y - th * 0.5f));
            if (overlaps(lx, ly, tw, th)) continue;
            placed.push_back(Box{lx, ly, lx + tw, ly + th});
            if (p.rank <= 1) {
                static const uint8_t dot[3] = {240, 236, 222};
                c.disc(x, y, 2.2f, dot, 255);
            }
            static const uint8_t place_col[3] = {246, 242, 228};
            draw_text(c, lx, ly, p.name, place_col, scale, true);
        }
    }    // Pins.
    static const uint8_t pin_ring[3] = {10, 16, 22};
    static const uint8_t pin_a_col[3] = {8, 24, 12};
    static const uint8_t pin_b_col[3] = {30, 8, 8};
    if (in.has_start) {
        float x, y;
        proj.at(in.start.lon, in.start.lat, x, y);
        c.disc(x, y, 7.5f, pin_ring, 240);
        c.disc(x, y, 5.5f, PIN_START, 255);
        draw_text(c, x - 2.6f, y - 3.5f, "A", pin_a_col, 1, true);
    }
    if (in.has_end) {
        float x, y;
        proj.at(in.end.lon, in.end.lat, x, y);
        c.disc(x, y, 7.5f, pin_ring, 240);
        c.disc(x, y, 5.5f, PIN_END, 255);
        draw_text(c, x - 2.6f, y - 3.5f, "B", pin_b_col, 1, true);
    }
    if (in.has_marker) {
        float x, y;
        proj.at(in.marker.lon, in.marker.lat, x, y);
        c.disc(x, y, 5.0f, MARKER, 230);
        static const uint8_t mark_in[3] = {30, 30, 30};
        c.disc(x, y, 2.0f, mark_in, 255);
    }
}

// ---------------------------------------------------------------- DEM decode

namespace {

struct TiffVal {
    std::vector<uint64_t> u;
    std::vector<double> d;
};

static bool tiff_read(const uint8_t *data, size_t len, bool le, size_t at, int type, uint32_t count, TiffVal &out) {
    size_t sz = 1;
    switch (type) {
        case 1: case 2: case 6: case 7: sz = 1; break;
        case 3: case 8: sz = 2; break;
        case 4: case 9: case 11: sz = 4; break;
        case 5: case 10: case 12: case 16: case 17: case 18: sz = 8; break;
        default: return false;
    }
    if (at + (size_t)count * sz > len) return false;
    out.u.clear();
    out.d.clear();
    auto rd16 = [&](size_t p) -> uint16_t {
        if (le) return (uint16_t)(data[p] | (data[p + 1] << 8));
        return (uint16_t)((data[p] << 8) | data[p + 1]);
    };
    auto rd32 = [&](size_t p) -> uint32_t {
        if (le)
            return (uint32_t)data[p] | ((uint32_t)data[p + 1] << 8) | ((uint32_t)data[p + 2] << 16) |
                   ((uint32_t)data[p + 3] << 24);
        return ((uint32_t)data[p] << 24) | ((uint32_t)data[p + 1] << 16) | ((uint32_t)data[p + 2] << 8) |
               (uint32_t)data[p + 3];
    };
    auto rd64 = [&](size_t p) -> uint64_t {
        uint64_t v = 0;
        if (le)
            for (int i = 7; i >= 0; --i) v = (v << 8) | data[p + (size_t)i];
        else
            for (int i = 0; i < 8; ++i) v = (v << 8) | data[p + (size_t)i];
        return v;
    };
    for (uint32_t i = 0; i < count; ++i) {
        size_t p = at + (size_t)i * sz;
        if (type == 3) out.u.push_back(rd16(p));
        else if (type == 4) out.u.push_back(rd32(p));
        else if (type == 16 || type == 18) out.u.push_back(rd64(p));
        else if (type == 12) {
            uint64_t bits = rd64(p);
            double dv;
            std::memcpy(&dv, &bits, 8);
            out.d.push_back(dv);
        } else if (type == 11) {
            uint32_t bits = rd32(p);
            float fv;
            std::memcpy(&fv, &bits, 4);
            out.d.push_back((double)fv);
        }
    }
    return true;
}

} // namespace

bool decode_dem(const uint8_t *data, size_t len, const std::string &out_path, std::string &error) {
    error.clear();
    if (len < 16) { error = "DEM is not a TIFF file"; return false; }
    bool le;
    if (data[0] == 'I' && data[1] == 'I') le = true;
    else if (data[0] == 'M' && data[1] == 'M') le = false;
    else { error = "DEM is not a TIFF file"; return false; }
    auto rd16 = [&](size_t p) -> uint16_t {
        if (p + 2 > len) return 0;
        if (le) return (uint16_t)(data[p] | (data[p + 1] << 8));
        return (uint16_t)((data[p] << 8) | data[p + 1]);
    };
    auto rd32 = [&](size_t p) -> uint32_t {
        if (p + 4 > len) return 0;
        if (le)
            return (uint32_t)data[p] | ((uint32_t)data[p + 1] << 8) | ((uint32_t)data[p + 2] << 16) |
                   ((uint32_t)data[p + 3] << 24);
        return ((uint32_t)data[p] << 24) | ((uint32_t)data[p + 1] << 16) | ((uint32_t)data[p + 2] << 8) |
               (uint32_t)data[p + 3];
    };
    if (rd16(2) != 42) { error = "DEM is not a classic TIFF file"; return false; }
    size_t ifd = rd32(4);
    if (ifd + 2 > len) { error = "DEM header is too short"; return false; }
    uint32_t entries = rd16(ifd);
    uint32_t width = 0, height = 0, tile_w = 0, tile_h = 0, compression = 1, predictor = 1;
    double scale_x = 0, scale_y = 0, x0 = 0, y0 = 0;
    std::vector<uint64_t> offsets, counts;
    for (uint32_t i = 0; i < entries; ++i) {
        size_t e = ifd + 2 + (size_t)i * 12;
        if (e + 12 > len) break;
        uint16_t tag = rd16(e);
        uint16_t typ = rd16(e + 2);
        uint32_t cnt = rd32(e + 4);
        size_t sz = 1;
        switch (typ) {
            case 1: case 2: case 6: case 7: sz = 1; break;
            case 3: case 8: sz = 2; break;
            case 4: case 9: case 11: sz = 4; break;
            case 5: case 10: case 12: case 16: case 17: case 18: sz = 8; break;
            default: sz = 1; break;
        }
        bool inline_data = (size_t)cnt * sz <= 4;
        size_t at = inline_data ? e + 8 : (size_t)rd32(e + 8);
        TiffVal v;
        switch (tag) {
            case 256: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) width = (uint32_t)v.u[0]; break;
            case 257: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) height = (uint32_t)v.u[0]; break;
            case 259: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) compression = (uint32_t)v.u[0]; break;
            case 317: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) predictor = (uint32_t)v.u[0]; break;
            case 322: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) tile_w = (uint32_t)v.u[0]; break;
            case 323: if (tiff_read(data, len, le, at, typ, cnt, v) && !v.u.empty()) tile_h = (uint32_t)v.u[0]; break;
            case 324: if (tiff_read(data, len, le, at, typ, cnt, v)) offsets = v.u; break;
            case 325: if (tiff_read(data, len, le, at, typ, cnt, v)) counts = v.u; break;
            case 33550: if (tiff_read(data, len, le, at, typ, cnt, v) && v.d.size() >= 2) { scale_x = v.d[0]; scale_y = v.d[1]; } break;
            case 33922: if (tiff_read(data, len, le, at, typ, cnt, v) && v.d.size() >= 5) { x0 = v.d[3]; y0 = v.d[4]; } break;
            default: break;
        }
    }
    if (width == 0 || height == 0 || tile_w == 0 || tile_h == 0) { error = "DEM header has no raster size or tile size"; return false; }
    if (width > 100000u || height > 100000u || tile_w > 4096u || tile_h > 4096u ||
        (uint64_t)width * (uint64_t)height > 64000000ULL) {
        error = "DEM header raster or tile size is out of range";
        return false;
    }
    if (offsets.empty() || offsets.size() != counts.size()) { error = "DEM header has no tile table"; return false; }
    if (scale_x <= 0 || scale_y <= 0) { error = "DEM header has no pixel scale"; return false; }
    if (compression != 1 && compression != 8 && compression != 32946) { error = "DEM compression is not supported"; return false; }
    int nx = (int)((width + tile_w - 1) / tile_w);
    int ny = (int)((height + tile_h - 1) / tile_h);
    if ((int)offsets.size() != nx * ny) { error = "DEM tile table size does not match the raster"; return false; }
    std::vector<float> full((size_t)width * (size_t)height, 0.0f);
    size_t stride = (size_t)tile_w * 4;
    size_t raw_len = stride * (size_t)tile_h;
    std::vector<uint8_t> raw(raw_len);
    std::vector<uint8_t> row(stride);
    for (int ti = 0; ti < nx * ny; ++ti) {
        int tx = ti % nx, ty = ti / nx;
        const uint64_t off = offsets[(size_t)ti];
        const uint64_t cnt = counts[(size_t)ti];
        if (off > len || cnt > ((uint64_t)len - off)) { error = "DEM tile is outside the file"; return false; }
        const uint8_t *src = data + (size_t)off;
        if (compression == 1) {
            if (cnt < raw_len) { error = "DEM tile is too short"; return false; }
            std::memcpy(raw.data(), src, raw_len);
        } else {
            mz_ulong dest_len = (mz_ulong)raw_len;
            int rc = mz_uncompress(raw.data(), &dest_len, src, (mz_ulong)cnt);
            if (rc != MZ_OK || dest_len < raw_len) { error = "DEM sub-tile inflate failed"; return false; }
        }
        for (uint32_t r = 0; r < tile_h; ++r) {
            const uint8_t *rp = raw.data() + (size_t)r * stride;
            float *vals = nullptr;
            std::vector<float> tmp;
            if (predictor == 3) {
                std::memcpy(row.data(), rp, stride);
                for (size_t i = 1; i < stride; ++i) row[i] = (uint8_t)(row[i] + row[i - 1]);
                tmp.resize(tile_w);
                for (uint32_t x = 0; x < tile_w; ++x) {
                    uint32_t bits = ((uint32_t)row[x] << 24) | ((uint32_t)row[tile_w + x] << 16) |
                                    ((uint32_t)row[2 * tile_w + x] << 8) | row[3 * tile_w + x];
                    float fv;
                    std::memcpy(&fv, &bits, 4);
                    tmp[x] = fv;
                }
                vals = tmp.data();
            } else {
                tmp.resize(tile_w);
                for (uint32_t x = 0; x < tile_w; ++x) {
                    uint32_t bits = ((uint32_t)rp[x * 4] << 24) | ((uint32_t)rp[x * 4 + 1] << 16) |
                                    ((uint32_t)rp[x * 4 + 2] << 8) | rp[x * 4 + 3];
                    float fv;
                    std::memcpy(&fv, &bits, 4);
                    tmp[x] = fv;
                }
                vals = tmp.data();
            }
            long long y = (long long)ty * tile_h + r;
            if (y >= (long long)height) continue;
            long long xstart = (long long)tx * tile_w;
            long long ncopy = std::min((long long)tile_w, (long long)width - xstart);
            if (ncopy <= 0) continue;
            std::memcpy(&full[(size_t)y * width + (size_t)xstart], vals, (size_t)ncopy * sizeof(float));
        }
    }
    std::string tmp_path = out_path + ".part";
    FILE *fp = std::fopen(tmp_path.c_str(), "wb");
    if (!fp) { error = "cannot write DEM cache file " + out_path; return false; }
    bool ok = true;
    ok = ok && std::fwrite("OWDEM001", 1, 8, fp) == 8;
    ok = ok && std::fwrite(&x0, 8, 1, fp) == 1;
    ok = ok && std::fwrite(&y0, 8, 1, fp) == 1;
    ok = ok && std::fwrite(&scale_x, 8, 1, fp) == 1;
    int iw = (int)width, ih = (int)height;
    ok = ok && std::fwrite(&iw, 4, 1, fp) == 1;
    ok = ok && std::fwrite(&ih, 4, 1, fp) == 1;
    ok = ok && std::fwrite(&scale_y, 8, 1, fp) == 1;
    ok = ok && std::fwrite(full.data(), sizeof(float), full.size(), fp) == full.size();
    if (std::fclose(fp) != 0) ok = false;
    if (!ok) {
        std::remove(tmp_path.c_str());
        error = "cannot write DEM cache file " + out_path;
        return false;
    }
    std::rename(tmp_path.c_str(), out_path.c_str());
    return true;
}

bool read_owdem_bounds(const std::string &path, Bbox &out) {
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    char magic[8];
    double x0 = 0, y0 = 0, dx = 0, dy = 0;
    int w = 0, h = 0;
    bool ok = std::fread(magic, 1, 8, fp) == 8 && std::memcmp(magic, "OWDEM001", 8) == 0 &&
              std::fread(&x0, 8, 1, fp) == 1 && std::fread(&y0, 8, 1, fp) == 1 && std::fread(&dx, 8, 1, fp) == 1 &&
              std::fread(&w, 4, 1, fp) == 1 && std::fread(&h, 4, 1, fp) == 1 && std::fread(&dy, 8, 1, fp) == 1;
    long size = -1;
    if (ok && std::fseek(fp, 0, SEEK_END) == 0) size = std::ftell(fp);
    std::fclose(fp);
    std::string why;
    if (!ok) why = "is empty, cut short or not an OWDEM001 file";
    else if (w < 2 || h < 2 || w > 20000 || h > 20000 || !(dx > 0) || !(dy > 0) ||
             !std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(dx) || !std::isfinite(dy))
        why = "has an invalid header";
    else if (size < 0 || (double)size < 48.0 + (double)w * (double)h * 4.0)
        why = "is cut short (height grid is incomplete)";
    if (!why.empty()) {
        std::fprintf(stderr, "[map] DEM cache %s %s; skipped\n", path.c_str(), why.c_str());
        return false;
    }
    out.west = x0;
    out.north = y0;
    out.east = x0 + dx * (double)w;
    out.south = y0 - dy * (double)h;
    return true;
}

bool read_osm_bounds(const std::string &path, Bbox &out) {
    FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    std::string text;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0) text.append(buf, n);
    std::fclose(fp);
    std::string why;
    if (text.empty()) {
        why = "is empty";
    } else {
        ow::JValue root;
        ow::JParser parser(text);
        if (!parser.parse(root)) {
            why = "is cut short or not valid JSON";
        } else if (root.type != ow::JValue::Obj) {
            why = "is not an Overpass JSON object";
        } else {
            const ow::JValue *els = root.get("elements");
            if (!els || els->type != ow::JValue::Arr) why = "has no elements array";
        }
    }
    if (!why.empty()) {
        std::fprintf(stderr, "[map] OSM cache %s %s; skipped\n", path.c_str(), why.c_str());
        return false;
    }
    double min_lat = 1e30, max_lat = -1e30, min_lon = 1e30, max_lon = -1e30;
    auto scan = [&](const char *key, double &mn, double &mx) {
        size_t klen = std::strlen(key);
        size_t pos = 0;
        while ((pos = text.find(key, pos)) != std::string::npos) {
            size_t p = pos + klen;
            while (p < text.size() && (text[p] == ' ' || text[p] == '\t' || text[p] == '\n' || text[p] == '\r')) ++p;
            if (p >= text.size() || text[p] != ':') { pos = p; continue; }
            ++p;
            while (p < text.size() && (text[p] == ' ' || text[p] == '\t' || text[p] == '\n' || text[p] == '\r')) ++p;
            char *end = nullptr;
            double v = std::strtod(text.c_str() + p, &end);
            if (end && end != text.c_str() + p && std::isfinite(v)) {
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            pos = (size_t)(end - text.c_str());
            if (pos <= p) pos = p;
        }
    };
    scan("\"lat\"", min_lat, max_lat);
    scan("\"lon\"", min_lon, max_lon);
    if (!(min_lat <= max_lat) || !(min_lon <= max_lon)) return false;
    out.south = min_lat;
    out.north = max_lat;
    out.west = min_lon;
    out.east = max_lon;
    return true;
}

// ---------------------------------------------------------------- part merge

// Skip one JSON value starting at i; returns the index just after it.
static size_t skip_json_value(const std::string &s, size_t i, size_t n) {
    if (i >= n) return n;
    char c = s[i];
    if (c == '"') {
        ++i;
        while (i < n) {
            if (s[i] == '\\') { i += 2; continue; }
            if (s[i] == '"') return i + 1;
            ++i;
        }
        return n;
    }
    if (c == '{' || c == '[') {
        int depth = 0;
        while (i < n) {
            char d = s[i];
            if (d == '"') { i = skip_json_value(s, i, n); continue; }
            if (d == '{' || d == '[') ++depth;
            else if (d == '}' || d == ']') {
                --depth;
                if (depth <= 0) return i + 1;
            }
            ++i;
        }
        return n;
    }
    while (i < n && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\n' && s[i] != '\r' &&
           s[i] != '\t')
        ++i;
    return i;
}

// "type:id" of one element object slice s[a..b).
static std::string json_elem_key(const std::string &s, size_t a, size_t b) {
    std::string type;
    long long id = -1;
    size_t i = a + 1;
    while (i < b) {
        while (i < b && (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
        if (i >= b || s[i] != '"') break;
        size_t ks = i + 1;
        size_t ke = skip_json_value(s, i, b);
        if (ke <= ks) break;
        std::string k = s.substr(ks, ke - 1 - ks);
        i = ke;
        while (i < b && (s[i] == ' ' || s[i] == ':' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
        if (i >= b) break;
        if (s[i] == '"') {
            size_t vs = i + 1;
            size_t ve = skip_json_value(s, i, b);
            if (k == "type") type = s.substr(vs, ve - 1 - vs);
            i = ve;
        } else {
            size_t vs = i;
            size_t ve = skip_json_value(s, i, b);
            if (k == "id") id = std::strtoll(s.c_str() + vs, nullptr, 10);
            i = ve;
        }
    }
    return type + ":" + std::to_string(id);
}

bool merge_osm_parts(const std::vector<std::string> &paths, const std::string &out_path, std::string &error) {
    error.clear();
    if (paths.empty()) {
        error = "no parts";
        return false;
    }
    const std::string tmp_path = out_path + ".part";
    FILE *out = std::fopen(tmp_path.c_str(), "wb");
    if (!out) {
        error = "cannot write " + out_path;
        return false;
    }
    auto fail = [&](const std::string &why) {
        if (out) std::fclose(out);
        out = nullptr;
        std::remove(tmp_path.c_str());
        error = why;
        return false;
    };
    std::fputs("{\"version\":0.6,\"generator\":\"open-world-train-sim\",\"elements\":[", out);
    std::unordered_set<std::string> seen;
    size_t kept = 0;
    for (const std::string &path : paths) {
        FILE *fp = std::fopen(path.c_str(), "rb");
        if (!fp) return fail("cannot read " + path);
        std::string s;
        char buf[65536];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof(buf), fp)) > 0) s.append(buf, got);
        const bool read_err = std::ferror(fp) != 0;
        std::fclose(fp);
        if (read_err) return fail("cannot read " + path);
        size_t first = 0;
        while (first < s.size() && (s[first] == ' ' || s[first] == '\n' || s[first] == '\r' || s[first] == '\t')) ++first;
        size_t last = s.size();
        while (last > first && (s[last - 1] == ' ' || s[last - 1] == '\n' || s[last - 1] == '\r' || s[last - 1] == '\t')) --last;
        if (first >= last) return fail("map part is empty: " + path);
        if (s[first] != '{' || s[last - 1] != '}') return fail("map part is cut short or not JSON: " + path);
        // Top-level "elements" key (previous non-space character is '{' or ',').
        size_t pos = std::string::npos;
        for (size_t q = 0; (q = s.find("\"elements\"", q)) != std::string::npos; q += 10) {
            size_t back = q;
            while (back > first && (s[back - 1] == ' ' || s[back - 1] == '\n' || s[back - 1] == '\r' || s[back - 1] == '\t'))
                --back;
            if (back > first && (s[back - 1] == '{' || s[back - 1] == ',')) {
                pos = q;
                break;
            }
        }
        if (pos == std::string::npos) return fail("no elements in " + path);
        size_t i = pos + 10;
        while (i < last && s[i] != '[') ++i;
        if (i >= last) return fail("bad elements in " + path);
        ++i;
        bool array_closed = false;
        for (;;) {
            while (i < last && (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
            if (i >= last) break;
            if (s[i] == ']') {
                array_closed = true;
                break;
            }
            size_t start = i;
            size_t end = skip_json_value(s, i, last);
            if (end <= start) return fail("cut-short element in " + path);
            if (s[start] == '{') {
                if (end > last || s[end - 1] != '}') return fail("cut-short element in " + path);
                std::string key = json_elem_key(s, start, end);
                if (seen.insert(key).second) {
                    if (kept) std::fputc(',', out);
                    std::fwrite(s.data() + start, 1, end - start, out);
                    ++kept;
                }
            }
            i = end;
        }
        if (!array_closed) return fail("cut-short elements array in " + path);
    }
    std::fputs("]}", out);
    if (std::fclose(out) != 0) {
        out = nullptr;
        std::remove(tmp_path.c_str());
        error = "cannot write " + out_path;
        return false;
    }
    out = nullptr;
    if (std::rename(tmp_path.c_str(), out_path.c_str()) != 0) {
        std::remove(tmp_path.c_str());
        error = "cannot write " + out_path;
        return false;
    }
    return true;
}

} // namespace owm
