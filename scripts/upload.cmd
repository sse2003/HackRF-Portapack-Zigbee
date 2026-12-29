@echo off
setlocal enabledelayedexpansion
rem ASCII-only header (parsing happens before chcp takes effect)
chcp 65001 >nul
title Zigbee RX - upload ppma to SD

rem === Заливка .ppma на SD-карту платы (без ребута; полный цикл = deploy.cmd) ===
rem Два способа запуска:
rem   1. двойной клик           -> зальёт portapack\out\zigbee_rx.ppma
rem   2. перетащить .ppma файл  -> зальёт его (путь с пробелами допустим)
rem Делегирует в WSL. Плата в режиме Mayhem UI.

set "DIR=%~dp0"
if "%DIR:~-1%"=="\" set "DIR=%DIR:~0,-1%"

where wsl.exe >nul 2>&1
if errorlevel 1 (
    echo [ОШИБКА] WSL не найден. Установи: wsl --install
    pause
    exit /b 1
)

if "%~1"=="" goto :default

set "PPWIN=%~1"
echo === Заливка на SD: !PPWIN! ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 upload_ppma.py \"$(wslpath -u '!PPWIN!')\""
goto :done

:default
echo === Заливка на SD: portapack\out\zigbee_rx.ppma ===
echo.
wsl.exe --cd "%DIR%" -e bash -c "python3 upload_ppma.py"

:done
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (
    echo === ЗАЛИВКА ГОТОВА (для запуска новой версии: deploy.cmd или ребут+appstart) ===
) else (
    echo === СБОЙ ЗАЛИВКИ, код %RC% ===
)
echo.
pause
exit /b %RC%
