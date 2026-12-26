#!/usr/bin/env bash
# Build the "Zigbee RX" external app (.ppma) for PortaPack H4M / Mayhem v3.0.0.
#
# STOCK-COMPAT build path (docker, official GNU ARM 9-2019-q4-major toolchain):
#   1. clone mayhem-firmware @ v3.0.0 (shallow, with submodules)
#   2. gen_tables.py  (custom chip tables -> zigbee_tables.hpp)
#   3. apply_patches.py  (copies app sources; ONLY baseband CMakeLists changes)
#   4. docker build  (toolchain tarball is bundled in portapack/docker/, no
#      network access required)
#   5. docker run make application  -> all .ppma files incl. zigbee_rx
#   6. verify structure + copy to portapack/out/zigbee_rx.ppma
#
# Environment overrides:
#   REPO_DIR, BUILD_DIR, OUT_DIR, IMAGE, VERSION_STRING, JOBS
#
# NOTE: VERSION_STRING MUST be "v3.0.0" - the stock firmware reports its
# version as "v3.0.0" and the loader compares app_version = md5("v3.0.0\n")
# = 0x06854079 (verified against the official release .ppma headers).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"          # .../portapack
ROOT="$(cd "$HERE/.." && pwd)"                                # project root

TAG="v3.0.0"
VERSION_STRING="${VERSION_STRING:-v3.0.0}"
export VERSION_STRING
REPO_DIR="${REPO_DIR:-$HERE/mayhem-firmware}"
BUILD_DIR="${BUILD_DIR:-$REPO_DIR/build}"                     # inside the tree: docker entrypoint cds there
OUT_DIR="${OUT_DIR:-$HERE/out}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
IMAGE="${IMAGE:-portapack-dev}"

mkdir -p "$OUT_DIR"

log() { echo "[zigbee-build] $*"; }

# ---------------------------------------------------------------- 1. repo
if [ ! -d "$REPO_DIR/.git" ]; then
    log "cloning mayhem-firmware $TAG (shallow + submodules) ..."
    git clone --depth 1 --branch "$TAG" --single-branch \
        --recurse-submodules --shallow-submodules \
        https://github.com/portapack-mayhem/mayhem-firmware.git "$REPO_DIR"
else
    log "using existing repo at $REPO_DIR"
    (cd "$REPO_DIR" && git submodule update --init --recursive --depth 1 >/dev/null 2>&1 || true)
fi

# ---------------------------------------------------------------- 2. tables + sources + patches
log "generating zigbee_tables.hpp"
python3 "$HERE/gen_tables.py"

log "copying sources and applying firmware patches"
python3 "$HERE/patches/apply_patches.py" "$REPO_DIR" "$HERE"

# ---------------------------------------------------------------- 3. docker image (toolchain bundled, offline)
DOCKER_CTX="$HERE/docker"
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    log "building docker image $IMAGE (official ARM 9-2019-q4-major tarball bundled)"
    CTX="$BUILD_DIR.dockerctx"
    mkdir -p "$CTX"
    cp "$DOCKER_CTX/Dockerfile.toolchain" "$CTX/Dockerfile"
    cp "$DOCKER_CTX/docker-entrypoint.sh" "$CTX/docker-entrypoint.sh"
    cp "$DOCKER_CTX/gcc-arm-none-eabi.tar.bz2" "$CTX/gcc-arm-none-eabi.tar.bz2"
    docker build -t "$IMAGE" -f "$CTX/Dockerfile" "$CTX"
else
    log "docker image $IMAGE already present"
fi

# ---------------------------------------------------------------- 4. build inside docker
log "building firmware + all .ppma (-j$JOBS, VERSION_STRING=$VERSION_STRING)"
log "NB: zigbee_rx.ppma pairs with firmware_hackrf.bin FROM THIS SAME BUILD."
log "    A .ppma built from a modified tree will NOT work on the stock firmware"
log "    (LTO re-partitioning shifts internal function addresses)."
docker run --rm -e VERSION_STRING="$VERSION_STRING" \
    -v "$REPO_DIR":/havoc "$IMAGE" make firmware -j"$JOBS" \
    || log "WARNING: make reported failures (check above); continuing if artifacts exist"

# ---------------------------------------------------------------- 5. verify + collect
PPMA="$BUILD_DIR/firmware/application/zigbee_rx.ppma"
FWBIN="$BUILD_DIR/firmware/portapack-mayhem-firmware.bin"
[ -f "$FWBIN" ] || FWBIN="$BUILD_DIR/firmware/firmware_hackrf.bin"

VERIFY="$HERE/patches/verify_ppma.py"

# single retry: a -j4 export race can embed a not-yet-rewritten PZBX.bin
build_ppma() {
    rm -f "$PPMA"
    docker run --rm -e VERSION_STRING="$VERSION_STRING" \
        -v "$REPO_DIR":/havoc "$IMAGE" make application.bin -j"$JOBS" >/dev/null 2>&1
}

if ! python3 "$VERIFY" "$PPMA" "$BUILD_DIR/firmware/baseband/PZBX.bin"; then
    log "ppma/pzbx pairing mismatch - rebuilding application.bin once"
    build_ppma
    python3 "$VERIFY" "$PPMA" "$BUILD_DIR/firmware/baseband/PZBX.bin" || {
        log "ERROR: ppma verification failed after rebuild"
        exit 1
    }
fi

if [ ! -f "$PPMA" ]; then
    log "ERROR: $PPMA was not produced"
    exit 1
fi
cp "$PPMA" "$OUT_DIR/zigbee_rx.ppma"
if [ -f "$FWBIN" ]; then
    cp "$FWBIN" "$OUT_DIR/firmware_hackrf.bin"
    log "copied matching firmware: $OUT_DIR/firmware_hackrf.bin ($(stat -c%s "$OUT_DIR/firmware_hackrf.bin") bytes)"
    log "IMPORTANT: flash THIS firmware for zigbee_rx.ppma to work (they are ABI-paired)."
fi

APP_BYTES=$(stat -c%s "$BUILD_DIR/firmware/application/external_app_zigbee_rx.himg" 2>/dev/null || echo '?')
M4_BYTES=$(stat -c%s "$BUILD_DIR/firmware/baseband/PZBX.bin" 2>/dev/null || echo '?')
PPMA_BYTES=$(stat -c%s "$OUT_DIR/zigbee_rx.ppma")

log "OK: $OUT_DIR/zigbee_rx.ppma ($PPMA_BYTES bytes)"
log "    M0 app: $APP_BYTES bytes, M4 baseband (PZBX.bin): $M4_BYTES bytes"

python3 - "$OUT_DIR/zigbee_rx.ppma" "$BUILD_DIR/firmware/baseband/PZBX.bin" <<'EOF'
import struct, sys
d = open(sys.argv[1], 'rb').read()
pzbx = open(sys.argv[2], 'rb').read()
mem, entry, hv, ver = struct.unpack_from('<IIII', d, 0)
name = d[16:32].split(b'\0')[0].decode()
tag = d[76:80]
m4off, = struct.unpack_from('<I', d, 80)
app, m4 = d[84:84+m4off], d[84+m4off:-4]
csum, = struct.unpack_from('<I', d, len(d)-4)
s = sum(struct.unpack_from('<I', d, i)[0] for i in range(0, len(d)-4, 4)) & 0xFFFFFFFF
ok = True
def chk(cond, label):
    global ok
    print(('OK  ' if cond else 'FAIL') + ' ' + label)
    ok = ok and cond
chk(hv == 3, 'header_version == 3')
chk(ver == 0x06854079, f'app_version == 0x06854079 (got 0x{ver:08X})')
chk(name == 'Zigbee RX', f'app_name == "Zigbee RX" (got {name!r})')
chk(tag == b'PZBX', 'm4_app_tag == PZBX')
chk(m4off % 4 == 0 and m4off == len(app), 'm4_app_offset == app part length')
chk(m4 == pzbx, 'bundled baseband blob == PZBX.bin byte-for-byte')
chk(mem == 0x10080000 + len(pzbx), f'memory_location == 0x10080000+len(baseband)')
chk(len(app)+len(m4) <= 40960, f'm4_code budget: {len(app)+len(m4)}/40960')
chk((s + csum) & 0xFFFFFFFF == 0, 'checksum sum == 0')
sys.exit(0 if ok else 1)
EOF
if [ $? -ne 0 ]; then
    log "ERROR: ppma verification failed"
    exit 1
fi
log "done."
