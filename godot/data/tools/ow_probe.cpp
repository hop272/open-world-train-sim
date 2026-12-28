// Small command line probe for the C++ data layer.
//
//   ow_probe project LAT LON
//   ow_probe corridor LAT LON HALF_M [cache_dir] [--offline]
//   ow_probe dem LAT LON HALF_M [cache_dir]
//   ow_probe nwr [nwr_dir]
//   ow_probe stream LAT LON [heading_deg]

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "ow/data.hpp"

using namespace ow;

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf(
        "usage:\n  ow_probe project LAT LON\n  ow_probe corridor LAT LON HALF_M [cache] [--offline]\n"
        "  ow_probe dem LAT LON HALF_M [cache]\n  ow_probe nwr [dir]\n  ow_probe stream LAT LON\n");
    return 2;
  }
  std::string cmd = argv[1];
  if (cmd == "project" && argc >= 4) {
    LatLon o{std::atof(argv[2]), std::atof(argv[3])};
    Projection p(o);
    std::printf("proj ok=%d err=%s\n", (int)p.ok(), p.error().c_str());
    LocalPoint l = p.to_local(o);
    std::printf("origin -> %.3f %.3f\n", l.x, l.north);
    LocalPoint e = p.to_local({o.lat, o.lon + 0.01});
    LatLon back = p.from_local(e);
    std::printf("+0.01 lon -> east %.3f m (%.5f,%.5f)\n", e.x, back.lat, back.lon);
    return p.ok() ? 0 : 1;
  }
  if (cmd == "corridor" && argc >= 5) {
    LatLon c{std::atof(argv[2]), std::atof(argv[3])};
    double half = std::atof(argv[4]);
    CacheConfig cfg = default_cache_config();
    if (argc >= 6 && argv[5][0] != '-') cfg.cache_dir = argv[5];
    if (argc >= 7 && std::strcmp(argv[6], "--offline") == 0) cfg.offline = true;
    CorridorStore store(cfg);
    Bbox b = Bbox::around(c, half);
    CorridorData d = store.load(b);
    if (!store.last_error().empty()) std::printf("error: %s\n", store.last_error().c_str());
    std::printf("%s\n", d.summary().c_str());
    int drivable = 0, crossings_nodes = 0;
    for (auto& r : d.roads)
      if (r.is_drivable) ++drivable;
    for (auto& n : d.rail_nodes)
      if (n.kind == "level_crossing" || n.kind == "crossing") crossings_nodes++;
    std::printf("drivable roads=%d, crossing nodes=%d\n", drivable, crossings_nodes);
    for (auto& s : d.stations) {
      std::printf("  station %lld '%s' %s at %.6f,%.6f\n", s.id, s.name.c_str(), s.kind.c_str(),
                  s.pos.lat, s.pos.lon);
    }
    for (auto& w : d.rail_ways) {
      std::printf("  rail %lld %s name='%s' usage='%s' service='%s' pts=%zu bridge=%d tunnel=%d\n",
                  w.id, w.railway.c_str(), w.name.c_str(), w.usage.c_str(), w.service.c_str(),
                  w.points.size(), (int)w.bridge, (int)w.tunnel);
    }
    return d.rail_ways.empty() ? 1 : 0;
  }
  if (cmd == "dem" && argc >= 5) {
    LatLon c{std::atof(argv[2]), std::atof(argv[3])};
    double half = std::atof(argv[4]);
    CacheConfig cfg = default_cache_config();
    if (argc >= 6) cfg.cache_dir = argv[5];
    DemCache dem(cfg);
    double h = 0;
    std::string err;
    if (!dem.height(c, &h, &err)) {
      std::printf("error: %s\n", err.c_str());
      return 1;
    }
    std::printf("height %.2f m at %.6f,%.6f\n", h, c.lat, c.lon);
    Bbox b = Bbox::around(c, half);
    if (!dem.warm_bbox(b, &err)) {
      std::printf("warm error: %s\n", err.c_str());
      return 1;
    }
    std::printf("warmed bbox %.5f,%.5f..%.5f,%.5f tiles=%d\n", b.south, b.west, b.north, b.east,
                dem.open_tiles());
    return 0;
  }
  if (cmd == "nwr") {
    std::string dir = argc >= 3 ? argv[2] : default_nwr_dir();
    NwrModel m;
    std::string err;
    if (!load_nwr_dir(dir, m, err)) {
      std::printf("nwr: %s\n", err.c_str());
      return 1;
    }
    std::printf("%s\n", m.summary().c_str());
    return 0;
  }
  if (cmd == "stream" && argc >= 4) {
    LatLon c{std::atof(argv[2]), std::atof(argv[3])};
    double heading = argc >= 5 ? std::atof(argv[4]) * 3.14159265358979323846 / 180.0 : 0.0;
    CorridorStreamer s(default_cache_config(), c, 1500.0, 1500.0, 3000.0, 400.0);
    s.load_around(c, true);
    std::printf("stream around: tiles=%zu loaded=%d err=%s\n", s.tiles().size(), s.tiles_loaded(),
                s.last_error().c_str());
    // Move 2.5 km north and stream ahead.
    LatLon moved{c.lat + 2500.0 / 110574.0, c.lon};
    s.update(moved, heading, true);
    CorridorData m = s.merged();
    std::printf("stream moved: tiles=%zu loaded=%d unloaded=%d merged: %s\n", s.tiles().size(),
                s.tiles_loaded(), s.tiles_unloaded(), m.summary().c_str());
    return 0;
  }
  std::printf("bad arguments\n");
  return 2;
}
