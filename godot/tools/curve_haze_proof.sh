#!/usr/bin/env bash
# Curve + haze proof runner for the Open World ground look.
# Usage: OW_CACHE=/tmp/owcache bash godot/tools/curve_haze_proof.sh /path/to/godot OUT_DIR
# Prints OW_CURVE_PROOF and OW_HAZE_PROOF lines. Saves frames into OUT_DIR;
# delete OUT_DIR and the cache after use (never commit proof frames).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GODOT="${1:?usage: curve_haze_proof.sh /path/to/godot OUT_DIR}"
OUT="${2:-/tmp/ow_curve_haze_proof}"
mkdir -p "$OUT"
export OW_CURVE_PROOF="$OUT"
export OW_HAZE_PROOF="$OUT"
export OW_DEBUG_POINT="${OW_DEBUG_POINT:-tuebingen}"
export OW_WEATHER_OFFLINE="${OW_WEATHER_OFFLINE:-1}"
bash "$HERE/proof_linux.sh" "$GODOT" --path "$HERE/.." --resolution 960x540 --audio-driver Dummy "$@"
