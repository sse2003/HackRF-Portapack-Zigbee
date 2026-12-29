@echo off
setlocal
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - screen shot

rem === Скриншот экрана платы (ASCII-превью + raw в /tmp/opencode/screen.raw) ===
rem Делегирует в WSL. Плата в режиме Mayhem UI.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

echo === Скриншот экрана платы ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 screen.py"
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
