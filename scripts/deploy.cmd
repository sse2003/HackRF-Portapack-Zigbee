@echo off
setlocal
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - deploy and verify

rem === Деплой приложения на плату: заливка .ppma, ребут, appstart, проверка M4 ===
rem Делегирует в WSL (порт /dev/ttyACM0 существует только там). Плата должна
rem быть включена и в режиме Mayhem UI. Docker не нужен.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

echo === Деплой zigbee_rx на плату: заливка, ребут, appstart, проверка M4 ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 deploy_verify.py"
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (
    echo === ДЕПЛОЙ ЗАВЕРШЁН ===
) else (
    echo === СБОЙ, код %RC% — читай сообщения выше ===
)
echo.
pause
exit /b %RC%
