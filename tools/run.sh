#!/usr/bin/env bash
# Build what is out of date, import the Godot project when needed, then run it.
#
# Usage:
#   ./tools/run.sh [--install-deps] [godot arguments...]
#
#   --install-deps  install missing build tools with the system package manager
#
# Environment:
#   GODOT_BIN  Godot 4.5 binary to use instead of the automatic search
#
# The script finds Godot 4.5 in GODOT_BIN, godot/godot4 on PATH, the repo
# root, ~/Downloads, ~/bin, ~/Applications, /opt or a flatpak install. If it
# is missing, it downloads the official Linux x86_64 build into .cache/godot/.

# Run under bash when started with a POSIX sh such as dash.
if [ -z "${BASH_VERSION:-}" ]; then
    exec bash "$0" "$@"
fi
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

usage() {
    cat <<'EOF'
Usage: ./tools/run.sh [--install-deps] [--] [godot arguments...]

  --install-deps  install missing build tools with the system package manager
  -h, --help      show this help and exit
  --              stop reading run.sh options; the rest goes to Godot

Environment:
  GODOT_BIN  Godot 4.5 binary to use instead of the automatic search
EOF
}

INSTALL_DEPS=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --install-deps) INSTALL_DEPS=1; shift ;;
        -h|--help) usage; exit 0 ;;
        --) shift; break ;;
        --install-deps=*)
            printf 'run.sh: unknown option: %s\n' "$1" >&2
            usage >&2
            exit 2 ;;
        *) break ;;
    esac
done

# --- Build tools: find them on PATH and in common install folders. ----------
tool_path() {
    local cand="$1"
    local path
    if [[ "$cand" == */* ]]; then
        [[ -x "$cand" ]] || return 1
        path="$cand"
    else
        path="$(command -v "$cand" 2>/dev/null)" || return 1
        [[ -x "$path" ]] || return 1
    fi
    "$path" --version >/dev/null 2>&1 || return 1
    printf '%s\n' "$path"
}

find_tool() {
    local env_name="$1"
    shift
    local cand path dir
    if [[ -n "$env_name" && -n "${!env_name:-}" ]]; then
        if path="$(tool_path "${!env_name}")"; then
            printf '%s\n' "$path"
            return 0
        fi
    fi
    for cand in "$@"; do
        if path="$(tool_path "$cand")"; then
            printf '%s\n' "$path"
            return 0
        fi
    done
    for dir in /usr/bin /usr/local/bin "$HOME/.local/bin"; do
        for cand in "$@"; do
            if [[ -x "$dir/$cand" ]] && path="$(tool_path "$dir/$cand")"; then
                printf '%s\n' "$path"
                return 0
            fi
        done
    done
    return 1
}

# --- Distro package manager, read from /etc/os-release. ---------------------
detect_pm() {
    local id="" like="" keys=""
    if [[ -r /etc/os-release ]]; then
        id="$(sed -n 's/^ID=//p' /etc/os-release | head -n 1 | tr -d "\"'")"
        like="$(sed -n 's/^ID_LIKE=//p' /etc/os-release | head -n 1 | tr -d "\"'")"
    elif [[ -r /etc/debian_version ]]; then
        id="debian"
    elif [[ -r /etc/arch-release ]]; then
        id="arch"
    elif [[ -r /etc/fedora-release ]]; then
        id="fedora"
    elif [[ -r /etc/SuSE-release || -e /etc/zypp ]]; then
        id="opensuse"
    fi
    keys=" $(printf '%s %s' "$id" "$like" | tr '[:upper:]' '[:lower:]') "
    case "$keys" in
        *" arch "*|*" cachyos "*|*" manjaro "*|*" endeavouros "*|*" garuda "*|*" artix "*) printf '%s\n' "pacman" ;;
        *" debian "*|*" ubuntu "*|*" linuxmint "*|*" pop "*|*" elementary "*|*" zorin "*|*" kali "*|*" raspbian "*) printf '%s\n' "apt" ;;
        *" fedora "*|*" rhel "*|*" centos "*|*" rocky "*|*" almalinux "*|*" nobara "*|*" ol "*) printf '%s\n' "dnf" ;;
        *" suse "*|*" opensuse "*|*" opensuse-tumbleweed "*|*" opensuse-leap "*|*" sles "*|*" sled "*) printf '%s\n' "zypper" ;;
    esac
}

install_prefix() {
    case "$1" in
        pacman) printf '%s\n' "sudo pacman -S" ;;
        dnf) printf '%s\n' "sudo dnf install" ;;
        zypper) printf '%s\n' "sudo zypper install" ;;
        *) printf '%s\n' "sudo apt install" ;;
    esac
}

MISSING_NAMES=()
MISSING_APT=()
MISSING_PAC=()
MISSING_DNF=()
MISSING_ZYP=()
PKG_CONFIG_BIN=""

add_missing() {
    MISSING_NAMES+=("$1")
    MISSING_APT+=("$2")
    MISSING_PAC+=("$3")
    MISSING_DNF+=("$4")
    MISSING_ZYP+=("$5")
}

check_program() {
    local label="$1" env_name="$2" apt_pkg="$3" pac_pkg="$4" dnf_pkg="$5" zyp_pkg="$6"
    shift 6
    if ! find_tool "$env_name" "$@" >/dev/null; then
        add_missing "$label" "$apt_pkg" "$pac_pkg" "$dnf_pkg" "$zyp_pkg"
    fi
}

check_build_deps() {
    MISSING_NAMES=()
    MISSING_APT=()
    MISSING_PAC=()
    MISSING_DNF=()
    MISSING_ZYP=()
    PKG_CONFIG_BIN=""
    check_program "cmake" CMAKE cmake cmake cmake cmake cmake
    check_program "C compiler" CC build-essential gcc gcc gcc-c++ gcc clang cc
    check_program "C++ compiler" CXX build-essential gcc gcc-c++ gcc-c++ g++ clang++ c++
    check_program "make" "" make make make make make
    check_program "git" "" git git git git git
    check_program "Python 3" "" python3 python python3 python3 python3 python
    if ! PKG_CONFIG_BIN="$(find_tool "" pkg-config pkgconf)"; then
        PKG_CONFIG_BIN=""
        add_missing "pkg-config" pkg-config pkgconf pkgconf-pkg-config pkgconf-pkg-config
    fi
}

dedupe_join() {
    local out="" p q seen
    for p in "$@"; do
        [[ -n "$p" ]] || continue
        seen=0
        for q in $out; do
            if [[ "$q" == "$p" ]]; then
                seen=1
                break
            fi
        done
        [[ "$seen" -eq 1 ]] || out="${out:+$out }$p"
    done
    printf '%s\n' "$out"
}

join_names() {
    local out="" n
    for n in "$@"; do
        out="${out:+$out, }$n"
    done
    printf '%s\n' "$out"
}

pkg_list_for_pm() {
    case "$1" in
        pacman) dedupe_join "${MISSING_PAC[@]}" ;;
        dnf) dedupe_join "${MISSING_DNF[@]}" ;;
        zypper) dedupe_join "${MISSING_ZYP[@]}" ;;
        *) dedupe_join "${MISSING_APT[@]}" ;;
    esac
}

report_missing() {
    local pm names prefix pkgs
    pm="$(detect_pm)"
    names="$(join_names "${MISSING_NAMES[@]}")"
    if [[ -n "$pm" ]]; then
        prefix="$(install_prefix "$pm")"
        pkgs="$(pkg_list_for_pm "$pm")"
        if [[ ${#MISSING_NAMES[@]} -eq 1 ]]; then
            printf 'run.sh: missing build tool: %s; install it with: %s %s\n' "$names" "$prefix" "$pkgs" >&2
        else
            printf 'run.sh: missing build tools: %s; install them with: %s %s\n' "$names" "$prefix" "$pkgs" >&2
        fi
    elif [[ ${#MISSING_NAMES[@]} -eq 1 ]]; then
        printf 'run.sh: missing build tool: %s; install it with your package manager\n' "$names" >&2
    else
        printf 'run.sh: missing build tools: %s; install them with your package manager\n' "$names" >&2
    fi
}

install_missing() {
    local pm="$1" pkgs="$2"
    local -a cmd=()
    if [[ "$(id -u)" -ne 0 ]]; then
        if ! command -v sudo >/dev/null 2>&1; then
            printf 'run.sh: sudo is needed to install packages.\n' >&2
            return 1
        fi
        cmd+=(sudo)
    fi
    case "$pm" in
        pacman) cmd+=(pacman -S --needed --noconfirm) ;;
        dnf) cmd+=(dnf install -y) ;;
        zypper) cmd+=(zypper --non-interactive install) ;;
        apt) cmd+=(apt install -y) ;;
        *) return 1 ;;
    esac
    printf 'run.sh: installing missing build tools with: %s %s\n' "${cmd[*]}" "$pkgs"
    # shellcheck disable=SC2086
    "${cmd[@]}" $pkgs
}

check_build_deps
if [[ ${#MISSING_NAMES[@]} -gt 0 ]]; then
    if [[ "$INSTALL_DEPS" -eq 1 ]]; then
        pm="$(detect_pm)"
        if [[ -n "$pm" ]]; then
            pkgs="$(pkg_list_for_pm "$pm")"
            if ! install_missing "$pm" "$pkgs"; then
                printf 'run.sh: could not install build tools.\n' >&2
                exit 1
            fi
            check_build_deps
        fi
    fi
    if [[ ${#MISSING_NAMES[@]} -gt 0 ]]; then
        report_missing
        exit 1
    fi
fi

GODOT_URL="https://github.com/godotengine/godot/releases/download/4.5-stable/Godot_v4.5-stable_linux.x86_64.zip"
GODOT_CACHE="$ROOT/.cache/godot"
GODOT_CACHE_BIN="$GODOT_CACHE/Godot_v4.5-stable_linux.x86_64"
GODOT_CMD=()
GODOT_LABEL=""
GODOT_FOUND=0

godot_is_45() {
    local out
    out="$("$@" --version 2>/dev/null | head -n 1 || true)"
    [[ "$out" == *4.5* ]]
}

try_godot() {
    local label="$1"
    shift
    if godot_is_45 "$@"; then
        GODOT_CMD=("$@")
        GODOT_LABEL="$label"
        GODOT_FOUND=1
        return 0
    fi
    return 1
}

search_godot_dir() {
    local dir="$1"
    local depth="$2"
    local f
    [[ -d "$dir" ]] || return 1
    while IFS= read -r -d '' f; do
        if [[ -x "$f" ]] && try_godot "$f" "$f"; then
            return 0
        fi
    done < <(find "$dir" -maxdepth "$depth" -type f -iname 'Godot_v4.5*' -print0 2>/dev/null)
    return 1
}

download_failed() {
    printf 'run.sh: could not download Godot 4.5 from %s\n' "$GODOT_URL" >&2
    exit 1
}

# 1. GODOT_BIN, then godot and godot4 on PATH.
if [[ "$GODOT_FOUND" -eq 0 && -n "${GODOT_BIN:-}" ]]; then
    if [[ -x "$GODOT_BIN" ]]; then
        try_godot "$GODOT_BIN" "$GODOT_BIN" || true
    elif command -v "$GODOT_BIN" >/dev/null 2>&1; then
        bin="$(command -v "$GODOT_BIN")"
        try_godot "$bin" "$bin" || true
    fi
    if [[ "$GODOT_FOUND" -eq 0 ]]; then
        printf 'run.sh: GODOT_BIN=%s is not a Godot 4.5 binary; looking for another Godot 4.5\n' "$GODOT_BIN" >&2
    fi
fi
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    for name in godot godot4; do
        if command -v "$name" >/dev/null 2>&1; then
            bin="$(command -v "$name")"
            if try_godot "$bin" "$bin"; then
                break
            fi
        fi
    done
fi

# 2. Repo root, ~/Downloads, ~/bin, ~/Applications and /opt.
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    search_godot_dir "$ROOT" 1 || true
fi
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    search_godot_dir "$HOME/Downloads" 2 || true
fi
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    search_godot_dir "$HOME/bin" 2 || true
fi
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    search_godot_dir "$HOME/Applications" 2 || true
fi
if [[ "$GODOT_FOUND" -eq 0 ]]; then
    search_godot_dir "/opt" 3 || true
fi

# 3. Flatpak install.
if [[ "$GODOT_FOUND" -eq 0 ]] && command -v flatpak >/dev/null 2>&1; then
    if flatpak list --app --columns=application 2>/dev/null | grep -qx 'org.godotengine.Godot'; then
        try_godot "flatpak run org.godotengine.Godot" flatpak run org.godotengine.Godot || true
    fi
fi

if [[ "$GODOT_FOUND" -eq 1 ]]; then
    printf 'run.sh: using Godot 4.5 at %s\n' "$GODOT_LABEL"
else
    # 4. Use the cached copy, or download the official Godot 4.5 build.
    if [[ -x "$GODOT_CACHE_BIN" ]] && godot_is_45 "$GODOT_CACHE_BIN"; then
        GODOT_CMD=("$GODOT_CACHE_BIN")
        GODOT_LABEL="$GODOT_CACHE_BIN"
        GODOT_FOUND=1
        printf 'run.sh: using cached Godot 4.5 at %s\n' "$GODOT_CACHE_BIN"
    else
        printf 'run.sh: Godot 4.5 not found; downloading %s\n' "$GODOT_URL"
        mkdir -p "$GODOT_CACHE" 2>/dev/null || download_failed
        zip_part="$GODOT_CACHE/Godot_v4.5-stable_linux.x86_64.zip.part"
        rm -f "$zip_part" "$GODOT_CACHE_BIN"
        if command -v curl >/dev/null 2>&1; then
            curl -fL --connect-timeout 15 --max-time 600 --retry 3 --retry-delay 2 \
                --silent --show-error -o "$zip_part" "$GODOT_URL" || {
                rm -f "$zip_part"
                download_failed
            }
        elif command -v wget >/dev/null 2>&1; then
            wget -q --timeout=30 --tries=3 --max-redirect=5 -O "$zip_part" "$GODOT_URL" || {
                rm -f "$zip_part"
                download_failed
            }
        else
            download_failed
        fi
        zip_size="$(stat -c '%s' "$zip_part" 2>/dev/null || printf '0')"
        if [[ "$zip_size" -lt 50000000 ]]; then
            rm -f "$zip_part"
            download_failed
        fi
        # Refuse a zip with absolute or parent-relative paths so extraction
        # can only write inside the cache folder.
        if ! python3 - "$zip_part" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    for info in z.infolist():
        name = info.filename.replace("\\", "/")
        parts = [p for p in name.split("/") if p]
        if name.startswith("/") or ".." in parts or (parts and ":" in parts[0]):
            sys.exit("unsafe zip entry: " + info.filename)
PY
        then
            printf 'run.sh: downloaded Godot zip has an unsafe path; refusing to extract it\n' >&2
            rm -f "$zip_part"
            download_failed
        fi
        if command -v unzip >/dev/null 2>&1; then
            unzip -q -o "$zip_part" -d "$GODOT_CACHE" || {
                rm -f "$zip_part"
                download_failed
            }
        else
            python3 -m zipfile -e "$zip_part" "$GODOT_CACHE" || {
                rm -f "$zip_part"
                download_failed
            }
        fi
        rm -f "$zip_part"
        chmod +x "$GODOT_CACHE_BIN" 2>/dev/null || true
        if [[ ! -x "$GODOT_CACHE_BIN" ]] || ! godot_is_45 "$GODOT_CACHE_BIN"; then
            download_failed
        fi
        GODOT_CMD=("$GODOT_CACHE_BIN")
        GODOT_LABEL="$GODOT_CACHE_BIN"
        GODOT_FOUND=1
        printf 'run.sh: downloaded Godot 4.5 to %s\n' "$GODOT_CACHE_BIN"
    fi
fi

fail() {
    printf 'run.sh: %s failed.\n' "$1" >&2
    exit 1
}

# Return 0 when any file under the given paths is newer than the output file.
newer_than() {
    local out="$1"
    shift
    local paths=()
    local p
    for p in "$@"; do
        if [[ -e "$p" ]]; then
            paths+=("$p")
        fi
    done
    if [[ ${#paths[@]} -eq 0 ]]; then
        return 1
    fi
    [[ -n "$(find "${paths[@]}" -type f -newer "$out" -print -quit 2>/dev/null)" ]]
}

LINK=""
cleanup() {
    if [[ -n "$LINK" ]]; then
        rm -rf "$LINK"
    fi
}
trap cleanup EXIT

# 1. Check the world core (godot/bin/libow_native.so).
CORE_SO="godot/bin/libow_native.so"
CORE_DEPS=(
    godot/native/CMakeLists.txt
    godot/native/src
    godot/data/src
    godot/data/include
    godot/data/third_party/miniz
    godot/data/third_party/nlohmann
    godot/lineside/src
    godot/lineside/include
    godot/scenery/src
    godot/scenery/include
)
need_core=0
if [[ ! -f "$CORE_SO" ]] || newer_than "$CORE_SO" "${CORE_DEPS[@]}"; then
    need_core=1
fi

GCPP_DEBUG_LIB="godot/native/build/bin/libgodot-cpp.linux.template_debug.x86_64.a"
GCPP_RELEASE_LIB="godot/native/build/bin/libgodot-cpp.linux.template_release.x86_64.a"
GCPP_GEN="godot/native/build/third_party/godot-cpp/gen/include/godot_cpp/core/version.hpp"
if [[ "$need_core" -eq 1 || ! -f "$GCPP_DEBUG_LIB" || ! -f "$GCPP_RELEASE_LIB" || ! -f "$GCPP_GEN" ]]; then
    printf 'run.sh: building the world core...\n'
    bash godot/tools/build_native.sh || fail "world core build"
else
    printf 'run.sh: world core is up to date.\n'
fi

# 2. Check the train core (debug and release libraries).
TRAIN_DBG="godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so"
TRAIN_REL="godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so"
TRAIN_DEPS=(
    godot/trains/native/build.sh
    godot/trains/native/tools
    godot/trains/native/train_core.gdextension
    "$GCPP_DEBUG_LIB"
    "$GCPP_RELEASE_LIB"
)
shopt -s nullglob
TRAIN_DEPS+=(godot/trains/native/*.cpp godot/trains/native/*.h)
shopt -u nullglob
need_train=0
if [[ ! -f "$TRAIN_DBG" ]] || newer_than "$TRAIN_DBG" "${TRAIN_DEPS[@]}"; then
    need_train=1
fi
if [[ ! -f "$TRAIN_REL" ]] || newer_than "$TRAIN_REL" "${TRAIN_DEPS[@]}"; then
    need_train=1
fi
if [[ "$need_train" -eq 1 ]]; then
    printf 'run.sh: building the train core...\n'
    LINK="$(mktemp -d /tmp/ow-gcpp-run-XXXXXX)"
    ln -s "$ROOT/godot/native/third_party/godot-cpp/include" "$LINK/include"
    ln -s "$ROOT/godot/native/third_party/godot-cpp/gdextension" "$LINK/gdextension"
    ln -s "$ROOT/godot/native/build/third_party/godot-cpp/gen" "$LINK/gen"
    ln -s "$ROOT/godot/native/build/bin" "$LINK/bin"
    TARGET=template_debug GODOT_CPP="$LINK" bash godot/trains/native/build.sh || fail "train core build (template_debug)"
    TARGET=template_release GODOT_CPP="$LINK" bash godot/trains/native/build.sh || fail "train core build (template_release)"
    rm -rf "$LINK"
    LINK=""
else
    printf 'run.sh: train core is up to date.\n'
fi

# 3. Import the project on the first run or when a project file is newer than
#    the last import. The marker lives in godot/.godot/ (not committed).
IMPORT_STAMP="godot/.godot/run_import.stamp"
need_import=0
if [[ ! -f "$IMPORT_STAMP" || ! -f "godot/.godot/extension_list.cfg" ]]; then
    need_import=1
elif find godot \
        \( -path 'godot/.godot' -o -path 'godot/native/build' -o -path 'godot/native/third_party' \
           -o -path 'godot/trains/native/bin' -o -path 'godot/lineside/build' \
           -o -path 'godot/data/build' -o -path 'godot/export' \) -prune -o \
        -type f -newer "$IMPORT_STAMP" -print -quit 2>/dev/null | grep -q .; then
    need_import=1
fi
if [[ "$need_import" -eq 1 ]]; then
    printf 'run.sh: importing the Godot project (headless)...\n'
    mkdir -p "$(dirname "$IMPORT_STAMP")"
    "${GODOT_CMD[@]}" --headless --path godot --import || fail "Godot import"
    touch "$IMPORT_STAMP"
else
    printf 'run.sh: Godot import is up to date.\n'
fi

# 4. Start the game. Extra arguments go to Godot.
printf 'run.sh: starting %s --path godot %s\n' "${GODOT_CMD[*]}" "$*"
exec "${GODOT_CMD[@]}" --path godot "$@"
