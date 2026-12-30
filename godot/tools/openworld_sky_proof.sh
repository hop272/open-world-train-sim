#!/usr/bin/env bash
# Open World graphics-2 proof (sky, light, shadows, reflections):
# prints sun angle, sky brightness, shadow settings at morning/midday/dusk
# (dry and wet weather), frame cost with each new layer on and off, and saves
# proof frames of the Stirling bend, station platform and train close-up.
# Usage:
#   OW_PROOF_CACHE=/path/to/cache bash godot/tools/openworld_sky_proof.sh /path/to/godot OUT_DIR
# Runs one real drive on Stirling with isolated temporary config and data
# folders. Prints [SKY_PROOF] lines and a final RESULT. Delete OUT_DIR and the
# temporary folders after use; never commit the frames.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_sky_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_sky_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_sky_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_sky_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_sky_data}"
LOG="$OUT/sky.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-0}" != "1" ]; then
    rm -rf "$CACHE" "$CFG" "$DATA"
fi
mkdir -p "$CACHE" "$CFG" "$DATA"
set +e
OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
OW_WEATHER_OFFLINE=1 OW_SKY_PROOF="$OUT" \
    timeout 2400 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
grep -E "SKY_PROOF|SCRIPT ERROR|Parse Error|Shader compilation|SHADER ERROR" "$LOG" || true
RESULT=$(grep -c "\[SKY_PROOF\] RESULT PASS" "$LOG")
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[SKY_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[SKY_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
