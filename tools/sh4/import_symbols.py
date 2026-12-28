#!/usr/bin/env python3
"""Turn match_lib.py's funcmap into this project's symbol files.

Usage: import_symbols.py <funcmap.tsv> <known symbols dir> <new 1ST_READ.BIN> <new symbols dir>
Writes native.tsv, sdk_symbols.tsv and manual.tsv (names carried over + entries found by
scanning the data for code addresses the analysis missed).
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze
fm, src, binp, dst = sys.argv[1:5]
rows = lambda p: [l.rstrip('\n').split('\t') for l in open(p, encoding='utf-8') if l.strip()]
m = {r[0]: r[1] for r in rows(fm)[1:]}
skip = {'n_pl_init', 'n_pl_read'}            # Sega play log: not linked into this game
with open(dst + '/native.tsv', 'w', encoding='utf-8') as o:
    o.write('address\tnative\tnotes\n')
    for r in rows(src + '/native.tsv')[1:]:
        if r[1] in skip: continue
        if r[0] not in m: print('no match for', r); continue
        o.write(f'{m[r[0]]}\t{r[1]}\t{r[2].split(":")[0]} (CCS {r[0]})\n')
sym = {}
for r in rows(src + '/sdk_symbols.tsv')[1:]:
    if r[0] in m and len(r) > 1 and r[1]: sym[m[r[0]]] = r[1:]
with open(dst + '/sdk_symbols.tsv', 'w', encoding='utf-8') as o:
    o.write('address\tname\tlibrary\tnotes\n')
    for a in sorted(sym): o.write(a + '\t' + '\t'.join(sym[a]) + '\n')
img = analyze.Image(open(binp, 'rb').read(), 0x8C010000)
fs = analyze.run(img, 0x8C010000)
code, pools, sw = set(), set(), set()
for f in fs.values():
    code |= set(f.insns); pools |= f.pools
    for _, _, e in f.switches: sw |= set(e)
hi = max(f.hi for f in fs.values() if not f.bad)
extra = set()
for off in range(0, len(img.d) - 3, 4):
    a = img.base + off
    if a in code: continue
    v = img.u32(a)
    if img.ok(v) and v < hi and not v & 1 and v not in fs and v not in code and v not in pools and v not in sw:
        p = analyze.Func(v, 'probe'); analyze.explore(img, p, fs.keys(), limit=4000)
        if not p.bad and any(i.kind in ('ret', 'ijmp', 'br', 'rte') for i in p.insns.values()): extra.add(v)
with open(dst + '/manual.tsv', 'w', encoding='utf-8') as o:
    o.write('address\tname\tlibrary\tnotes\n')
    done = set()
    for r in rows(src + '/manual.tsv')[1:]:
        if r[0] in m and len(r) > 1 and r[1] and m[r[0]] not in done:
            done.add(m[r[0]]); o.write(f'{m[r[0]]}\t{r[1]}\t{r[2]}\tmatched to CCS {r[0]}\n')
    for v in sorted(extra):
        if '%08X' % v not in done: o.write(f'{v:08X}\t\t\tfound by scanning data for code addresses\n')
print(len(sym), 'symbols,', len(extra), 'extra entries')
