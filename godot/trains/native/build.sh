#!/usr/bin/env bash
# Build the C++ train core as a Godot 4 GDExtension library.
#
#   GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh
#
# Needs a built godot-cpp for the matching Godot version:
#   scons -C "$GODOT_CPP" platform=linux target=template_debug
# The library is written to godot/trains/native/bin/ and loaded through
# train_core.gdextension (in the game project) or train_core_test.gdextension
# (in the pre-merge test project whose root is godot/trains/).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT_CPP="${GODOT_CPP:-$HERE/../../../godot-cpp}"
TARGET="${TARGET:-template_debug}"
CXX="${CXX:-g++}"
if [ ! -f "$HERE/cab_data.h" ] || [ "$HERE/tools/gen_cabs.py" -nt "$HERE/cab_data.h" ]; then
    python3 "$HERE/tools/gen_cabs.py"
fi
mkdir -p "$HERE/bin"
"$CXX" -std=c++17 -O2 -fPIC -shared -Wall \
    -I"$HERE" -I"$GODOT_CPP/include" -I"$GODOT_CPP/gen/include" -I"$GODOT_CPP/gdextension" \
    "$HERE/train_core.cpp" "$HERE/train_models.cpp" "$HERE/train_cabs.cpp" "$HERE/cab_faces.cpp" "$HERE/train_extension.cpp" \
    "$GODOT_CPP/bin/libgodot-cpp.linux.$TARGET.x86_64.a" \
    -o "$HERE/bin/libtrain_core.linux.$TARGET.x86_64.so" -lpthread -ldl -lm
echo "built $HERE/bin/libtrain_core.linux.$TARGET.x86_64.so"
