#!/usr/bin/env python3
"""Analysis of zigbee_rx.ppma vs official v3.0.0 firmware_hackrf.bin"""
import struct, sys

PPMA = '/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/out/zigbee_rx.ppma'
OFFICIAL = '/tmp/opencode/firmware/firmware_hackrf.bin'
XIP = 0x14000000

ppma = open(PPMA, 'rb').read()
fw = open(OFFICIAL, 'rb').read()

print(f"ppma size = {len(ppma)}")
mem_loc, entry, hdr_ver, app_ver = struct.unpack_from('<IIII', ppma, 0)
name = ppma[16:32].split(b'\0')[0].decode()
tag = ppma[76:80].decode()
m4_off, = struct.unpack_from('<I', ppma, 80)
print(f"memory_location=0x{mem_loc:08X} entry=0x{entry:08X} hdr_ver={hdr_ver} app_ver=0x{app_ver:08X}")
print(f"app_name={name!r} m4_app_tag={tag!r} m4_app_offset=0x{m4_off:X} ({m4_off})")
print(f"m4 region bytes = {len(ppma) - m4_off}  (checksum assumed last 4)")
print(f"replace_address implied by len: 0x{0x10080000 + len(ppma) - m4_off - 4:08X} vs header 0x{mem_loc:08X}")

# checksum check: sum of all 32-bit words must be 0
s = 0
for i in range(0, len(ppma), 4):
    s = (s + struct.unpack_from('<I', ppma, i)[0]) & 0xFFFFFFFF
print(f"checksum: total sum = 0x{s:08X} ({'OK' if s == 0 else 'FAIL'})")

# ---- M4 part: verify it is our zigbee proc (search chip table word for symbol 0)
def chips_word(s32):
    w = 0
    for j in range(32):
        w |= (ord(s32[j]) - ord('0')) << j
    return w
sym0 = chips_word("11011001110000110101001000101110")
m4 = ppma[m4_off:]
idx = m4.find(struct.pack('<I', sym0))
print(f"M4: chip-table word for symbol 0 (0x{sym0:08X}) found at m4 offset {idx}")
# first vector words
sp, rst = struct.unpack_from('<II', m4, 0)
print(f"M4 vector: SP=0x{sp:08X} Reset=0x{rst:08X} (linked at 0x0 per LPC43xx_M4.ld)")

# ---- find app firmware references (flash literals 0x140xxxxx) in M0 app part
app = ppma[:m4_off]
lits = []
for i in range(84, len(app) - 3, 4):
    w, = struct.unpack_from('<I', app, i)
    if XIP <= w < 0x14300000:
        lits.append((i, w))
print(f"\nflash literals in M0 app part: {len(lits)}")
for i, w in lits[:40]:
    fwoff = w - XIP
    note = ''
    if fwoff < len(fw):
        words_at = struct.unpack_from('<I', fw, fwoff)[0]
        note = f'official@+0x{fwoff:X}: 0x{words_at:08X}'
    print(f"  app+0x{i:04X} -> 0x{w:08X} (fw+0x{fwoff:X}) {note}")

# ---- Thumb BL decoding in app part
def sign_extend(v, bits):
    if v & (1 << (bits - 1)):
        v -= (1 << bits)
    return v

bls = []
for i in range(84, len(app) - 4, 2):
    hw1, = struct.unpack_from('<H', app, i)
    if (hw1 & 0xF800) != 0xF000:
        continue
    hw2, = struct.unpack_from('<H', app, i + 2)
    if (hw2 & 0xD000) != 0xD000:
        continue
    s = (hw1 >> 10) & 1
    imm10 = hw1 & 0x3FF
    j1 = (hw2 >> 13) & 1
    j2 = (hw2 >> 11) & 1
    imm11 = hw2 & 0x7FF
    i1 = 1 - (j1 ^ s)
    i2 = 1 - (j2 ^ s)
    imm = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
    off = sign_extend(imm, 25)
    target = (i + 4 + off) & 0xFFFFFFFF
    bls.append((i, target))

print(f"\nBL targets from M0 app part: {len(bls)}")
from collections import Counter
in_ram = [t for _, t in bls if 0x10080000 <= t < 0x10090000]
in_flash = [t for _, t in bls if XIP <= t < 0x14300000]
print(f"  -> into m4_code RAM (app itself): {len(in_ram)}")
print(f"  -> into SPI flash (firmware!): {len(in_flash)}")
for a, t in bls:
    zone = 'RAM ' if 0x10080000 <= t < 0x10090000 else ('FLASH' if XIP <= t < 0x14300000 else 'OTHER')
    print(f"  app+0x{a:04X} -> 0x{t:08X} {zone}")

# ---- locate official run_image via 'Baseband Sync Fail' string
needle = b"Baseband Sync Fail"
pos = []
start = 0
while True:
    p = fw.find(needle, start)
    if p < 0:
        break
    pos.append(p)
    start = p + 1
print(f"\nofficial 'Baseband Sync Fail' string at fw+0x{pos[0]:X} -> XIP 0x{XIP + pos[0]:08X}" if pos else "string not found")

# find literals in official fw referencing that string address
str_addr = XIP + pos[0]
refs = []
needle_w = struct.pack('<I', str_addr)
start = 0
while True:
    p = fw.find(needle_w, start)
    if p < 0:
        break
    refs.append(p)
    start = p + 1
print(f"official literal refs to string: {[hex(p) for p in refs]}")
for p in refs:
    # walk backwards to find function prologue: push {rX, ..., lr} (0xB5xx)
    q = p & ~1
    fn = None
    for back in range(q, max(q - 0x800, 0), -2):
        hw, = struct.unpack_from('<H', fw, back)
        if (hw & 0xFF00) == 0xB500:
            fn = back
            break
    print(f"  ref at fw+0x{p:X}: candidate function start fw+0x{fn:X} (XIP 0x{XIP + fn:08X})" if fn else f"  ref at fw+0x{p:X}: no prologue found nearby")

# what does our app call for run_image: BL targets sorted, printed above.
# The app ctor calls run_image early. Check each FLASH BL target against official function starts.
print("\nofficial function starts within +/-0x400 of each FLASH BL target:")
for a, t in bls:
    if not (XIP <= t < 0x14300000):
        continue
    fwoff = t - XIP
    if fwoff >= len(fw):
        continue
    found = []
    for back in range(fwoff, max(fwoff - 0x800, 0), -2):
        hw, = struct.unpack_from('<H', fw, back)
        if (hw & 0xFF00) == 0xB500:
            found.append(back)
            if len(found) >= 1:
                break
    fwd = None
    for fwd_i in range(fwoff, min(fwoff + 0x200, len(fw)), 2):
        hw, = struct.unpack_from('<H', fw, fwd_i)
        if (hw & 0xFF00) == 0xB500:
            fwd = fwd_i
            break
    print(f"  app+0x{a:04X} -> 0x{t:08X}: nearest prologue before: +0x{found[0]:X} (0x{XIP+found[0]:08X}), next prologue at/after: {'+0x%X' % fwd if fwd else '-'}")
