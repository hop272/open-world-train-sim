#!/usr/bin/env bash
# Render the lineside proof frames under a software display (no GPU).
# Needs Godot 4.4+ (set GODOT_BIN or have godot on PATH), tools/proof_display.sh
# and godot/lineside/build/libow_lineside.so (built with `make` in godot/lineside).
# Extra arguments are passed to the proof (for example --offline --lat 53.1 --lon 0.23).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
GODOT_BIN="${GODOT_BIN:-$(command -v godot || true)}"
if [[ -z "$GODOT_BIN" ]]; then
    echo "run_proof: set GODOT_BIN to a Godot 4.4+ binary" >&2
    exit 1
fi
if [[ ! -f "$HERE/../build/libow_lineside.so" ]]; then
    echo "run_proof: build godot/lineside first (make in godot/lineside)" >&2
    exit 1
fi
OUT="${OW_PROOF_OUT:-$HERE/shots}"
CACHE="${LINUX_TRAINSIM_OPENWORLD_DIR:-/tmp/ow-lineside-proof-cache}"
mkdir -p "$OUT" "$CACHE" "$HERE/bin"
cp -f "$HERE/../build/libow_lineside.so" "$HERE/bin/libow_lineside.so"
export LINUX_TRAINSIM_OPENWORLD_DIR="$CACHE"
export XDG_DATA_HOME="$CACHE/xdg_data"
export XDG_CONFIG_HOME="$CACHE/xdg_config"
export XDG_CACHE_HOME="$CACHE/xdg_cache"
mkdir -p "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME"
if [[ -n "${PROJ_DATA_DIR:-}" ]]; then export PROJ_DATA_DIR; fi
# Import once so Godot writes .godot/extension_list.cfg for the GDExtension.
if [[ ! -f "$HERE/.godot/extension_list.cfg" ]]; then
    "$GODOT_BIN" --headless --editor --path "$HERE" --quit >/dev/null 2>&1 || true
fi
exec "$ROOT/tools/proof_display.sh" "$GODOT_BIN" --path "$HERE" --rendering-method mobile "$@" -- --out "$OUT"
