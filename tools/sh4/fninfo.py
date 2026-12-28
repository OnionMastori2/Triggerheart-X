#!/usr/bin/env python3
"""One-screen summary of functions, for naming by hand.

Usage: fninfo.py <1ST_READ.BIN> <analysis_dir> <symbols.tsv> <regions.tsv> ADDR [ADDR ...] [-n LISTING_LINES]
"""
import argparse, csv, os, struct, sys
from collections import defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze, hwmap
from sh4dis import decode

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin'); ap.add_argument('analysis'); ap.add_argument('symbols'); ap.add_argument('regions')
    ap.add_argument('addrs', nargs='+'); ap.add_argument('-n', type=int, default=16)
    a = ap.parse_args()
    img = analyze.Image(open(a.bin, 'rb').read(), 0x8C010000)
    funcs = analyze.run(img, 0x8C010000)
    sym = {}
    for line in open(a.symbols, encoding='utf-8'):
        if line.startswith('#') or line.startswith('address'): continue
        p = line.rstrip('\n').split('\t')
        if p[1]: sym[int(p[0], 16)] = p[1]
    regs = [(int(r['start'], 16), int(r['end'], 16), r['library']) for r in csv.DictReader(open(a.regions), delimiter='\t')]
    lib = lambda x: next((l for lo, hi, l in regs if lo <= x < hi), '?')
    callers = defaultdict(set)
    for f in funcs.values():
        for t in f.calls | f.tails: callers[t].add(f.entry)
    def label(x):
        return f'{x:08X}' + (f' {sym[x]}' if x in sym else '') + f' [{lib(x)}]'
    for s in a.addrs:
        e = int(s, 16); f = funcs.get(e)
        print('=' * 78)
        if not f:
            print(f'{e:08X}: not a function entry'); continue
        hw = sorted({t for _, v in f.consts if (t := hwmap.hw_tag(v))})
        strs = [img.cstr(v) for _, v in f.consts if img.cstr(v)]
        consts = sorted({v for _, v in f.consts if not img.cstr(v) and not hwmap.hw_tag(v)})
        fpu = sum(1 for i in f.insns.values() if i.mn.startswith('f'))
        print(f'{label(e)}  insns={len(f.insns)} fpu={fpu} callers={len(callers[e])} '
              f'({", ".join(sorted({lib(c) for c in callers[e]}))})')
        if hw: print('  hw:', ', '.join(hw))
        if f.syscalls: print('  syscalls:', ', '.join(f'{v:08X}' for _, v in f.syscalls))
        if strs: print('  strings:', ' | '.join(s[:40].replace('\n', '/') for s in strs[:6]))
        if consts: print('  consts:', ' '.join(f'{v:#x}' for v in consts[:14]))
        cs = sorted(f.calls | f.tails)
        if cs: print('  calls:', '; '.join(label(c) for c in cs[:12]) + (' ...' if len(cs) > 12 else ''))
        nic = sum(1 for _, t in f.icalls if t is None)
        if nic: print(f'  indirect calls: {nic}')
        for pc in sorted(f.insns)[:a.n]:
            print(f'    {pc:08x}  {f.insns[pc].mn}')

if __name__ == '__main__':
    main()
