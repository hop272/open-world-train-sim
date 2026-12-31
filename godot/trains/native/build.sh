#!/usr/bin/env bash
# Build the C++ train core as a Godot 4 GDExtension library.
#
#   GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh
#
# Needs a built godot-cpp for the matching Godot version (built by
# godot/tools/build_native.sh with CMake):
#   bash godot/tools/build_native.sh
# The library is written to godot/trains/native/bin/ and loaded through
# train_core.gdextension (in the game project) or train_core_test.gdextension
# (in the pre-merge test project whose root is godot/trains/).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

tool_path() {
    local cand="$1"
    local path
    if [[ "$cand" == */* ]]; then
        [[ -x "$cand" ]] || return 1
        path="$cand"
    else
        path="$(command -v "$cand" 2>/dev/null)" || return 1
        [[ -x "$path" ]] || return 1
    fi
    "$path" --version >/dev/null 2>&1 || return 1
    printf '%s\n' "$path"
}

find_tool() {
    local env_name="$1"
    shift
    local cand path dir
    if [[ -n "$env_name" && -n "${!env_name:-}" ]]; then
        if path="$(tool_path "${!env_name}")"; then
            printf '%s\n' "$path"
            return 0
        fi
    fi
    for cand in "$@"; do
        if path="$(tool_path "$cand")"; then
            printf '%s\n' "$path"
            return 0
        fi
    done
    for dir in /usr/bin /usr/local/bin "$HOME/.local/bin"; do
        for cand in "$@"; do
            if [[ -x "$dir/$cand" ]] && path="$(tool_path "$dir/$cand")"; then
                printf '%s\n' "$path"
                return 0
            fi
        done
    done
    return 1
}

CXX_BIN="$(find_tool CXX g++ c++ clang++ || true)"
if [[ -z "$CXX_BIN" ]]; then
    echo "build.sh: C++ compiler not found (looked for g++, c++, clang++ on PATH and in /usr/bin, /usr/local/bin, ~/.local/bin)." >&2
    exit 1
fi

GODOT_CPP="${GODOT_CPP:-$HERE/../../../godot-cpp}"
TARGET="${TARGET:-template_debug}"
case "$TARGET" in
    template_debug|template_release) ;;
    *)
        echo "build.sh: bad TARGET '$TARGET' (use template_debug or template_release)." >&2
        exit 1 ;;
esac
if [ ! -d "$GODOT_CPP/include/godot_cpp" ] || [ ! -d "$GODOT_CPP/gen/include/godot_cpp" ]; then
    echo "build.sh: godot-cpp not found or incomplete at $GODOT_CPP (set GODOT_CPP to a built godot-cpp with include/ and gen/)." >&2
    exit 1
fi
GCPP_LIB="$GODOT_CPP/bin/libgodot-cpp.linux.$TARGET.x86_64.a"
if [ ! -f "$GCPP_LIB" ]; then
    echo "build.sh: godot-cpp library not found: $GCPP_LIB." >&2
    exit 1
fi

if [ ! -f "$HERE/cab_data.h" ] || [ "$HERE/tools/gen_cabs.py" -nt "$HERE/cab_data.h" ]; then
    PYTHON_BIN="$(find_tool "" python3 python || true)"
    if [[ -z "$PYTHON_BIN" ]]; then
        echo "build.sh: Python 3 not found (looked on PATH and in /usr/bin, /usr/local/bin, ~/.local/bin)." >&2
        exit 1
    fi
    "$PYTHON_BIN" "$HERE/tools/gen_cabs.py"
fi

mkdir -p "$HERE/bin"
"$CXX_BIN" -std=c++17 -O2 -fPIC -shared -Wall \
    -I"$HERE" -I"$GODOT_CPP/include" -I"$GODOT_CPP/gen/include" -I"$GODOT_CPP/gdextension" \
    "$HERE"/*.cpp \
    "$GCPP_LIB" \
    -o "$HERE/bin/libtrain_core.linux.$TARGET.x86_64.so" -lpthread -ldl -lm
echo "built $HERE/bin/libtrain_core.linux.$TARGET.x86_64.so"
