#!/usr/bin/env python3
"""Копирование приложения zigbee_rx (.ppma) на SD-карту платы по USB.

ЭТО НЕ ПРОШИВКА ЯДРА: .ppma кладётся на SD-карту (/APPS/) как обычный файл,
ядро прошивки платы не меняется (железное правило проекта).

Usage: upload_ppma.py [file.ppma] [sdpath]
По умолчанию: portapack/out/zigbee_rx.ppma -> /APPS/zigbee_rx.ppma
"""
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppshell

local = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    'portapack', 'out', 'zigbee_rx.ppma')
sdpath = sys.argv[2] if len(sys.argv) > 2 else '/APPS/zigbee_rx.ppma'


def main():
    if not os.path.exists(local):
        print(f'нет файла: {local}')
        return 1
    ppshell.wait_port()
    s = ppshell.open_shell()
    ok = ppshell.upload_ppma(s, local, sdpath)
    print(f'заливка {"OK" if ok else "СБОЙ"}: {local} -> {sdpath}')
    s.close()
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
