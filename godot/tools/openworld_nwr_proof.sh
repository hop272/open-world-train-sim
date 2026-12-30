#!/usr/bin/env bash
# NWR Track Model proof: imports a made-up Track Model zip (OW_NWR_ZIP), checks
# bad-file errors, index build and reuse, the Options Map source row, plans
# Stirling - Dunblane from NWR link geometry on the map, drives it on All
# sources, NWR only and OSM only, checks the source report rows and the NWR
# only HUD (next station, next signal, gradient).
# Saves frames and prints [NWR_PROOF] lines and a final RESULT. Delete OUT_DIR,
# OW_NWR_ZIP and the temporary folders after use; never commit.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: openworld_nwr_proof.sh /path/to/godot OUT_DIR NWR_ZIP}"
OUT="${2:-/tmp/ow_nwr_proof}"
export OW_NWR_ZIP="${3:?usage: openworld_nwr_proof.sh /path/to/godot OUT_DIR NWR_ZIP}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_nwr_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_nwr_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_nwr_data}"
LOG="$OUT/nwr.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-1}" != "1" ]; then
    rm -rf "$CACHE"
fi
rm -rf "$CFG" "$DATA"
mkdir -p "$CACHE" "$CFG" "$DATA"
set +e
OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
OW_WEATHER_OFFLINE=1 OW_NWR_PROOF="$OUT" \
    timeout 1800 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
    > "$LOG" 2>&1
RC=$?
grep -E "NWR_PROOF|SCRIPT ERROR|Parse Error|Shader compilation|SHADER ERROR" "$LOG" || true
RESULT=$(grep -c "\[NWR_PROOF\] RESULT PASS" "$LOG")
if [ "$RC" = "0" ] && [ "$RESULT" -ge 1 ]; then
    echo "[NWR_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[NWR_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
