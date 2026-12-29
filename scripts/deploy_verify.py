#!/usr/bin/env python3
"""Полный цикл установки приложения: заливка .ppma -> перезагрузка -> запуск ->
проверка живости M4 (телеметрия) -> скриншоты (счётчики/телеметрия/версия).

Usage: deploy_verify.py [file.ppma]
"""
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppshell

local = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    'portapack', 'out', 'zigbee_rx.ppma')


def main():
    data = open(local, 'rb').read()
    print(f'локальный файл: {len(data)} байт')

    ppshell.wait_port()
    s = ppshell.open_shell()
    ok = ppshell.upload_ppma(s, local)
    print(f'заливка: {"OK" if ok else "СБОЙ"}')
    s.close()

    s = ppshell.open_shell()
    ppshell.reboot(s)
    print('reboot sent')
    s.close()
    import time
    time.sleep(24)
    ppshell.wait_port()
    time.sleep(4)

    for attempt in range(1, 4):
        s = ppshell.open_shell()
        r = ppshell.cmd(s, 'appstart zigbee_rx', 4.0)
        ok = 'ok' in r
        print(f'appstart (попытка {attempt}): {"ok" if ok else "СБОЙ"}')
        time.sleep(8)
        rows = ppshell.grab_rows(s)
        s.close()
        open('/tmp/opencode/screen.raw', 'wb').write(b'\n'.join(rows))
        lit = ppshell.m4_lit(rows)
        alive = lit > 25
        print(f'  телеметрия lit={lit} -> M4 {"ЖИВ (B многозначный)" if alive else "МЁРТВ (B0 - запуск не удался, повтор)"}')
        if alive:
            ppshell.show(rows, 16, 32, 0, 190, 'СЧЁТЧИКИ')
            ppshell.show(rows, 32, 48, 0, 130, 'ТЕЛЕМЕТРИЯ')
            ppshell.show(rows, 298, 318, 70, 240, 'ВЕРСИЯ')
            return 0
    return 1


if __name__ == '__main__':
    sys.exit(main())
