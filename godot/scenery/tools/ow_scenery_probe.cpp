// Headless probe for the scenery builder: builds a real corridor through the
// world core (same code path as the game, no Godot) and prints the counts per
// source dataset, the rail spans and the triangle counts.
//
//   ow_scenery_probe <cache_dir> <area> <lat> <lon> <heading_deg> <back> <ahead> <ground_half> [json_out]
#include "ow_core.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 9) {
    std::fprintf(stderr, "usage: %s <cache_dir> <area> <lat> <lon> <heading_deg> <back> <ahead> <ground_half> [json_out]\n",
                 argv[0]);
    return 2;
  }
  ow::WorldConfig cfg;
  cfg.cache_dir = argv[1];
  cfg.area = argv[2];
  cfg.start_lat = std::atof(argv[3]);
  cfg.start_lon = std::atof(argv[4]);
  cfg.heading_deg = std::atof(argv[5]);
  cfg.back = std::atof(argv[6]);
  cfg.ahead = std::atof(argv[7]);
  cfg.ground_half = std::atof(argv[8]);
  const double track_half = cfg.ground_half - 80.0;
  cfg.track_half = track_half;
  if (const char* nz = std::getenv("OW_NWR_ZIP"); nz && *nz) {
    cfg.nwr_zip = nz;
    cfg.map_source = "nwr";
  }

  // OW_STREAM_TEST=1 uses the streamed world path the game uses: prepare the
  // corridor, build every tile's geometry, and sum the tunnel lining mesh so the
  // tile partition and the new s_tunnel mesh are checked headlessly.
  if (std::getenv("OW_STREAM_TEST")) {
    ow::World W;
    auto ts0 = std::chrono::steady_clock::now();
    if (!W.prepare_stream(cfg)) {
      std::fprintf(stderr, "stream prepare failed: %s\n", W.error.c_str());
      return 1;
    }
    int nt = W.tile_count();
    long long tun_tris = 0, struct_tris = 0, tunnel_tiles = 0;
    long long ground_tris = 0, ballast_tris = 0;
    for (int k = 0; k < nt; ++k) {
      ow::TileGeom g;
      W.build_tile_geom(k, g);
      long long tt = (long long)g.s_tunnel.tri_count();
      tun_tris += tt;
      struct_tris += (long long)g.s_structure.tri_count();
      if (tt > 0) ++tunnel_tiles;
      ground_tris += (long long)g.ground.tri_count() + (long long)g.ground_shell.tri_count();
      ballast_tris += (long long)g.ballast.tri_count() + (long long)g.rails.tri_count();
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
    std::printf("stream built in %.0f ms: route %.0f m, tiles %d\n", ms, W.stats.route_len, nt);
    std::printf("spans (%zu):\n", W.spans.size());
    for (const owx::RailSpanInfo& sp : W.spans)
      std::printf("  %s world s=%.1f..%.1f (len %.1f m) tracks=%d half_w=%.2f\n",
                  sp.kind == 1 ? "tunnel" : "bridge", sp.s0, sp.s1, sp.s1 - sp.s0, sp.tracks, sp.half_w);
    std::printf("stream tris: tunnel=%lld structure=%lld ground=%lld ballast+rails=%lld tunnel_tiles=%lld rail_tunnels=%d tunnel_portals=%d\n",
                tun_tris, struct_tris, ground_tris, ballast_tris, tunnel_tiles, W.rail_tunnels, W.tunnel_portals);
    std::printf("scenery_stats:\n");
    for (const auto& kv : W.scenery_stats) std::printf("  %-24s %d\n", kv.first.c_str(), kv.second);
    int ew = 0, ewo = 0, om = 0, os = 0;
    for (const auto& kv : W.scenery_stats) {
      if (kv.first == "electrified_ways") ew = kv.second;
      if (kv.first == "electrified_ways_ole") ewo = kv.second;
      if (kv.first == "ole_masts") om = kv.second;
      if (kv.first == "ole_spans") os = kv.second;
    }
    std::printf("OLE check: electrified_ways=%d ways_with_ole=%d ole_masts=%d ole_spans=%d\n", ew, ewo, om, os);
    if (ew > 0 && (ewo < ew || om <= 0 || os <= 0)) { std::printf("OLE check: FAIL\n"); return 1; }
    std::printf("OLE check: PASS\n");
    return 0;
  }

  ow::World W;
  auto t0 = std::chrono::steady_clock::now();
  bool ok = W.load_and_build(cfg);
  auto t1 = std::chrono::steady_clock::now();
  double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  if (!ok) {
    std::fprintf(stderr, "build failed: %s\n", W.error.c_str());
    return 1;
  }
  std::printf("built in %.0f ms: route %.0f m, tracks %.0f m, ground tris %.0f, crossings %d, stations %d\n", ms,
              W.stats.route_len, W.stats.track_len, W.stats.ground_tris, W.stats.crossings, W.stats.stations);
  std::printf("spans (%zu):\n", W.spans.size());
  for (const owx::RailSpanInfo& s : W.spans) {
    // spans are in world s: sample rail, natural and built ground along the span
    double rail0 = W.rail_level_at_s(s.s0), railm = W.rail_level_at_s(0.5 * (s.s0 + s.s1));
    double rail1 = W.rail_level_at_s(s.s1);
    std::printf("  %s world s=%.1f..%.1f (len %.1f m) rail=%.2f/%.2f/%.2f tracks=%d half_w=%.2f\n",
                s.kind == 1 ? "tunnel" : "bridge", s.s0, s.s1, s.s1 - s.s0, rail0, railm, rail1,
                s.tracks, s.half_w);
    for (int k = 0; k <= 4; ++k) {
      double s_w = s.s0 + (s.s1 - s.s0) * k / 4.0;
      ow::Vec2 p{}, dir{}, lat{};
      W.route_frame(s_w, p, dir, lat);
      double nat = W.natural_height(p.x, p.z), g = W.ground_height(p.x, p.z);
      std::printf("      k=%d world_s=%.1f rail=%.2f natural=%.2f ground=%.2f (rail-nat %.2f, rail-ground %.2f)\n", k, s_w,
                  W.rail_level_at_s(s_w), nat, g, W.rail_level_at_s(s_w) - nat, W.rail_level_at_s(s_w) - g);
    }
  }
  if (const char* dm = std::getenv("OW_SCENERY_DEBUG")) {
    (void)dm;
    std::printf("signal marks (%zu):\n", W.s_signal_marks.size());
    for (const auto& m : W.s_signal_marks) std::printf("  sig x=%.1f y=%.2f z=%.1f\n", m[0], m[1], m[2]);
  }
  std::printf("tris: buildings=%u signals=%u trees=%u bushes=%u barriers=%u water=%u roads=%u structures=%u total=%.0f\n",
              W.s_building.tri_count(), W.s_signal.tri_count(), W.s_tree.tri_count(), W.s_bush.tri_count(),
              W.s_barrier.tri_count(), W.s_water.tri_count(), W.s_road.tri_count(), W.s_structure.tri_count(),
              W.scenery_tris);
  int ew = 0, om = 0, os = 0;
  for (const auto& kv : W.scenery_stats) {
    if (kv.first == "electrified_ways") ew = kv.second;
    if (kv.first == "ole_masts") om = kv.second;
    if (kv.first == "ole_spans") os = kv.second;
  }
  std::printf("OLE check: electrified_ways=%d ole_masts=%d ole_spans=%d (%s)\n", ew, om, os,
              (ew == 0 || (om > 0 && os > 0)) ? "PASS" : "FAIL");
  std::printf("counts:\n");
  std::string json = "{";
  bool first = true;
  for (const auto& kv : W.scenery_stats) {
    std::printf("  %-24s %d\n", kv.first.c_str(), kv.second);
    if (!first) json += ",";
    first = false;
    json += "\"" + kv.first + "\":" + std::to_string(kv.second);
  }
  json += ",\"scenery_tris\":" + std::to_string((long long)W.scenery_tris) + "}";
  if (argc >= 10) {
    std::ofstream f(argv[9]);
    f << json << "\n";
  }
  if (!W.lineside_note.empty()) std::printf("lineside note:\n%s\n", W.lineside_note.c_str());
  if (!W.scenery_note.empty()) std::printf("scenery note:\n%s\n", W.scenery_note.c_str());
  if (ew > 0 && (om <= 0 || os <= 0)) return 1;
  return 0;
}
