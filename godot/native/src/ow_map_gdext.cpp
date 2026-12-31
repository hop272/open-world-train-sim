// OWMap: GDExtension wrapper around the Open World map core.
#include "ow_map.hpp"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace godot;

namespace {

void put_u32(std::vector<uint8_t> &b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back((uint8_t)((v >> (8 * i)) & 0xff));
}
void put_u64(std::vector<uint8_t> &b, uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back((uint8_t)((v >> (8 * i)) & 0xff));
}
void put_double(std::vector<uint8_t> &b, double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    put_u64(b, u);
}
void put_str(std::vector<uint8_t> &b, const std::string &s) {
    put_u32(b, (uint32_t)s.size());
    b.insert(b.end(), s.begin(), s.end());
}
struct Reader {
    const uint8_t *p;
    size_t n, i = 0;
    bool ok = true;
    bool need(size_t k) { if (i + k > n) { ok = false; return false; } return true; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v = 0; for (int k = 0; k < 4; ++k) v |= (uint32_t)p[i + k] << (8 * k); i += 4; return v; }
    uint64_t u64() { if (!need(8)) return 0; uint64_t v = 0; for (int k = 0; k < 8; ++k) v |= (uint64_t)p[i + k] << (8 * k); i += 8; return v; }
    double dbl() { uint64_t u = u64(); double v; std::memcpy(&v, &u, 8); return v; }
    std::string str() { uint32_t k = u32(); if (!need(k)) return ""; std::string s((const char *)p + i, k); i += k; return s; }
};

struct PaintJob {
    owm::PaintInput in;
    std::shared_ptr<owm::Basemap> base;
    int gen = 0;
};

struct PlanJob {
    owm::RailData rail;
    owm::LatLon start, end;
    std::string start_name, end_name;
    int gen = 0;
};

} // namespace

class OWMap : public RefCounted {
    GDCLASS(OWMap, RefCounted)

public:
    OWMap() {
        paint_thread_ = std::thread([this] { paint_loop(); });
        plan_thread_ = std::thread([this] { plan_loop(); });
    }
    ~OWMap() override {
        {
            std::lock_guard<std::mutex> lk(paint_mu_);
            paint_stop_ = true;
        }
        paint_cv_.notify_all();
        if (paint_thread_.joinable()) paint_thread_.join();
        {
            std::lock_guard<std::mutex> lk(plan_mu_);
            plan_stop_ = true;
        }
        plan_cv_.notify_all();
        if (plan_thread_.joinable()) plan_thread_.join();
    }

    bool load_basemap(const PackedByteArray &bytes) {
        auto b = std::make_shared<owm::Basemap>();
        std::string err;
        bool ok = b->parse((const uint8_t *)bytes.ptr(), (size_t)bytes.size(), err);
        if (!ok) {
            set_error(err);
            return false;
        }
        base_ = b;
        set_error("");
        return true;
    }

    int add_rail_json(const String &text, double south, double west, double north, double east) {
        owm::Bbox box;
        box.south = std::min(south, north);
        box.north = std::max(south, north);
        box.west = std::min(west, east);
        box.east = std::max(west, east);
        owm::RailData tmp;
        std::string err;
        CharString utf8 = text.utf8();
        if (!owm::parse_overpass_rail(std::string(utf8.get_data(), (size_t)utf8.length()), box, tmp, err)) {
            set_error(err);
            return -1;
        }
        int n = (int)tmp.ways.size();
        {
            std::lock_guard<std::mutex> lk(data_mu_);
            rail_.merge(std::move(tmp));
        }
        set_error("");
        return n;
    }

    PackedByteArray export_rail_cache() const {
        std::lock_guard<std::mutex> lk(data_mu_);
        std::vector<uint8_t> b;
        const char magic[5] = {'O','W','M','C','2'};
        b.insert(b.end(), magic, magic + 5);
        put_u32(b, (uint32_t)rail_.ways.size());
        put_u32(b, (uint32_t)rail_.stations.size());
        put_u32(b, (uint32_t)rail_.places.size());
        put_u32(b, (uint32_t)rail_.boxes.size());
        for (const owm::RailWay &w : rail_.ways) {
            const owm::RailTags &t = w.tags;
            put_str(b, t.railway); put_str(b, t.name);
            put_u32(b, (t.has_gauge ? 1u : 0u) | (t.gauge_odd ? 2u : 0u) | (t.has_tracks ? 4u : 0u) | (t.has_maxspeed ? 8u : 0u) | (t.bridge ? 16u : 0u) | (t.tunnel ? 32u : 0u));
            put_double(b, t.gauge_mm); put_double(b, t.maxspeed_kmh);
            put_u32(b, (uint32_t)t.tracks); put_u32(b, (uint32_t)t.layer); put_u64(b, (uint64_t)t.way_id);
            put_str(b, t.electrified); put_str(b, t.usage); put_str(b, t.service);
            put_u32(b, (uint32_t)w.points.size());
            for (const owm::LatLon &p : w.points) { put_double(b, p.lat); put_double(b, p.lon); }
        }
        for (const owm::Station &st : rail_.stations) {
            put_str(b, st.name); put_str(b, st.kind); put_double(b, st.pos.lat); put_double(b, st.pos.lon);
        }
        for (const owm::Place &pl : rail_.places) {
            put_str(b, pl.name); put_double(b, pl.pos.lat); put_double(b, pl.pos.lon); put_u32(b, (uint32_t)pl.rank);
        }
        for (const owm::Bbox &bx : rail_.boxes) {
            put_double(b, bx.south); put_double(b, bx.west); put_double(b, bx.north); put_double(b, bx.east);
        }
        PackedByteArray out;
        out.resize((int64_t)b.size());
        if (!b.empty()) std::memcpy(out.ptrw(), b.data(), b.size());
        return out;
    }

    int import_rail_cache(const PackedByteArray &bytes) {
        const uint8_t *d = (const uint8_t *)bytes.ptr();
        size_t n = (size_t)bytes.size();
        if (n < 5 || std::memcmp(d, "OWMC2", 5) != 0) { set_error("bad map cache magic"); return -1; }
        Reader r{d, n, 5, true};
        uint32_t nw = r.u32(), ns = r.u32(), np = r.u32(), nb = r.u32();
        if (!r.ok || nw > 5000000u || ns > 5000000u || np > 5000000u || nb > 5000000u) { set_error("bad map cache header"); return -1; }
        owm::RailData data;
        data.ways.reserve(nw); data.stations.reserve(ns); data.places.reserve(np); data.boxes.reserve(nb);
        for (uint32_t k = 0; k < nw && r.ok; ++k) {
            owm::RailWay w;
            owm::RailTags &t = w.tags;
            t.railway = r.str(); t.name = r.str();
            uint32_t fl = r.u32();
            t.has_gauge = (fl & 1u) != 0; t.gauge_odd = (fl & 2u) != 0; t.has_tracks = (fl & 4u) != 0;
            t.has_maxspeed = (fl & 8u) != 0; t.bridge = (fl & 16u) != 0; t.tunnel = (fl & 32u) != 0;
            t.gauge_mm = r.dbl(); t.maxspeed_kmh = r.dbl();
            t.tracks = (int)r.u32(); t.layer = (int)r.u32(); t.way_id = (long long)r.u64();
            t.electrified = r.str(); t.usage = r.str(); t.service = r.str();
            uint32_t np2 = r.u32();
            if (!r.ok || np2 > 100000u) { r.ok = false; break; }
            w.points.resize(np2);
            for (uint32_t j = 0; j < np2 && r.ok; ++j) { w.points[j].lat = r.dbl(); w.points[j].lon = r.dbl(); }
            data.ways.push_back(std::move(w));
        }
        for (uint32_t k = 0; k < ns && r.ok; ++k) {
            owm::Station st; st.name = r.str(); st.kind = r.str(); st.pos.lat = r.dbl(); st.pos.lon = r.dbl();
            data.stations.push_back(std::move(st));
        }
        for (uint32_t k = 0; k < np && r.ok; ++k) {
            owm::Place pl; pl.name = r.str(); pl.pos.lat = r.dbl(); pl.pos.lon = r.dbl(); pl.rank = (int)r.u32();
            data.places.push_back(std::move(pl));
        }
        for (uint32_t k = 0; k < nb && r.ok; ++k) {
            owm::Bbox bx; bx.south = r.dbl(); bx.west = r.dbl(); bx.north = r.dbl(); bx.east = r.dbl();
            data.boxes.push_back(bx);
        }
        if (!r.ok) { set_error("truncated map cache"); return -1; }
        int ways = (int)data.ways.size();
        {
            std::lock_guard<std::mutex> lk(data_mu_);
            rail_ = std::move(data);
            index_.built = false;
        }
        set_error("");
        return ways;
    }

    Array rail_boxes() const {
        Array arr;
        std::lock_guard<std::mutex> lk(data_mu_);
        for (const owm::Bbox &bx : rail_.boxes) {
            Dictionary d;
            d["south"] = bx.south; d["west"] = bx.west; d["north"] = bx.north; d["east"] = bx.east;
            arr.append(d);
        }
        return arr;
    }

    Array station_list() const {
        Array arr;
        std::lock_guard<std::mutex> lk(data_mu_);
        for (const owm::Station &st : rail_.stations) {
            Dictionary d;
            d["name"] = String::utf8(st.name.c_str());
            d["kind"] = String::utf8(st.kind.c_str());
            d["lat"] = st.pos.lat; d["lon"] = st.pos.lon;
            arr.append(d);
        }
        return arr;
    }

    Array search_stations(const String &query, int max_results) const {
        std::string q;
        {
            CharString cs = query.utf8();
            q.assign(cs.get_data(), (size_t)cs.length());
        }
        for (char &c : q) c = (char)std::tolower((unsigned char)c);
        // Trim spaces.
        size_t a = 0, b = q.size();
        while (a < b && std::isspace((unsigned char)q[a])) ++a;
        while (b > a && std::isspace((unsigned char)q[b - 1])) --b;
        q = q.substr(a, b - a);
        struct Hit { const owm::Station *s; int rank; double len; };
        std::vector<Hit> hits;
        {
            std::lock_guard<std::mutex> lk(data_mu_);
            for (const owm::Station &st : rail_.stations) {
                if (st.name.empty()) continue;
                std::string nm = st.name;
                for (char &c : nm) c = (char)std::tolower((unsigned char)c);
                size_t pos = q.empty() ? 0 : nm.find(q);
                if (pos == std::string::npos) continue;
                int rank = pos == 0 ? 0 : (nm.find(" " + q) != std::string::npos ? 1 : 2);
                hits.push_back({&st, rank, (double)st.name.size()});
            }
        }
        std::sort(hits.begin(), hits.end(), [](const Hit &x, const Hit &y) {
            if (x.rank != y.rank) return x.rank < y.rank;
            if (x.len != y.len) return x.len < y.len;
            return x.s->name < y.s->name;
        });
        Array arr;
        int limit = max_results <= 0 ? 25 : max_results;
        for (int i = 0; i < (int)hits.size() && i < limit; ++i) {
            Dictionary d;
            d["name"] = String::utf8(hits[i].s->name.c_str());
            d["kind"] = String::utf8(hits[i].s->kind.empty() ? "station" : hits[i].s->kind.c_str());
            d["lat"] = hits[i].s->pos.lat; d["lon"] = hits[i].s->pos.lon;
            d["rank"] = hits[i].rank;
            arr.append(d);
        }
        return arr;
    }

    String last_error() const {
        std::lock_guard<std::mutex> lk(err_mu_);
        return String::utf8(error_.c_str());
    }

    Dictionary rail_counts() const {
        std::lock_guard<std::mutex> lk(data_mu_);
        Dictionary d;
        d["ways"] = (int)rail_.ways.size();
        d["stations"] = (int)rail_.stations.size();
        d["places"] = (int)rail_.places.size();
        d["boxes"] = (int)rail_.boxes.size();
        return d;
    }

    void clear_rail() {
        std::lock_guard<std::mutex> lk(data_mu_);
        rail_ = owm::RailData();
        index_.built = false;
    }

    int paint_submit(double cx, double cy, double zoom, const PackedFloat64Array &start,
                     const PackedFloat64Array &end, const PackedFloat64Array &marker,
                     const PackedFloat64Array &route, const PackedStringArray &route_stations) {
        auto job = std::make_shared<PaintJob>();
        job->in.center_x = cx;
        job->in.center_y = cy;
        job->in.zoom = zoom;
        job->base = base_;
        double span = owm::zoom_to_span(zoom);
        double aspect = (double)owm::MAP_H / (double)owm::MAP_W;
        double x0 = cx - span * 0.5, x1 = cx + span * 0.5;
        double y0 = cy - span * aspect * 0.5, y1 = cy + span * aspect * 0.5;
        double wlon, nlat, elon, slat;
        owm::merc_to_lonlat(x0, y0, wlon, nlat);
        owm::merc_to_lonlat(x1, y1, elon, slat);
        double margin = std::max(std::fabs(nlat - slat) * 0.03, 0.01);
        double west = wlon - margin, east = elon + margin, south = slat - margin, north = nlat + margin;
        {
            std::lock_guard<std::mutex> lk(data_mu_);
            for (const owm::RailWay &w : rail_.ways) {
                if (!w.tags.is_live()) continue;
                double mn_lon = 1e30, mx_lon = -1e30, mn_lat = 1e30, mx_lat = -1e30;
                for (const owm::LatLon &p : w.points) {
                    mn_lon = std::min(mn_lon, p.lon); mx_lon = std::max(mx_lon, p.lon);
                    mn_lat = std::min(mn_lat, p.lat); mx_lat = std::max(mx_lat, p.lat);
                }
                if (mx_lon < west || mn_lon > east || mx_lat < south || mn_lat > north) continue;
                job->in.ways.push_back(w);
            }
            for (const owm::Station &s : rail_.stations)
                if (s.pos.lon >= west && s.pos.lon <= east && s.pos.lat >= south && s.pos.lat <= north)
                    job->in.stations.push_back(s);
            for (const owm::Place &p : rail_.places)
                if (p.pos.lon >= west && p.pos.lon <= east && p.pos.lat >= south && p.pos.lat <= north)
                    job->in.places.push_back(p);
        }
        if (start.size() >= 2) { job->in.has_start = true; job->in.start.lat = start[0]; job->in.start.lon = start[1]; }
        if (end.size() >= 2) { job->in.has_end = true; job->in.end.lat = end[0]; job->in.end.lon = end[1]; }
        if (marker.size() >= 2) { job->in.has_marker = true; job->in.marker.lat = marker[0]; job->in.marker.lon = marker[1]; }
        for (int64_t i = 0; i + 1 < route.size(); i += 2) {
            owm::LatLon p;
            p.lat = route[i];
            p.lon = route[i + 1];
            job->in.route.push_back(p);
        }
        for (int i = 0; i < route_stations.size(); ++i) {
            CharString cs = route_stations[i].utf8();
            job->in.route_stations.emplace_back(cs.get_data(), (size_t)cs.length());
        }
        int gen;
        {
            std::lock_guard<std::mutex> lk(paint_mu_);
            gen = ++paint_gen_;
            job->gen = gen;
            paint_pending_ = job;
            paint_has_pending_ = true;
        }
        paint_cv_.notify_one();
        return gen;
    }

    Dictionary paint_poll() {
        Dictionary d;
        std::vector<uint8_t> data;
        int gen = 0;
        {
            std::lock_guard<std::mutex> lk(paint_mu_);
            if (!paint_has_result_) return d;
            paint_has_result_ = false;
            gen = paint_done_gen_;
            data = std::move(paint_result_);
            paint_result_.clear();
        }
        PackedByteArray arr;
        arr.resize((int64_t)data.size());
        if (!data.empty()) std::memcpy(arr.ptrw(), data.data(), data.size());
        d["gen"] = gen;
        d["width"] = owm::MAP_W;
        d["height"] = owm::MAP_H;
        d["data"] = arr;
        return d;
    }

    int plan_submit(double start_lat, double start_lon, double end_lat, double end_lon, const String &start_name,
                    const String &end_name) {
        auto job = std::make_shared<PlanJob>();
        {
            std::lock_guard<std::mutex> lk(data_mu_);
            job->rail = rail_;
        }
        job->start.lat = start_lat;
        job->start.lon = start_lon;
        job->end.lat = end_lat;
        job->end.lon = end_lon;
        CharString sn = start_name.utf8(), en = end_name.utf8();
        job->start_name = sn.get_data();
        job->end_name = en.get_data();
        int gen;
        {
            std::lock_guard<std::mutex> lk(plan_mu_);
            gen = ++plan_gen_;
            job->gen = gen;
            plan_pending_ = job;
            plan_has_pending_ = true;
        }
        plan_cv_.notify_one();
        return gen;
    }

    Dictionary plan_poll() {
        Dictionary d;
        std::lock_guard<std::mutex> lk(plan_mu_);
        if (!plan_has_result_) return d;
        plan_has_result_ = false;
        d["gen"] = plan_done_gen_;
        d["done"] = true;
        d["ok"] = plan_ok_;
        d["error"] = String::utf8(plan_error_.c_str());
        d["message"] = String::utf8(plan_message_.c_str());
        if (!plan_ok_) return d;
        const owm::RoutePlan &p = plan_result_;
        Dictionary pd;
        pd["start_lat"] = p.start.lat;
        pd["start_lon"] = p.start.lon;
        pd["end_lat"] = p.end.lat;
        pd["end_lon"] = p.end.lon;
        PackedFloat64Array pts;
        pts.resize((int64_t)p.points.size() * 2);
        for (size_t i = 0; i < p.points.size(); ++i) {
            pts.set((int64_t)i * 2, p.points[i].lat);
            pts.set((int64_t)i * 2 + 1, p.points[i].lon);
        }
        pd["points"] = pts;
        pd["length_m"] = p.length_m;
        pd["route_length_m"] = p.route_length_m;
        pd["overrun_m"] = p.overrun_m;
        pd["route_end_lat"] = p.points.empty() ? p.end.lat : p.points.back().lat;
        pd["route_end_lon"] = p.points.empty() ? p.end.lon : p.points.back().lon;
        Array stations;
        for (const std::string &s : p.stations) stations.append(String::utf8(s.c_str()));
        pd["stations"] = stations;
        pd["start_snap_m"] = p.start_snap_m;
        pd["end_snap_m"] = p.end_snap_m;
        pd["electrified"] = p.electrified;
        pd["electrified_fraction"] = p.electrified_fraction;
        pd["gauge_assumed"] = p.gauge_assumed;
        pd["has_maxspeed"] = p.has_maxspeed;
        pd["maxspeed_kmh"] = p.maxspeed_kmh;
        pd["tracks_max"] = p.tracks_max;
        Array warnings;
        for (const std::string &w : p.warnings) warnings.append(String::utf8(w.c_str()));
        pd["warnings"] = warnings;
        pd["way_count"] = p.way_count;
        pd["can_drive"] = p.can_drive();
        d["plan"] = pd;
        return d;
    }

    Dictionary snap_point(double lat, double lon) {
        Dictionary d;
        owm::LatLon p{lat, lon};
        std::lock_guard<std::mutex> lk(data_mu_);
        if (!index_.matches(rail_)) index_.rebuild(rail_);
        owm::LatLon pos;
        std::string name;
        double dist = 0;
        if (index_.nearest_station(rail_, p, owm::PREVIEW_SNAP_STATION_M, pos, name, dist)) {
            d["found"] = true;
            d["lat"] = pos.lat;
            d["lon"] = pos.lon;
            d["name"] = String::utf8(name.c_str());
            d["kind"] = "station";
            d["snap_m"] = dist;
            return d;
        }
        if (index_.nearest_track(rail_, p, owm::PREVIEW_SNAP_RAIL_M, pos, dist)) {
            d["found"] = true;
            d["lat"] = pos.lat;
            d["lon"] = pos.lon;
            d["name"] = "";
            d["kind"] = "track";
            d["snap_m"] = dist;
            return d;
        }
        d["found"] = false;
        d["lat"] = lat;
        d["lon"] = lon;
        d["name"] = "";
        d["kind"] = "";
        d["snap_m"] = -1.0;
        return d;
    }

    Dictionary parse_nominatim(const String &text) {
        Dictionary d;
        std::string err;
        CharString utf8 = text.utf8();
        std::vector<owm::SearchResult> results;
        bool ok = owm::parse_nominatim(std::string(utf8.get_data(), (size_t)utf8.length()), results, err);
        d["ok"] = ok;
        d["error"] = String::utf8(err.c_str());
        Array arr;
        for (const owm::SearchResult &r : results) {
            Dictionary o;
            o["name"] = String::utf8(r.name.c_str());
            o["display_name"] = String::utf8(r.display_name.c_str());
            o["kind"] = String::utf8(r.kind.c_str());
            o["lat"] = r.pos.lat;
            o["lon"] = r.pos.lon;
            o["distance_m"] = r.distance_m;
            arr.append(o);
        }
        d["results"] = arr;
        return d;
    }

    bool decode_dem(const PackedByteArray &tif, const String &out_path) {
        std::string err;
        CharString cs = out_path.utf8();
        bool ok = owm::decode_dem((const uint8_t *)tif.ptr(), (size_t)tif.size(), std::string(cs.get_data()), err);
        if (!ok) set_error(err);
        else set_error("");
        return ok;
    }

    Dictionary osm_bounds(const String &path) {
        Dictionary d;
        owm::Bbox b;
        CharString cs = path.utf8();
        if (owm::read_osm_bounds(cs.get_data(), b)) {
            d["ok"] = true;
            d["south"] = b.south; d["west"] = b.west; d["north"] = b.north; d["east"] = b.east;
        } else {
            d["ok"] = false;
        }
        return d;
    }

    Dictionary owdem_bounds(const String &path) {
        Dictionary d;
        owm::Bbox b;
        CharString cs = path.utf8();
        if (owm::read_owdem_bounds(cs.get_data(), b)) {
            d["ok"] = true;
            d["south"] = b.south; d["west"] = b.west; d["north"] = b.north; d["east"] = b.east;
        } else {
            d["ok"] = false;
        }
        return d;
    }

    String rail_query(double south, double west, double north, double east) {
        owm::Bbox b;
        b.south = std::min(south, north); b.north = std::max(south, north);
        b.west = std::min(west, east); b.east = std::max(west, east);
        return String::utf8(owm::rail_query(b).c_str());
    }
    String corridor_query(double south, double west, double north, double east) {
        owm::Bbox b;
        b.south = std::min(south, north); b.north = std::max(south, north);
        b.west = std::min(west, east); b.east = std::max(west, east);
        return String::utf8(owm::corridor_query(b).c_str());
    }
    bool merge_osm_parts(const PackedStringArray &paths, const String &out_path) {
        std::vector<std::string> ps;
        ps.reserve((size_t)paths.size());
        for (int i = 0; i < paths.size(); ++i) {
            CharString cs = paths[i].utf8();
            ps.emplace_back(cs.get_data(), (size_t)cs.length());
        }
        CharString op = out_path.utf8();
        std::string err;
        bool ok = owm::merge_osm_parts(ps, std::string(op.get_data(), (size_t)op.length()), err);
        set_error(ok ? "" : err);
        return ok;
    }

    String nominatim_url(const String &query) {
        CharString cs = query.utf8();
        return String::utf8(owm::nominatim_url(cs.get_data()).c_str());
    }
    String plain_map_error(const String &error) {
        CharString cs = error.utf8();
        return String::utf8(owm::plain_map_error(cs.get_data()).c_str());
    }
    String url_encode(const String &text) {
        CharString cs = text.utf8();
        return String::utf8(owm::url_encode(cs.get_data()).c_str());
    }
    String dem_tile_name(double lat, double lon) {
        int north = (int)std::floor(lat);
        int west = (int)std::floor(lon);
        char ns = north >= 0 ? 'N' : 'S';
        char ew = west >= 0 ? 'E' : 'W';
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Copernicus_DSM_COG_10_%c%02d_00_%c%03d_00_DEM", ns, std::abs(north), ew,
                      std::abs(west));
        return String(buf);
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("load_basemap", "bytes"), &OWMap::load_basemap);
        ClassDB::bind_method(D_METHOD("add_rail_json", "text", "south", "west", "north", "east"), &OWMap::add_rail_json);
        ClassDB::bind_method(D_METHOD("export_rail_cache"), &OWMap::export_rail_cache);
        ClassDB::bind_method(D_METHOD("import_rail_cache", "bytes"), &OWMap::import_rail_cache);
        ClassDB::bind_method(D_METHOD("rail_boxes"), &OWMap::rail_boxes);
        ClassDB::bind_method(D_METHOD("station_list"), &OWMap::station_list);
        ClassDB::bind_method(D_METHOD("search_stations", "query", "max_results"), &OWMap::search_stations, DEFVAL(25));
        ClassDB::bind_method(D_METHOD("clear_rail"), &OWMap::clear_rail);
        ClassDB::bind_method(D_METHOD("last_error"), &OWMap::last_error);
        ClassDB::bind_method(D_METHOD("rail_counts"), &OWMap::rail_counts);
        ClassDB::bind_method(D_METHOD("paint_submit", "cx", "cy", "zoom", "start", "end", "marker", "route", "route_stations"),
                             &OWMap::paint_submit);
        ClassDB::bind_method(D_METHOD("paint_poll"), &OWMap::paint_poll);
        ClassDB::bind_method(D_METHOD("plan_submit", "start_lat", "start_lon", "end_lat", "end_lon", "start_name", "end_name"),
                             &OWMap::plan_submit);
        ClassDB::bind_method(D_METHOD("plan_poll"), &OWMap::plan_poll);
        ClassDB::bind_method(D_METHOD("snap_point", "lat", "lon"), &OWMap::snap_point);
        ClassDB::bind_method(D_METHOD("parse_nominatim", "text"), &OWMap::parse_nominatim);
        ClassDB::bind_method(D_METHOD("decode_dem", "tif", "out_path"), &OWMap::decode_dem);
        ClassDB::bind_method(D_METHOD("osm_bounds", "path"), &OWMap::osm_bounds);
        ClassDB::bind_method(D_METHOD("owdem_bounds", "path"), &OWMap::owdem_bounds);
        ClassDB::bind_method(D_METHOD("rail_query", "south", "west", "north", "east"), &OWMap::rail_query);
        ClassDB::bind_method(D_METHOD("corridor_query", "south", "west", "north", "east"), &OWMap::corridor_query);
        ClassDB::bind_method(D_METHOD("merge_osm_parts", "paths", "out_path"), &OWMap::merge_osm_parts);
        ClassDB::bind_method(D_METHOD("nominatim_url", "query"), &OWMap::nominatim_url);
        ClassDB::bind_method(D_METHOD("plain_map_error", "error"), &OWMap::plain_map_error);
        ClassDB::bind_method(D_METHOD("url_encode", "text"), &OWMap::url_encode);
        ClassDB::bind_method(D_METHOD("dem_tile_name", "lat", "lon"), &OWMap::dem_tile_name);
    }

private:
    void set_error(const std::string &e) {
        std::lock_guard<std::mutex> lk(err_mu_);
        error_ = e;
    }

    void paint_loop() {
        for (;;) {
            std::shared_ptr<PaintJob> job;
            {
                std::unique_lock<std::mutex> lk(paint_mu_);
                paint_cv_.wait(lk, [this] { return paint_stop_ || paint_has_pending_; });
                if (paint_stop_) return;
                job = paint_pending_;
                paint_pending_.reset();
                paint_has_pending_ = false;
            }
            std::vector<uint8_t> rgba;
            owm::PaintInput in = job->in;
            in.base = job->base.get();
            owm::paint_map(in, rgba);
            {
                std::lock_guard<std::mutex> lk(paint_mu_);
                if (paint_stop_) return;
                paint_result_ = std::move(rgba);
                paint_done_gen_ = job->gen;
                paint_has_result_ = true;
            }
        }
    }

    void plan_loop() {
        for (;;) {
            std::shared_ptr<PlanJob> job;
            {
                std::unique_lock<std::mutex> lk(plan_mu_);
                plan_cv_.wait(lk, [this] { return plan_stop_ || plan_has_pending_; });
                if (plan_stop_) return;
                job = plan_pending_;
                plan_pending_.reset();
                plan_has_pending_ = false;
            }
            owm::RoutePlan plan;
            owm::RouteError err;
            bool ok = owm::plan_route(job->rail, job->start, job->end, job->start_name, job->end_name, plan, err);
            std::string message;
            if (!ok) message = err.message(job->start_name, job->end_name);
            {
                std::lock_guard<std::mutex> lk(plan_mu_);
                if (plan_stop_) return;
                plan_ok_ = ok;
                plan_result_ = std::move(plan);
                plan_error_ = err.kind == owm::RouteError::None ? "" : message;
                plan_message_ = message;
                plan_done_gen_ = job->gen;
                plan_has_result_ = true;
            }
        }
    }

    mutable std::mutex data_mu_;
    owm::RailData rail_;
    owm::RailIndex index_;
    std::shared_ptr<owm::Basemap> base_;

    mutable std::mutex err_mu_;
    std::string error_;

    std::mutex paint_mu_;
    std::condition_variable paint_cv_;
    std::thread paint_thread_;
    bool paint_stop_ = false;
    bool paint_has_pending_ = false;
    std::shared_ptr<PaintJob> paint_pending_;
    bool paint_has_result_ = false;
    int paint_gen_ = 0;
    int paint_done_gen_ = 0;
    std::vector<uint8_t> paint_result_;

    std::mutex plan_mu_;
    std::condition_variable plan_cv_;
    std::thread plan_thread_;
    bool plan_stop_ = false;
    bool plan_has_pending_ = false;
    std::shared_ptr<PlanJob> plan_pending_;
    bool plan_has_result_ = false;
    int plan_gen_ = 0;
    int plan_done_gen_ = 0;
    bool plan_ok_ = false;
    owm::RoutePlan plan_result_;
    std::string plan_error_;
    std::string plan_message_;
};

void register_ow_map_class() { ClassDB::register_class<OWMap>(); }
