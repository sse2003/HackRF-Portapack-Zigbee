#!/bin/bash
# Быстрая ИНКРЕМЕНТАЛЬНАЯ пересборка приложения Zigbee RX (.ppma).
# ЯДРО ПРОШИВКИ ПЛАТЫ НЕ МЕНЯЕТСЯ И НЕ ПРОШИВАЕТСЯ (железное правило).
# Перед выдачей: побайтовая сверка application.bin с официальным образом
# (допустимы только байты __DATE__/__TIME__).
#
# Требует ГОТОВОЕ дерево сборки с тёплым cmake-кэшем (см. HACKING.md):
#   /tmp/opencode/mayhem-firmware (v3.0.0 + патчи) и docker-образ portapack-dev.
# Если дерева нет — используй build_full.sh (полная сборка с нуля, ~час).
#
# Usage: bash portapack/build_fast.sh

set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TREE=/tmp/opencode/mayhem-firmware

# --- самодиагностика: объясняем причину отказа, а не просто падаем ---
fail() { echo "ОШИБКА: $*" >&2; exit 1; }

[ "$(uname -s)" = "Linux" ] || fail "запускай из WSL (bash portapack/build_fast.sh), не из Windows-шелла"

if [ ! -d "$TREE/build" ]; then
    fail "нет дерева сборки $TREE с cmake-кэшем.
  Возможные причины: WSL перезапускался (очищает /tmp), либо дерево ещё не разворачивалось.
  Развернуть заново: portapack/build_full.sh (полный путь, ~час) — он клонирует и собирает всё."
fi
command -v docker >/dev/null || fail "docker не найден в PATH (WSL-интеграция Docker Desktop включена?)"
docker info >/dev/null 2>&1 || fail "docker не отвечает — запущен ли Docker Desktop на Windows?"
[ -f "$ROOT/portapack/zigbee_rx/zigbee_tables.hpp" ] || fail "нет portapack/zigbee_rx/zigbee_tables.hpp — сначала запусти gen_tables.py (или один раз portapack/build_full.sh)"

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
