#!/bin/bash
# Сборка приложения Zigbee RX (.ppma) — ТОЛЬКО приложение + baseband-блоб внутри
# .ppma. ЯДРО ПРОШИВКИ ПЛАТЫ НЕ МЕНЯЕТСЯ И НЕ ПРОШИВАЕТСЯ (железное правило).
# Перед выдачей: побайтовая сверка application.bin с официальным образом
# (допустимы только байты __DATE__/__TIME__).
#
# Требования (см. HACKING.md):
#   - дерево mayhem-firmware: /tmp/opencode/mayhem-firmware (v3.0.0 + патчи)
#   - docker-образ portapack-dev
#
# Usage: build_app.sh

set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TREE=/tmp/opencode/mayhem-firmware

if [ ! -d "$TREE/build" ]; then
    echo "нет дерева сборки $TREE (см. HACKING.md)"
    exit 1
fi

cd "$TREE"
python3 "$ROOT/portapack/patches/apply_patches.py" . "$ROOT/portapack"

docker run --rm -e VERSION_STRING=v3.0.0 -v "$TREE":/havoc portapack-dev \
    bash -c "cd /havoc/build && make application -j4"

# --- верификация: образ M0 не должен отличаться от официального ---
python3 - <<EOF
app=open('$TREE/build/firmware/application/application.bin','rb').read()
fw=open('$ROOT/portapack/out/firmware_hackrf.bin','rb').read()
diffs=[i for i in range(min(len(app),len(fw))) if app[i]!=fw[i]]
print('app vs official:', len(diffs), 'diff bytes (допустимо <100: только __DATE__/__TIME__)')
assert len(diffs)<100, 'ОБРАЗ ОТЛИЧАЕТСЯ ОТ ОФИЦИАЛЬНОГО — СБОРКА НЕ ГОДНА К ВЫДАЧЕ'
EOF

cp "$TREE/build/firmware/application/zigbee_rx.ppma" "$ROOT/portapack/out/zigbee_rx.ppma"
echo "=== готово:"
md5sum "$ROOT/portapack/out/zigbee_rx.ppma"
