#!/usr/bin/env bash
# Build the "Zigbee RX" external app (.ppma) for PortaPack H4M / Mayhem v3.0.0.
#
# Native path (no docker required):
#   1. clone mayhem-firmware @ v3.0.0 (shallow, with submodules)
#   2. copy app sources + apply firmware patches (portapack/patches/apply_patches.py)
#   3. generate zigbee_tables.hpp from zigbee_table_custom.json (optional custom tables)
#   4. fetch ARM GCC 9.2.1 into ~/.local (no root needed) and build lz4 if missing
#   5. cmake + make -> application target -> zigbee_rx.ppma (M0 app + bundled M4 baseband)
#
# Environment overrides:
#   REPO_DIR, BUILD_DIR, OUT_DIR, TOOLCHAIN_DIR, VERSION_STRING, JOBS
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"          # .../portapack
ROOT="$(cd "$HERE/.." && pwd)"                                # project root

TAG="v3.0.0"
# NB: the official v3.0.0 release binaries carry app_version = 0x06854079,
# which is md5("v3.0.0\n") as computed by the CMake md5 pipeline. The loader
# gate compares the .ppma's app_version against the firmware's value, so the
# VERSION_STRING must be exactly "v3.0.0" (verified against the official
# COPY_TO_SDCARD release ppma headers).
VERSION_STRING="${VERSION_STRING:-v3.0.0}"
export VERSION_STRING
REPO_DIR="${REPO_DIR:-$HERE/mayhem-firmware}"
BUILD_DIR="${BUILD_DIR:-$HERE/build}"
OUT_DIR="${OUT_DIR:-$HERE/out}"
JOBS="${JOBS:-$(nproc)}"
TOOLCHAIN_URL="https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2019q4/gcc-arm-none-eabi-9-2019-q4-major-x86_64-linux.tar.bz2"
TOOLCHAIN_DIR="${TOOLCHAIN_DIR:-$HOME/.local/arm/gcc-arm-none-eabi-9-2019-q4-major}"
LZ4_DIR="${LZ4_DIR:-$HOME/.local/src/lz4-1.9.4}"

mkdir -p "$OUT_DIR" "$HOME/.local/bin"

log() { echo "[zigbee-build] $*"; }

# ---------------------------------------------------------------- 1. repo
if [ ! -d "$REPO_DIR/.git" ]; then
    log "cloning mayhem-firmware $TAG (shallow + submodules) ..."
    git clone --depth 1 --branch "$TAG" --single-branch \
        --recurse-submodules --shallow-submodules \
        https://github.com/portapack-mayhem/mayhem-firmware.git "$REPO_DIR"
else
    log "using existing repo at $REPO_DIR"
    (cd "$REPO_DIR" && git submodule update --init --recursive --depth 1)
fi

# ---------------------------------------------------------------- 2. tables + sources + patches
log "generating zigbee_tables.hpp"
python3 "$HERE/gen_tables.py"

log "copying sources and applying firmware patches"
python3 "$HERE/patches/apply_patches.py" "$REPO_DIR" "$HERE"

# ---------------------------------------------------------------- 3. toolchain (GCC 9.2.1, user-local, no root)
GCC_VER_OK() {
    "$1" --version 2>/dev/null | grep -q "9\.2\.1"
}

if ! GCC_VER_OK "$TOOLCHAIN_DIR/bin/arm-none-eabi-gcc" \
   && ! GCC_VER_OK "$TOOLCHAIN_DIR/usr/bin/arm-none-eabi-gcc"; then
    log "installing ARM GCC 9.2.1 toolchain (no root) -> $TOOLCHAIN_DIR"
    mkdir -p "$(dirname "$TOOLCHAIN_DIR")"
    TARBALL="$(dirname "$TOOLCHAIN_DIR")/gcc-arm-none-eabi-9-2019-q4-major.tar.bz2"
    # path A: official tarball from ARM (may be blocked by DNS/firewall)
    if curl -L --fail -o "$TARBALL" "$TOOLCHAIN_URL" 2>/dev/null && [ -s "$TARBALL" ]; then
        mkdir -p "$TOOLCHAIN_DIR"
        tar -xjf "$TARBALL" --strip=1 -C "$TOOLCHAIN_DIR"
        rm -f "$TARBALL"
    else
        # path B: exact same GCC 9.2.1 (9-2019-q4) from Ubuntu focal .debs,
        # extracted user-space with wrapper scripts (no root required)
        rm -f "$TARBALL"
        log "ARM download unavailable - installing from Ubuntu focal .debs"
        mkdir -p /tmp/opencode/debs
        D=/tmp/opencode/debs
        BASE=http://archive.ubuntu.com/ubuntu
        PKGS="
            pool/universe/g/gcc-arm-none-eabi/gcc-arm-none-eabi_9-2019-q4-0ubuntu1_amd64.deb
            pool/universe/b/binutils-arm-none-eabi/binutils-arm-none-eabi_2.34-4ubuntu1+13ubuntu1_amd64.deb
            pool/universe/n/newlib/libnewlib-arm-none-eabi_3.3.0-0ubuntu1_all.deb
            pool/universe/n/newlib/libnewlib-dev_3.3.0-0ubuntu1_all.deb
            pool/universe/libs/libstdc++-arm-none-eabi/libstdc++-arm-none-eabi-newlib_9-2019-q4-0ubuntu1+12build2_all.deb
            pool/main/i/isl/libisl22_0.22.1-1_amd64.deb
            pool/main/m/mpclib3/libmpc3_1.1.0-1_amd64.deb"
        for f in $PKGS; do
            n="$(basename "$f")"
            [ -s "$D/$n" ] || curl -L --fail -o "$D/$n" "$BASE/$f"
            dpkg -x "$D/$n" "$TOOLCHAIN_DIR"
        done
        # wrapper scripts: add newlib/C++ include paths, specs dir and libisl22 loader path
        W="$TOOLCHAIN_DIR-wrappers"
        mkdir -p "$W"
        NB="$TOOLCHAIN_DIR/usr/lib/arm-none-eabi/newlib"
        CINCS="-B $NB/ -B $TOOLCHAIN_DIR/usr/lib/arm-none-eabi/bin/ -isystem $TOOLCHAIN_DIR/usr/include/newlib"
        CPINCS="-B $NB/ -B $TOOLCHAIN_DIR/usr/lib/arm-none-eabi/bin/ -isystem $TOOLCHAIN_DIR/usr/include/newlib/c++/9.2.1 -isystem $TOOLCHAIN_DIR/usr/include/newlib/c++/9.2.1/arm-none-eabi -isystem $TOOLCHAIN_DIR/usr/include/newlib"
        printf '#!/bin/bash\nexport LD_LIBRARY_PATH="%s/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"\nexec "%s/usr/bin/arm-none-eabi-gcc" %s "$@"\n' \
            "$TOOLCHAIN_DIR" "$TOOLCHAIN_DIR" "$CINCS" > "$W/arm-none-eabi-gcc"
        printf '#!/bin/bash\nexport LD_LIBRARY_PATH="%s/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"\nexec "%s/usr/bin/arm-none-eabi-g++" %s "$@"\n' \
            "$TOOLCHAIN_DIR" "$TOOLCHAIN_DIR" "$CPINCS" > "$W/arm-none-eabi-g++"
        chmod +x "$W/arm-none-eabi-gcc" "$W/arm-none-eabi-g++"
    fi
fi

if [ -x "$TOOLCHAIN_DIR/bin/arm-none-eabi-gcc" ]; then
    export PATH="$TOOLCHAIN_DIR/bin:$PATH"
elif [ -x "$TOOLCHAIN_DIR/usr/bin/arm-none-eabi-gcc" ]; then
    export PATH="$TOOLCHAIN_DIR-wrappers:$TOOLCHAIN_DIR/usr/bin:$PATH"
else
    log "ERROR: arm-none-eabi-gcc 9.2.1 not installed"
    exit 1
fi
export LD_LIBRARY_PATH="$TOOLCHAIN_DIR/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
arm-none-eabi-gcc --version | head -1

# ---------------------------------------------------------------- 4. lz4 (needed for baseband.img)
if ! command -v lz4 >/dev/null 2>&1; then
    if [ ! -x "$HOME/.local/bin/lz4" ]; then
        log "building lz4 from source -> $HOME/.local/bin/lz4"
        mkdir -p "$(dirname "$LZ4_DIR")"
        curl -L --fail -o /tmp/opencode/lz4.tar.gz \
            https://github.com/lz4/lz4/archive/refs/tags/v1.9.4.tar.gz
        mkdir -p "$LZ4_DIR"
        tar -xzf /tmp/opencode/lz4.tar.gz --strip=1 -C "$LZ4_DIR"
        make -C "$LZ4_DIR" -j"$JOBS" >/dev/null
        cp "$LZ4_DIR/lz4" "$HOME/.local/bin/lz4"
    fi
    export PATH="$HOME/.local/bin:$PATH"
fi
command -v lz4 >/dev/null 2>&1 || {
    log "ERROR: no lz4 available and it could not be built (missing system dependency)"
    exit 1
}

# ---------------------------------------------------------------- 5. build
log "configuring cmake (tier 0, VERSION_STRING=$VERSION_STRING)"
# NB: do NOT set CMAKE_BUILD_TYPE: Mayhem manages optimization flags itself
# (-Os per app). CMake's Release appends -O3 AFTER -Os, inflating every image
# and overflowing the budgets.
cmake -S "$REPO_DIR" -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE="" >/dev/null

log "building application target (-j$JOBS); ppma export runs post-build"
make -C "$BUILD_DIR" application -j"$JOBS" \
    || log "WARNING: make reported failures (possibly unrelated official apps); continuing"

# ---------------------------------------------------------------- 6. collect artifacts
PPMA_SRC="$BUILD_DIR/firmware/application/zigbee_rx.ppma"
if [ ! -f "$PPMA_SRC" ]; then
    log "ERROR: $PPMA_SRC was not produced; check build log above"
    exit 1
fi
cp "$PPMA_SRC" "$OUT_DIR/zigbee_rx.ppma"
APP_BYTES=$(stat -c%s "$BUILD_DIR/firmware/application/external_app_zigbee_rx.himg" 2>/dev/null || echo '?')
M4_BYTES=$(stat -c%s "$BUILD_DIR/firmware/baseband/PZBX.bin" 2>/dev/null || echo '?')
PPMA_BYTES=$(stat -c%s "$OUT_DIR/zigbee_rx.ppma")
log "OK: $OUT_DIR/zigbee_rx.ppma ($PPMA_BYTES bytes)"
log "    M0 app code: $APP_BYTES bytes, M4 baseband image: $M4_BYTES bytes (budget: 40960 total)"
TOTAL=$((APP_BYTES + M4_BYTES))
if [ "$TOTAL" -gt 40960 ]; then
    log "ERROR: m4_code budget exceeded ($TOTAL > 40960)"
    exit 1
fi
