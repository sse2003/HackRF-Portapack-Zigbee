#!/usr/bin/env python3
"""ABI verification for zigbee_rx.ppma against the OFFICIAL v3.0.0 firmware.

A flash literal (veneer target / data pointer) in the app part is
stock-compatible iff the bytes around it in our build match the official
firmware bytes at the same address (WINDOW check). Additionally reports the
known baseband::run_image literal (0x74D0D) and the overall divergence map.
"""
import struct, sys

PPMA = sys.argv[1] if len(sys.argv) > 1 else '/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/out/zigbee_rx.ppma'
OFFICIAL_FW = sys.argv[2] if len(sys.argv) > 2 else '/tmp/opencode/v3fw/firmware/firmware_hackrf.bin'
OUR_BIN = sys.argv[3] if len(sys.argv) > 3 else '/tmp/opencode/our_application.bin'
WINDOW = 64

ppma = open(PPMA, 'rb').read()
fw = open(OFFICIAL_FW, 'rb').read()
ours = open(OUR_BIN, 'rb').read()
m4_off, = struct.unpack_from('<I', ppma, 80)
app = ppma[:m4_off]

targets = sorted({(struct.unpack_from('<I', app, i)[0] & ~1)
                  for i in range(0, len(app) - 3, 4)
                  if 0x00080000 <= struct.unpack_from('<I', app, i)[0] < 0x00200000})

n_ok = n_bad = 0
bad_list = []
for t in targets:
    if t + WINDOW <= min(len(ours), len(fw)) and ours[t:t+WINDOW] == fw[t:t+WINDOW]:
        n_ok += 1
    else:
        n_bad += 1
        bad_list.append(t)

RUN_IMAGE_LIT = 0x00074D0D
has_ri = RUN_IMAGE_LIT in targets

print(f"flash literals in app part: {len(targets)}")
print(f"  identical-window vs official: {n_ok}")
print(f"  DIFFERENT: {n_bad}")
for t in bad_list[:16]:
    print(f"    {t:#010x}  ours={ours[t:t+8].hex(' ')}  official={fw[t:t+8].hex(' ')}")
print(f"  baseband::run_image literal 0x{RUN_IMAGE_LIT:X}: {'present' if has_ri else 'MISSING'}")

first_diff = next((i for i in range(min(len(ours), len(fw))) if ours[i] != fw[i]), None)
print(f"our application.bin first divergence vs official: {hex(first_diff) if first_diff is not None else 'none'}")

sys.exit(0 if n_bad == 0 else 1)
