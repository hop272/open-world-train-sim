#!/usr/bin/env bash
# Build the Linux release folder for Open World Train Sim.
#
# Output: dist/open-world-train-sim-linux/
#   open-world-train-sim        launcher (bash)
#   game/                       Godot project (scripts, scenes, bin/libow_lineside.so, ...)
#   runtime/godot               Godot binary (if GODOT_BIN or `godot` was found)
#
# It builds godot/data and godot/lineside with make, stages the Godot project
# found in godot/ (or godot/lineside/proof when the main project is not there
# yet), bundles libow_lineside.so and any non-system libraries it needs, and
# writes a launcher. It does not need any other agent's scripts.
#
# Environment:
#   GODOT_BIN      Godot 4.4+ binary (default: `godot4` or `godot` on PATH)
#   OW_PROJ_LIBDIR Optional PROJ library directory passed to make
#   OW_PROJ_DATADIR Optional PROJ data directory (proj.db) to bundle
#   OW_SKIP_BUNDLE_GODOT=1  Do not copy the Godot binary into runtime/
#   OW_OUT         Output folder (default: dist/open-world-train-sim-linux)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
OUT="${OW_OUT:-$ROOT/dist/open-world-train-sim-linux}"
GAME="$OUT/game"

say() { printf '[build_linux] %s\n' "$*"; }

MAKE_ARGS=()
if [[ -n "${OW_PROJ_LIBDIR:-}" ]]; then MAKE_ARGS+=("OW_PROJ_LIBDIR=$OW_PROJ_LIBDIR"); fi
say "building C++ data layer and lineside"
make -C "$ROOT/godot/data" -j"$(nproc 2>/dev/null || echo 2)" "${MAKE_ARGS[@]}"
make -C "$ROOT/godot/lineside" -j"$(nproc 2>/dev/null || echo 2)" "${MAKE_ARGS[@]}"

GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"

SRC_PROJECT="$ROOT/godot"
if [[ ! -f "$SRC_PROJECT/project.godot" ]]; then
    if [[ -f "$ROOT/godot/lineside/proof/project.godot" ]]; then
        say "godot/project.godot not found; packaging the lineside proof project instead"
        SRC_PROJECT="$ROOT/godot/lineside/proof"
    else
        echo "build_linux: no project.godot under godot/" >&2
        exit 1
    fi
fi

rm -rf "$OUT"
mkdir -p "$GAME/bin" "$OUT/runtime"
say "staging Godot project from $SRC_PROJECT"
if [[ "$SRC_PROJECT" == "$ROOT/godot" ]]; then
    rsync -a \
        --exclude 'build/' --exclude '.godot/' --exclude 'bin/' --exclude 'shots/' \
        --exclude 'cache/' --exclude '*.o' --exclude '*.a' \
        "$ROOT/godot/" "$GAME/"
else
    rsync -a --exclude 'build/' --exclude '.godot/' --exclude 'bin/' --exclude 'shots/' --exclude 'cache/' \
        "$SRC_PROJECT/" "$GAME/"
fi
# The lineside proof frames and test project are not part of the game folder
# unless the proof project itself is the staged game.
if [[ "$SRC_PROJECT" == "$ROOT/godot" ]]; then
    rm -rf "$GAME/lineside/proof" "$GAME/data/build" "$GAME/lineside/build"
fi
rm -rf "$GAME/tools" "$GAME/.gitignore" 2>/dev/null || true

# Copy the GDExtension library. Both the proof project and the merged project
# refer to res://bin/libow_lineside.so.
cp -f "$ROOT/godot/lineside/build/libow_lineside.so" "$GAME/bin/libow_lineside.so"

# Bundle libraries that are not in standard system paths (for example a PROJ
# build in /tmp or /opt). Standard system libraries stay system dependencies.
if command -v ldd >/dev/null 2>&1; then
    while read -r lib; do
        [[ -z "$lib" || ! -f "$lib" ]] && continue
        case "$lib" in
            /lib/*|/lib64/*|/usr/lib/*|/usr/lib64/*) continue ;;
        esac
        cp -Lf "$lib" "$GAME/bin/" 2>/dev/null || true
    done < <(ldd "$GAME/bin/libow_lineside.so" | awk '
        { for (i = 1; i <= NF; i++) if ($i == "=>" && $(i+1) ~ /^\//) print $(i+1) }
        $1 ~ /^\// { print $1 }' | sort -u)
fi

# Bundle PROJ data if pointed at (needed when PROJ_DATA_DIR is not a system path).
if [[ -n "${OW_PROJ_DATADIR:-}" && -d "${OW_PROJ_DATADIR:-}" ]]; then
    mkdir -p "$GAME/bin/proj"
    cp -rf "$OW_PROJ_DATADIR"/. "$GAME/bin/proj/"
fi

# Import once so Godot writes .godot/extension_list.cfg for the GDExtension.
if [[ -n "$GODOT_BIN" ]]; then
    say "importing project to register the GDExtension"
    XDG_BUILD="$(mktemp -d /tmp/ow-pack-xdg-XXXXXX)"
    XDG_CONFIG_HOME="$XDG_BUILD/config" XDG_DATA_HOME="$XDG_BUILD/data" XDG_CACHE_HOME="$XDG_BUILD/cache" \
        "$GODOT_BIN" --headless --editor --path "$GAME" --quit >/dev/null 2>&1 || true
    rm -rf "$XDG_BUILD"
    if [[ "${OW_SKIP_BUNDLE_GODOT:-0}" != "1" ]]; then
        say "bundling Godot runtime"
        cp -Lf "$GODOT_BIN" "$OUT/runtime/godot"
        chmod +x "$OUT/runtime/godot"
    fi
else
    say "WARNING: Godot binary not found; release folder has no runtime/godot"
fi

cat > "$OUT/open-world-train-sim" <<'EOF'
#!/usr/bin/env bash
# Open World Train Sim launcher.
set -euo pipefail
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GAME="$DIR/game"
export LD_LIBRARY_PATH="$GAME/bin:${LD_LIBRARY_PATH:-}"
if [[ -z "${PROJ_DATA_DIR:-}" && -d "$GAME/bin/proj" ]]; then
    export PROJ_DATA_DIR="$GAME/bin/proj"
fi
export LINUX_TRAINSIM_OPENWORLD_DIR="${LINUX_TRAINSIM_OPENWORLD_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/open-world-train-sim/cache}"
mkdir -p "$LINUX_TRAINSIM_OPENWORLD_DIR" 2>/dev/null || true
if [[ -x "$DIR/runtime/godot" ]]; then
    exec "$DIR/runtime/godot" --path "$GAME" "$@"
fi
if [[ -x "$DIR/OpenWorldTrainSim.x86_64" ]]; then
    exec "$DIR/OpenWorldTrainSim.x86_64" "$@"
fi
GODOT="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
if [[ -z "$GODOT" ]]; then
    echo "open-world-train-sim: no runtime/godot bundled and no Godot 4.4+ on PATH (set GODOT_BIN)" >&2
    exit 1
fi
exec "$GODOT" --path "$GAME" "$@"
EOF
chmod +x "$OUT/open-world-train-sim"

cat > "$OUT/README.txt" <<'EOF'
Open World Train Sim - Linux release

Run:   ./open-world-train-sim
       (add -- --offline after the command to avoid network downloads)

The launcher uses runtime/godot if it is there, else $GODOT_BIN or godot on PATH.
The game needs internet access the first time it loads a corridor (OpenStreetMap
Overpass and Copernicus DEM); tiles are cached under
$LINUX_TRAINSIM_OPENWORLD_DIR (default ~/.local/share/open-world-train-sim/cache).
See HOW_TO_RUN.md in packaging/ for details.
EOF

say "done: $OUT"
ls -la "$OUT"
