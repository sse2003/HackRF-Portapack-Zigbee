#!/usr/bin/env python3
"""Подключение PortaPack к WSL по usbipd.

Плата должна быть в режиме Mayhem UI (USB 1d50:6018).
Если порт не появляется - пробует usbipd attach (busid по умолчанию 8-4).

Usage: usb_attach.py [busid]
"""
import subprocess
import sys
import time
import os

BUSID = sys.argv[1] if len(sys.argv) > 1 else '8-4'
PORT = '/dev/ttyACM0'


def main():
    if os.path.exists(PORT):
        print(f'{PORT} уже существует')
        return 0
    print(f'attaching {BUSID} ...')
    subprocess.run(['usbipd.exe', 'attach', '--wsl', '--busid', BUSID],
                   capture_output=True)
    for i in range(10):
        time.sleep(2)
        if os.path.exists(PORT):
            print(f'{PORT} готов')
            return 0
        if i == 4:
            # порт мог сменить состояние - повторный attach
            subprocess.run(['usbipd.exe', 'attach', '--wsl', '--busid', BUSID],
                           capture_output=True)
    print('порт не появился (плата в HackRF Mode? usbipd bind?)')
    return 1


if __name__ == '__main__':
    sys.exit(main())
