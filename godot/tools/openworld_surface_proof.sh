#!/usr/bin/env bash
# Open World real-surfaces proof: material list (roughness/normal/depth),
# texture sizes and total atlas size, frame time with new layers on and off,
# and proof frames (Stirling bend, wet track close-up, station platform, train
# close-up). Usage:
#   OW_PROOF_CACHE=/path/to/cache bash godot/tools/openworld_surface_proof.sh /path/to/godot OUT_DIR
# Runs one real drive on Stirling with isolated temporary config and data
# folders. Prints [SURF_PROOF] lines and a final RESULT. Delete OUT_DIR and the
# temporary folders after use; never commit the frames.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_surface_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_surface_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_surface_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_surface_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_surface_data}"
LOG="$OUT/surface.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-0}" != "1" ]; then
    rm -rf "$CACHE" "$CFG" "$DATA"
fi
mkdir -p "$CACHE" "$CFG" "$DATA"
set +e
OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
OW_WEATHER_OFFLINE=1 OW_SURF_PROOF="$OUT" \
    timeout 1800 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
grep -E "SURF_PROOF|SCRIPT ERROR|Parse Error|Shader compilation|SHADER ERROR" "$LOG" || true
RESULT=$(grep -c "\[SURF_PROOF\] RESULT PASS" "$LOG")
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[SURF_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[SURF_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
