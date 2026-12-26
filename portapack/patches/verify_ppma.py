#!/usr/bin/env python3
"""Verify zigbee_rx.ppma structure and pairing with PZBX.bin.

Usage: verify_ppma.py <zigbee_rx.ppma> <PZBX.bin>
Prints OK/FAIL lines. Exits 0 only if all structural checks pass.
"""
import struct, sys

pp_path, pz_path = sys.argv[1], sys.argv[2]
pp = open(pp_path, 'rb').read()
pz = open(pz_path, 'rb').read()

ok = True
def chk(cond, label):
    global ok
    print(('OK  ' if cond else 'FAIL') + ' ' + label)
    ok = ok and cond

mem, entry, hv, ver = struct.unpack_from('<IIII', pp, 0)
name = pp[16:32].split(b'\0')[0].decode()
tag = pp[76:80]
m4off, = struct.unpack_from('<I', pp, 80)
app = pp[:m4off]
blob = pp[m4off:m4off+len(pz)]
csum, = struct.unpack_from('<I', pp, m4off+len(pz))
s = sum(struct.unpack_from('<I', pp, i)[0] for i in range(0, len(pp), 4)) & 0xFFFFFFFF

chk(hv == 3, 'header_version == 3')
chk(ver == 0x06854079, f'app_version == 0x06854079 (got 0x{ver:08X})')
chk(name == 'Zigbee RX', f'app_name == "Zigbee RX" (got {name!r})')
chk(tag == b'PZBX', 'm4_app_tag == PZBX')
chk(m4off % 4 == 0 and m4off == len(app), 'm4_app_offset == app part length')
chk(blob == pz, 'bundled baseband blob == PZBX.bin byte-for-byte')
chk(mem == 0x10080000 + len(pz), f'memory_location == 0x10080000+len(baseband)')
chk(len(app) + len(pz) <= 40960, f'm4_code budget: {len(app)+len(pz)}/40960')
chk(s == 0, 'checksum sum == 0')

sys.exit(0 if ok else 1)
