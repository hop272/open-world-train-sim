#!/usr/bin/env bash
# Build the C++ core (GDExtension) with CMake into godot/bin/libow_native.so.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
"$HERE/get_godot_cpp.sh"
CMAKE="${CMAKE:-cmake}"
if ! command -v "$CMAKE" >/dev/null 2>&1; then CMAKE="$HOME/.local/bin/cmake"; fi
"$CMAKE" -S "$HERE/../native" -B "$HERE/../native/build" -DCMAKE_BUILD_TYPE=Release
"$CMAKE" --build "$HERE/../native/build" -j"$(nproc)"
echo "built: $(ls -l "$HERE/../bin/libow_native.so")"
