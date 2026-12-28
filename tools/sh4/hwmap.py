#!/usr/bin/env python3
"""Classify functions by the Dreamcast hardware they touch (README §5.2 step 4).

Re-runs the analyze.py discovery, then for each function looks at the
constants it loads (literal pools, mova) and its FPU vector instructions.

Usage: hwmap.py <1ST_READ.BIN> <analysis_dir>   -> <analysis>/hw.tsv, prints a summary
"""
import csv, os, sys
from collections import Counter, defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze

# (start, end, tag) on the physical address (area 0-7 masked with 0x1FFFFFFF),
# or on the full address for P4 control registers (0xE0000000+).
AREA = [
    (0x005F6800, 0x005F6900, 'sysbus/dma'),     # SB_C2DST etc: ch2 DMA to TA, sort DMA
    (0x005F6900, 0x005F6A00, 'asic-irq'),       # interrupt status/mask (Holly)
    (0x005F6C00, 0x005F6D00, 'maple'),
    (0x005F7000, 0x005F7100, 'gdrom'),          # G1 ATA registers
    (0x005F7400, 0x005F7500, 'g1-dma'),         # GD DMA
    (0x005F7800, 0x005F7900, 'g2-dma'),         # AICA DMA
    (0x005F7C00, 0x005F7D00, 'pvr-dma'),
    (0x005F8000, 0x005FA000, 'pvr-reg'),        # PowerVR core / TA registers, palettes
    (0x00600000, 0x00680000, 'modem'),
    (0x00700000, 0x00710000, 'aica-reg'),
    (0x00710000, 0x00710010, 'aica-rtc'),
    (0x00800000, 0x00A00000, 'aica-ram'),
    (0x04000000, 0x05000000, 'vram64'),
    (0x05000000, 0x06000000, 'vram32'),
    (0x10000000, 0x10800000, 'ta-fifo'),
    (0x10800000, 0x11000000, 'ta-yuv'),
    (0x11000000, 0x12000000, 'ta-tex'),
]
P4 = [
    (0xE0000000, 0xE4000000, 'store-queue'),
    (0xFF000000, 0xFF000038, 'ccn'),            # MMU/cache control (CCR at FF00001C)
    (0xFF000038, 0xFF000040, 'qacr'),           # store-queue area control
    (0xFF800000, 0xFF800100, 'bsc'),
    (0xFFA00000, 0xFFA00100, 'dmac'),
    (0xFFC00000, 0xFFC00100, 'cpg/wdt'),
    (0xFFC80000, 0xFFC80100, 'rtc'),
    (0xFFD00000, 0xFFD00100, 'intc'),
    (0xFFD80000, 0xFFD80100, 'tmu'),
    (0xFFE00000, 0xFFE00100, 'sci'),
    (0xFFE80000, 0xFFE80100, 'scif'),
    (0xF4000000, 0xF5000000, 'oc-addr'),        # operand cache address array
    (0xF0000000, 0xF1000000, 'ic-addr'),
]
VEC = ('ftrv', 'fipr', 'fsca', 'fsrra')

MASKS = {0xFF000000, 0xF0000000, 0xFFFF0000, 0xFFF00000, 0xFFFFFF00, 0xE0000000, 0xFC000000, 0xF8000000}

def hw_tag(v):
    if v in MASKS:
        return None
    if v >= 0xE0000000:
        if v < 0xE4000000 and v & 0x1F:          # store-queue pointers are 32-byte aligned
            return None
        for lo, hi, t in P4:
            if lo <= v < hi: return t
        return None
    if 0x80000000 <= v < 0xC0000000:            # P1/P2 mirrors of areas 0-7
        p = v & 0x1FFFFFFF
        for lo, hi, t in AREA:
            if lo <= p < hi: return t
    if 0x10000000 <= v < 0x12000000:            # TA FIFO is used from P0 as well
        for lo, hi, t in AREA:
            if lo <= v < hi: return t
    return None

def main():
    binf, adir = sys.argv[1], sys.argv[2]
    img = analyze.Image(open(binf, 'rb').read(), 0x8C010000)
    funcs = analyze.run(img, 0x8C010000)
    names = {}
    p = os.path.join(adir, 'names.tsv')
    if os.path.exists(p):
        for r in csv.DictReader(open(p, encoding='utf-8'), delimiter='\t'):
            names[int(r['address'], 16)] = (r['name'], r['library'])
    rows, total = [], Counter()
    for e in sorted(funcs):
        f = funcs[e]
        tags = Counter()
        for pc, v in f.consts:
            t = hw_tag(v)
            if t: tags[t] += 1
        vec = Counter(ins.mn.split()[0] for ins in f.insns.values() if ins.mn.split()[0] in VEC)
        fpu = sum(1 for ins in f.insns.values() if ins.mn.startswith('f'))
        total.update(tags.keys())
        rows.append((e, len(f.insns), tags, vec, fpu, len(f.syscalls)))
    with open(os.path.join(adir, 'hw.tsv'), 'w') as o:
        o.write('entry\tinsns\thw\tvec\tfpu\tsyscalls\tname\tlibrary\n')
        for e, n, tags, vec, fpu, sc in rows:
            nm, lib = names.get(e, ('', ''))
            o.write(f'{e:08X}\t{n}\t' + ','.join(f'{k}:{v}' for k, v in sorted(tags.items())) +
                    '\t' + ','.join(f'{k}:{v}' for k, v in sorted(vec.items())) + f'\t{fpu}\t{sc}\t{nm}\t{lib}\n')
    print('functions touching each hardware block:')
    for t, n in total.most_common():
        fs = [e for e, _, tags, *_ in rows if t in tags]
        print(f'  {t:12} {n:4}  {min(fs):08X}-{max(fs):08X}')
    vf = [e for e, _, _, vec, *_ in rows if sum(vec.values()) >= 2]
    print(f'  {"vector-fpu":12} {len(vf):4}  (>=2 of ftrv/fipr/fsca/fsrra)  {min(vf):08X}-{max(vf):08X}')

if __name__ == '__main__':
    main()
