// GDExtension wrapper around the pure C++ Open World core.
#include "ow_core.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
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
        built_ = true;
        return true;
    }

    String last_error() const { return error_; }
    bool is_built() const { return built_; }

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

    PackedVector3Array route_polyline(double step, double lateral, double above_rail) const {
        PackedVector3Array out;
        if (world_.route.empty()) return out;
        double len = world_.route.back().s - world_.route.front().s;
        if (step <= 1.0) step = 2.0;
        for (double s = 0; s <= len + 0.01; s += step) {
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
        ClassDB::bind_method(D_METHOD("stats"), &OWWorld::stats);
        ClassDB::bind_method(D_METHOD("rail_point", "s", "lateral", "above_rail"), &OWWorld::rail_point);
        ClassDB::bind_method(D_METHOD("rail_level", "s"), &OWWorld::rail_level);
        ClassDB::bind_method(D_METHOD("ground_height", "x", "z"), &OWWorld::ground_height);
        ClassDB::bind_method(D_METHOD("natural_height", "x", "z"), &OWWorld::natural_height);
        ClassDB::bind_method(D_METHOD("route_length"), &OWWorld::route_length);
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

    void release_children(bool remove) {
        if (remove && is_inside_tree()) {
            for (MeshInstance3D *mi : instances_) {
                if (mi && mi->get_parent() == this) remove_child(mi);
                if (mi) memdelete(mi);
            }
            world_ = ow::World();
        }
        instances_.clear();
        built_ = false;
    }

    ow::World world_;
    std::map<std::string, Ref<Material>> materials_;
    std::vector<MeshInstance3D *> instances_;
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
