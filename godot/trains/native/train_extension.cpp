// Open World Train Sim: Godot 4 binding for the C++ train core.
//
// Classes exposed to Godot:
//   TrainCore   (Object)    catalog, build_train(), build_cab(), cab_info(), new_sim()
//   TrainModel  (Node3D)    one train consist: vehicle nodes, wheels, lettering
//   CabInterior (Node3D)    a driving cab: static interior, levers, needles, lamps
//   TrainSim    (RefCounted) the driving physics state for one train
#include "train_core.h"
#include "cab_data.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/label3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <gdextension_interface.h>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <cmath>
#include <vector>

using namespace godot;

namespace {

Vector3 v3(const tcore::V3& v) { return Vector3(v.x, v.y, v.z); }
Basis gb(const tcore::Basis& b) {
    return Basis(Vector3(b.x.x, b.x.y, b.x.z), Vector3(b.y.x, b.y.y, b.y.z), Vector3(b.z.x, b.z.y, b.z.z));
}

Ref<StandardMaterial3D> make_material(const tcore::MatDef& m) {
    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_name(String(m.name.c_str()));
    if (!m.rgba.empty()) {
        // Textured material: albedo texture, optional emission texture.
        Ref<Image> img;
        img.instantiate();
        PackedByteArray bytes;
        bytes.resize((int)m.rgba.size());
        memcpy(bytes.ptrw(), m.rgba.data(), m.rgba.size());
        img->set_data(m.tex_w, m.tex_h, false, Image::FORMAT_RGBA8, bytes);
        img->generate_mipmaps();
        Ref<ImageTexture> tex = ImageTexture::create_from_image(img);
        mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, tex);
        mat->set_albedo(Color(1, 1, 1, 1));
        mat->set_metallic(m.metallic);
        mat->set_roughness(m.roughness);
        mat->set_specular(0.55f);
        mat->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
        if (m.triplanar) {
            mat->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
            mat->set_uv1_scale(Vector3(2.5f, 2.5f, 2.5f));
            mat->set_uv1_triplanar_blend_sharpness(4.0f);
        }
        if (m.emissive > 0.0f) {
            mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
            mat->set_texture(BaseMaterial3D::TEXTURE_EMISSION, tex);
            mat->set_emission(Color(m.er, m.eg, m.eb));
            mat->set_emission_energy_multiplier(m.emissive);
        }
        mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
        if (m.blend) mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        if (m.name == "hst_body" || m.name == "mk3_body") {
            mat->set_feature(BaseMaterial3D::FEATURE_CLEARCOAT, true);
            mat->set_clearcoat(1.0f);
            mat->set_clearcoat_roughness(0.06f);
        }
        return mat;
    }
    mat->set_albedo(Color(m.r, m.g, m.b, m.opacity));
    mat->set_metallic(m.metallic);
    mat->set_roughness(m.roughness);
    mat->set_specular(0.55f);
    mat->set_specular_mode(BaseMaterial3D::SPECULAR_SCHLICK_GGX);
    if (m.emissive > 0.0f) {
        mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
        mat->set_emission(Color(m.r, m.g, m.b));
        mat->set_emission_energy_multiplier(m.emissive);
    }
    if (m.unlit) mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    if (m.opacity < 0.99f) {
        mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    }
    if (m.name == "glass") {
        // Vehicle glazing: dark dielectric with a smooth clear coat and a
        // Fresnel sky reflection.
        mat->set_specular(0.9f);
        mat->set_feature(BaseMaterial3D::FEATURE_RIM, true);
        mat->set_rim(0.25f);
        mat->set_feature(BaseMaterial3D::FEATURE_CLEARCOAT, true);
        mat->set_clearcoat(1.0f);
        mat->set_clearcoat_roughness(0.03f);
        mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    }
    if (m.name == "paint" || m.name == "stripe" || m.name == "accent" || m.name == "band" || m.name == "white" ||
        m.name == "cream") {
        // Livery paint gets a clear coat so the body catches light and sky.
        mat->set_feature(BaseMaterial3D::FEATURE_CLEARCOAT, true);
        mat->set_clearcoat(1.0f);
        mat->set_clearcoat_roughness(0.055f);
        mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    }
    return mat;
}

Ref<ArrayMesh> to_mesh(const tcore::MeshData& md) {
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    for (const auto& s : md.surfaces) {
        if (s.i.empty() || s.v.empty()) continue;
        PackedVector3Array verts;
        PackedVector3Array normals;
        PackedInt32Array idx;
        int n = (int)(s.v.size() / 6);
        verts.resize(n);
        normals.resize(n);
        for (int k = 0; k < n; k++) {
            verts.set(k, Vector3(s.v[k * 6], s.v[k * 6 + 1], s.v[k * 6 + 2]));
            normals.set(k, Vector3(s.v[k * 6 + 3], s.v[k * 6 + 4], s.v[k * 6 + 5]));
        }
        idx.resize((int)s.i.size());
        for (size_t k = 0; k < s.i.size(); k++) idx.set((int)k, (int32_t)s.i[k]);
        Array arrays;
        arrays.resize(Mesh::ARRAY_MAX);
        arrays[Mesh::ARRAY_VERTEX] = verts;
        arrays[Mesh::ARRAY_NORMAL] = normals;
        arrays[Mesh::ARRAY_INDEX] = idx;
        bool textured = s.mat >= 0 && s.mat < (int)md.mats.size() && !md.mats[s.mat].rgba.empty() &&
                        !md.mats[s.mat].triplanar;
        if (textured && (int)s.uv.size() >= n * 2) {
            PackedVector2Array uvs;
            uvs.resize(n);
            for (int k = 0; k < n; k++) uvs.set(k, Vector2(s.uv[k * 2], s.uv[k * 2 + 1]));
            arrays[Mesh::ARRAY_TEX_UV] = uvs;
        }
        mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
        int si = mesh->get_surface_count() - 1;
        if (s.mat >= 0 && s.mat < (int)md.mats.size()) {
            mesh->surface_set_material(si, make_material(md.mats[s.mat]));
        }
    }
    return mesh;
}

MeshInstance3D* mesh_instance(const tcore::MeshData& md, const String& name = String()) {
    MeshInstance3D* mi = memnew(MeshInstance3D);
    if (!name.is_empty()) mi->set_name(name);
    mi->set_mesh(to_mesh(md));
    return mi;
}

// Textured quad for a painted dial face (the Rust dial_face_image laid on the
// dial). Local X/Y span the face, UVs read left to right for the driver.
MeshInstance3D* face_instance(const tcore::CabFace& f) {
    float R = f.radius;
    PackedVector3Array verts;
    PackedVector3Array normals;
    PackedVector2Array uvs;
    PackedInt32Array idx;
    verts.resize(4);
    normals.resize(4);
    uvs.resize(4);
    verts.set(0, Vector3(-R, R, 0));
    verts.set(1, Vector3(R, R, 0));
    verts.set(2, Vector3(R, -R, 0));
    verts.set(3, Vector3(-R, -R, 0));
    for (int k = 0; k < 4; k++) normals.set(k, Vector3(0, 0, -1));
    // u grows toward local -X (the driver's right) so the painted captions read
    // the same way round as in the Rust mode.
    uvs.set(0, Vector2(1, 0));
    uvs.set(1, Vector2(0, 0));
    uvs.set(2, Vector2(0, 1));
    uvs.set(3, Vector2(1, 1));
    idx.resize(6);
    idx.set(0, 0);
    idx.set(1, 1);
    idx.set(2, 2);
    idx.set(3, 0);
    idx.set(4, 2);
    idx.set(5, 3);
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = verts;
    arrays[Mesh::ARRAY_NORMAL] = normals;
    arrays[Mesh::ARRAY_TEX_UV] = uvs;
    arrays[Mesh::ARRAY_INDEX] = idx;
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);

    Ref<Image> img;
    img.instantiate();
    PackedByteArray bytes;
    bytes.resize((int)f.rgba.size());
    memcpy(bytes.ptrw(), f.rgba.data(), f.rgba.size());
    img->set_data(f.size, f.size, false, Image::FORMAT_RGBA8, bytes);
    img->generate_mipmaps();
    Ref<ImageTexture> tex = ImageTexture::create_from_image(img);

    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_albedo(Color(1, 1, 1, 1));
    mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, tex);
    // Unshaded, like the Rust face material (albedo plus 0.55 emission):
    // the painted ink stays bright and the dial face stays dark at any light.
    mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    mat->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
    mesh->surface_set_material(0, mat);

    MeshInstance3D* mi = memnew(MeshInstance3D);
    mi->set_name(String("DialFace_") + String::utf8(f.key.c_str()));
    mi->set_mesh(mesh);
    mi->set_transform(Transform3D(gb(f.basis), v3(f.pivot)));
    return mi;
}

void add_text(Node3D* parent, const tcore::LabelDef& l, float pixel_size_scale = 1.0f) {
    if (l.text.empty()) return;
    Label3D* lab = memnew(Label3D);
    lab->set_text(String::utf8(l.text.c_str()));
    lab->set_font_size(64);
    // Cap height is about 48/64 of the font size.
    lab->set_pixel_size((double)l.height / (48.0 * pixel_size_scale));
    lab->set_modulate(Color(l.r, l.g, l.b, 1.0f));
    lab->set_outline_size(l.outline > 0.0f ? 8 : 0);
    lab->set_outline_modulate(Color(0, 0, 0, 0.8));
    lab->set_billboard_mode(BaseMaterial3D::BILLBOARD_DISABLED);
    lab->set_alpha_cut_mode(Label3D::ALPHA_CUT_DISABLED);
    lab->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
    lab->set_transform(Transform3D(gb(l.basis), v3(l.pos)));
    parent->add_child(lab);
}

}  // namespace

class TrainModel : public Node3D {
    GDCLASS(TrainModel, Node3D)
public:
    struct Wheel {
        Node3D* pivot = nullptr;
        float radius = 0.45f;
    };
    std::vector<Node3D*> vehicles_;
    std::vector<Wheel> wheels_;
    std::vector<float> center_offsets_;
    int train_index_ = -1;

    void build(int index) {
        for (Node3D* v : vehicles_) {
            if (v) v->queue_free();
        }
        vehicles_.clear();
        wheels_.clear();
        train_index_ = index;
        const tcore::TrainDef& def = tcore::train_def(index);
        tcore::TrainModelData data = tcore::build_train(index);
        for (size_t i = 0; i < data.vehicles.size(); i++) {
            const tcore::VehicleModel& vm = data.vehicles[i];
            Node3D* vnode = memnew(Node3D);
            vnode->set_name("Vehicle_" + String::num_int64((int64_t)i));
            MeshInstance3D* body = mesh_instance(vm.body, "Body");
            body->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_ON);
            vnode->add_child(body);
            for (const auto& l : vm.labels) add_text(vnode, l);
            float radius = def.vehicles[i].wheel_radius_m;
            for (const auto& ax : vm.axles) {
                Node3D* pivot = memnew(Node3D);
                // Unique names: Godot otherwise renames duplicates to
                // @Node3D@N and name-based lookups miss all but the first.
                pivot->set_name("Axle_" + String::num_int64((int64_t)wheels_.size()));
                pivot->set_position(Vector3(0.0, radius, ax.z));
                pivot->add_child(mesh_instance(ax.mesh, "Wheels"));
                vnode->add_child(pivot);
                Wheel w;
                w.pivot = pivot;
                w.radius = radius;
                wheels_.push_back(w);
            }
            add_child(vnode);
            vehicles_.push_back(vnode);
            center_offsets_.push_back(def.vehicle_center_offset((int)i));
        }
    }

    int vehicle_count() const { return (int)vehicles_.size(); }
    Node3D* vehicle(int i) const {
        if (i < 0 || i >= (int)vehicles_.size()) return nullptr;
        return vehicles_[i];
    }
    PackedFloat32Array center_offsets() const {
        PackedFloat32Array a;
        a.resize((int)center_offsets_.size());
        for (size_t i = 0; i < center_offsets_.size(); i++) a.set((int)i, center_offsets_[i]);
        return a;
    }
    // Spin the wheels for a distance run along the rail, metres (signed).
    // Positive distance rolls forward (+Z) so the wheel top moves +Z.
    void set_wheel_distance(double metres) {
        const double two_pi = 6.28318530717958647692;
        for (auto& w : wheels_) {
            if (!w.pivot || w.radius <= 0.0f) continue;
            double angle = std::fmod(metres / (double)w.radius, two_pi);
            w.pivot->set_rotation(Vector3((float)angle, 0.0, 0.0));
        }
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("vehicle_count"), &TrainModel::vehicle_count);
        ClassDB::bind_method(D_METHOD("vehicle", "i"), &TrainModel::vehicle);
        ClassDB::bind_method(D_METHOD("center_offsets"), &TrainModel::center_offsets);
        ClassDB::bind_method(D_METHOD("set_wheel_distance", "metres"), &TrainModel::set_wheel_distance);
    }
};

class CabInterior : public Node3D {
    GDCLASS(CabInterior, Node3D)
public:
    struct DynNode {
        tcore::CabDyn def;
        MeshInstance3D* node = nullptr;
        Ref<StandardMaterial3D> on_mat;
        Ref<StandardMaterial3D> off_mat;
        bool lit = false;
    };
    std::vector<DynNode> dyns_;
    String cab_id_;

    void build(const String& id) {
        for (int i = get_child_count() - 1; i >= 0; i--) {
            Node* c = get_child(i);
            remove_child(c);
            c->queue_free();
        }
        dyns_.clear();
        cab_id_ = id;
        tcore::CabData data = tcore::build_cab(id.utf8().get_data());
        if (data.id.empty()) return;
        MeshInstance3D* statics = mesh_instance(data.statics, "Interior");
        add_child(statics);
        for (const auto& f : data.faces) add_child(face_instance(f));
        for (const auto& l : data.labels) add_text(this, l, 1.0f);
        for (const auto& lt : data.lights) {
            OmniLight3D* light = memnew(OmniLight3D);
            light->set_position(v3(lt.pos));
            light->set_color(Color(lt.r, lt.g, lt.b));
            light->set_param(Light3D::PARAM_ENERGY, (double)(lt.intensity / 620.0));
            light->set_param(Light3D::PARAM_RANGE, (double)lt.range);
            light->set_param(Light3D::PARAM_ATTENUATION, 1.1);
            light->set_param(Light3D::PARAM_SPECULAR, 0.0);
            light->set_shadow(false);
            add_child(light);
        }
        for (const auto& d : data.dynamics) {
            DynNode dn;
            dn.def = d;
            dn.node = mesh_instance(d.mesh, d.kind.c_str());
            dn.node->set_transform(Transform3D(gb(d.basis), v3(d.pivot)));
            add_child(dn.node);
            if (d.kind == "lamp") {
                Ref<StandardMaterial3D> off;
                off.instantiate();
                off->set_albedo(Color(0.06f, 0.065f, 0.07f));
                off->set_roughness(0.35f);
                Ref<StandardMaterial3D> on;
                on.instantiate();
                on->set_albedo(Color(d.lr, d.lg, d.lb));
                on->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
                on->set_emission(Color(d.lr, d.lg, d.lb));
                on->set_emission_energy_multiplier(3.2f);
                dn.off_mat = off;
                dn.on_mat = on;
                dn.node->set_surface_override_material(0, off);
            }
            dyns_.push_back(dn);
        }
        refresh(0, 5, 1, 0, 90, 0, 100, 0, 82, 0);
    }

    double value_for(int kind, double throttle_n, double brake_n, int rev, double speed_kmh, double pipe_psi,
                     double cyl_psi, double main_psi, double amps, double fuel_pct, double load_pct) const {
        switch (kind) {
            case cabdata::Val_SpeedMph: return speed_kmh / 1.609344;
            case cabdata::Val_SpeedKmh: return speed_kmh;
            case cabdata::Val_ThrottleNotch: return throttle_n;
            case cabdata::Val_BrakePipeBar: return pipe_psi * 0.0689476;
            case cabdata::Val_BrakeCylBar: return cyl_psi * 0.0689476;
            case cabdata::Val_MainResBar: return main_psi * 0.0689476;
            case cabdata::Val_BrakePipePsi: return pipe_psi;
            case cabdata::Val_BrakeCylPsi: return cyl_psi;
            case cabdata::Val_MainResPsi: return main_psi;
            case cabdata::Val_Amps: return amps;
            case cabdata::Val_Fuel: return fuel_pct;
            case cabdata::Val_Reverser: return (double)rev;
            case cabdata::Val_LoadPct: return load_pct;
            default: return 0.0;
        }
    }

    void refresh(double throttle_n, double brake_n, int rev, double speed_kmh, double pipe_psi, double cyl_psi,
                 double main_psi, double amps, double fuel_pct, double load_pct) {
        for (auto& dn : dyns_) {
            const tcore::CabDyn& d = dn.def;
            if (!dn.node) continue;
            if (d.kind == "needle") {
                double val = value_for(d.value_kind, throttle_n, brake_n, rev, speed_kmh, pipe_psi, cyl_psi, main_psi, amps, fuel_pct, load_pct);
                double frac = d.vmax > d.vmin ? (val - d.vmin) / (d.vmax - d.vmin) : 0.0;
                frac = frac < 0.0 ? 0.0 : (frac > 1.0 ? 1.0 : frac);
                // Same angle rule as the Rust mode (sweep always clockwise
                // from from_deg to to_deg), so the needle matches the painted
                // tick arc.
                float ang = tcore::dial_angle_degrees(d.from_deg, d.to_deg, (float)frac);
                // Compose the dial basis with a rotation about its local Z.
                tcore::Basis lr = tcore::rot_z(ang);
                tcore::Basis bb = d.basis;
                tcore::Basis r = bb.mul(lr);
                dn.node->set_transform(Transform3D(gb(r), v3(d.pivot)));
            } else if (d.kind == "lever") {
                double frac = 0.5;
                if (d.key == "throttle") frac = throttle_n / 8.0;
                else if (d.key == "brake") frac = brake_n / 5.0;
                // Rust lever fraction: Forward 1.0, Neutral 0.5, Reverse 0.0.
                else if (d.key == "reverser") frac = rev == 0 ? 1.0 : (rev == 1 ? 0.5 : 0.0);
                frac = frac < 0.0 ? 0.0 : (frac > 1.0 ? 1.0 : frac);
                float ang = (float)(d.sweep_deg * (frac - 0.5));
                tcore::Basis lr = d.axis == 'z' ? tcore::rot_z(ang) : tcore::rot_x(ang);
                tcore::Basis r = d.basis.mul(lr);
                dn.node->set_transform(Transform3D(gb(r), v3(d.pivot)));
            }
        }
    }

    void set_lamps(bool green, bool caution, bool danger, bool aws) {
        for (auto& dn : dyns_) {
            if (dn.def.kind != "lamp" || !dn.node) continue;
            bool on = false;
            if (dn.def.key == "Green") on = green;
            else if (dn.def.key == "Caution") on = caution;
            else if (dn.def.key == "Danger") on = danger;
            else if (dn.def.key == "Aws") on = aws;
            if (on != dn.lit) {
                dn.lit = on;
                dn.node->set_surface_override_material(0, on ? dn.on_mat : dn.off_mat);
            }
        }
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("refresh", "throttle_n", "brake_n", "rev", "speed_kmh", "pipe_psi", "cyl_psi", "main_psi", "amps", "fuel_pct", "load_pct"), &CabInterior::refresh);
        ClassDB::bind_method(D_METHOD("set_lamps", "green", "caution", "danger", "aws"), &CabInterior::set_lamps);
    }
};

class TrainSim : public RefCounted {
    GDCLASS(TrainSim, RefCounted)
public:
    tcore::Sim sim;
    bool enforce_limit = true;

    void setup(int index) { sim.reset(index); }
    void set_enforce_speed_limit(bool v) { enforce_limit = v; }
    bool get_enforce_speed_limit() const { return enforce_limit; }

    void step(double dt, double grade_pct, double limit_kmh) { sim.step((float)dt, (float)grade_pct, (float)limit_kmh, enforce_limit); }
    void step_cars(double dt, const PackedFloat32Array& grades, double limit_kmh) {
        sim.step_cars((float)dt, grades.size() > 0 ? grades.ptr() : nullptr, grades.size(), (float)limit_kmh, enforce_limit);
    }
    void set_throttle(int n) { sim.throttle = n < 0 ? 0 : (n > 8 ? 8 : n); }
    int get_throttle() const { return sim.throttle; }
    void set_brake(int n) { sim.brake = n < 0 ? 0 : (n > 5 ? 5 : n); }
    int get_brake() const { return sim.brake > sim.assist_brake ? sim.brake : sim.assist_brake; }
    void set_reverser(int n) { sim.reverser = ((n % 3) + 3) % 3; }
    int get_reverser() const { return sim.reverser; }
    void set_s_front(double s) {
        float ns = (float)s;
        int n = sim.car_count();
        if (n > 0) {
            float delta = ns - sim.s_front;
            for (int i = 0; i < n; i++) sim.car_s_m[i] += delta;
        }
        sim.s_front = ns;
    }
    double get_s_front() const { return sim.s_front; }
    void set_speed_mps(double v) {
        float nv = (float)v;
        for (int i = 0; i < sim.car_count(); i++) sim.car_v[i] = nv;
        sim.speed_mps = nv;
    }
    double get_speed_mps() const { return sim.speed_mps; }
    double speed_kmh() const { return sim.speed_kmh(); }
    double speed_mph() const { return sim.speed_mph(); }
    double consist_length() const { return sim.consist_length; }
    double loco_center_offset() const { return sim.loco_center_offset; }
    int car_count() const { return sim.car_count(); }
    int coupler_count() const { return sim.coupler_count(); }
    double car_s(int car) const { return sim.car_s(car); }
    double car_com_s(int car) const { return sim.car_com_s(car); }
    double car_mass_kg(int car) const { return sim.car_mass(car); }
    double car_length_m(int car) const { return sim.car_length(car); }
    double car_speed_mps(int car) const { return sim.car_speed_mps(car); }
    double car_brake_ratio(int car) const { return sim.car_brake_ratio_at(car); }
    double car_brake_pipe_psi(int car) const { return sim.car_brake_pipe_psi(car); }
    double car_brake_cyl_psi(int car) const { return sim.car_brake_cyl_psi(car); }
    double car_traction_kn(int car) const { return sim.car_traction_force_n(car) / 1000.0; }
    double car_resistance_kn(int car) const { return sim.car_resistance_force_n(car) / 1000.0; }
    double car_brake_force_kn(int car) const { return sim.car_brake_force_n(car) / 1000.0; }
    double car_gravity_kn(int car) const { return sim.car_gravity_force_n(car) / 1000.0; }
    double car_tilt_rad(int car) const { return sim.car_tilt(car); }
    double coupler_slack_m(int i) const { return sim.coupler_slack(i); }
    double coupler_force_kn(int i) const { return sim.coupler_force(i) / 1000.0; }
    double coupler_force_limit_kn() const { return tcore::Sim::COUPLER_FORCE_LIMIT_N / 1000.0; }
    double max_coupler_force_kn() const { return sim.max_coupler_force_n / 1000.0; }
    double air_command() const { return sim.air_brake_command(); }
    void set_car_s(int car, double s) { sim.set_car_s(car, (float)s); }
    void set_car_speed_mps(int car, double v) { sim.set_car_speed_mps(car, (float)v); }
    void set_coupler_slack_m(int i, double slack) { sim.set_coupler_slack(i, (float)slack); }
    void set_car_brake_pipe_psi(int car, double psi) { sim.set_car_brake_pipe_psi(car, (float)psi); }
    void set_car_brake_cyl_psi(int car, double psi) { sim.set_car_brake_cyl_psi(car, (float)psi); }
    void set_car_tilt_rad(int car, double rad) { sim.set_car_tilt(car, (float)rad); }
    void set_air_command(double frac) { sim.set_air_command((float)frac); }
    double max_speed_kmh() const { return sim.max_speed_kmh(); }
    double brake_pipe_psi() const { return sim.brake_pipe_psi; }
    double brake_cyl_psi() const { return sim.brake_cyl_psi; }
    double main_res_psi() const { return sim.main_res_psi; }
    double amps() const { return sim.amps(); }
    double fuel_pct() const { return sim.fuel_pct; }
    double load_pct() const { return sim.load_pct(); }
    double traction_kn() const { return sim.traction_n / 1000.0; }
    double brake_force_kn() const { return sim.brake_force_n / 1000.0; }
    double wheel_distance_m() const { return sim.wheel_distance_m; }
    bool speeding() const { return sim.speeding; }
    bool auto_brake_active() const { return sim.auto_brake; }
    double distance_to_stop_m() const { return sim.distance_to_stop_m(); }
    void notch_up() { sim.notch_up(); }
    void notch_down() { sim.notch_down(); }
    void brake_apply() { sim.brake_apply(); }
    void brake_release() { sim.brake_release(); }
    void cycle_reverser() { sim.cycle_reverser(); }
    void emergency_brake() { sim.emergency_brake(); }
    void set_controls(int throttle, int brake, int reverser) {
        set_throttle(throttle);
        set_brake(brake);
        set_reverser(reverser);
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("setup", "index"), &TrainSim::setup);
        ClassDB::bind_method(D_METHOD("step", "dt", "grade_pct", "limit_kmh"), &TrainSim::step);
        ClassDB::bind_method(D_METHOD("step_cars", "dt", "grades", "limit_kmh"), &TrainSim::step_cars);
        ClassDB::bind_method(D_METHOD("set_throttle", "n"), &TrainSim::set_throttle);
        ClassDB::bind_method(D_METHOD("get_throttle"), &TrainSim::get_throttle);
        ClassDB::bind_method(D_METHOD("set_brake", "n"), &TrainSim::set_brake);
        ClassDB::bind_method(D_METHOD("get_brake"), &TrainSim::get_brake);
        ClassDB::bind_method(D_METHOD("set_reverser", "n"), &TrainSim::set_reverser);
        ClassDB::bind_method(D_METHOD("get_reverser"), &TrainSim::get_reverser);
        ClassDB::bind_method(D_METHOD("set_s_front", "s"), &TrainSim::set_s_front);
        ClassDB::bind_method(D_METHOD("get_s_front"), &TrainSim::get_s_front);
        ClassDB::bind_method(D_METHOD("set_speed_mps", "v"), &TrainSim::set_speed_mps);
        ClassDB::bind_method(D_METHOD("get_speed_mps"), &TrainSim::get_speed_mps);
        ClassDB::bind_method(D_METHOD("speed_kmh"), &TrainSim::speed_kmh);
        ClassDB::bind_method(D_METHOD("speed_mph"), &TrainSim::speed_mph);
        ClassDB::bind_method(D_METHOD("consist_length"), &TrainSim::consist_length);
        ClassDB::bind_method(D_METHOD("loco_center_offset"), &TrainSim::loco_center_offset);
        ClassDB::bind_method(D_METHOD("car_count"), &TrainSim::car_count);
        ClassDB::bind_method(D_METHOD("coupler_count"), &TrainSim::coupler_count);
        ClassDB::bind_method(D_METHOD("car_s", "car"), &TrainSim::car_s);
        ClassDB::bind_method(D_METHOD("car_com_s", "car"), &TrainSim::car_com_s);
        ClassDB::bind_method(D_METHOD("car_mass_kg", "car"), &TrainSim::car_mass_kg);
        ClassDB::bind_method(D_METHOD("car_length_m", "car"), &TrainSim::car_length_m);
        ClassDB::bind_method(D_METHOD("car_speed_mps", "car"), &TrainSim::car_speed_mps);
        ClassDB::bind_method(D_METHOD("car_brake_ratio", "car"), &TrainSim::car_brake_ratio);
        ClassDB::bind_method(D_METHOD("car_brake_pipe_psi", "car"), &TrainSim::car_brake_pipe_psi);
        ClassDB::bind_method(D_METHOD("car_brake_cyl_psi", "car"), &TrainSim::car_brake_cyl_psi);
        ClassDB::bind_method(D_METHOD("car_traction_kn", "car"), &TrainSim::car_traction_kn);
        ClassDB::bind_method(D_METHOD("car_resistance_kn", "car"), &TrainSim::car_resistance_kn);
        ClassDB::bind_method(D_METHOD("car_brake_force_kn", "car"), &TrainSim::car_brake_force_kn);
        ClassDB::bind_method(D_METHOD("car_gravity_kn", "car"), &TrainSim::car_gravity_kn);
        ClassDB::bind_method(D_METHOD("car_tilt_rad", "car"), &TrainSim::car_tilt_rad);
        ClassDB::bind_method(D_METHOD("coupler_slack_m", "i"), &TrainSim::coupler_slack_m);
        ClassDB::bind_method(D_METHOD("coupler_force_kn", "i"), &TrainSim::coupler_force_kn);
        ClassDB::bind_method(D_METHOD("coupler_force_limit_kn"), &TrainSim::coupler_force_limit_kn);
        ClassDB::bind_method(D_METHOD("max_coupler_force_kn"), &TrainSim::max_coupler_force_kn);
        ClassDB::bind_method(D_METHOD("air_command"), &TrainSim::air_command);
        ClassDB::bind_method(D_METHOD("set_car_s", "car", "s"), &TrainSim::set_car_s);
        ClassDB::bind_method(D_METHOD("set_car_speed_mps", "car", "v"), &TrainSim::set_car_speed_mps);
        ClassDB::bind_method(D_METHOD("set_coupler_slack_m", "i", "slack"), &TrainSim::set_coupler_slack_m);
        ClassDB::bind_method(D_METHOD("set_car_brake_pipe_psi", "car", "psi"), &TrainSim::set_car_brake_pipe_psi);
        ClassDB::bind_method(D_METHOD("set_car_brake_cyl_psi", "car", "psi"), &TrainSim::set_car_brake_cyl_psi);
        ClassDB::bind_method(D_METHOD("set_car_tilt_rad", "car", "rad"), &TrainSim::set_car_tilt_rad);
        ClassDB::bind_method(D_METHOD("set_air_command", "frac"), &TrainSim::set_air_command);
        ClassDB::bind_method(D_METHOD("max_speed_kmh"), &TrainSim::max_speed_kmh);
        ClassDB::bind_method(D_METHOD("brake_pipe_psi"), &TrainSim::brake_pipe_psi);
        ClassDB::bind_method(D_METHOD("brake_cyl_psi"), &TrainSim::brake_cyl_psi);
        ClassDB::bind_method(D_METHOD("main_res_psi"), &TrainSim::main_res_psi);
        ClassDB::bind_method(D_METHOD("amps"), &TrainSim::amps);
        ClassDB::bind_method(D_METHOD("fuel_pct"), &TrainSim::fuel_pct);
        ClassDB::bind_method(D_METHOD("load_pct"), &TrainSim::load_pct);
        ClassDB::bind_method(D_METHOD("traction_kn"), &TrainSim::traction_kn);
        ClassDB::bind_method(D_METHOD("brake_force_kn"), &TrainSim::brake_force_kn);
        ClassDB::bind_method(D_METHOD("wheel_distance_m"), &TrainSim::wheel_distance_m);
        ClassDB::bind_method(D_METHOD("speeding"), &TrainSim::speeding);
        ClassDB::bind_method(D_METHOD("auto_brake_active"), &TrainSim::auto_brake_active);
        ClassDB::bind_method(D_METHOD("distance_to_stop_m"), &TrainSim::distance_to_stop_m);
        ClassDB::bind_method(D_METHOD("notch_up"), &TrainSim::notch_up);
        ClassDB::bind_method(D_METHOD("notch_down"), &TrainSim::notch_down);
        ClassDB::bind_method(D_METHOD("brake_apply"), &TrainSim::brake_apply);
        ClassDB::bind_method(D_METHOD("brake_release"), &TrainSim::brake_release);
        ClassDB::bind_method(D_METHOD("cycle_reverser"), &TrainSim::cycle_reverser);
        ClassDB::bind_method(D_METHOD("emergency_brake"), &TrainSim::emergency_brake);
        ClassDB::bind_method(D_METHOD("set_controls", "throttle", "brake", "reverser"), &TrainSim::set_controls);
        ClassDB::bind_method(D_METHOD("set_enforce_speed_limit", "v"), &TrainSim::set_enforce_speed_limit);
        ClassDB::bind_method(D_METHOD("get_enforce_speed_limit"), &TrainSim::get_enforce_speed_limit);
        ADD_PROPERTY(PropertyInfo(Variant::INT, "throttle"), "set_throttle", "get_throttle");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "brake"), "set_brake", "get_brake");
        ADD_PROPERTY(PropertyInfo(Variant::INT, "reverser"), "set_reverser", "get_reverser");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "s_front"), "set_s_front", "get_s_front");
        ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "speed_mps"), "set_speed_mps", "get_speed_mps");
        ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enforce_speed_limit"), "set_enforce_speed_limit", "get_enforce_speed_limit");
    }
};

class TrainCore : public Object {
    GDCLASS(TrainCore, Object)
public:
    int train_count() const { return tcore::train_count(); }

    Dictionary train_info(int index) const {
        const tcore::TrainDef& d = tcore::train_def(index);
        Dictionary out;
        out["index"] = index;
        out["name"] = String::utf8(d.name.c_str());
        out["number"] = String::utf8(d.number.c_str());
        out["description"] = String::utf8(d.description.c_str());
        out["kind"] = d.kind;
        out["mass_kg"] = d.mass_kg;
        out["power_kw"] = d.power_kw;
        out["max_tractive_kn"] = d.max_tractive_kn;
        out["max_brake_kn"] = d.max_brake_kn;
        out["max_speed_kmh"] = d.max_speed_kmh;
        out["length_m"] = d.consist_length_m();
        out["cab"] = String::utf8(d.vehicles.empty() ? "" : d.vehicles[0].cab.c_str());
        Array vehicles;
        PackedFloat32Array offsets;
        PackedFloat32Array lengths;
        for (int i = 0; i < (int)d.vehicles.size(); i++) {
            Dictionary v;
            v["label"] = String::utf8(d.vehicles[i].label.c_str());
            v["cab"] = String::utf8(d.vehicles[i].cab.c_str());
            v["length_m"] = d.coupler_face_length_m(i);
            v["body_length_m"] = d.vehicles[i].length_m;
            v["kind"] = d.vehicles[i].kind;
            v["mass_kg"] = d.vehicles[i].mass_t * 1000.0f;
            v["power_kw"] = d.vehicles[i].power_kw;
            v["max_tractive_kn"] = d.vehicles[i].max_tractive_kn;
            v["max_brake_kn"] = d.vehicles[i].max_brake_kn;
            v["bogie_centre_length_m"] = d.vehicles[i].bogie_centre_length_m;
            v["rigid_wheelbase_m"] = d.vehicles[i].rigid_wheelbase_m;
            v["wheel_radius_m"] = d.vehicles[i].wheel_radius_m;
            v["bogie_count"] = d.vehicles[i].bogie_count;
            v["powered_axles"] = d.vehicles[i].powered_axles;
            vehicles.append(v);
            offsets.append(d.vehicle_center_offset(i));
            lengths.append(d.coupler_face_length_m(i));
        }
        out["vehicles"] = vehicles;
        out["vehicle_offsets"] = offsets;
        out["vehicle_lengths"] = lengths;
        return out;
    }

    Node3D* build_train(int index) {
        TrainModel* model = memnew(TrainModel);
        model->build(index);
        return model;
    }

    Node3D* build_cab(const String& id) {
        CabInterior* cab = memnew(CabInterior);
        cab->build(id);
        return cab;
    }

    Dictionary cab_info(const String& id) const {
        tcore::CabData data = tcore::build_cab(id.utf8().get_data());
        Dictionary out;
        out["has_cab"] = !data.id.empty();
        out["id"] = String::utf8(data.id.c_str());
        out["title"] = String::utf8(data.title.c_str());
        out["eye_point"] = v3(data.eye_point);
        out["start_pitch"] = data.start_pitch;
        out["start_yaw"] = data.start_yaw;
        out["limit_pitch"] = data.limit_pitch;
        out["limit_yaw"] = data.limit_yaw;
        Array readouts;
        for (const auto& r : data.readouts) {
            Dictionary rd;
            rd["label"] = String::utf8(r.label.c_str());
            rd["value"] = r.value;
            rd["unit"] = String::utf8(r.unit.c_str());
            rd["x"] = r.x;
            rd["y"] = r.y;
            rd["width"] = r.width;
            rd["font_size"] = r.font_size;
            rd["color"] = Color(r.r, r.g, r.b);
            readouts.append(rd);
        }
        out["readouts"] = readouts;
        return out;
    }

    Ref<TrainSim> new_sim(int index) {
        Ref<TrainSim> s;
        s.instantiate();
        s->setup(index);
        return s;
    }

    String reverser_text(int rev) const { return String::utf8(tcore::reverser_label(rev)); }
    // Value enum ids used by cab readouts (kept in sync with cab_data.h).
    int val_id(const String& name) const {
        if (name == "SpeedKmh") return cabdata::Val_SpeedKmh;
        if (name == "SpeedMph") return cabdata::Val_SpeedMph;
        if (name == "ThrottleNotch") return cabdata::Val_ThrottleNotch;
        if (name == "BrakePipeBar") return cabdata::Val_BrakePipeBar;
        if (name == "BrakeCylBar") return cabdata::Val_BrakeCylBar;
        if (name == "MainResBar") return cabdata::Val_MainResBar;
        if (name == "BrakePipePsi") return cabdata::Val_BrakePipePsi;
        if (name == "BrakeCylPsi") return cabdata::Val_BrakeCylPsi;
        if (name == "MainResPsi") return cabdata::Val_MainResPsi;
        if (name == "Amps") return cabdata::Val_Amps;
        if (name == "Fuel") return cabdata::Val_Fuel;
        if (name == "Reverser") return cabdata::Val_Reverser;
        if (name == "LoadPct") return cabdata::Val_LoadPct;
        return cabdata::Val_None;
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("train_count"), &TrainCore::train_count);
        ClassDB::bind_method(D_METHOD("train_info", "index"), &TrainCore::train_info);
        ClassDB::bind_method(D_METHOD("build_train", "index"), &TrainCore::build_train);
        ClassDB::bind_method(D_METHOD("build_cab", "id"), &TrainCore::build_cab);
        ClassDB::bind_method(D_METHOD("cab_info", "id"), &TrainCore::cab_info);
        ClassDB::bind_method(D_METHOD("new_sim", "index"), &TrainCore::new_sim);
        ClassDB::bind_method(D_METHOD("reverser_text", "rev"), &TrainCore::reverser_text);
        ClassDB::bind_method(D_METHOD("val_id", "name"), &TrainCore::val_id);
    }
};

static void initialize_train_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    ClassDB::register_class<TrainCore>();
    ClassDB::register_class<TrainModel>();
    ClassDB::register_class<CabInterior>();
    ClassDB::register_class<TrainSim>();
}

static void uninitialize_train_module(ModuleInitializationLevel p_level) {
    if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
}

extern "C" {
GDExtensionBool GDE_EXPORT train_core_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address,
                                                   GDExtensionClassLibraryPtr p_library,
                                                   GDExtensionInitialization* r_initialization) {
    GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
    init_obj.register_initializer(initialize_train_module);
    init_obj.register_terminator(uninitialize_train_module);
    init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_obj.init();
}
}
