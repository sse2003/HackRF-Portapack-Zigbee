---
name: hackrf-workspace
description: Use when working with HackRF One / PortaPack H4M / Mayhem / SDR in this WSL setup — recording IQ, hackrf_transfer or hackrf_sweep, usbipd attach, USB mode switching, 433 MHz or 2.4 GHz Zigbee signal decoding, Mayhem .ppma app builds, firmware backup/rollback, or numpy/scipy demodulation on captured cs8 files
---

# HackRF One + PortaPack workspace (WSL + usbipd)

## Environment state (verified working)

- **Device:** HackRF One (pre-r6 board, Feb 2014), serial `75b068dc32653507`, **PortaPack H4M stacked, Mayhem v3.0.0**.
- **USB modes (critical):** Mayhem UI mode = `1d50:6018` "USB Serial Device (COM5)" — libhackrf CANNOT see it. Switch on device: **Utilities → HackRF → HackRF Mode** → becomes `1d50:6089` "HackRF One". hackrf_info then prints `Firmware Version: v3.0.0`. After each mode change usbipd bind must be redone (admin PowerShell: `usbipd bind --busid <id> --force`).
- **usbipd:** bind done for both modes. Check actual busid via `usbipd.exe list` (was 3-4, later 7-3 — varies). Attach from WSL: `usbipd.exe attach --wsl --busid <id>`. Device silently drops sometimes → check `hackrf_info`, re-attach, sleep 3.
- **Tools:** fresh `hackrf_*` in `~/.local/bin` (libhackrf 0.9.2). System `/usr/bin` has OLD 2021.03.1 — do NOT use. `export LD_LIBRARY_PATH="$HOME/.local/lib"` for non-interactive shells (also in ~/.bashrc).
- **Firmware rollback:** stock 2017.02.1 backup at `/mnt/d/tmp/SAE/hackrf_flash_backup_2017.02.1.bin` (md5 `1251592f...`). Restore: `hackrf_spiflash -w <backup>`. Note: board now runs Mayhem — stock-2026 image can be re-made with `hackrf_spiflash -w` from a fresh official build if ever needed.

## Project files

- `/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/` — Zigbee RX project (current):
  - `zigbee_demod.py` — tested 802.15.4 OQPSK decoder (self-test green 20/20 at SNR 5–20 dB; auto-learns NON-STANDARD per-device chip tables from Beacon Request structure; CRC-16/KERMIT init 0 as judge). `--file x.cs8 --freq HZ`, `--selftest`.
  - `zigbee_table_custom.json` — learned per-device chip tables (devices here use proprietary tables, NOT IEEE!).
  - `portapack/out/zigbee_rx.ppma` — **built & verified plugin** (18 KB, app_version 0x06854079, tag PZBX). Install: SD card → `/APPS/` → Receive → Zigbee RX.
  - `portapack/` — sources: `build.sh` (native build: clone mayhem-firmware tag v3.0.0 → `patches/apply_patches.py` → toolchain → make), `patches/diffs/*.diff`, `baseband/proc_zigbee_rx.cpp` (M4 DSP), `zigbee_rx/` (M0 UI), `gen_tables.py` (bakes up to 2 custom tables).
  - `BUILD_PPMA.md` — full .ppma build spec.
- `/mnt/d/tmp/SAE/rf_logger/key_logger.py` + `PROTOCOL.md` — 433 MHz 2-FSK car-key decoder (rolling code, rolling field map).
- Python: numpy 1.26.4 (pinned), scipy 1.15.3, matplotlib — `pip install --user`. No system numpy. Also: ARM GCC 9.2.1 in `~/.local/arm/` (for Mayhem builds), lz4 in `~/.local/bin`.

## Mayhem .ppma build essentials

- SDK = **exact firmware tag** (v3.0.0) with `--recurse-submodules`; dockerfile-nogit build is the reference (GCC **9.2.1**; apt's 10.3 breaks fit). Native path proven working: ARM 9.2.1 tarball/deb in `~/.local/arm` + wrapper scripts (see `portapack/build_full.sh`).
- **VERSION_STRING must be `v3.0.0` (with "v")** — VERSION_MD5 = md5 of that string + newline = `0x06854079`. md5("3.0.0") = 0x272f0a04 is WRONG for this device → .ppma shows "outdated".
- Zigbee RX needs its own **M4 baseband module** (raw samples unreachable from M0 apps): image tag PZBX, `DeclareTargets(PZBX zigbee_rx)`, new messages ZigbeeRxConfigure/ZigbeeFrame, `baseband::set_zigbee_rx()`. Budget **40 KiB m4_code** (M0 app + baseband TOGETHER) on H4M; current build = 18 KB (44%).
- Full pipeline already validated: `portapack/build_full.sh` (patcher is idempotent; zigbee_rx first in EXTAPPLIST; ft8_rx overflow with Debian-newlib is a known non-issue for our app).

## Verified command patterns

```bash
# record (4 MSPS for Zigbee chips; 2 MSPS enough for ISM; amp OFF; n = seconds * rate)
hackrf_transfer -r /tmp/x.cs8 -f 2425000000 -s 4000000 -a 0 -l 32 -g 30 -n 10000000
hackrf_transfer -r /tmp/x.cs8 -f 433920000  -s 2000000 -a 0 -l 32 -g 30 -n 10000000
# spectrum sweep (CSV to stdout)
hackrf_sweep -f 24:2700 -N 40          # -w 50000 for fine ISM/Zigbee scans
```

## Gotchas — each cost real debugging time

| Trap | Reality |
|---|---|
| Mayhem USB modes | 6018 (UI/serial) invisible to libhackrf. HackRF Mode app on device → 6089. usbipd re-bind per mode. |
| `hackrf_sweep` CSV | Row = **5 dB values**; step `(high-low)/len(vals)`, NOT bin-width column. **Row value 0 = LO feedthrough DC — skip i==0**. |
| `-B` flag | Binary output — grep `^2026` finds nothing. |
| numpy FFT on complex IQ | `rfft` is REAL-input only. Use `np.fft.fft` + `fftshift`. |
| int8 IQ | Signed int8, `/128`. Noise floor ≈7, strong burst ≈130 (raw scale), gate ≈60. |
| FM audio demod | `resample_poly(iq,1,40)` → `angle(conj*shift)` → `resample_poly(a,12,50)` → firwin 16k → de-emphasis `alpha=dt/(tau+dt)`, `y=alpha*x+(1-alpha)*y` (never swap). |
| Boxcar decimation | Aliases band into audio → hiss. Use `resample_poly`. |
| Bit reconstruction | RLE `round(len/Tb)` stable; clocked slicing drifts 300+ bits. Tb = median runs 50–80 µs; skip runs <30 µs. |
| FSK slice polarity | Flips per burst (onset glitch) → canonicalize `min(data, invert(data))` lexicographic. |
| 802.15.4 tables | Devices here use proprietary chip tables → decode needs auto-learning (CRC-validated) or baked tables from `zigbee_table_custom.json`. Symbol 0 = PN `1101100111…`, NOT zeros; preamble = 8×symbol-0. FCS = KERMIT init 0, LSB-first, low octet first; appended FCS → CRC residue 0. |
| 402 ppm-class offsets | Real Zigbee TX sat −234 kHz off channel center — always search CFO grid ±200+ kHz. |
| Old vs new tools | Always `~/.local/bin` versions (system 2021.03.1 + Mayhem fw = broken mix). |
| Long writes | Record to `/tmp`, copy to `/mnt/d` after. |

## Legal

TX only where licensed; jamming illegal. Passive RX monitoring of own devices is the working scope.
