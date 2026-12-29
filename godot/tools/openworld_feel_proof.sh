#!/usr/bin/env bash
# Open World driver feel proof: HUD, minimap, sound wiring and mix.
# Usage: bash godot/tools/openworld_feel_proof.sh /path/to/godot OUT_DIR
# Runs one real drive on Stirling - Dunblane with an isolated temporary cache,
# config and data folder. Prints [OW_FEEL_PROOF] lines and a final RESULT.
# Delete OUT_DIR and the temporary folders after use; never commit the frames
# or the WAV mix.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_feel_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_feel_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_feel_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_feel_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_feel_data}"
LOG="$OUT/feel.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-0}" != "1" ]; then
    rm -rf "$CACHE" "$CFG" "$DATA"
fi
mkdir -p "$CACHE" "$CFG" "$DATA"
set +e
OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
OW_WEATHER_OFFLINE=1 OW_FEEL_PROOF="$OUT" \
    timeout 1200 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
grep -E "OW_FEEL_PROOF|SCRIPT ERROR|Parse Error|\[keys\] F1[12]" "$LOG" || true
RESULT=$(grep -c "\[OW_FEEL_PROOF\] RESULT PASS" "$LOG")
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[OW_FEEL_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[OW_FEEL_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
