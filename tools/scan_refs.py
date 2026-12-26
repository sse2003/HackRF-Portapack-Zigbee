#!/usr/bin/env python3
import struct
PPMA = '/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/out/zigbee_rx.ppma'
OFFICIAL = '/tmp/opencode/firmware/firmware_hackrf.bin'
ppma = open(PPMA, 'rb').read()
fw = open(OFFICIAL, 'rb').read()
m4_off = 5288
app = ppma[84:m4_off]

ranges = [
    ('flash_cached 0x14000000-0x142FFFFF', 0x14000000, 0x14300000),
    ('flash_uncached 0x80000000+', 0x80000000, 0x80400000),
    ('flash_alias_low 0x00080000-0x001FFFFF', 0x00080000, 0x00200000),
    ('flash_alias_low2 0x00000000-0x0007FFFF', 0x00000000, 0x00080000),
    ('bank1 SRAM 0x10000000-0x1002FFFF', 0x10000000, 0x10030000),
    ('bank2 SRAM 0x10080000-0x10090000', 0x10080000, 0x10090000),
    ('AHB 0x20000000+', 0x20000000, 0x20010000),
    ('internal flash 0x1A000000+', 0x1A000000, 0x1B000000),
]
from collections import defaultdict
hits = defaultdict(list)
for i in range(0, len(app) - 3, 4):
    w, = struct.unpack_from('<I', app, i)
    for name, lo, hi in ranges:
        if lo <= w < hi:
            hits[name].append((i, w))
for name in ranges:
    lst = hits[name[0]]
    if lst:
        print(f"{name[0]}: {len(lst)}")
        for i, w in lst[:20]:
            print(f"   rel+0x{i:04X} -> 0x{w:08X}")
    else:
        print(f"{name[0]}: 0")

# what's at 0x00080DFD and 0x00080A95 in the OFFICIAL binary if base 0?
print("\nofficial fw size:", len(fw))
# Find 'Baseband Sync Fail' in official fw
for needle in (b"Baseband Sync Fail", b"BBRunning", b"Baseband Send Fail", b"Baseband Msg Timeout"):
    p = fw.find(needle)
    print(f"official string {needle!r} at fw+0x{p:X}" if p >= 0 else f"{needle!r}: not found")
# ZigbeeRxView size check: literal 1216 near init
print("\napp contains word 1216:", struct.pack('<I',1216) in app, "; halfword:", struct.pack('<H',1216) in app)
