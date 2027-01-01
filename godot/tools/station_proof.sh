#!/usr/bin/env bash
# Station plugin proof: local test index + made-up test station at Stirling on
# the real Stirling - Dunblane route (NWR only). Uses the user data folder in a
# temp directory, saves frames under OUT_DIR (use a gitignored folder such as
# proof/station_plugins) and removes the temp data, caches and test plugins on
# exit. Needs no network for the station index or the plugin files.
#
# Usage: bash godot/tools/station_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: station_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]}"
OUT="${2:-/tmp/ow_station_proof}"
NWR_ZIP="${3:-${OW_NWR_ZIP:-}}"
if [ -z "$NWR_ZIP" ] || [ ! -f "$NWR_ZIP" ]; then
    echo "[STATION_PROOF] an NWR Track Model zip is needed: bash godot/tools/station_proof.sh /path/to/godot OUT_DIR /path/to/NWR_TrackModel.zip"
    exit 2
fi
NWR_ZIP="$(cd "$(dirname "$NWR_ZIP")" && pwd)/$(basename "$NWR_ZIP")"
TMP="$(mktemp -d /tmp/ow_station_proof_data-XXXXXX)"
cleanup() {
    if [ "${OW_PROOF_KEEP_TMP:-0}" != "1" ]; then rm -rf "$TMP"; fi
}
trap cleanup EXIT
mkdir -p "$OUT"
python3 "$HERE/make_test_station.py" "$TMP/test"
export LINUX_TRAINSIM_CONFIG_DIR="$TMP/config"
export LINUX_TRAINSIM_OPENWORLD_DIR="$TMP/openworld"
export OW_CACHE="$TMP/cache"
export XDG_CACHE_HOME="$TMP/cache/xdg_cache"
export XDG_DATA_HOME="$TMP/openworld/xdg_data"
mkdir -p "$LINUX_TRAINSIM_CONFIG_DIR" "$LINUX_TRAINSIM_OPENWORLD_DIR/stations" "$OW_CACHE"
# A broken plugin folder in the user stations folder: must be skipped, not loaded.
cp -r "$TMP/test/fixtures/bad_fields" "$LINUX_TRAINSIM_OPENWORLD_DIR/stations/broken-plugin"
export OW_STATION_INDEX_URL="file://$TMP/test/index.json"
export OW_STATION_FIXTURES="$TMP/test/fixtures"
export OW_STATION_PROOF="$OUT"
export OW_NWR_ZIP="$NWR_ZIP"
export OW_WEATHER_OFFLINE=1
# This proof isolates station plugins; editable content tiles are proved by tile_online_proof.sh.
export OW_TILES_OFF=1
ROOT="$(cd "$HERE/../.." && pwd)"
LOG="$OUT/station_proof.log"
set +e
# tools/proof_display.sh runs the game on a temporary Xvfb + lavapipe display
# (no root, no GPU) and cleans the display root up when the run ends.
timeout 2400 bash "$ROOT/tools/proof_display.sh" "$GODOT" --path "$HERE/.." --resolution 1280x720 --audio-driver Dummy > "$LOG" 2>&1
RC=$?
set -e
grep -E "STATION_PROOF|SCRIPT ERROR|Parse Error|SHADER ERROR" "$LOG" || true
PASS=$(grep -c "\[STATION_PROOF\] RESULT PASS" "$LOG" || true)
if [ "$RC" = "0" ] && [ "$PASS" -ge 1 ]; then
    echo "[STATION_PROOF] runner exit=0 RESULT PASS"
    exit 0
else
    echo "[STATION_PROOF] runner exit=$RC RESULT FAIL (log: $LOG)"
    exit 1
fi
