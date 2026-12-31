// Open World Train Sim: procedural models for the five built-in trains.
//
// Vehicle local frame: origin at rail top under the vehicle centre, +Y up,
// +Z toward the front of the train (the nose), +X to the train's side.
// Every vehicle is built by the C++ port of the Rust Open World mode's
// builders (train_rb.cpp and the port_*.cpp files): lofted body shells with
// the painterly livery textures, bogies, wheels, underframe, roof detail,
// pantograph, couplings, lettering and number plates.
// Wheelsets are separate axle meshes so Godot can spin them with the
// distance run.
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "hst_geom.h"
#include "train_core.h"
#include "train_rb.h"

namespace tcore {

// Turn a vehicle end-for-end (last car of a multiple unit has its cab at the
// back of the train). Exact same result as the Rust builder wrapping the
// vehicle in a group rotated 180 degrees about Y.
static void transform_mesh(MeshData& md, const Basis& B, V3 t) {
    for (auto& s : md.surfaces) {
        for (size_t k = 0; k + 5 < s.v.size(); k += 6) {
            V3 p = B.apply(V3(s.v[k], s.v[k + 1], s.v[k + 2])) + t;
            V3 n = B.apply(V3(s.v[k + 3], s.v[k + 4], s.v[k + 5]));
            s.v[k] = p.x;
            s.v[k + 1] = p.y;
            s.v[k + 2] = p.z;
            s.v[k + 3] = n.x;
            s.v[k + 4] = n.y;
            s.v[k + 5] = n.z;
        }
    }
}

static void flip_vehicle(VehicleModel& vm) {
    Basis B = rot_y(180.0f);
    transform_mesh(vm.body, B, V3());
    for (auto& a : vm.axles) {
        a.z = -a.z;
        transform_mesh(a.mesh, B, V3());
    }
    for (auto& l : vm.labels) {
        l.pos = B.apply(l.pos);
        l.basis = B.mul(l.basis);
    }
}

TrainModelData build_train(int index) {
    const TrainDef& d = train_def(index);
    TrainModelData out;
    out.consist_length = d.consist_length_m();
    int n = (int)d.vehicles.size();
    for (int i = 0; i < n; i++) {
        const VehicleDef& v = d.vehicles[i];
        Rb R;
        VC c = make_colors(R, v.livery, v.label, v.kind);
        float l = v.length_m;
        bool cab_at_front = !((index == 1 || index == 2 || index == 3) && i == n - 1);
        switch (index) {
            case 0:
                if (i == 0) {
                    build_class66(R, c, l);
                } else {
                    build_wagon(R, c, l);
                }
                break;
            case 1:
                if (v.kind == VK_POWER_CAR) {
                    build_hst_power_car(R, c, l, cab_at_front);
                } else {
                    build_mk3(R, c, l);
                }
                break;
            case 2:
                build_dmu_car(R, c, l);
                break;
            case 3:
                build_pendolino(R, c, l, v.label, v.kind);
                break;
            case 4:
            default:
                build_shunter(R, c, l);
                break;
        }
        VehicleModel vm;
        vm.body = R.mb.data;
        vm.cab_id = v.cab;
        for (auto& a : R.axles) {
            AxleMesh am;
            am.z = a.z;
            am.mesh = a.mb.data;
            vm.axles.push_back(std::move(am));
        }
        std::sort(vm.axles.begin(), vm.axles.end(),
                  [](const AxleMesh& a, const AxleMesh& b) { return a.z < b.z; });
        // The trailing vehicle of a unit faces the other way, so the cab is at
        // the outer end of the train. (The Class 08 and hoppers are symmetric.)
        if ((index == 1 && i == n - 1) || (index == 2 && i == n - 1) || (index == 3 && i == n - 1)) {
            flip_vehicle(vm);
        }
        out.vehicles.push_back(std::move(vm));
    }
    return out;
}

}  // namespace tcore
