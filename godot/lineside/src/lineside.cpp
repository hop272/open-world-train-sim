#include "ow/lineside.hpp"

namespace ow {

LinesideScene build_lineside(const CorridorData& data, const Projection& proj,
                             const DrivenLine& line, HeightFn rail_top_at, HeightFn ground_at,
                             const LinesideOptions& opt, const std::vector<ExtraRail>& extra_rails) {
  LinesideScene scene;
  if (opt.build_crossings)
    build_crossings(data, proj, line, rail_top_at, ground_at, opt, scene);
  if (opt.build_stations)
    build_stations(data, proj, line, rail_top_at, ground_at, opt, scene, extra_rails);
  return scene;
}

}  // namespace ow
