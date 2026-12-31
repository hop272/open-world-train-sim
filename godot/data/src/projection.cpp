#include "ow/data.hpp"

#include <proj.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ow {

namespace {

std::string fmt(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.10f", v);
  return buf;
}

}  // namespace

struct Projection::Impl {
  PJ_CONTEXT* ctx = nullptr;
  PJ* pj = nullptr;
};

Projection::Projection(LatLon origin) : origin_(origin) {
  impl_ = std::make_unique<Impl>();
  impl_->ctx = proj_context_create();
  if (!impl_->ctx) {
    error_ = "PROJ context creation failed";
    return;
  }
  // Allow tests and packaged builds to point PROJ at a proj.db folder.
  if (const char* db = std::getenv("PROJ_DATA_DIR")) {
    std::string path = std::string(db) + "/proj.db";
    proj_context_set_database_path(impl_->ctx, path.c_str(), nullptr, nullptr);
  }
  std::string src = "+proj=longlat +datum=WGS84 +no_defs";
  std::string dst = "+proj=tmerc +lat_0=" + fmt(origin.lat) + " +lon_0=" + fmt(origin.lon) +
                    " +k=1 +x_0=0 +y_0=0 +datum=WGS84 +units=m +no_defs";
  PJ* raw = proj_create_crs_to_crs(impl_->ctx, src.c_str(), dst.c_str(), nullptr);
  if (!raw) {
    error_ = "PROJ could not create the local projection";
    return;
  }
  // Normalise axis order so input is lon,lat and output is east,north.
  impl_->pj = proj_normalize_for_visualization(impl_->ctx, raw);
  proj_destroy(raw);
  if (!impl_->pj) {
    error_ = "PROJ could not normalise the local projection";
    return;
  }
  ok_ = true;
}

Projection::~Projection() {
  if (impl_) {
    if (impl_->pj) proj_destroy(impl_->pj);
    if (impl_->ctx) proj_context_destroy(impl_->ctx);
  }
}

bool Projection::ok() const { return ok_; }
const std::string& Projection::error() const { return error_; }

LocalPoint Projection::to_local(LatLon p) const {
  if (!ok_) return {0.0, 0.0};
  PJ_COORD in = proj_coord(p.lon, p.lat, 0.0, 0.0);
  PJ_COORD out = proj_trans(impl_->pj, PJ_FWD, in);
  if (out.v[0] == HUGE_VAL || std::isnan(out.v[0])) return {0.0, 0.0};
  return {out.v[0], out.v[1]};
}

LatLon Projection::from_local(LocalPoint p) const {
  if (!ok_) return origin_;
  PJ_COORD in = proj_coord(p.x, p.north, 0.0, 0.0);
  PJ_COORD out = proj_trans(impl_->pj, PJ_INV, in);
  return {out.v[1], out.v[0]};
}

Vec3 Projection::to_world(LatLon p, double height_m) const {
  LocalPoint lp = to_local(p);
  return {lp.x, height_m, -lp.north};
}

Vec3 Projection::to_world(LocalPoint p, double height_m) const {
  return {p.x, height_m, -p.north};
}

}  // namespace ow
