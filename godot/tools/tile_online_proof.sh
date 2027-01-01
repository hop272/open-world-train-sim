#!/usr/bin/env bash
# Editable tile online proof: real GitHub tile index and release download.
# Two passes, each with a fresh empty user data folder in its own temp directory
# (removed on exit):
#   1. Headless pass (plain Godot --headless): loads the Stirling tile through
#      the normal online tile path, checks the tile model and fallback layers,
#      then rebuilds the route to check the installed tile is reused without a
#      second download.
#   2. Frame pass (temporary Xvfb + lavapipe display via tools/proof_display.sh):
#      fresh user folder, loads the tile through the online path again and saves
#      frames of the platform, canopy, buildings and ground around Stirling.
# The tile index URL is TileStore's default main URL unless OW_TILE_INDEX_URL is
# set (while the owts-stations PR is open, pass the PR branch tile index URL).
# Frames and logs go to OUT_DIR (use a gitignored folder such as proof/tile_online).
#
# Usage: bash godot/tools/tile_online_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: tile_online_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]}"
OUT="${2:-/tmp/ow_tile_online_proof}"
NWR_ZIP="${3:-${OW_NWR_ZIP:-}}"
if [ -z "$NWR_ZIP" ] || [ ! -f "$NWR_ZIP" ]; then
    echo "[TILE_PROOF] an NWR Track Model zip is needed: bash godot/tools/tile_online_proof.sh /path/to/godot OUT_DIR /path/to/NWR_TrackModel.zip"
    exit 2
fi
NWR_ZIP="$(cd "$(dirname "$NWR_ZIP")" && pwd)/$(basename "$NWR_ZIP")"
ROOT="$(cd "$HERE/../.." && pwd)"
TMP_H="$(mktemp -d /tmp/ow_tile_online_headless-XXXXXX)"
TMP_D="$(mktemp -d /tmp/ow_tile_online_frames-XXXXXX)"
cleanup() {
    if [ "${OW_PROOF_KEEP_TMP:-0}" != "1" ]; then rm -rf "$TMP_H" "$TMP_D"; fi
}
trap cleanup EXIT
mkdir -p "$OUT/headless" "$OUT/frames"

setup_env() {
    local TMP="$1"
    export LINUX_TRAINSIM_CONFIG_DIR="$TMP/config"
    export LINUX_TRAINSIM_OPENWORLD_DIR="$TMP/openworld"
    export OW_CACHE="$TMP/cache"
    export XDG_CACHE_HOME="$TMP/cache/xdg_cache"
    export XDG_DATA_HOME="$TMP/openworld/xdg_data"
    mkdir -p "$LINUX_TRAINSIM_CONFIG_DIR" "$LINUX_TRAINSIM_OPENWORLD_DIR/tiles" "$OW_CACHE"
    unset OW_STATION_INDEX_URL OW_STATION_FIXTURES OW_STATION_CACHE_MB OW_TILES_OFF OW_TILE_CACHE_MB
    export OW_NWR_ZIP="$NWR_ZIP"
    export OW_WEATHER_OFFLINE=1
}

# ---- pass 1: headless, fresh user folder ----
setup_env "$TMP_H"
export OW_TILE_ONLINE_PROOF="$OUT/headless"
export OW_TILE_PROOF_NO_FRAMES=1
LOG_H="$OUT/tile_proof_headless.log"
set +e
timeout 1800 "$GODOT" --headless --path "$HERE/.." --audio-driver Dummy > "$LOG_H" 2>&1
RC_H=$?
set -e
grep -E "TILE_PROOF|SCRIPT ERROR|Parse Error|SHADER ERROR" "$LOG_H" || true
PASS_H=$(grep -c "\[TILE_PROOF\] RESULT PASS" "$LOG_H" || true)

# ---- pass 2: frames, fresh user folder ----
setup_env "$TMP_D"
export OW_TILE_ONLINE_PROOF="$OUT/frames"
unset OW_TILE_PROOF_NO_FRAMES
LOG_D="$OUT/tile_proof_frames.log"
set +e
timeout 2400 bash "$ROOT/tools/proof_display.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy > "$LOG_D" 2>&1
RC_D=$?
set -e
grep -E "TILE_PROOF|SCRIPT ERROR|Parse Error|SHADER ERROR" "$LOG_D" || true
PASS_D=$(grep -c "\[TILE_PROOF\] RESULT PASS" "$LOG_D" || true)

if [ "$RC_H" = "0" ] && [ "$PASS_H" -ge 1 ] && [ "$RC_D" = "0" ] && [ "$PASS_D" -ge 1 ]; then
    echo "[TILE_PROOF] headless exit=0 RESULT PASS; frames exit=0 RESULT PASS"
    exit 0
else
    echo "[TILE_PROOF] headless exit=$RC_H PASS=$PASS_H (log: $LOG_H); frames exit=$RC_D PASS=$PASS_D (log: $LOG_D) RESULT FAIL"
    exit 1
fi
