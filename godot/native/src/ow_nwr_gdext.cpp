// Godot binding for the Network Rail Track Model reader/planner (OWNwr).
#include "ow_nwr.hpp"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <memory>

using namespace godot;

namespace {

String S(const std::string& s) { return String::utf8(s.c_str()); }

Dictionary info_dict(const ownwr::Info& i) {
    Dictionary d;
    d["ok"] = i.ok;
    d["error"] = S(i.error);
    d["status"] = S(ownwr::Store::status_text(i));
    d["links"] = i.links;
    d["nodes"] = i.nodes;
    d["switches"] = i.switches;
    d["diamonds"] = i.diamonds;
    d["has_z"] = i.has_z;
    d["index_hit"] = i.index_hit;
    d["index_path"] = S(i.index_path);
    d["zip_path"] = S(i.zip_path);
    d["bng"] = i.bng;
    d["prj"] = S(i.prj);
    d["open_ms"] = i.last_open_ms;
    d["window_reads"] = i.window_reads;
    d["window_links"] = (int64_t)i.window_links;
    d["links_scanned"] = i.links_scanned;
    d["links_invalid"] = i.links_invalid;
    return d;
}

}  // namespace

class OWNwr : public RefCounted {
    GDCLASS(OWNwr, RefCounted)
public:
    OWNwr() = default;
    ~OWNwr() override = default;

    Dictionary open(const String &zip_path, const String &cache_dir) {
        CharString z = zip_path.utf8(), c = cache_dir.utf8();
        store_.open(z.get_data(), c.get_data());
        Dictionary d = info_dict(store_.info());
        return d;
    }

    Dictionary close() {
        store_.close();
        return info_dict(store_.info());
    }

    Dictionary info() const { return info_dict(store_.info()); }
    String status() const { return S(ownwr::Store::status_text(store_.info())); }
    bool ready() const { return store_.ready(); }

    // Test / proof helper: decode the links and nodes in a window and report counts.
    Dictionary window(double south, double west, double north, double east) {
        ownwr::Bbox b{south, west, north, east};
        std::vector<ownwr::Link> links = store_.links_in(b);
        std::vector<ownwr::Node> nodes = store_.nodes_in(b);
        Dictionary d;
        d["links"] = (int)links.size();
        d["nodes"] = (int)nodes.size();
        double zmin = 1e30, zmax = -1e30;
        int with_z = 0, switches = 0;
        for (auto &l : links) {
            if (!l.has_z) continue;
            with_z++;
            for (float z : l.z) { zmin = std::min(zmin, (double)z); zmax = std::max(zmax, (double)z); }
        }
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].valency == 0) {
                for (auto &l : links) {
                    if (ownwr::Store::haversine_m(nodes[i].pos, l.pts.front()) < 5.0 ||
                        ownwr::Store::haversine_m(nodes[i].pos, l.pts.back()) < 5.0) nodes[i].degree++;
                }
            }
            int deg = nodes[i].degree > 0 ? nodes[i].degree : nodes[i].valency;
            if (deg == 3) switches++;
        }
        d["links_with_z"] = with_z;
        d["z_min"] = with_z ? zmin : 0.0;
        d["z_max"] = with_z ? zmax : 0.0;
        d["switch_nodes"] = switches;
        d["window_reads"] = store_.info().window_reads;
        d["window_links_read"] = (int64_t)store_.info().window_links;
        return d;
    }

    Dictionary plan(double start_lat, double start_lon, double end_lat, double end_lon,
                    const String &start_name, const String &end_name) {
        ownwr::RoutePlan rp = store_.plan({start_lat, start_lon}, {end_lat, end_lon});
        Dictionary d;
        d["ok"] = rp.ok;
        d["error"] = S(rp.error);
        d["message"] = S(rp.error);
        if (!rp.ok) return d;
        Dictionary pd;
        const int trip_n = rp.trip_point_count > 0 && rp.trip_point_count <= (int)rp.points.size() ? rp.trip_point_count : (int)rp.points.size();
        pd["start_lat"] = rp.points.empty() ? start_lat : rp.points.front().lat;
        pd["start_lon"] = rp.points.empty() ? start_lon : rp.points.front().lon;
        pd["end_lat"] = rp.points.empty() ? end_lat : rp.points[(size_t)trip_n - 1].lat;
        pd["end_lon"] = rp.points.empty() ? end_lon : rp.points[(size_t)trip_n - 1].lon;
        pd["route_end_lat"] = rp.points.empty() ? end_lat : rp.points.back().lat;
        pd["route_end_lon"] = rp.points.empty() ? end_lon : rp.points.back().lon;
        PackedFloat64Array pts;
        pts.resize((int64_t)rp.points.size() * 2);
        for (size_t i = 0; i < rp.points.size(); ++i) {
            pts.set((int64_t)i * 2, rp.points[i].lat);
            pts.set((int64_t)i * 2 + 1, rp.points[i].lon);
        }
        pd["points"] = pts;
        pd["length_m"] = rp.length_m;
        pd["route_length_m"] = rp.route_length_m;
        pd["overrun_m"] = rp.overrun_m;
        Array stations;
        stations.append(start_name);
        stations.append(end_name);
        pd["stations"] = stations;
        pd["start_snap_m"] = rp.start_snap_m;
        pd["end_snap_m"] = rp.end_snap_m;
        pd["electrified"] = false;
        pd["electrified_fraction"] = 0.0;
        pd["gauge_assumed"] = false;
        pd["has_maxspeed"] = false;
        pd["maxspeed_kmh"] = 0.0;
        pd["tracks_max"] = 1;
        Array warnings;
        warnings.append("Route planned from NWR Track Model link geometry");
        pd["warnings"] = warnings;
        pd["way_count"] = rp.links_used;
        pd["can_drive"] = rp.can_drive;
        pd["source"] = "NWR";
        pd["links_used"] = rp.links_used;
        d["plan"] = pd;
        return d;
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("open", "zip_path", "cache_dir"), &OWNwr::open);
        ClassDB::bind_method(D_METHOD("close"), &OWNwr::close);
        ClassDB::bind_method(D_METHOD("info"), &OWNwr::info);
        ClassDB::bind_method(D_METHOD("status"), &OWNwr::status);
        ClassDB::bind_method(D_METHOD("ready"), &OWNwr::ready);
        ClassDB::bind_method(D_METHOD("window", "south", "west", "north", "east"), &OWNwr::window);
        ClassDB::bind_method(D_METHOD("plan", "start_lat", "start_lon", "end_lat", "end_lon", "start_name", "end_name"), &OWNwr::plan);
    }

private:
    ownwr::Store store_;
};

void register_ow_nwr_class() { ClassDB::register_class<OWNwr>(); }
