#!/usr/bin/env bash
# Open World graphics-3 proof (air, particles, grade, town buildings):
# prints the settings of every new effect, the frame cost with each layer on
# and off, and saves proof frames of the Stirling bend, station platform, train
# close-up (clear noon, rain, mist, dusk; grade and effects off; Low fallback;
# train at speed) and a town view. Runs one real drive on Stirling with isolated
# temporary config and data folders. Prints [AIR_PROOF] lines and a final
# RESULT. Delete OUT_DIR and the temporary folders after use; never commit.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_air_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_air_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_air_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_air_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_air_data}"
LOG="$OUT/air.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-0}" != "1" ]; then
    rm -rf "$CACHE" "$CFG" "$DATA"
fi
mkdir -p "$CACHE" "$CFG" "$DATA"
set +e
OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
OW_WEATHER_OFFLINE=1 OW_AIR_PROOF="$OUT" \
    timeout 4200 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
grep -E "AIR_PROOF|SCRIPT ERROR|Parse Error|Shader compilation|SHADER ERROR" "$LOG" || true
RESULT=$(grep -c "\[AIR_PROOF\] RESULT PASS" "$LOG")
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[AIR_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[AIR_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
