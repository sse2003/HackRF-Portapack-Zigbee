#!/usr/bin/env python3
"""Перезагрузка SMLIGHT SLZB-06 (WiFi/Eth мост координатора Zigbee, 192.168.1.121).

ВНИМАНИЕ! Это сетевое оборудование КООРДИНАТОРА пользовательской Zigbee-сети.
ЗАПУСКАТЬ ТОЛЬКО ПО ЯВНОЙ ПРОСЬБЕ ПОЛЬЗОВАТЕЛЯ. Скрипт требует ввода YES.

Применялся 29.12: координатор завис в captive portal (мост не отпускал серийный
клиент после падения WSL), reboot вернул его в рабочий режим.

Usage: slzb06_reboot.py
"""
import sys
import urllib.request

HOST = '192.168.1.121'


def main():
    print('Этот скрипт перезагрузит SLZB-06 (координатор Zigbee-сети) на '
          f'{HOST}.')
    ans = input('Введите YES для подтверждения: ').strip()
    if ans != 'YES':
        print('отменено')
        return 1
    url = f'http://{HOST}/api2?action=4&cmd=3'  # cmd=3 -> CMD_ESP_RES (reboot)
    try:
        r = urllib.request.urlopen(url, timeout=5)
        print('HTTP', r.status)
    except Exception as e:
        print('ошибка:', e)
        return 1
    print('команда перезагрузки отправлена; SLZB-06 вернётся через ~30 с')
    return 0


if __name__ == '__main__':
    sys.exit(main())
