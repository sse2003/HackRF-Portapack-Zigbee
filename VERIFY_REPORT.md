# Проверка гипотезы «вариант A невозможен» (Zigbee RX .ppma на стоковой Mayhem v3.0.0)

**Дата проверки:** 2026-12-26  
**Проверяемая гипотеза:** внешнее `.ppma`-приложение Zigbee RX, требующее новых классов сообщений и
нового baseband-образа, принципиально не может работать на нетронутой официальной прошивке
v3.0.0; возможен только вариант B (перепрошивка + `.ppma` из той же сборки).  
**Ограничение:** устройство **не перепрошивалось** ни на одном шаге; тест на устройстве с официальной
прошивкой не выполнялся. Устройство осталось на варианте B.

## Итог

**Гипотеза опровергнута на уровне сборки, ABI и легального механизма загрузки.** Найдена
конфигурация варианта A:

- `verify_artifacts/application.bin` — `700540` Б, md5 `34c71d54c1729d6ac12371b37b2182f4`;
- `verify_artifacts/zigbee_rx.ppma` — `17836` Б, md5 `c87c2908547a57c80e10fc9f14535d26`.

Ключевое исправление — одна строка в `firmware/application/external/zigbee_rx/ui_zigbee_rx.cpp`:

```diff
-        field_channel.options().emplace_back(to_string_dec_uint(ch), ch);
+        field_channel.options().emplace_back(
+            OptionsField::option_t{to_string_dec_uint(ch), static_cast<int32_t>(ch)});
```

В собранном `application.bin` все инструкции и все загрузочные данные `.data` **байт-в-байт совпадают
с официальной v3.0.0**. Отличаются только 5 байт в строках даты/времени сборки (`__DATE__`/`__TIME__`
из `shell.cpp`, input-секция `.rodata._ZL8cmd_info...str1.1`); они не относятся к коду или ABI.
`zigbee_rx.ppma` проходит 100 % проверку адресов/венеров против официального бинаря и штатно
принимается штатным загрузчиком `.ppma`.

| Критерий гипотезы | Результат | Комментарий |
|---|---|---|
| (a) `application.bin ≠ official` хотя бы 1 байтом в исполняемых секциях | **Не подтверждается по сути** | Различий в инструкциях и `.data` нет. 5 отличий — только строки даты/времени в `.rodata` input-секции (см. оговорку ниже). |
| (b) `scan_refs` / `abi_verify` < 100 % | **Не подтверждается** | 80/80 венеров ведут на существующие стоковые символы, 80/80 имеют совпадающее 32-байтное окно; 230/230 flash-подобных слов (173 выровненных) имеют совпадающее 32-байтное окно; 0 расхождений. |
| (c) Нет легального механизма доставки `.ppma` на сток | **Не подтверждается** | Штатный загрузчик принимает файл по `header_version=3`, `app_version=0x06854079`, checksum=0; bundled baseband `PZBX` загружается в RAM через штатный fallback `run_image`; новых ID/заголовков прошивки не требуется. |

**Оговорка про устройство:** строгий критерий опровержения в документе гипотезы включает тест на
устройстве. Он не выполнен из-за запрета перепрошивать устройство (сейчас на нём вариант B, а не
официальная v3.0.0). Таким образом, статическая/сборочная/ABI-часть доказательства полная, но
физический прогон варианта A на официальной прошивке остаётся непроверенным.

---

## 1. Сохранённые артефакты (не доверять общему build-дереву)

Общее дерево `/tmp/opencode/zigbee_build/mayhem-firmware` после 21:20 менялось параллельным
агентом (исходники и `application.bin`/`.ppma` в нём уже другие). Проверка выполнена по сохранённым
неизменным копиям, продублированным в проект:

| Файл | Размер | MD5 | SHA-256 |
|---|---:|---|---|
| `verify_artifacts/zigbee_rx.ppma` | 17836 | `c87c2908547a57c80e10fc9f14535d26` | `32a0b777c1f2ce3284dd1231ebf719f0e54a738f79d0a15ed73f82ba58e88005` |
| `verify_artifacts/application.bin` | 700540 | `34c71d54c1729d6ac12371b37b2182f4` | `5def11cb3ba602f9ec869eeee7f332e32157f9ace85a7ce283846ae4921b4cba` |
| `verify_artifacts/clean_application.bin` | 700540 | `e03a6053a73213c6d729d6bae71787ce` | `b14f2d8d19674fe911898c840fb06a7c9cf2cb21b37429b3e66e00aa1defac21` |
| `portapack/out/flash_backup_pre_zigbee.bin` (официальная v3.0.0) | 1048576 | `68fd5ebc3550626a6316019a5ee8f789` | `73a11ffa81a38d2fc665b60f346077fafc9955503bdedeebba30cb7050e9a07c` |

Официальный файл — это тот же образ, что и `/tmp/opencode/v3fw/firmware/firmware_hackrf.bin`
(md5 `68fd5ebc...`). В проекте `portapack/out/firmware_hackrf.bin` (md5 `fa1eb019...`) и
`portapack/out/zigbee_rx.ppma` (md5 `2fd64a1b...`) относятся к варианту B и **не** использовались
как эталон.

Проверка воспроизводится командой:

```bash
cd /mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee
python3 tools/verify_variant_a.py
```

Скрипт `tools/verify_variant_a.py` — новая независимая проверка, исправляющая баги старых
`tools/abi_verify.py` и `tools/scan_refs.py` (нечётные Thumb-литералы, нижняя граница сканирования
`0x80000`, из-за которой терялся `baseband::run_image` на `0x74d0c`, устаревший `m4_off=5288`,
неверный путь к официальному файлу).

Полный список 80 венеров с именами стоковых символов — в `verify_artifacts/veneers.txt`.

---

## 2. Критерий (a): `application.bin` vs официальная v3.0.0

Сравнение `verify_artifacts/application.bin` с первыми `700540` байтами официального
`firmware_hackrf.bin` (ровно загрузочный образ приложения до `_textend = 0xab07c`):

```
diff bytes: 5
offsets:   0xa3186, 0xa31a9, 0xa31ab, 0xa31ac, 0xa31af
official:  "Dec 23 2026\0"   "17:03:46\0"
variant A: "Dec 26 2026\0"   "16:50:49\0"
```

Все остальные `700535` байт идентичны. Эти строки формируются макросами `__DATE__`/`__TIME__` в
`shell.cpp` (`cmd_info`: `chprintf(chp, "Build time: ...", __DATE__, " - ", __TIME__)`) и лежат в
input-секции `.rodata._ZL8cmd_infoP20BaseSequentialStreamiPPc.str1.1` (по `clean_map.txt`:
`0xa2ee8`, размер `0x2c9`, конец `0xa31b1`).

**Тонкость формулировки:** в map/ELF этого линкеровочного скрипта все `.rodata.*` input-секции
объединены в output-секцию `.text` с флагом `AX` (`readelf -S`: `.text` `0x448..`). Поэтому если
критерий (a) понимать буквально как «любой отличающийся байт в output-секции `.text`», то эти 5
байт формально попадают в `.text`. Но это не исполняемые инструкции и не ABI: все байты кода
(`.text.*` input-секции инструкций) и весь загрузочный образ `.data` идентичны официальным.
Смещение `0xa3186` находится внутри строкового литерала, а не в коде. Для гипотезы это не даёт
блокиратора; более того, (b) и (c) опровергаются независимо.

Для сравнения: чистая сборка без zigbee (`clean_application.bin`) отличается от официальной ровно
теми же 5 байтами даты/времени (`Dec 26 2026` / `16:22:47`). То есть 5 байт — артефакт времени
сборки, не связанный с добавлением приложения.

### Почему раньше расходился код (причина «сдвига LTO/ABI»)

В исходной версии `ui_zigbee_rx.cpp` вызов

```cpp
field_channel.options().emplace_back(to_string_dec_uint(ch), ch);
```

инстанцировал weak-шаблон `std::vector<std::pair<std::string,long>>::_M_realloc_insert<
..., unsigned char&>`, отсутствующий в стоковой прошивке. Он попадал в общий `.text` (0x118 байт)
и `.rodata` (0x1a байт) из объектного файла внешнего приложения, сдвигая последующий код/адреса.
Замена на явный `OptionsField::option_t{..., static_cast<int32_t>(ch)}` использует уже существующую
в стоке инстанциацию для `std::pair<std::string,long>` и полностью устраняет лишний код:
`application.bin` становится 700540 байт и совпадает с официальным во всём, кроме timestamp-строк.
Никакие заголовки прошивки (`message.hpp`, `spi_image.hpp`, `baseband_api.*` и т. п.) не менялись;
в дереве изменены только `firmware/application/external/external.cmake` (добавление исходников
приложения) и `firmware/baseband/CMakeLists.txt` (цель `PZBX`), а новые классы сообщений и тег
`PZBX` объявлены локально в заголовках самого zigbee-приложения/baseband.

---

## 3. Критерий (b): ABI-проверка `.ppma` против официального бинаря

### 3.1. Контейнер `.ppma`

```
len = 17836 = 84 (header) + 5520 (app) + 12228 (bundled PZBX baseband) + 4 (checksum)
memory_location = 0x10082fc4 = 0x10080000 + 12228
externalAppEntry = 0x10083019 = memory_location + 0x54 + 1 (Thumb)
header_version = 3
app_version = 0x06854079 = int(md5("v3.0.0\n").hexdigest()[:8], 16)
app_name = "Zigbee RX", menu_location = RX (1), desired_position = -1
m4_app_tag = "PZBX", m4_app_offset = 0x15e4 = 5604
m4 payload md5 = 610878cf78a94f42f7150b03915a7724 (совпадает с PZBX.bin на момент сборки)
checksum word = 0xcc0e5f6d; sum32 всех 4459 32-битных слов = 0x00000000
```

`5604 + 12228 = 17832 <= 40960` (размер `m4_code` для non-PRALINE/HACKRF_ONE), загрузчик
`export_external_apps.py` такой размер пропускает. Штатный `.ppma`-загрузчик считает checksum по
всем скопированным байтам (app-часть + baseband-часть + checksum-слово) и сравнивает с
`EXT_APP_EXPECTED_CHECKSUM = 0`; сумма равна 0, проверка проходит.

### 3.2. Венеры (все внешние вызовы)

В app-части найдено 80 стабов вида
`01b4 0248 8446 01bc 6047 00bf` + 32-битный литерал. Все 80:

- имеют нечётный (Thumb) литерал, `target = literal & ~1`;
- ведут на **точное начало символа** в `clean_map.txt` (80 уникальных целей);
- имеют 32-байтное окно в официальном `firmware_hackrf.bin`, совпадающее с окном в собранном
  `application.bin` (0 расхождений).

Примеры ключевых целей:

| Венер (offset в .ppma) | Цель | Символ |
|---|---:|---|
| `0x0f2c` | `0x76cd8` | `ui::OptionsField::OptionsField(...)` |
| `0x0fcc` | `0x8afd4` | `memset` |
| `0x105c` | `0x70880` | `baseband::shutdown()` |
| `0x107c` | `0x74d0c` | `baseband::run_image(image_tag_t, bool)` |
| `0x13dc` | `0x38e78` | `std::vector<std::pair<std::string,long>>::_M_realloc_insert<...>` |
| источник `0x74d0d` | `0x74d0c` | литерал в `0x1088`, вызов `run_image` с тегом `PZBX` и `enforce_core_sync=true` |

Дополнительно консервативный скан: все 230 32-битных слов в app-части (на всех байтовых
смещениях; из них 173 4-выровненных), похожих на адрес в диапазоне кода/данных стокового
приложения `[0x448, 0xab07c)`, имеют 32-байтное окно, совпадающее с официальным
`application.bin`: **230/230, 0 расхождений**. Прямые `BL` внутри app-кода (189 шт.) все ведут
внутрь загружаемого app-образа; наружу — только через проверенные венеры.

Вызов `baseband::run_image` в сохранённом `application.bin` дизассемблирован: в `ZigbeeRxView`
конструкторе тег `PZBX` (`0x58425a50`) кладётся на стек и вызывается венер `0x107c` с `r1=1`
(`enforce_core_sync=true`). Деструктор вызывает венер `0x105c` (`baseband::shutdown`).

### 3.3. M4 baseband-образ

Bundled-образ `PZBX` (12228 Б, md5 `610878cf...`) — самостоятельный M4-образ, собранный со
стоковыми baseband-исходниками и `proc_zigbee_rx.cpp`, без ссылок на M0 flash-функции. При
запуске он попадает в `0x10080000` и выполняется с `M4MEMMAP=0x10080000`; в `EventDispatcher::run()`
(`firmware/baseband/event_m4.cpp:63`) выставляется `shared_memory.set_baseband_ready()` до входа в
цикл событий, поэтому `run_image(..., enforce_core_sync=true)` не упадёт в `Baseband Sync Fail`.

---

## 4. Критерий (c): легальный механизм загрузки на официальной прошивке

### 4.1. Штатный `.ppma`-загрузчик

1. `ExternalItemsMenuLoader::load_external_items()` показывает `.ppma` в меню, если
   `header_version == CURRENT_HEADER_VERSION (3)` и `VERSION_MD5 == application_information.app_version`.
   У нас `3` и `0x06854079`; в официальном `firmware_hackrf.bin` есть строка `v3.0.0` и константа
   `0x06854079` (смещения `0x15120` и `0x168d8`). `md5("v3.0.0\n")[:8] = 06854079`.
2. `run_external_app()` читает 84-байтный `application_information_t`, проверяет имя файла,
   копирует `file[0 : m4_app_offset]` в `memory_location = 0x10082fc4`, затем
   `copy_bundled_baseband()` копирует `file[m4_app_offset : EOF]` в `m4_code = 0x10080000`
   (12228 Б baseband + 4 Б checksum; последние 4 байта перезаписывают первый word RAM-копии
   заголовка по адресу `0x10082fc4`, который кодом не используется — код начинается с `+0x54`).
3. Checksum, посчитанный загрузчиком по скопированным данным, равен `0 == EXT_APP_EXPECTED_CHECKSUM`.
4. `m4_set_bundled_reloader(reload_bundled_baseband)` регистрирует reloader и ставит
   `bundled_intact = true`.
5. Вызывается `application_information.externalAppEntry(nav)` = `0x10083019` →
   `ui::external_app::zigbee_rx::initialize_app(nav)` → `nav.push<ZigbeeRxView>()`.

### 4.2. `baseband::run_image` на официальном бинаре

Официальный `firmware_hackrf.bin` дизассемблирован по адресам `0x74d0c` (`run_image`) и `0x70640`
(`m4_init`); код совпадает с исходниками `baseband_api.cpp`/`core_control.cpp`:

- Таблица образов SPI flash начинается с `_textend = 0xab07c`. В официальном бинаре в ней 20
  чанков: `PAFT, PBTR, PBTT, PAMA, PCAP, PSON, PFSR, PFSK, PMTX, PNFM, POOK, PPO2, PRDS, PREP,
  PSPE, PWFM, PSGD, PWTH, PFUT, HRF1` (терминатор на `0xfecf8`). Тега `PZBX` нет ни в таблице, ни
  в файле (`PZBX` отсутствует).
- `m4_init(PZBX, m4_code, false)` проходит цепочку, не находит тег и возвращает `false`.
- В `run_image` вызывается инлайн-ветка `m4_restore_bundled()`: `bundled_reloader != nullptr`, но
  `bundled_intact == true`, поэтому повторное чтение с SD не требуется; затем
  `m4_init_prepared(0x10080000, false)` пишет `M4MEMMAP = 0x10080000` и `RESET_CTRL = 1<<13`,
  сбрасывая M4 на RAM-образ.
- Устанавливается `baseband_image_running = true`, включается `m4txevent`, и при
  `enforce_core_sync=true` до 3 секунд ждётся `shared_memory.baseband_ready`. Наш M4-образ
  выставляет его в `EventDispatcher::run()`, так что ожидание завершается успешно, без
  `"Baseband Sync Fail"`.

Таким образом, никакой перепрошивки/патча официального бинаря не требуется: официальная
прошивка сама предоставляет и загрузчик `.ppma`, и fallback для bundled baseband.

### 4.3. Использование слота `Message::ID = 58` (открытый вопрос №4)

Стоковый `Message::ID` заканчивается `LrptRxBlock = 168`, `MAX = 169`; `MessageHandlerMap::send()`
отбрасывает `id >= MAX`, массив имеет размер 169. `58 < 169`, поэтому сообщения проходят.

- **M0-подписчики `BlePacket` (id 58) в стоке:** только три view-класса:
  - `BLECommView` — `firmware/application/apps/ble_comm_app.hpp:181`;
  - `BLERxView` — `firmware/application/apps/ble_rx_app.hpp:424`;
  - `ODIDAppView` — `firmware/application/external/odid_rx/odid_app.hpp:213`.
  Других `MessageHandlerRegistration`/обработчиков на `BlePacket`/id 58 в `firmware/application` и
  `firmware/common` нет. `FSKRxConfigure = 58` — это сообщение M0→M4, M0-обработчика для него нет.
- `MessageHandlerRegistration` — член view-класса: конструктор вызывает
  `message_map.register_handler()` (паника `MsgDblReg` при уже занятом слоте), деструктор —
  `unregister_handler()`. `NavigationView::pop()` вызывает `free_view()` до `pop_back()`, т. е.
  предыдущий view уничтожается и снимает регистрацию. Запуск внешнего приложения идёт из меню,
  поэтому одновременно с `ZigbeeRxView` ни `BLERxView`, ни `BLECommView`, ни `ODIDAppView` не
  существуют; слот 58 свободен. Наш `ZigbeeRxView` регистрирует на 58 свой `MessageHandlerRegistration`
  (`ui_zigbee_rx.hpp:142`).
- **M4:** `EventDispatcher::on_message()` обрабатывает по id только `Shutdown` (id 5), все
  остальные id передаёт активному `baseband_processor->on_message()` (`event_m4.cpp`). Пока запущен
  наш образ, активен `ZigbeeRxProcessor`, который распознаёт id 58 и копирует конфигурацию; стоковый
  `FSKRxProcessor` в этот момент не запущен.
- **Передача данных:** конфиг идёт через штатный mailbox `shared_memory.baseband_message` +
  `creg::m0apptxevent::assert_event()`; телеметрия/кадры M4→M0 идут через штатную очередь
  `shared_memory.application_queue` (`MessageQueue` ёмкостью 2048 Б, `Message::MAX_SIZE = 512`).
  `ZigbeeFrameMessage` — 152 Б, `ZigbeeRxConfigureMessage` — меньше 512 Б, оба проходят
  `static_assert(sizeof(T) <= Message::MAX_SIZE)`.
- **Побочный эффект/риск:** если когда-либо в будущем одновременно с Zigbee RX окажется живым
  другой обработчик id 58 (BLE/ODID), его `MessageHandlerRegistration` либо вызовет `MsgDblReg`, либо
  получит чужой тип сообщения. В текущей архитектуре PortaPack это невозможно: приложения
  взаимоисключающи по экрану; но это единственная семантическая плата за переиспользование слота 58.

---

## 5. Ответы на открытые вопросы из `VARIANT_A_HYPOTHESIS.md`

1. **Природа 5 байт:** это `__DATE__`/`__TIME__` в строковых литералах `shell.cpp`, input-секция
   `.rodata._ZL8cmd_info...str1.1`, а не код. Поэтому байтовый тест кода достоверен; все инструкции
   и `.data` совпадают с официальным бинарём.
2. **Механизм сдвига:** не LTO-партиционирование как таковое, а появление отсутствующей в стоке
   weak-инстанциации `_M_realloc_insert<pair<string,long>, unsigned char&>` из внешнего TU. Замена
   на `OptionsField::option_t{string, int32_t}` устраняет лишний символ; код снова совпадает
   байт-в-байт.
3. **Лазейка для варианта A:** да — локальные структуры сообщений внутри zigbee-приложения/baseband
   без изменения `message.hpp`, переиспользование свободного слота `Message::ID = 58` (дубль
   `BlePacket`), локальный тег `PZBX`, которого нет в SPI flash, и штатный bundled-baseband fallback
   через `.ppma` + `baseband::run_image`.
4. **Краевой случай слота 58:** полный список стоковых подписчиков и анализ выше (раздел 4.3):
   три BLE/ODID view-обработчика, взаимоисключающие по жизненному циклу; M4-маршрутизация
   не зависит от значения id, кроме `Shutdown`.

---

## 6. Ограничения и остаточный риск

- **Тест на устройстве не проводился:** устройство не перепрошивалось, сейчас на нём вариант B.
  Утверждение «вариант A работает на официальной v3.0.0» подтверждено сборкой, побайтовым
  сравнением, проверкой всех венеров/литералов и разбором кода загрузчика/`run_image` официального
  бинаря, но не физическим запуском на официальной прошивке. Для полного соблюдения критерия
  «100 % ABI + тест на устройстве» потребуется отдельно проверить сохранённый `zigbee_rx.ppma` на
  устройстве с официальной v3.0.0 (без изменения прошивки — только файл на SD), что по условию
  текущей задачи не делалось.
- **Метастабильность /tmp:** `/tmp/opencode/variant_a_verify/` может быть очищен; проверенные
  артефакты скопированы в `verify_artifacts/` внутри проекта.
- **Параллельная работа:** общее дерево `/tmp/opencode/zigbee_build/mayhem-firmware` после
  21:20 менялось другим агентом; его текущие `application.bin`/`zigbee_rx.ppma` к данной проверке
  отношения не имеют. Никакие файлы в общем дереве и в `portapack/out` не перезаписывались.

## 7. Файлы проверки

- `tools/verify_variant_a.py` — воспроизводимый скрипт всех статических проверок.
- `verify_artifacts/zigbee_rx.ppma`, `verify_artifacts/application.bin`,
  `verify_artifacts/clean_application.bin` — проверенные артефакты варианта A.
- `verify_artifacts/veneers.txt` — все 80 венеров сохранённого `.ppma` с именами стоковых символов.
- `portapack/out/flash_backup_pre_zigbee.bin` — эталон официальной v3.0.0 (md5 `68fd5ebc...`).
