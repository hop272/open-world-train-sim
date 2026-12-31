// Open World Train Sim: C++ train core.
//
// This file holds the engine-independent part of the train code: the catalog
// of the five built-in British trains, the driving physics model (ported from
// the Rust game's physics), and the procedural mesh builders for the train
// bodies, their cabs and the cab interiors (built from the Rust game's
// assets/cabs/<id>/cab.ron descriptions).
//
// The Godot binding lives in train_extension.cpp and only converts MeshData
// to ArrayMesh / StandardMaterial3D and drives the Sim.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace tcore {

// ---------------------------------------------------------------- math ----
struct V3 {
    float x = 0, y = 0, z = 0;
    V3() = default;
    V3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};
inline V3 operator+(V3 a, V3 b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V3 operator-(V3 a, V3 b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V3 operator*(V3 a, float s) { return V3(a.x * s, a.y * s, a.z * s); }
inline V3 operator*(float s, V3 a) { return V3(a.x * s, a.y * s, a.z * s); }
inline V3 operator-(V3 a) { return V3(-a.x, -a.y, -a.z); }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) {
    return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) {
    float l = length(a);
    return l > 1e-9f ? a * (1.0f / l) : V3(0, 1, 0);
}
inline V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }

struct Basis {
    V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    V3 apply(V3 v) const { return V3(x.x * v.x + y.x * v.y + z.x * v.z, x.y * v.x + y.y * v.y + z.y * v.z, x.z * v.x + y.z * v.y + z.z * v.z); }
    Basis mul(const Basis& o) const {
        Basis r;
        r.x = apply(o.x);
        r.y = apply(o.y);
        r.z = apply(o.z);
        return r;
    }
    bool is_identity() const {
        return x.x == 1 && x.y == 0 && x.z == 0 && y.x == 0 && y.y == 1 && y.z == 0 && z.x == 0 && z.y == 0 &&
               z.z == 1;
    }
};
Basis rot_x(float deg);
Basis rot_y(float deg);
Basis rot_z(float deg);

// ------------------------------------------------------------- materials --
// RGBA8 image (generated in code; the same procedural textures as the Rust
// Open World mode).
struct Img {
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
};

struct MatDef {
    std::string name;
    float r = 0.5f, g = 0.5f, b = 0.5f;
    float metallic = 0.0f;
    float roughness = 0.6f;
    float emissive = 0.0f;  // 0 = none; else emission energy multiplier of base colour
    float opacity = 1.0f;
    bool unlit = false;
    // Textured material (rgba empty = plain colour). Albedo is the texture;
    // emission is (er,eg,eb) * emissive * texture, as in the Rust materials.
    int tex_w = 0, tex_h = 0;
    std::vector<unsigned char> rgba;
    float er = 0.0f, eg = 0.0f, eb = 0.0f;
    bool blend = false;
    bool triplanar = false;  // albedo texture mapped in 3D (grime on underframes)
};

struct Surface {
    int mat = 0;
    std::vector<float> v;   // interleaved px,py,pz,nx,ny,nz
    std::vector<float> uv;  // interleaved u,v (one pair per vertex; 0,0 unless set)
    std::vector<uint32_t> i;
};

struct MeshData {
    std::vector<MatDef> mats;
    std::vector<Surface> surfaces;
};

// Small immediate-mode mesh builder. All geometry is grouped by material into
// one surface per material, with per-vertex normals so Godot can light it.
class MeshBuilder {
public:
    MeshData data;

    int mat(const char* name, float r, float g, float b, float metallic, float roughness, float emissive = 0.0f,
            float opacity = 1.0f, bool unlit = false);
    // Textured material: albedo texture, emission (er,eg,eb) * energy * texture.
    int mat_tex(const char* name, float metallic, float roughness, float er, float eg, float eb, float energy,
                bool blend, const Img& img);
    int mat_index(const char* name) const;

    void vertex(int m, V3 p, V3 n, uint32_t& index);
    void vertex_uv(int m, V3 p, V3 n, float u, float v, uint32_t& index);
    // Textured triangle / quad with explicit UV at each corner. Winding is
    // fixed against the given outward normals, keeping each UV with its point.
    void tri_uv(int m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, float ua, float va, float ub, float vb, float uc,
                float vc);
    void quad_uv(int m, V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, float ua, float va, float ub, float vb,
                 float uc, float vc, float ud, float vd);
    // Triangle with an explicit outward normal; winding is fixed for Godot.
    void tri_n(int m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc);
    void tri_flat(int m, V3 a, V3 b, V3 c, V3 out);
    // Quad a,b,c,d (in order around the face) with outward normal out.
    void quad_flat(int m, V3 a, V3 b, V3 c, V3 d, V3 out);
    void quad_flat2(int m, V3 a, V3 b, V3 c, V3 d);  // normal from the points
    void box(V3 c, V3 size, int m, const Basis& B = Basis());
    void box_minmax(V3 lo, V3 hi, int m);
    // Cylinder centred at c. axis: 0 = X, 1 = Y, 2 = Z. r2 >= 0 gives a cone top.
    void cyl(V3 c, float r, float h, int m, int axis = 1, int seg = 16, float r2 = -1.0f, bool caps = true);
    void sphere(V3 c, float r, int m, int seg = 12);
    void beam(V3 a, V3 b, float radius, int m, int seg = 8);
    // Ring with major radius R and tube radius r in the local XY plane of B,
    // swept from 0 to arc_deg (degrees, 360 = full ring).
    void torus(V3 c, float R, float r, float arc_deg, int m, const Basis& B = Basis(), int seg = 24, int tube = 8);
    void add(const MeshBuilder& o, const Basis& B = Basis(), V3 t = V3());
    // Add another builder's geometry using one fixed material for everything.
    void add_override(const MeshBuilder& o, int mat, const Basis& B = Basis(), V3 t = V3());
    int vertex_count() const;
};

// Vertical rounded body section (same shape as the Rust game's body_section).
// Lists points clockwise starting at the left bottom corner.
void body_section(float w, float y0, float y1, float shoulder, float arch, std::vector<V3>& out);
// Extra points on the vertical side at given heights (for crisp livery bands).
void body_section_ex(float w, float y0, float y1, float shoulder, float arch, const float* extra_y, int extra_n,
                     std::vector<V3>& out);

// --------------------------------------------------------------- catalog --
enum Livery { LIV_GBRF, LIV_INTERCITY, LIV_NORTHERN, LIV_COAL, LIV_PENDOLINO, LIV_BR_GREEN };
enum VehicleKind { VK_LOCO, VK_POWER_CAR, VK_DMU_CAR, VK_COACH, VK_WAGON };

struct VehicleDef {
    int kind = VK_COACH;
    float length_m = 20.0f;  // body length (coupler-face length adds BUILTIN_COUPLER_GAP_M)
    int livery = LIV_INTERCITY;
    std::string label;
    std::string cab;  // cab id ("hst", ...) or empty
    float mass_t = 40.0f, power_kw = 0.0f, max_tractive_kn = 0.0f, max_brake_kn = 25.0f, max_speed_kmh = 160.0f;
    int bogie_count = 2;
    float bogie_centre_length_m = 15.0f;
    float rigid_wheelbase_m = 2.4384f;
    float wheel_radius_m = 0.4572f;
    std::vector<float> axle_offsets_m;  // relative to vehicle centre, sorted
    int powered_axles = 0;
    bool electric = false, tilting = false;
    std::string wagon_type;  // Engine, Passenger, Freight
};

struct TrainDef {
    std::string name, number, description;
    int kind = 0;
    float mass_kg = 0, power_kw = 0, max_tractive_kn = 0, max_brake_kn = 0, max_speed_kmh = 0;
    std::vector<VehicleDef> vehicles;
    float coupler_face_length_m(int i) const;
    float consist_length_m() const;
    float vehicle_center_offset(int i) const;  // from the front of the train
    float loco_center_offset() const;
    float axle_count() const;
    float adhesive_mass_kg() const;
    float adhesive_axles() const;
};

const std::vector<TrainDef>& catalog();
const TrainDef& train_def(int index);
int train_count();
int cab_index_for(const std::string& cab_id);  // index into catalog, or -1
const char* reverser_label(int rev);

// ------------------------------------------------------------- simulation --
// Per-car driving model following OpenRails behaviour: each vehicle has its
// own mass, length, centre of mass and speed along the line, its own traction,
// Davis resistance, gravity and brake cylinder. Couplers carry draft (pull)
// and buff (push) forces across a free slack zone, using OpenRails'
// acceleration-matching coupler force equations. The air brake pipe pressure
// travels from the front car to the rear, so the rear brakes later than the
// front. All formulas are written here independently from the OpenRails
// description and the Rust core's physics notes.
struct Sim {
    static constexpr float COUPLER_SLACK_FREE_M = 0.03f;   // free play per coupler
    static constexpr float COUPLER_SLACK_MAX_M = 0.035f;   // full travel stop
    static constexpr float COUPLER_FORCE_LIMIT_N = 1200000.0f;  // draft gear limit
    static constexpr float MAX_CYL_PSI = 64.0f;            // full service cylinder
    static constexpr float PIPE_RELEASE_PSI = 90.0f;       // brake pipe release

    int train_index = 0;
    float s_front = 0.0f;    // metres from the start of the line to the train front
    float speed_mps = 0.0f;  // lead car signed speed, positive towards increasing s
    int throttle = 0;        // 0..8
    int brake = 0;           // 0..5
    int reverser = 0;        // 0 = forward, 1 = neutral, 2 = reverse
    float consist_length = 0.0f;
    float loco_center_offset = 0.0f;

    // Live state for the cab gauges and HUD (lead car values and train totals).
    float brake_pipe_psi = 90.0f;
    float brake_cyl_psi = 0.0f;
    float main_res_psi = 100.0f;
    float traction_n = 0.0f;
    float resistance_n = 0.0f;
    float brake_force_n = 0.0f;
    float wheel_distance_m = 0.0f;
    float fuel_pct = 82.0f;
    float speed_limit_kmh = 160.0f;
    bool speeding = false;
    bool auto_brake = false;
    float over_s = 0.0f;
    int auto_brake_notch = 0;
    // Brake notches applied by the overspeed assist, separate from the driver's
    // brake handle so the assist can never release brakes the driver applied.
    int assist_brake = 0;
    float limit_grade_pct = 0.0f;

    // Per-car state. Index 0 is the front of the train; following cars sit
    // behind it at lower track distance. Couplers are indexed 0..n-2, between
    // car i and car i+1.
    std::vector<float> car_s_m;            // centre of mass track distance, m
    std::vector<float> car_v;              // signed speed along the line, m/s
    std::vector<float> car_wheel_distance; // signed distance run, m
    std::vector<float> car_mass_kg;
    std::vector<float> car_length_m;       // coupler-face length, m
    std::vector<float> car_brake_ratio;    // brake force / vehicle weight
    std::vector<float> car_tilt_rad;       // body pitch from bogie rail heights
    std::vector<float> car_pipe_psi;
    std::vector<float> car_cyl_psi;
    std::vector<float> car_pipe_at_command;
    std::vector<float> car_traction_n;     // signed traction at the rail
    std::vector<float> car_resistance_n;   // Davis plus starting resistance, N
    std::vector<float> car_brake_n;        // brake shoe force at the wheel, N
    std::vector<float> car_gravity_n;      // signed gravity along +s, N
    std::vector<float> coupler_slack_m;    // positive stretched, negative bunched
    std::vector<float> coupler_force_n;    // tension (draft) positive, compression negative

    // Air brake pipe timing, per command change.
    float air_command = 1.0f;              // 0 release .. 1 full service
    float air_time_s = 0.0f;
    float air_command_time_s = 0.0f;
    float propagation_delay_s = 0.10f;     // each car starts later than the one ahead
    float pipe_ramp_s = 0.15f;
    float cyl_apply_tau_s = 0.35f;
    float cyl_release_tau_s = 0.70f;
    float max_coupler_force_n = 0.0f;      // largest magnitude seen in this run

    void reset(int index);
    // Uniform grade step (front grade for all cars) used by simple callers.
    void step(float dt, float grade_pct, float limit_kmh, bool enforce_limit);
    // Per-car grade step: grades[i] is the grade at car i in percent.
    void step_cars(float dt, const float* grades_pct, int grade_count, float limit_kmh, bool enforce_limit);
    float speed_kmh() const;
    float speed_mph() const;
    float max_speed_kmh() const;
    float throttle_frac() const;
    float brake_frac() const;
    float reverser_sign() const;
    float traction_power_kw() const;
    float amps() const;     // cab ammeter reading, x100 A
    float load_pct() const; // fraction of available power in use, 0..100
    float distance_to_stop_m() const;
    void notch_up();
    void notch_down();
    void brake_apply();
    void brake_release();
    void cycle_reverser();
    void emergency_brake();

    int car_count() const;
    int coupler_count() const;
    float car_s(int car) const;
    float car_speed_mps(int car) const;
    float car_com_s(int car) const;
    float car_mass(int car) const;
    float car_length(int car) const;
    float car_brake_ratio_at(int car) const;
    float car_brake_pipe_psi(int car) const;
    float car_brake_cyl_psi(int car) const;
    float car_traction_force_n(int car) const;
    float car_resistance_force_n(int car) const;
    float car_brake_force_n(int car) const;
    float car_gravity_force_n(int car) const;
    float car_tilt(int car) const;
    float coupler_slack(int i) const;
    float coupler_force(int i) const;
    void set_car_s(int car, float s);
    void set_car_speed_mps(int car, float v);
    void set_coupler_slack(int i, float slack);
    void set_car_brake_pipe_psi(int car, float psi);
    void set_car_brake_cyl_psi(int car, float psi);
    void set_car_tilt(int car, float rad);
    void set_air_command(float frac);
    float air_brake_command() const;
};

// -------------------------------------------------------- train geometry ---
struct AxleMesh {
    float z = 0.0f;  // axle centre along the vehicle (vehicle origin = centre, +Z = forward)
    MeshData mesh;   // origin at the axle centre; rotation about local X spins the wheel
};

struct LabelDef {
    std::string text;
    V3 pos;
    Basis basis;  // label plane; text reads along +X of basis, up is +Y
    float height = 0.3f;  // cap height in metres
    float r = 1, g = 1, b = 1;
    float bg_r = 0, bg_g = 0, bg_b = 0, bg_alpha = 0.0f;
    float outline = 0.0f;
};

struct VehicleModel {
    MeshData body;                 // everything that does not spin
    std::vector<AxleMesh> axles;   // one spinning wheel set per axle
    std::vector<LabelDef> labels;  // lettering and numbers
    std::string cab_id;            // cab in this vehicle, or empty
    float cab_z = 0.0f;            // cab eye origin offset from the vehicle centre
};

struct TrainModelData {
    std::vector<VehicleModel> vehicles;
    float consist_length = 0.0f;
};

TrainModelData build_train(int index);

// ---------------------------------------------------------------- cabs -----
struct CabReadout {
    std::string label;
    int value = 0;
    std::string unit;
    float x = 0, y = 0, width = 10, font_size = 14;
    float r = 1, g = 1, b = 1;
};

struct CabLightDef {
    V3 pos;
    float r = 1, g = 1, b = 1;
    float intensity = 200.0f, range = 4.0f;
};

struct CabDyn {
    // kind: "lever" (key throttle/brake/reverser) or "needle" (key = dial key)
    std::string kind;
    std::string key;
    MeshData mesh;
    V3 pivot;
    Basis basis;
    char axis = 'x';         // lever rotation axis
    float sweep_deg = 55.0f; // lever sweep
    int value_kind = 0;      // needle: dial value enum
    bool has_value2 = false;
    int value2_kind = 0;
    float radius = 0.05f;
    float vmin = 0, vmax = 100, from_deg = 225, to_deg = 135;
    // lamp (kind == "lamp"): colour when lit, kind: 0 green, 1 caution, 2 danger, 3 aws
    float lr = 0, lg = 0, lb = 0;
    float lamp_radius = 0.016f;
};

// Painted instrument face (RGBA texture) laid on one dial: ported from the
// Rust Open World mode's dial_face_image (main-rc 110c67de).
struct CabFace {
    std::string key;
    V3 pivot;               // quad centre in cab space
    Basis basis;            // quad frame: X/Y in the face, Z out of the panel
    float radius = 0.05f;   // dial radius (quad is radius * 2 square)
    int size = 512;
    bool amber = false;
    std::vector<unsigned char> rgba;
};

struct CabData {
    std::string id, title;
    V3 eye_point{0, 3.0f, 0};
    float start_pitch = 0, start_yaw = 0;  // degrees, positive pitch looks down
    float limit_pitch = 35, limit_yaw = 70;
    MeshData statics;
    std::vector<CabDyn> dynamics;
    std::vector<LabelDef> labels;
    std::vector<CabLightDef> lights;
    std::vector<CabReadout> readouts;
    std::vector<CabFace> faces;
};

CabData build_cab(const std::string& id);

// Paint one dial face into an RGBA buffer (size x size), the same look as the
// Rust mode's painted gauge faces.
void paint_dial_face(const char* label, const char* unit, const char* label_left, const char* label_right, float dmin,
                     float dmax, float major_step, float minor_step, float from_deg, float to_deg, bool amber, int size,
                     std::vector<unsigned char>& rgba);

// Dial needle angle in degrees clockwise from 12 o'clock, the Rust
// OpenRails-style convention: the sweep always runs clockwise from
// from_deg to to_deg.
float dial_angle_degrees(float from_deg, float to_deg, float fraction);

// Z of the lofted HST nose surface at (x, y), or -1 when outside the body
// (ported from hst_livery.rs; used by the HST cab meshes).
float hst_nose_surface_z(float x, float y);

}  // namespace tcore
