#include "ow/lineside.hpp"

namespace ow {

LinesideScene build_lineside(const CorridorData& data, const Projection& proj,
                             const DrivenLine& line, HeightFn rail_top_at, HeightFn ground_at,
                             const LinesideOptions& opt) {
  LinesideScene scene;
  if (opt.build_crossings)
    build_crossings(data, proj, line, rail_top_at, ground_at, opt, scene);
  if (opt.build_stations)
    build_stations(data, proj, line, rail_top_at, ground_at, opt, scene);
  return scene;
}

}  // namespace ow
