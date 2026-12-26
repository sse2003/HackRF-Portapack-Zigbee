#!/usr/bin/env python3
import struct
PPMA = '/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/portapack/out/zigbee_rx.ppma'
OFFICIAL = '/tmp/opencode/firmware/firmware_hackrf.bin'
ppma = open(PPMA, 'rb').read()
fw = open(OFFICIAL, 'rb').read()
m4_off = 5288
app = ppma[84:m4_off]

# 1) official run_image address: literals referencing 'Baseband Sync Fail' string
str_off = fw.find(b"Baseband Sync Fail")
str_addr = str_off  # XIP base 0x00000000
needle = struct.pack('<I', str_addr)
refs = []
start = 0
while True:
    p = fw.find(needle, start)
    if p < 0: break
    refs.append(p); start = p + 1
print(f"'Baseband Sync Fail' string at flash 0x{str_addr:X}; literal refs at:", [hex(p) for p in refs])

def find_func_start(off):
    # scan back for push {.., lr} (B5xx) or push {..} 4-register B4xx
    for back in range(off & ~1, max(off - 0x2000, 0), -2):
        hw, = struct.unpack_from('<H', fw, back)
        if (hw & 0xFF00) in (0xB500, 0xB400) and hw not in (0xB500,):
            # verify it looks like prologue: push with lr (B5xx) preferred
            if (hw & 0xFF00) == 0xB500:
                return back
    return None

funcs = []
for p in refs:
    fn = find_func_start(p)
    funcs.append(fn)
    print(f"  ref@0x{p:X} -> function starts ~0x{fn:X}" if fn is not None else f"  ref@0x{p:X} -> none")
funcs = [f for f in funcs if f]
print("=> official run_image/run_prepared_image candidates:", [hex(f) for f in sorted(set(funcs))])

# 2) our app's flash references
our_refs = []
for i in range(0, len(app) - 3, 4):
    w, = struct.unpack_from('<I', app, i)
    if 0x00080000 <= w < 0x00200000:
        our_refs.append((i, w))
print(f"\nour app: {len(our_refs)} firmware refs")

# 3) decisive: does our app reference official run_image address?
match = [ (i,w) for i,w in our_refs if any(abs(w - f) <= 4 for f in set(funcs)) ]
print("our refs matching official run_image±4:", match if match else "NONE")

# 4) sanity: how many of our refs look like valid function starts in official fw
good = 0
for i, w in our_refs:
    off = w & ~1
    if off + 1 < len(fw):
        hw, = struct.unpack_from('<H', fw, off)
        if (hw & 0xFF00) in (0xB500, 0xB400, 0xE92D, 0xB5F0 & 0xFF00):
            pass
        hw16, = struct.unpack_from('<H', fw, off)
        if (hw16 & 0xFE00) in (0xB400, 0xB500) or (hw16 & 0xFF00) == 0xE92D or hw16 in (0xB5F0,0xB5FF) or (hw16 & 0xFF00) == 0xB580 or (hw16 & 0xFF00) == 0xB5C0:
            good += 1
print(f"our refs that hit a plausible official function prologue: {good}/{len(our_refs)}")

# 5) disassemble helper: find in-app trampolines: ldr rX,[pc]; blx rX pattern near ctor
# print the ctor area disassembly around bl 0x774 target for manual inspection
O = '/home/sse/.local/arm/gcc-arm-none-eabi-9-2019-q4-major/usr/bin/arm-none-eabi-objdump'
import subprocess
out = subprocess.run([O, '-D', '-b', 'binary', '-m', 'arm', '-M', 'force-thumb', '--adjust-vma=0', '/tmp/opencode/app_part.bin'],
                     capture_output=True, text=True).stdout
lines = out.splitlines()
def dump_range(lo, hi):
    for L in lines:
        try:
            a = int(L.strip().split(':')[0].strip(), 16)
        except Exception:
            continue
        if lo <= a <= hi:
            print(L)
print("\n=== app 0x760-0x860 (ZigbeeRxView ctor head) ===")
dump_range(0x760, 0x860)
