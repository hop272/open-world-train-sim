#!/usr/bin/env bash
# Build the headless scenery probe (no Godot, no godot-cpp): plain g++ against
# the world core, the lineside builder and the scenery builder.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
godot="$here/../.."
out="${1:-/tmp/ow_scenery_probe}"
g++ -std=c++17 -O2 -w \
  -I "$godot/native/src" \
  -I "$godot/lineside/include" \
  -I "$godot/scenery/include" \
  -I "$godot/scenery/src" \
  -I "$godot/data/include" \
  -I "$godot/data/src" \
  -I "$godot/data/third_party" \
  -I "$godot/data/third_party/nlohmann" \
  "$here/ow_scenery_probe.cpp" \
  "$godot/native/src/ow_core.cpp" \
  "$godot/native/src/ow_lineside_bridge.cpp" \
  "$godot/native/src/ow_nwr.cpp" \
  "$godot/data/third_party/miniz/miniz.c" \
  "$godot/data/third_party/miniz/miniz_tdef.c" \
  "$godot/data/third_party/miniz/miniz_tinfl.c" \
  "$godot/data/third_party/miniz/miniz_zip.c" \
  "$godot/lineside/src/lineside.cpp" \
  "$godot/lineside/src/crossings.cpp" \
  "$godot/lineside/src/stations.cpp" \
  "$godot/lineside/src/mesh.cpp" \
  "$godot/scenery/src/parse.cpp" \
  "$godot/scenery/src/scenery.cpp" \
  "$godot/scenery/src/buildings.cpp" \
  "$godot/scenery/src/vegetation.cpp" \
  "$godot/scenery/src/items.cpp" \
  "$godot/scenery/src/catenary.cpp" \
  "$godot/scenery/src/water_roads.cpp" \
  "$godot/scenery/src/roads.cpp" \
  "$godot/scenery/src/structures.cpp" \
  "$godot/data/src/util.cpp" \
  -o "$out"
echo "built $out"
