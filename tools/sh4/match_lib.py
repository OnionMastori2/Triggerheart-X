#!/usr/bin/env python3
"""Carry library symbols from one analysed Katana game to another.

Usage: match_lib.py <known 1ST_READ.BIN> <known entries.tsv> <new 1ST_READ.BIN> <outdir>

Statically linked SDK/CRI objects are byte-identical between games that use the same
library build, apart from relocated literals and bsr displacements. A function is hashed
with those masked out. Unique hashes are matched first; then ambiguous ones are resolved
through already matched callers/callees (same position in the call sequence) and through
address-order neighbours. Literals of matched pairs also vote for data address pairs.

Writes funcmap.tsv (known, new, how) and datamap.tsv (known, new, votes, rivals).
"""
import os, sys, hashlib
from collections import defaultdict, Counter
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze

def norm(img, f, strict=True):
    out = []
    for pc in sorted(f.insns):
        i, op = f.insns[pc], f.insns[pc].op
        if i.kind == 'call' or (i.kind == 'br' and i.target in f.tails): op &= 0xF000
        elif i.pcload is not None and not strict: op &= 0xFF00
        out.append((pc - f.entry, op) if strict else op)
    # small literals (not addresses) are part of the identity
    lits = tuple(v for _, v in sorted(f.consts) if not (0x8C000000 <= v < 0x8D000000 or 0xAC000000 <= v < 0xAD000000))
    return hashlib.md5(repr((out, lits)).encode()).hexdigest()

def seq(f):
    """Call targets in address order."""
    r = [(pc, i.target) for pc, i in f.insns.items() if i.kind == 'call' or (i.kind == 'br' and i.target in f.tails)]
    r += [(pc, t) for pc, t in f.icalls] + list(f.jmp_const.items())
    return [t for _, t in sorted(r, key=lambda p: p[0])]

def run(ka, ke, na, ne=None):
    ki, ni = (analyze.Image(open(p, 'rb').read(), 0x8C010000) for p in (ka, na))
    kf = analyze.run(ki, 0x8C010000, analyze.load_entries(ke))
    nf = analyze.run(ni, 0x8C010000, analyze.load_entries(ne))
    m, how, used = {}, {}, {}
    def add(a, b, h):
        if a in m or b in used or a not in kf or b not in nf: return False
        m[a] = b; how[a] = h; used[b] = a; return True
    HK = {s: {e: norm(ki, f, s) for e, f in kf.items()} for s in (True, False)}
    HN = {s: {e: norm(ni, f, s) for e, f in nf.items()} for s in (True, False)}
    for strict, tag in ((True, 'exact'), (False, 'shifted')):
        A, B = defaultdict(list), defaultdict(list)
        for e, h in HK[strict].items(): A[h].append(e)
        for e, h in HN[strict].items(): B[h].append(e)
        for h, l in A.items():
            if len(l) == 1 == len(B.get(h, ())) and len(kf[l[0]].insns) >= 8: add(l[0], B[h][0], tag)
    ks, ns = sorted(kf), sorted(nf); kp = {e: i for i, e in enumerate(ks)}; np = {e: i for i, e in enumerate(ns)}
    changed = True
    while changed:
        changed = False
        for a, b in list(m.items()):
            sa, sb = seq(kf[a]), seq(nf[b])
            if len(sa) == len(sb):
                for x, y in zip(sa, sb):
                    if x in kf and y in nf and x not in m and y not in used:
                        same = HK[False][x] == HN[False][y]
                        if same or how[a] in ('exact', 'shifted'): changed |= add(x, y, 'call' if same else 'call~')
            for d in (1, -1):
                i, j = kp[a] + d, np[b] + d
                if 0 <= i < len(ks) and 0 <= j < len(ns) and HK[False][ks[i]] == HN[False][ns[j]]:
                    changed |= add(ks[i], ns[j], 'next')
    votes = defaultdict(Counter)
    for a, b in m.items():
        if how[a] == 'call~': continue
        ca, cb = sorted(kf[a].consts), sorted(nf[b].consts)
        if len(ca) != len(cb): continue
        for (_, x), (_, y) in zip(ca, cb):
            if 0x8C000000 <= x < 0x8D000000 and 0x8C000000 <= y < 0x8D000000: votes[x][y] += 1
    return ki, ni, kf, nf, m, how, votes

if __name__ == '__main__':
    ka, ke, na, out = sys.argv[1:5]
    ki, ni, kf, nf, m, how, votes = run(ka, ke, na)
    os.makedirs(out, exist_ok=True)
    with open(out + '/funcmap.tsv', 'w') as o:
        o.write('known\tnew\thow\tinsns\n')
        for a in sorted(m): o.write(f'{a:08X}\t{m[a]:08X}\t{how[a]}\t{len(kf[a].insns)}\n')
    with open(out + '/datamap.tsv', 'w') as o:
        o.write('known\tnew\tvotes\trivals\n')
        for x in sorted(votes):
            c = votes[x].most_common(2); o.write(f'{x:08X}\t{c[0][0]:08X}\t{c[0][1]}\t{c[1][1] if len(c) > 1 else 0}\n')
    print(len(m), 'functions', Counter(how.values()), len(votes), 'data addresses')
