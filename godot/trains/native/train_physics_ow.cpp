// Open World Train Sim: per-car longitudinal physics.
//
// Each vehicle is a body with its own mass, coupler-face length, centre of
// mass, speed and brake equipment. The train is a chain of these bodies:
//   - traction, Davis resistance and gravity are computed per vehicle;
//   - OpenRails acceleration-matching coupler equations carry draft and buff
//     forces between vehicles across a free slack zone;
//   - brake pipe pressure moves from the front car to the rear, so the rear
//     brakes apply and release later than the front;
//   - brake force is a brake ratio times the vehicle's own weight and its own
//     brake cylinder pressure.
// All code here is written for this project from the OpenRails formulas; the
// Rust core notes in src/physics were used as the behaviour reference only.

#include "train_core.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace tcore {

namespace {
const float kGravity = 9.80665f;
const float kKphPerMps = 3.6f;
const float kMpsPerMph = 0.44704f;
const float kKgPerUsTon = 907.18474f;
const float kLbfToN = 4.4482216f;
const float kFullServiceReductionPsi = 27.0f;
const float kCylinderReferencePsi = 64.0f;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

// Davis straight-track resistance for one vehicle, including the OpenRails
// starting-friction blend below 5 mph. Always non-negative.
float vehicle_resistance_n(const VehicleDef& veh, float speed_mps) {
    int axles = std::max(1, (int)veh.axle_offsets_m.size());
    float us_tons = veh.mass_t * 1000.0f / kKgPerUsTon;
    bool freight = veh.wagon_type == "Freight";
    bool light = us_tons / (float)axles < 5.0f;
    float ct = light ? 9.4f * std::sqrt(us_tons) : 1.3f;
    float cn = light ? 12.5f : 29.0f;
    float a = kLbfToN * (ct * us_tons + cn * (float)axles);
    float bct = light ? 0.009f : (freight ? 0.045f : 0.03f);
    float b = bct * us_tons * (kLbfToN / kMpsPerMph);
    float area = 2.9f * 3.4f;
    float ft2 = area / (0.3048f * 0.3048f);
    float c = ft2 * 0.0005f * (kLbfToN / (kMpsPerMph * kMpsPerMph));
    float standstill = veh.mass_t * 1000.0f * 0.008f * kGravity;
    float merge = 5.0f * kMpsPerMph;
    float av = std::fabs(speed_mps);
    float merge_f = a + merge * (b + merge * c);
    float f;
    if (av < merge) {
        f = (1.0f - av / merge) * (std::max(standstill, a * 1.2f) - merge_f) + merge_f;
    } else {
        f = a + av * (b + av * c);
    }
    return std::max(0.0f, f);
}

// Tractive effort of one powered vehicle: maximum force, power limit and
// Curtius-Kniffler wheel/rail adhesion, with the electric quadratic throttle
// relation used by this game's Class 390.
float vehicle_traction_n(const TrainDef& d, const VehicleDef& veh, float mass_kg, float speed_mps, float throttle,
                         int reverser) {
    if (throttle <= 0.0f || reverser == 1) return 0.0f;
    if (veh.power_kw <= 0.0f && veh.max_tractive_kn <= 0.0f) return 0.0f;
    if (veh.powered_axles <= 0) return 0.0f;
    float av = std::fabs(speed_mps);
    float kmh = av * kKphPerMps;
    float vmax = veh.max_speed_kmh / kKphPerMps;
    float force;
    if (av > vmax) {
        force = 0.0f;
    } else if (av > vmax - 0.05f) {
        force = 20.0f * (vmax - av) * veh.max_tractive_kn * 1000.0f;
    } else {
        force = veh.max_tractive_kn * 1000.0f;
    }
    force *= throttle;
    float power_w = veh.power_kw * 1000.0f;
    float available = (d.kind == 3) ? power_w * throttle * throttle : power_w * throttle;
    if (av > 1e-4f && force * av > available) force = available / av;
    float mu = 7.5f / (kmh + 44.0f) + 0.161f;
    mu = clampf(mu * 1.3f, 0.05f, 0.8f);
    int axles = std::max(1, (int)veh.axle_offsets_m.size());
    float adhesive_mass = mass_kg * std::min(1.0f, (float)veh.powered_axles / (float)axles);
    force = std::min(force, adhesive_mass * kGravity * mu);
    if (reverser == 2) force = -force;
    return force;
}

void solve_tridiagonal(const std::vector<float>& a, const std::vector<float>& b, const std::vector<float>& c,
                       const std::vector<float>& r, std::vector<float>& x) {
    int n = (int)b.size();
    x.assign(n, 0.0f);
    if (n == 0) return;
    std::vector<float> cp(n, 0.0f), dp(n, 0.0f);
    float denom = b[0];
    if (std::fabs(denom) < 1e-20f) return;
    cp[0] = (n > 1) ? c[0] / denom : 0.0f;
    dp[0] = r[0] / denom;
    for (int i = 1; i < n; i++) {
        denom = b[i] - a[i] * cp[i - 1];
        if (std::fabs(denom) < 1e-20f) return;
        cp[i] = (i + 1 < n) ? c[i] / denom : 0.0f;
        dp[i] = (r[i] - a[i] * dp[i - 1]) / denom;
    }
    x[n - 1] = dp[n - 1];
    for (int i = n - 2; i >= 0; i--) x[i] = dp[i] - cp[i] * x[i + 1];
}

}  // namespace

int Sim::car_count() const { return (int)car_s_m.size(); }
int Sim::coupler_count() const { return (int)coupler_slack_m.size(); }

void Sim::reset(int index) {
    const TrainDef& d = train_def(index);
    train_index = index;
    consist_length = d.consist_length_m();
    loco_center_offset = d.loco_center_offset();
    speed_mps = 0.0f;
    throttle = 0;
    brake = 5;  // parked train
    reverser = 0;
    main_res_psi = 100.0f;
    fuel_pct = 82.0f;
    speeding = false;
    auto_brake = false;
    over_s = 0.0f;
    auto_brake_notch = 0;
    assist_brake = 0;
    speed_limit_kmh = d.max_speed_kmh;
    limit_grade_pct = 0.0f;
    brake_force_n = 0.0f;
    traction_n = 0.0f;
    resistance_n = 0.0f;
    wheel_distance_m = 0.0f;
    max_coupler_force_n = 0.0f;
    if (s_front < consist_length) s_front = consist_length + 30.0f;

    int n = (int)d.vehicles.size();
    car_s_m.assign(n, 0.0f);
    car_v.assign(n, 0.0f);
    car_wheel_distance.assign(n, 0.0f);
    car_mass_kg.assign(n, 0.0f);
    car_length_m.assign(n, 0.0f);
    car_brake_ratio.assign(n, 0.0f);
    car_tilt_rad.assign(n, 0.0f);
    car_pipe_psi.assign(n, 0.0f);
    car_cyl_psi.assign(n, 0.0f);
    car_pipe_at_command.assign(n, 0.0f);
    car_traction_n.assign(n, 0.0f);
    car_resistance_n.assign(n, 0.0f);
    car_brake_n.assign(n, 0.0f);
    car_gravity_n.assign(n, 0.0f);
    coupler_slack_m.assign(n > 1 ? n - 1 : 0, 0.0f);
    coupler_force_n.assign(n > 1 ? n - 1 : 0, 0.0f);

    air_command = brake_frac();
    air_time_s = 0.0f;
    air_command_time_s = 0.0f;
    float target_pipe = PIPE_RELEASE_PSI - kFullServiceReductionPsi * air_command;
    float reduction = clampf((PIPE_RELEASE_PSI - target_pipe) / kFullServiceReductionPsi, 0.0f, 1.0f);
    float s = s_front - 0.5f * d.coupler_face_length_m(0);
    for (int i = 0; i < n; i++) {
        const VehicleDef& veh = d.vehicles[i];
        if (i > 0) {
            s -= 0.5f * (d.coupler_face_length_m(i - 1) + d.coupler_face_length_m(i));
        }
        car_s_m[i] = s;
        car_mass_kg[i] = veh.mass_t * 1000.0f;
        car_length_m[i] = d.coupler_face_length_m(i);
        float weight = std::max(1.0f, car_mass_kg[i] * kGravity);
        car_brake_ratio[i] = veh.max_brake_kn * 1000.0f / weight;
        car_pipe_psi[i] = target_pipe;
        car_pipe_at_command[i] = target_pipe;
        car_cyl_psi[i] = kCylinderReferencePsi * reduction;
    }
    // Car 0 centre is front end minus half its coupler-face length.
    if (n > 0) s_front = car_s_m[0] + 0.5f * car_length_m[0];
    brake_pipe_psi = n > 0 ? car_pipe_psi[0] : PIPE_RELEASE_PSI;
    brake_cyl_psi = n > 0 ? car_cyl_psi[0] : 0.0f;
}

void Sim::step(float dt, float grade_pct, float limit_kmh, bool enforce_limit) {
    step_cars(dt, &grade_pct, 1, limit_kmh, enforce_limit);
}

void Sim::step_cars(float dt, const float* grades_pct, int grade_count, float limit_kmh, bool enforce_limit) {
    if (!(dt > 0.0f)) return;
    dt = std::min(dt, 0.1f);
    const TrainDef& d = train_def(train_index);
    int n = car_count();
    if (n == 0) return;
    speed_limit_kmh = limit_kmh;
    limit_grade_pct = (grade_count > 0 && grades_pct) ? grades_pct[0] : 0.0f;

    // Speed limit assist follows the lead car, as on the driving desk.
    speed_mps = car_v[0];
    bool release_assist = false;
    float excess = speed_kmh() - speed_limit_kmh;
    speeding = excess > 0.5f;
    if (auto_brake && excess <= 0.2f) {
        if (assist_brake > 0) assist_brake--;
        if (assist_brake == 0) {
            auto_brake = false;
            over_s = 0.0f;
        }
        release_assist = true;
    }
    // Speed limit assist: a penalty that holds the train at the line limit.
    // After 0.5 s half a km/h over the limit the assist brake steps on (up to
    // full brake) and stays on until the speed is back at the limit. It is a
    // separate brake command, so it never releases a brake the driver applied.
    // With the assist off the HUD still shows the overspeed warning, but no
    // brake is applied.
    if (enforce_limit && excess > 0.5f && car_v[0] > 0.5f) {
        over_s += dt;
        if (over_s > 0.5f && !release_assist) {
            if (assist_brake < 5) assist_brake++;
            auto_brake = true;
            auto_brake_notch = assist_brake;
        }
    } else if (!enforce_limit || excess <= 0.5f) {
        over_s = 0.0f;
    }

    // --- air brake pipe: pressure change travels from car 0 to the rear ----
    float command = brake_frac();
    if (std::fabs(command - air_command) > 1e-4f) {
        for (int i = 0; i < n; i++) car_pipe_at_command[i] = car_pipe_psi[i];
        air_command = command;
        air_command_time_s = air_time_s;
    }
    air_time_s += dt;
    float target_pipe = PIPE_RELEASE_PSI - kFullServiceReductionPsi * air_command;
    for (int i = 0; i < n; i++) {
        float delay = (float)i * propagation_delay_s;
        float since = air_time_s - air_command_time_s - delay;
        float frac = 0.0f;
        if (since > 0.0f) {
            frac = pipe_ramp_s <= 1e-6f ? 1.0f : clampf(since / pipe_ramp_s, 0.0f, 1.0f);
        }
        float from = car_pipe_at_command[i];
        float pipe = from + (target_pipe - from) * frac;
        car_pipe_psi[i] = std::max(0.0f, pipe);
        float reduction = clampf((PIPE_RELEASE_PSI - car_pipe_psi[i]) / kFullServiceReductionPsi, 0.0f, 1.0f);
        float target_cyl = kCylinderReferencePsi * reduction;
        float tau = target_cyl > car_cyl_psi[i] ? cyl_apply_tau_s : cyl_release_tau_s;
        float alpha = tau > 1e-6f ? 1.0f - std::exp(-dt / tau) : 1.0f;
        car_cyl_psi[i] += (target_cyl - car_cyl_psi[i]) * alpha;
        if (car_cyl_psi[i] < 0.0f) car_cyl_psi[i] = 0.0f;
    }

    // --- per-vehicle forces -------------------------------------------------
    float throttle = throttle_frac();
    std::vector<float> applied_dyn(n, 0.0f);   // moving car force without couplers
    std::vector<float> drive_static(n, 0.0f);  // rest car drive without couplers
    std::vector<float> static_hold(n, 0.0f);   // rest car resistance + brake hold
    std::vector<char> moving(n, 0);
    for (int i = 0; i < n; i++) {
        const VehicleDef& veh = d.vehicles[i];
        float mass = std::max(1000.0f, car_mass_kg[i]);
        float v = car_v[i];
        float av = std::fabs(v);
        float kmh = av * kKphPerMps;
        float grade_pct = (grade_count > 0 && grades_pct) ? grades_pct[std::min(i, grade_count - 1)] : 0.0f;
        float gravity = -mass * kGravity * (grade_pct / 100.0f);
        car_gravity_n[i] = gravity;

        float res_mag = vehicle_resistance_n(veh, v);
        car_resistance_n[i] = res_mag;

        float shoe = clampf((7.6f / (kmh + 17.5f) + 0.07f) / 0.2f, 0.01f, 1.0f);
        float cyl_frac = clampf(car_cyl_psi[i] / kCylinderReferencePsi, 0.0f, 1.25f);
        // Brake ratio comes from the vehicle's brake equipment; the force is
        // that ratio times this vehicle's own weight and cylinder pressure.
        float brake_mag = cyl_frac * car_brake_ratio[i] * mass * kGravity * shoe;
        car_brake_n[i] = brake_mag;

        float target_traction = vehicle_traction_n(d, veh, mass, v, throttle, reverser);
        float tau_traction = std::fabs(target_traction) > std::fabs(car_traction_n[i]) ? 0.55f : 0.35f;
        car_traction_n[i] += (target_traction - car_traction_n[i]) * (1.0f - std::exp(-dt / tau_traction));

        bool is_moving = av > 0.001f;
        moving[i] = is_moving ? 1 : 0;
        float sgn = v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);
        if (is_moving) {
            applied_dyn[i] = gravity + car_traction_n[i] - sgn * (res_mag + brake_mag);
        } else {
            drive_static[i] = gravity + car_traction_n[i];
            float start_res = vehicle_resistance_n(veh, 0.0f);
            static_hold[i] = start_res + brake_mag;
        }
    }

    // --- OpenRails simple coupler force equations ---------------------------
    // Active couplers (outside the free slack zone) make the joined cars share
    // one acceleration, solved as a tridiagonal system. U is positive in
    // compression and negative in tension, as in OpenRails.
    int pairs = n - 1;
    std::vector<float> u(std::max(0, pairs), 0.0f);
    std::vector<float> car_coupler(n, 0.0f);
    if (pairs > 0) {
        std::vector<float> total(n, 0.0f);
        for (int i = 0; i < n; i++) total[i] = moving[i] ? applied_dyn[i] : drive_static[i];
        std::vector<float> a(pairs, 0.0f), b(pairs, 1.0f), c(pairs, 0.0f), r(pairs, 0.0f);
        std::vector<char> fixed_zero(pairs, 0);
        for (int p = 0; p < pairs; p++) {
            float m0 = std::max(1000.0f, car_mass_kg[p]);
            float m1 = std::max(1000.0f, car_mass_kg[p + 1]);
            a[p] = -1.0f / m0;
            c[p] = -1.0f / m1;
            b[p] = 1.0f / m0 + 1.0f / m1;
            r[p] = total[p + 1] / m1 - total[p] / m0;
            if (std::fabs(coupler_slack_m[p]) < COUPLER_SLACK_FREE_M) {
                fixed_zero[p] = 1;
                a[p] = 0.0f;
                b[p] = 1.0f;
                c[p] = 0.0f;
                r[p] = 0.0f;
            }
        }
        for (int iter = 0; iter < pairs + 2; iter++) {
            solve_tridiagonal(a, b, c, r, u);
            bool changed = false;
            for (int p = 0; p < pairs; p++) {
                if (fixed_zero[p]) continue;
                float slack = coupler_slack_m[p];
                // Stretched coupler can only pull (U < 0). Bunched coupler can
                // only push (U > 0). Zero impossible face forces and re-solve.
                if ((slack >= 0.0f && u[p] > 0.0f) || (slack < 0.0f && u[p] < 0.0f)) {
                    fixed_zero[p] = 1;
                    a[p] = 0.0f;
                    b[p] = 1.0f;
                    c[p] = 0.0f;
                    r[p] = 0.0f;
                    changed = true;
                }
            }
            if (!changed) break;
        }
        for (int p = 0; p < pairs; p++) {
            float f = clampf(u[p], -COUPLER_FORCE_LIMIT_N, COUPLER_FORCE_LIMIT_N);
            u[p] = f;
            coupler_force_n[p] = -f;  // positive = draft / tension
            max_coupler_force_n = std::max(max_coupler_force_n, std::fabs(f));
            car_coupler[p] += f;
            car_coupler[p + 1] -= f;
        }
    }

    // --- integrate each vehicle on its own mass -----------------------------
    for (int i = 0; i < n; i++) {
        float mass = std::max(1000.0f, car_mass_kg[i]);
        float v = car_v[i];
        if (moving[i]) {
            float net = applied_dyn[i] + car_coupler[i];
            float a = net / mass;
            float nv = v + a * dt;
            if (v != 0.0f && nv * v < 0.0f) nv = 0.0f;
            car_v[i] = nv;
        } else {
            float drive = drive_static[i] + car_coupler[i];
            float hold = static_hold[i];
            if (std::fabs(drive) > hold + 1e-3f) {
                float sgn = drive > 0.0f ? 1.0f : -1.0f;
                float a = (drive - sgn * hold) / mass;
                float dv = a * dt;
                if (std::fabs(dv) > 1e-5f) {
                    float nv = v + dv;
                    if (std::fabs(nv) < 1e-4f) nv = 0.0f;
                    car_v[i] = nv;
                }
            } else {
                car_v[i] = 0.0f;
            }
        }
    }

    // Slack stops: when a coupler reaches the end of its travel, the joined
    // cars take an inelastic impulse so the stop does not pass its limit.
    if (pairs > 0) {
        for (int iter = 0; iter < 200; iter++) {
            bool any = false;
            for (int p = 0; p < pairs; p++) {
                float v0 = car_v[p];
                float v1 = car_v[p + 1];
                float predicted = coupler_slack_m[p] + (v0 - v1) * dt;
                bool hit_upper = v0 > v1 && predicted > COUPLER_SLACK_MAX_M;
                bool hit_lower = v0 < v1 && predicted < -COUPLER_SLACK_MAX_M;
                if (hit_upper || hit_lower) {
                    float m0 = std::max(1000.0f, car_mass_kg[p]);
                    float m1 = std::max(1000.0f, car_mass_kg[p + 1]);
                    float v = (m0 * v0 + m1 * v1) / (m0 + m1);
                    car_v[p] = v;
                    car_v[p + 1] = v;
                    any = true;
                }
            }
            if (!any) break;
        }
    }

    // Advance positions and coupler slack with the final velocities.
    for (int i = 0; i < n; i++) {
        float before = car_s_m[i];
        car_s_m[i] += car_v[i] * dt;
        car_wheel_distance[i] += car_s_m[i] - before;
    }
    for (int p = 0; p < pairs; p++) {
        coupler_slack_m[p] += (car_v[p] - car_v[p + 1]) * dt;
        coupler_slack_m[p] = clampf(coupler_slack_m[p], -COUPLER_SLACK_MAX_M, COUPLER_SLACK_MAX_M);
    }

    // Keep the whole train on the line start, as the old single-body model did.
    float front_end = car_s_m[0] + 0.5f * car_length_m[0];
    float lower = std::max(0.0f, consist_length);
    if (front_end < lower) {
        float shift = lower - front_end;
        for (int i = 0; i < n; i++) car_s_m[i] += shift;
        if (car_v[0] < 0.0f) {
            for (int i = 0; i < n; i++) car_v[i] = 0.0f;
        }
    }

    // --- totals for the cab, HUD and sound ----------------------------------
    float total_traction = 0.0f, total_resistance = 0.0f, total_brake = 0.0f;
    for (int i = 0; i < n; i++) {
        total_traction += car_traction_n[i];
        total_resistance += car_resistance_n[i];
        total_brake += car_brake_n[i];
    }
    traction_n = total_traction;
    resistance_n = total_resistance;
    brake_force_n = total_brake;
    speed_mps = car_v[0];
    wheel_distance_m = car_wheel_distance[0];
    s_front = car_s_m[0] + 0.5f * car_length_m[0];
    brake_pipe_psi = car_pipe_psi[0];
    brake_cyl_psi = car_cyl_psi[0];

    if (!d.vehicles.empty() && d.kind != 3 && d.kind != 4) {
        fuel_pct = std::max(0.0f, fuel_pct - throttle_frac() * dt * 0.02f);
    }
    float target_main = 100.0f - throttle_frac() * 6.0f;
    main_res_psi += (target_main - main_res_psi) * (1.0f - std::exp(-dt / 2.0f));
}

float Sim::speed_kmh() const { return std::fabs(speed_mps) * kKphPerMps; }
float Sim::speed_mph() const { return std::fabs(speed_mps) / kMpsPerMph; }
float Sim::max_speed_kmh() const { return train_def(train_index).max_speed_kmh; }
float Sim::throttle_frac() const { return std::clamp(throttle, 0, 8) / 8.0f; }
float Sim::brake_frac() const { return std::clamp(std::max(brake, assist_brake), 0, 5) / 5.0f; }
float Sim::reverser_sign() const { return reverser == 0 ? 1.0f : (reverser == 2 ? -1.0f : 0.0f); }
float Sim::distance_to_stop_m() const {
    float b = brake_frac() * train_def(train_index).max_brake_kn * 1000.0f;
    if (b <= 1.0f) return -1.0f;
    float mass = train_def(train_index).mass_kg;
    return (speed_mps * speed_mps) * mass / (2.0f * b);
}

float Sim::traction_power_kw() const { return traction_n * speed_mps / 1000.0f; }
float Sim::amps() const {
    const TrainDef& d = train_def(train_index);
    float p = std::max(1.0f, d.power_kw);
    float load = std::clamp(traction_power_kw() / p, 0.0f, 1.0f);
    return load * 16.0f + (throttle_frac() > 0.0f ? 1.5f : 0.0f);
}
float Sim::load_pct() const {
    const TrainDef& d = train_def(train_index);
    float avail = d.power_kw * throttle_frac();
    if (avail <= 1.0f) return 0.0f;
    return std::clamp(traction_power_kw() / avail * 100.0f, 0.0f, 100.0f);
}

float Sim::car_s(const int car) const { return car < 0 || car >= (int)car_s_m.size() ? 0.0f : car_s_m[car]; }
float Sim::car_com_s(int car) const { return car_s(car); }
float Sim::car_mass(int car) const { return car < 0 || car >= (int)car_mass_kg.size() ? 0.0f : car_mass_kg[car]; }
float Sim::car_length(int car) const { return car < 0 || car >= (int)car_length_m.size() ? 0.0f : car_length_m[car]; }
float Sim::car_brake_ratio_at(int car) const {
    return car < 0 || car >= (int)car_brake_ratio.size() ? 0.0f : car_brake_ratio[car];
}
float Sim::car_speed_mps(int car) const { return car < 0 || car >= (int)car_v.size() ? 0.0f : car_v[car]; }
float Sim::car_brake_pipe_psi(int car) const {
    return car < 0 || car >= (int)car_pipe_psi.size() ? 0.0f : car_pipe_psi[car];
}
float Sim::car_brake_cyl_psi(int car) const {
    return car < 0 || car >= (int)car_cyl_psi.size() ? 0.0f : car_cyl_psi[car];
}
float Sim::car_traction_force_n(int car) const {
    return car < 0 || car >= (int)car_traction_n.size() ? 0.0f : car_traction_n[car];
}
float Sim::car_resistance_force_n(int car) const {
    return car < 0 || car >= (int)car_resistance_n.size() ? 0.0f : car_resistance_n[car];
}
float Sim::car_brake_force_n(int car) const {
    return car < 0 || car >= (int)car_brake_n.size() ? 0.0f : car_brake_n[car];
}
float Sim::car_gravity_force_n(int car) const {
    return car < 0 || car >= (int)car_gravity_n.size() ? 0.0f : car_gravity_n[car];
}
float Sim::car_tilt(int car) const { return car < 0 || car >= (int)car_tilt_rad.size() ? 0.0f : car_tilt_rad[car]; }
float Sim::coupler_slack(int i) const {
    return i < 0 || i >= (int)coupler_slack_m.size() ? 0.0f : coupler_slack_m[i];
}
float Sim::coupler_force(int i) const {
    return i < 0 || i >= (int)coupler_force_n.size() ? 0.0f : coupler_force_n[i];
}
float Sim::air_brake_command() const { return air_command; }

void Sim::set_car_s(int car, float s) {
    if (car < 0 || car >= (int)car_s_m.size()) return;
    car_s_m[car] = s;
    s_front = car_s_m[0] + 0.5f * car_length_m[0];
}
void Sim::set_car_speed_mps(int car, float v) {
    if (car < 0 || car >= (int)car_v.size()) return;
    car_v[car] = v;
    speed_mps = car_v[0];
}
void Sim::set_coupler_slack(int i, float slack) {
    if (i < 0 || i >= (int)coupler_slack_m.size()) return;
    coupler_slack_m[i] = clampf(slack, -COUPLER_SLACK_MAX_M, COUPLER_SLACK_MAX_M);
}
void Sim::set_car_brake_pipe_psi(int car, float psi) {
    if (car < 0 || car >= (int)car_pipe_psi.size()) return;
    car_pipe_psi[car] = clampf(psi, 0.0f, 250.0f);
    brake_pipe_psi = car_pipe_psi[0];
}
void Sim::set_car_brake_cyl_psi(int car, float psi) {
    if (car < 0 || car >= (int)car_cyl_psi.size()) return;
    car_cyl_psi[car] = clampf(psi, 0.0f, 250.0f);
    brake_cyl_psi = car_cyl_psi[0];
}
void Sim::set_car_tilt(int car, float rad) {
    if (car < 0 || car >= (int)car_tilt_rad.size()) return;
    car_tilt_rad[car] = rad;
}
void Sim::set_air_command(float frac) {
    air_command = clampf(frac, 0.0f, 1.0f);
    car_pipe_at_command = car_pipe_psi;
    air_command_time_s = air_time_s;
}

void Sim::notch_up() {
    if (brake > 0) {
        brake--;
    } else if (throttle < 8) {
        throttle++;
    }
}
void Sim::notch_down() {
    if (throttle > 0) throttle--;
}
void Sim::brake_apply() {
    if (throttle > 0) {
        throttle--;
    } else if (brake < 5) {
        brake++;
    }
}
void Sim::brake_release() {
    if (brake > 0) brake--;
}
void Sim::cycle_reverser() {
    // Only when stopped, as on a real locomotive.
    if (std::fabs(speed_mps) > 0.1f) return;
    reverser = (reverser + 1) % 3;
    if (reverser == 1) throttle = 0;
}
void Sim::emergency_brake() {
    brake = 5;
    throttle = 0;
    auto_brake = false;
    assist_brake = 0;
}

}  // namespace tcore
