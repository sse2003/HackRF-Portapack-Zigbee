#!/usr/bin/env python3
"""Монитор: уровень сигнала (бегунок), телеметрия M4 (живость), длительность.

Usage: monitor_bar.py [секунд] [порт]
Каждые ~4 с: кадр экрана -> заполнение бегунка (X177-208) + лит-пиксели
телеметрии (живость B-значения). Кадры сохраняются в /tmp/opencode/mbar_NN.raw
"""
import sys
import time
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppshell

duration = float(sys.argv[1]) if len(sys.argv) > 1 else 100.0
port = sys.argv[2] if len(sys.argv) > 2 else ppshell.PORT


def barfill(rows):
    if rows is None:
        return -1
    lit = tot = 0
    for y in range(1, 15):
        for x in range(177, 208):
            v = rows[y][x] - 32
            lum = (((v >> 4) & 3) + ((v >> 2) & 3) + (v & 3)) / 3.0
            tot += 1
            if lum > 0.2:
                lit += 1
    return 100 * lit / tot


def blit(rows):
    if rows is None:
        return -1
    lit = 0
    for y in range(34, 46):
        for x in range(10, 40):
            v = rows[y][x] - 32
            lum = (((v >> 4) & 3) + ((v >> 2) & 3) + (v & 3)) / 3.0
            if lum > 0.2:
                lit += 1
    return lit


def main():
    ppshell.wait_port()
    s = ppshell.open_shell()
    t0 = time.time()
    i = 0
    print('  t,c | bar% | telemLit')
    while time.time() - t0 < duration:
        rows = ppshell.grab_rows(s)
        b = barfill(rows)
        l = blit(rows)
        print(f'{time.time()-t0:>5.1f} | {b:>3.0f} | {l:>3}', flush=True)
        open(f'/tmp/opencode/mbar_{i:02d}.raw', 'wb').write(b'\n'.join(rows))
        i += 1
        time.sleep(3.5)
    s.close()
    print('МОНИТОРИНГ ЗАВЕРШЁН')


if __name__ == '__main__':
    main()
