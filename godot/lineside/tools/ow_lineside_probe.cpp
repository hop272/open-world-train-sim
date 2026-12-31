// Command line probe for the lineside builder.
//   ow_lineside_probe LAT LON HALF_M CACHE_DIR OUT_JSON [RAIL_ID] [--offline]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ow/data.hpp"
#include "ow/lineside.hpp"

using namespace ow;

static bool active_rail(const RailWay& w) {
  return w.railway == "rail" || w.railway == "light_rail" || w.railway == "narrow_gauge";
}

int main(int argc, char** argv) {
  if (argc < 6) {
    std::printf("usage: ow_lineside_probe LAT LON HALF_M CACHE_DIR OUT_JSON [RAIL_ID] [--offline]\n");
    return 2;
  }
  LatLon origin{std::atof(argv[1]), std::atof(argv[2])};
  double half = std::atof(argv[3]);
  CacheConfig cfg = default_cache_config();
  cfg.cache_dir = argv[4];
  std::string out_path = argv[5];
  long long rail_id = 0;
  if (argc >= 7 && argv[6][0] != '-') rail_id = std::atoll(argv[6]);
  for (int i = 6; i < argc; ++i)
    if (std::strcmp(argv[i], "--offline") == 0) cfg.offline = true;

  Projection proj(origin);
  if (!proj.ok()) {
    std::printf("projection error: %s\n", proj.error().c_str());
    return 1;
  }
  CorridorStore store(cfg);
  Bbox bbox = Bbox::around(origin, half);
  CorridorData data = store.load(bbox);
  if (!store.last_error().empty()) std::printf("load error: %s\n", store.last_error().c_str());
  std::printf("%s\n", data.summary().c_str());

  const RailWay* chosen = nullptr;
  if (rail_id != 0) {
    chosen = data.rail_way(rail_id);
  } else {
    LocalPoint c = proj.to_local(origin);
    double best = 1e30;
    for (auto& w : data.rail_ways) {
      if (w.points.size() < 2 || !active_rail(w)) continue;
      for (std::size_t i = 0; i + 1 < w.points.size(); ++i) {
        LocalPoint a = proj.to_local(w.points[i]), b = proj.to_local(w.points[i + 1]);
        double dx = b.x - a.x, dn = b.north - a.north;
        double l2 = dx * dx + dn * dn;
        double t = l2 > 1e-12 ? std::clamp(((c.x - a.x) * dx + (c.north - a.north) * dn) / l2, 0.0, 1.0) : 0.0;
        double qx = a.x + dx * t, qn = a.north + dn * t;
        double d = std::sqrt((c.x - qx) * (c.x - qx) + (c.north - qn) * (c.north - qn));
        if (d < best) {
          best = d;
          chosen = &w;
        }
      }
    }
  }
  if (!chosen) {
    std::printf("no driven rail way found\n");
    return 1;
  }
  std::printf("driven rail: id=%lld name='%s' %.6f,%.6f pts=%zu\n", chosen->id,
              chosen->name.c_str(), chosen->points.front().lat, chosen->points.front().lon,
              chosen->points.size());

  DemCache dem(cfg);
  double h0 = 0;
  std::string derr;
  if (dem.height(origin, &h0, &derr)) std::printf("DEM at origin: %.2f m\n", h0);
  else std::printf("DEM error: %s\n", derr.c_str());
  dem.warm_bbox(bbox);
  HeightFn ground = [&](LatLon p) {
    double h = 0;
    std::string e;
    return dem.height(p, &h, &e) ? h : 0.0;
  };
  HeightFn rail_top = [&](LatLon p) { return ground(p) + 0.25; };
  DrivenLine line(chosen->points, proj, rail_top);
  LinesideScene scene = build_lineside(data, proj, line, rail_top, ground, LinesideOptions());
  for (auto& d : scene.diagnostics) std::printf("  %s\n", d.c_str());
  std::printf("summary: crossings=%zu stations=%zu deck_tris=%zu road_tris=%zu platform_tris=%zu\n",
              scene.crossings.size(), scene.stations.size(), scene.deck_mesh.indices.size() / 3,
              scene.road_mesh.indices.size() / 3, scene.platform_mesh.indices.size() / 3);
  if (!scene.write_json(out_path)) {
    std::printf("could not write %s\n", out_path.c_str());
    return 1;
  }
  std::printf("wrote %s\n", out_path.c_str());
  return 0;
}
