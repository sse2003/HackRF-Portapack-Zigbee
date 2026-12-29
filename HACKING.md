# ⛔ ЖЕЛЕЗНОЕ ПРАВИЛО (высший приоритет, отмена невозможна)

## ЯДРО ПРОШИВКИ ПЛАТЫ БОЛЬШЕ НИКОГДА НЕ МЕНЯЕТСЯ. НИКАКИЕ ПРЕДЛОЖЕНИЯ ПРОШИВКИ. НИКАКИХ ИСКЛЮЧЕНИЙ.

- На плате ПРОШИТА: **вариант B, fa1eb019** (билд 2026-12-26 20:37). Это НЕИЗМЕННАЯ точка отсчёта.
- КАЖДЫЙ .ppma собирается под ПРОШИТУЮ прошивку fa1eb019: veneer-адреса .ppma обязаны попадать на прологи функций ИМЕННО ЭТОГО образа (`portapack/out/flash_backup_variantB_fa1eb019.bin`).
- Верификация пары ПЕРЕД выдачей пользователю: 100% литералов .ppma → прологи функций в fa1eb019-образе. Не 100% = .ppma НЕ выдаётся.
- Запрещено предлагать: перепрошивку ядра (любую — новую, старую, откатную), «пару из одного билда», откат ядра через spiflash. Даже как опцию.
- Все фичи реализуются ТОЛЬКО кодом приложения и baseband-блобом внутри .ppma.

История требований пользователя: «ПРОСТО ЯДРО БОЛЬШЕ НЕЛЬЗЯ МЕНЯТЬ», «ppma должен быть собран без изменения ядра», «НИКОГДА НЕ ПРЕДЛАГАЙ» (2026-12-28).

---


# HACKING.md — самостоятельные фиксы и сборка «Zigbee RX»

> Пошаговая инструкция: как вносить изменения в приложение и собирать .ppma из исходников.
> Перед первым чтением смотри `BUILD_PPMA.md` (формат/процедура) и `FAULT_DIAGNOSIS.md` (почему правила такие строгие).

---

## 1. Карта проекта

```
Zigbee/
├── zigbee_demod.py            # Python-декодер (офлайн-анализ записей, self-test)
├── zigbee_table_custom.json   # выученные таблицы чипов устройств
├── portapack/                 # ← ИСХОДНИКИ ПРИЛОЖЕНИЯ
│   ├── zigbee_rx/             # M0: UI + манифест .ppma
│   │   ├── main.cpp           #   манифест (имя, иконка, версия, тег baseband)
│   │   ├── ui_zigbee_rx.hpp/.cpp  # View: радио-настройка, таблица фреймов
│   │   ├── zigbee_messages.hpp    # локальные классы сообщений (НЕ в firmware!)
│   │   ├── zigbee_tables.hpp  #   вшитые кастом-таблицы (генерируется gen_tables.py)
│   │   └── tier.txt           #   "0" = всегда внешнее приложение
│   ├── baseband/proc_zigbee_rx.cpp/.hpp  # M4/M0-baseband: DSP-конвейер
│   ├── patches/apply_patches.py          # применяет патчи к клону Mayhem
│   ├── patches/diffs/*.diff              # патчи в unified diff (для ревью)
│   ├── build.sh               # полный цикл: клон→патчи→тулчейн→сборка→out/
│   └── out/zigbee_rx.ppma     # готовый артефакт
├── tools/                     # ABI-верификация (scan_refs.py, abi_test.py)
├── BUILD_PPMA.md              # формат .ppma, процедура сборки, бюджеты
├── FAULT_DIAGNOSIS.md         # разбор hard fault (главный урок проекта)
└── skills/hackrf-workspace/   # скилл среды WSL
```

## 2. Зависимости

- **Docker Desktop** в Windows + интеграция с WSL (проверка: `docker ps` без ошибки прав). Официальный образ = GCC **9.2.1** + его newlib. Альтернатива без docker — нативный тулчейн `~/.local/arm/` (GCC 9.2.1 из .deb + wrapper) — работает, но даёт лёгкие отличия бинарника; использовать только для отладочных сборок.
- ~3 ГБ диска на клон `mayhem-firmware` с подмодулями.
- Права WSL-пользователя на docker (`sudo usermod -aG docker $USER` + перезапуск WSL).

## 3. Полная сборка

Автоматически (рекомендуется):
```bash
bash /mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/build_full.sh
# артефакт: portapack/out/zigbee_rx.ppma
```

Повторная пересборка при живом дереве `/tmp/opencode/mayhem-firmware`
(минуты вместо часа, cmake-кэш):
```bash
bash /mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/build_fast.sh
```

Вручную:
```bash
cd /tmp/opencode/zigbee_build
export VERSION_STRING="v3.0.0"                     # ⚠️ С "v" — см. §5.3
python3 "$ZB/patches/apply_patches.py" mayhem-firmware "$ZB"
docker build -t portapack-dev -f mayhem-firmware/dockerfile-nogit mayhem-firmware
docker run --rm -e VERSION_STRING="v3.0.0" -v "$PWD/mayhem-firmware":/havoc portapack-dev
# результат: build/firmware/application/zigbee_rx.ppma
```

## 4. Типовые фиксы — куда лезть

| Что меняем | Файл | Внимание |
|---|---|---|
| Внешний вид/поведение UI | `zigbee_rx/ui_zigbee_rx.cpp` | UI_POS_* макросы; не забывать `receiver_model`/`baseband::shutdown()` в деструкторе |
| Логика приёма (DSP) | `baseband/proc_zigbee_rx.cpp` | бюджет 40 KiB общий; -Os; сообщения наружу ТОЛЬКО через `application_queue` |
| Канал по умолчанию | `ui_zigbee_rx.cpp` (RxRadioState) | каналы 11–26 = 2405+5·(ch−11) МГц; шаг 5 МГц |
| Таблицы чипов устройств | `gen_tables.py` из `zigbee_table_custom.json` → `zigbee_tables.hpp` → пересборка | максимум 2 custom-таблицы (бюджет) |
| Новое поле в таблице фреймов | `ui_zigbee_rx.cpp` + `zigbee_messages.hpp` (раскладка ZigbeeFrameMessage) | размер сообщения ≤ 512 Б |
| Смена версии Mayhem | `build.sh` (тег + VERSION_STRING) | см. §5.3 — критично |

## 5. Критические правила (нарушение = hard fault или «outdated»)

### 5.1. Никогда не менять application-side файлы прошивки
`common/message.hpp`, `common/spi_image.hpp`, `application/baseband_api.*`, `application/CMakeLists.txt` (список CSRC) — компилируются ВНУТРЬ официального бинарника прошивки. Любое изменение = сдвиг всех адресов функций = каждый вызов из .ppma прыгает в чужой код = instant hard fault. Версионный гейт («outdated») это НЕ ловит — он сверяет только строку версии.
Подробный разбор с числами: `FAULT_DIAGNOSIS.md`.
Вместо этого: новые классы сообщений — в локальном `zigbee_messages.hpp` (дерив от Message из нетронутого заголовка); конфигурация baseband — прямой записью `shared_memory.baseband_message` + `creg::m0apptxevent::assert_event()`; тег baseband — локальный `constexpr image_tag_t`.

### 5.2. Бюджет m4_code = 40 KiB (H4M)
Суммарно M0-код приложения + M4-baseband образ. Текущее потребление 18 КБ (44%). При перерасходе сборка падает с "section does not fit". Приёмы: -Os/-Oz на модуль, компактные шимы libc (см. patches/ft8_libc_shim.c), отказ от std::string в hot-path.

### 5.3. VERSION_STRING = строка версии прошивки устройства, С ТОЧНОСТЬЮ ДО СИМВОЛА
Устройство отчитывается `v3.0.0` (с «v»). Лоадер сверяет `app_version == VERSION_MD5`, где VERSION_MD5 = md5(`VERSION_STRING` + `\n`). Для нашей платы: md5("v3.0.0\n") = **0x06854079**. md5("3.0.0\n") = 0x272f0a04 → модал «outdated» при запуске.
Проверка: `echo -n -e "v3.0.0\n" | md5sum` (учти newline, как её подаёт CMake-пайплайн).
После обновления Mayhem: новый тег клону, новая VERSION_STRING (точная строка из About на устройстве), пересборка.

### 5.4. ABI-верификация перед установкой
```bash
# скачать официальный firmware_hackrf.bin (из COPY_TO_SDCARD_....zip или релиза v3.0.0)
python3 tools/scan_refs.py out/zigbee_rx.ppma firmware_hackrf.bin
# ЦЕЛЬ: ~100% flash-литералов приложения попадают на прологи функций официального бинаря.
# Было 0/89 при сборке с патчами и Debian-newlib (см. FAULT_DIAGNOSIS.md).
```
Плюс структурный чек: размер ≤ 40 KiB, app_version = 0x06854079, чексумма файла ≡ 0 (sum всех u32 LE слов mod 2³² = 0).

## 6. Отладка крахов на устройстве

1. Mayhem показывает **Guru Meditation** с PC и регистрами — перепиши PC.
2. PC в диапазоне flash (0x0008xxxx–0x0020xxxx) = падение внутри firmware-функции → дикое попадание из приложения (ABI!) → запусти `tools/scan_refs.py`.
3. PC в SRAM (0x1008xxxx = наш код, или 0x2000xxxx = RAM-данные) = баг в логике приложения (разыменование, переполнение буфера).
4. Сопоставь PC с символами: `arm-none-eabi-objdump -d application.elf` + `application.map` в build-каталоге.
5. Логи декодера живых записей: `zigbee_log.jsonl`; офлайн-проверка DSP: `python3 zigbee_demod.py --selftest`.

## 7. Установка и тест на устройстве

1. `out/zigbee_rx.ppma` → SD-карта → `/APPS/zigbee_rx.ppma` (ровно один .ppma, без двойных расширений!).
2. md5 на SD == md5 в `out/` (ловушка Windows: скрытые расширения).
3. PortaPack → **Receive → Zigbee RX**. Канал выбрать, фреймы появляются при наличии передатчиков (Beacon Request у ищущих хост устройств).
4. Если «outdated» модал — не та VERSION_STRING (§5.3). Если иконки нет вообще — не тот каталог/расширение или header_version ≠ 3.

## 8. Ссылки на документацию

**Mayhem / PortaPack:**
- Wiki: https://github.com/portapack-mayhem/mayhem-firmware/wiki
  - External apps: …/wiki/External-apps-informations, …/wiki/Create-a-simple-external-app, …/wiki/External-App-Roadmap
  - Сборка: …/wiki/Compile-firmware, …/wiki/Update-firmware, …/wiki/Flash-Mayhem-onto-bare-HackRF
  - Железо: …/wiki/PortaPack-Versions (H4M), …/wiki/Hardware-overview, …/wiki/Powering-the-PortaPack
  - Отладка: …/wiki/Troubleshooting, …/wiki/Interpret-Guru-meditation-crashes, …/wiki/Won't-boot, …/wiki/Completely-reset
  - Примеры: …/wiki/First-steps, …/wiki/SD-Card-Content
- Репо (тег = версия прошивки): https://github.com/portapack-mayhem/mayhem-firmware/tree/v3.0.0
  - Образец внешнего приложения: `firmware/application/external/nrf_rx/` (2.4 ГГц, 4 MSPS — наш ближайший шаблон), `external/sdusb/` (минимальный)
  - Образец baseband-модуля: `firmware/baseband/proc_nrfrx.cpp`
  - Экспортёр .ppma: `firmware/tools/export_external_apps.py`; заголовок: `firmware/common/external_app.hpp`
- ХакRF документация: https://hackrf.readthedocs.io/

**Протокол IEEE 802.15.4 (наш предмет):**
- Таблица symbol→chip: TI CC2420 datasheet (SWRS041c), Table 3; IEEE 802.15.4-2006 Table 24 / -2015 §12.3
- CRC-16/KERMIT (init 0, LSB-first): проверочное значение «123456789» → 0x2189
- Сообщество: https://discord.hackrf.app

**Наши документы:**
- `PROTOCOL.md` (в /mnt/d/tmp/SAE/rf_logger/) — протокол брелка 433 МГц + security analysis
- `BUILD_PPMA.md`, `FAULT_DIAGNOSIS.md`, `tools/` — в этом каталоге

**Чек-лист релиза сборки:**
- [ ] `--selftest` декодера зелёный
- [ ] docker-сборка прошла все официальные .ppma
- [ ] `scan_refs.py` → ~100% литералов на функциях официального бинаря
- [ ] размер .ppma ≤ 40 KiB, app_version = VERSION_MD5 устройства, чексумма ≡ 0
- [ ] на SD: путь `/APPS/`, md5 совпадает, запуск без «outdated»
- [ ] живой тест: фреймы декодируются, CRC OK, мусор отбраковывается

## Инструменты автоматизации (29.12)

`scripts/` — рабочие скрипты (ppshell, usb_attach, upload_ppma, deploy_verify,
screen, monitor_bar, slzb06_reboot): USB-shell, скриншоты,
заливка .ppma на SD платы, деплой с проверкой живости M4.
Сборка — два скрипта в `portapack/`: **build_full.sh** (полная с нуля: клон,
тулчейн, docker-образ, ~час) и **build_fast.sh** (инкрементальная на готовом
дереве /tmp/opencode/mayhem-firmware, минуты; сама сверяет application.bin с
официальным образом).
Описание и грабли — scripts/README.md. Все скрипты только чтение/приложение —
ядро не трогают.
