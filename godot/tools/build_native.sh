#!/usr/bin/env bash
# Build the C++ core (GDExtension) with CMake into godot/bin/libow_native.so.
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

find_cmake() {
    local cand path dir
    if [[ -n "${CMAKE:-}" ]] && path="$(tool_path "$CMAKE")"; then
        printf '%s\n' "$path"
        return 0
    fi
    if path="$(tool_path cmake)"; then
        printf '%s\n' "$path"
        return 0
    fi
    for dir in /usr/bin /usr/local/bin "$HOME/.local/bin"; do
        if [[ -x "$dir/cmake" ]] && path="$(tool_path "$dir/cmake")"; then
            printf '%s\n' "$path"
            return 0
        fi
    done
    return 1
}

CMAKE_BIN="$(find_cmake || true)"
if [[ -z "$CMAKE_BIN" ]]; then
    echo "build_native.sh: cmake not found (looked on PATH and in /usr/bin, /usr/local/bin, ~/.local/bin)." >&2
    exit 1
fi

"$HERE/get_godot_cpp.sh"
"$CMAKE_BIN" -S "$HERE/../native" -B "$HERE/../native/build" -DCMAKE_BUILD_TYPE=Release
"$CMAKE_BIN" --build "$HERE/../native/build" -j"$(nproc)"
echo "built: $(ls -l "$HERE/../bin/libow_native.so")"
