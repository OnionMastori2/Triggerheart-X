#!/usr/bin/env python3
"""Name library functions from the strings they reference (README §5.2 steps 1-2).

Reads the analyze.py output and writes:
  <analysis>/names.tsv   every function with a name or library tag
  <symbols>              address-sorted symbol list for the recompiler
                         (manual entries in symbols/manual.tsv override it)

Evidence, strongest first:
  self   the function's own error string names it: "(ADXF_Open)", "E2003 mwSfdStop:",
         "... in mwSndOpenPort"
  callee "X return error in Y": X is the call made just before the error path in Y
  lib    a library string (version banner, "Gdfs ...", "KAMUI2 ...") tags the library only
  range  an untagged function between two functions of the same library inherits it
         (statically linked objects are contiguous)

Usage: name_functions.py <1ST_READ.BIN> <analysis_dir> <symbols_out.tsv> [--manual manual.tsv]
"""
import argparse, csv, os, re, struct, sys
from collections import Counter, defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sh4dis import decode

IDENT = r'([A-Za-z_][A-Za-z0-9_]{3,})'
def good_name(n):
    return bool(re.search(r'[a-z]', n)) and ('_' in n or re.search(r'[a-z][A-Z]', n)) and \
        n.lower() not in ('illigal', 'illegal', 'parameter', 'return', 'error')

SELF_RULES = [
    re.compile(r'\(' + IDENT + r'\)\s*\.?\s*$'),                 # ...(ADXF_Open)
    re.compile(r'^E\w*[:\s]\s*' + IDENT + r'\s*[:;]'),            # E2003 mwSfdStop:  / E2007 mwSfdPause;
    re.compile(r'^E\w*:\s*' + IDENT + r'\s+(?:Illigal|Not|Cannot|Play|can)'),  # E1201:mwRnaCreate Illigal
    re.compile(r'^E\w*:\s*' + IDENT + r'\s+\w+->'),               # E1212:mwlRnaStartTrans rna->sj
    re.compile(r'\bin ' + IDENT + r'\s*$'),                        # ... in mwSndOpenPort
    re.compile(r'^E\w*\s+' + IDENT + r'\s*:'),                    # E0101101: mwPlyStartXxxx:
]
CALLEE_RULE = re.compile(r'^E\w*:\s*' + IDENT + r' return error')

LIB_PREFIX = [
    ('ADXSTM_', 'CRI ADX'), ('ADXF_', 'CRI ADX'), ('adxf_', 'CRI ADX'), ('ADXT_', 'CRI ADX'), ('adxt_', 'CRI ADX'),
    ('ADXB_', 'CRI ADX'), ('ADXENC', 'CRI ADXENC'), ('LSC_', 'CRI LSC'), ('SJ', 'CRI SJ'),
    ('mwRna', 'CRI MW sound'), ('mwlRna', 'CRI MW sound'), ('mwSnd', 'CRI MW sound'),
    ('mwSfd', 'CRI Sofdec'), ('mwPly', 'CRI Sofdec'), ('mwRnv', 'CRI Sofdec'), ('SFD_', 'CRI Sofdec'),
    ('sdPstm', 'Manatee sd'), ('sdMem', 'Manatee sd'), ('sdSys', 'Manatee sd'), ('sdSnd', 'Manatee sd'),
    ('sdMove', 'Manatee sd'), ('gd', 'Shinobi gd'), ('Gdfs', 'Shinobi gdfs'), ('bu', 'Shinobi bup'),
    ('nj', 'Ninja'), ('km', 'KAMUI2'), ('sb', 'Shinobi'), ('sy', 'Shinobi'), ('pd', 'Shinobi per'),
]
LIB_STRINGS = [
    (re.compile(r'^Gdfs'), 'Shinobi gdfs'), (re.compile(r'Shinobi'), 'Shinobi'),
    (re.compile(r'KAMUI'), 'KAMUI2'), (re.compile(r'Ninja2|pvm \('), 'Ninja'),
    (re.compile(r'^ADX[TF] Ver|ADXT|ADXF'), 'CRI ADX'), (re.compile(r'^SJ Ver'), 'CRI SJ'),
    (re.compile(r'^SF[ADH] Ver|CRI SF[DH]|^MP[SV] Version|^SFD Version|^SFH Version'), 'CRI Sofdec'),
    (re.compile(r'CRI DCT'), 'CRI Sofdec'), (re.compile(r'CRI LSC|LSC_'), 'CRI LSC'),
    (re.compile(r'ADXENC'), 'CRI ADXENC'), (re.compile(r'^BUPFILE_'), 'Shinobi bup'),
]

def lib_of(name):
    for p, lib in LIB_PREFIX:
        if name.startswith(p) and (len(name) > len(p)) and (p[-1] == '_' or name[len(p)].isupper() or p.isupper()):
            return lib
    return None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin'); ap.add_argument('analysis'); ap.add_argument('symbols_out')
    ap.add_argument('--manual')
    ap.add_argument('--regions', help='symbols/regions.tsv: coarse library blocks (lowest-priority tag)')
    a = ap.parse_args()
    base = 0x8C010000
    data = open(a.bin, 'rb').read()
    funcs = {int(r['entry'], 16): r for r in csv.DictReader(open(os.path.join(a.analysis, 'functions.tsv')), delimiter='\t')}
    calls_by = defaultdict(list)
    entries = sorted(funcs)
    def owner(pc):            # function whose [lo,hi) contains pc, preferring the latest entry <= pc
        import bisect
        i = bisect.bisect_right(entries, pc) - 1
        return entries[i] if i >= 0 else None

    votes = defaultdict(Counter)        # func -> name votes
    evidence = defaultdict(list)
    libvotes = defaultdict(Counter)
    for r in csv.DictReader(open(os.path.join(a.analysis, 'strings_ref.tsv'), encoding='utf-8'), delimiter='\t'):
        f, pc, s = int(r['func'], 16), int(r['pc'], 16), r['string']
        for rule in SELF_RULES:
            m = rule.search(s)
            if m and good_name(m.group(1)):
                votes[f][m.group(1)] += 2; evidence[f].append('self: ' + s[:60]); break
        m = CALLEE_RULE.search(s)
        if m and good_name(m.group(1)):
            # nearest static call before the string load, inside the same function
            for back in range(pc - 2, max(funcs[f] and int(funcs[f]['lo'], 16), pc - 80) - 1, -2):
                ins = decode(struct.unpack_from('<H', data, back - base)[0], back)
                if ins.kind == 'call' and ins.target:
                    votes[ins.target][m.group(1)] += 1
                    evidence[ins.target].append(f'callee of {f:08X}: ' + s[:60]); break
                if ins.kind == 'icall':
                    # jsr through a constant: find its literal
                    for b2 in range(back - 2, back - 24, -2):
                        i2 = decode(struct.unpack_from('<H', data, b2 - base)[0], b2)
                        if i2.rn == ins.rm and i2.pcload and i2.pcsize == 4:
                            t = struct.unpack_from('<I', data, i2.pcload - base)[0]
                            if t in funcs:
                                votes[t][m.group(1)] += 1
                                evidence[t].append(f'callee of {f:08X}: ' + s[:60])
                            break
                    break
        for rx, lib in LIB_STRINGS:
            if rx.search(s):
                libvotes[f][lib] += 1; break

    names, libs, conf = {}, {}, {}
    for f, c in votes.items():
        (n, k), *rest = c.most_common()
        tie = bool(rest and rest[0][1] == k)
        if k < 2 and tie:
            continue                # tied callee guesses: too weak, leave unnamed
        names[f] = n; conf[f] = ('self' if k >= 2 else 'callee') + ('?' if tie else '')
    # unique names: the function with the most callers keeps the plain name,
    # the rest (usually internal helpers sharing an error string) get __dupN
    ncallers = {f: int(funcs[f]['callers']) for f in funcs}
    by_name = defaultdict(list)
    for f, n in names.items(): by_name[n].append(f)
    for n, fs in by_name.items():
        if len(fs) > 1:
            fs.sort(key=lambda f: (-ncallers.get(f, 0), f))
            for i, f in enumerate(fs[1:], 1):
                names[f] = f'{n}__dup{i}'; conf[f] = 'dup'
    for f in funcs:
        l = lib_of(names[f]) if f in names else None
        if not l and libvotes[f]:
            l = libvotes[f].most_common(1)[0][0]
        if l: libs[f] = l
    # range fill: unlabelled runs between two functions of the same library
    filled = 0
    tagged = [f for f in entries if f in libs]
    for x, y in zip(tagged, tagged[1:]):
        if libs[x] == libs[y]:
            between = [f for f in entries if x < f < y]
            if 0 < len(between) <= 40:
                for f in between:
                    if f not in libs:
                        libs[f] = libs[x]; conf.setdefault(f, 'range'); filled += 1
    if a.regions and os.path.exists(a.regions):
        regs = [(int(r['start'], 16), int(r['end'], 16), r['library'])
                for r in csv.DictReader(open(a.regions, encoding='utf-8'), delimiter='\t')]
        for f in entries:
            if f not in libs:
                for lo, hi, l in regs:
                    if lo <= f < hi:
                        libs[f] = l; conf.setdefault(f, 'region'); break
    manual = {}
    if a.manual and os.path.exists(a.manual):
        for r in csv.DictReader(open(a.manual, encoding='utf-8'), delimiter='\t'):
            manual[int(r['address'], 16)] = r
    for addr, r in manual.items():
        if r.get('name'): names[addr] = r['name']
        if r.get('library'): libs[addr] = r['library']
        conf[addr] = 'manual'

    with open(os.path.join(a.analysis, 'names.tsv'), 'w', encoding='utf-8') as o:
        o.write('address\tname\tlibrary\tconfidence\tevidence\n')
        for f in entries:
            if f in names or f in libs:
                o.write(f'{f:08X}\t{names.get(f, "")}\t{libs.get(f, "")}\t{conf.get(f, "lib")}\t'
                        + ' | '.join(evidence[f][:2]).replace('\t', ' ') + '\n')
    os.makedirs(os.path.dirname(os.path.abspath(a.symbols_out)), exist_ok=True)
    with open(a.symbols_out, 'w', encoding='utf-8') as o:
        o.write('# Generated by tools/sh4/name_functions.py. Edit symbols/manual.tsv, not this file.\n')
        o.write('address\tname\tlibrary\tconfidence\n')
        for f in entries:
            if f in names or f in libs:
                o.write(f'{f:08X}\t{names.get(f, "")}\t{libs.get(f, "")}\t{conf.get(f, "lib")}\n')
        for f in sorted(set(manual) - set(entries)):   # manual names for addresses not seen as entries
            o.write(f'{f:08X}\t{names.get(f, "")}\t{libs.get(f, "")}\tmanual\n')

    lib_count = Counter(libs.values())
    print(f'named functions   {len(names)}  (self {sum(1 for f in names if conf[f].startswith("self"))}, '
          f'callee {sum(1 for f in names if conf[f].startswith("callee"))}, ties {sum(1 for f in names if conf[f].endswith("?"))})')
    print(f'library-tagged    {len(libs)}  ({filled} by range fill)')
    for lib, n in lib_count.most_common():
        fs = [f for f in libs if libs[f] == lib]
        print(f'  {lib:16} {n:4}  {min(fs):08X}-{max(fs):08X}  named {sum(1 for f in fs if f in names)}')

if __name__ == '__main__':
    main()
