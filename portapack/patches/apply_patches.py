#!/usr/bin/env python3
"""Apply the Zigbee RX firmware patches + sources to a mayhem-firmware tree.

Idempotent: every edit is skipped when its marker is already present.
Usage: apply_patches.py <path-to-mayhem-firmware> <path-to-this-dir>
"""

import os
import sys
import shutil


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


def insert_after_func(text, header, addition, name):
    """Insert after the closing brace of the function starting with `header`."""
    if addition.strip() in text:
        print('  = %s already applied' % name)
        return text
    i = text.find(header)
    if i < 0:
        die('function not found for %s' % name)
    depth = 0
    j = text.find('{', i)
    k = j
    while k < len(text):
        if text[k] == '{':
            depth += 1
        elif text[k] == '}':
            depth -= 1
            if depth == 0:
                break
        k += 1
    if depth != 0:
        die('unbalanced braces for %s' % name)
    print('  + %s' % name)
    return text[:k + 1] + addition + text[k + 1:]


def main():
    if len(sys.argv) != 3:
        die('usage: apply_patches.py <mayhem-firmware-dir> <portapack-dir>')
    fw = os.path.abspath(sys.argv[1])
    src = os.path.abspath(sys.argv[2])

    # ---- 1. copy app sources -------------------------------------------------
    app_dst = os.path.join(fw, 'firmware', 'application', 'external', 'zigbee_rx')
    os.makedirs(app_dst, exist_ok=True)
    for name in ('main.cpp', 'ui_zigbee_rx.hpp', 'ui_zigbee_rx.cpp',
                 'tier.txt', 'zigbee_tables.hpp'):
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
    print('  + baseband/proc_zigbee_rx.{hpp,cpp} copied')

    # ---- 2. spi_image.hpp: image tag ----------------------------------------
    p = os.path.join(fw, 'firmware', 'common', 'spi_image.hpp')
    t = read(p)
    t = insert_after(
        t,
        "constexpr image_tag_t image_tag_lrpt_rx{'P', 'L', 'R', 'P'};",
        "\nconstexpr image_tag_t image_tag_zigbee_rx{'P', 'Z', 'B', 'X'};",
        'spi_image.hpp: image_tag_zigbee_rx')
    write(p, t)

    # ---- 3. message.hpp: IDs + message classes -------------------------------
    p = os.path.join(fw, 'firmware', 'common', 'message.hpp')
    t = read(p)
    t = insert_after(
        t,
        '        LrptRxBlock = 168,',
        '\n        ZigbeeRxConfigure = 169,\n        ZigbeeFrame = 170,',
        'message.hpp: Message::ID entries')
    t = insert_before(
        t,
        '#endif /*__MESSAGE_H__*/',
        '''
struct ZigbeeRxConfigureMessage : public Message {
    ZigbeeRxConfigureMessage(
        const uint8_t channel,
        const uint8_t custom_count,
        const uint16_t* masks,
        const uint32_t* words /* [2][16] */)
        : Message{ID::ZigbeeRxConfigure},
          channel{channel},
          custom_count{custom_count} {
        for (size_t ti = 0; ti < 2; ++ti) {
            mask[ti] = masks ? masks[ti] : 0;
            for (size_t i = 0; i < 16; ++i) {
                word[ti][i] = words ? words[ti * 16 + i] : 0;
            }
        }
    }

    uint8_t channel;
    uint8_t custom_count;
    uint16_t mask[2];
    uint32_t word[2][16];
};

/* u64 timestamp (us of baseband stream), channel, PSDU incl. 2-byte FCS. */
struct ZigbeeFrameMessage : public Message {
    ZigbeeFrameMessage()
        : Message{ID::ZigbeeFrame} {
    }

    uint64_t timestamp_us;
    uint8_t channel;
    uint8_t length;
    uint8_t crc_ok;
    uint8_t quality;
    int16_t cfo_khz;
    uint8_t data[128];
};
''',
        'message.hpp: Zigbee message classes')
    write(p, t)

    # ---- 4. baseband_api ------------------------------------------------------
    p = os.path.join(fw, 'firmware', 'application', 'baseband_api.hpp')
    t = read(p)
    t = insert_after(
        t,
        'void set_nrf(const uint32_t baudrate, const uint32_t word_length, const uint32_t trigger_value, const bool trigger_word);',
        '\nvoid set_zigbee_rx(uint8_t channel, uint8_t custom_count, const uint16_t* masks, const uint32_t* words);',
        'baseband_api.hpp: set_zigbee_rx')
    write(p, t)

    p = os.path.join(fw, 'firmware', 'application', 'baseband_api.cpp')
    t = read(p)
    t = insert_after_func(
        t,
        'void set_nrf(const uint32_t baudrate, const uint32_t word_length, const uint32_t trigger_value, const bool trigger_word) {',
        '''

void set_zigbee_rx(const uint8_t channel, const uint8_t custom_count, const uint16_t* masks, const uint32_t* words) {
    const ZigbeeRxConfigureMessage message{
        channel,
        custom_count,
        masks,
        words};
    send_message(&message);
}
''',
        'baseband_api.cpp: set_zigbee_rx')
    write(p, t)

    # ---- 5. baseband/CMakeLists.txt: DeclareTargets(PZBX zigbee_rx) ----------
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
    # newlib reentrant syscalls (Debian-built newlib pulls _sbrk_r via malloc)
    t = insert_after(
        t,
        '''set(CSRC
	${PORTSRC}
	${KERNSRC}
	${TESTSRC}
	${BOARDSRC}
''',
        '''	${CHIBIOS}/os/various/syscalls.c
''',
        'baseband/CMakeLists.txt: syscalls.c')
    write(p, t)

    # ---- 5b. application/CMakeLists.txt: syscalls.c ---------------------------
    p = os.path.join(fw, 'firmware', 'application', 'CMakeLists.txt')
    t = read(p)
    t = insert_after(
        t,
        '''	${CHIBIOS}/os/various/chprintf.c
)''',
        '''	${CHIBIOS}/os/various/syscalls.c
''',
        'application/CMakeLists.txt: syscalls.c')
    write(p, t)

    # ---- 5c. rules.cmake: M4_FLASH_SIZE slack ---------------------------------
    # Debian-built newlib pulls the reentrant _sbrk_r path (ChibiOS syscalls.c)
    # into images that use operator new, growing them ~350 bytes. The external
    # app budget is enforced separately (m4_code = 40 KiB at ppma export).
    p = os.path.join(fw, 'firmware', 'chibios', 'os', 'ports', 'GCC', 'ARMCMx', 'rules.cmake')
    t = read(p)
    t = t.replace(
        'set(M4_FLASH_SIZE         "32752") # Standard Local SRAM Bank 2 (~32KB)',
        'set(M4_FLASH_SIZE         "33408") # Standard Local SRAM Bank 2 + slack')
    print('  + rules.cmake: M4_FLASH_SIZE slack (already applied or patched)')
    write(p, t)

    # ---- 5d. ft8: compact memcpy/memset shim ----------------------------------
    # The Debian-built newlib memcpy/memset are ~1.5 KiB larger than the
    # official toolchain's, pushing the ft8_rx .ppma over the 40 KiB budget.
    shutil.copy(
        os.path.join(src, 'patches', 'ft8_libc_shim.c'),
        os.path.join(fw, 'firmware', 'baseband', 'ft8_libc_shim.c'))
    p = os.path.join(fw, 'firmware', 'baseband', 'CMakeLists.txt')
    t = read(p)
    if 'ft8_libc_shim.c)' not in t:
        t = t.replace(
            'DeclareTargets(PFT8 ft8_rx)',
            'DeclareTargets(PFT8 ft8_rx $<TARGET_OBJECTS:baseband_shared> ft8_libc_shim.c)')
    t = t.replace(
        'set(MODE_FLAGS "-Os -DLOG_PRINTF\\\\(...\\\\)=")',
        'set(MODE_FLAGS "-Os -DLOG_PRINTF\\\\(...\\\\)=")')  # keep -Os: GCC 9 has no -Oz
    print('  + baseband/CMakeLists.txt: ft8 memcpy/memset shim')
    write(p, t)

    # ---- 6. external.cmake: EXTCPPSRC + EXTAPPLIST ----------------------------
    p = os.path.join(fw, 'firmware', 'application', 'external', 'external.cmake')
    t = read(p)
    t = insert_before(
        t,
        '	external/lrpt_rx/lrpt_deinterleaver.cpp\n)',
        '	#zigbee_rx\n	external/zigbee_rx/main.cpp\n	external/zigbee_rx/ui_zigbee_rx.cpp\n',
        'external.cmake: EXTCPPSRC',
        check='external/zigbee_rx/main.cpp')
    # zigbee_rx is exported first so its .ppma is produced even if an unrelated
    # official app combo (e.g. ft8_rx with the Debian-newlib fallback toolchain)
    # overflows the 40 KiB m4_code budget later in the export run.
    t = insert_after(
        t,
        'set(EXTAPPLIST\n',
        '	zigbee_rx\n',
        'external.cmake: EXTAPPLIST (first)',
        check='set(EXTAPPLIST\n	zigbee_rx\n')
    write(p, t)

    print('apply_patches: all patches OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
