@echo off
setlocal enabledelayedexpansion
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - bar/telemetry monitor

rem === Монитор бегунка уровня и телеметрии M4 (раз в ~4 с) ===
rem Делегирует в WSL. Плата в режиме Mayhem UI, приложение zigbee_rx запущено.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

set "SECS="
set /p SECS="Длительность мониторинга в секундах [Enter = 100]: "
if "!SECS!"=="" set "SECS=100"

echo.
echo === Мониторинг !SECS! с (bar%% + телеметрия M4) ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 monitor_bar.py !SECS!"
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
