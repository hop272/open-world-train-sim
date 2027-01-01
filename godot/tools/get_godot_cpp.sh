#!/usr/bin/env bash
# Fetch godot-cpp (GDExtension C++ bindings) for the build. Not committed.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DEST="$HERE/../native/third_party/godot-cpp"
BRANCH="${GODOT_CPP_BRANCH:-4.5}"
if ! command -v git >/dev/null 2>&1; then
    echo "get_godot_cpp.sh: git not found; install git first." >&2
    exit 1
fi
if [ ! -f "$DEST/CMakeLists.txt" ]; then
    mkdir -p "$(dirname "$DEST")"
    rm -rf "$DEST"
    echo "get_godot_cpp.sh: cloning godot-cpp branch $BRANCH..."
    clone_cmd=(git -c http.lowSpeedLimit=1000 -c http.lowSpeedTime=60 clone --depth 1 --branch "$BRANCH"
               https://github.com/godotengine/godot-cpp.git "$DEST")
    if command -v timeout >/dev/null 2>&1; then
        if ! GIT_TERMINAL_PROMPT=0 timeout 300 "${clone_cmd[@]}"; then
            rm -rf "$DEST"
            echo "get_godot_cpp.sh: could not clone godot-cpp (network error, timeout or branch '$BRANCH' missing)." >&2
            exit 1
        fi
    elif ! GIT_TERMINAL_PROMPT=0 "${clone_cmd[@]}"; then
        rm -rf "$DEST"
        echo "get_godot_cpp.sh: could not clone godot-cpp (network error or branch '$BRANCH' missing)." >&2
        exit 1
    fi
fi
if [ ! -f "$DEST/CMakeLists.txt" ]; then
    echo "get_godot_cpp.sh: $DEST is incomplete (CMakeLists.txt missing). Remove it and run again." >&2
    exit 1
fi
echo "godot-cpp ready at $DEST"
