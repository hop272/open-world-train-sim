#include "ow/lineside.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace ow {

LinesideScene build_lineside(const CorridorData& data, const Projection& proj,
                             const DrivenLine& line, HeightFn rail_top_at, HeightFn ground_at,
                             const LinesideOptions& opt, const std::vector<ExtraRail>& extra_rails) {
  LinesideScene scene;
  const bool tm_on = std::getenv("OW_TIMING") != nullptr;
  const auto now_ms = []() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
  double t0 = now_ms();
  if (opt.build_crossings)
    build_crossings(data, proj, line, rail_top_at, ground_at, opt, scene);
  double t1 = now_ms();
  if (opt.build_stations)
    build_stations(data, proj, line, rail_top_at, ground_at, opt, scene, extra_rails);
  if (tm_on)
    std::fprintf(stderr, "[ow_timing] ls_parts: crossings=%.0f stations=%.0f ms\n", t1 - t0, now_ms() - t1);
  return scene;
}

}  // namespace ow
