@echo off
setlocal
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - full build from scratch

rem === Полная сборка zigbee_rx.ppma с нуля (WSL + docker, ~час) ===
rem Делегирует в WSL: клон mayhem-firmware, docker-образ с тулчейном, полная сборка.
rem Запускать, только если fast-сборка сообщает, что дерева сборки нет.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

echo === Zigbee RX: ПОЛНАЯ сборка с нуля (WSL, build_full.sh, ~час) ===
echo.
wsl.exe --cd "%DIR%" -e bash ./build_full.sh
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
