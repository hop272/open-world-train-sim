#!/usr/bin/env bash
# Build the Windows package for Open World Train Sim.
#
# STATUS: UNTESTED. The script has never been run on Windows and no Windows
# binary has been launched. Treat any output as a draft for a Windows tester.
#
# Output: dist/open-world-train-sim-windows/
#   game/                       Godot project, ready to open with Godot on Windows
#   OpenWorldTrainSim.exe       only if a Godot Windows export template and an
#                               export preset named "Windows Desktop" exist
#   run-untested.bat            launcher that uses an installed Godot for Windows
#   README-UNTESTED.txt         warnings and steps
#
# Environment:
#   GODOT_BIN            Godot 4.4+ binary (for export, optional)
#   OW_OUT               Output folder (default: dist/open-world-train-sim-windows)
#   OW_SKIP_DLL=1        Do not try to copy a prebuilt libow_lineside.dll
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
OUT="${OW_OUT:-$ROOT/dist/open-world-train-sim-windows}"
GAME="$OUT/game"
GODOT_BIN="${GODOT_BIN:-$(command -v godot4 || command -v godot || true)}"

say() { printf '[build_windows] %s\n' "$*"; }
say "WINDOWS BUILD IS UNTESTED. No Windows machine or Windows binary was used."

SRC_PROJECT="$ROOT/godot"
if [[ ! -f "$SRC_PROJECT/project.godot" ]]; then
    if [[ -f "$ROOT/godot/lineside/proof/project.godot" ]]; then
        say "godot/project.godot not found; packaging the lineside proof project instead"
        SRC_PROJECT="$ROOT/godot/lineside/proof"
    else
        echo "build_windows: no project.godot under godot/" >&2
        exit 1
    fi
fi

rm -rf "$OUT"
mkdir -p "$GAME/bin"
if [[ "$SRC_PROJECT" == "$ROOT/godot" ]]; then
    rsync -a \
        --exclude 'build/' --exclude '.godot/' --exclude 'bin/' --exclude 'shots/' \
        --exclude 'cache/' --exclude '*.o' --exclude '*.a' \
        "$ROOT/godot/" "$GAME/"
    rm -rf "$GAME/lineside/proof" "$GAME/data/build" "$GAME/lineside/build"
else
    rsync -a --exclude 'build/' --exclude '.godot/' --exclude 'bin/' --exclude 'shots/' --exclude 'cache/' \
        "$SRC_PROJECT/" "$GAME/"
fi
rm -rf "$GAME/tools" "$GAME/.gitignore" 2>/dev/null || true

# Native library for Windows. The Linux build cannot produce a DLL without a
# MinGW cross compiler; use a DLL built on Windows if present.
DLL=""
for cand in "$ROOT/godot/lineside/build/libow_lineside.dll" "$ROOT/godot/lineside/build/Release/libow_lineside.dll"; do
    if [[ -f "$cand" ]]; then DLL="$cand"; break; fi
done
if [[ -f "$GAME/bin/libow_lineside.dll" ]]; then
    DLL="$GAME/bin/libow_lineside.dll"
elif [[ -n "$DLL" && "${OW_SKIP_DLL:-0}" != "1" ]]; then
    cp -f "$DLL" "$GAME/bin/libow_lineside.dll"
    say "copied prebuilt $DLL"
else
    say "no libow_lineside.dll found; the GDExtension will not load on Windows until one is built there"
fi

EXPORTED=0
if [[ -n "$GODOT_BIN" && -f "$GAME/project.godot" && -f "$GAME/export_presets.cfg" ]] && grep -q 'name="Windows Desktop"' "$GAME/export_presets.cfg" 2>/dev/null; then
    if "$GODOT_BIN" --headless --path "$GAME" --export-release "Windows Desktop" "$OUT/OpenWorldTrainSim.exe" 2>&1 | tail -5; then
        if [[ -f "$OUT/OpenWorldTrainSim.exe" ]]; then EXPORTED=1; fi
    fi
fi

cat > "$OUT/run-untested.bat" <<'EOF'
@echo off
rem UNTESTED Windows launcher. Needs Godot 4.4+ for Windows on PATH or GODOT_BIN set.
setlocal
set HERE=%~dp0
set "GODOT_EXE=%GODOT_BIN%"
if "%GODOT_EXE%"=="" set "GODOT_EXE=godot4"
if not exist "%HERE%runtime\godot.exe" goto run
set "GODOT_EXE=%HERE%runtime\godot.exe"
:run
if "%LINUX_TRAINSIM_OPENWORLD_DIR%"=="" set "LINUX_TRAINSIM_OPENWORLD_DIR=%LOCALAPPDATA%\open-world-train-sim\cache"
"%GODOT_EXE%" --path "%HERE%game" %*
endlocal
EOF

cat > "$OUT/README-UNTESTED.txt" <<'EOF'
Open World Train Sim - Windows package (UNTESTED)

This Windows package has NOT been built or run on Windows. It is a draft.

Contents:
  game/                 Godot project files
  run-untested.bat      starts the project with Godot 4.4+ for Windows
  OpenWorldTrainSim.exe only present if a Godot Windows export template and a
                        "Windows Desktop" export preset existed at build time

Before release:
  1. Build libow_lineside.dll on Windows (MinGW or MSVC) from godot/data and
     godot/lineside and put it in game\bin\libow_lineside.dll.
  2. Run run-untested.bat with Godot 4.4+ for Windows (GODOT_BIN or PATH).
  3. Check crossings, stations, data downloads and the cache folder.
EOF

say "EXPORTED=$EXPORTED (1 means a Godot export binary was produced; still UNTESTED)"
say "UNVERIFIED: this package was not run on Windows."
say "done: $OUT"
ls -la "$OUT"
