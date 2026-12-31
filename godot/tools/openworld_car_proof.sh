#!/usr/bin/env bash
# Open World per-car physics proof: couplers, air brakes, traction, resistance,
# bogie placement, save/load and frame cost.
# Usage: bash godot/tools/openworld_car_proof.sh /path/to/godot [OUT_DIR]
# Runs headless with an isolated temporary config/cache folder. Prints
# [CAR_PROOF] lines and a final RESULT. Writes no frames or audio. The
# temporary folder is deleted on pass; OUT_DIR keeps the log if given.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_car_proof.sh /path/to/godot [OUT_DIR]}"
TMP="$(mktemp -d /tmp/ow_car_proof.XXXXXX)"
OUT="${2:-}"
if [ -n "$OUT" ]; then
    mkdir -p "$OUT"
    LOG="$OUT/car_proof.log"
else
    LOG="$TMP/car_proof.log"
fi
mkdir -p "$TMP/cfg" "$TMP/cache" "$TMP/data"
set +e
LINUX_TRAINSIM_CONFIG_DIR="$TMP/cfg" XDG_CACHE_HOME="$TMP/cache" XDG_DATA_HOME="$TMP/data" \
OW_CAR_PROOF="$TMP/run" \
    timeout 300 "$GODOT" --headless --path "$HERE/.." --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
set -e
grep -E "CAR_PROOF|SCRIPT ERROR|Parse Error|\\[game\\]" "$LOG" || true
RESULT=$(grep -c "\\[CAR_PROOF\\] RESULT PASS" "$LOG" || true)
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[CAR_PROOF] runner exit=0 RESULT PASS"
    rm -rf "$TMP"
    exit 0
else
    echo "[CAR_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
