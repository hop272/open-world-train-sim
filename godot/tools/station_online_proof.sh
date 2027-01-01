#!/usr/bin/env bash
# Station plugin online proof: real GitHub index and release download.
# Uses the game's default index URL (https://raw.githubusercontent.com/hop272/
# owts-stations/main/index.json), a fresh empty user data folder in a temp
# directory and the network: fetch the index and previews, install stirling-test
# from release v1.0.0 and remove it again, then install the detailed Stirling
# station plugin (release v1.2.0 when main has 1.1.0, or release v1.1.0
# while the content PR is open) and switch it on through the Stations tab
# clicks, build the real Stirling - Dunblane route (NWR only), check the model
# at Stirling platform 7, switch off, rebuild and check the normal station is back.
# Saves frames under OUT_DIR (use a gitignored folder such as proof/station_online)
# and removes temp data and caches on exit.
#
# Usage: bash godot/tools/station_online_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: station_online_proof.sh /path/to/godot OUT_DIR [NWR_ZIP]}"
OUT="${2:-/tmp/ow_station_online_proof}"
NWR_ZIP="${3:-${OW_NWR_ZIP:-}}"
if [ -z "$NWR_ZIP" ] || [ ! -f "$NWR_ZIP" ]; then
    echo "[STATION_PROOF] an NWR Track Model zip is needed: bash godot/tools/station_online_proof.sh /path/to/godot OUT_DIR /path/to/NWR_TrackModel.zip"
    exit 2
fi
NWR_ZIP="$(cd "$(dirname "$NWR_ZIP")" && pwd)/$(basename "$NWR_ZIP")"
TMP="$(mktemp -d /tmp/ow_station_online_proof-XXXXXX)"
cleanup() {
    if [ "${OW_PROOF_KEEP_TMP:-0}" != "1" ]; then rm -rf "$TMP"; fi
}
trap cleanup EXIT
mkdir -p "$OUT"
export LINUX_TRAINSIM_CONFIG_DIR="$TMP/config"
export LINUX_TRAINSIM_OPENWORLD_DIR="$TMP/openworld"
export OW_CACHE="$TMP/cache"
export XDG_CACHE_HOME="$TMP/cache/xdg_cache"
export XDG_DATA_HOME="$TMP/openworld/xdg_data"
mkdir -p "$LINUX_TRAINSIM_CONFIG_DIR" "$LINUX_TRAINSIM_OPENWORLD_DIR/stations" "$OW_CACHE"
# Real network index: no local override, no test fixtures.
unset OW_STATION_INDEX_URL OW_STATION_FIXTURES OW_STATION_CACHE_MB
export OW_STATION_ONLINE_PROOF="$OUT"
export OW_NWR_ZIP="$NWR_ZIP"
export OW_WEATHER_OFFLINE=1
# This proof isolates station plugins; editable content tiles are proved by tile_online_proof.sh.
export OW_TILES_OFF=1
ROOT="$(cd "$HERE/../.." && pwd)"
LOG="$OUT/station_online_proof.log"
set +e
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
