# Zigbee RX — внешнее приложение (.ppma) для PortaPack H4M / Mayhem v3.0.0

Приём и декодирование кадров IEEE 802.15.4 (Zigbee, 2.4 ГГц, OQPSK/MSK) в
реальном времени. DSP целиком живёт в M4-baseband модуле (`proc_zigbee_rx`,
порт проверенного офлайн-декодера `zigbee_demod.py`), M0-приложение показывает
таблицу кадров и счётчики OK/BAD.

## Строк-совместимость (главное)

Приложение собирается так, чтобы **работать на НЕИЗМЕНЁННОЙ официальной
прошивке v3.0.0**:

* application-образ прошивки НЕ патчится (message.hpp / spi_image.hpp /
  baseband_api / application CMakeLists — нетронутые);
* все сообщения, тег baseband-образа и таблицы чипов — ЛОКАЛЬНЫЕ файлы
  приложения (`zigbee_messages.hpp`, локальный constexpr-тег `PZBX`);
* конфиг M0→M4 шлётся напрямую через штатный механизм
  `shared_memory.baseband_message` + `creg::m0apptxevent` (как это делают
  firmware-функции `baseband::set_*`);
* каналы сообщений — свободный слот **Message::ID = 58** (в стоке он
  дублирован: FSKRxConfigure = BlePacket = 58; FSK RX не может быть открыт
  одновременно с Zigbee RX, поэтому слот свободен). Лоадер стока доставляет
  любой id < MAX в активный процессор M4, а `MessageHandlerMap` стока
  принимает 58;
* bundled baseband работает штатно: `m4_init()` не находит тег во flash →
  `m4_restore_bundled()` (лоадер регистрирует перезагрузчик) → запуск из RAM;
* сборка — **в docker с официальным GNU ARM 9-2019-q4-major** (GCC 9.2.1):
  любые обращения приложения к коду прошивки идут по адресам официального
  бинаря. Сборка другим тулчейном даёт смещённые адреса = wild jumps
  (диагноз: FAULT_DIAGNOSIS.md).

## Сборка

Требования: git, python3, **docker** (без прав root не обязательно).
Тарболл официального тулчейна `gcc-arm-none-eabi.tar.bz2` (9-2019-q4-major,
116 МБ) лежит в `portapack/docker/` — интернет для сборки образа не нужен.

```bash
cd portapack
./build.sh
```

build.sh:
1. клонирует `portapack-mayhem/mayhem-firmware` тег **v3.0.0**
   (`--depth 1 --recurse-submodules --shallow-submodules`);
2. генерирует `zigbee_tables.hpp` из `zigbee_table_custom.json`
   (до 2 custom-таблиц чипов; без файла — только стандартная таблица IEEE);
3. применяет патчи (`patches/apply_patches.py`): копирует исходники
   (`external/zigbee_rx/`, `baseband/proc_zigbee_rx.*` + `zigbee_messages.hpp`)
   и добавляет **только** `DeclareTargets(PZBX zigbee_rx)` в baseband
   CMakeLists (внешний образ на всех tier, -Os) + записи в external.cmake;
4. собирает docker-образ `portapack-dev` из `portapack/docker/` (ubuntu:noble
   + официальный тулчейн из приложенного тарболла);
5. `docker run make application` — собираются ВСЕ .ppma, включая
   `zigbee_rx.ppma` (экспорт проверяет бюджет m4_code);
6. копирует артефакт в `portapack/out/zigbee_rx.ppma` и прогоняет
   структурную верификацию (header_version=3, app_version=0x06854079,
   чексумма ≡ 0, blob == PZBX.bin, бюджет ≤ 40960).

## Установка (ВАЖНО — пара прошивка+ppma!)

`.ppma` линкуется в одном ELF с прошивкой; адреса вызываемых firmware-функций
зашиваются в .ppma при сборке. **Собранное из модифицированного дерева
приложение работает только с прошивкой ИЗ ТОГО ЖЕ ДЕРЕВА** (LTO-перекомпоновка
internal-функций при добавлении нового TU смещает адреса — проверено:
0/34 veneer-целей попадают на идентичные байты официальной прошивки).

Поэтому build.sh собирает **пару**:
* `out/zigbee_rx.ppma` → SD `/APPS/`;
* `out/firmware_hackrf.bin` → прошить через hackrf_spiflash_write
  (`hackrf_spiflash_write -w firmware_hackrf.bin`) или DFU.

Прошивает пользователь самостоятельно (build.sh ничего не прошивает).
После прошивки пары приложение появляется в разделе **Receive** (иконка «Z»,
cyan) и полностью работоспособно. На стоковой v3.0.0 прошивке этот .ppma
давать hard fault (вариант A технически невозможен: см. FAULT_DIAGNOSIS.md).

## Использование

* **CH 11..26** — выбор канала Zigbee (2405–2480 МГц, шаг 5 МГц); частотное
  поле синхронизировано с каналом (ручной ввод частоты подстроит канал).
* Гейны RF/LNA/VGA — как в остальных RX-приложениях (VGA сильно влияет на
  декодирование: начинайте с VGA ~34–40 dB для ближних передатчиков).
* Таблица: время (HH:MM), канал, длина PSDU (байты, включая 2 FCS), CRC
  OK/BAD, первые 6 байт кадра (FCF, seq, PAN…). Счётчики OK/BAD; **Clear**.
* Кастомные таблицы чипов: `zigbee_table_custom.json` (формат
  zigbee_demod.py, ключ `tables[].words`) вшивается при сборке — до 2
  таблиц; доставляются в M4 через `ZigbeeRxConfigureMessage` (слот 58).

### Как это работает (кратко)

1. Дискриминатор `angle(z[k+1]·conj(z[k]))` (Q12, LUT-atan2) — у MSK это чип
   ±π/4 + константа CFO.
2. Тактовый поиск: сетка {0, 0.5, 1, 1.5} сэмпла (2 сэмпла на чип); при
   вспышке (детектор огибающей) делается снимок кольцевого буфера 4096
   сэмплов и сканируется преамбула (8×символ 0) + SFD (0xA7) + длина.
3. CFO оценивается по среднему дискриминанта на преамбуле (коррекция
   вычитанием; сбалансированные ±1 шаблоны и так отбрасывают константу).
4. Деспрединг: скользящая корреляция 32-чипового окна, argmax |corr| —
   автоматически покрывает и инверсию спектра (аналог «flip» в референсе).
5. Кадр → `ZigbeeFrameMessage` (слот 58) → таблица на M0.
6. CRC-16/KERMIT (poly 0x8408, init 0): остаток по PSDU+FCS должен быть 0.

## ABI-замечания

* `.ppma` собирается из исходников точного тега **v3.0.0** и с
  `VERSION_STRING=v3.0.0`. Официальный релиз несёт
  `app_version = 0x06854079` = md5("v3.0.0\n") из пайплайна CMake — build.sh
  использует ровно эту строку (проверено по заголовкам .ppma официального
  релиза). Любое другое значение даст серую иконку/модал «outdated».
* **Обновление прошивки Mayhem ⇒ пересборка .ppma из нового тега** (версионный
  гейт по design не проверяет бинарную совместимость).
* Тулчейн — только официальный ARM 9-2019-q4-major (GCC 9.2.1). Сборка другим
  тулчейном (например Debian-newlib) смещает раскладку flash → wild jumps.
* Наше дерево добавляет приложение В КОНЕЦ списков EXTCPPSRC/EXTAPPLIST:
  весь код до нашей вставки сохраняет официальную раскладку, поэтому
  официальные .ppma остаются валидны для сборки этого же дерева.

## Ограничения

* Бюджет **m4_code = 40 KiB (H4M/LPC4320)**: M0-код + M4-baseband вместе
  (наш вариант: ~5 КБ + ~13 КБ ≪ 40 КБ). build.sh верифицирует.
* Слот сообщений 58 общий с FSK RX (сток-дубль): одновременно они не
  работают; после закрытия FSK RX перезапустите Zigbee RX.
* Первый кадр после старта приложения может быть пропущен (калибровка такта).
* Кадры длиннее ~58 байт PSDU декодируются «живым» потоком; Beacon Request
  (9–13 байт) декодируется полностью из снимка буфера.
* RSSI/водопад не отрисовываются (сэкономлен RSSIThread).

## Файлы

```
portapack/
├── build.sh                     # docker-сборка (offline, тарболл приложен)
├── gen_tables.py                # zigbee_table_custom.json -> zigbee_tables.hpp
├── docker/
│   ├── Dockerfile.toolchain     # ubuntu:noble + официальный ARM 9-2019-q4-major
│   ├── docker-entrypoint.sh     # (из mayhem-firmware)
│   └── gcc-arm-none-eabi.tar.bz2# официальный тарболл тулчейна (116 МБ)
├── patches/
│   ├── apply_patches.py         # копии исходников + только baseband CMakeLists
│   └── diffs/                   # unified diff патчей (для ревью)
├── zigbee_rx/                   # M0 external app
│   ├── main.cpp                 # манифест + локальный тег PZBX
│   ├── ui_zigbee_rx.hpp/.cpp    # View: канал/частота, таблица, локальная
│   │                            # отправка конфига (mailbox M0->M4)
│   ├── zigbee_messages.hpp      # локальные сообщения (слот 58)
│   ├── zigbee_tables.hpp        # (генерируется) custom-таблицы
│   └── tier.txt                 # 0 = внешнее на всех tier
└── baseband/
    ├── proc_zigbee_rx.hpp/.cpp  # M4 DSP (дискриминатор/деспрединг/CRC)
    └── zigbee_messages.hpp      # копия локального заголовка сообщений
```

Патчи (apply_patches.py): только `baseband/CMakeLists.txt`
(`DeclareTargets(PZBX zigbee_rx)`, -Os) + записи в `external.cmake` +
копирование файлов. Application-образ прошивки не изменяется.
