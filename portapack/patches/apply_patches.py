#!/usr/bin/env python3
"""Apply the Zigbee RX firmware patches + sources to a mayhem-firmware tree.

STOCK-COMPAT build: the application image of the firmware is NOT modified
(no spi_image.hpp / message.hpp / baseband_api / application CMakeLists
changes). Only the baseband build gains one extra external image (PZBX),
which lives in its own .bin and does not shift the firmware layout the
.zigbee_rx.ppma links against.

Everything the M0 app needs that is not already in the stock firmware is
carried inside external/zigbee_rx/ (message classes, image tag, tables).

Idempotent: every edit is skipped when its marker is already present.
Usage: apply_patches.py <path-to-mayhem-firmware> <path-to-this-dir>
"""

import os
import sys


def die(msg):
    sys.exit('apply_patches: ' + msg)


def read(path):
    with open(path, 'r', encoding='utf-8') as f:
        return f.read()


def write(path, data):
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(data)


def insert_after(text, marker, addition, name, check=None):
    check = check if check is not None else addition.strip()
    if check in text:
        print('  = %s already applied' % name)
        return text
    i = text.find(marker)
    if i < 0:
        die('marker not found for %s' % name)
    j = i + len(marker)
    print('  + %s' % name)
    return text[:j] + addition + text[j:]


def insert_before(text, marker, addition, name, check=None):
    check = check if check is not None else addition.strip()
    if check in text:
        print('  = %s already applied' % name)
        return text
    i = text.find(marker)
    if i < 0:
        die('marker not found for %s' % name)
    print('  + %s' % name)
    return text[:i] + addition + text[i:]


def main():
    if len(sys.argv) != 3:
        die('usage: apply_patches.py <mayhem-firmware-dir> <portapack-dir>')
    fw = os.path.abspath(sys.argv[1])
    src = os.path.abspath(sys.argv[2])

    # ---- 1. copy app sources -------------------------------------------------
    app_dst = os.path.join(fw, 'firmware', 'application', 'external', 'zigbee_rx')
    os.makedirs(app_dst, exist_ok=True)
    for name in ('main.cpp', 'ui_zigbee_rx.hpp', 'ui_zigbee_rx.cpp',
                 'zigbee_messages.hpp', 'zigbee_tables.hpp', 'tier.txt'):
        s = os.path.join(src, 'zigbee_rx', name)
        if not os.path.isfile(s):
            die('missing app source %s (run gen_tables.py first)' % s)
        write(os.path.join(app_dst, name), read(s))
    print('  + external/zigbee_rx/ sources copied')

    bb_dst = os.path.join(fw, 'firmware', 'baseband')
    for name in ('proc_zigbee_rx.hpp', 'proc_zigbee_rx.cpp'):
        s = os.path.join(src, 'baseband', name)
        if not os.path.isfile(s):
            die('missing baseband source %s' % s)
        write(os.path.join(bb_dst, name), read(s))
    # the shared message header lives once in zigbee_rx/ and feeds both sides
    write(os.path.join(bb_dst, 'zigbee_messages.hpp'),
          read(os.path.join(src, 'zigbee_rx', 'zigbee_messages.hpp')))
    print('  + baseband/proc_zigbee_rx.{hpp,cpp} + zigbee_messages.hpp copied')

    # ---- 2. baseband/CMakeLists.txt: DeclareTargets(PZBX zigbee_rx) ----------
    p = os.path.join(fw, 'firmware', 'baseband', 'CMakeLists.txt')
    t = read(p)
    t = insert_after(
        t,
        'DeclareTargets(PGTX gps_tx)',
        '''

### Zigbee RX (IEEE 802.15.4 OQPSK 2.4 GHz, external on all tiers)

set(MODE_FLAGS "-Os")
set(MODE_CPPSRC
	proc_zigbee_rx.cpp
)
DeclareTargets(PZBX zigbee_rx)
set(MODE_FLAGS "-O3")''',
        'baseband/CMakeLists.txt: DeclareTargets(PZBX zigbee_rx)')
    write(p, t)

    # ---- 3. external.cmake: EXTCPPSRC + EXTAPPLIST ----------------------------
    p = os.path.join(fw, 'firmware', 'application', 'external', 'external.cmake')
    t = read(p)
    t = insert_before(
        t,
        '	external/lrpt_rx/lrpt_deinterleaver.cpp\n)',
        '	#zigbee_rx\n	external/zigbee_rx/main.cpp\n	external/zigbee_rx/ui_zigbee_rx.cpp\n',
        'external.cmake: EXTCPPSRC',
        check='external/zigbee_rx/main.cpp')
    t = insert_before(
        t,
        '	gps_tx\n)',
        '	zigbee_rx\n',
        'external.cmake: EXTAPPLIST',
        check='\n	zigbee_rx\n	gps_tx')
    write(p, t)

    print('apply_patches: all patches OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
