#!/usr/bin/env python3
"""Общая библиотека работы с PortaPack по USB-serial shell (как это делает hackrf.app).

Требования: плата в режиме Mayhem UI (USB 1d50:6018), usbipd attach выполнен,
порт /dev/ttyACM0 существует.

Используется скриптами: upload_ppma, deploy_verify, screen, monitor_bar.
"""
import serial
import time
import os

PORT = '/dev/ttyACM0'
BUSID = '8-4'


def port_exists():
    return os.path.exists(PORT)


def wait_port(timeout=30):
    """Ждёт появления /dev/ttyACM0, при необходимости делает usbipd attach."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        if port_exists():
            return True
        time.sleep(2)
    import subprocess
    subprocess.run(['usbipd.exe', 'attach', '--wsl', '--busid', BUSID],
                   capture_output=True)
    time.sleep(5)
    return port_exists()


def open_shell(retries=6):
    """Открывает shell (порт должен быть attach-нут). Возвращает serial или RAISE."""
    for i in range(retries):
        try:
            s = serial.Serial(PORT, 115200, timeout=1.0)
            s.dtr = True
            s.rts = True
            time.sleep(2.0)
            s.reset_input_buffer()
            s.write(b'sysinfo\r')
            time.sleep(1.2)
            r = s.read(65536).decode(errors='replace')
            if 'uptime' in r:
                return s
            s.close()
        except Exception:
            pass
        time.sleep(3)
    raise RuntimeError('shell не отвечает (плата включена? Mayhem UI? usbipd attach?)')


def cmd(s, c, wait=1.2):
    """Отправить команду shell, вернуть ответ."""
    s.reset_input_buffer()
    s.write((c + '\r').encode())
    time.sleep(wait)
    return s.read(65536).decode(errors='replace')


def grab_rows(s, retries=3):
    """screenframeshort -> 320 строк сырых пикселей (RGB 2 бита/канал +32)."""
    for r in range(retries):
        s.reset_input_buffer()
        s.write(b'screenframeshort\r')
        buf = b''
        t0 = time.time()
        while time.time() - t0 < 8:
            d = s.read(65536)
            if d:
                buf += d
            if buf.count(b'\n') >= 320:
                break
        rows = [x for x in buf.split(b'\r\n') if len(x) >= 240][:320]
        if len(rows) >= 300:
            return rows
        time.sleep(1)
    raise RuntimeError('grab failed')


def show(rows, y0, y1, x0, x1, title='', step=1):
    print(f'=== {title}:')
    for y in range(y0, y1):
        line = ''
        for x in range(x0, x1, step):
            v = rows[y][x] - 32
            lum = (((v >> 4) & 3) + ((v >> 2) & 3) + (v & 3)) / 3.0
            line += ' .:#'[min(3, int(lum * 4))]
        print(line)


def reboot(s):
    """Перезагрузить плату. Порт отвалится - после нужен wait_port()."""
    try:
        s.reset_input_buffer()
        s.write(b'reboot\r')
        time.sleep(0.3)
    except Exception:
        pass  # порт отваливается во время ребута - это норма


def appstart(s, callname='zigbee_rx'):
    r = cmd(s, f'appstart {callname}', 4.0)
    return 'ok' in r


def upload_ppma(s, local_path, sdpath='/APPS/zigbee_rx.ppma'):
    """Залить файл на SD платы (fopen/fseek/fwb/fclose). Возвращает True если размер совпал."""
    data = open(local_path, 'rb').read()
    cmd(s, f'unlink {sdpath}', 0.6)
    cmd(s, f'fopen {sdpath}', 0.6)
    cmd(s, 'fseek 0', 0.5)
    off = 0
    while off < len(data):
        ch = data[off:off + 8192]
        cmd(s, f'fwb {len(ch)}', 0.12)
        s.write(ch)
        time.sleep(0.25)
        s.read(8192)
        off += len(ch)
    cmd(s, 'fclose', 0.6)
    r = cmd(s, f'filesize {sdpath}', 1.0)
    return str(len(data)) in r


def m4_lit(rows):
    """Живость M4 по телеметрии: многозначное B-число = жив (лит-пиксели в зоне B)."""
    lit = 0
    for y in range(34, 46):
        for x in range(10, 40):
            v = rows[y][x] - 32
            lum = (((v >> 4) & 3) + ((v >> 2) & 3) + (v & 3)) / 3.0
            if lum > 0.2:
                lit += 1
    return lit


def get_miss(s):
    """Счётчик M4 miss (перегруз/отставание baseband-потока). -1 = не распознано."""
    import re
    r = cmd(s, 'sysinfo', 1.2)
    m = re.search(r'M4 miss:\s*(\d+)', r)
    return int(m.group(1)) if m else -1
