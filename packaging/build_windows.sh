#!/usr/bin/env bash
# Build the Windows zip for Open World Train Sim (branch main-rc-cpp).
#
# STATUS: UNTESTED. This script runs on Linux; it has never been run on
# Windows and no Windows binary has been launched. Treat the output as a draft
# for a Windows tester.
#
# Output:
#   dist/open-world-train-sim-windows-untested/        staged folder
#   dist/open-world-train-sim-windows-UNTESTED.zip     the package
#
# Contents of the package:
#   open-world-train-sim-windows-untested/
#     game/                    Godot 4 project (scripts, trains, ui, data, lineside,
#                              scenarios, GDExtension descriptors for Windows)
#     run-untested.bat         starts the game with Godot 4.5 for Windows
#     README-UNTESTED.txt      what is missing and how to finish it on Windows
#
# NOT included (cannot be built on this Linux machine):
#   game/bin/libow_native.windows.release.x86_64.dll
#   game/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll
# Build both from the same sources with CMake and godot/trains/native/build.sh
# on Windows (MSVC or MinGW + godot-cpp for Windows), then run run-untested.bat.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
NAME="open-world-train-sim-windows-untested"
OUT="${OW_OUT:-$ROOT/dist/$NAME}"
ZIP="${OW_ZIP:-$ROOT/dist/open-world-train-sim-windows-UNTESTED.zip}"
STAGE="$(dirname "$OUT")"
GAME="$OUT/game"

say() { printf '[build_windows] %s\n' "$*"; }
say "WINDOWS BUILD IS UNTESTED. No Windows machine or Windows binary was used."

if [[ -z "$OUT" || "$OUT" == "/" || "$OUT" == "$ROOT" || "$OUT" == "$HOME" ]]; then
    echo "build_windows: refusing unsafe OW_OUT='$OUT'" >&2
    exit 1
fi
for tool in rsync zip; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "build_windows: $tool not found on PATH" >&2
        exit 1
    fi
done
if [[ ! -f "$ROOT/godot/project.godot" ]]; then
    echo "build_windows: godot/project.godot not found" >&2
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$GAME"
say "staging Godot project"
rsync -a \
    --exclude '.godot/' --exclude '.gitignore' \
    --exclude 'native/build/' --exclude 'native/third_party/' \
    --exclude 'bin/*.so' --exclude 'trains/native/bin/' \
    --exclude 'lineside/build/' --exclude 'data/build/' \
    --exclude 'lineside/proof/' --exclude 'proof/' \
    --exclude 'shots/' --exclude 'cache/' \
    --exclude '*.o' --exclude '*.a' --exclude '*.pyc' --exclude '__pycache__/' \
    --exclude '*.uid' --exclude '*.import' \
    "$ROOT/godot/" "$GAME/"
mkdir -p "$GAME/bin" "$GAME/trains/native/bin"
# Prebuilt Windows DLLs, if someone built them on Windows and dropped them in
# the source tree, are copied; otherwise the package says they are missing.
for pair in \
    "godot/bin/libow_native.windows.release.x86_64.dll:bin/libow_native.windows.release.x86_64.dll" \
    "godot/bin/libow_native.windows.debug.x86_64.dll:bin/libow_native.windows.debug.x86_64.dll" \
    "godot/trains/native/bin/libtrain_core.windows.template_release.x86_64.dll:trains/native/bin/libtrain_core.windows.template_release.x86_64.dll" \
    "godot/trains/native/bin/libtrain_core.windows.template_debug.x86_64.dll:trains/native/bin/libtrain_core.windows.template_debug.x86_64.dll"; do
    src="${pair%%:*}"; dst="${pair#*:}"
    if [[ -f "$ROOT/$src" ]]; then
        cp -f "$ROOT/$src" "$GAME/$dst"
        say "copied $src"
    fi
done

cat > "$OUT/run-untested.bat" <<'EOF'
@echo off
rem UNTESTED Windows launcher. Needs Godot 4.5 for Windows (GODOT_BIN or on PATH).
setlocal
set HERE=%~dp0
set "GAME=%HERE%game"
if "%OW_CACHE%"=="" set "OW_CACHE=%LOCALAPPDATA%\open-world-train-sim\cache"
if "%LINUX_TRAINSIM_OPENWORLD_DIR%"=="" set "LINUX_TRAINSIM_OPENWORLD_DIR=%OW_CACHE%"
set "GODOT_EXE=%GODOT_BIN%"
if "%GODOT_EXE%"=="" set "GODOT_EXE=godot4"
if not exist "%HERE%runtime\godot.exe" goto run
set "GODOT_EXE=%HERE%runtime\godot.exe"
:run
"%GODOT_EXE%" --path "%GAME%" %*
endlocal
EOF

cat > "$OUT/README-UNTESTED.txt" <<'EOF'
Open World Train Sim - Windows package (UNTESTED)

STATUS: UNTESTED. This package was assembled on Linux. It has never been
started on Windows and no Windows binary exists in it yet.

Contents:
  game/                    Godot 4 project (core/main.gd, trains/, ui/, data/,
                           lineside/, scenarios/, GDExtension descriptors)
  run-untested.bat         starts the game with Godot 4.5 for Windows
  README-UNTESTED.txt      this file

NOT in this package (must be built on Windows):
  game\bin\libow_native.windows.release.x86_64.dll
  game\trains\native\bin\libtrain_core.windows.template_release.x86_64.dll
The game cannot load the world or the trains until both DLLs are in place;
Godot prints "GDExtension library not found" for each missing file.

To finish the package on Windows:
  1. Install Visual Studio Build Tools (C++), CMake, Python 3, git.
  2. World core:
         bash godot/tools/get_godot_cpp.sh   (clones godot-cpp branch 4.5)
         cmake -S godot\native -B godot\native\build -DCMAKE_BUILD_TYPE=Release
         cmake --build godot\native\build --config Release
     and copy godot\bin\libow_native.dll to
     game\bin\libow_native.windows.release.x86_64.dll (also the .debug name if
     you want to open the project in the editor).
  3. Train core: build godot-cpp (scons platform=windows target=template_release)
     and run godot\trains\native\build.sh from Git Bash with
     TARGET=template_release GODOT_CPP=<godot-cpp path>; copy the resulting
     libtrain_core.windows.template_release.x86_64.dll to
     game\trains\native\bin\.
  4. Install Godot 4.5 for Windows and start run-untested.bat. Put OSM + DEM
     cache files in %OW_CACHE% (default %LOCALAPPDATA%\open-world-train-sim\cache)
     or set OW_CACHE; the start points expect cache names tuebingen and stirling.
  5. Check the start menu, a real drive, a crossing, a station and the HUD.

What is verified: nothing on Windows. The same project files and GDScript run
on Linux from the Linux package (packaging/build_linux.sh).
EOF

rm -f "$ZIP"
( cd "$STAGE" && zip -rq "$ZIP" "$NAME" )
say "UNVERIFIED: this package was not run on Windows; Windows DLLs are not included."
say "zip: $ZIP ($(du -h "$ZIP" | cut -f1))"
ls -la "$ZIP"
