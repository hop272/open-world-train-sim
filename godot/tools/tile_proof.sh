#!/usr/bin/env bash
# Lazy route-tile streaming and tile-cache proof.
# Usage: bash godot/tools/tile_proof.sh /path/to/godot OUT_DIR
# Runs cold (empty tile cache: start tile downloaded on the loading screen, the
# rest streamed while driving and saved) then warm (same cache: zero fetches).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: tile_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_tile_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_tile_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_tile_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_tile_data}"
LOG1="${OUT}/cold.log"
LOG2="${OUT}/warm.log"
mkdir -p "$OUT"
if [ "${OW_PROOF_KEEP_CACHE:-0}" != "1" ]; then
    rm -rf "$CACHE" "$CFG" "$DATA"
fi
mkdir -p "$CACHE" "$CFG" "$DATA"
run_phase() {
    local phase="$1" log="$2"
    OW_CACHE="$CACHE" LINUX_TRAINSIM_CONFIG_DIR="$CFG" LINUX_TRAINSIM_OPENWORLD_DIR="$DATA" \
    XDG_CACHE_HOME="$CACHE/xdg_cache" XDG_DATA_HOME="$DATA/xdg_data" \
    OW_WEATHER_OFFLINE=1 OW_TILE_PROOF="$OUT" OW_PROOF_PHASE="$phase" \
        timeout 1500 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
        > "$log" 2>&1
    local rc=$?
    grep -E "OW_TILE_PROOF|OW_MAP_PROOF" "$log" || true
    return $rc
}
set +e
run_phase cold "$LOG1"
COLD_RC=$?
run_phase warm "$LOG2"
WARM_RC=$?
COLD_PASS=$(grep -c "OW_TILE_PROOF.*phase=cold check .* -> PASS" "$LOG1")
WARM_PASS=$(grep -c "OW_TILE_PROOF.*phase=warm check .* -> PASS" "$LOG2")
WARM_FETCH=$(grep -oE "phase=warm check .*fetches=[0-9]+" "$LOG2" | grep -oE "fetches=[0-9]+" | head -1 | cut -d= -f2)
WARM_FETCH=${WARM_FETCH:-999}
echo "[OW_TILE_PROOF] cold_exit=$COLD_RC cold_pass=$COLD_PASS warm_exit=$WARM_RC warm_pass=$WARM_PASS warm_fetches=$WARM_FETCH"
if [ "$COLD_RC" = "0" ] && [ "$WARM_RC" = "0" ] && [ "$COLD_PASS" -ge 1 ] && [ "$WARM_PASS" -ge 1 ] && [ "$WARM_FETCH" = "0" ]; then
    echo "[OW_TILE_PROOF] RESULT PASS"
    exit 0
else
    echo "[OW_TILE_PROOF] RESULT FAIL"
    exit 1
fi
