# scripts/ — инструменты работы с платой (появились 29.12)

Общая библиотека: `ppshell.py` (USB-serial shell, как hackrf.app: команды
screenframeshort / appstart / fopen-fwb / sysinfo / button / touch).

## Запуск из Windows (двойной клик по .cmd — делегирует в WSL)

| Лаунчер | Что делает |
|---|---|
| `deploy.cmd` | полный цикл: заливка out/zigbee_rx.ppma → ребут → appstart → проверка M4 |
| `upload.cmd` | заливка на SD: двойной клик = стандартный файл, или **перетащить .ppma** на иконку |
| `screen.cmd` | скриншот экрана платы |
| `monitor.cmd` | монитор бегунка/телеметрии (спросит длительность) |
| `usb_attach.cmd` | подключить плату к WSL (usbipd attach) |

Сборка — в `portapack/`: `build_fast.cmd` (минуты), `build_full.cmd` (~час).
Python-скрипты запускаются в WSL всегда: `/dev/ttyACM0` и pyserial существуют
только там; для .py напрямую — из WSL (`python3 scripts/deploy_verify.py`).

## Железное правило
Ядро прошивки платы НЕ меняется и НЕ прошивается — никогда. Скрипта прошивки
ядра здесь НЕТ СОЗНАТЕЛЬНО. «Установка» = копирование .ppma на SD-карту платы
(файл в /APPS/), ядро остаётся официальным Mayhem v3.0.0.

## Скрипты

| Скрипт | Что делает |
|---|---|
| `usb_attach.py [busid]` | usbipd attach PortaPack -> /dev/ttyACM0 (плата в Mayhem UI) |
| `upload_ppma.py [file] [sdpath]` | копирование .ppma на SD платы (fwb-протокол, как hackrf.app) |
| `deploy_verify.py [file]` | полный цикл: заливка -> reboot -> appstart -> проверка живости M4 (телеметрия) -> скриншоты счётчиков/версии |
| `screen.py [y0 y1 x0 x1]` | скриншот экрана: raw в /tmp/opencode/screen.raw + ASCII-превью (1:1 фрагмент или весь экран 1:4) |
| `monitor_bar.py [сек]` | монитор бегунка уровня + телеметрии M4 (живость) раз в ~4 с, кадры в /tmp/opencode/mbar_NN.raw |
| `slzb06_reboot.py` | перезагрузка SLZB-06 (мост координатора, 192.168.1.121). **Только по явной просьбе пользователя** (требует ввода YES) |
| `ppshell.py` | общая библиотека (shell, grab, upload, reboot, appstart, m4_lit) |

Сборка перенесена в `portapack/` (см. HACKING.md §3):
- `portapack/build_full.sh` — полная сборка с нуля (клон дерева, docker-образ, ~час);
- `portapack/build_fast.sh` — быстрая инкрементальная пересборка на готовом дереве (минуты) + ОБЯЗАТЕЛЬНАЯ побайтовая сверка application.bin с официальным образом.

## Ключевые знания в коде (не потерять)

1. **Плата в Mayhem UI** = USB 1d50:6018 (COM5); HackRF Mode (6089) — для
   hackrf_transfer/libhackrf. Переключение: Utilities -> HackRF -> HackRF Mode
   на устройстве. Обратно в Mayhem: кнопка RESET.
2. **Shell**: открывается автоматически при открытии CDC-порта (DTR/RTS нужны).
   Команда = строка + \r; приглашение `ch> `; большинство команд отвечают `ok`.
3. **Скриншот**: `screenframeshort` (ASCII, 1 байт/пиксель = RGB 2 бита/канал
   +32, строки по 240 + \r\n; 320 строк). Экран 240x320.
4. **Кнопки** (inject): 1=Right 2=Left 3=Down 4=Up 5=OK 6=DFU 7/8=энкодер;
   `touch x y`; `keyboard hex`. Аккорды (Left+Down=Home) инжектом
   последовательных команд НЕ воспроизводятся (нужно одновременное нажатие).
5. **Файлы**: `unlink` -> `fopen` -> `fseek 0` -> `fwb <N>` + N байт бинарно
   -> `fclose`; проверка `filesize`/`crc32` (у Mayhem свой алгоритм CRC32,
   НЕ совпадающий с zlib — сверять побайтовым frb-чтением!).
6. **appstart <callname>**: callname приложения (не заголовок): наш — `zigbee_rx`.
7. **Экран**: координаты 240x320; системные иконки (батарея/часы/SD) занимают
   правый верхний угол Y0..16 X~176..240 — свои виджеты туда не класть.
8. **Телеметрия нашего приложения** (строка B/N/P/A/L/F/M): живость M4 видна по
   многозначному числу после B (B0 = M4 не запустился/не шлёт статус).

## Частые грабли (уже наступали)

- `usbipd bind` требует администратора Windows (UAC-запрос при
  powershell Start-Process -Verb RunAs).
- После `reboot` платы порт /dev/ttyACM0 исчезает и появляется — нужен
  повторный `usbipd attach` и повторный `appstart`.
- pkill -f "строка" убивает собственный heredoc-скрипт, если строка есть
  в его коде. Использовать `fuser -k /dev/ttyACM0`.
- `cmd(s, ...)` — НЕ забывать первый аргумент s (порт).
