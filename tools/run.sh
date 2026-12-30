#!/usr/bin/env bash
# Build what is out of date, import the Godot project when needed, then run it.
#
# Usage:
#   ./tools/run.sh [godot arguments...]
#
# Environment:
#   GODOT_BIN  Godot 4.5 binary (default: godot4 or godot on PATH)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
if [[ -z "$GODOT_BIN" || ! -x "$GODOT_BIN" ]]; then
    printf 'run.sh: Godot 4.5 binary not found.\n' >&2
    printf 'Set GODOT_BIN to the Godot binary, for example:\n' >&2
    printf '  GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64 ./tools/run.sh\n' >&2
    exit 1
fi

fail() {
    printf 'run.sh: %s failed.\n' "$1" >&2
    exit 1
}

# Return 0 when any file under the given paths is newer than the output file.
newer_than() {
    local out="$1"
    shift
    local paths=()
    local p
    for p in "$@"; do
        if [[ -e "$p" ]]; then
            paths+=("$p")
        fi
    done
    if [[ ${#paths[@]} -eq 0 ]]; then
        return 1
    fi
    [[ -n "$(find "${paths[@]}" -type f -newer "$out" -print -quit 2>/dev/null)" ]]
}

LINK=""
cleanup() {
    if [[ -n "$LINK" ]]; then
        rm -rf "$LINK"
    fi
}
trap cleanup EXIT

# 1. Check the world core (godot/bin/libow_native.so).
CORE_SO="godot/bin/libow_native.so"
CORE_DEPS=(
    godot/native/CMakeLists.txt
    godot/native/src
    godot/data/src
    godot/data/include
    godot/data/third_party/miniz
    godot/data/third_party/nlohmann
    godot/lineside/src
    godot/lineside/include
    godot/scenery/src
    godot/scenery/include
)
need_core=0
if [[ ! -f "$CORE_SO" ]] || newer_than "$CORE_SO" "${CORE_DEPS[@]}"; then
    need_core=1
fi

GCPP_DEBUG_LIB="godot/native/build/bin/libgodot-cpp.linux.template_debug.x86_64.a"
GCPP_RELEASE_LIB="godot/native/build/bin/libgodot-cpp.linux.template_release.x86_64.a"
GCPP_GEN="godot/native/build/third_party/godot-cpp/gen/include/godot_cpp/core/version.hpp"
if [[ "$need_core" -eq 1 || ! -f "$GCPP_DEBUG_LIB" || ! -f "$GCPP_RELEASE_LIB" || ! -f "$GCPP_GEN" ]]; then
    printf 'run.sh: building the world core...\n'
    bash godot/tools/build_native.sh || fail "world core build"
else
    printf 'run.sh: world core is up to date.\n'
fi

# 2. Check the train core (debug and release libraries).
TRAIN_DBG="godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so"
TRAIN_REL="godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so"
TRAIN_DEPS=(
    godot/trains/native/build.sh
    godot/trains/native/tools
    godot/trains/native/train_core.gdextension
    "$GCPP_DEBUG_LIB"
    "$GCPP_RELEASE_LIB"
)
shopt -s nullglob
TRAIN_DEPS+=(godot/trains/native/*.cpp godot/trains/native/*.h)
shopt -u nullglob
need_train=0
if [[ ! -f "$TRAIN_DBG" ]] || newer_than "$TRAIN_DBG" "${TRAIN_DEPS[@]}"; then
    need_train=1
fi
if [[ ! -f "$TRAIN_REL" ]] || newer_than "$TRAIN_REL" "${TRAIN_DEPS[@]}"; then
    need_train=1
fi
if [[ "$need_train" -eq 1 ]]; then
    printf 'run.sh: building the train core...\n'
    LINK="$(mktemp -d /tmp/ow-gcpp-run-XXXXXX)"
    ln -s "$ROOT/godot/native/third_party/godot-cpp/include" "$LINK/include"
    ln -s "$ROOT/godot/native/third_party/godot-cpp/gdextension" "$LINK/gdextension"
    ln -s "$ROOT/godot/native/build/third_party/godot-cpp/gen" "$LINK/gen"
    ln -s "$ROOT/godot/native/build/bin" "$LINK/bin"
    TARGET=template_debug GODOT_CPP="$LINK" bash godot/trains/native/build.sh || fail "train core build (template_debug)"
    TARGET=template_release GODOT_CPP="$LINK" bash godot/trains/native/build.sh || fail "train core build (template_release)"
    rm -rf "$LINK"
    LINK=""
else
    printf 'run.sh: train core is up to date.\n'
fi

# 3. Import the project on the first run or when a project file is newer than
#    the last import. The marker lives in godot/.godot/ (not committed).
IMPORT_STAMP="godot/.godot/run_import.stamp"
need_import=0
if [[ ! -f "$IMPORT_STAMP" || ! -f "godot/.godot/extension_list.cfg" ]]; then
    need_import=1
elif find godot \
        \( -path 'godot/.godot' -o -path 'godot/native/build' -o -path 'godot/native/third_party' \
           -o -path 'godot/trains/native/bin' -o -path 'godot/lineside/build' \
           -o -path 'godot/data/build' -o -path 'godot/export' \) -prune -o \
        -type f -newer "$IMPORT_STAMP" -print -quit 2>/dev/null | grep -q .; then
    need_import=1
fi
if [[ "$need_import" -eq 1 ]]; then
    printf 'run.sh: importing the Godot project (headless)...\n'
    mkdir -p "$(dirname "$IMPORT_STAMP")"
    "$GODOT_BIN" --headless --path godot --import || fail "Godot import"
    touch "$IMPORT_STAMP"
else
    printf 'run.sh: Godot import is up to date.\n'
fi

# 4. Start the game. Extra arguments go to Godot.
printf 'run.sh: starting %s --path godot %s\n' "$GODOT_BIN" "$*"
exec "$GODOT_BIN" --path godot "$@"
