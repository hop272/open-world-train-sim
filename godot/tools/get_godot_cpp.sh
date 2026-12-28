#!/usr/bin/env bash
# Fetch godot-cpp (GDExtension C++ bindings) for the build. Not committed.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DEST="$HERE/../native/third_party/godot-cpp"
BRANCH="${GODOT_CPP_BRANCH:-4.5}"
if [ ! -f "$DEST/CMakeLists.txt" ]; then
    mkdir -p "$(dirname "$DEST")"
    git clone --depth 1 --branch "$BRANCH" https://github.com/godotengine/godot-cpp.git "$DEST"
fi
echo "godot-cpp ready at $DEST"
