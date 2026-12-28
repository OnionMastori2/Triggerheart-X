#!/usr/bin/env python3
"""Function discovery for 1ST_READ.BIN (README §5.1 steps 1-2, §9 M1).

Recursive descent from the entry point. Calls (bsr, jsr through a constant
loaded from a literal pool, jmp tail calls) seed new functions. Branches and
switch tables (mova + braf) stay inside a function. A second pass seeds from
code pointers found in data (callback tables, vtables), but only when the
target decodes as a plausible function.

Usage: analyze.py <1ST_READ.BIN> <outdir> [--base 0x8C010000]
Writes functions.tsv, calls.tsv, strings_ref.tsv, unresolved.tsv, gaps.tsv,
summary.txt into <outdir>.
"""
import argparse, os, struct, sys
from collections import defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sh4dis import decode

class Image:
    def __init__(self, data, base):
        self.d, self.base, self.end = data, base, base + len(data)
    def ok(self, a, n=2):  return self.base <= a and a + n <= self.end
    def u16(self, a):      return struct.unpack_from('<H', self.d, a - self.base)[0]
    def u32(self, a):      return struct.unpack_from('<I', self.d, a - self.base)[0]
    def s16(self, a):
        v = self.u16(a); return v - 0x10000 if v & 0x8000 else v
    def cstr(self, a, maxlen=200):
        if not self.ok(a, 1): return None
        o = a - self.base; e = self.d.find(b'\0', o, o + maxlen)
        if e < 0 or e - o < 3: return None
        raw = self.d[o:e]
        try:
            s = raw.decode('cp932')
        except UnicodeDecodeError:
            return None
        if any((ord(c) < 32 and c not in '\n\t') for c in s): return None
        if sum(c.isalnum() or ord(c) > 0x3000 for c in s) < len(s) // 2: return None
        return s

class Func:
    def __init__(self, entry, how):
        self.entry, self.how = entry, how
        self.insns = {}             # pc -> Insn
        self.calls = set()          # static call targets
        self.tails = set()          # tail-call targets
        self.icalls = []            # (pc, resolved target or None)
        self.pools = set()          # literal-pool addresses read
        self.consts = []            # (pc, value) from mov.l @(pc)
        self.switches = []          # (pc, table, entries)
        self.unresolved = []        # (pc, kind)
        self.syscalls = []          # (pc, vector address)
        self.jmp_const = {}         # pc -> constant target of jmp @rN (tail call)
        self.bad = None             # reason if decoding ran into junk
    @property
    def lo(self): return min(self.insns) if self.insns else self.entry
    @property
    def hi(self): return max(self.insns) + 2 if self.insns else self.entry

def reg_value(img, fn, block_pcs, idx, reg, depth=0):
    """Backward scan within a block for what was last written to `reg`.
    Returns ('const', v), ('load', addr) for `mov.l @rM,reg` with rM constant, or None."""
    for j in range(idx - 1, -1, -1):
        ins = fn.insns[block_pcs[j]]
        if ins.rn != reg:
            continue
        if ins.mn.startswith('mov.l @(0x') and ins.pcload is not None and img.ok(ins.pcload, 4):
            return ('const', img.u32(ins.pcload))
        if ins.mn.startswith('mova') and reg == 0:
            return ('const', ins.pcload)
        if depth == 0 and ins.mn.startswith('mov.l @r') and not ins.mn.startswith('mov.l @r%d+' % ins.rm):
            v = reg_value(img, fn, block_pcs, j, ins.rm, 1)
            if v and v[0] == 'const':
                return ('load', v[1])
        return None     # register overwritten by something else
    return None

def reg_const(img, fn, block_pcs, idx, reg):
    v = reg_value(img, fn, block_pcs, idx, reg)
    return v[1] if v and v[0] == 'const' else None

SYSCALL_VECTORS = {0x8C0000B0: 'sysinfo', 0x8C0000B4: 'fontrom', 0x8C0000B8: 'flashrom',
                   0x8C0000BC: 'gdrom/misc', 0x8C0000C0: 'gdrom2', 0x8C0000E0: 'system/menu'}

def try_switch(img, fn, block_pcs, idx, braf_pc, braf_reg):
    """Recognise mova table,r0 ; mov.w @(r0,rX),rX ; braf rX  (table of s16 offsets)."""
    table = None
    for j in range(idx - 1, max(-1, idx - 8), -1):
        ins = fn.insns[block_pcs[j]]
        if ins.mn.startswith('mova'):
            table = ins.pcload; break
    if table is None:
        return None
    base = braf_pc + 4
    entries, first_target, a = [], None, table
    while img.ok(a, 2) and len(entries) < 512:
        if first_target is not None and a >= first_target:
            break
        t = base + img.s16(a)
        if t & 1 or not img.ok(t):
            break
        entries.append(t)
        first_target = t if first_target is None else min(first_target, t)
        a += 2
    return (table, entries) if entries else None

def try_abs_switch(img, fn, block_pcs, idx, jmp_reg):
    """Recognise  mova table,r0 ; mov.l @(r0,rX),rJ ; jmp @rJ   (table of absolute addresses),
    also with the table index register added through r0 in either order."""
    table = load_seen = None
    for j in range(idx - 1, max(-1, idx - 10), -1):
        ins = fn.insns[block_pcs[j]]
        if load_seen is None and ins.rn == jmp_reg:
            if ins.mn.startswith('mov.l @(r0,'):
                load_seen = True; continue
            return None
        if load_seen and ins.mn.startswith('mova'):
            table = ins.pcload; break
    if table is None:
        return None
    entries, a, first = [], table, None
    while img.ok(a, 4) and len(entries) < 1024:
        if first is not None and a >= first:
            break
        t = img.u32(a)
        if t & 1 or not img.ok(t):
            break
        entries.append(t)
        if t > table: first = t if first is None else min(first, t)
        a += 4
    return (table, entries) if entries else None

def explore(img, fn, known_entries, limit=20000):
    work, seen_blocks = [fn.entry], set()
    while work:
        start = work.pop()
        if start in seen_blocks or not img.ok(start):
            continue
        seen_blocks.add(start)
        pc, block = start, []
        while True:
            if len(fn.insns) > limit:
                fn.bad = 'too large'; return
            if not img.ok(pc):
                fn.bad = 'ran off image at %08x' % pc; return
            if pc in fn.insns and pc != start:
                break                    # joined an already-decoded block
            ins = decode(img.u16(pc), pc)
            fn.insns[pc] = ins; block.append(pc)
            if ins.kind == 'illegal':
                fn.bad = 'illegal opcode at %08x' % pc; return
            if ins.pcload is not None:
                fn.pools.add(ins.pcload)
                if ins.pcsize == 4: fn.pools.add(ins.pcload + 2)
                if ins.pcsize == 4 and img.ok(ins.pcload, 4):
                    fn.consts.append((pc, img.u32(ins.pcload)))
                elif ins.pcsize == 2 and img.ok(ins.pcload, 2):
                    fn.consts.append((pc, img.s16(ins.pcload) & 0xFFFFFFFF))
            k = ins.kind
            if not k or k == 'trap':
                pc += 2; continue
            slot = pc + 2
            if ins.delay:
                sins = decode(img.u16(slot), slot) if img.ok(slot) else None
                if sins is None or sins.kind not in ('', 'trap'):
                    fn.bad = 'bad delay slot at %08x' % slot; return
                fn.insns[slot] = sins; block.append(slot)
                if sins.pcload is not None:
                    fn.pools.add(sins.pcload)
                    if sins.pcsize == 4 and img.ok(sins.pcload, 4):
                        fn.pools.add(sins.pcload + 2); fn.consts.append((slot, img.u32(sins.pcload)))
            nxt = slot + 2 if ins.delay else pc + 2
            idx = block.index(pc)
            if k == 'cbr':
                work += [ins.target, nxt]; break
            if k == 'br':
                if ins.target in known_entries and ins.target != fn.entry:
                    fn.tails.add(ins.target)
                else:
                    work.append(ins.target)
                break
            if k == 'call':
                fn.calls.add(ins.target); pc = nxt; continue
            if k == 'icall':
                v = reg_value(img, fn, block, idx, ins.rm)
                t = v[1] if v and v[0] == 'const' else None
                if v and v[0] == 'load' and 0x8C000000 <= v[1] < 0x8C010000:
                    fn.syscalls.append((pc, v[1])); t = -1
                fn.icalls.append((pc, t))
                if t is not None and t != -1 and img.ok(t) and not t & 1:
                    fn.calls.add(t)
                pc = nxt; continue
            if k == 'ijmp':
                sw = try_abs_switch(img, fn, block, idx, ins.rm)
                if sw:
                    table, entries = sw
                    fn.switches.append((pc, table, entries))
                    for a in range(table, table + 4 * len(entries), 2): fn.pools.add(a)
                    work += entries
                    break
                v = reg_value(img, fn, block, idx, ins.rm)
                t = v[1] if v and v[0] == 'const' else None
                if v and v[0] == 'load' and 0x8C000000 <= v[1] < 0x8C010000:
                    fn.syscalls.append((pc, v[1]))
                elif t is not None and img.ok(t) and not t & 1:
                    fn.tails.add(t); fn.jmp_const[pc] = t
                elif v and v[0] == 'load':
                    fn.unresolved.append((pc, 'jmp @r%d (pointer at %08x)' % (ins.rm, v[1])))
                else:
                    fn.unresolved.append((pc, 'jmp @r%d' % ins.rm))
                break
            if k == 'braf':
                sw = try_switch(img, fn, block, idx, pc, ins.rm)
                if sw:
                    table, entries = sw
                    fn.switches.append((pc, table, entries))
                    for a in range(table, table + 2 * len(entries), 2): fn.pools.add(a)
                    work += entries
                else:
                    fn.unresolved.append((pc, 'braf r%d' % ins.rm))
                break
            if k == 'bsrf':
                fn.unresolved.append((pc, 'bsrf r%d' % ins.rm)); pc = nxt; continue
            if k in ('ret', 'rte'):
                break
            fn.bad = 'unhandled kind %s at %08x' % (k, pc); return

def load_entries(path):
    """Addresses known to be functions (e.g. named by hand in symbols/manual.tsv)."""
    out = []
    if path:
        for line in open(path, encoding='utf-8'):
            p = line.split('\t')[0].strip()
            try: out.append(int(p, 16))
            except ValueError: pass
    return out

PROLOGUE = {0x4F22}                     # sts.l pr,@-r15
def plausible_entry(img, a):
    if not img.ok(a, 8) or a & 1: return False
    ops = [img.u16(a + 2 * i) for i in range(4)]
    # common prologues: push r8-r14 (2Fx6 with n=15), sts.l pr, add #-n,r15, fmov.s to stack
    return any(o == 0x4F22 or (o & 0xFF0F) == 0x2F06 or (o & 0xFF00) == 0x7F00 or (o & 0xF00F) == 0xF00B
               for o in ops[:3])

def run(img, entry, extra=()):
    funcs, queue = {}, [(entry, 'entry')] + [(a, 'manual') for a in extra]
    def drain():
        while queue:
            a, how = queue.pop()
            if a in funcs or not img.ok(a) or a & 1:
                continue
            fn = Func(a, how); funcs[a] = fn
            explore(img, fn, funcs.keys())
            for t in sorted(fn.calls | fn.tails):
                if t not in funcs: queue.append((t, 'call'))
    drain()
    # pass 2: code pointers stored in data / literal pools
    for rnd in range(4):
        code = set()
        for f in funcs.values():
            if not f.bad: code.update(f.insns)
        pools = set().union(*(f.pools for f in funcs.values()))
        added = 0
        for off in range(0, len(img.d) - 3, 4):
            a = img.base + off
            if a in code: continue
            v = img.u32(a)
            if img.ok(v) and not v & 1 and v not in funcs and v not in code and plausible_entry(img, v):
                queue.append((v, 'ptr')); added += 1
        drain()
        if not added: break
    # pass 2b: any other word that is a code address (object handler tables, callbacks passed
    # as literals) names a function even without a recognisable prologue. This must come
    # before the gap passes, which would otherwise start such a function a few bytes early,
    # on the tail of the literal pool in front of it.
    for rnd in range(4):
        code = set()
        for f in funcs.values():
            if not f.bad: code.update(f.insns)
        hi = max(f.hi for f in funcs.values() if not f.bad)
        added = 0
        for off in range(0, len(img.d) - 3, 4):
            a = img.base + off
            if a in code: continue
            v = img.u32(a)
            if img.base <= v < hi and not v & 1 and v not in funcs and v not in code:
                probe = Func(v, 'dptr')
                explore(img, probe, funcs.keys(), limit=8000)
                if not probe.bad and len(probe.insns) >= 2:
                    queue.append((v, 'dptr')); added += 1
        drain()
        if not added: break
    # pass 3: functions nobody references directly (uncalled library code,
    # or reached through computed pointers). Seed from sts.l pr prologues in gaps,
    # backing up over register pushes / stack adjust that precede it.
    for rnd in range(3):
        code = set()
        for f in funcs.values():
            if not f.bad: code.update(f.insns); code.update(f.pools)
        added = 0
        for off in range(0, len(img.d) - 1, 2):
            a = img.base + off
            if a in code or img.u16(a) != 0x4F22: continue
            st = a
            while st - 2 not in code and img.ok(st - 2) and (
                    (img.u16(st - 2) & 0xFF0F) == 0x2F06 or (img.u16(st - 2) & 0xFF00) == 0x7F00 or
                    (img.u16(st - 2) & 0xF00F) == 0xF00B):
                st -= 2
            if st not in funcs:
                queue.append((st, 'gap')); added += 1
        drain()
        if not added: break
    # pass 4: leaf functions (no sts.l pr) nobody references: try the first
    # non-padding instruction of each gap inside the code span.
    for rnd in range(4):
        code = set()
        for f in funcs.values():
            if not f.bad: code.update(f.insns); code.update(f.pools)
        hi = max(f.hi for f in funcs.values() if not f.bad)
        added, off = 0, 0
        while off < hi - img.base:
            a = img.base + off
            if a in code:
                off += 2; continue
            # start of a gap: skip padding words, align to the next word if it starts mid-pool
            g = a
            while g < hi and g not in code and img.u16(g) in (0x0000, 0x0009):
                g += 2
            if g < hi and g not in code and g not in funcs:
                probe = Func(g, 'leaf')
                explore(img, probe, funcs.keys(), limit=4000)
                if not probe.bad and not any(pc in code for pc in probe.insns):
                    queue.append((g, 'leaf')); added += 1
            while off < hi - img.base and img.base + off not in code:
                off += 2
        drain()
        if not added: break
    # drop pointer/gap-seeded functions that decoded into junk
    for a in [a for a, f in funcs.items() if f.bad and f.how in ('ptr', 'dptr', 'gap', 'leaf')]:
        del funcs[a]
    return funcs

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin'); ap.add_argument('outdir')
    ap.add_argument('--base', type=lambda v: int(v, 0), default=0x8C010000)
    ap.add_argument('--entries', help='extra function entries: first column of a TSV (e.g. symbols/manual.tsv)')
    a = ap.parse_args()
    img = Image(open(a.bin, 'rb').read(), a.base)
    funcs = run(img, a.base, load_entries(a.entries))
    os.makedirs(a.outdir, exist_ok=True)

    callers = defaultdict(set)
    for f in funcs.values():
        for t in f.calls | f.tails: callers[t].add(f.entry)

    code, pools = set(), set()
    for f in funcs.values():
        code.update(f.insns); pools.update(f.pools)
        for pc in f.insns: pass
    covered = set()
    for pc in code: covered.update((pc, pc + 1))
    for p in pools: covered.update((p, p + 1))

    with open(os.path.join(a.outdir, 'functions.tsv'), 'w') as o:
        o.write('entry\tlo\thi\tinsns\thow\tcallers\tcallees\tswitches\tunresolved\tbad\n')
        for e in sorted(funcs):
            f = funcs[e]
            o.write(f'{e:08X}\t{f.lo:08X}\t{f.hi:08X}\t{len(f.insns)}\t{f.how}\t{len(callers[e])}\t'
                    f'{len(f.calls | f.tails)}\t{len(f.switches)}\t{len(f.unresolved)}\t{f.bad or ""}\n')
    with open(os.path.join(a.outdir, 'calls.tsv'), 'w') as o:
        o.write('caller\tcallee\tkind\n')
        for e in sorted(funcs):
            f = funcs[e]
            for t in sorted(f.calls): o.write(f'{e:08X}\t{t:08X}\tcall\n')
            for t in sorted(f.tails): o.write(f'{e:08X}\t{t:08X}\ttail\n')
    nstr = 0
    with open(os.path.join(a.outdir, 'strings_ref.tsv'), 'w', encoding='utf-8') as o:
        o.write('func\tpc\tstring_addr\tstring\n')
        for e in sorted(funcs):
            for pc, v in funcs[e].consts:
                s = img.cstr(v)
                if s:
                    nstr += 1
                    o.write(f'{e:08X}\t{pc:08X}\t{v:08X}\t' + s.replace('\n', '\\n').replace('\t', '\\t') + '\n')
    nunres = 0
    with open(os.path.join(a.outdir, 'unresolved.tsv'), 'w') as o:
        o.write('func\tpc\tkind\n')
        for e in sorted(funcs):
            f = funcs[e]
            for pc, k in f.unresolved: o.write(f'{e:08X}\t{pc:08X}\t{k}\n'); nunres += 1
            for pc, v in f.syscalls: o.write(f'{e:08X}\t{pc:08X}\tsyscall {v:08X}\n')
            for pc, t in f.icalls:
                if t is None: o.write(f'{e:08X}\t{pc:08X}\tjsr (register not constant)\n'); nunres += 1

    # gaps: uncovered byte runs, with how many look like function prologues
    gaps, start = [], None
    for off in range(0, len(img.d), 2):
        addr = img.base + off
        if addr in covered:
            if start is not None: gaps.append((start, addr)); start = None
        elif start is None:
            start = addr
    if start is not None: gaps.append((start, img.end))
    with open(os.path.join(a.outdir, 'gaps.tsv'), 'w') as o:
        o.write('start\tend\tbytes\tprologue_hits\tall_zero\n')
        for s, e in gaps:
            hits = sum(1 for x in range(s, e - 1, 2) if img.u16(x) == 0x4F22)
            zero = all(b == 0 for b in img.d[s - img.base:e - img.base])
            o.write(f'{s:08X}\t{e:08X}\t{e - s}\t{hits}\t{int(zero)}\n')

    bad = [f for f in funcs.values() if f.bad]
    how = defaultdict(int)
    for f in funcs.values(): how[f.how] += 1
    code_hi = max(f.hi for f in funcs.values() if not f.bad)
    nsw = sum(len(f.switches) for f in funcs.values())
    span = code_hi - img.base
    code_bytes = len(code) * 2
    gap_in_code = [(s, e) for s, e in gaps if e <= code_hi]
    missed = sum(1 for s, e in gap_in_code for x in range(s, e - 1, 2) if img.u16(x) == 0x4F22)
    lines = [
        f'image            {img.base:08X}-{img.end:08X} ({len(img.d)} bytes)',
        f'functions        {len(funcs)}  (' + ', '.join(f'{k} {v}' for k, v in sorted(how.items())) + ')',
        f'  with problems  {len(bad)}',
        f'instructions     {len(code)} ({code_bytes} bytes)',
        f'code span        {img.base:08X}-{code_hi:08X} ({span} bytes); code+pools cover '
        f'{100 * sum(1 for x in covered if x < code_hi) / span:.1f}% of it',
        f'switch tables    {nsw}',
        f'unresolved       {nunres - sum(len(f.syscalls) for f in funcs.values())} indirect jumps/calls (see unresolved.tsv)',
        f'syscalls         {sum(len(f.syscalls) for f in funcs.values())} BIOS vector calls in '
        f'{sum(1 for f in funcs.values() if f.syscalls)} functions: ' +
        ', '.join(f'{v:08X}x{n}' for v, n in sorted(__import__("collections").Counter(
            v for f in funcs.values() for _, v in f.syscalls).items())),
        f'string refs      {nstr}',
        f'gaps inside code {len(gap_in_code)} runs, {sum(e - s for s, e in gap_in_code)} bytes, '
        f'{missed} sts.l pr prologues in them (likely missed functions)',
    ]
    for f in sorted(bad, key=lambda f: f.entry)[:15]:
        lines.append(f'  problem {f.entry:08X} ({f.how}): {f.bad}')
    open(os.path.join(a.outdir, 'summary.txt'), 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines))

if __name__ == '__main__':
    main()
