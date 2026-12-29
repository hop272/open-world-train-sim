// HST power car body stations and nose surface, ported from the Rust Open
// World mode (src/hst_livery.rs, main-rc 110c67de).
#pragma once
#include "train_core.h"

namespace tcore {

struct HstSt {
    float z, w, y0, y1, shoulder, arch;
};

// Class 43 power car stations, rear end (-8.65) to nose tip (+8.75).
extern const HstSt HST_STATIONS[19];
extern const int HST_STATION_COUNT;

// Half width of a station section at height y (right half), or -1 when y is
// outside the section.
float hst_section_half_width_at_y(const HstSt& st, float y);
// Station parameters interpolated along the loft at z.
HstSt hst_loft_station_at_z(float z);
// Z of the lofted nose surface at (x, y), or -1 when outside the body.
float hst_nose_surface_z(float x, float y);

}  // namespace tcore
