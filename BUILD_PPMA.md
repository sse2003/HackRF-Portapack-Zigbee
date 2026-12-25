# Сборка внешнего приложения .ppma «Zigbee RX» для Mayhem v3.0.0 (PortaPack H4M)

> Ресёрч-отчёт (субагент, 2026-12-25). Устройство: H4M + HackRF One (pre-r6), прошивка v3.0.0 — подтверждено hackrf_info.

## 0. Факты о прошивке v3.0.0
- Тег v3.0.0: коммит `93e59c8`, «3.0 release (#3517)», 2026-12-23.
- Сборка для H4M = дефолтная «HackRF» (отдельной сборки H4M нет, платформа определяется в рантайме).
- `VERSION_MD5` для официальной v3.0.0 = **0x272f0a04** (md5 строки "3.0.0", первые 8 hex).
- Проверка: `echo -n "3.0.0" | md5sum | head -c 8` → `272f0a04`.

## 1. Формат .ppma
Плоский бинарник (не ELF), собирается `firmware/tools/export_external_apps.py` из `application.elf`:
- Заголовок `application_information_t` (см. `firmware/common/external_app.hpp`): memory_location (патчится скриптом), externalAppEntry, header_version (=0x00000003 на v3.0.0), app_version (=VERSION_MD5), app_name[16], bitmap_data[32] (иконка 16×16 1bpp), icon_color, menu_location, desired_menu_position, m4_app_tag (@76), m4_app_offset (@80).
- Затем M0-код приложения: линкуется на фейковый адрес `0xADB00000` (регион ≤32 KiB), скрипт патчит R_ARM_ABS32 на реальный адрес SRAM.
- `m4_app_offset` ≠ 0 → несжатый M4-baseband образ (build/firmware/baseband/<TAG>.bin), лоадер копирует в начало `m4_code`.
- В конце: checksum — инвертированная сумма всех 32-битных слов (сумма файла ≡ 0).

## 2. Бюджеты (жёсткие)
- Link-регион приложения ≤ **32 KiB**.
- **m4_code = 40 KiB на LPC4320 (H4M)**: M0-код приложения + bundled M4-baseband ВМЕСТЕ. 64 KiB только на LPC4330 (H4M Pro).
- app_name ≤ 16 байт с NUL; иконка ровно 32 байта.

## 3. Сборка (docker, GCC 9.2.1 — обязательно)
```bash
git clone --recurse-submodules https://github.com/portapack-mayhem/mayhem-firmware.git
cd mayhem-firmware
git checkout v3.0.0                      # коммит 93e59c8
git submodule update --init --recursive
docker build -t portapack-dev -f dockerfile-nogit .
mkdir build
docker run --rm -e VERSION_STRING=3.0.0 -v "$PWD":/havoc portapack-dev
# H4M Pro добавил бы: -DBOARD=PRALINE (нам НЕ нужно)
# Результат: build/firmware/application/<имя>.ppma -> SD: /APPS/<имя>.ppma
```
- GCC 9.2.1 (dockerfile ставит 9-2019-q4-major). GCC 13 — раздутый код, может не влезть в 40 KiB.
- Внешние исходники: без LTO, с `-fno-ipa-cp -fno-ipa-sra -fno-partial-inlining`.
- `tier.txt` = `0` (всегда внешнее, как у sdusb).
- `external.cmake`: добавить .cpp в EXTCPPSRC и имя в EXTAPPLIST. Сборка — единый ELF с прошивкой: правки API (новое сообщение, новый baseband-тег) вносятся в те же исходники.

## 4. Свой baseband-модуль Zigbee RX (обязателен)
M0-приложение НЕ может получать raw-сэмплы 4 MSPS — DSP обязан жить в M4-baseband модуле, наружу только фреймы через `shared_memory.application_queue`.
1. `firmware/common/spi_image.hpp`: `constexpr image_tag_t image_tag_zigbee_rx{'P','Z','B','X'};`
2. `firmware/baseband/CMakeLists.txt` (секция AFTER THIS LINE … external on all tiers):
   ```cmake
   set(MODE_CPPSRC proc_zigbee_rx.cpp)
   DeclareTargets(PZBX zigbee_rx)
   ```
   → BASEBAND_EXTERNAL_IMAGES, авто-прикрепление к .ppma.
3. `firmware/common/message.hpp`: `ZigbeeRxConfigureMessage` + `Message::ID::ZigbeeFrame`.
4. `baseband_api.hpp/.cpp`: `baseband::set_zigbee_rx(...)` (по образцу set_nrf).

## 5. Шаблон приложения (образцы на v3.0.0)
- `external/sdusb` — минимальный (main.cpp + tier.txt=0)
- `external/nrf_rx` — **основной образец**: 2.4 ГГц, 4 MSPS RX (ui_nrf_rx.hpp)
- `external/tetra_rx` — сложный DSP-приёмник
- baseband: `proc_nrfrx.cpp` — execute(buffer_c8_t) → декимация → дискриминатор → application_queue.push; on_message для конфигурации; main() c EventDispatcher

Скелет main.cpp:
```cpp
extern "C" {
__attribute__((section(".external_app.app_zigbee_rx.application_information"), used))
application_information_t _application_information_zigbee_rx = {
    (uint8_t*)0x00000000,                          // memory_location — патчится
    ui::external_app::zigbee_rx::initialize_app,
    CURRENT_HEADER_VERSION,                        // 0x00000003
    VERSION_MD5,                                   // 0x272f0a04
    "Zigbee RX",                                   // ≤16 байт
    { ...32 байта иконки... },
    ui::Color::cyan().v,
    app_location_t::RX,
    -1,
    portapack::spi_flash::image_tag_zigbee_rx,     // {'P','Z','B','X'}
    0x00000000,                                    // m4_app_offset — заполнит скрипт
};
}
```
Скелет View (обязательная уборка!):
```cpp
ZigbeeRxView(NavigationView& nav) {
    baseband::run_image(portapack::spi_flash::image_tag_zigbee_rx);
    baseband::set_zigbee_rx(...);
    add_children({...});
    receiver_model.enable();
}
~ZigbeeRxView() { receiver_model.disable(); baseband::shutdown(); }
MessageHandlerRegistration message_handler_frame{
    Message::ID::ZigbeeFrame, [this](Message* p){ /* обновить таблицу */ }};
```
UI: `RecentEntriesTable` (recent_entries.hpp) для таблицы фреймов; позиционирование макросами `UI_POS_*`.

## 6. Радио-параметры
- `RxRadioState{2405e6, 4e6, 4e6, Mode::SpectrumAnalysis}`; 4 MSPS валидны (oversample ×4 → АЦП 16 MSPS).
- Аудио не нужно (`audio::output::start()` опустить).

## 7. Совместимость (ABI, гейты лоадера)
1. `header_version` ≠ 0x00000003 → приложение не показывается ВООБЩЕ.
2. `app_version` ≠ VERSION_MD5 прошивки → серая иконка, модал «outdated». **Каждый релиз Mayhem ломает все сторонние .ppma** — SDK-исходники = точный тег прошивки, VERSION_STRING = строка версии.
3. Неверная чексумма → тихий отказ.

## 8. Риски проекта
1. **40 KiB**: M0-UI + M4-DSP вместе — главный риск. DSP компактно (-Os, FIR-тапсы из dsp_fir_taps.hpp); check_fits уронит сборку при перерасходе.
2. Версионный замок: обновление Mayhem → пересборка из нового тега.
3. Своя VERSION_STRING (git-hash) = несовместимость с официальной прошивкой.
4. Константы вида 0xADxxxxxx в данных → WARNING патчера адресов, не использовать.
5. GCC ≠ 9.2.1 → риск неработоспособности.

## 9. Зависимости нашей машины
- Docker (x86_64) в WSL — dockerfile-nogit; либо arm-none-eabi-gcc 9.2.1 (Ubuntu 22.04 в репозитории 10.3.1 — НЕ та версия, риск).
- Подмодули mayhem-firmware — ~несколько ГБ при клоне.

## Источники
Wiki: External apps informations · Create a simple external app · Compile firmware · External App Roadmap · PortaPack Versions (H4M).
Репо tag v3.0.0: external/sdusb, external/nrf_rx (4 MSPS), external/tetra_rx, external.cmake, external_app.hpp, spi_image.hpp, export_external_apps.py, ui_external_items_menu_loader.cpp, memory_map.hpp, baseband/CMakeLists.txt, proc_nrfrx.cpp, receiver_model.hpp, baseband_api.hpp, oversample.hpp, dockerfile-nogit.
Сообщество: https://blog.hawktesters.com/rookremote-on-off-keying-for-to-portapack-hackrf/
