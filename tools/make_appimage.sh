#!/usr/bin/env bash
# Build a relocatable Linux x86_64 AppImage of the Godot project.
#
# Usage:
#   tools/make_appimage.sh
#
# Environment:
#   GODOT_BIN            Godot 4.5 binary (default: godot4 or godot on PATH)
#   VERSION              release label (default: 0.2-alpha)
#   OUT_DIR              output folder (default: dist/)
#   APPIMAGETOOL         path to appimagetool (otherwise PATH or downloaded)
#   OW_REBUILD_NATIVE=1  rebuild both C++ cores before staging
#
# The staging folder comes from packaging/build_linux.sh:
#   AppRun               starts the launcher
#   open-world-train-sim launcher (runs "godot --path game")
#   game/                the Godot project with libow_native.so and the train core
#   runtime/godot        the Godot binary
#   open-world-train-sim.desktop
#   open-world-train-sim.png or .svg
#
# System libraries (Vulkan driver, ALSA, X11 or Wayland) are not bundled.
# The AppImage expects the desktop system to provide them.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${VERSION:-0.2-alpha}"
ARCH="${ARCH:-x86_64}"
APP_ID="open-world-train-sim"
OUT_DIR="${OUT_DIR:-$ROOT/dist}"
OUT="$OUT_DIR/OpenWorldTrainSim-${VERSION}-${ARCH}.AppImage"
APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage"

GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
if [[ -z "$GODOT_BIN" || ! -x "$GODOT_BIN" ]]; then
    printf 'make_appimage: Godot binary not found\n' >&2
    printf 'Set GODOT_BIN, for example: GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64\n' >&2
    exit 1
fi

TMP="$(mktemp -d /tmp/openworld-appimage-XXXXXX)"
cleanup() {
    rm -rf "$TMP"
}
trap cleanup EXIT

STAGE="$TMP/linux"
printf 'make_appimage: staging the Godot project\n' >&2
GODOT_BIN="$GODOT_BIN" OW_OUT="$STAGE" bash "$ROOT/packaging/build_linux.sh"

APPDIR="$TMP/OpenWorldTrainSim.AppDir"
mkdir -p "$APPDIR"
cp -a "$STAGE"/. "$APPDIR"/

# Use the project icon if present; otherwise make a small fallback SVG.
ICON_SRC=""
for candidate in \
    "$ROOT/packaging/open-world-train-sim.png" \
    "$ROOT/packaging/icon.png" \
    "$ROOT/godot/icon.png" \
    "$ROOT/godot/icon.svg"; do
    if [[ -f "$candidate" ]]; then
        ICON_SRC="$candidate"
        break
    fi
done
if [[ -n "$ICON_SRC" ]]; then
    cp "$ICON_SRC" "$APPDIR/$APP_ID.${ICON_SRC##*.}"
    ICON_FILE="$APP_ID.${ICON_SRC##*.}"
else
    cat > "$APPDIR/$APP_ID.svg" <<'SVG'
<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">
  <rect x="12" y="12" width="232" height="232" rx="44" fill="#123d57"/>
  <path d="M96 190 L72 244 M160 190 L184 244" stroke="#c8d3e0" stroke-width="7"/>
  <rect x="62" y="58" width="132" height="138" rx="22" fill="#e8a33a" stroke="#07141f" stroke-width="5"/>
  <rect x="80" y="82" width="40" height="44" rx="7" fill="#a9e8ff"/>
  <rect x="136" y="82" width="40" height="44" rx="7" fill="#a9e8ff"/>
  <rect x="68" y="168" width="120" height="16" rx="5" fill="#b32a26"/>
  <circle cx="88" cy="151" r="9" fill="#fff4c8"/>
  <circle cx="168" cy="151" r="9" fill="#fff4c8"/>
</svg>
SVG
    ICON_FILE="$APP_ID"
fi

cat > "$APPDIR/$APP_ID.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Open World Train Sim
Comment=Drive real railway lines, OpenRails routes and trains
Exec=open-world-train-sim
Icon=$ICON_FILE
Terminal=false
Categories=Game;Simulation;
StartupNotify=true
X-AppImage-Version=$VERSION
EOF

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
exec "$HERE/open-world-train-sim" "$@"
EOF
chmod 0755 "$APPDIR/AppRun"

# No shared libraries are bundled. Use the system Vulkan driver, ALSA and
# X11/Wayland libraries instead.
TOOL="${APPIMAGETOOL:-}"
if [[ -z "$TOOL" ]]; then
    if command -v appimagetool >/dev/null 2>&1; then
        TOOL="$(command -v appimagetool)"
    else
        TOOL="$TMP/appimagetool-x86_64.AppImage"
        printf 'make_appimage: downloading appimagetool...\n' >&2
        curl -fL --retry 3 --silent --show-error -o "$TOOL" "$APPIMAGETOOL_URL"
        chmod 0755 "$TOOL"
    fi
fi
if [[ ! -x "$TOOL" ]]; then
    printf 'make_appimage: appimagetool is not executable: %s\n' "$TOOL" >&2
    exit 1
fi

mkdir -p "$OUT_DIR"
rm -f "$OUT"
export ARCH
export APPIMAGE_EXTRACT_AND_RUN=1
"$TOOL" --no-appstream "$APPDIR" "$OUT"
printf 'make_appimage: wrote %s (%s)\n' "$OUT" "$(du -h "$OUT" | cut -f1)"
