#!/usr/bin/env python3
"""
zigbee_demod.py — декодатор IEEE 802.15.4 (Zigbee, 2.4 ГГц) из IQ-записей HackRF.

Физический уровень (верифицированная спецификация):
  * OQPSK с полусинусоидальной формой = MSK: фаза phi((n+1)Tc) = phi(nTc) + c[n]*pi/2,
    Tc = 0.5 мкс (2 Мчип/с), phi кусочно-линейная, s(t) = exp(j*phi(t)).
  * Символ -> 32 чипа (CHIPS, c0 передаётся первым); октет -> 2 символа,
    младший ниббл первым; биты октета LSB-first.
  * Кадр: 4 октета 0x00 (8 символов 0) + SFD 0xA7 (символы 7,0xA) +
    октет длины (7 бит + резервный 0) + PSDU (length байт, включая 2 байта FCS).
  * FCS: CRC-16 poly 0x1021 (LSB-first форма 0x8408), init 0 = CRC-16/KERMIT init 0;
    в потоке младший октет FCS, затем старший; CRC считается по кадру без FCS.

Демодулятор: частотный дискриминатор angle(z[k+1]*conj(z[k])) — у MSK он равен
чиповому приращению (0 или pi/4 на сэмпл) плюс константа CFO, а константа
выпадает при корреляции с сбалансированными (+1/-1) чиповыми шаблонами.
Выборка чипов парами сэмплов с перебором тактового сдвига (шаг 0.5 сэмпла,
дробная интерполяция), деспрединг скользящей корреляцией 32-чипового окна
с 16 шаблонами (argmax), поиск преамбулы+SFD, сборка октетов, проверка CRC.

Реальные записи PortaPack могут использовать нестандартную (custom) таблицу
чипов — тогда включается режим обучения: преамбула ищется как 8 повторов
одного слова, кадр разбирается по структуре Beacon Request, значения нибблов
неизвестных слов восстанавливаются перебором seq и проверяются CRC; таблица
дополняется и кешируется в zigbee_table_custom.json.

Selftest (синтетический модулятор + CFO/фаза/дробная задержка/AWGN):
    python3 zigbee_demod.py --selftest

Офлайн-режим (запись cs8, int8 I/Q, масштаб /128):
    python3 zigbee_demod.py --file ch11.cs8 --freq 2405e6
"""

import argparse
import json
import os
import sys
import time
from datetime import datetime, timezone

import numpy as np
from numpy.lib.stride_tricks import sliding_window_view

# ---------------------------------------------------------------- константы PHY

FS = 4_000_000          # частота дискретизации IQ, Гц (2 сэмпла на чип)
CHIP_RATE = 2_000_000   # чиповая скорость, чип/с
SPS = FS // CHIP_RATE   # сэмплов на чип = 2
PI2 = 2.0 * np.pi

# Стандартные чиповые последовательности символов 0..15 (c0..c31 в порядке передачи)
CHIPS = [
    "11011001110000110101001000101110",
    "11101101100111000011010100100010",
    "00101110110110011100001101010010",
    "00100010111011011001110000110101",
    "01010010001011101101100111000011",
    "00110101001000101110110110011100",
    "11000011010100100010111011011001",
    "10011100001101010010001011101101",
    "10001100100101100000011101111011",
    "10111000110010010110000001110111",
    "01111011100011001001011000000111",
    "01110111101110001100100101100000",
    "00000111011110111000110010010110",
    "01100000011101111011100011001001",
    "10010110000001110111101110001100",
    "11001001011000000111011110111000",
]

# Биполярные шаблоны 16x32: чип 1 -> +1, чип 0 -> -1 (сбалансированы: 16/16)
CHIPB = (np.array([[int(c) for c in row] for row in CHIPS], dtype=np.float32) * 2 - 1)

SYM_QUAL_THR = 0.45     # порог качества символа (доля от максимума корреляции 32)
MAX_FRAME_BYTES = 127   # длина PSDU: 7 бит + резервный 0

# Сетка поиска
CFO_MAX_HZ = 200e3
CFO_STEP_HZ = 10e3
CFO_GRID = np.arange(-CFO_MAX_HZ, CFO_MAX_HZ + 1.0, CFO_STEP_HZ)   # шаг 10 кГц
CLK_GRID = (0.0, 0.5, 1.0, 1.5)   # тактовые сдвиги, сэмплов (шаг 0.5)

# Вспышки и окна
BURST_THR = 2.2            # порог огибающей (x медианы)
BURST_DS = 10              # децимация огибающей (max на 10 сэмплов)
MIN_BURST_US = 300         # диапазон длительностей вспышек Beacon Request
MAX_BURST_US = 1500
PRE_MARGIN_S = 400e-6      # запас перед вспышкой (преамбула + фронт)
SYNC_WINDOW_S = 800e-6     # окно поиска преамбулы+SFD от начала окна
POST_MARGIN_S = 9e-3       # запас после вспышки (хвост кадра до 127 байт)

LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'logs')
TABLE_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                          'zigbee_table_custom.json')
FTYPE = {0: 'beacon', 1: 'data', 2: 'ack', 3: 'command'}


# ---------------------------------------------------------------- CRC и кадры

def crc16(data):
    """CRC-16 poly 0x1021 в LSB-first форме 0x8408, init 0 (= CRC-16/KERMIT init 0)."""
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc & 0xFFFF


def syms_to_bytes(syms):
    """Символы -> октеты: 2 символа на октет (младший ниббл первым), биты LSB-first."""
    s = np.asarray(syms, dtype=np.int64)
    bits = ((s[:, None] >> np.arange(4)) & 1).reshape(-1)      # b0 первым
    return (bits.reshape(-1, 8) * (1 << np.arange(8))).sum(axis=1).astype(np.uint8)


def describe(frame):
    """Разбор кадра (с 6-байтным заголовком PHY): FCF, seq, PAN/addr, cmd, payload."""
    psdu = bytes(frame[6:-2])
    fcf = psdu[0] | (psdu[1] << 8) if len(psdu) >= 2 else 0
    t = FTYPE.get(fcf & 7, f'рез{fcf & 7}')
    parts = [f'FCF=0x{fcf:04X}({t})']
    k = 2
    if len(psdu) > k:
        parts.append(f'seq=0x{psdu[k]:02X}')
        k += 1
    if len(psdu) >= k + 2:
        parts.append(f'pan=0x{psdu[k] | psdu[k + 1] << 8:04X}')
        k += 2
    if len(psdu) >= k + 2:
        parts.append(f'dst=0x{psdu[k] | psdu[k + 1] << 8:04X}')
        k += 2
    if len(psdu) > k and (fcf & 7) == 3:
        parts.append(f'cmd=0x{psdu[k]:02X}')
        k += 1
    if len(psdu) > k:
        tail = ' '.join(f'{x:02X}' for x in psdu[k:14])
        parts.append('payload=' + tail + ('..' if len(psdu) > 14 else ''))
    return ' '.join(parts)


def check_crc(mac):
    """mac: PSDU+FCS. -> (crc_ok, score-нет). Сравнение вычисленного FCS с принятым."""
    crc = crc16(bytes(mac[:-2]))
    ok = mac[-2] == (crc & 0xFF) and mac[-1] == (crc >> 8)
    return bool(ok)


# ---------------------------------------------------------------- демодулятор

def shift_samples(z, delta):
    """Сдвиг последовательности вперёд на delta сэмплов (дробная часть — интерполяция)."""
    k = int(delta)
    z = z[k:]
    f = delta - k
    if f > 0 and len(z) > 1:
        z = z[:-1] * (1.0 - f) + z[1:] * f
    return z


def soft_chips(z, flip=False):
    """MSK-дискриминатор -> мягкие биполярные чипы: чип 1 -> +1, чип 0 -> -1.

    d[k] = angle(z[k+1]*conj(z[k])) = c*pi/4 + CFO; пара сэмплов даёт c*pi/2,
    постоянная CFO выпадает при корреляции со сбалансированными шаблонами.
    flip=True — инвертированный спектр (дискриминатор меняет знак).
    """
    d = np.angle(z[1:] * np.conj(z[:-1]))
    if flip:
        d = -d
    if len(d) % 2:
        d = d[:-1]
    pair = d[0::2] + d[1::2]
    return (pair * (4.0 / np.pi) - 1.0).astype(np.float32)


def despread(soft, templates):
    """Корреляция скользящего 32-чипового окна с шаблонами -> (символы, качество).

    Хвост дополняется нулями: окна у края сигнала остаются вычислимыми.
    """
    if len(soft) < 32:
        return np.zeros(0, np.int64), np.zeros(0, np.float32)
    soft = np.concatenate([soft, np.zeros(32, dtype=soft.dtype)])
    win = sliding_window_view(soft, 32)
    corr = win @ templates.T
    syms = np.argmax(corr, axis=1)
    qual = corr[np.arange(len(corr)), syms] * (1.0 / 32.0)
    return syms, qual


def find_sync(syms, qual, limit=64):
    """Позиции преамбулы+SFD (символы через 32 чипа: 8x0, затем 7, 0xA). -> [(p, L)...]"""
    good = (syms == 0) & (qual >= SYM_QUAL_THR)
    n = len(syms)
    out = []
    for p in np.flatnonzero(good):
        p = int(p)
        if p + 32 * 12 > n or len(out) >= limit:
            break
        idx = p + 32 * np.arange(12)
        if not good[p + 32 * np.arange(8)].all():
            continue
        if syms[idx[8]] != 7 or syms[idx[9]] != 0xA:
            continue
        if qual[idx[8]] < SYM_QUAL_THR or qual[idx[9]] < SYM_QUAL_THR:
            continue
        hi = int(syms[idx[11]])
        if hi > 7 or qual[idx[10]] < SYM_QUAL_THR or qual[idx[11]] < SYM_QUAL_THR:
            continue
        length = int(syms[idx[10]]) | (hi << 4)
        if length < 2:
            continue
        out.append((p, length))
    return out


def refine_cfo(z, f_c, clk, p, chips_count=512):
    """Точная оценка CFO: смещение дискриминатора относительно середины (pi/8/сэмпл)."""
    t = np.arange(len(z)) / FS
    zs = shift_samples(z * np.exp(-2j * np.pi * f_c * t), clk)[2 * p:]
    d = np.angle(zs[1:] * np.conj(zs[:-1]))
    k = min(len(d), chips_count * SPS)
    if k < 64:
        return f_c
    bias = float(np.mean(d[:k])) - np.pi / 8.0
    return f_c + bias * FS / (2.0 * np.pi)


def demod_window(z, cfo_grid=None, flip=False, sync_span=None, templates=CHIPB,
                 custom=False, words=None):
    """Перебор CFO и тактового сдвига в окне; лучший кадр (dict) или None.

    Двухступенчато: синхронизация на коротком окне, полный декод кадра — лениво.
    custom=True: синхронизация 8 одинаковых символов + SFD (7,10); нибблы через
    таблицу-словарь (строки шаблонов -> символ).
    """
    n = len(z)
    if n < 64 * SPS:
        return None
    if sync_span is None:
        sync_span = n
    sync_span = min(sync_span, n)
    if cfo_grid is None:
        cfo_grid = CFO_GRID
    t = np.arange(n) / FS
    best = None

    def finish(f, clk, p, syms, qual):
        """Декод кадра с позиции 0 среза (срез начинается с чипа p)."""
        r = decode_std(syms, qual, 0) if not custom else \
            decode_custom(syms, qual, 0, words, strict=False)
        if r is None:
            return None
        mac, ok, score, unk = r
        mb = bytes(mac)
        struct = (len(mb) >= 9 and mb[0:2] == b'\x01\x08'
                  and mb[3:7] == b'\xff\xff\xff\xff' and mb[7] == 0x07)
        cand = {'cfo': float(f), 'clk': float(clk), 'flip': flip, 'mac': mb,
                'crc_ok': ok, 'score': float(score), 'sample0': 2 * p,
                'length': int(len(mb)), 'unk': unk, 'struct': bool(struct)}
        return cand

    for f in cfo_grid:
        der = np.exp(-2j * np.pi * f * t[:sync_span])
        cand = []
        hdr = 4 if custom else 12               # SFD+LEN (custom) или преамбула+SFD+LEN
        for clk in CLK_GRID:
            zs = shift_samples(z[:sync_span] * der, clk)
            syms, qual = despread(soft_chips(zs, flip), templates)
            fs_ = find_sync_custom if custom else find_sync
            cand.extend((clk, p, L) for p, L in fs_(syms, qual))
        if not cand:
            continue
        der = np.exp(-2j * np.pi * f * t)
        for clk, p, L in cand:
            zs = shift_samples(z * der, clk)[2 * p: 2 * p + 64 * (hdr + 2 * L) + 128]
            syms, qual = despread(soft_chips(zs, flip), templates)
            c = finish(f, clk, p, syms, qual)
            if c is None:
                continue
            if best is None or (c['crc_ok'], c.get('struct', False), c['score']) > \
                    (best['crc_ok'], best.get('struct', False), best['score']):
                best = c
    if best is not None:
        best['cfo'] = refine_cfo(z, best['cfo'], best['clk'],
                                 best['sample0'] // 2, 256)
    return best


def decode_std(syms, qual, p):
    """Стандартный кадр с позиции p (чиповая позиция символа преамбулы).

    Символы через 32 чипа: 8x0, SFD (7,0xA), длина, PSDU+FCS.
    Порог качества — только заголовок; арбитр — CRC. -> (mac, crc_ok, score) | None
    """
    n = len(syms)
    idx = p + 32 * np.arange(12 + 2 * MAX_FRAME_BYTES)
    head = idx[:12]
    if head[-1] >= n:
        return None
    if (qual[head] < SYM_QUAL_THR).any():
        return None
    s = syms[head]
    if (s[:8] != 0).any() or s[8] != 7 or s[9] != 0xA:
        return None
    hi = int(s[11])
    if hi > 7:                                  # резервный бит длины должен быть 0
        return None
    length = int(s[10]) | (hi << 4)
    if length < 2:
        return None
    idx = idx[:12 + 2 * length]
    if idx[-1] >= n:
        return None
    frame = syms_to_bytes(syms[idx])           # заголовок PHY + PSDU (включая FCS)
    mac = frame[6:]                            # MAC: PSDU (length байт, включая FCS)
    ok = check_crc(mac)
    return mac, ok, float(qual[idx].mean()), None


# ---------------------------------------------------------------- custom-таблица

def load_custom_tables():
    """-> список таблиц: [{preamble, words, verified, pre_syms}]"""
    if os.path.isfile(TABLE_FILE):
        try:
            with open(TABLE_FILE) as f:
                j = json.load(f)
            out = []
            for t in j.get('tables', []):
                out.append({'preamble': t.get('preamble'),
                            'words': {int(k): v for k, v in t.get('words', {}).items()},
                            'verified': set(t.get('verified', [])),
                            'pre_syms': int(t.get('pre_syms', 8))})
            return out
        except (json.JSONDecodeError, ValueError):
            return []
    return []


def save_custom_tables(tables):
    j = {'tables': [{'preamble': t['preamble'],
                     'words': {str(k): v for k, v in t['words'].items()},
                     'verified': sorted(int(v) for v in t['verified']),
                     'pre_syms': t.get('pre_syms', 8)} for t in tables]}
    with open(TABLE_FILE, 'w') as f:
        json.dump(j, f, indent=1)


def table_matrix(words):
    """Словарь symbol->word -> матрица 16x32 (+1/-1); неизвестные — шумовая строка."""
    m = np.full((16, 32), 0.01, np.float32)
    m[:, ::2] = -0.01                            # детерминированная «слабая» строка
    for s, w in words.items():
        m[s] = np.array([1.0 if c == '1' else -1.0 for c in w], np.float32)
    return m


def decode_custom(syms, qual, p, words, strict=True):
    """Кадр custom-таблицей: 8 одинаковых символов + SFD (7,10) + длина + PSDU.

    strict=True: неизвестные нибблы => None. strict=False: неизвестные заменяются
    нулём, кадр помечается crc_ok=False и возвращаются позиции неизвестных нибблов
    (для дообучения). -> (mac, crc_ok, score, unk_pos) | None
    """
    if not words:
        return None
    n = len(syms)
    idx = p + 32 * np.arange(4 + 2 * MAX_FRAME_BYTES)
    head = idx[:4]
    if head[-1] >= n:
        return None
    if (qual[head] < SYM_QUAL_THR).any():
        return None
    s = syms[head]
    if s[0] != 7 or s[1] != 10:
        return None
    hi = int(s[3])
    if hi > 7:
        return None
    length = int(s[2]) | (hi << 4)
    if length < 2:
        return None
    idx = idx[:4 + 2 * length]
    if idx[-1] >= n:
        return None
    if strict and (qual[idx] < SYM_QUAL_THR).any():
        return None
    nib = [int(v) if int(v) in words else None for v in syms[idx[4:]]]
    unk = [j for j, v in enumerate(nib) if v is None]
    if unk and strict:
        return None
    nib = [v if v is not None else 0 for v in nib]
    nib = np.asarray(nib, dtype=np.int64)
    mac = (nib[0::2] | (nib[1::2] << 4)).astype(np.uint8)
    ok = check_crc(mac) and not unk
    return mac, ok, float(qual[idx].mean()), unk


def repetition_sync(bits):
    """Поиск 8 повторов слова (32 чипа, stride 32). -> (позиция строки, счёт).

    Вырожденные слова (тишина/насыщение) игнорируются.
    """
    nw = len(bits) // 32
    if nw < 9:
        return 0, 0
    W = bits[:nw * 32].reshape(nw, 32)
    wsum = W.sum(axis=1)
    ok = (wsum >= 6) & (wsum <= 26)            # не тишина и не инверсия тишины
    eq = (W[:, None, :] == W[None, :, :]).all(axis=2) & ok[:, None] & ok[None, :]
    best_p, best_sc = 0, 0
    for p in range(nw - 8):
        sc = int(eq[p, p + 1:p + 8].sum())
        if sc > best_sc:
            best_p, best_sc = p, sc
    return best_p, best_sc


def solve_beacon_all(words, known, max_ham=6):
    """Все решения Beacon Request по словам данных (структура = арбитр).

    Позиции с одинаковым символом макета объединяются мажоритарно; значения
    нибблов структуры прибиты (SFD 0xA7 -> 7/10, LEN -> 10/0, FCF 01 08 ->
    1/0/8/0, PAN/ADDR FF -> 15, cmd 07 -> 7/0); неизвестные (seq, FCS)
    восстанавливаются перебором seq (фильтр CRC + инъективность).
    -> список (таблица {symbol: word}, mac_bytes)
    """
    if len(words) != 24 or any(len(w) != 32 for w in words):
        return []
    layout = [7, 10, 10, 0, 1, 0, 8, 0, -1, -1,
              15, 15, 15, 15, 15, 15, 15, 15, 7, 0, -2, -2, -2, -2]

    def ham(a, b):
        return sum(x != y for x, y in zip(a, b))

    word_of = {}
    for s in sorted(set(x for x in layout if x >= 0)):
        rows = [words[i] for i in range(24) if layout[i] == s]
        m = ''.join('1' if sum(r[i] == '1' for r in rows) * 2 >= len(rows) else '0'
                    for i in range(32))
        if max(ham(w, m) for w in rows) > max_ham:
            return []                            # разброс внутри группы велик
        word_of[s] = m

    val = {w: s for s, w in word_of.items()}     # word -> значение
    inv = dict(val)                              # значение -> word
    for s, w in known.items():
        if s in val and val[s] != w and ham(val[s], w) <= max_ham:
            return []                            # противоречие с таблицей
        val[w] = s
        inv.setdefault(s, w)

    w_sl, w_sh = words[8], words[9]
    wfa, wfb, wfc, wfd = words[20], words[21], words[22], words[23]
    v_sl, v_sh = val.get(w_sl), val.get(w_sh)
    v_fa = val.get(wfa)
    same_fc = (wfc == wfa)                       # fL1 и fH1 — одно слово
    cands = []
    v8s = range(16) if v_sl is None else [v_sl]
    v9s = range(16) if v_sh is None else [v_sh]
    for v8 in v8s:
        for v9 in v9s:
            seq = v8 | (v9 << 4)
            psdu = bytes([0x01, 0x08, seq, 0xFF, 0xFF, 0xFF, 0xFF, 0x07])
            crc = crc16(psdu)
            fcl, fch = crc & 0xFF, crc >> 8
            fv = [fcl & 0xF, fcl >> 4, fch & 0xF, fch >> 4]   # fL1, fL2, fH1, fH2
            if same_fc and fv[0] != fv[2]:
                continue                         # одно слово: fL1 == fH1
            exp = {w_sl: v8, w_sh: v9, wfa: fv[0], wfb: fv[1],
                   wfc: fv[2], wfd: fv[3]}
            seen = dict(inv)
            good = True
            for w, v in exp.items():
                if w in val and val[w] != v:
                    good = False                 # pin/таблица противоречит CRC
                    break
                if v in seen and seen[v] != w:
                    good = False                 # инъективность значений
                    break
                seen[v] = w
            if not good:
                continue
            new = dict(known)
            for s, w in word_of.items():
                if s in new and ham(new[s], w) > max_ham:
                    good = False
                    break
                new[s] = w
            for w, v in exp.items():
                if v in new and ham(new[v], w) > max_ham:
                    good = False
                    break
                new[v] = w
            if not good:
                continue
            cands.append((new, psdu + bytes([fcl, fch])))
    return cands


def solve_beacon(words, known, max_ham=6):
    """Уникальное решение (если ровно одно). -> (таблица, mac) | None"""
    cands = solve_beacon_all(words, known, max_ham)
    if len(cands) == 1:
        return cands[0]
    return None


def learn_fcs_words(z, best, words, verified=(), flip=None, max_ham=6):
    """Дообучение таблицы на кадре с CRC-BAD: структура Beacon Request должна
    сходиться по известным символам, нибблы seq известны, FCS вычисляется по CRC,
    слова на позициях FCS записываются в таблицу (значения, подтверждённые ранее
    CRC-кадром, не перезаписываются). -> new_words | None"""
    mac = bytes(best['mac'])
    if len(mac) < 9:
        return None
    L = len(mac)
    if mac[0] != 0x01 or mac[1] != 0x08 or mac[3:7] != b'\xff\xff\xff\xff' \
            or mac[7] != 0x07:
        return None
    seq = mac[2]
    if (seq & 0xF) not in words or (seq >> 4) not in words:
        return None                              # нибблы seq неизвестны
    crc = crc16(mac[:-2])
    fcl, fch = crc & 0xFF, crc >> 8
    assign = {20: fcl & 0xF, 21: fcl >> 4, 22: fch & 0xF, 23: fch >> 4}
    if flip is None:
        flip = best['flip']
    p = best['sample0'] // 2
    n = len(z)
    t = np.arange(n) / FS
    zs = shift_samples(z * np.exp(-2j * np.pi * best['cfo'] * t), best['clk'])[2 * p:]
    soft = soft_chips(zs, flip)
    nw = 12 + 2 * L
    new = dict(words)
    wassign = {}
    for j, v in sorted(assign.items()):
        lo = 32 * (nw - 4 + (j - 20))
        seg = soft[lo:lo + 32]
        if len(seg) < 32:
            return None
        w = ''.join(str(int(x)) for x in (seg > 0))
        prev = wassign.get(w)
        if prev is not None and prev != v:
            return None                          # одно слово на разные значения
        if v in verified:
            continue                             # подтверждённая запись не трогаем
        wassign[w] = v
        new[v] = w
    if len(new) == len(words):
        return None
    return new


def learn_and_decode(z, cfo_grid=None):
    """Обучение custom-таблицы на вспышке с нуля (без опоры на таблицу).

    Повторы -> слово преамбулы; корреляция мягких чипов с этим словом даёт
    выравнивание; слова кадра читаются с циклическим сдвигом (перебор sh);
    структура Beacon Request + CRC дают набор таблиц-кандидатов (по одному
    на согласованное (seq, FCS) присваивание); каждая проверяется строгим
    повторным декодом этой же вспышки.
    -> (список таблиц-кандидатов [{words, verified}], лучший кадр | None)
    """
    n = len(z)
    best = None
    out = []
    for clk in np.arange(0.0, 2.0, 0.25):
        zs = shift_samples(z, clk)
        for flip in (False, True):
            soft = soft_chips(zs, flip)
            bits = (np.concatenate([soft, np.zeros(32, np.float32)]) > 0)
            p_rep, sc = repetition_sync(bits[:len(soft)])
            if sc < 6:
                continue
            rows = [bits[p_rep * 32 + 32 * j: p_rep * 32 + 32 * (j + 1)]
                    for j in range(8)]
            wview = ''.join(str(int(np.round(np.mean([r[i] for r in rows]))))
                            for i in range(32))
            if not 6 <= wview.count('1') <= 26:
                continue
            tn = np.array([1 if c == '1' else -1 for c in wview], np.float32) / 16.0
            cc = np.correlate(soft, tn, mode='valid')
            amp = np.abs(cc)
            peaks = np.flatnonzero(amp >= 0.55 * amp.max())
            for peak in peaks[:16]:
                for base_off in (256, -64):
                    ds = int(peak) + base_off
                    if ds < 0 or ds + 768 > len(soft):
                        continue
                    words = [''.join(str(int(v))
                                     for v in bits[ds + 32 * i: ds + 32 * (i + 1)])
                             for i in range(24)]
                    for sh in range(32):
                        w2 = [w[sh:] + w[:sh] for w in words]
                        cands = solve_beacon_all(w2, {})
                        for sol_words, mac in cands:
                            h0 = sum(a != b for a, b in zip(sol_words[0], wview))
                            if h0 > 4:
                                continue     # таблица[0] != слово преамбулы
                            tmpl = table_matrix(sol_words)
                            t = np.arange(n) / FS
                            grid = CFO_GRID[::4] if cfo_grid is None else cfo_grid
                            for f in grid:
                                der = np.exp(-2j * np.pi * f * t)
                                for ph in CLK_GRID:
                                    zc = shift_samples(z * der, ph)
                                    syms, qual = despread(soft_chips(zc, flip), tmpl)
                                    for q, L in find_sync_custom(syms, qual):
                                        r = decode_custom_at(syms, qual, q,
                                                             sol_words, strict=True)
                                        if r is None:
                                            continue
                                        mac2, ok, score, unk = r
                                        if not ok or unk:
                                            continue
                                        cand = {'words': dict(sol_words),
                                                'verified': set(sol_words.keys())}
                                        if cand not in out:
                                            out.append(cand)
                                        frm = {'cfo': float(f), 'clk': float(ph),
                                               'flip': flip, 'mac': mac2,
                                               'crc_ok': True, 'score': float(score),
                                               'sample0': 2 * q,
                                               'length': int(len(mac2)), 'unk': []}
                                        if best is None or frm['score'] > best['score']:
                                            best = frm
            if best is not None:
                return out, best
    return out, best


def find_sync_custom(syms, qual, min_same=4, limit=32):
    """SFD-пара (символы 7,10 подряд) и >=min_same одинаковых символов перед ней.

    -> [(q, L)...], q — позиция символа SFD lo (PSDU начинается с q + 4 символа)
    """
    n = len(syms)
    out = []
    for q in range(32 * min_same, n - 32 * 4):
        if syms[q] != 7 or syms[q + 32] != 10:
            continue
        if qual[q] < SYM_QUAL_THR or qual[q + 32] < SYM_QUAL_THR:
            continue
        blk = syms[q - 32 * min_same:q:32]
        qq = qual[q - 32 * min_same:q:32]
        if (qq < SYM_QUAL_THR).any() or len(set(blk.tolist())) != 1:
            continue
        i2 = q + 32 * 2
        i3 = q + 32 * 3
        hi = int(syms[i3])
        if hi > 7 or qual[i2] < SYM_QUAL_THR or qual[i3] < SYM_QUAL_THR:
            continue
        length = int(syms[i2]) | (hi << 4)
        if length < 2:
            continue
        out.append((q, length))
        if len(out) >= limit:
            break
    return out


def decode_custom_at(syms, qual, q, words, strict=True):
    """Декод MAC-кадра от позиции SFD (q): 4 символа SFD+LEN, затем PSDU+FCS.

    -> (mac, crc_ok, score, unk_pos) | None  (см. decode_custom)
    """
    n = len(syms)
    length = int(syms[q + 32 * 2]) | (int(syms[q + 32 * 3]) << 4)
    if length < 2:
        return None
    nw = 4 + 2 * length
    idx = q + 32 * np.arange(nw)
    if idx[-1] >= n or (strict and (qual[idx] < SYM_QUAL_THR).any()):
        return None
    nib = [int(v) if int(v) in words else None for v in syms[idx[4:]]]  # PSDU+FCS
    unk = [j for j, v in enumerate(nib) if v is None]
    if unk and strict:
        return None
    nib = [v if v is not None else 0 for v in nib]
    nib = np.asarray(nib, dtype=np.int64)
    mac = (nib[0::2] | (nib[1::2] << 4)).astype(np.uint8)
    ok = check_crc(mac) and not unk
    return mac, ok, float(qual[idx].mean()), unk


# ---------------------------------------------------------------- модулятор (selftest)

def msk_modulate(chips):
    """MSK: phi((n+1)Tc) = phi(nTc) + c[n]*pi/2, кусочно-линейная phi, 4 MSPS."""
    c = np.asarray(chips, dtype=np.float64)
    inc = c * (np.pi / 2.0)
    phi = np.concatenate(([0.0], np.cumsum(inc)))
    k = np.arange(len(c) * SPS)
    nn = k // SPS
    fr = (k % SPS) / SPS
    return np.exp(1j * (phi[nn] + inc[nn] * fr))


def build_frame_chips(psdu):
    """PSDU -> (чипы, октеты кадра): преамбула 4x00, SFD 0xA7, длина, PSDU+FCS."""
    crc = crc16(psdu)
    octets = bytes([0, 0, 0, 0, 0xA7, len(psdu) + 2]) + psdu + bytes([crc & 0xFF, crc >> 8])
    syms = []
    for b in octets:
        syms += [b & 0xF, b >> 4]               # младший ниббл первым
    chips = np.array([int(c) for s in syms for c in CHIPS[s]], dtype=np.int64)
    return chips, octets


def impair(sig, snr_db, rng):
    """CFO ±200 кГц, фазовый сдвиг, дробная задержка (0..2 сэмпла), AWGN + защитные паузы."""
    x = np.concatenate([np.zeros(int(rng.integers(60, 300)), np.complex128), sig,
                        np.zeros(int(rng.integers(60, 300)), np.complex128)])
    t = np.arange(len(x)) / FS
    cfo = rng.uniform(-CFO_MAX_HZ, CFO_MAX_HZ)
    ph = rng.uniform(0.0, PI2)
    x = shift_samples(x * np.exp(1j * (PI2 * cfo * t + ph)), rng.uniform(0.0, 2.0 * SPS))
    pn = 10.0 ** (-snr_db / 10.0)               # мощность сигнала = 1
    x = x + np.sqrt(pn / 2.0) * (rng.standard_normal(len(x))
                                 + 1j * rng.standard_normal(len(x)))
    return x, cfo


def random_psdu(rng):
    """Data-кадр: FCF 0x01 0x08, seq, dest PAN 0xFFFF, dest 0xFFFF, cmd 0x07, payload."""
    psdu = bytearray([0x01, 0x08, int(rng.integers(0, 256)),
                      0xFF, 0xFF, 0xFF, 0xFF, 0x07])
    psdu += bytes(int(rng.integers(0, 256)) for _ in range(int(rng.integers(2, 8))))
    return bytes(psdu)


def selftest(runs=20):
    """Таблица прогонов по SNR 20/15/10/5 дБ; зелёный = 20/20 на SNR>=10."""
    assert crc16(b'123456789') == 0x2189, 'CRC-16/KERMIT: неверное check-значение'
    rng = np.random.default_rng(20260704)
    print(f'SELFTEST: {runs} прогонов на SNR, CFO ±{CFO_MAX_HZ/1e3:.0f} кГц '
          f'(шаг {CFO_STEP_HZ/1e3:.0f} кГц), такт {CLK_GRID}, SNR по сэмплам 4 МГц')
    print(f'{"SNR,дБ":>7} {"кадров":>9} {"CRC OK":>8} {"байты==tx":>10} '
          f'{"|dCFO|,кГц":>11}')
    all_ok = True
    for snr in (20, 15, 10, 5):
        ok = crc_ok = byte_ok = 0
        cerrs = []
        for _ in range(runs):
            psdu = random_psdu(rng)
            chips, _ = build_frame_chips(psdu)
            x, cfo = impair(msk_modulate(chips), snr, rng)
            r = demod_window(x)
            if r is not None:
                ok += 1
                crc_ok += int(r['crc_ok'])
                byte_ok += int(r['mac'][:-2] == psdu)
                cerrs.append(abs(r['cfo'] - cfo) / 1e3)
        err = float(np.mean(cerrs)) if cerrs else float('nan')
        print(f'{snr:>7} {ok:>6}/{runs} {crc_ok:>8} {byte_ok:>10} {err:>11.1f}')
        if snr >= 10 and (ok < runs or byte_ok < runs):
            all_ok = False
    print('РЕЗУЛЬТАТ:', 'ЗЕЛЁНЫЙ (все SNR>=10 дБ: 20/20, CRC и байты верны)'
          if all_ok else 'КРАСНЫЙ (есть сбои на SNR>=10 дБ)')
    return all_ok


# ---------------------------------------------------------------- IQ-файл и вспышки

def load_mag_chunk(path, start, count):
    with open(path, 'rb') as f:
        f.seek(start * 2)
        raw = np.fromfile(f, dtype=np.int8, count=count * 2)
    n = len(raw) // 2
    i = raw[0:2 * n:2].astype(np.float32)
    q = raw[1:2 * n:2].astype(np.float32)
    return np.sqrt(i * i + q * q), n


def find_bursts(path, total):
    """Проход 1: огибающая (max на 10 сэмплов) -> вспышки 300–1500 мкс."""
    chunk = 20_000_000
    env, pos = [], 0
    while pos < total:
        m, n = load_mag_chunk(path, pos, chunk)
        k = len(m) // BURST_DS
        env.append(m[:k * BURST_DS].reshape(k, BURST_DS).max(axis=1))
        pos += n
    env = np.concatenate(env)
    floor = float(np.median(env))
    above = env > floor * BURST_THR
    edges = np.diff(above.astype(np.int8))
    starts = np.flatnonzero(edges > 0) + 1
    ends = np.flatnonzero(edges < 0) + 1
    if above[0]:
        starts = np.r_[0, starts]
    if above[-1]:
        ends = np.r_[ends, len(above)]
    bursts, short, long = [], 0, 0
    for s, e in zip(starts, ends):
        us = (e - s) * BURST_DS * 1e6 / FS
        if MIN_BURST_US <= us <= MAX_BURST_US:
            bursts.append((int(s * BURST_DS), int(e * BURST_DS)))
        elif us < MIN_BURST_US:
            short += 1
        else:
            long += 1
    return bursts, short, long, floor


def load_iq(path, a, b):
    with open(path, 'rb') as f:
        f.seek(a * 2)
        raw = np.fromfile(f, dtype=np.int8, count=(b - a) * 2)
    n = len(raw) // 2
    return raw[0:2 * n:2].astype(np.float32) + 1j * raw[1:2 * n:2].astype(np.float32)


# ---------------------------------------------------------------- анализ файла

def analyze_file(path, freq_hz):
    """Двухфазный разбор: поиск вспышек и таблиц-кандидатов, затем финальный
    декод лучшей таблицей (устройств с разными таблицами может быть несколько)."""
    total = os.path.getsize(path) // 2
    bursts, short, long, floor = find_bursts(path, total)
    print(f'\n=== {os.path.basename(path)} ({freq_hz/1e6:.1f} МГц): {total / FS:.1f} с | '
          f'вспышек 300–1500 мкс: {len(bursts)} (короче: {short}, длиннее: {long}, '
          f'пол {floor:.1f})', flush=True)
    tables = load_custom_tables()
    learn_fails = 0
    tbl_fails = 0
    wins = []                                    # окна вспышек для финального прохода
    std_frames = []                              # кадры стандартного декода
    std_bad = std_none = 0
    for i, (a, b) in enumerate(bursts):
        wa = max(0, a - int(PRE_MARGIN_S * FS))
        wb = min(total, b + int(POST_MARGIN_S * FS))
        z = load_iq(path, wa, wb)
        sync_span = min(len(z), int(SYNC_WINDOW_S * FS))
        r = demod_window(z, sync_span=sync_span)
        if r is None:
            r = demod_window(z, sync_span=sync_span, flip=True)
        if r is not None and r['crc_ok']:
            mac = bytes(r['mac'])
            L = r['length']
            std_frames.append({
                'n': i, 't_s': round((wa + r['sample0']) / FS, 6),
                'cfo_khz': round(r['cfo'] / 1e3, 1), 'clk': r['clk'],
                'mode': 'стандарт', 'length': L,
                'dur_us': round((12 + 2 * L) * 32 / CHIP_RATE * 1e6, 1),
                'score': round(r['score'], 3), 'crc': 'OK', 'hex': mac.hex(' ').upper(),
                'desc': describe(bytes([0, 0, 0, 0, 0xA7, L]) + mac)})
            wins.append(None)                    # финальный проход не нужен
            continue
        wins.append({'i': i, 'wa': wa, 'z': z, 'std': r})
    if std_frames:
        return std_frames                        # стандартный передатчик — готово

    # фаза A: таблицы из кеша + обучение кандидатов на необработанных вспышках
    for t in tables:
        t['ok'] = 0
    for rec in wins:
        if rec is None or rec.get('done'):
            continue
        if tbl_fails >= 20:                      # таблицы не подходят — не тратим время
            continue
        z, sync_span = rec['z'], min(len(rec['z']), int(SYNC_WINDOW_S * FS))
        matched = False
        for t in tables:
            tmpl = table_matrix(t['words'])
            for fl in (False, True):
                r = demod_window(z, sync_span=sync_span, templates=tmpl,
                                 custom=True, words=t['words'], flip=fl)
                if r is not None and r['crc_ok']:
                    t['ok'] += 1
                    rec['done'] = True
                    rec['best_tbl'] = t
                    matched = True
                    break
                if r is not None and not r['crc_ok']:
                    rec.setdefault('bad_tbl', set()).update(r['unk'])
        if not matched:
            tbl_fails += 1
        nw2 = None
        if not rec.get('done'):
            # дообучение: неизвестные нибблы FCS -> CRC-вычисление -> слова в таблицу
            for t in tables:
                tmpl = table_matrix(t['words'])
                for fl in (False, True):
                    r = demod_window(z, sync_span=sync_span, templates=tmpl,
                                     custom=True, words=t['words'], flip=fl)
                    if r is None or r['crc_ok'] or not r.get('unk'):
                        continue
                    nw2 = learn_fcs_words(z, r, t['words'], t['verified'],
                                          flip=fl)
                    if not nw2:
                        continue
                    t['words'] = nw2
                    tmpl = table_matrix(nw2)
                    r2 = demod_window(z, sync_span=sync_span, templates=tmpl,
                                      custom=True, words=nw2, flip=fl)
                    if r2 is not None and r2['crc_ok']:
                        t['ok'] += 1
                        rec['done'] = True
                        rec['best_tbl'] = t
                        mc = bytes(r2['mac'])
                        vc = crc16(mc[:-2])
                        t['verified'].update({vc & 0xF, (vc >> 4) & 0xF,
                                              (vc >> 8) & 0xF, (vc >> 12) & 0xF})
                        dirty = True
                        break
                if rec.get('done'):
                    break
        nw3 = None
        if not rec.get('done') and learn_fails < 10:
            learn_fails += 1
            cands, frm = learn_and_decode(z)
            for cand in cands:
                dup = any(cand['words'] == t['words'] for t in tables)
                if not dup:
                    tables.append({'words': dict(cand['words']),
                                   'verified': set(cand['verified']),
                                   'preamble': None, 'ok': 0})
                    dirty = True
            for t in tables:
                tmpl = table_matrix(t['words'])
                for fl in (False, True):
                    r = demod_window(z, sync_span=sync_span, templates=tmpl,
                                     custom=True, words=t['words'], flip=fl)
                    if r is not None and r['crc_ok']:
                        t['ok'] += 1
                        rec['done'] = True
                        rec['best_tbl'] = t
                        break
                if rec.get('done'):
                    break

    # фаза B: лучшая таблица по числу CRC-кадров; финальный декод всех вспышек
    good = [t for t in tables if t['ok'] > 0]
    frames = []
    bad_cnt = 0
    no_sync = 0
    if good:
        t = max(good, key=lambda t: t['ok'])
        tmpl = table_matrix(t['words'])
        print(f'  таблица устройства: {len(t["words"])} символов, '
              f'CRC-кадров на фазе поиска: {t["ok"]}')
        for rec in wins:
            if rec is None:
                continue
            z, sync_span = rec['z'], min(len(rec['z']), int(SYNC_WINDOW_S * FS))
            r = None
            for fl in (False, True):
                r = demod_window(z, sync_span=sync_span, templates=tmpl,
                                 custom=True, words=t['words'], flip=fl)
                if r is not None and r['crc_ok']:
                    break
            if r is None:
                no_sync += 1
                continue
            mac = bytes(r['mac'])
            L = r['length']
            frames.append({
                'n': rec['i'], 't_s': round((rec['wa'] + r['sample0']) / FS, 6),
                'cfo_khz': round(r['cfo'] / 1e3, 1), 'clk': r['clk'],
                'mode': 'custom', 'length': L,
                'dur_us': round((12 + 2 * L) * 32 / CHIP_RATE * 1e6, 1),
                'score': round(r['score'], 3), 'crc': 'OK' if r['crc_ok'] else 'BAD',
                'hex': mac.hex(' ').upper(),
                'desc': describe(bytes([0, 0, 0, 0, 0xA7, L]) + mac)
                if r['crc_ok'] else ''})
        bad_cnt = sum(1 for f in frames if f['crc'] == 'BAD')
    else:
        no_sync = sum(1 for rec in wins if rec is not None)
    print(f'  декодировано кадров: {len(frames)}, без синхронизации: {no_sync}, '
          f'отбраковано по CRC: {bad_cnt}')
    if std_frames or frames:
        print(f'\n{"N":>3} {"t,с":>10} {"CFO,кГц":>8} {"такт":>5} {"длина":>6} '
              f'{"CRC":>4}  режим | hex | разбор')
        for f in frames + std_frames:
            print(f'{f["n"]:>3} {f["t_s"]:>10.6f} {f["cfo_khz"]:>8.1f} {f["clk"]:>5.1f} '
                  f'{f["length"]:>6} {f["crc"]:>4}  {f["mode"][:9]:>9} | {f["hex"][:47]}'
                  + (f' | {f["desc"]}' if f['desc'] else ''))
    if frames:
        uniq = {}
        for f in frames:
            if f['crc'] == 'OK':
                uniq[f['hex']] = uniq.get(f['hex'], 0) + 1
        print(f'\nуникальных кадров (CRC OK): {len(uniq)}')
        for h, c in sorted(uniq.items(), key=lambda kv: -kv[1]):
            print(f'  x{c}: {h}')
    if any(t.get('ok', 0) > 0 for t in tables) and any(t['words'] for t in tables):
        save_custom_tables(tables)
        print('custom-таблицы сохранены:', TABLE_FILE)
    return frames


def main():
    ap = argparse.ArgumentParser(
        description='Декодер IEEE 802.15.4 (Zigbee) OQPSK/MSK из IQ-записей HackRF')
    ap.add_argument('--selftest', action='store_true',
                    help='синтетический самотест по SNR 20/15/10/5 дБ')
    ap.add_argument('--file', help='декодировать готовую IQ-запись (.cs8)')
    ap.add_argument('--freq', type=float, default=2405e6,
                    help='несущая, Гц (метка канала, по умолч. 2405e6)')
    ap.add_argument('--rate', type=int, default=FS,
                    help='частота дискретизации, Гц (по умолч. 4000000)')
    ap.add_argument('--runs', type=int, default=20, help='прогонов на SNR в selftest')
    args = ap.parse_args()

    if args.rate != FS:
        sys.exit('Поддерживается только 4 MSPS (2 сэмпла на чип)')

    if args.selftest:
        t0 = time.time()
        ok = selftest(args.runs)
        print(f'время: {time.time() - t0:.1f} с')
        sys.exit(0 if ok else 1)

    if args.file:
        path = os.path.abspath(args.file)
        t0 = time.time()
        frames = analyze_file(path, args.freq)
        os.makedirs(LOG_DIR, exist_ok=True)
        logf = os.path.join(LOG_DIR, 'zigbee_log.jsonl')
        rec = {'ts': datetime.now(timezone.utc).isoformat(), 'source': os.path.basename(path),
               'freq_hz': args.freq, 'frames': frames,
               'decode_seconds': round(time.time() - t0, 1)}
        with open(logf, 'a') as f:
            f.write(json.dumps(rec, ensure_ascii=False) + '\n')
        print(f'\nлог: {logf} ({time.time() - t0:.1f} с)')
        sys.exit(0)

    ap.print_help()


if __name__ == '__main__':
    main()
