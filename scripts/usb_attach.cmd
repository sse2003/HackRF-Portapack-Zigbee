@echo off
setlocal
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - usb attach

rem === Подключение PortaPack к WSL (usbipd attach -> /dev/ttyACM0) ===
rem Плата должна быть включена и в режиме Mayhem UI (USB 1d50:6018).
rem При первом подключении порт может запросить usbipd bind (запрос админа Windows).

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

echo === Подключение платы к WSL ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 usb_attach.py"
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (
    echo === ПЛАТА ПОДКЛЮЧЕНА: /dev/ttyACM0 готов ===
) else (
    echo === ПОРТ НЕ ПОЯВИЛСЯ — плата включена? Mayhem UI? ===
)
echo.
pause
exit /b %RC%
