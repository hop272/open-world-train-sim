// GDExtension wrapper around the pure C++ Open World core.
#include "ow_core.hpp"
#include "ow_lineside.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/label3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <map>
#include <string>

using namespace godot;

namespace {

Ref<ArrayMesh> make_mesh(const ow::MeshBuf &b) {
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    if (b.idx.empty()) return mesh;
    PackedVector3Array verts;
    PackedVector3Array norms;
    PackedVector2Array uvs;
    PackedInt32Array idx;
    verts.resize((int64_t)(b.pos.size() / 3));
    norms.resize((int64_t)(b.nrm.size() / 3));
    uvs.resize((int64_t)(b.uv.size() / 2));
    idx.resize((int64_t)b.idx.size());
    Vector3 *vp = verts.ptrw();
    for (size_t i = 0; i + 2 < b.pos.size(); i += 3) vp[i / 3] = Vector3(b.pos[i], b.pos[i + 1], b.pos[i + 2]);
    Vector3 *np = norms.ptrw();
    for (size_t i = 0; i + 2 < b.nrm.size(); i += 3) np[i / 3] = Vector3(b.nrm[i], b.nrm[i + 1], b.nrm[i + 2]);
    Vector2 *up = uvs.ptrw();
    for (size_t i = 0; i + 1 < b.uv.size(); i += 2) up[i / 2] = Vector2(b.uv[i], b.uv[i + 1]);
    int32_t *ip = idx.ptrw();
    for (size_t i = 0; i < b.idx.size(); ++i) ip[i] = (int32_t)b.idx[i];
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = norms;
    arrays[Mesh::ARRAY_TEX_UV] = uvs;
    arrays[Mesh::ARRAY_INDEX] = idx;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

// Lineside meshes carry a flat vertex colour (road, deck, platform, ...).
Ref<ArrayMesh> make_col_mesh(const owx::MeshData &b) {
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    if (b.idx.empty()) return mesh;
    const int64_t n = (int64_t)(b.pos.size() / 3);
    PackedVector3Array verts;
    PackedVector3Array norms;
    PackedColorArray cols;
    PackedInt32Array idx;
    verts.resize(n);
    norms.resize(n);
    cols.resize(n);
    idx.resize((int64_t)b.idx.size());
    Vector3 *vp = verts.ptrw();
    Vector3 *np = norms.ptrw();
    Color *cp = cols.ptrw();
    for (int64_t i = 0; i < n; ++i) {
        vp[i] = Vector3(b.pos[i * 3], b.pos[i * 3 + 1], b.pos[i * 3 + 2]);
        float nx = i * 3 + 2 < (int64_t)b.nrm.size() ? b.nrm[i * 3] : 0.0f;
        float ny = i * 3 + 2 < (int64_t)b.nrm.size() ? b.nrm[i * 3 + 1] : 1.0f;
        float nz = i * 3 + 2 < (int64_t)b.nrm.size() ? b.nrm[i * 3 + 2] : 0.0f;
        np[i] = Vector3(nx, ny, nz);
        float r = i * 3 + 2 < (int64_t)b.col.size() ? b.col[i * 3] : 0.6f;
        float g = i * 3 + 2 < (int64_t)b.col.size() ? b.col[i * 3 + 1] : 0.6f;
        float bl = i * 3 + 2 < (int64_t)b.col.size() ? b.col[i * 3 + 2] : 0.6f;
        cp[i] = Color(r, g, bl, 1.0f);
    }
    int32_t *ip = idx.ptrw();
    for (size_t i = 0; i < b.idx.size(); ++i) ip[i] = (int32_t)b.idx[i];
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = norms;
    arrays[Mesh::ARRAY_COLOR] = cols;
    arrays[Mesh::ARRAY_INDEX] = idx;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

Ref<StandardMaterial3D> default_col_material(const std::string &name) {
    Ref<StandardMaterial3D> m;
    m.instantiate();
    m->set(StringName("vertex_color_use_as_albedo"), true);
    m->set_roughness(name == "road" || name == "ramp" ? 0.95f : 0.82f);
    m->set_metallic(0.0f);
    m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    m->set(StringName("albedo_color"), Color(1.25f, 1.25f, 1.25f));
    m->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
    return m;
}

} // namespace

class OWWorld : public Node3D {
    GDCLASS(OWWorld, Node3D)
public:
    OWWorld() = default;
    ~OWWorld() override { release_children(false); }

    void set_material(const String &name, const Ref<Material> &mat) { materials_[std::string(name.utf8().get_data())] = mat; }

    bool build(const String &cache_dir, const String &area, double lat, double lon, double heading_deg, const Dictionary &opts) {
        release_children(true);
        ow::WorldConfig cfg;
        cfg.cache_dir = cache_dir.utf8().get_data();
        cfg.area = area.utf8().get_data();
        cfg.start_lat = lat;
        cfg.start_lon = lon;
        cfg.heading_deg = heading_deg;
        read_opt(opts, "back", cfg.back);
        read_opt(opts, "ahead", cfg.ahead);
        read_opt(opts, "ground_half", cfg.ground_half);
        read_opt(opts, "track_half", cfg.track_half);
        read_opt(opts, "ground_cell", cfg.ground_cell);
        read_opt(opts, "ground_fine_cell", cfg.ground_fine_cell);
        read_opt(opts, "ground_fine_half", cfg.ground_fine_half);
        read_opt(opts, "join_radius", cfg.join_radius);
        read_opt(opts, "flat_half", cfg.flat_half);
        read_opt(opts, "side_slope", cfg.side_slope);
        read_opt(opts, "slope_width_cap", cfg.slope_width_cap);
        read_opt(opts, "underside_below", cfg.underside_below);
        if (!world_.load_and_build(cfg)) {
            error_ = String(world_.error.c_str());
            return false;
        }
        add_mesh("Ground", world_.ground, "ground");
        add_mesh("GroundShell", world_.ground_shell, "ground");
        add_mesh("Ballast", world_.ballast, "ballast");
        add_mesh("Sleepers", world_.sleepers, "sleeper");
        add_mesh("Rails", world_.rails, "rail");
        add_mesh("Steel", world_.steel, "steel");
        add_mesh("Buffers", world_.buffers, "buffer");
        // Lineside: level crossings and stations from the lineside builder.
        add_col_mesh("RoadApproaches", world_.road, "road");
        add_col_mesh("RoadRamps", world_.ramp, "ramp");
        add_col_mesh("CrossingDecks", world_.deck, "deck");
        add_col_mesh("Platforms", world_.platform, "platform");
        add_col_mesh("SafetyLines", world_.safety, "safety");
        add_col_mesh("StationBoards", world_.board, "board");
        add_col_mesh("Footbridges", world_.bridge, "bridge");
        add_col_mesh("Subways", world_.subway, "subway");
        // Scenery (godot/scenery): buildings, signals, vegetation, barriers, water,
        // roads and rail structures, all vertex coloured.
        add_col_mesh("SceneryBuildings", world_.s_building, "sc_building");
        add_col_mesh("ScenerySignals", world_.s_signal, "sc_signal");
        add_col_mesh("SceneryTrees", world_.s_tree, "sc_tree");
        add_col_mesh("SceneryBushes", world_.s_bush, "sc_bush");
        add_col_mesh("SceneryBarriers", world_.s_barrier, "sc_barrier");
        add_col_mesh("SceneryWater", world_.s_water, "sc_water");
        add_col_mesh("SceneryRoads", world_.s_road, "sc_road");
        add_col_mesh("SceneryStructures", world_.s_structure, "sc_structure");
        for (const owx::Board &b : world_.boards) add_board_label(b);
        built_ = true;
        return true;
    }

    String last_error() const { return error_; }
    bool is_built() const { return built_; }
    String lineside_note() const { return String(world_.lineside_note.c_str()); }

    // Scenery counts per source dataset (OSM tags seen, items placed, skipped).
    Dictionary scenery_info() const {
        Dictionary d;
        for (const auto &kv : world_.scenery_stats) d[String(kv.first.c_str())] = kv.second;
        d["scenery_tris"] = world_.scenery_tris;
        d["rail_bridges"] = world_.rail_bridges;
        d["rail_tunnels"] = world_.rail_tunnels;
        d["tunnel_portals"] = world_.tunnel_portals;
        d["building_tris"] = (int)world_.s_building.tri_count();
        d["signal_tris"] = (int)world_.s_signal.tri_count();
        d["tree_tris"] = (int)world_.s_tree.tri_count();
        d["bush_tris"] = (int)world_.s_bush.tri_count();
        d["barrier_tris"] = (int)world_.s_barrier.tri_count();
        d["water_tris"] = (int)world_.s_water.tri_count();
        d["scenery_road_tris"] = (int)world_.s_road.tri_count();
        d["structure_tris"] = (int)world_.s_structure.tri_count();
        Array sp;
        for (const owx::RailSpanInfo &s : world_.spans) {
            Dictionary o;
            o["kind"] = s.kind == 1 ? String("tunnel") : String("bridge");
            o["s0"] = s.s0;
            o["s1"] = s.s1;
            sp.append(o);
        }
        d["spans"] = sp;
        Array sg;
        for (const auto &p : world_.s_signal_marks) {
            Dictionary o;
            o["x"] = p[0]; o["y"] = p[1]; o["z"] = p[2];
            sg.append(o);
        }
        d["signal_marks"] = sg;
        Array bg;
        for (const auto &p : world_.s_building_marks) {
            Dictionary o;
            o["x"] = p[0]; o["y"] = p[1]; o["z"] = p[2];
            bg.append(o);
        }
        d["building_marks"] = bg;
        return d;
    }

    Dictionary lineside_info() const {
        Dictionary d;
        Array cr;
        for (const owx::CrossInfo &c : world_.cross_list) {
            Dictionary o;
            o["x"] = c.x; o["y"] = c.y; o["z"] = c.z;
            o["tracks"] = c.tracks;
            o["deck_len"] = c.deck_len; o["deck_w"] = c.deck_w;
            o["ramp_grade"] = c.ramp_grade; o["flush"] = c.flush;
            o["joined"] = c.joined; o["road"] = String(c.road.c_str());
            o["dx"] = c.dx; o["dz"] = c.dz;
            cr.append(o);
        }
        d["crossings"] = cr;
        Array st;
        for (const owx::StationInfo &s : world_.station_list) {
            Dictionary o;
            o["name"] = String::utf8(s.name.c_str());
            o["x"] = s.x; o["y"] = s.y; o["z"] = s.z;
            o["platforms"] = s.platforms;
            Array fb;
            for (const owx::StationInfo::P3 &p : s.footbridges) {
                Dictionary f;
                f["x"] = p.x; f["y"] = p.y; f["z"] = p.z;
                fb.append(f);
            }
            o["footbridges"] = fb;
            st.append(o);
        }
        d["stations"] = st;
        Array bd;
        for (const owx::Board &b : world_.boards) {
            Dictionary o;
            o["name"] = String::utf8(b.name.c_str());
            o["x"] = b.x; o["y"] = b.y; o["z"] = b.z;
            o["fx"] = b.fx; o["fy"] = b.fy; o["fz"] = b.fz;
            bd.append(o);
        }
        d["boards"] = bd;
        d["note"] = String(world_.lineside_note.c_str());
        return d;
    }

    Dictionary stats() const {
        Dictionary d;
        const ow::WorldStats &s = world_.stats;
        d["ways"] = s.ways; d["edges"] = s.edges; d["track_edges"] = s.track_edges;
        d["connector_edges"] = s.connector_edges; d["loose_ends"] = s.loose_ends;
        d["near_joins"] = s.near_joins; d["shared_junctions"] = s.shared_junctions;
        d["dead_ends"] = s.dead_ends; d["frogs"] = s.frogs; d["check_rails"] = s.check_rails;
        d["buffer_stops"] = s.buffer_stops; d["osm_buffer_stops"] = s.osm_buffer_stops;
        d["osm_buffer_stop_nodes"] = s.osm_buffer_stop_nodes; d["route_len"] = s.route_len;
        d["track_len"] = s.track_len; d["ground_tris"] = s.ground_tris;
        d["track_tris"] = s.track_tris; d["dem_min"] = s.dem_min; d["dem_max"] = s.dem_max;
        d["rails_min"] = s.rails_min; d["rails_max"] = s.rails_max;
        d["cut_max"] = s.cut_max; d["fill_max"] = s.fill_max;
        d["ground_verts"] = (int)world_.ground.vert_count();
        d["ballast_tris"] = (int)world_.ballast.tri_count();
        d["sleeper_tris"] = (int)world_.sleepers.tri_count();
        d["rail_tris"] = (int)world_.rails.tri_count();
        d["steel_tris"] = (int)world_.steel.tri_count();
        d["buffer_tris"] = (int)world_.buffers.tri_count();
        d["crossings"] = s.crossings; d["stations"] = s.stations; d["platforms"] = s.platforms;
        d["station_boards"] = s.station_boards; d["footbridges"] = s.footbridges;
        d["subways"] = s.subways; d["crossing_tracks_max"] = s.crossing_tracks_max;
        d["crossing_tracks_sum"] = s.crossing_tracks_sum; d["crossings_joined"] = s.crossings_joined;
        d["worst_flush"] = s.worst_flush; d["worst_ramp_grade"] = s.worst_ramp_grade;
        d["lineside_tris"] = s.lineside_tris;
        d["scenery_tris"] = world_.scenery_tris;
        d["routes_first_s"] = world_.route.empty() ? 0.0 : world_.route.front().s;
        d["routes_last_s"] = world_.route.empty() ? 0.0 : world_.route.back().s;
        return d;
    }

    Vector3 rail_point(double s, double lateral, double above_rail) const {
        ow::Vec3 p = world_.rail_point(s, lateral, above_rail);
        return Vector3((float)p.x, (float)p.y, (float)p.z);
    }
    double rail_level(double s) const { return world_.rail_level_at_s(s); }
    double ground_height(double x, double z) const { return world_.ground_height(x, z); }
    double natural_height(double x, double z) const { return world_.natural_height(x, z); }
    double route_length() const { return world_.stats.route_len; }
    double route_first_s() const { return world_.route.empty() ? 0.0 : world_.route.front().s; }
    double route_last_s() const { return world_.route.empty() ? 0.0 : world_.route.back().s; }

    // Rail-top polyline along the whole drivable route (from route_first_s to
    // route_last_s). s in TrainPath = world s - route_first_s().
    PackedVector3Array route_polyline(double step, double lateral, double above_rail) const {
        PackedVector3Array out;
        if (world_.route.empty()) return out;
        double s_first = world_.route.front().s, s_last = world_.route.back().s;
        if (step <= 1.0) step = 2.0;
        for (double s = s_first; s <= s_last + 0.01; s += step) {
            ow::Vec3 p = world_.rail_point(s, lateral, above_rail);
            out.push_back(Vector3((float)p.x, (float)p.y, (float)p.z));
        }
        return out;
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("set_material", "name", "mat"), &OWWorld::set_material);
        ClassDB::bind_method(D_METHOD("build", "cache_dir", "area", "lat", "lon", "heading_deg", "opts"), &OWWorld::build);
        ClassDB::bind_method(D_METHOD("last_error"), &OWWorld::last_error);
        ClassDB::bind_method(D_METHOD("is_built"), &OWWorld::is_built);
        ClassDB::bind_method(D_METHOD("lineside_note"), &OWWorld::lineside_note);
        ClassDB::bind_method(D_METHOD("lineside_info"), &OWWorld::lineside_info);
        ClassDB::bind_method(D_METHOD("scenery_info"), &OWWorld::scenery_info);
        ClassDB::bind_method(D_METHOD("stats"), &OWWorld::stats);
        ClassDB::bind_method(D_METHOD("rail_point", "s", "lateral", "above_rail"), &OWWorld::rail_point);
        ClassDB::bind_method(D_METHOD("rail_level", "s"), &OWWorld::rail_level);
        ClassDB::bind_method(D_METHOD("ground_height", "x", "z"), &OWWorld::ground_height);
        ClassDB::bind_method(D_METHOD("natural_height", "x", "z"), &OWWorld::natural_height);
        ClassDB::bind_method(D_METHOD("route_length"), &OWWorld::route_length);
        ClassDB::bind_method(D_METHOD("route_first_s"), &OWWorld::route_first_s);
        ClassDB::bind_method(D_METHOD("route_last_s"), &OWWorld::route_last_s);
        ClassDB::bind_method(D_METHOD("route_polyline", "step", "lateral", "above_rail"), &OWWorld::route_polyline);
    }

private:
    static void read_opt(const Dictionary &d, const char *key, double &out) {
        if (d.has(key)) out = (double)d[key];
    }

    void add_mesh(const char *name, const ow::MeshBuf &buf, const char *mat_name) {
        if (buf.idx.empty()) return;
        Ref<ArrayMesh> mesh = make_mesh(buf);
        MeshInstance3D *mi = memnew(MeshInstance3D);
        mi->set_name(name);
        mi->set_mesh(mesh);
        auto it = materials_.find(mat_name);
        if (it != materials_.end() && it->second.is_valid()) mi->set_material_override(it->second);
        add_child(mi);
        instances_.push_back(mi);
    }

    void add_col_mesh(const char *name, const owx::MeshData &buf, const char *mat_name) {
        if (buf.idx.empty()) return;
        Ref<ArrayMesh> mesh = make_col_mesh(buf);
        MeshInstance3D *mi = memnew(MeshInstance3D);
        mi->set_name(name);
        mi->set_mesh(mesh);
        auto it = materials_.find(mat_name);
        if (it != materials_.end() && it->second.is_valid()) {
            mi->set_material_override(it->second);
        } else {
            mi->set_material_override(default_col_material(mat_name));
        }
        add_child(mi);
        instances_.push_back(mi);
    }

    // One text label on each station name board, on the track side of the panel.
    void add_board_label(const owx::Board &b) {
        Label3D *lb = memnew(Label3D);
        String nm_utf8 = String::utf8(b.name.c_str());
        lb->set_text(nm_utf8);
        int len = (int)b.name.size();
        int fs = 72;
        if (len > 10) fs = std::max(34, 720 / len);
        lb->set_font_size(fs);
        lb->set_pixel_size(0.0040f);
        lb->set_modulate(Color(0.05f, 0.09f, 0.20f, 1.0f));
        lb->set_outline_size(0);
        lb->set("double_sided", true);
        lb->set("shaded", false);
        lb->set("no_depth_test", false);
        lb->set_name(String("BoardText"));
        Vector3 f((float)b.fx, (float)b.fy, (float)b.fz);
        if (f.length() < 1e-6f) f = Vector3(0, 0, 1);
        f = f.normalized();
        Vector3 up(0, 1, 0);
        Vector3 x = up.cross(f);
        if (x.length() < 1e-4f) x = Vector3(1, 0, 0);
        x = x.normalized();
        Vector3 y = f.cross(x).normalized();
        Transform3D t(Basis(x, y, f), Vector3((float)b.x, (float)b.y, (float)b.z) + f * 0.045f);
        lb->set_transform(t);
        add_child(lb);
        labels_.push_back(lb);
    }

    void release_children(bool remove) {
        if (remove && is_inside_tree()) {
            for (MeshInstance3D *mi : instances_) {
                if (mi && mi->get_parent() == this) remove_child(mi);
                if (mi) memdelete(mi);
            }
            for (Label3D *lb : labels_) {
                if (lb && lb->get_parent() == this) remove_child(lb);
                if (lb) memdelete(lb);
            }
            world_ = ow::World();
        }
        instances_.clear();
        labels_.clear();
        built_ = false;
    }

    ow::World world_;
    std::map<std::string, Ref<Material>> materials_;
    std::vector<MeshInstance3D *> instances_;
    std::vector<Label3D *> labels_;
    String error_;
    bool built_ = false;
};

void initialize_ow_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    ClassDB::register_class<OWWorld>();
}
void uninitialize_ow_module(ModuleInitializationLevel p_level) {}

extern "C" {
GDExtensionBool GDE_EXPORT ow_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, const GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
    GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
    init_obj.register_initializer(initialize_ow_module);
    init_obj.register_terminator(uninitialize_ow_module);
    init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_obj.init();
}
}
