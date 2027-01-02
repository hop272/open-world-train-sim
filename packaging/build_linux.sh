#!/usr/bin/env bash
# Build the Linux release folder for Open World Train Sim (branch main-rc-cpp).
#
# Output: dist/open-world-train-sim-linux/
#   open-world-train-sim   launcher (bash)
#   game/                  Godot 4 project: core/main.gd + native/libow_native.so,
#                          trains/ + trains/native/bin/libtrain_core.linux.*.so,
#                          ui/, data/, lineside/, scenarios/, tools/ow_fetch.py
#   runtime/godot          Godot binary (copied from GODOT_BIN when found)
#   README.txt
#
# The script needs the two GDExtension libraries:
#   - godot/bin/libow_native.so (CMake, godot/tools/build_native.sh)
#   - godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so
#     (godot/trains/native/build.sh with TARGET=template_release)
# If a library is missing (or OW_REBUILD_NATIVE=1) the script builds it.
#
# Environment:
#   GODOT_BIN               Godot 4.5 binary (default: `godot4` or `godot` on PATH)
#   OW_OUT                  Output folder (default: dist/open-world-train-sim-linux)
#   OW_SKIP_BUNDLE_GODOT=1  Do not copy the Godot binary into runtime/
#   OW_REBUILD_NATIVE=1     Rebuild both C++ libraries before staging
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
OUT="${OW_OUT:-$ROOT/dist/open-world-train-sim-linux}"
GAME="$OUT/game"

say() { printf '[build_linux] %s\n' "$*"; }

if [[ -z "$OUT" || "$OUT" == "/" || "$OUT" == "$ROOT" || "$OUT" == "$HOME" ]]; then
    echo "build_linux: refusing unsafe OW_OUT='$OUT'" >&2
    exit 1
fi
for tool in rsync; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "build_linux: $tool not found on PATH" >&2
        exit 1
    fi
done

GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
CORE_SO="$ROOT/godot/bin/libow_native.so"
TRAIN_BIN="$ROOT/godot/trains/native/bin"
TRAIN_REL="$TRAIN_BIN/libtrain_core.linux.template_release.x86_64.so"
TRAIN_DBG="$TRAIN_BIN/libtrain_core.linux.template_debug.x86_64.so"

# 1. World core library (OWWorld: real world, tracks, lineside crossings and stations).
if [[ ! -f "$CORE_SO" || "${OW_REBUILD_NATIVE:-0}" == "1" ]]; then
    say "building world core (libow_native.so)"
    bash "$ROOT/godot/tools/build_native.sh"
fi

# 2. Train core library (five trains, cabs, driving physics).
if [[ ! -f "$TRAIN_REL" || "${OW_REBUILD_NATIVE:-0}" == "1" ]]; then
    say "building train core (libtrain_core)"
    GCPP_SRC="$ROOT/godot/native/third_party/godot-cpp"
    GCPP_BUILD="$ROOT/godot/native/build"
    if [[ ! -f "$GCPP_BUILD/bin/libgodot-cpp.linux.template_release.x86_64.a" ]]; then
        say "godot-cpp release library not found; running tools/build_native.sh first"
        bash "$ROOT/godot/tools/build_native.sh"
    fi
    LINK="$(mktemp -d /tmp/ow-gcpp-XXXXXX)"
    trap 'rm -rf "$LINK"' EXIT
    ln -s "$GCPP_SRC/include" "$LINK/include"
    ln -s "$GCPP_SRC/gdextension" "$LINK/gdextension"
    ln -s "$GCPP_BUILD/third_party/godot-cpp/gen" "$LINK/gen"
    ln -s "$GCPP_BUILD/bin" "$LINK/bin"
    TARGET=template_release GODOT_CPP="$LINK" bash "$ROOT/godot/trains/native/build.sh"
    rm -rf "$LINK"
    trap - EXIT
fi
# The editor build (used only for the import step) loads the debug name.
if [[ ! -f "$TRAIN_DBG" ]]; then
    cp -f "$TRAIN_REL" "$TRAIN_DBG"
fi

if [[ ! -f "$ROOT/godot/project.godot" ]]; then
    echo "build_linux: godot/project.godot not found" >&2
    exit 1
fi

# 3. Stage the Godot project (without build folders, caches and Linux-only .so
#    copies that are added below).
rm -rf "$OUT"
mkdir -p "$GAME/bin" "$GAME/trains/native/bin" "$OUT/runtime"
say "staging Godot project"
rsync -a \
    --exclude '.godot/' --exclude '.gitignore' \
    --exclude 'native/build/' --exclude 'native/third_party/' \
    --exclude 'bin/*.so' --exclude 'trains/native/bin/*.so' \
    --exclude 'lineside/build/' --exclude 'data/build/' \
    --exclude 'lineside/proof/' --exclude 'proof/' \
    --exclude 'shots/' --exclude 'cache/' \
    --exclude '*.o' --exclude '*.a' --exclude '*.pyc' --exclude '__pycache__/' \
    --exclude '*.uid' --exclude '*.import' \
    "$ROOT/godot/" "$GAME/"

cp -f "$CORE_SO" "$GAME/bin/libow_native.so"
cp -f "$TRAIN_REL" "$GAME/trains/native/bin/libtrain_core.linux.template_release.x86_64.so"
cp -f "$TRAIN_DBG" "$GAME/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so"
say "packed bin/libow_native.so ($(du -h "$CORE_SO" | cut -f1)) and trains/native/bin/libtrain_core ($(du -h "$TRAIN_REL" | cut -f1))"

# 4. Import once so Godot writes .godot/extension_list.cfg (registers both
#    GDExtensions) and .godot/imported assets. Godot can exit non-zero at
#    shutdown on machines without a GPU; the file is what matters.
if [[ -n "$GODOT_BIN" ]]; then
    say "importing project to register the GDExtensions"
    XDG_BUILD="$(mktemp -d /tmp/ow-pack-xdg-XXXXXX)"
    XDG_CONFIG_HOME="$XDG_BUILD/config" XDG_DATA_HOME="$XDG_BUILD/data" XDG_CACHE_HOME="$XDG_BUILD/cache" \
        "$GODOT_BIN" --headless --path "$GAME" --import >/dev/null 2>&1 || true
    rm -rf "$XDG_BUILD"
    EXTLIST="$GAME/.godot/extension_list.cfg"
    if [[ -f "$EXTLIST" ]] && grep -q 'ow_native.gdextension' "$EXTLIST" && grep -q 'train_core.gdextension' "$EXTLIST"; then
        say "extension_list.cfg registers ow_native and train_core"
    else
        say "WARNING: extension_list.cfg is missing or incomplete; the game will ask Godot to import on first start"
        rm -f "$EXTLIST"
    fi
    if [[ "${OW_SKIP_BUNDLE_GODOT:-0}" != "1" ]]; then
        say "bundling Godot runtime ($GODOT_BIN)"
        cp -Lf "$GODOT_BIN" "$OUT/runtime/godot"
        chmod +x "$OUT/runtime/godot"
    fi
else
    say "WARNING: Godot binary not found; release folder has no runtime/godot (set GODOT_BIN)"
fi

# 5. Launcher.
cat > "$OUT/open-world-train-sim" <<'EOF'
#!/usr/bin/env bash
# Open World Train Sim launcher.
set -euo pipefail
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GAME="$DIR/game"
export LD_LIBRARY_PATH="$GAME/bin:${LD_LIBRARY_PATH:-}"
export LINUX_TRAINSIM_OPENWORLD_DIR="${LINUX_TRAINSIM_OPENWORLD_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/open-world-train-sim/cache}"
export OW_CACHE="${OW_CACHE:-$LINUX_TRAINSIM_OPENWORLD_DIR}"
mkdir -p "$OW_CACHE" 2>/dev/null || true
if [[ -x "$DIR/runtime/godot" ]]; then
    exec "$DIR/runtime/godot" --path "$GAME" "$@"
fi
GODOT="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
if [[ -z "$GODOT" ]]; then
    echo "open-world-train-sim: no runtime/godot bundled and no Godot 4.5 on PATH (set GODOT_BIN)" >&2
    exit 1
fi
exec "$GODOT" --path "$GAME" "$@"
EOF
chmod +x "$OUT/open-world-train-sim"

cat > "$OUT/README.txt" <<'EOF'
Open World Train Sim - Linux release (branch main-rc-cpp)

Run:   ./open-world-train-sim
       Starts on the map screen. Search or click the map to set start and end,
       pick a train and press START DRIVING. Top bar: Options, Key Commands,
       Quit. Options has General and Stations tabs; Esc closes Options (F2 closes
       it from the General tab), and Tab is not bound. Driving keys: W/S
       throttle, D/A brake apply/release, R reverser, Space horn, E emergency
       brake, H bell (hold), U
       headlights, C camera, 1 to 6 cameras, O mute, right mouse drag in the
       cab to look, V reset the cab look, F3 FPS counter, F6 save, F9 load,
       F7/F8 time, F11 minimap, F12 hide HUD, Esc pause (see README.md).
       Settings and saves go to ~/.config/linux-trainsim/ (settings.ron,
       save.ron). Stations, tiles and map/last_area.txt go under
       ~/.local/share/linux-trainsim/openworld.

World data:
       The game makes and uses its own cache folder on first run:
       $HOME/.local/share/open-world-train-sim/cache (or $XDG_DATA_HOME).
       Open World Mode fetches the map and terrain for the route you pick and
       keeps them there for next time. Set OW_CACHE only to use another folder.
       Map rail tiles go under ~/.cache/linux-trainsim/openworld/map. The
       Tuebingen yard point is a hidden debug point and needs
       OW_DEBUG_POINT=tuebingen in the environment.

Contents:
       open-world-train-sim   launcher (sets library path and OW_CACHE)
       game/                  Godot project: core/, native libow_native.so,
                              trains/, ui/, data/, lineside/, scenarios/, tools/
       runtime/godot          Godot 4.5 binary bundled at build time
EOF

say "done: $OUT"
ls -la "$OUT"
