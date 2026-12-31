#!/usr/bin/env bash
# Map-first start and in-game download proof.
# Usage: bash godot/tools/map_start_proof.sh /path/to/godot OUT_DIR
# Runs two starts with the same empty-then-filled cache:
#   cold: map first, no launcher, Options/Keys work, partial search,
#         START DRIVING downloads on the loading screen with real counts.
#   warm: rail cache reused, second map open faster, partial search from
#         station cache, ring loading order logged.
# Delete OUT_DIR and the temporary cache/config folders after use.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: map_start_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_map_start_proof}"
CACHE="${OW_PROOF_CACHE:-/tmp/ow_map_start_cache}"
CFG="${OW_PROOF_CFG:-/tmp/ow_map_start_cfg}"
DATA="${OW_PROOF_DATA:-/tmp/ow_map_start_data}"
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
    OW_WEATHER_OFFLINE=1 OW_MAP_FIRST_PROOF="$OUT" OW_PROOF_PHASE="$phase" \
        timeout 1500 bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy \
        > "$log" 2>&1
    local rc=$?
    grep -E "OW_MAP_FIRST_PROOF|OW_MAP_PROOF" "$log" || true
    return $rc
}
set +e
run_phase cold "$LOG1"
COLD_RC=$?
COLD_MS=$(grep -oE "\[OW_MAP_PROOF\] map_ready .*map_ready_ms=[0-9]+" "$LOG1" | grep -oE "map_ready_ms=[0-9]+" | head -1 | cut -d= -f2)
run_phase warm "$LOG2"
WARM_RC=$?
WARM_MS=$(grep -oE "\[OW_MAP_PROOF\] map_ready .*map_ready_ms=[0-9]+" "$LOG2" | grep -oE "map_ready_ms=[0-9]+" | head -1 | cut -d= -f2)
COLD_MS=${COLD_MS:-999999}
WARM_MS=${WARM_MS:-999999}
COLD_PASS=$(grep -c "cold check .* -> PASS" "$LOG1")
WARM_PASS=$(grep -c "warm check .* -> PASS" "$LOG2")
FASTER=0
if [ "$WARM_MS" -lt "$COLD_MS" ]; then FASTER=1; fi
echo "[OW_MAP_FIRST_PROOF] cold_exit=$COLD_RC cold_pass=$COLD_PASS cold_map_ready_ms=$COLD_MS warm_exit=$WARM_RC warm_pass=$WARM_PASS warm_map_ready_ms=$WARM_MS warm_faster=$FASTER"
if [ "$COLD_RC" = "0" ] && [ "$WARM_RC" = "0" ] && [ "$COLD_PASS" -ge 1 ] && [ "$WARM_PASS" -ge 1 ] && [ "$FASTER" = "1" ]; then
    echo "[OW_MAP_FIRST_PROOF] RESULT PASS"
    exit 0
else
    echo "[OW_MAP_FIRST_PROOF] RESULT FAIL"
    exit 1
fi
