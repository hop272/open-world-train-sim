// Shared part library for the ported Rust Open World train builders.
//
// This is our own C++ port of the Rust game's train.rs helpers, the shared
// parts in train_parts.rs and the per-vehicle palette in train_mesh.rs
// (VehicleColors). The builders in port_build_a.cpp, port_mk3.cpp,
// port_rebuilt_b.cpp and port_hst_power.cpp emit their geometry into an Rb.
#pragma once
#include <initializer_list>
#include <string>
#include <vector>

#include "train_core.h"

namespace tcore {

// One body station: (z, half_width, bottom_y, top_y, shoulder_height, roof_arch).
struct St {
    float z, w, y0, y1, shoulder, arch;
};

// Material handles shared by all parts of one vehicle (Rust VehicleColors).
struct VC {
    int body = 0, stripe = 0, accent = 0, band = 0, roof = 0, dark = 0, underframe = 0, steel = 0, wheel = 0,
        rubber = 0, glass = 0, coal = 0, lamp = 0, tail = 0, white = 0, cream = 0, lamp_off = 0;
    int hst_body = -1, mk3_body = -1;
    int hst_lettering = -1, hst_lettering_right = -1, hst_number = -1, hst_guard = -1;
    int side_lettering = -1, side_number = -1, side_subtitle = -1, front_number = -1;
    int data_panel = -1, data_strip = -1;
};

// Rotation helpers in radians (Rust Quat::from_rotation_* takes radians).
inline Basis rx(float radians) { return rot_x(radians * 57.29577951308232f); }
inline Basis ry(float radians) { return rot_y(radians * 57.29577951308232f); }
inline Basis rz(float radians) { return rot_z(radians * 57.29577951308232f); }
// Rust side_rot() / front_rot(): 90 degrees about Z / X.
inline Basis side_rot() { return rot_z(90.0f); }
inline Basis front_rot() { return rot_x(90.0f); }
inline Basis identity_basis() { return Basis(); }

struct Rb {
    MeshBuilder mb;  // everything that does not spin
    struct Axle {
        float z = 0.0f;
        MeshBuilder mb;  // origin at the axle centre (0, wheel_r, z_local)
    };
    std::vector<Axle> axles;

    // Current emission target: the body, or one axle mesh (local coords).
    MeshBuilder* out = nullptr;
    V3 out_off;
    Rb() : out(&mb), out_off(0, 0, 0) {}

    // -- primitives (vehicle coordinates) --
    void cub(int m, V3 size, V3 pos, const Basis& B = Basis());
    void cub_rot(int m, V3 size, V3 pos, const Basis& B) { cub(m, size, pos, B); }
    // Cylinder along local +Y (Basis() = upright), centred at pos.
    void cyl(int m, float radius, float height, V3 pos, const Basis& B = Basis());
    // Bevy torus (ring around local +Y) with inner and outer radius.
    void ring(int m, float inner, float outer, V3 pos, const Basis& B = Basis());
    void sphere(int m, float radius, V3 pos);
    void beam(int m, float radius, V3 a, V3 b);
    void beam_chain(int m, float radius, const std::vector<V3>& pts);
    void body_loft(int m, const std::vector<St>& stations);
    void roof_cap(int m, const std::vector<St>& stations);
    // Textured decal quad (Rust parts::decal_quad): centred at pos, facing
    // +-X / +-Z; material m must be a textured material.
    void decal_quad(int m, float width, float height, V3 pos, V3 facing);
    // Textured mesh primitives in vehicle coordinates (normals + UVs).
    void tri_uv(int m, V3 p0, V3 p1, V3 p2, V3 n0, V3 n1, V3 n2, float u0, float v0, float u1, float v1, float u2,
                float v2);
    void quad_uv(int m, V3 p0, V3 p1, V3 p2, V3 p3, V3 n0, V3 n1, V3 n2, V3 n3, float u0, float v0, float u1,
                 float v1, float u2, float v2, float u3, float v3);
    // Build a connected triangle mesh (positions, per-vertex normals and
    // triangles) like Bevy's compute_normals: smooth normals by area-weighted
    // face normal accumulation. Winding is fixed for Godot in tri().
    void mesh_from(const std::vector<V3>& pos, const std::vector<uint32_t>& idx, int m);

    // -- axle target helpers (used by the shared bogie/wheel builder) --
    MeshBuilder& axle_begin(float z, float wheel_r) {
        axles.push_back(Axle());
        axles.back().z = z;
        // Axle meshes use the vehicle's material table (ids are shared).
        axles.back().mb.data.mats = mb.data.mats;
        out = &axles.back().mb;
        out_off = V3(0.0f, wheel_r, z);
        return *out;
    }
    void axle_end() {
        out = &mb;
        out_off = V3(0.0f, 0.0f, 0.0f);
    }
};

// Palette, materials and decal textures for one vehicle (port of Rust
// VehicleColors::new).
VC make_colors(Rb& R, int livery, const std::string& label, int kind);

// Shared detailed parts (port of Rust train_parts.rs).
void bogie(Rb& R, const VC& c, float z0, std::initializer_list<float> axles, float wheel_r, bool motor,
           bool disc_brakes, float dir = 1.0f);
void buffer_beam(Rb& R, const VC& c, float l, float sign, bool buffers, bool coupler, bool hoses, bool plough);
void gangway(Rb& R, const VC& c, float l, float sign);
void roof_fan(Rb& R, const VC& c, float x, float y, float z, float radius);
void side_grille(Rb& R, const VC& c, float side, float x, float y, float z, float len_z, float height_y, int slats);
// window_y < -900 means "no window".
void side_door(Rb& R, const VC& c, float side, float half_w, float z, float y0, float y1, int door_mat,
               float window_y);
void handrail(Rb& R, const VC& c, float x, float y0, float y1, float z, float standoff);
void pantograph(Rb& R, const VC& c, float z, float roof_y);
void roof_unit(Rb& R, int m, float x, float y, float z, V3 size);

// Ported builders, one translation unit each.
void build_class66(Rb& R, const VC& c, float l);
void build_shunter(Rb& R, const VC& c, float l);
void build_mk3(Rb& R, const VC& c, float l);
void build_dmu_car(Rb& R, const VC& c, float l);
void build_pendolino(Rb& R, const VC& c, float l, const std::string& label, int kind);
void build_wagon(Rb& R, const VC& c, float l);
void build_hst_power_car(Rb& R, const VC& c, float l, bool leading);

}  // namespace tcore
