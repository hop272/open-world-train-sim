#!/usr/bin/env bash
# Build the release packages for Open World Train Sim with Godot 4.5:
#   Linux:   Open-World-Train-Sim-v<version>-<commit>-linux-x86_64.AppImage
#   Windows: Open-World-Train-Sim-v<version>-<commit>-windows-x64.zip
#            (game .exe, .pck and GDExtension DLLs)
#
# Usage:
#   GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64 bash packaging/release/build_release.sh [linux|windows|all]
#
# Needs:
#   - Godot 4.5 editor binary (GODOT_BIN) and the Godot 4.5 export templates for
#     Linux and Windows in $XDG_DATA_HOME/godot/export_templates/4.5.stable/
#     (default ~/.local/share/godot/export_templates/4.5.stable/).
#   - Linux cores: C++17 compiler, CMake, git (godot/tools/build_native.sh).
#   - Windows cores (cross-compile): x86_64-w64-mingw32-gcc-posix and
#     x86_64-w64-mingw32-g++-posix on PATH (mingw-w64).
#   - appimagetool for the AppImage (APPIMAGETOOL, default: appimagetool on PATH).
#   - zip for the Windows package.
#
# Nothing is downloaded into the repository. Build output goes to build/ and the
# finished packages to dist/ (both ignored by git).
#
# Environment:
#   OW_VERSION=0.6.0     version (default: config/version in godot/project.godot)
#   OW_COMMIT=<sha>      short commit in the file names (default: git HEAD)
#   OW_REBUILD_NATIVE=1  rebuild the native cores even when they exist
#   OW_SKIP_LINUX=1 / OW_SKIP_WINDOWS=1   skip one platform
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$ROOT"

say() { printf '[release] %s\n' "$*"; }

if [[ $# -gt 1 ]]; then
    echo "release: too many arguments; usage: build_release.sh [linux|windows|all]" >&2
    exit 1
fi
for tool in git sed du; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "release: $tool not found on PATH" >&2
        exit 1
    fi
done
VERSION="${OW_VERSION:-$(sed -n 's/^config\/version="\(.*\)"/\1/p' godot/project.godot)}"
COMMIT="${OW_COMMIT:-$(git rev-parse --short HEAD)}"
BUILD="$ROOT/build"
DIST="$ROOT/dist"
GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"
APPIMAGETOOL="${APPIMAGETOOL:-$(command -v appimagetool || true)}"
PLATFORMS="${1:-all}"

if [[ -z "$VERSION" ]]; then echo "release: no version (set OW_VERSION)" >&2; exit 1; fi
if [[ -z "$GODOT_BIN" ]]; then echo "release: set GODOT_BIN to the Godot 4.5 editor binary" >&2; exit 1; fi
if [[ ! -f "$GODOT_BIN" ]] && ! command -v "$GODOT_BIN" >/dev/null 2>&1; then
    echo "release: Godot binary not found: $GODOT_BIN" >&2
    exit 1
fi

export XDG_DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"
export XDG_CONFIG_HOME="${XDG_CONFIG_HOME:-$HOME/.config}"
export XDG_CACHE_HOME="${XDG_CACHE_HOME:-$HOME/.cache}"
TPL_DIR="$XDG_DATA_HOME/godot/export_templates/4.5.stable"
for tpl in linux_release.x86_64 windows_release_x86_64.exe; do
    if [[ ! -f "$TPL_DIR/$tpl" ]]; then
        echo "release: missing Godot 4.5 export template: $TPL_DIR/$tpl" >&2
        echo "release: install the 4.5-stable export templates (Editor > Manage Export Templates)" >&2
        exit 1
    fi
done

godot() { "$GODOT_BIN" "$@"; }

# ---------------------------------------------------------------- Linux cores
build_native_linux() {
    local need=0
    [[ "${OW_REBUILD_NATIVE:-0}" == "1" ]] && need=1
    [[ ! -f godot/bin/libow_native.so ]] && need=1
    [[ ! -f godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so ]] && need=1
    if [[ "$need" == "0" ]]; then
        say "Linux cores are up to date"
        return 0
    fi
    say "building Linux world core and godot-cpp (this takes a few minutes)"
    bash godot/tools/build_native.sh
    say "building Linux train core (release)"
    local link
    link="$(mktemp -d /tmp/ow-gcpp-XXXXXX)"
    trap 'rm -rf "$link"' EXIT
    ln -s "$ROOT/godot/native/third_party/godot-cpp/include" "$link/include"
    ln -s "$ROOT/godot/native/third_party/godot-cpp/gdextension" "$link/gdextension"
    ln -s "$ROOT/godot/native/build/third_party/godot-cpp/gen" "$link/gen"
    ln -s "$ROOT/godot/native/build/bin" "$link/bin"
    TARGET=template_release GODOT_CPP="$link" bash godot/trains/native/build.sh
    rm -rf "$link"
    trap - EXIT
}

# -------------------------------------------------------------- Windows cores
# Cross-compile both GDExtension libraries with mingw-w64. godot-cpp is built
# for Windows in godot/native/build-windows.
build_native_windows() {
    local need=0
    [[ "${OW_REBUILD_NATIVE:-0}" == "1" ]] && need=1
    [[ ! -f godot/bin/libow_native.windows.release.x86_64.dll ]] && need=1
    [[ ! -f godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll ]] && need=1
    if [[ "$need" == "0" ]]; then
        say "Windows cores are up to date"
        return 0
    fi
    for tool in x86_64-w64-mingw32-gcc-posix x86_64-w64-mingw32-g++-posix; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "release: $tool not found on PATH (needs mingw-w64 to cross-build the Windows cores)" >&2
            exit 1
        fi
    done
    say "cross-building Windows world core and godot-cpp with mingw-w64 (this takes a few minutes)"
    cmake -S godot/native -B godot/native/build-windows -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_SYSTEM_NAME=Windows \
        -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
        -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix \
        -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
        -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
        -DCMAKE_SHARED_LINKER_FLAGS="-static -static-libgcc -static-libstdc++"
    cmake --build godot/native/build-windows -j"$(nproc)"
    local dll
    dll="$(find godot/native/build-windows -name 'libow_native.dll' -o -name 'libow_native.pyd' | head -n 1)"
    if [[ -z "$dll" ]]; then
        echo "release: libow_native.dll was not built" >&2
        exit 1
    fi
    cp -f "$dll" godot/bin/libow_native.windows.release.x86_64.dll
    say "building Windows train core (template_release)"
    local gcpp_lib
    gcpp_lib="$(find godot/native/build-windows -name 'libgodot-cpp.windows.template_release.x86_64.a' | head -n 1)"
    if [[ -z "$gcpp_lib" ]]; then
        echo "release: the Windows godot-cpp release library was not built" >&2
        exit 1
    fi
    mkdir -p godot/trains/native/bin
    x86_64-w64-mingw32-g++-posix -std=c++17 -O2 -shared -static -static-libgcc -static-libstdc++ \
        -Wall -Wno-unused-parameter \
        -Igodot/trains/native \
        -Igodot/native/third_party/godot-cpp/include \
        -Igodot/native/build-windows/third_party/godot-cpp/gen/include \
        -Igodot/native/third_party/godot-cpp/gdextension \
        godot/trains/native/*.cpp "$gcpp_lib" \
        -o godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll \
        -lwinpthread -lm
    say "built godot/bin/libow_native.windows.release.x86_64.dll ($(du -h godot/bin/libow_native.windows.release.x86_64.dll | cut -f1))"
    say "built godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll ($(du -h godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll | cut -f1))"
}

# --------------------------------------------------------------- Godot import
import_project() {
    say "importing the Godot project (headless)"
    godot --headless --path godot --import > "$BUILD/import.log" 2>&1 || true
    if ! grep -q 'ow_native.gdextension' godot/.godot/extension_list.cfg 2>/dev/null ||
       ! grep -q 'train_core.gdextension' godot/.godot/extension_list.cfg 2>/dev/null; then
        echo "release: GDExtension import failed; see $BUILD/import.log" >&2
        exit 1
    fi
}

# ------------------------------------------------------------------ Linux
build_linux() {
    build_native_linux
    # The editor loads the debug train core name while exporting.
    cp -f godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so \
          godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so
    mkdir -p "$BUILD"
    import_project
    local out="$BUILD/linux"
    rm -rf "$out"
    mkdir -p "$out"
    say "exporting Linux release (Godot 4.5 release template)"
    godot --headless --path godot --export-release "Linux" "$out/open-world-train-sim.x86_64" > "$BUILD/export_linux.log" 2>&1
    for f in open-world-train-sim.x86_64 open-world-train-sim.pck libow_native.so \
             libtrain_core.linux.template_release.x86_64.so; do
        if [[ ! -f "$out/$f" ]]; then
            echo "release: Linux export did not make $f; see $BUILD/export_linux.log" >&2
            exit 1
        fi
    done
    strip --strip-unneeded "$out/libow_native.so" "$out/libtrain_core.linux.template_release.x86_64.so" 2>/dev/null || true

    # AppDir for the AppImage.
    local appdir="$BUILD/AppDir"
    rm -rf "$appdir"
    mkdir -p "$appdir/game"
    cp "$out/open-world-train-sim.x86_64" "$out/open-world-train-sim.pck" \
       "$out/libow_native.so" "$out/libtrain_core.linux.template_release.x86_64.so" "$appdir/game/"
    cp godot/icon.png "$appdir/open-world-train-sim.png"
    ln -sf open-world-train-sim.png "$appdir/.DirIcon"
    cat > "$appdir/open-world-train-sim.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Open World Train Sim
Comment=Drive trains on real map data
Exec=AppRun
Icon=open-world-train-sim
Terminal=false
Categories=Game;Simulation;
EOF
    cat > "$appdir/AppRun" <<'EOF'
#!/bin/sh
# Open World Train Sim AppImage launcher.
HERE="$(dirname "$(readlink -f "$0")")"
GAME="$HERE/game"
export LD_LIBRARY_PATH="$GAME${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$GAME/open-world-train-sim.x86_64" "$@"
EOF
    chmod +x "$appdir/AppRun"
    if [[ -z "$APPIMAGETOOL" ]]; then
        echo "release: appimagetool not found (set APPIMAGETOOL or install appimagetool)" >&2
        exit 1
    fi
    mkdir -p "$DIST"
    local name="Open-World-Train-Sim-v${VERSION}-${COMMIT}-linux-x86_64.AppImage"
    say "building $name"
    rm -f "$DIST/$name"
    # APPIMAGE_EXTRACT_AND_RUN lets appimagetool run on a machine without FUSE.
    ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$appdir" "$DIST/$name" > "$BUILD/appimagetool.log" 2>&1
    chmod +x "$DIST/$name"
    say "built $DIST/$name ($(du -h "$DIST/$name" | cut -f1))"
}

# ------------------------------------------------------------------ Windows
build_windows() {
    build_native_windows
    mkdir -p "$BUILD"
    import_project
    local out="$BUILD/windows"
    rm -rf "$out"
    mkdir -p "$out"
    say "exporting Windows release (Godot 4.5 release template)"
    godot --headless --path godot --export-release "Windows Desktop" "$out/open-world-train-sim.exe" > "$BUILD/export_windows.log" 2>&1
    for f in open-world-train-sim.exe open-world-train-sim.pck libow_native.windows.release.x86_64.dll \
             libtrain_core.windows.template_release.x86_64.dll; do
        if [[ ! -f "$out/$f" ]]; then
            echo "release: Windows export did not make $f; see $BUILD/export_windows.log" >&2
            exit 1
        fi
    done
    x86_64-w64-mingw32-strip --strip-unneeded "$out/libow_native.windows.release.x86_64.dll" \
        "$out/libtrain_core.windows.template_release.x86_64.dll" 2>/dev/null || true

    # The .exe needs the .pck and the two GDExtension DLLs beside it, so the
    # package is a zip with all four files at its top level.
    local stage="$BUILD/windows-zip"
    rm -rf "$stage"
    mkdir -p "$stage/Open-World-Train-Sim-v${VERSION}-${COMMIT}-windows-x64"
    local dir="$stage/Open-World-Train-Sim-v${VERSION}-${COMMIT}-windows-x64"
    cp "$out/open-world-train-sim.exe" "$out/open-world-train-sim.pck" \
       "$out/libow_native.windows.release.x86_64.dll" \
       "$out/libtrain_core.windows.template_release.x86_64.dll" "$dir/"
    cat > "$dir/README.txt" <<'EOF'
Open World Train Sim - Windows x64

Run Open-World-Train-Sim.exe (keep all four files together in one folder).

Needs Windows 10 or later, a Vulkan graphics driver (the game uses Forward+
with Vulkan; if it does not start, update the graphics driver) and an internet
connection the first time you load a route: the game downloads OpenStreetMap
and elevation data and keeps it in %LOCALAPPDATA%\open-world-train-sim\cache.

The Network Rail Track Model ZIP is not included. Without it, Britain uses
OpenStreetMap rail. Add it in Options on the map screen.
EOF
    mkdir -p "$DIST"
    local name="Open-World-Train-Sim-v${VERSION}-${COMMIT}-windows-x64.zip"
    say "building $name"
    rm -f "$DIST/$name"
    (cd "$stage" && zip -rq -9 "$DIST/$name" "Open-World-Train-Sim-v${VERSION}-${COMMIT}-windows-x64")
    say "built $DIST/$name ($(du -h "$DIST/$name" | cut -f1))"
}

case "$PLATFORMS" in
    linux) build_linux ;;
    windows) build_windows ;;
    all)
        [[ "${OW_SKIP_LINUX:-0}" == "1" ]] || build_linux
        [[ "${OW_SKIP_WINDOWS:-0}" == "1" ]] || build_windows
        ;;
    *) echo "release: unknown target '$PLATFORMS' (use linux, windows or all)" >&2; exit 1 ;;
esac
say "done"
ls -la "$DIST"
