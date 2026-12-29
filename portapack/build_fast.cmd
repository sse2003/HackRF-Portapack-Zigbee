@echo off
setlocal
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - fast incremental build

rem === Быстрая инкрементальная сборка zigbee_rx.ppma (WSL + docker) ===
rem Делегирует в WSL: тулчейн и docker-образ живут только там.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

echo === Zigbee RX: быстрая сборка (WSL, build_fast.sh) ===
echo.
wsl.exe --cd "%DIR%" -e bash ./build_fast.sh
set "RC=%ERRORLEVEL%"

echo.
if "%RC%"=="0" (
    echo === ГОТОВО: portapack\out\zigbee_rx.ppma ===
) else (
    echo === СБОЙ сборки, код %RC% — читай сообщения выше ===
)
echo.
pause
exit /b %RC%
