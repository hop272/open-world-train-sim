// GDExtension wrapper around the pure C++ Open World core.
// Streaming version: the core builds tiles; worker threads prepare tile
// geometry off the main thread and the main thread integrates finished tiles
// under a small time budget, then unloads tiles far behind the train.
#include "ow_core.hpp"
#include "ow_lineside.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/label3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/vector3.hpp>

#ifndef _WIN32
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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
    const bool has_col = b.col.size() == b.pos.size() / 3 * 4 && !b.col.empty();
    PackedColorArray cols;
    verts.resize((int64_t)(b.pos.size() / 3));
    norms.resize((int64_t)(b.nrm.size() / 3));
    uvs.resize((int64_t)(b.uv.size() / 2));
    idx.resize((int64_t)b.idx.size());
    static_assert(sizeof(Vector3) == 3 * sizeof(float), "Vector3 must be 3 floats");
    static_assert(sizeof(Vector2) == 2 * sizeof(float), "Vector2 must be 2 floats");
    if (!b.pos.empty()) memcpy(verts.ptrw(), b.pos.data(), b.pos.size() * sizeof(float));
    if (!b.nrm.empty()) memcpy(norms.ptrw(), b.nrm.data(), b.nrm.size() * sizeof(float));
    if (!b.uv.empty()) memcpy(uvs.ptrw(), b.uv.data(), b.uv.size() * sizeof(float));
    if (!b.idx.empty()) memcpy(idx.ptrw(), b.idx.data(), b.idx.size() * sizeof(uint32_t));
    if (has_col) {
        cols.resize((int64_t)(b.col.size() / 4));
        Color *cp = cols.ptrw();
        for (int64_t i = 0; i < cols.size(); ++i)
            cp[i] = Color(b.col[i * 4], b.col[i * 4 + 1], b.col[i * 4 + 2], b.col[i * 4 + 3]);
    }
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = norms;
    arrays[Mesh::ARRAY_TEX_UV] = uvs;
    if (has_col) arrays[Mesh::ARRAY_COLOR] = cols;
    arrays[Mesh::ARRAY_INDEX] = idx;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

// Large tile meshes (for example thousands of buildings: about 750k vertices
// in one 500 m tile) take tens of milliseconds to hand to Godot in one go.
// Split every large mesh into chunks along its triangle list so one frame only
// pays for one small chunk. Vertices used by a chunk are compacted into that
// chunk's own buffers.
constexpr size_t CHUNK_TRIS = 8192;
std::vector<int32_t> g_chunk_stamp;
std::vector<int32_t> g_chunk_map;
int32_t g_chunk_gen = 0;

static size_t chunk_count_for_indices(size_t idx_size) {
    size_t tris = idx_size / 3;
    if (tris <= CHUNK_TRIS) return 1;
    return (tris + CHUNK_TRIS - 1) / CHUNK_TRIS;
}

static void collect_chunk(const uint32_t *src, size_t n, size_t tris, size_t t0, size_t t1,
                          std::vector<int32_t> &order, std::vector<int32_t> &lidx) {
    if (g_chunk_stamp.size() < n) {
        g_chunk_stamp.assign(n, 0);
        g_chunk_map.resize(n);
    }
    g_chunk_gen++;
    if (g_chunk_gen <= 0) {
        std::fill(g_chunk_stamp.begin(), g_chunk_stamp.end(), 0);
        g_chunk_gen = 1;
    }
    (void)tris;
    const size_t nt = t1 - t0;
    lidx.resize(nt * 3);
    order.clear();
    order.reserve(std::min<size_t>(nt * 3, n));
    for (size_t t = t0; t < t1; ++t) {
        for (int k = 0; k < 3; ++k) {
            uint32_t vi = src[t * 3 + k];
            const size_t li = (t - t0) * 3 + (size_t)k;
            if (vi >= n) {
                lidx[li] = 0;
                continue;
            }
            if (g_chunk_stamp[vi] != g_chunk_gen) {
                g_chunk_stamp[vi] = g_chunk_gen;
                g_chunk_map[vi] = (int32_t)order.size();
                order.push_back((int32_t)vi);
            }
            lidx[li] = g_chunk_map[vi];
        }
    }
}

Ref<ArrayMesh> make_mesh_chunk(const ow::MeshBuf &b, int chunk, int chunks) {
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    if (b.idx.empty()) return mesh;
    const size_t n = b.pos.size() / 3;
    const size_t tris = b.idx.size() / 3;
    const size_t per = (tris + (size_t)chunks - 1) / (size_t)chunks;
    const size_t t0 = per * (size_t)chunk;
    const size_t t1 = std::min(tris, t0 + per);
    if (t0 >= t1) return mesh;
    std::vector<int32_t> order, lidx;
    collect_chunk(b.idx.data(), n, tris, t0, t1, order, lidx);
    const size_t nv = order.size();
    const size_t nt = t1 - t0;
    const bool has_nrm = b.nrm.size() >= n * 3;
    const bool has_uv = b.uv.size() >= n * 2;
    const bool has_col = b.col.size() == n * 4 && !b.col.empty();
    PackedVector3Array verts;
    PackedVector3Array norms;
    PackedVector2Array uvs;
    PackedColorArray cols;
    PackedInt32Array idx;
    verts.resize((int64_t)nv);
    if (has_nrm) norms.resize((int64_t)nv);
    if (has_uv) uvs.resize((int64_t)nv);
    if (has_col) cols.resize((int64_t)nv);
    idx.resize((int64_t)(nt * 3));
    Vector3 *vp = verts.ptrw();
    Vector3 *np = has_nrm ? norms.ptrw() : nullptr;
    Vector2 *up = has_uv ? uvs.ptrw() : nullptr;
    Color *cp = has_col ? cols.ptrw() : nullptr;
    for (size_t i = 0; i < nv; ++i) {
        size_t o = (size_t)order[i];
        vp[i] = Vector3(b.pos[o * 3], b.pos[o * 3 + 1], b.pos[o * 3 + 2]);
        if (np) np[i] = Vector3(b.nrm[o * 3], b.nrm[o * 3 + 1], b.nrm[o * 3 + 2]);
        if (up) up[i] = Vector2(b.uv[o * 2], b.uv[o * 2 + 1]);
        if (cp) cp[i] = Color(b.col[o * 4], b.col[o * 4 + 1], b.col[o * 4 + 2], b.col[o * 4 + 3]);
    }
    memcpy(idx.ptrw(), lidx.data(), nt * 3 * sizeof(int32_t));
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = norms;
    arrays[Mesh::ARRAY_TEX_UV] = uvs;
    if (has_col) arrays[Mesh::ARRAY_COLOR] = cols;
    arrays[Mesh::ARRAY_INDEX] = idx;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

Ref<ArrayMesh> make_col_mesh_chunk(const owx::MeshData &b, bool face_up, int chunk, int chunks) {
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    if (b.idx.empty()) return mesh;
    const size_t n = b.pos.size() / 3;
    const size_t tris = b.idx.size() / 3;
    const size_t per = (tris + (size_t)chunks - 1) / (size_t)chunks;
    const size_t t0 = per * (size_t)chunk;
    const size_t t1 = std::min(tris, t0 + per);
    if (t0 >= t1) return mesh;
    std::vector<int32_t> order, lidx;
    collect_chunk(b.idx.data(), n, tris, t0, t1, order, lidx);
    const size_t nv = order.size();
    const bool has_nrm = (int64_t)b.nrm.size() >= (int64_t)n * 3;
    const bool has_col = (int64_t)b.col.size() >= (int64_t)n * 3;
    const bool col4 = (int64_t)b.col.size() == (int64_t)n * 4;
    PackedVector3Array verts;
    PackedVector3Array norms;
    PackedColorArray cols;
    PackedInt32Array idx;
    verts.resize((int64_t)nv);
    norms.resize((int64_t)nv);
    cols.resize((int64_t)nv);
    idx.resize((int64_t)lidx.size());
    Vector3 *vp = verts.ptrw();
    Vector3 *np = norms.ptrw();
    Color *cp = cols.ptrw();
    for (size_t i = 0; i < nv; ++i) {
        size_t o = (size_t)order[i];
        vp[i] = Vector3(b.pos[o * 3], b.pos[o * 3 + 1], b.pos[o * 3 + 2]);
        if (has_nrm) np[i] = Vector3(b.nrm[o * 3], b.nrm[o * 3 + 1], b.nrm[o * 3 + 2]);
        else np[i] = Vector3(0, 1, 0);
        if (col4) cp[i] = Color(b.col[o * 4], b.col[o * 4 + 1], b.col[o * 4 + 2], b.col[o * 4 + 3]);
        else if (has_col) cp[i] = Color(b.col[o * 3], b.col[o * 3 + 1], b.col[o * 3 + 2], 1.0f);
        else cp[i] = Color(0.6f, 0.6f, 0.6f, 1.0f);
    }
    memcpy(idx.ptrw(), lidx.data(), lidx.size() * sizeof(int32_t));
    if (face_up) {
        int32_t *ip = idx.ptrw();
        const int64_t nt = (int64_t)lidx.size() / 3;
        for (int64_t t = 0; t < nt; ++t) {
            int32_t ia = ip[t * 3], ib = ip[t * 3 + 1], ic = ip[t * 3 + 2];
            if (ia < 0 || ib < 0 || ic < 0 || ia >= (int32_t)nv || ib >= (int32_t)nv || ic >= (int32_t)nv) continue;
            Vector3 fn = (vp[ib] - vp[ia]).cross(vp[ic] - vp[ia]);
            if (fn.y > 0.0f) {
                ip[t * 3 + 1] = ic;
                ip[t * 3 + 2] = ib;
            }
        }
        for (size_t i = 0; i < nv; ++i) {
            if (np[i].y < 0.0f) np[i] = -np[i];
        }
    }
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = norms;
    arrays[Mesh::ARRAY_COLOR] = cols;
    arrays[Mesh::ARRAY_INDEX] = idx;
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

// Lineside meshes carry a flat vertex colour (road, deck, platform, ...).
// face_up: water sheets are flat; turn every triangle to face up (+Y) and keep
// the vertex normals pointing up, so a single-sided material draws them from above.
Ref<ArrayMesh> make_col_mesh(const owx::MeshData &b, bool face_up = false) {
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
    static_assert(sizeof(Vector3) == 3 * sizeof(float), "Vector3 must be 3 floats");
    if (!b.pos.empty()) memcpy(verts.ptrw(), b.pos.data(), b.pos.size() * sizeof(float));
    Color *cp = cols.ptrw();
    const bool has_nrm = (int64_t)b.nrm.size() >= n * 3;
    const bool has_col = (int64_t)b.col.size() >= n * 3;
    const bool col4 = (int64_t)b.col.size() == n * 4;
    if (has_nrm) {
        memcpy(norms.ptrw(), b.nrm.data(), b.nrm.size() * sizeof(float));
    } else {
        Vector3 *np = norms.ptrw();
        for (int64_t i = 0; i < n; ++i) np[i] = Vector3(0, 1, 0);
    }
    for (int64_t i = 0; i < n; ++i) {
        if (col4) {
            cp[i] = Color(b.col[i * 4], b.col[i * 4 + 1], b.col[i * 4 + 2], b.col[i * 4 + 3]);
            continue;
        }
        float r = has_col ? b.col[i * 3] : 0.6f;
        float g = has_col ? b.col[i * 3 + 1] : 0.6f;
        float bl = has_col ? b.col[i * 3 + 2] : 0.6f;
        cp[i] = Color(r, g, bl, 1.0f);
    }
    if (!b.idx.empty()) memcpy(idx.ptrw(), b.idx.data(), b.idx.size() * sizeof(uint32_t));
    if (face_up) {
        int32_t *ip = idx.ptrw();
        Vector3 *vp = verts.ptrw();
        Vector3 *np = norms.ptrw();
        const int64_t nt = (int64_t)b.idx.size() / 3;
        for (int64_t t = 0; t < nt; ++t) {
            int32_t ia = ip[t * 3], ib = ip[t * 3 + 1], ic = ip[t * 3 + 2];
            if (ia < 0 || ib < 0 || ic < 0 || ia >= n || ib >= n || ic >= n) continue;
            // Godot front faces are clockwise: seen from above, cross(b-a, c-a) points down.
            Vector3 fn = (vp[ib] - vp[ia]).cross(vp[ic] - vp[ia]);
            if (fn.y > 0.0f) {
                ip[t * 3 + 1] = ic;
                ip[t * 3 + 2] = ib;
            }
        }
        for (int64_t i = 0; i < n; ++i) {
            if (np[i].y < 0.0f) np[i] = -np[i];
        }
    }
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
    if (name == "sc_tunnel") {
        // Tunnel lining: unshaded, so sun and ambient cannot leak inside the bore.
        m->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
        m->set_roughness(1.0f);
        m->set_metallic(0.0f);
        m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
        m->set(StringName("albedo_color"), Color(1.0f, 1.0f, 1.0f));
        return m;
    }
    m->set_roughness(name == "road" || name == "ramp" ? 0.95f : 0.82f);
    m->set_metallic(0.0f);
    m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    m->set(StringName("albedo_color"), Color(1.25f, 1.25f, 1.25f));
    m->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
    return m;
}

bool is_lineside_key(const std::string &k) {
    return k == "road" || k == "ramp" || k == "deck" || k == "platform" ||
           k == "safety" || k == "board" || k == "bridge" || k == "subway" ||
           k == "sc_building" || k == "sc_signal" || k == "sc_tree" || k == "sc_bush" ||
           k == "sc_barrier" || k == "sc_water" || k == "sc_road" || k == "sc_structure" ||
           k == "sc_tunnel";
}

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

class OWWorld : public Node3D {
    GDCLASS(OWWorld, Node3D)
public:
    OWWorld() = default;
    ~OWWorld() override { shutdown(false); }

    // Shared tree prototype meshes: [0] broadleaf, [1] conifer. Built once in
    // godot/core/tree_mesh.gd; every tile draws its trees as MultiMesh instances
    // of these two meshes (two draw calls per tile, two surfaces each).
    void set_tree_meshes(const Array &meshes) {
        for (int i = 0; i < 2; ++i) tree_meshes_[i] = Ref<Mesh>();
        for (int i = 0; i < meshes.size() && i < 2; ++i) {
            Ref<Mesh> m = meshes[i];
            tree_meshes_[i] = m;
        }
    }

    // Shared bush prototype meshes (3: shrub, gorse, bramble) and grass tuft
    // meshes (2: tuft, clump), built in godot/core/tree_mesh.gd. They use the
    // same instancing path and shader as the tree prototypes.
    void set_bush_meshes(const Array &meshes) {
        for (int i = 0; i < 3; ++i) bush_meshes_[i] = Ref<Mesh>();
        for (int i = 0; i < meshes.size() && i < 3; ++i) {
            Ref<Mesh> m = meshes[i];
            bush_meshes_[i] = m;
        }
    }
    void set_grass_meshes(const Array &meshes) {
        for (int i = 0; i < 2; ++i) grass_meshes_[i] = Ref<Mesh>();
        for (int i = 0; i < meshes.size() && i < 2; ++i) {
            Ref<Mesh> m = meshes[i];
            grass_meshes_[i] = m;
        }
    }

    // Live plant draw cost: MultiMesh nodes and instances under the loaded tiles.
    Dictionary tree_info() const {
        Dictionary d;
        int mm = 0, inst = 0, broad = 0, conifer = 0, bush = 0, grass = 0;
        for (int i = 0; i < get_child_count(); ++i) {
            Node *tile = get_child(i);
            if (!tile) continue;
            for (int j = 0; j < tile->get_child_count(); ++j) {
                MultiMeshInstance3D *mi = Object::cast_to<MultiMeshInstance3D>(tile->get_child(j));
                if (!mi) continue;
                Ref<MultiMesh> m = mi->get_multimesh();
                if (!m.is_valid()) continue;
                int n = m->get_instance_count();
                mm += 1;
                inst += n;
                String nm = String(mi->get_name());
                if (nm.begins_with("SceneryTreesBroadleaf")) broad += n;
                else if (nm.begins_with("SceneryTreesConifer")) conifer += n;
                else if (nm.begins_with("SceneryBushes")) bush += n;
                else if (nm.begins_with("SceneryGrass")) grass += n;
            }
        }
        d["multimeshes"] = mm;
        d["instances"] = inst;
        d["broadleaf"] = broad;
        d["conifer"] = conifer;
        d["bushes"] = bush;
        d["grass"] = grass;
        return d;
    }

    void set_material(const String &name, const Ref<Material> &mat) {
        std::string key(name.utf8().get_data());
        materials_[key] = mat;
        auto it = mat_nodes_.find(key);
        if (it != mat_nodes_.end()) {
            for (MeshInstance3D *mi : it->second) {
                if (!mi) continue;
                if (mat.is_valid()) mi->set_material_override(mat);
                else if (is_lineside_key(key)) mi->set_material_override(default_material(key));
            }
        }
    }

    void fill_config(const String &cache_dir, const String &area, double lat, double lon, double heading_deg, const Dictionary &opts, ow::WorldConfig &cfg) {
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
        read_opt(opts, "tile_len", cfg.tile_len);
        if (opts.has("route_trip_end_lat") && opts.has("route_trip_end_lon")) {
            cfg.route_trip_end_lat = (double)opts["route_trip_end_lat"];
            cfg.route_trip_end_lon = (double)opts["route_trip_end_lon"];
        }
        if (opts.has("route_lat") && opts.has("route_lon")) {
            PackedFloat64Array rl = opts["route_lat"];
            PackedFloat64Array ro = opts["route_lon"];
            int n = (int)std::min(rl.size(), ro.size());
            cfg.route_lat.resize((size_t)n);
            cfg.route_lon.resize((size_t)n);
            for (int i = 0; i < n; ++i) {
                cfg.route_lat[(size_t)i] = rl[i];
                cfg.route_lon[(size_t)i] = ro[i];
            }
        }
        if (opts.has("nwr_zip")) {
            String s = opts["nwr_zip"];
            CharString cs = s.utf8();
            cfg.nwr_zip = cs.get_data();
        }
        if (opts.has("map_source")) {
            String s = opts["map_source"];
            if (s == "NWR only" || s == "nwr") cfg.map_source = "nwr";
            else if (s == "OSM only" || s == "osm") cfg.map_source = "osm";
            else cfg.map_source = "all";
        }
        if (opts.has("country")) {
            CharString cs = String(opts["country"]).strip_edges().utf8();
            cfg.country = cs.get_data();
        }
        if (opts.has("default_limit_kmh")) {
            double dl = (double)opts["default_limit_kmh"];
            if (dl > 0.0) cfg.default_limit_kmh = dl;
        }
        read_opt(opts, "stream_behind", behind_);
        read_opt(opts, "stream_ahead", ahead_);
        read_opt(opts, "stream_hysteresis", hyst_);
        read_opt(opts, "stream_budget_ms", budget_ms_);
        if (opts.has("stream_workers")) {
            int w = (int)(double)opts["stream_workers"];
            worker_count_ = std::max(0, std::min(8, w));
        }
        if (opts.has("lazy_data")) cfg.lazy_data = (bool)opts["lazy_data"];
        if (opts.has("osm_tile_files")) {
            PackedStringArray arr = opts["osm_tile_files"];
            for (int i = 0; i < arr.size(); ++i) {
                CharString cs = arr[i].utf8();
                cfg.start_osm_files.push_back(cs.get_data());
            }
        }
        if (opts.has("osm_tile_bounds")) {
            PackedFloat64Array arr = opts["osm_tile_bounds"];
            for (int i = 0; i < arr.size(); ++i) cfg.start_osm_bounds.push_back(arr[i]);
        }
        if (opts.has("osm_tile_indices")) {
            PackedInt32Array arr = opts["osm_tile_indices"];
            for (int i = 0; i < arr.size(); ++i) cfg.start_osm_index.push_back(arr[i]);
        }
        if (opts.has("rail_osm_file")) {
            CharString cs = String(opts["rail_osm_file"]).utf8();
            cfg.rail_osm_file = cs.get_data();
        }
        if (opts.has("station_replace")) {
            Variant v = opts["station_replace"];
            if (v.get_type() == Variant::PACKED_STRING_ARRAY) {
                PackedStringArray arr = v;
                for (int i = 0; i < arr.size(); ++i) {
                    CharString cs = arr[i].utf8();
                    cfg.station_replace.emplace_back(cs.get_data());
                }
            } else if (v.get_type() == Variant::ARRAY) {
                Array arr = v;
                for (int i = 0; i < arr.size(); ++i) {
                    CharString cs = String(arr[i]).utf8();
                    cfg.station_replace.emplace_back(cs.get_data());
                }
            }
        }
    }

    void begin_streaming() {
        const int nt = world_.tile_count();
        slots_.assign((size_t)nt, TileSlot());
        for (int i = 0; i < nt; ++i) slots_[i].index = i;
        stop_ = false;
        workers_.clear();
        for (int i = 0; i < worker_count_; ++i) workers_.emplace_back([this] { worker_loop(); });
        built_ = true;
        tiles_built_total_ = 0;
        tiles_unloaded_total_ = 0;
        updates_ = 0;
        max_update_ms_ = 0.0;
        max_integrate_ms_ = 0.0;
        last_update_ms_ = 0.0;
        last_integrate_ms_ = 0.0;
        max_stage_ms_ = 0.0;
        max_stage_index_ = -1;
        peak_loaded_bytes_ = 0;
    }

    bool build(const String &cache_dir, const String &area, double lat, double lon, double heading_deg, const Dictionary &opts) {
        shutdown(true);
        ow::WorldConfig cfg;
        fill_config(cache_dir, area, lat, lon, heading_deg, opts, cfg);
        if (!world_.prepare_stream(cfg)) {
            error_ = String(world_.error.c_str());
            return false;
        }
        begin_streaming();
        // Initial window around the train start (session front ~ route start + 250 m).
        double s_init = route_first_s() + 250.0;
        double t_init = now_ms();
        update_stream(s_init, true);
        initial_load_ms_ = now_ms() - t_init;
        // The startup load is not a frame: per-frame timings start clean.
        last_update_ms_ = 0.0;
        max_update_ms_ = 0.0;
        last_integrate_ms_ = 0.0;
        max_integrate_ms_ = 0.0;
        updates_ = 0;
        return true;
    }

    // Start the world build on a worker thread. The main thread polls
    // build_progress() every frame and starts the tile workers once the data
    // and world are ready, so the window keeps to draw the loading screen.
    bool build_async(const String &cache_dir, const String &area, double lat, double lon, double heading_deg, const Dictionary &opts) {
        shutdown(true);
        ow::WorldConfig cfg;
        fill_config(cache_dir, area, lat, lon, heading_deg, opts, cfg);
        error_ = String();
        {
            std::lock_guard<std::mutex> lk(prog_mu_);
            prog_stage_ = "Reading data";
            prog_detail_.clear();
            prog_phase_ = 0.0;
            async_error_.clear();
            build_finished_ = false;
            build_ok_ = false;
            async_active_ = true;
        }
        prepare_handled_ = false;
        loading_ = false;
        load_order_.clear();
        load_total_ = 0;
        load_done_ = 0;
        build_thread_ = std::thread([this, cfg]() {
            world_.on_progress = [this](const std::string &stage, double phase, const std::string &detail) {
                std::lock_guard<std::mutex> lk(prog_mu_);
                prog_stage_ = stage;
                prog_phase_ = phase;
                prog_detail_ = detail;
            };
            bool ok = world_.prepare_stream(cfg);
            {
                std::lock_guard<std::mutex> lk(prog_mu_);
                if (!ok) async_error_ = world_.error.empty() ? std::string("data load failed") : world_.error;
                build_ok_ = ok;
                build_finished_ = true;
                prog_stage_ = ok ? "Loading tiles" : "Failed";
                prog_detail_.clear();
            }
        });
        return true;
    }

    Dictionary build_progress() {
        Dictionary d;
        bool finished = false, ok = false;
        std::string stage, detail, err;
        double phase = 0.0;
        {
            std::lock_guard<std::mutex> lk(prog_mu_);
            finished = build_finished_;
            ok = build_ok_;
            stage = prog_stage_;
            detail = prog_detail_;
            err = async_error_;
            phase = prog_phase_;
        }
        if (!async_active_) {
            d["done"] = true;
            d["ok"] = built_;
            d["error"] = error_;
            d["stage"] = String("Ready");
            d["detail"] = String();
            d["progress"] = 1.0;
            d["tiles_done"] = load_done_;
            d["tiles_total"] = load_total_;
            return d;
        }
        if (!prepare_handled_ && finished) {
            prepare_handled_ = true;
            if (build_thread_.joinable()) build_thread_.join();
            if (!ok) {
                error_ = String(err.c_str());
                built_ = false;
                loading_ = false;
                async_active_ = false;
                d["done"] = true;
                d["ok"] = false;
                d["error"] = error_;
                d["stage"] = String("Failed");
                d["detail"] = String(err.c_str());
                d["progress"] = 1.0;
                d["tiles_done"] = 0;
                d["tiles_total"] = 0;
                return d;
            }
            begin_streaming();
            const int nt = world_.tile_count();
            const double S0 = world_.tile_start();
            const double L = world_.tile_len() > 1.0 ? world_.tile_len() : 500.0;
            auto tile_at = [&](double x) {
                int k = (int)std::floor((x - S0) / L);
                if (k < 0) k = 0;
                if (k >= nt) k = nt - 1;
                return k;
            };
            const double s_init = route_first_s() + 250.0;
            load_s_ = s_init;
            const int cur = tile_at(s_init);
            const int first = tile_at(s_init - 260.0);
            const int last = tile_at(s_init + 420.0);
            load_end_ = last;
            load_order_.clear();
            load_order_.push_back(cur);
            for (int k = cur + 1; k <= last; ++k) load_order_.push_back(k);
            for (int k = cur - 1; k >= first; --k) load_order_.push_back(k);
            load_total_ = (int)load_order_.size();
            load_done_ = 0;
            load_t0_ = now_ms();
            loading_ = true;
            {
                std::lock_guard<std::mutex> lk(mu_);
                for (int k : load_order_) {
                    if (k >= 0 && k < nt && slots_[k].state == 0) {
                        slots_[k].state = 1;
                        queue_.push_back(k);
                    }
                }
                cv_.notify_all();
            }
        }
        if (loading_) {
            loading_step();
            int done = 0;
            {
                std::lock_guard<std::mutex> lk(mu_);
                for (int k : load_order_)
                    if (k >= 0 && k < (int)slots_.size() && slots_[k].state == 4) done++;
            }
            load_done_ = done;
            if (done >= load_total_) {
                loading_ = false;
                const double S0 = world_.tile_start();
                const double L = world_.tile_len() > 1.0 ? world_.tile_len() : 500.0;
                initial_sync_end_s_ = S0 + (double)(load_end_ + 1) * L;
                start_s_ = load_s_;
                sync_recorded_ = true;
                initial_load_ms_ = now_ms() - load_t0_;
                // Queue the rest of the stream window ahead and behind, then
                // leave per-frame integration to update_stream().
                update_stream(load_s_, false);
                if (initial_sync_end_s_ > built_end_s_) built_end_s_ = initial_sync_end_s_;
                last_update_ms_ = 0.0;
                max_update_ms_ = 0.0;
                last_integrate_ms_ = 0.0;
                max_integrate_ms_ = 0.0;
                updates_ = 0;
                async_active_ = false;
                d["done"] = true;
                d["ok"] = true;
                d["error"] = String();
                d["stage"] = String("Ready");
                d["detail"] = String();
                d["progress"] = 1.0;
                d["tiles_done"] = done;
                d["tiles_total"] = load_total_;
                return d;
            }
            d["done"] = false;
            d["ok"] = true;
            d["error"] = String();
            d["stage"] = String("Loading tiles");
            d["detail"] = String("Loading tiles");
            d["progress"] = load_total_ > 0 ? 0.85 + 0.15 * (double)done / (double)load_total_ : 1.0;
            d["tiles_done"] = done;
            d["tiles_total"] = load_total_;
            return d;
        }
        d["done"] = false;
        d["ok"] = true;
        d["error"] = String();
        d["stage"] = String(stage.c_str());
        d["detail"] = String(detail.c_str());
        d["progress"] = 0.85 * std::clamp(phase, 0.0, 1.0);
        d["tiles_done"] = 0;
        d["tiles_total"] = 0;
        return d;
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
        d["building_tris"] = world_.s_mesh_tris[0];
        d["signal_tris"] = world_.s_mesh_tris[1];
        d["tree_tris"] = world_.s_mesh_tris[2];
        d["bush_tris"] = world_.s_mesh_tris[3];
        d["grass_tris"] = world_.grass_tris;
        d["barrier_tris"] = world_.s_mesh_tris[4];
        d["water_tris"] = world_.s_mesh_tris[5];
        d["scenery_road_tris"] = world_.s_mesh_tris[6];
        d["road_surface_verts"] = world_.road_surface_verts;
        d["road_off_ground"] = world_.road_off_ground;
        d["road_off_02"] = world_.road_off_02;
        d["road_ground_tol"] = world_.road_ground_tol;
        d["road_worst_height_err"] = world_.road_worst_height_err;
        d["road_worst_gap"] = world_.road_worst_gap;
        d["road_worst_height_x"] = world_.road_worst_height_x;
        d["road_worst_height_z"] = world_.road_worst_height_z;
        d["road_worst_height_s"] = world_.road_worst_height_s;
        d["road_worst_grade"] = world_.road_worst_grade;
        d["road_worst_grade_change"] = world_.road_worst_grade_change;
        d["road_worst_grade_x"] = world_.road_worst_grade_x;
        d["road_worst_grade_z"] = world_.road_worst_grade_z;
        d["road_worst_grade_s"] = world_.road_worst_grade_s;
        d["road_worst_step"] = world_.road_worst_step;
        d["road_worst_step_x"] = world_.road_worst_step_x;
        d["road_worst_step_z"] = world_.road_worst_step_z;
        d["road_worst_step_s"] = world_.road_worst_step_s;
        d["structure_tris"] = world_.s_mesh_tris[7];
        d["tunnel_tris"] = world_.s_mesh_tris[8];
        Array sp;
        for (const owx::RailSpanInfo &s : world_.spans) {
            Dictionary o;
            o["kind"] = s.kind == 1 ? String("tunnel") : String("bridge");
            o["s0"] = s.s0;
            o["s1"] = s.s1;
            o["tracks"] = s.tracks;
            o["half_w"] = s.half_w;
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
        Array lg;
        for (const auto &p : world_.s_lamp_marks) {
            Dictionary o;
            o["x"] = p[0]; o["y"] = p[1]; o["z"] = p[2];
            lg.append(o);
        }
        d["lamp_marks"] = lg;
        Array bg;
        for (const auto &p : world_.s_building_marks) {
            Dictionary o;
            o["x"] = p[0]; o["y"] = p[1]; o["z"] = p[2];
            bg.append(o);
        }
        d["building_marks"] = bg;
        return d;
    }

    static Dictionary station_info_dict(const owx::StationInfo &s) {
        Dictionary o;
        o["name"] = String::utf8(s.name.c_str());
        o["x"] = s.x; o["y"] = s.y; o["z"] = s.z;
        o["platforms"] = s.platforms;
        Array pls;
        for (const owx::StationInfo::Plat &pl : s.platform_list) {
            Dictionary pd;
            pd["osm_id"] = (int64_t)pl.osm_id;
            pd["s0"] = pl.s0; pd["s1"] = pl.s1;
            pd["side"] = pl.side; pd["carrier"] = pl.carrier;
            pd["width"] = pl.width;
            pd["edge"] = pl.edge; pd["length"] = pl.length;
            pd["ax"] = pl.ax; pd["ay"] = pl.ay; pd["az"] = pl.az;
            pd["tx"] = pl.tx; pd["tz"] = pl.tz;
            pd["lx"] = pl.lx; pd["lz"] = pl.lz;
            pls.append(pd);
        }
        o["platform_list"] = pls;
        Array fb;
        for (const owx::StationInfo::P3 &p : s.footbridges) {
            Dictionary f;
            f["x"] = p.x;
            f["y"] = p.y;
            f["z"] = p.z;
            fb.append(f);
        }
        o["footbridges"] = fb;
        return o;
    }

    // Thread-safe station list: copies the stations loaded so far under the
    // world data lock, so polling while route map data tiles apply is safe.
    Array stations_snapshot() const {
        Array st;
        for (const owx::StationInfo &s : world_.stations_snapshot()) st.append(station_info_dict(s));
        return st;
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
        int st_index = 0;
        for (const owx::StationInfo &s : world_.station_list) {
            Dictionary o = station_info_dict(s);
            o["index"] = st_index++;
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

    // Carrier track centreline samples for one platform of a station (curved
    // station plugin placement path). Returns {ok, u0, step, samples} where
    // samples holds five floats per metre: world x, platform top y, world z,
    // unit tangent x, unit tangent z. u = 0 is the platform midpoint.
    Dictionary station_curve(int station_index, int platform_index) const {
        Dictionary d;
        d["ok"] = false;
        d["u0"] = 0.0;
        d["step"] = 1.0;
        d["samples"] = PackedFloat32Array();
        if (station_index < 0 || station_index >= (int)world_.station_list.size()) return d;
        const owx::StationInfo &s = world_.station_list[(size_t)station_index];
        if (platform_index < 0 || platform_index >= (int)s.platform_list.size()) return d;
        const owx::StationInfo::Plat &pl = s.platform_list[(size_t)platform_index];
        PackedFloat32Array arr;
        arr.resize((int)pl.curve.size());
        for (int i = 0; i < (int)pl.curve.size(); ++i) arr.set(i, pl.curve[(size_t)i]);
        d["ok"] = pl.curve.size() >= 10;
        d["u0"] = pl.curve_u0;
        d["step"] = pl.curve_step;
        d["samples"] = arr;
        return d;
    }

    Dictionary start_platform() const {
        Dictionary d;
        const owx::StartPlatformInfo &p = world_.start_platform;
        d["found"] = p.found;
        d["station"] = String::utf8(p.station.c_str());
        d["osm_id"] = (int64_t)p.osm_id;
        d["s0"] = p.s0;
        d["s1"] = p.s1;
        d["stop_s"] = p.stop_s;
        d["gap_to_s0"] = p.gap_to_s0;
        d["gap_to_s1"] = p.gap_to_s1;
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
        d["land_areas"] = s.land_areas; d["water_areas"] = s.water_areas;
        d["water_beds"] = s.water_beds; d["building_pads"] = s.building_pads;
        d["road_beds"] = s.road_beds; d["dem_smooth_passes"] = s.dem_smooth_passes;
        d["ground_verts"] = (int)s.ground_verts;
        d["ballast_tris"] = (int)s.ballast_tris;
        d["sleeper_tris"] = (int)s.sleeper_tris;
        d["rail_tris"] = (int)s.rail_tris;
        d["steel_tris"] = (int)s.steel_tris;
        d["buffer_tris"] = (int)s.buffer_tris;
        d["crossings"] = s.crossings; d["stations"] = s.stations; d["platforms"] = s.platforms;
        d["station_boards"] = s.station_boards; d["footbridges"] = s.footbridges;
        d["subways"] = s.subways; d["crossing_tracks_max"] = s.crossing_tracks_max;
        d["crossing_tracks_sum"] = s.crossing_tracks_sum; d["crossings_joined"] = s.crossings_joined;
        d["worst_flush"] = s.worst_flush; d["worst_ramp_grade"] = s.worst_ramp_grade;
        d["lineside_tris"] = s.lineside_tris;
        d["scenery_tris"] = world_.scenery_tris;
        d["routes_first_s"] = world_.route.empty() ? 0.0 : world_.route.front().s;
        d["routes_last_s"] = world_.route.empty() ? 0.0 : world_.route.back().s;
        d["nwr_active"] = s.nwr_active;
        d["nwr_links_loaded"] = s.nwr_links_loaded;
        d["nwr_links_dropped_osm"] = s.nwr_links_dropped_osm;
        d["nwr_switches_found"] = s.nwr_switches_found;
        d["nwr_switches_used"] = s.nwr_switches_used;
        d["nwr_switches_fallback"] = s.nwr_switches_fallback;
        d["nwr_profile_source"] = s.nwr_profile_source;
        d["nwr_profile_links"] = s.nwr_profile_links;
        d["nwr_profile_joints"] = s.nwr_profile_joints;
        d["nwr_grad_min_pct"] = s.nwr_grad_min_pct;
        d["nwr_grad_max_pct"] = s.nwr_grad_max_pct;
        d["nwr_joint_step_max_pct"] = s.nwr_joint_step_max_pct;
        d["running_side"] = s.running_side;
        d["running_country"] = String::utf8(s.running_country.c_str());
        d["running_shift_max"] = s.running_shift_max;
        d["running_samples"] = s.running_samples;
        d["running_parallel_left"] = s.running_parallel_left;
        d["running_parallel_right"] = s.running_parallel_right;
        d["running_parallel_none"] = s.running_parallel_none;
        return d;
    }

    String source_report() const { return String::utf8(world_.source_report.c_str()); }
    String nwr_note() const { return String::utf8(world_.nwr_note.c_str()); }
    String speed_report() const { return String::utf8(world_.speed_report_text().c_str()); }
    String gradient_report() const { return String::utf8(world_.gradient_report_text().c_str()); }
    PackedFloat32Array route_speed_profile() const {
        PackedFloat32Array out;
        std::vector<float> v = world_.route_speed_profile();
        out.resize((int)v.size());
        for (int i = 0; i < (int)v.size(); ++i) out.set(i, v[(size_t)i]);
        return out;
    }
    PackedFloat32Array route_grade_profile() const {
        PackedFloat32Array out;
        std::vector<float> v = world_.route_grade_profile();
        out.resize((int)v.size());
        for (int i = 0; i < (int)v.size(); ++i) out.set(i, v[(size_t)i]);
        return out;
    }

    Vector3 rail_point(double s, double lateral, double above_rail) const {
        ow::Vec3 p = world_.rail_point(s, lateral, above_rail);
        return Vector3((float)p.x, (float)p.y, (float)p.z);
    }
    double rail_level(double s) const { return world_.rail_level_at_s(s); }
    double ground_height(double x, double z) const { return world_.ground_height(x, z); }
    double natural_height(double x, double z) const { return world_.natural_height(x, z); }
    double ground_base(double x, double z) const { return world_.ground_base(x, z); }
    Dictionary pad_check() const {
        int n = 0; double w = 0.0, x = 0.0, z = 0.0;
        world_.pad_check(&n, &w, &x, &z);
        Dictionary d;
        d["count"] = n; d["worst_spread"] = w; d["x"] = x; d["z"] = z;
        return d;
    }
    Dictionary curve_proof(double s0, double s1) const {
        ow::World::CurveProofResult cp = world_.curve_proof(s0, s1);
        Dictionary d;
        d["max_angle_before"] = cp.max_angle_before;
        d["max_angle_after"] = cp.max_angle_after;
        d["mean_angle_after"] = cp.mean_angle_after;
        d["max_route_track_gap"] = cp.max_route_track_gap;
        d["max_span_s_error"] = cp.max_span_s_error;
        d["bend_s"] = cp.bend_s;
        d["tight_s"] = cp.tight_s;
        d["window_max_before"] = cp.window_max_before;
        d["window_max_after"] = cp.window_max_after;
        d["joints"] = cp.joints;
        Array bef, aft, tbef, taft;
        for (double v : cp.before) bef.push_back(v);
        for (double v : cp.after) aft.push_back(v);
        for (double v : cp.tight_before) tbef.push_back(v);
        for (double v : cp.tight_after) taft.push_back(v);
        d["before"] = bef;
        d["after"] = aft;
        d["tight_before"] = tbef;
        d["tight_after"] = taft;
        d["nwr_route_dev_after"] = cp.nwr_route_dev_after;
        d["nwr_plan_angle_before"] = cp.nwr_plan_angle_before;
        d["nwr_track_angle_before"] = cp.nwr_track_angle_before;
        d["nwr_track_angle_after"] = cp.nwr_track_angle_after;
        d["nwr_track_dev_after"] = cp.nwr_track_dev_after;
        d["nwr_connector_angle_after"] = cp.nwr_connector_angle_after;
        d["nwr_measured_points"] = cp.nwr_measured_points;
        d["nwr_track_joints_before"] = cp.nwr_track_joints_before;
        d["nwr_track_joints_after"] = cp.nwr_track_joints_after;
        d["nwr_connectors"] = cp.nwr_connectors;
        d["nwr_joint_angle_before"] = cp.nwr_joint_angle_before;
        d["nwr_joint_angle_after"] = cp.nwr_joint_angle_after;
        d["rail_max_angle"] = cp.rail_max_angle;
        d["rail_mean_angle"] = cp.rail_mean_angle;
        d["rail_min_radius_m"] = cp.rail_min_radius;
        d["rail_max_angle_s"] = cp.rail_s;
        d["rail_gap"] = cp.rail_gap;
        d["rail_samples"] = cp.rail_samples;
        d["rail_switches"] = cp.rail_switches;
        return d;
    }
    double route_length() const { return world_.stats.route_len; }
    double route_first_s() const { return world_.route.empty() ? 0.0 : world_.route.front().s; }
    double route_last_s() const { return world_.route.empty() ? 0.0 : world_.route.back().s; }

    PackedVector3Array route_polyline(double step, double lateral, double above_rail) const {
        PackedVector3Array out;
        if (world_.route.empty()) return out;
        double s_first = world_.route.front().s, s_last = world_.route.back().s;
        if (step <= 0.5) step = 0.5;
        for (double s = s_first; s <= s_last + 0.01; s += step) {
            ow::Vec3 p = world_.rail_point(s, lateral, above_rail);
            out.push_back(Vector3((float)p.x, (float)p.y, (float)p.z));
        }
        return out;
    }

    // ---- streaming API ------------------------------------------------------
    int tile_count() const { return world_.tile_count(); }
    double tile_len() const { return world_.tile_len(); }
    double tile_start() const { return world_.tile_start(); }
    int tile_of_s(double s) const { return world_.tile_of_s(s); }
    double route_s_near(double x, double z, double max_dist) const { return world_.route_s_near(x, z, max_dist); }
    void set_tile_override(int k, int mask) {
        world_.set_tile_override(k, mask);
        std::lock_guard<std::mutex> lk(mu_);
        invalid_tiles_.insert(k);
    }
    void clear_tile_overrides() { world_.clear_tile_overrides(); }
    int tile_override_mask(int k) const { return world_.tile_override_mask(k); }

    // Tell the world where the train is (world route s) and which way it
    // travels along s (dir: +1 forward, -1 reverse). flush=true loads only the
    // tiles around the train synchronously (start and teleports) and leaves
    // the rest of the window to the worker threads, which keep building ahead
    // as the train moves; flush=false is the normal per-frame call: queue
    // missing tiles for the worker threads, integrate finished tiles under the
    // frame budget and unload tiles far behind. The load window, the queue
    // priority and the synchronous start window follow the direction of
    // travel, so a reversing train loads the tiles ahead of it with the same
    // look-ahead as a forward train and reloads them before it reaches them.
    void update_stream(double s, bool flush = false, double dir = 1.0) {
        if (!built_) return;
        const double t0 = now_ms();
        const double S0 = world_.tile_start();
        const double L = world_.tile_len() > 1.0 ? world_.tile_len() : 500.0;
        const int nt = world_.tile_count();
        if (nt <= 0) return;
        // Route data tiles applied since the last update: rebuild the affected
        // geometry tiles (ahead of the train they are rebuilt before it arrives;
        // the current tile stays until the new geometry is ready).
        for (int k : world_.take_dirty_tiles()) invalid_tiles_.insert(k);
        for (auto it = invalid_tiles_.begin(); it != invalid_tiles_.end();) {
            int k = *it;
            int st = slot_state(k);
            if (st == 2 || st == 5) { ++it; continue; } // busy: retry on the next frame
            if (st == 4 || st == 3 || st == 1) unload_slot(k);
            it = invalid_tiles_.erase(it);
        }
        auto tile_at = [&](double x) {
            int k = (int)std::floor((x - S0) / L);
            if (k < 0) k = 0;
            if (k >= nt) k = nt - 1;
            return k;
        };
        last_s_ = s;
        const bool rev = dir < 0.0;
        const int cur = tile_at(s);
        const int want_first = tile_at(rev ? s - ahead_ : s - behind_);
        const int want_last = tile_at(rev ? s + behind_ : s + ahead_);
        const int keep_first = tile_at(rev ? s - ahead_ - hyst_ : s - behind_ - hyst_);
        const int keep_last = tile_at(rev ? s + behind_ + hyst_ : s + ahead_ + hyst_);
        window_first_ = want_first;
        window_last_ = want_last;

        // Priority: current tile, then ahead in the travel direction, then behind.
        std::vector<int> order;
        order.reserve((size_t)nt);
        order.push_back(cur);
        if (rev) {
            for (int k = cur - 1; k >= want_first; --k) order.push_back(k);
            for (int k = cur + 1; k <= want_last; ++k) order.push_back(k);
        } else {
            for (int k = cur + 1; k <= want_last; ++k) order.push_back(k);
            for (int k = cur - 1; k >= want_first; --k) order.push_back(k);
        }

        if (flush) {
            // START DRIVING / teleport: build only what is around the train in
            // one go (behind ~260 m, ahead ~420 m in the travel direction). The
            // rest of the window is queued to the workers below and keeps
            // building ahead as the train moves, so a long route is never built
            // all at once.
            const int sync_first = tile_at(rev ? s - 420.0 : s - 260.0);
            const int sync_last = tile_at(rev ? s + 260.0 : s + 420.0);
            if (!sync_recorded_) {
                initial_sync_end_s_ = S0 + (double)(sync_last + 1) * L;
                start_s_ = s;
                sync_recorded_ = true;
            }
            {
                std::unique_lock<std::mutex> lk(mu_);
                for (int k : queue_)
                    if (slots_[k].state == 1) slots_[k].state = 0;
                queue_.clear();
                cv_done_.wait(lk, [&] {
                    for (const TileSlot &sl : slots_) if (sl.state == 2) return false;
                    return true;
                });
            }
            for (int k : order) {
                if (k < sync_first || k > sync_last) continue;
                int st = slot_state(k);
                if (st == 4) continue;
                if (st == 0) {
                    std::shared_ptr<ow::TileGeom> g = std::make_shared<ow::TileGeom>();
                    double a0 = now_ms();
                    world_.build_tile_geom(k, *g);
                    double ms = now_ms() - a0;
                    int bytes = g->size_bytes();
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        slots_[k].geom = g;
                        slots_[k].bytes = bytes;
                        slots_[k].build_ms = ms;
                        slots_[k].state = 3;
                        tiles_built_total_++;
                    }
                    st = 3;
                }
                if (st == 3) {
                    finish_integration(k);
                } else if (st == 5) {
                    while (!integrate_step(k)) {}
                }
            }
            for (int k = 0; k < nt; ++k) {
                if (k >= keep_first && k <= keep_last) continue;
                int st = slot_state(k);
                if (st == 4 || st == 3 || st == 1 || st == 5) unload_slot(k);
            }
        }

        // 1. Queue missing wanted tiles (highest priority at the front).
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (int k : queue_)
                if (slots_[k].state == 1 && (k < keep_first || k > keep_last)) slots_[k].state = 0;
            std::vector<int> missing;
            for (int k : order)
                if (slots_[k].state == 0) missing.push_back(k);
            for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
                int k = *it;
                slots_[k].state = 1;
                queue_.push_front(k);
            }
            cv_.notify_all();
        }

        // 2. Turn ready tile geometry into Godot meshes, a few mesh groups at
        //    a time under the frame budget. Every tile obeys the budget, so a
        //    tile that becomes ready never makes one long frame. Tiles ahead
        //    integrate first and have hundreds of metres of lead time.
        for (int k : order) {
            int st = slot_state(k);
            if (st != 3 && st != 5) continue;
            if ((now_ms() - t0) >= budget_ms_) break;
            if (st == 3) start_integration(k);
            double i0 = now_ms();
            bool done = false;
            for (;;) {
                done = integrate_step(k);
                if (done) break;
                if ((now_ms() - t0) >= budget_ms_) break;
            }
            double dt = now_ms() - i0;
            last_integrate_ms_ = dt;
            if (dt > max_integrate_ms_) max_integrate_ms_ = dt;
            if (!done) break; // budget used: continue this tile on the next frame
        }

        // 3. The tile the train is on must never be missing. It was queued
        //    ahead of the train and integrated first, so this is a safety net.
        enforce_loaded(cur);

        // 4. Unload tiles outside the keep window (hysteresis behind/ahead).
        for (int k = 0; k < nt; ++k) {
            if (k >= keep_first && k <= keep_last) continue;
            int st = slot_state(k);
            if (st == 4 || st == 3 || st == 1 || st == 5) unload_slot(k);
        }
        // Built frontier ahead of the train: end of the contiguous stretch of ready
        // or loaded tiles that starts at the train's tile and goes forward.
        {
            std::lock_guard<std::mutex> lk(mu_);
            int k = cur;
            while (k < nt) {
                int st = slots_[k].state;
                if (st != 3 && st != 4 && st != 5) break;
                ++k;
            }
            double end_s = S0 + (double)k * L;
            if (end_s > built_end_s_) built_end_s_ = end_s;
            double ahead_m = end_s - s;
            if (ahead_m > max_ahead_m_) max_ahead_m_ = ahead_m;
        }
        finish_update(t0);
    }

    // Geometric seam audit at the boundary before tile k (boundary s =
    // tile_start + k * tile_len). Builds both tiles from the core and counts
    // vertices that both tiles share at exactly the same position. A shared
    // ground row is always present; a shared ballast and rail ring is present
    // where a track crosses the boundary. If the tiles match, max_error_m is 0
    // and there is no gap or doubled geometry at the join.
    Dictionary seam_check(int k) const {
        Dictionary d;
        if (!built_ || k < 1 || k >= world_.tile_count()) return d;
        ow::TileGeom lo, hi;
        world_.build_tile_geom(k - 1, lo);
        world_.build_tile_geom(k, hi);
        auto shared = [](const std::vector<float> &a, const std::vector<float> &b, double &max_err) {
            using Key = std::array<long long, 3>;
            std::map<Key, std::array<double, 3>> ma;
            for (size_t i = 0; i + 2 < a.size(); i += 3) {
                Key key{(long long)std::llround(a[i] * 10000.0), (long long)std::llround(a[i + 1] * 10000.0),
                        (long long)std::llround(a[i + 2] * 10000.0)};
                ma[key] = {a[i], a[i + 1], a[i + 2]};
            }
            int n = 0;
            max_err = 0.0;
            for (size_t i = 0; i + 2 < b.size(); i += 3) {
                Key key{(long long)std::llround(b[i] * 10000.0), (long long)std::llround(b[i + 1] * 10000.0),
                        (long long)std::llround(b[i + 2] * 10000.0)};
                auto it = ma.find(key);
                if (it == ma.end()) continue;
                n++;
                double e = std::max({std::fabs(it->second[0] - b[i]), std::fabs(it->second[1] - b[i + 1]),
                                     std::fabs(it->second[2] - b[i + 2])});
                if (e > max_err) max_err = e;
            }
            return n;
        };
        double eg = 0, eb = 0, er = 0, es = 0;
        const int gs = shared(lo.ground.pos, hi.ground.pos, eg);
        const int bs = shared(lo.ballast.pos, hi.ballast.pos, eb);
        const int rs = shared(lo.rails.pos, hi.rails.pos, er);
        const int ss = shared(lo.sleepers.pos, hi.sleepers.pos, es);
        const double max_err = std::max(std::max(eg, eb), std::max(er, es));
        d["boundary_s"] = world_.tile_start() + k * world_.tile_len();
        d["tile_lo"] = k - 1;
        d["tile_hi"] = k;
        d["ground_shared"] = gs;
        d["ballast_shared"] = bs;
        d["rails_shared"] = rs;
        d["sleepers_shared"] = ss;
        d["track_crosses"] = (bs > 0 || rs > 0);
        d["max_error_m"] = max_err;
        d["ok"] = (gs > 0 && max_err < 1e-5);
        return d;
    }

    Dictionary stream_stats() const {
        Dictionary d;
        Array loaded, queued, building, ready, integrating, tiles;
        long long loaded_bytes = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            const double S0 = world_.tile_start();
            const double L = world_.tile_len();
            for (int k = 0; k < (int)slots_.size(); ++k) {
                const TileSlot &sl = slots_[k];
                int st = sl.state;
                if (st == 0) continue;
                if (st == 4) { loaded.append(k); loaded_bytes += sl.bytes; }
                else if (st == 1) queued.append(k);
                else if (st == 2) { building.append(k); queued.append(k); }
                else if (st == 3) { ready.append(k); queued.append(k); }
                else if (st == 5) integrating.append(k);
                Dictionary o;
                o["index"] = k;
                o["s0"] = S0 + k * L;
                o["s1"] = S0 + (k + 1) * L;
                o["state"] = state_name(st);
                o["bytes"] = sl.bytes;
                o["build_ms"] = sl.build_ms;
                tiles.append(o);
            }
        }
        d["s"] = last_s_;
        d["tile_len"] = world_.tile_len();
        d["tile_start"] = world_.tile_start();
        d["tile_count"] = world_.tile_count();
        d["window_first"] = window_first_;
        d["window_last"] = window_last_;
        d["behind"] = behind_;
        d["ahead"] = ahead_;
        d["hysteresis"] = hyst_;
        d["budget_ms"] = budget_ms_;
        d["worker_threads"] = worker_count_;
        d["tiles_loaded"] = loaded;
        d["tiles_queued"] = queued;
        d["tiles_building"] = building;
        d["tiles_ready"] = ready;
        d["tiles_integrating"] = integrating;
        d["integrating_count"] = (int)integrating.size();
        d["loaded_count"] = (int)loaded.size();
        d["queued_count"] = (int)queued.size();
        d["building_count"] = (int)building.size();
        d["ready_count"] = (int)ready.size();
        d["loaded_bytes"] = (double)loaded_bytes;
        d["loaded_mb"] = (double)loaded_bytes / (1024.0 * 1024.0);
        d["peak_loaded_mb"] = (double)peak_loaded_bytes_ / (1024.0 * 1024.0);
        d["rss_mb"] = rss_mb();
        d["tiles_built_total"] = (int64_t)tiles_built_total_;
        d["tiles_unloaded_total"] = (int64_t)tiles_unloaded_total_;
        d["updates"] = (int64_t)updates_;
        d["last_update_ms"] = last_update_ms_;
        d["max_update_ms"] = max_update_ms_;
        d["last_integrate_ms"] = last_integrate_ms_;
        d["max_stage_ms"] = max_stage_ms_;
        d["max_stage_index"] = max_stage_index_;
        d["max_integrate_ms"] = max_integrate_ms_;
        d["initial_load_ms"] = initial_load_ms_;
        d["first_built_end_s"] = initial_sync_end_s_;
        d["first_built_ahead_m"] = initial_sync_end_s_ - start_s_;
        d["built_end_s"] = built_end_s_;
        d["max_ahead_m"] = max_ahead_m_;
        d["tile_info"] = tiles;
        return d;
    }

    void queue_osm_tile(int index, const String &path, double lat0, double lon0, double lat1, double lon1) {
        CharString cs = path.utf8();
        world_.queue_osm_tile(index, cs.get_data(), lat0, lon0, lat1, lon1);
    }
    int osm_tiles_applied() const { return world_.osm_tiles_applied(); }
    int osm_tiles_pending() const { return world_.osm_tiles_pending(); }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("set_material", "name", "mat"), &OWWorld::set_material);
        ClassDB::bind_method(D_METHOD("set_tree_meshes", "meshes"), &OWWorld::set_tree_meshes);
        ClassDB::bind_method(D_METHOD("set_bush_meshes", "meshes"), &OWWorld::set_bush_meshes);
        ClassDB::bind_method(D_METHOD("set_grass_meshes", "meshes"), &OWWorld::set_grass_meshes);
        ClassDB::bind_method(D_METHOD("tree_info"), &OWWorld::tree_info);
        ClassDB::bind_method(D_METHOD("build", "cache_dir", "area", "lat", "lon", "heading_deg", "opts"), &OWWorld::build);
        ClassDB::bind_method(D_METHOD("build_async", "cache_dir", "area", "lat", "lon", "heading_deg", "opts"), &OWWorld::build_async);
        ClassDB::bind_method(D_METHOD("build_progress"), &OWWorld::build_progress);
        ClassDB::bind_method(D_METHOD("last_error"), &OWWorld::last_error);
        ClassDB::bind_method(D_METHOD("is_built"), &OWWorld::is_built);
        ClassDB::bind_method(D_METHOD("lineside_note"), &OWWorld::lineside_note);
        ClassDB::bind_method(D_METHOD("lineside_info"), &OWWorld::lineside_info);
        ClassDB::bind_method(D_METHOD("stations_snapshot"), &OWWorld::stations_snapshot);
        ClassDB::bind_method(D_METHOD("station_curve", "station_index", "platform_index"), &OWWorld::station_curve);
        ClassDB::bind_method(D_METHOD("start_platform"), &OWWorld::start_platform);
        ClassDB::bind_method(D_METHOD("scenery_info"), &OWWorld::scenery_info);
        ClassDB::bind_method(D_METHOD("stats"), &OWWorld::stats);
        ClassDB::bind_method(D_METHOD("source_report"), &OWWorld::source_report);
        ClassDB::bind_method(D_METHOD("nwr_note"), &OWWorld::nwr_note);
        ClassDB::bind_method(D_METHOD("speed_report"), &OWWorld::speed_report);
        ClassDB::bind_method(D_METHOD("gradient_report"), &OWWorld::gradient_report);
        ClassDB::bind_method(D_METHOD("route_speed_profile"), &OWWorld::route_speed_profile);
        ClassDB::bind_method(D_METHOD("route_grade_profile"), &OWWorld::route_grade_profile);
        ClassDB::bind_method(D_METHOD("rail_point", "s", "lateral", "above_rail"), &OWWorld::rail_point);
        ClassDB::bind_method(D_METHOD("rail_level", "s"), &OWWorld::rail_level);
        ClassDB::bind_method(D_METHOD("ground_height", "x", "z"), &OWWorld::ground_height);
        ClassDB::bind_method(D_METHOD("natural_height", "x", "z"), &OWWorld::natural_height);
        ClassDB::bind_method(D_METHOD("ground_base", "x", "z"), &OWWorld::ground_base);
        ClassDB::bind_method(D_METHOD("pad_check"), &OWWorld::pad_check);
        ClassDB::bind_method(D_METHOD("curve_proof", "s0", "s1"), &OWWorld::curve_proof);
        ClassDB::bind_method(D_METHOD("route_length"), &OWWorld::route_length);
        ClassDB::bind_method(D_METHOD("route_first_s"), &OWWorld::route_first_s);
        ClassDB::bind_method(D_METHOD("route_last_s"), &OWWorld::route_last_s);
        ClassDB::bind_method(D_METHOD("route_polyline", "step", "lateral", "above_rail"), &OWWorld::route_polyline);
        ClassDB::bind_method(D_METHOD("update_stream", "s", "flush", "dir"), &OWWorld::update_stream, DEFVAL(false), DEFVAL(1.0));
        ClassDB::bind_method(D_METHOD("stream_stats"), &OWWorld::stream_stats);
        ClassDB::bind_method(D_METHOD("seam_check", "tile"), &OWWorld::seam_check);
        ClassDB::bind_method(D_METHOD("tile_count"), &OWWorld::tile_count);
        ClassDB::bind_method(D_METHOD("tile_len"), &OWWorld::tile_len);
        ClassDB::bind_method(D_METHOD("tile_start"), &OWWorld::tile_start);
        ClassDB::bind_method(D_METHOD("tile_of_s", "s"), &OWWorld::tile_of_s);
        ClassDB::bind_method(D_METHOD("route_s_near", "x", "z", "max_dist"), &OWWorld::route_s_near);
        ClassDB::bind_method(D_METHOD("set_tile_override", "tile", "mask"), &OWWorld::set_tile_override);
        ClassDB::bind_method(D_METHOD("clear_tile_overrides"), &OWWorld::clear_tile_overrides);
        ClassDB::bind_method(D_METHOD("tile_override_mask", "tile"), &OWWorld::tile_override_mask);
        ClassDB::bind_method(D_METHOD("queue_osm_tile", "index", "path", "lat0", "lon0", "lat1", "lon1"), &OWWorld::queue_osm_tile);
        ClassDB::bind_method(D_METHOD("osm_tiles_applied"), &OWWorld::osm_tiles_applied);
        ClassDB::bind_method(D_METHOD("osm_tiles_pending"), &OWWorld::osm_tiles_pending);
    }

private:
    struct TileSlot {
        int index = -1;
        // 0 empty, 1 queued, 2 building, 3 ready (geometry built, not yet a mesh),
        // 4 loaded, 5 integrating (mesh creation spread over frames under budget)
        int state = 0;
        std::shared_ptr<ow::TileGeom> geom;
        Node3D *node = nullptr;
        std::vector<std::pair<MeshInstance3D *, std::string>> instances;
        int bytes = 0;
        double build_ms = 0.0;
        int stage = 0;
        int sub = 0;
    };

    static const char *state_name(int st) {
        switch (st) {
            case 1: return "queued";
            case 2: return "building";
            case 3: return "ready";
            case 4: return "loaded";
            case 5: return "integrating";
            default: return "empty";
        }
    }

    static void read_opt(const Dictionary &d, const char *key, double &out) {
        if (d.has(key)) out = (double)d[key];
    }

    double rss_mb() const {
#ifdef _WIN32
        return 0.0;  // Windows has no /proc; the proof tools read memory on Linux.
#else
        FILE *fp = std::fopen("/proc/self/statm", "r");
        if (!fp) return 0.0;
        long long size = 0, resident = 0;
        int n = std::fscanf(fp, "%lld %lld", &size, &resident);
        std::fclose(fp);
        if (n != 2) return 0.0;
        long page = sysconf(_SC_PAGESIZE);
        if (page <= 0) page = 4096;
        return (double)resident * (double)page / (1024.0 * 1024.0);
#endif
    }

    int slot_state(int k) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (k < 0 || k >= (int)slots_.size()) return 0;
        return slots_[k].state;
    }

    void finish_update(double t0) {
        double ms = now_ms() - t0;
        last_update_ms_ = ms;
        if (ms > max_update_ms_) max_update_ms_ = ms;
        updates_++;
    }

    void worker_loop() {
        for (;;) {
            int k = -1;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [this] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                bool found = false;
                while (!queue_.empty()) {
                    int cand = queue_.front();
                    queue_.pop_front();
                    if (cand >= 0 && cand < (int)slots_.size() && slots_[cand].state == 1) {
                        slots_[cand].state = 2;
                        k = cand;
                        found = true;
                        break;
                    }
                }
                if (!found) continue;
            }
            std::shared_ptr<ow::TileGeom> g = std::make_shared<ow::TileGeom>();
            double a0 = now_ms();
            world_.build_tile_geom(k, *g);
            double ms = now_ms() - a0;
            const int bytes = g->size_bytes();
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (stop_) return;
                slots_[k].geom = g;
                slots_[k].build_ms = ms;
                slots_[k].bytes = bytes;
                slots_[k].state = 3;
                tiles_built_total_++;
            }
            cv_done_.notify_all();
        }
    }

    Ref<Material> default_material(const std::string &key) {
        auto it = defaults_.find(key);
        if (it != defaults_.end()) return it->second;
        Ref<StandardMaterial3D> m = default_col_material(key);
        defaults_[key] = m;
        return m;
    }

    void apply_material(MeshInstance3D *mi, const std::string &key) {
        auto it = materials_.find(key);
        if (it != materials_.end() && it->second.is_valid()) {
            mi->set_material_override(it->second);
            return;
        }
        if (is_lineside_key(key)) mi->set_material_override(default_material(key));
    }

    void add_buf_mesh(Node3D *root, TileSlot &sl, const char *node_name, const ow::MeshBuf &buf, const char *mat_key, int chunk = 0, int chunks = 1) {
        if (buf.idx.empty()) return;
        Ref<ArrayMesh> mesh = chunks > 1 ? make_mesh_chunk(buf, chunk, chunks) : make_mesh(buf);
        MeshInstance3D *mi = memnew(MeshInstance3D);
        String nm(node_name);
        if (chunks > 1) nm += String("_") + String::num_int64(chunk);
        mi->set_name(nm);
        mi->set_mesh(mesh);
        std::string key(mat_key);
        apply_material(mi, key);
        // The ground mesh does not cast shadows: on gentle slopes the shadow
        // map's own texels make contour bands (a terracing look), so it only
        // receives the shadows of buildings, trees and lineside objects.
        if (key == "ground") mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        root->add_child(mi);
        sl.instances.push_back({mi, key});
        mat_nodes_[key].push_back(mi);
    }

    // One MultiMesh per plant prototype for one tile. The instance transform
    // carries position, turn and size; the custom data carries the foliage tint
    // (rgb) and the shape seed (a). Materials live on the shared prototype
    // surfaces, so no per-instance material override is needed.
    void add_plant_instances(Node3D *root, const std::vector<owx::TreeInstance> &plants,
                             const Ref<Mesh> *meshes, int nproto,
                             const char *const *node_names, const char *name_prefix) {
        if (plants.empty()) return;
        for (int proto = 0; proto < nproto; ++proto) {
            if (!meshes[proto].is_valid()) continue;
            int n = 0;
            for (const owx::TreeInstance &t : plants)
                if (t.proto == proto) ++n;
            if (n <= 0) continue;
            Ref<MultiMesh> mm;
            mm.instantiate();
            mm->set_transform_format(MultiMesh::TRANSFORM_3D);
            mm->set_use_colors(false);
            mm->set_use_custom_data(true);
            mm->set_mesh(meshes[proto]);
            mm->set_instance_count(n);
            int i = 0;
            for (const owx::TreeInstance &t : plants) {
                if (t.proto != proto) continue;
                const float c = std::cos(t.yaw), s = std::sin(t.yaw);
                // Columns: X = turned width, Y = height, Z = turned depth.
                Basis b(Vector3(c * t.width, 0.0f, -s * t.width), Vector3(0.0f, t.height, 0.0f),
                        Vector3(s * t.width, 0.0f, c * t.width));
                mm->set_instance_transform(i, Transform3D(b, Vector3(t.x, t.y, t.z)));
                mm->set_instance_custom_data(i, Color(t.r, t.g, t.b, t.seed));
                ++i;
            }
            MultiMeshInstance3D *mi = memnew(MultiMeshInstance3D);
            mi->set_name(String(name_prefix) + String(node_names[proto]));
            mi->set_multimesh(mm);
            root->add_child(mi);
        }
    }

    void add_tree_instances(Node3D *root, const std::vector<owx::TreeInstance> &trees) {
        static const char *const names[2] = {"Broadleaf", "Conifer"};
        add_plant_instances(root, trees, tree_meshes_, 2, names, "SceneryTrees");
    }
    void add_bush_instances(Node3D *root, const std::vector<owx::TreeInstance> &bushes) {
        static const char *const names[3] = {"Shrub", "Gorse", "Bramble"};
        add_plant_instances(root, bushes, bush_meshes_, 3, names, "SceneryBushes");
    }
    void add_grass_instances(Node3D *root, const std::vector<owx::TreeInstance> &grass) {
        static const char *const names[2] = {"Tuft", "Clump"};
        add_plant_instances(root, grass, grass_meshes_, 2, names, "SceneryGrass");
    }

    void add_col_mesh(Node3D *root, TileSlot &sl, const char *node_name, const owx::MeshData &buf, const char *mat_key, int chunk = 0, int chunks = 1) {
        if (buf.idx.empty()) return;
        std::string key(mat_key);
        Ref<ArrayMesh> mesh = chunks > 1 ? make_col_mesh_chunk(buf, key == "sc_water", chunk, chunks) : make_col_mesh(buf, key == "sc_water");
        MeshInstance3D *mi = memnew(MeshInstance3D);
        String nm(node_name);
        if (chunks > 1) nm += String("_") + String::num_int64(chunk);
        mi->set_name(nm);
        mi->set_mesh(mesh);
        apply_material(mi, key);
        root->add_child(mi);
        sl.instances.push_back({mi, key});
        mat_nodes_[key].push_back(mi);
    }

    // One text label on each station name board, on the track side of the panel.
    void add_board_label(Node3D *root, const owx::Board &b) {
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
        root->add_child(lb);
    }

    // ---- main-thread tile integration in small stages -----------------------
    // Each stage makes one Godot mesh (or the station labels) from the tile
    // geometry. Stages run under the per-frame budget, so a tile never causes
    // a long frame just because it became ready.
    static size_t stage_index_count(int stage, const ow::TileGeom &g) {
        switch (stage) {
            case 0: return g.ground.idx.size();
            case 1: return g.ground_shell.idx.size();
            case 2: return g.ballast.idx.size();
            case 3: return g.sleepers.idx.size();
            case 4: return g.rails.idx.size();
            case 5: return g.steel.idx.size();
            case 6: return g.buffers.idx.size();
            case 7: return g.road.idx.size();
            case 8: return g.ramp.idx.size();
            case 9: return g.deck.idx.size();
            case 10: return g.platform.idx.size();
            case 11: return g.safety.idx.size();
            case 12: return g.board.idx.size();
            case 13: return g.bridge.idx.size();
            case 14: return g.subway.idx.size();
            case 15: return g.s_building.idx.size();
            case 16: return g.s_signal.idx.size();
            case 17: return g.s_tree.idx.size();
            case 18: return g.s_bush.idx.size();
            case 19: return g.s_barrier.idx.size();
            case 20: return g.s_water.idx.size();
            case 21: return g.s_road.idx.size();
            case 22: return g.s_structure.idx.size();
            case 23: return g.s_tunnel.idx.size();
            default: return 0;
        }
    }

    void start_integration(int k) {
        std::lock_guard<std::mutex> lk(mu_);
        if (k < 0 || k >= (int)slots_.size()) return;
        if (slots_[k].state == 3) {
            slots_[k].state = 5;
            slots_[k].stage = 0;
            slots_[k].sub = 0;
        }
    }

    // While the loading screen is up, integrate tile meshes under a small
    // per-frame budget so the window stays responsive.
    void loading_step() {
        const double t0 = now_ms();
        const double budget = 6.0;
        for (int k : load_order_) {
            int st = slot_state(k);
            if (st == 4) continue;
            if (st == 0) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    if (k >= 0 && k < (int)slots_.size() && slots_[k].state == 0) {
                        slots_[k].state = 1;
                        queue_.push_back(k);
                    }
                }
                cv_.notify_all();
                st = slot_state(k);
            }
            if (worker_count_ <= 0 && (st == 1 || st == 2)) {
                enforce_loaded(k);
            } else {
                if (st == 3) start_integration(k);
                if (slot_state(k) == 5) {
                    for (;;) {
                        bool done = integrate_step(k);
                        if (done) break;
                        if (now_ms() - t0 >= budget) return;
                    }
                }
            }
            if (now_ms() - t0 >= budget) return;
        }
    }

    // Do one stage of tile k. Returns true when the tile is fully loaded.
    bool integrate_step(int k) {
        std::shared_ptr<ow::TileGeom> g;
        int stage = 0;
        int sub = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (k < 0 || k >= (int)slots_.size()) return true;
            if (slots_[k].state == 4) return true;
            if (slots_[k].state != 5) return false;
            g = slots_[k].geom;
            stage = slots_[k].stage;
            sub = slots_[k].sub;
        }
        TileSlot &sl = slots_[k];
        if (!g) {
            std::lock_guard<std::mutex> lk(mu_);
            sl.state = 0;
            sl.stage = 0;
            sl.sub = 0;
            return true;
        }
        if (sl.node == nullptr) {
            Node3D *root = memnew(Node3D);
            root->set_name(String("Tile_") + String::num_int64(k));
            add_child(root);
            sl.node = root;
            sl.bytes = g->size_bytes();
        }
        Node3D *root = sl.node;
        // Plants are one MultiMesh per prototype, never split into chunks.
        const int chunks = (stage == 17 || stage == 18 || stage == 24) ? 1 : (int)chunk_count_for_indices(stage_index_count(stage, *g));
        double stage_t0 = now_ms();
        switch (stage) {
            case 0: add_buf_mesh(root, sl, "Ground", g->ground, "ground", sub, chunks); break;
            case 1: add_buf_mesh(root, sl, "GroundShell", g->ground_shell, "ground", sub, chunks); break;
            case 2: add_buf_mesh(root, sl, "Ballast", g->ballast, "ballast", sub, chunks); break;
            case 3: add_buf_mesh(root, sl, "Sleepers", g->sleepers, "sleeper", sub, chunks); break;
            case 4: add_buf_mesh(root, sl, "Rails", g->rails, "rail", sub, chunks); break;
            case 5: add_buf_mesh(root, sl, "Steel", g->steel, "steel", sub, chunks); break;
            case 6: add_buf_mesh(root, sl, "Buffers", g->buffers, "buffer", sub, chunks); break;
            case 7: add_col_mesh(root, sl, "RoadApproaches", g->road, "road", sub, chunks); break;
            case 8: add_col_mesh(root, sl, "RoadRamps", g->ramp, "ramp", sub, chunks); break;
            case 9: add_col_mesh(root, sl, "CrossingDecks", g->deck, "deck", sub, chunks); break;
            case 10: add_col_mesh(root, sl, "Platforms", g->platform, "platform", sub, chunks); break;
            case 11: add_col_mesh(root, sl, "SafetyLines", g->safety, "safety", sub, chunks); break;
            case 12: add_col_mesh(root, sl, "StationBoards", g->board, "board", sub, chunks); break;
            case 13: add_col_mesh(root, sl, "Footbridges", g->bridge, "bridge", sub, chunks); break;
            case 14: add_col_mesh(root, sl, "Subways", g->subway, "subway", sub, chunks); break;
            // Scenery (godot/scenery): buildings, signals, vegetation, barriers, water,
            // roads and rail structures, all vertex coloured, per tile.
            case 15: add_col_mesh(root, sl, "SceneryBuildings", g->s_building, "sc_building", sub, chunks); break;
            case 16: add_col_mesh(root, sl, "ScenerySignals", g->s_signal, "sc_signal", sub, chunks); break;
            case 17:
                if (!g->s_trees.empty()) add_tree_instances(root, g->s_trees);
                else add_col_mesh(root, sl, "SceneryTrees", g->s_tree, "sc_tree", sub, chunks);
                break;
            case 18:
                if (!g->s_bushes.empty()) add_bush_instances(root, g->s_bushes);
                else add_col_mesh(root, sl, "SceneryBushes", g->s_bush, "sc_bush", sub, chunks);
                break;
            case 19: add_col_mesh(root, sl, "SceneryBarriers", g->s_barrier, "sc_barrier", sub, chunks); break;
            case 20: add_col_mesh(root, sl, "SceneryWater", g->s_water, "sc_water", sub, chunks); break;
            case 21: add_col_mesh(root, sl, "SceneryRoads", g->s_road, "sc_road", sub, chunks); break;
            case 22: add_col_mesh(root, sl, "SceneryStructures", g->s_structure, "sc_structure", sub, chunks); break;
            case 23: add_col_mesh(root, sl, "TunnelLining", g->s_tunnel, "sc_tunnel", sub, chunks); break;
            case 24:
                if (sub == 0) {
                    if (!g->s_grass.empty()) add_grass_instances(root, g->s_grass);
                    for (int bi : g->boards)
                        if (bi >= 0 && bi < (int)world_.boards.size()) add_board_label(root, world_.boards[bi]);
                }
                break;
            default: break;
        }
        double stage_ms = now_ms() - stage_t0;
        if (stage_ms > max_stage_ms_) {
            max_stage_ms_ = stage_ms;
            max_stage_index_ = stage * 100 + sub;
        }
        if (sub + 1 < chunks) {
            sl.sub = sub + 1;
            return false;
        }
        sl.sub = 0;
        stage++;
        if (stage >= 25) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                sl.stage = 25;
                sl.geom.reset();
                sl.state = 4;
                loaded_bytes_ += sl.bytes;
                if (loaded_bytes_ > peak_loaded_bytes_) peak_loaded_bytes_ = loaded_bytes_;
            }
            return true;
        }
        sl.stage = stage;
        return false;
    }

    void finish_integration(int k) {
        start_integration(k);
        while (!integrate_step(k)) {}
    }

    void unload_slot(int k) {
        if (k < 0 || k >= (int)slots_.size()) return;
        Node3D *node = nullptr;
        std::vector<std::pair<MeshInstance3D *, std::string>> inst;
        int bytes = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            TileSlot &sl = slots_[k];
            if (sl.state == 2) return; // still building on a worker; unload on a later update
            if (sl.state == 1) { sl.state = 0; return; }
            if (sl.state == 3) { sl.geom.reset(); sl.bytes = 0; sl.build_ms = 0; sl.state = 0; return; }
            // State 4 is a loaded tile; state 5 is a tile left mid-integration
            // (part of its meshes exist, buildings may not yet). Both are
            // discarded here so a tile that leaves the window frees its node,
            // geometry and memory at once instead of staying stuck in state 5
            // until the train returns.
            const bool was_loaded = sl.state == 4;
            if (!was_loaded && sl.state != 5) return;
            node = sl.node;
            sl.node = nullptr;
            inst.swap(sl.instances);
            bytes = was_loaded ? sl.bytes : 0; // a part-built tile was not counted in loaded_bytes_
            sl.bytes = 0;
            sl.build_ms = 0;
            sl.stage = 0;
            sl.sub = 0;
            sl.geom.reset();
            sl.state = 0;
            if (was_loaded) tiles_unloaded_total_++;
        }
        loaded_bytes_ -= bytes;
        if (loaded_bytes_ < 0) loaded_bytes_ = 0;
        for (auto &pr : inst) {
            auto it = mat_nodes_.find(pr.second);
            if (it != mat_nodes_.end()) {
                std::vector<MeshInstance3D *> &v = it->second;
                v.erase(std::remove(v.begin(), v.end(), pr.first), v.end());
            }
        }
        if (node) {
            if (node->get_parent() == this) remove_child(node);
            memdelete(node);
        }
    }

    // Block until tile k is loaded (build it here if no worker finished it).
    void enforce_loaded(int k) {
        for (;;) {
            int st;
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (k < 0 || k >= (int)slots_.size()) return;
                st = slots_[k].state;
                if (st == 1) { slots_[k].state = 0; st = 0; } // worker will skip the stale queue entry
            }
            if (st == 4) return;
            if (st == 3) { finish_integration(k); return; }
            if (st == 5) { while (!integrate_step(k)) {} return; }
            if (st == 2) {
                std::unique_lock<std::mutex> lk(mu_);
                cv_done_.wait(lk, [&] { return slots_[k].state != 2; });
                continue;
            }
            std::shared_ptr<ow::TileGeom> g = std::make_shared<ow::TileGeom>();
            double a0 = now_ms();
            world_.build_tile_geom(k, *g);
            double ms = now_ms() - a0;
            int bytes = g->size_bytes();
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (slots_[k].state != 0) continue; // someone else started it; re-evaluate
                slots_[k].geom = g;
                slots_[k].bytes = bytes;
                slots_[k].build_ms = ms;
                slots_[k].state = 3;
                tiles_built_total_++;
            }
            continue;
        }
    }

    // Stop the workers and free the stream state. delete_nodes=true is used
    // when build() rebuilds a world that is still in the scene; the destructor
    // passes false and lets the Node3D destructor free the tile children.
    void shutdown(bool delete_nodes) {
        if (build_thread_.joinable()) build_thread_.join();
        {
            std::lock_guard<std::mutex> lk(prog_mu_);
            async_active_ = false;
            build_finished_ = false;
            build_ok_ = false;
            prepare_handled_ = false;
            loading_ = false;
            load_order_.clear();
            load_total_ = 0;
            load_done_ = 0;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
            cv_.notify_all();
        }
        for (std::thread &t : workers_)
            if (t.joinable()) t.join();
        workers_.clear();
        std::vector<Node3D *> nodes;
        {
            std::lock_guard<std::mutex> lk(mu_);
            queue_.clear();
            for (TileSlot &sl : slots_) {
                if (sl.node) {
                    nodes.push_back(sl.node);
                    sl.node = nullptr;
                }
                sl.instances.clear();
                sl.geom.reset();
                sl.stage = 0;
                sl.sub = 0;
            }
            slots_.clear();
            stop_ = false;
            tiles_built_total_ = 0;
            tiles_unloaded_total_ = 0;
        }
        if (delete_nodes && is_inside_tree()) {
            for (Node3D *n : nodes) {
                if (!n) continue;
                if (n->get_parent() == this) remove_child(n);
                memdelete(n);
            }
        }
        mat_nodes_.clear();
        loaded_bytes_ = 0;
        peak_loaded_bytes_ = 0;
        initial_load_ms_ = 0.0;
        sync_recorded_ = false;
        initial_sync_end_s_ = 0.0;
        built_end_s_ = 0.0;
        max_ahead_m_ = 0.0;
        start_s_ = 0.0;
        built_ = false;
        world_.reset();
    }

    ow::World world_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable cv_done_;
    std::deque<int> queue_;
    std::vector<std::thread> workers_;
    bool stop_ = false;
    bool built_ = false;
    int worker_count_ = 2;
    std::vector<TileSlot> slots_;
    std::set<int> invalid_tiles_; // dirty after a route data tile was applied

    std::map<std::string, Ref<Material>> materials_;
    std::map<std::string, Ref<StandardMaterial3D>> defaults_;
    Ref<Mesh> tree_meshes_[2];   // shared tree prototypes: [0] broadleaf, [1] conifer
    Ref<Mesh> bush_meshes_[3];   // shared bush prototypes: shrub, gorse, bramble
    Ref<Mesh> grass_meshes_[2];  // shared grass prototypes: tuft, clump
    std::map<std::string, std::vector<MeshInstance3D *>> mat_nodes_;

    // Streaming window (metres along the route, relative to the train front).
    double behind_ = 650.0;
    double ahead_ = 1650.0;
    double hyst_ = 300.0;
    double budget_ms_ = 4.0;
    double last_s_ = 0.0;
    int window_first_ = 0;
    int window_last_ = 0;
    long long loaded_bytes_ = 0;
    mutable long long peak_loaded_bytes_ = 0;
    long long tiles_built_total_ = 0;
    long long tiles_unloaded_total_ = 0;
    long long updates_ = 0;
    double last_update_ms_ = 0.0;
    double max_update_ms_ = 0.0;
    double last_integrate_ms_ = 0.0;
    double max_integrate_ms_ = 0.0;
    double max_stage_ms_ = 0.0;
    int max_stage_index_ = -1;
    double initial_load_ms_ = 0.0;
    bool sync_recorded_ = false;
    double initial_sync_end_s_ = 0.0;  // end of the part built at START DRIVING
    double start_s_ = 0.0;
    double built_end_s_ = 0.0;         // furthest contiguous built end reached
    double max_ahead_m_ = 0.0;         // furthest built end ahead of the train
    String error_;

    // Async build (loading screen): the prepare pass runs on build_thread_, the
    // main thread polls build_progress() and integrates the first tiles.
    std::thread build_thread_;
    mutable std::mutex prog_mu_;
    bool async_active_ = false;
    bool build_finished_ = false;
    bool build_ok_ = false;
    std::string async_error_;
    std::string prog_stage_;
    std::string prog_detail_;
    double prog_phase_ = 0.0;
    bool prepare_handled_ = false;
    bool loading_ = false;
    std::vector<int> load_order_;
    int load_total_ = 0;
    int load_done_ = 0;
    int load_end_ = 0;
    double load_t0_ = 0.0;
    double load_s_ = 0.0;
};

void register_ow_map_class();
void register_ow_nwr_class();

void initialize_ow_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    ClassDB::register_class<OWWorld>();
    register_ow_map_class();
    register_ow_nwr_class();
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
