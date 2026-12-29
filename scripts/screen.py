#!/usr/bin/env python3
"""Скриншот экрана платы через shell (screenframeshort).

Сохраняет сырой кадр в /tmp/opencode/screen.raw и печатает ASCII-превью
(1:1 фрагмент или весь экран 1:4).

Usage: screen.py [порт] [y0 y1 x0 x1]
"""
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppshell


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else ppshell.PORT
    crop = len(sys.argv) >= 6
    y0, y1, x0, x1 = (int(v) for v in sys.argv[2:6]) if crop else (0, 320, 0, 240)

    ppshell.wait_port()
    s = ppshell.open_shell()
    rows = ppshell.grab_rows(s)
    s.close()
    open('/tmp/opencode/screen.raw', 'wb').write(b'\n'.join(rows))

    if crop:
        ppshell.show(rows, y0, y1, x0, x1, f'Y{y0}..{y1} X{x0}..{x1} (1:1)')
    else:
        ppshell.show(rows, 0, 320, 0, 240, 'весь экран (1:4)', step=8)


if __name__ == '__main__':
    main()
