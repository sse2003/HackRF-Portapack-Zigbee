#!/usr/bin/env python3
"""Достройка кастомных чип-таблиц из IQ-захвата данных (не только beacon request).

Идея: таблица устройства фиксирует СООТВЕТСТВИЕ символ->слово, поэтому значения
неизвестных символов одинаковы во всех кадрах одного устройства. Кадры с малым
числом неизвестных нибблов решаются перебором под CRC-16/KERMIT==0, найденные
значения голосованием закрепляются за словами, таблица растёт до полных 16.

Использование: zigbee_complete.py <capture.cs8> <freq_hz>
"""
import numpy as np
import collections
import json, itertools, os, sys, collections

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zigbee_demod as zd

CAP = sys.argv[1] if len(sys.argv) > 1 else '/tmp/opencode/cap_ch11.cs8'
FREQ = float(sys.argv[2]) if len(sys.argv) > 2 else 2405e6
CFO_GRID = np.arange(-250e3, 250e3 + 1.0, 10e3)   # шире штатной: ловим -234 кГц

def main():
    frames = None
    if os.path.exists('/tmp/opencode/frames_cache.json'):
        try:
            j = json.load(open('/tmp/opencode/frames_cache.json'))
            if j.get('cap') == CAP:
                frames = j['frames']
                print(f'кадры из кэша: {len(frames)}')
        except Exception:
            frames = None
    tables = zd.load_custom_tables()
    for t in tables:
        t['isym'] = {int(k): w for k, w in t['words'].items()}
        t['inv'] = {w: int(k) for k, w in t['isym'].items()}
        t['mat'] = zd.table_matrix(t['words'])
        t['frames'] = []
    tmats = [t['mat'] for t in tables]

    if frames is None:
        total = os.path.getsize(CAP) // 2
        bursts, short, long, floor = zd.find_bursts(CAP, total)
        print(f'вспышек: {len(bursts)} (короче: {short}, длиннее: {long}, '
              f'пол {floor:.1f})', flush=True)
        frames = []
        for bi, (a, b) in enumerate(bursts):
            wa = max(0, a - int(zd.PRE_MARGIN_S * zd.FS))
            wb = min(total, b + int(zd.POST_MARGIN_S * zd.FS))
            z = zd.load_iq(CAP, wa, wb)
            t_ax = np.arange(len(z)) / zd.FS
            got = False
            for ti, t in enumerate(tables):
                if got:
                    break
                for fl in (False, True):
                    for cfo in CFO_GRID:
                        der = np.exp(-2j * np.pi * cfo * t_ax)
                        for clk in zd.CLK_GRID:
                            zs = zd.shift_samples(z * der, clk)
                            soft = zd.soft_chips(zs, fl)
                            if len(soft) < 500:
                                continue
                            syms, qual = zd.despread(soft, tmats[ti])
                            for (q, L) in zd.find_sync_custom(syms, qual):
                                if not (5 <= L <= 40):
                                    continue
                                nw = 4 + 2 * L
                                seg = soft[q: q + 32 * nw + 32]
                                if len(seg) < 32 * nw:
                                    continue
                                words = [''.join('1' if v > 0 else '0'
                                                 for v in seg[32 * k: 32 * k + 32])
                                         for k in range(nw)]
                                frames.append({'ti': ti, 'burst': bi, 'cfo': cfo,
                                               'clk': clk, 'flip': fl, 'L': L,
                                               'words': words})
                                got = True
                    if got:
                        break
            print(f'  вспышка {bi}: {"sync" if got else "-"}', flush=True)
        with open('/tmp/opencode/frames_cache.json', 'w') as f:
            json.dump({'cap': CAP, 'frames': frames}, f)
    print('кадры сохранены в frames_cache.json', flush=True)

    # -------- решение: брутфорс перестановок недостающих значений --------
    for ti, t in enumerate(tables):
        fr = [f for f in frames if f['ti'] == ti]
        if not fr:
            continue
        inv = dict(t['inv'])
        seen = set()
        fr2 = []
        for f in fr:
            key = tuple(f['words'])
            if key in seen:
                continue
            seen.add(key)
            fr2.append(f)
        fr = fr2
        known_vals = set(inv.values())
        missing_vals = sorted(set(range(16)) - known_vals)
        popc = lambda x: bin(x).count('1')
        cnt = collections.Counter()
        for f in fr:
            for k, w in enumerate(f['words']):
                if k >= 4:
                    cnt[w] += 1
        top = [w for w, c in cnt.most_common(300)]
        print(f'--- таблица {ti}: уникальных кадров {len(fr)}; '
              f'различных слов (PSDU) {len(cnt)}; топ-300 для кластеров',
          flush=True)

        # кластеризация слов по Хэммингу <= 6 (жадно по частоте)
        clusters = []
        for w in top:
            wi = int(w, 2)
            bestc = None; besth = 99
            for c in clusters:
                h = popc(c['canon'] ^ wi)
                if h < besth:
                    besth = h; bestc = c
            if bestc is not None and besth <= 6:
                bestc['freq'] += 1
            else:
                clusters.append({'canon': wi, 'freq': 1, 'val': None,
                                 'known': False})

        # соотнесение кластеров с известными словами таблицы
        for c in clusters:
            for word, sym in inv.items():
                if popc(int(word, 2) ^ c['canon']) <= 6:
                    c['val'] = sym
                    c['known'] = True
                    break
        labeled = [c for c in clusters if c['known']]
        unl = sorted([c for c in clusters if not c['known']],
                     key=lambda c: -c['freq'])
        print(f'    кластеров {len(clusters)}: известных {len(labeled)}, '
              f'свободных {len(unl)}', flush=True)
        if len(unl) < len(missing_vals):
            print('  свободных кластеров меньше значений — пропуск')
            continue

        def frame_val(f, assign):
            """-> nib список или None (слово вне кластеров)"""
            L = f['L']; ws = f['words']; nw = 4 + 2 * L
            if len(ws) != nw:
                return None
            nib = []
            for k in range(nw):
                w = ws[k]
                if k == 0: nib.append(7); continue
                if k == 1: nib.append(10); continue
                if k == 2: nib.append(L & 15); continue
                if k == 3: nib.append(L >> 4); continue
                wi = int(w, 2)
                bestv = None; besth = 99
                for c in clusters:
                    h = popc(c['canon'] ^ wi)
                    if h < besth:
                        besth = h; bestv = c['val']
                if besth > 6 or bestv is None:
                    return None
                nib.append(bestv)
            if nib[2] != (L & 15) or nib[3] != (L >> 4):
                return None
            return nib

        free = [c for c in unl[:len(missing_vals)]]
        others = unl[len(free):]
        sample = fr[:250]
        best = None
        for perm in itertools.permutations(missing_vals):
            for c, v in zip(free, perm):
                c['val'] = v
            ok = sum(1 for f in sample if frame_val(f, None) is not None)
            if best is None or ok > best[0]:
                best = (ok, list(perm), [c['canon'] for c in free])
                print(f'    perm {perm}: CRC-OK {ok}/{len(sample)}', flush=True)
        for c, v in zip(free, best[1]):
            c['val'] = v
        ok = sum(1 for f in fr if frame_val(f, None) is not None)
        print(f'  ЛУЧШАЯ перестановка {best[1]}: CRC-OK {ok} из {len(fr)}',
              flush=True)
        if ok >= 3:
            t['complete_inv'] = {w: v for w, v in inv.items()}
            for c in free:
                t['complete_inv'][format(c['canon'], '032b')] = c['val']
            t['good'] = ok
            shown = 0
            for f in fr:
                L = f['L']; ws = f['words']
                nw = 4 + 2 * L
                if len(ws) != nw:
                    continue
                nib = [full.get(w) for w in ws]
                if any(v is None for v in nib):
                    continue
                if nib[2] != (L & 15) or nib[3] != (L >> 4):
                    continue
                mac = bytes((nib[4 + 2 * k] | (nib[5 + 2 * k] << 4))
                            for k in range(L))
                if zd.check_crc(mac):
                    print(f"    кадр burst={f['burst']:>2} L={L:>2} "
                          f"{mac.hex(' ').upper()}")
                    shown += 1
                    if shown >= 14:
                        break
        else:
            t['good'] = 0
    # -------- выбор и сохранение --------
    ranked = sorted([t for t in tables if t.get('good', 0) > 0],
                    key=lambda t: -t['good'])
    print('\nрейтинг таблиц (по CRC-OK кадрам):')
    for t in ranked:
        print(f"  таблица (хороших кадров {t['good']}): символов "
              f"{len(t['complete_inv'])}/16, слов-кандидатов {len(t['complete_inv'])}")
    if not ranked:
        print('ни одна таблица не решена — данные не подошли')
        return
    out_tables = []
    for t in ranked[:2]:
        pairs = sorted(t['complete_inv'].items(), key=lambda kv: kv[1])
        out_tables.append({'preamble': None,
                           'words': {str(v): k for k, v in pairs},
                           'verified': sorted(v for _, v in pairs)})
    bak = '/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/zigbee_table_custom.json.bak'
    with open(bak, 'w') as f:
        json.dump({'tables': json.load(open('/mnt/d/LocalProjects/AI/HackRf/'
                                            'Portapack/Zigbee/'
                                            'zigbee_table_custom.json'))['tables']},
                  f, indent=1)
    with open('/mnt/d/LocalProjects/AI/HackRf/Portapack/Zigbee/'
              'zigbee_table_custom.json', 'w') as f:
        json.dump({'tables': out_tables}, f, indent=1)
    print(f'сохранено {len(out_tables)} таблиц (бэкап: {bak})')

if __name__ == '__main__':
    main()
