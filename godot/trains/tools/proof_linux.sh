#!/usr/bin/env bash
# Software-display runner for the trains proof (Xvfb + Mesa llvmpipe/lavapipe,
# no GPU, no root). It unpacks Ubuntu packages into a private root that is
# kept between runs (so the download happens once) and patches Xvfb/xkbcomp/
# libxkbcommon so they find their data under that root.
#
#   OW_PROOF_ROOT=$HOME/ow-proof-root \
#     bash godot/trains/tools/proof_linux.sh /path/to/Godot_v4.5-stable_linux.x86_64 \
#     --path godot/trains --resolution 1280x720 --audio-driver Dummy \
#     -- --shots /path/to/shots --trains 1 --menu
set -euo pipefail
ROOT="${OW_PROOF_ROOT:-$HOME/.cache/ow-proof-root}"
if [ ! -x "$ROOT/bin/Xvfb" ]; then
    if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && [ "${OW_FORCE_XVFB:-0}" != "1" ]; then
        exec "$@"
    fi
    mkdir -p "$ROOT/debs" "$ROOT/sys" "$ROOT/run" "$ROOT/bin" "$ROOT/lib" "$ROOT/apt/lists"
    PKGS=(xvfb xserver-common xkb-data x11-xkb-utils libfontenc1 libxkbfile1 libxfont2
          libpixman-1-0 libunwind8 libgl1 libglx0 libglx-mesa0 libglvnd0 libglapi-mesa libegl1
          libfreetype6 libpng16-16t64 libxmuu1 libx11-6 libx11-xcb1 libxau6 libxdmcp6 libxcb1
          libxcb-glx0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-record0
          libxcb-render0 libxcb-shape0 libxcb-shm0 libxcb-xfixes0 libxcb-xinerama0 libxcb-xinput0
          libxcb-xkb1 libxcb-xrm0 libxcb-dri3-0 libxcb-present0 libxcb-sync1 libxshmfence1
          libxcursor1 libxrandr2 libxi6 libxinerama1 libxfixes3 libxrender1 libxext6
          libxkbcommon0 libxkbcommon-x11-0 libwayland-client0 libwayland-server0 libwayland-egl1
          libgbm1 libdrm2 libbsd0 libmd0 libudev1 libffi8
          mesa-vulkan-drivers libvulkan1 libllvm20 libfontconfig1)
    printf 'deb http://archive.ubuntu.com/ubuntu noble main universe\ndeb http://archive.ubuntu.com/ubuntu noble-updates main universe\n' > "$ROOT/apt/sources.list"
    APT_OPTS=(-o "Dir::State::lists=$ROOT/apt/lists" -o "Dir::Etc::sourcelist=$ROOT/apt/sources.list" -o "Dir::Etc::sourceparts=-" -o "Debug::NoLocking=1")
    if ! (cd "$ROOT/debs" && apt-get download "${APT_OPTS[@]}" "${PKGS[@]}" >/dev/null 2>&1); then
        apt-get update "${APT_OPTS[@]}" >/dev/null 2>&1 || true
        (cd "$ROOT/debs" && apt-get download "${APT_OPTS[@]}" "${PKGS[@]}" >/dev/null 2>&1)
    fi
    for d in "$ROOT"/debs/*.deb; do dpkg-deb -x "$d" "$ROOT"; done
    # Short per-run links (<= 7 chars for the Xvfb prefix patch); pick free names.
    OW_LINK=""
    OWX_LINK=""
    for k in $(seq 1 64); do
        SUF="$(printf '%02x' $(( ($$ + k * 37) % 256 )))"
        CAND_O="/tmp/o$(printf '%x' $(( ($$ + k) % 16 )))"
        CAND_X="/tmp/x$SUF"
        if [ ! -e "$CAND_O" ] && [ ! -L "$CAND_O" ] && [ ! -e "$CAND_X" ] && [ ! -L "$CAND_X" ]; then
            OW_LINK="$CAND_O"; OWX_LINK="$CAND_X"; break
        fi
    done
    if [ -z "$OW_LINK" ]; then echo "proof_linux: no free short link names in /tmp" >&2; exit 1; fi
    ln -sfn "$ROOT/bin" "$OW_LINK"
    ln -sfn "$ROOT/sys/xkb" "$OWX_LINK"
    ln -sfn "$ROOT/usr/share/X11/xkb" "$ROOT/sys/xkb"
    ln -sfn "$ROOT/sys/xkb" "$ROOT/xkb"
    ln -sfn "$ROOT/bin/xkbcomp" "$ROOT/xkbcomp"
    python3 - "$ROOT" "$OW_LINK" "$OWX_LINK" <<'PY'
import pathlib, sys
root = pathlib.Path(sys.argv[1]); ow_link = sys.argv[2]; new_xkb = sys.argv[3].encode()
old_xkb = b"/usr/share/X11/xkb"
for name in ("Xvfb", "xkbcomp"):
    b = (root / "usr/bin" / name).read_bytes()
    b = b.replace(old_xkb, new_xkb + b"\0" * (len(old_xkb) - len(new_xkb)))
    if name == "Xvfb":
        b = b.replace(b"/usr/bin", (ow_link + "/").encode())
    p = root / "bin" / name; p.write_bytes(b); p.chmod(0o755)
for p in (root / "usr/lib/x86_64-linux-gnu").glob("libxkbcommon*.so*"):
    if p.is_symlink() or not p.is_file():
        continue
    b = p.read_bytes()
    if old_xkb in b:
        b = b.replace(old_xkb, new_xkb + b"\0" * (len(old_xkb) - len(new_xkb)))
        q = root / "lib" / p.name; q.write_bytes(b); q.chmod(0o755)
PY
    printf '%s\n%s\n' "$OW_LINK" "$OWX_LINK" > "$ROOT/links.txt"
fi
OW_LINK="$(sed -n 1p "$ROOT/links.txt")"
OWX_LINK="$(sed -n 2p "$ROOT/links.txt")"
# Refresh the links in case the root was moved or a link was cleaned up.
if [ ! -L "$OW_LINK" ]; then ln -sfn "$ROOT/bin" "$OW_LINK" 2>/dev/null || true; fi
if [ ! -L "$OWX_LINK" ]; then ln -sfn "$ROOT/sys/xkb" "$OWX_LINK" 2>/dev/null || true; fi

XVFB_PID=""
cleanup() { [ -n "$XVFB_PID" ] && kill "$XVFB_PID" 2>/dev/null || true; }
trap cleanup EXIT
sed "s#libvulkan_lvp.so#$ROOT/usr/lib/x86_64-linux-gnu/libvulkan_lvp.so#" "$ROOT/usr/share/vulkan/icd.d/lvp_icd.json" > "$ROOT/lvp_icd.json"
export LD_LIBRARY_PATH="$ROOT/lib:$ROOT/usr/lib/x86_64-linux-gnu"
export XDG_RUNTIME_DIR="$ROOT/run"
export VK_ICD_FILENAMES="$ROOT/lvp_icd.json"
export VK_DRIVER_FILES="$ROOT/lvp_icd.json"
export LIBGL_ALWAYS_SOFTWARE=1
# Pick a display number with no lock file and no socket. Other users may own
# stale locks in /tmp, so test instead of removing them.
DISP=""
for k in $(seq 0 399); do
    N=$(( 100 + (($$ + k * 7) % 500) ))
    if [ ! -e "/tmp/.X${N}-lock" ] && [ ! -e "/tmp/.X11-unix/X${N}" ]; then DISP=":$N"; break; fi
done
if [ -z "$DISP" ]; then echo "proof_linux: no free X display number" >&2; exit 1; fi
"$ROOT/bin/Xvfb" "$DISP" -screen 0 1280x720x24 -ac > "$ROOT/xvfb.log" 2>&1 &
XVFB_PID=$!
SOCK="/tmp/.X11-unix/X${DISP#:}"
for _ in $(seq 1 80); do [ -S "$SOCK" ] && break; kill -0 "$XVFB_PID" 2>/dev/null || break; sleep 0.1; done
if [ ! -S "$SOCK" ]; then
    echo "proof_linux: Xvfb failed on $DISP" >&2
    tail -5 "$ROOT/xvfb.log" >&2 || true
    exit 1
fi
export DISPLAY="$DISP"
"$@"
