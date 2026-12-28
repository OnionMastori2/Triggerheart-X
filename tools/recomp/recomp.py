#!/usr/bin/env python3
"""Static recompiler: 1ST_READ.BIN -> C, one C function per SH-4 function (README §5.1).

Usage: recomp.py <1ST_READ.BIN> <outdir> [--symbols symbols/sdk_symbols.tsv] [--per-file 150]

Writes:
  <outdir>/funcs.h          prototypes for every recompiled function
  <outdir>/funcs_NNN.c      the functions, ~150 per file
  <outdir>/functab.c        sorted {guest address, host function} table for sh4_dispatch()
  <outdir>/recomp_report.txt

Model:
  - Guest registers live in g_ctx (runtime/sh4rt.h); a guest function is `void f_XXXXXXXX(void)`.
  - bsr/jsr become C calls (PR is still set, for code that saves or inspects it).
  - rts becomes `return`. bra/jmp to another function's entry is a tail call: call + return.
  - Calls/jumps whose target isn't known statically go through sh4_dispatch().
  - Switch tables (mova + mov.l @(r0,rX) + jmp, mova + mov.w + braf) become C switch statements.
  - Delay slots run before the branch takes effect; branch conditions and targets are
    read before the slot, as on hardware.
"""
import argparse, os, re, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sh4'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze
from lift import lift, fix_fpu, fix_fpu64, Unsupported


# The game C library's setjmp (8C05B4B0); its longjmp (8C05B29C) is native (runtime/sh4rt.c).
SETJMP = 0x8C05B4B0

def fname(a):
    return 'f_%08X' % a

_SH4CALL = re.compile(r'\bsh4_(\w+)\(')
_FCALL = re.compile(r'\b(f_[0-9A-F]{8})\(\)')
_STACK = re.compile(r'\b(RD|WR)(8|16|32)\((?=\(?R\(15\)[ ),])')

def finish(line):
    """Context-pointer form: g_ctx -> c, helpers and guest calls get `c`, stack accesses skip the RAM check."""
    line = line.replace('g_ctx.', 'c->')
    line = _SH4CALL.sub(lambda m: m.group(0) if m.group(1).startswith('slow_') else f'sh4_{m.group(1)}(c, ', line)
    line = line.replace('(c, )', '(c)')
    line = _FCALL.sub(r'\1(c)', line)
    line = _STACK.sub(r'\1S\2(', line)
    line = re.sub(r'\breturn;', 'SH4_RET;', line)
    return line

class Emitter:
    def __init__(self, img, funcs, symbols):
        self.img, self.funcs, self.sym = img, funcs, symbols
        self.unsupported = {}
        self.stats = {'tail': 0, 'dispatch_call': 0, 'dispatch_jump': 0, 'switch': 0, 'out_branch': 0}

    def call_stmt(self, target):
        if target in self.funcs:
            return f'{fname(target)}();'
        self.stats['dispatch_call'] += 1
        return f'sh4_dispatch(0x{target:08X}u);'

    def lift_slot(self, f, slot_pc):
        ins = f.insns.get(slot_pc)
        if ins is None:
            return [f'/* missing delay slot {slot_pc:08X} */']
        return self.lift_one(ins)

    def lift_one(self, ins):
        try:
            k = self.fconst.get(ins.pc)
            if k is not None: return [f'FRI({ins.rn if ins.rn is not None else int(ins.mn.rsplit("fr", 1)[1])}) = 0x{k:08X}u;']
            r = lift(ins, self.img)
            if self.szmode is not None: return [(fix_fpu64 if self.szmode.get(ins.pc) else fix_fpu)(l) for l in r]
            return [fix_fpu(l) for l in r] if self.fixed_fpu else r
        except (Unsupported, KeyError, IndexError, ValueError) as e:
            self.unsupported[ins.mn.split()[0]] = ins.mn
            return [f'/* UNSUPPORTED: {ins.mn} */']

    def float_constants(self, f, pcs):
        """`mova pool,r0 ; fmov.s @r0,frN` loads a literal: {pc of the fmov.s: value}."""
        targets = {t for i in f.insns.values() if i.kind in ('br', 'cbr') for t in [i.target]}
        for _, _, ent in f.switches: targets.update(ent)
        out, r0, prev = {}, None, None
        kill = False                      # r0 dies after the delay slot of a call
        for pc in pcs:
            i = f.insns[pc]
            if pc in targets or (prev is not None and pc != prev + 2): r0, kill = None, False
            if i.mn.startswith('mova'): r0 = i.pcload
            elif r0 is not None and i.mn.startswith('fmov.s @r0,fr') and not r0 & 3 and self.img.ok(r0, 4): out[pc] = self.img.u32(r0)
            elif re.search(r'(,|\b)r0$', i.mn) or '@r0+' in i.mn or '@-r0' in i.mn or 'r0_bank' in i.mn or i.mn.split()[0] in ('dt', 'movt') : r0 = None
            if kill: r0, kill = None, False
            if i.kind in ('call', 'icall', 'bsrf', 'ijmp', 'braf', 'ret', 'rte', 'br', 'trap'): kill = True
            prev = pc
        return out

    def fpu_modes(self, f):
        """For a function that switches 64-bit moves on and off with fschg: {pc: 0 or 1},
        FPSCR.SZ at each instruction, starting from the ABI's 0. None if it can't be told
        (fpscr written, banks switched, two ways in with different modes, a call made with
        it on)."""
        ins = f.insns
        if any('frchg' in i.mn or i.mn.endswith(',fpscr') for i in ins.values()): return None
        switches = {pc: ent for pc, _, ent in f.switches}
        mode, todo = {}, [(f.entry, 0)]
        while todo:
            pc, m = todo.pop()
            if pc not in ins: continue
            if pc in mode:
                if mode[pc] != m: return None
                continue
            mode[pc] = m
            i = ins[pc]
            m ^= i.mn.startswith('fschg')
            nxt = pc + 2
            if i.delay:
                if ins.get(nxt) is None or mode.get(nxt, m) != m: return None
                mode[nxt] = m
                m ^= ins[nxt].mn.startswith('fschg')
                nxt += 2
            k = i.kind
            if k in ('call', 'icall', 'bsrf', 'trap') and m: return None
            if k in ('cbr', 'br') and i.target not in f.tails: todo.append((i.target, m))
            elif k == 'br' and m: return None                         # tail call
            if k in ('ijmp', 'braf'):
                if pc in switches: todo += [(t, m) for t in switches[pc]]
                elif m: return None
            if k not in ('br', 'ijmp', 'braf', 'ret', 'rte'): todo.append((nxt, m))
        return mode

    def emit_function(self, f):
        e = f.entry
        if e in getattr(self, 'natives', {}):
            n = self.natives[e]
            return [f'/* {e:08X}' + (f'  {self.sym[e]}' if e in self.sym else '') + f'  -> native {n} */',
                    f'void SH4_CALL {fname(e)}(Sh4Ctx *c)', '{', f'    SH4_ENTER(0x{e:08X}u);',
                    f'    {n}(c);', '    SH4_RET;', '}']
        insns = f.insns
        pcs = sorted(insns)
        self.fixed_fpu = not any('fschg' in i.mn or 'frchg' in i.mn or i.mn.endswith(',fpscr') for i in insns.values())
        self.szmode = None if self.fixed_fpu else self.fpu_modes(f)
        if self.szmode is not None: self.fixed_fpu = True; self.stats['followed_fschg'] = self.stats.get('followed_fschg', 0) + 1
        self.fconst = self.float_constants(f, pcs) if self.szmode is None and self.fixed_fpu else {}
        if self.fixed_fpu: self.stats['fixed_fpu'] = self.stats.get('fixed_fpu', 0) + 1
        switches = {pc: entries for pc, table, entries in f.switches}
        slots = set()
        for pc in pcs:
            if insns[pc].delay: slots.add(pc + 2)
        # branch targets that need labels
        targets = set()
        for pc in pcs:
            i = insns[pc]
            if i.kind in ('cbr', 'br') and i.target in insns and not (i.kind == 'br' and i.target in f.tails):
                targets.add(i.target)
        for ent in switches.values():
            targets.update(t for t in ent if t in insns)
        if e in targets:
            pass
        body = []
        need_label = set(targets)
        prev_next = e          # pc that execution falls through to after the previous unit (None = no fallthrough)
        # Code is emitted in address order. When a function also owns code below its
        # entry (a backwards tail jump into the function before it), start with a jump
        # to the entry, or execution would begin at the lowest block.
        first = bool(pcs) and pcs[0] == e
        self.entry_not_first = getattr(self, 'entry_not_first', 0) + (0 if first else 1)

        def goto(pc):
            need_label.add(pc)
            return f'goto L_{pc:08X};'

        out = []   # list of (pc or None, line)
        for pc in pcs:
            if pc in slots and pc not in targets:
                continue                                  # emitted inline with its branch
            i = insns[pc]
            if not first and prev_next is not None and prev_next != pc:
                out.append((None, '    ' + goto(prev_next)))
            first = False
            out.append((pc, None))                        # label placeholder
            lines, nxt = self.emit_unit(f, pc, i, goto)
            out += [(None, '    ' + l) for l in lines]
            prev_next = nxt
        if prev_next is not None:
            out.append((None, '    ' + goto(prev_next)))

        text = [f'/* {e:08X}' + (f'  {self.sym[e]}' if e in self.sym else '') +
                f'  ({len(insns)} insns, seed: {f.how}) */',
                f'void SH4_CALL {fname(e)}(Sh4Ctx *c)', '{', '    (void)c;', f'    SH4_ENTER(0x{e:08X}u);'] + (['    SH4_FPU_FIXED(c);'] if self.fixed_fpu else [])
        for pc, line in out:
            if line is None:
                if pc in need_label:
                    text.append(f'L_{pc:08X}:;')
            else:
                text.append(finish(line))
        # labels referenced but never placed (target outside emitted code) -> runtime error stub
        placed = {pc for pc, l in out if l is None}
        for pc in sorted(need_label - placed):
            text.append(f'L_{pc:08X}: sh4_bad_jump(c, 0x{e:08X}u, 0x{pc:08X}u); SH4_RET;')
        text.append('}')
        return text

    def emit_unit(self, f, pc, i, goto):
        """C lines for the instruction at pc (plus its delay slot), and the fallthrough pc."""
        k = i.kind
        cmt = f'/* {pc:08X}: {i.mn} */'
        if not k or k == 'trap':
            return [cmt] + self.lift_one(i), pc + 2
        slot = pc + 2
        slot_lines = self.lift_slot(f, slot) if i.delay else []
        sl = ''.join(' ' + l for l in slot_lines)
        if i.delay:
            cmt = f'/* {pc:08X}: {i.mn} ; {f.insns[slot].mn if slot in f.insns else "?"} */'
        after = slot + 2 if i.delay else pc + 2

        def jump_to(t):            # unconditional transfer inside or out of this function
            if t in f.insns and t not in f.tails:
                return goto(t)
            self.stats['out_branch'] += 1
            return '{ ' + self.call_stmt(t) + ' return; }'

        if k == 'cbr':
            cond = 'T' if i.mn.startswith('bt') else '!T'
            if i.delay:
                return [cmt, f'{{ uint32_t c_ = {cond};{sl} if (c_) {jump_to(i.target)} }}'], after
            return [cmt, f'if ({cond}) {jump_to(i.target)}'], after
        if k == 'br':
            if i.target in f.tails:
                self.stats['tail'] += 1
                return [cmt, f'{{{sl} {self.call_stmt(i.target)} return; }}'], None
            return [cmt, f'{{{sl} {jump_to(i.target)} }}'], None
        if k == 'call' and i.target == SETJMP:
            # setjmp must be taken in this function's own host frame: a later guest
            # longjmp (native) jumps back here and the registers are reloaded from
            # the guest jmp_buf (runtime: sh4_jmp_slot / sh4_jmp_landed).
            self.stats['setjmp'] = self.stats.get('setjmp', 0) + 1
            return [cmt, f'{{{sl} g_ctx.pr = 0x{after:08X}u; {{ uint32_t jb_ = R(4); {self.call_stmt(i.target)} '
                         f'if (setjmp(*sh4_jmp_slot(jb_))) sh4_jmp_landed(jb_); }} }}'], after
        if k == 'call':
            return [cmt, f'{{{sl} g_ctx.pr = 0x{after:08X}u; {self.call_stmt(i.target)} }}'], after
        if k == 'icall':
            t = next((t for p, t in f.icalls if p == pc), None)
            if t == SETJMP:
                self.stats['setjmp'] = self.stats.get('setjmp', 0) + 1
                return [cmt, f'{{{sl} g_ctx.pr = 0x{after:08X}u; {{ uint32_t jb_ = R(4); {fname(t)}(); '
                             f'if (setjmp(*sh4_jmp_slot(jb_))) sh4_jmp_landed(jb_); }} }}'], after
            if t is not None and t != -1 and t in self.funcs:
                return [cmt, f'{{{sl} g_ctx.pr = 0x{after:08X}u; {fname(t)}(); }}'], after
            self.stats['dispatch_call'] += 1
            return [cmt, f'{{ uint32_t t_ = R({i.rm});{sl} g_ctx.pr = 0x{after:08X}u; sh4_dispatch(t_); }}'], after
        if k == 'bsrf':
            self.stats['dispatch_call'] += 1
            return [cmt, f'{{ uint32_t t_ = 0x{pc + 4:08X}u + R({i.rm});{sl} g_ctx.pr = 0x{after:08X}u; sh4_dispatch(t_); }}'], after
        if k in ('ijmp', 'braf'):
            base = f'R({i.rm})' if k == 'ijmp' else f'(0x{pc + 4:08X}u + R({i.rm}))'
            sw = next((ent for p, tb, ent in f.switches if p == pc), None)
            if sw:
                self.stats['switch'] += 1
                lines = [cmt, f'{{ uint32_t t_ = {base};{sl}', '      switch (t_) {']
                for t in sorted(set(sw)):
                    lines.append(f'      case 0x{t:08X}u: {jump_to(t)}')
                lines.append(f'      default: sh4_bad_jump(0x{pc:08X}u, t_); return;')
                lines.append('    } }')
                return lines, None
            if k == 'ijmp' and pc in f.jmp_const:            # jmp through a constant: tail call
                self.stats['tail'] += 1
                return [cmt, f'{{{sl} {self.call_stmt(f.jmp_const[pc])} return; }}'], None
            self.stats['dispatch_jump'] += 1
            return [cmt, f'{{ uint32_t t_ = {base};{sl} sh4_dispatch(t_); return; }}'], None
        if k in ('ret', 'rte'):
            return [cmt, f'{{{sl} return; }}'], None
        return [cmt, f'/* UNHANDLED kind {k} */'], pc + 2

class Out:
    """Write a file only if its content changed (keeps incremental builds fast)."""
    def __init__(self, path): self.path, self.parts = path, []
    def write(self, s): self.parts.append(s)
    def __enter__(self): return self
    def __exit__(self, *a):
        new = ''.join(self.parts)
        try:
            if open(self.path).read() == new: return
        except OSError:
            pass
        open(self.path, 'w').write(new)

def load_natives(path):
    """symbols/native.tsv: guest address -> native C function (README §5.4)."""
    nat = {}
    if path and os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            if line.startswith(('#', 'address')) or not line.strip(): continue
            p = line.rstrip('\n').split('\t')
            nat[int(p[0], 16)] = p[1]
    return nat

def load_symbols(path):
    sym = {}
    if path and os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            if line.startswith(('#', 'address')): continue
            p = line.rstrip('\n').split('\t')
            if len(p) > 1 and p[1]: sym[int(p[0], 16)] = p[1]
    return sym

def load_kept(path):
    """Entries whose second column is `keep`: called only from native code, never pruned."""
    return [int(l.split('\t')[0], 16) for l in open(path, encoding='utf-8') if l.split('\t')[1:2] == ['keep']] if path else []

def reachable(img, funcs, natives, roots=()):
    """Functions reachable from the entry point: calls, code addresses in literal pools
    of reachable functions, and every code address in the data."""
    code, pools = set(), set()
    for f in funcs.values(): code |= set(f.insns); pools |= f.pools
    q, live = [img.base] + [r for r in roots if r in funcs], set()
    for off in range(0, len(img.d) - 3, 4):
        a = img.base + off
        if a not in code and a not in pools and img.u32(a) in funcs: q.append(img.u32(a))
    while q:
        e = q.pop()
        if e in live: continue
        live.add(e)
        if e in natives: continue
        f = funcs[e]
        q += [t for t in f.calls | f.tails | {v for _, v in f.consts} if t in funcs]
        q += [v for v in (img.u32(p) for p in f.pools if not p & 3 and img.ok(p, 4)) if v in funcs]
    return live

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin'); ap.add_argument('outdir')
    ap.add_argument('--symbols'); ap.add_argument('--per-file', type=int, default=150)
    ap.add_argument('--natives', help='symbols/native.tsv: functions replaced by native C')
    ap.add_argument('--entries', help='extra function entries (first column of a TSV, e.g. symbols/manual.tsv)')
    ap.add_argument('--hooks', help='symbols/hooks.tsv: functions wrapped by a native hook that calls the original')
    ap.add_argument('--prune', action='store_true', help='leave out functions nothing refers to (unused library code)')
    ap.add_argument('--alt', help='second version of the executable (the English patch): functions that differ are emitted twice and chosen at run time by g_alt')
    a = ap.parse_args()
    img = analyze.Image(open(a.bin, 'rb').read(), 0x8C010000)
    funcs = analyze.run(img, 0x8C010000, analyze.load_entries(a.entries))
    sym = load_symbols(a.symbols)
    natives = load_natives(a.natives)
    em = Emitter(img, funcs, sym)
    em.natives = natives
    hooks = load_natives(a.hooks)      # same format: address -> native hook(c, original)
    os.makedirs(a.outdir, exist_ok=True)
    base_funcs = funcs
    alt_body, diff, only_alt = {}, set(), set()
    if a.alt:
        ai = analyze.Image(open(a.alt, 'rb').read(), 0x8C010000)
        af = {e: f for e, f in analyze.run(ai, 0x8C010000, analyze.load_entries(a.entries)).items() if not f.bad}
        union = dict(af); union.update(funcs)          # which calls are direct must not depend on the version
        em.funcs = union
        ea = Emitter(ai, union, sym); ea.natives = natives
        def norm(t): return [re.sub(r'seed: \w+', '', l) for l in t]
        for e, f in af.items():
            t = ea.emit_function(f)
            if e not in funcs: only_alt.add(e); alt_body[e] = t
            elif norm(t) != norm(em.emit_function(funcs[e])): diff.add(e); alt_body[e] = t
        em.stats = {k: 0 for k in em.stats}; em.entry_not_first = 0
        funcs = union
    if a.prune:
        live = set()
        # each version with its own functions: a changed function (or a table that replaced
        # code in the English patch) can lead somewhere the other version doesn't
        live |= reachable(img, base_funcs, natives, load_kept(a.entries))
        if a.alt: live |= reachable(ai, af, natives, load_kept(a.entries))
        em.funcs = funcs = {e: f for e, f in funcs.items() if e in live}
        if a.alt: diff &= live; only_alt &= live
        em.stats['pruned'] = len(union if a.alt else {}) - len(funcs)
    entries = sorted(funcs)
    with Out(os.path.join(a.outdir, 'funcs.h')) as h:
        h.write('/* Generated by tools/recomp/recomp.py - do not edit. */\n#ifndef FUNCS_H\n#define FUNCS_H\n')
        h.write('#include "sh4rt.h"\nextern int g_alt;   /* 1 = running the --alt executable (English) */\n')
        for a_, n in sorted(natives.items()):
            h.write(f'void {n}(Sh4Ctx *c);  /* native for {a_:08X} */\n')
        for a_, n in sorted(hooks.items()):
            h.write(f'void {n}(Sh4Ctx *c, Sh4Fn original);  /* hook for {a_:08X} */\n')
            h.write(f'void SH4_CALL {fname(a_)}_orig(Sh4Ctx *c);\n')
        for e in entries:
            h.write(f'void SH4_CALL {fname(e)}(Sh4Ctx *c);' + (f'  /* {sym[e]} */' if e in sym else '') + '\n')
        h.write('#endif\n')
    nfiles = 0
    total_lines = 0
    for i in range(0, len(entries), a.per_file):
        chunk = entries[i:i + a.per_file]
        path = os.path.join(a.outdir, f'funcs_{nfiles:03d}.c')
        with Out(path) as o:
            o.write('/* Generated by tools/recomp/recomp.py - do not edit. */\n#include "funcs.h"\n\n')
            for e in chunk:
                if e in only_alt: lines = alt_body[e]
                else: lines = em.emit_function(funcs[e])
                if e in diff:
                    sig = f'void SH4_CALL {fname(e)}(Sh4Ctx *c)'
                    other = alt_body[e]
                    lines[lines.index(sig)] = f'static void SH4_CALL {fname(e)}_base(Sh4Ctx *c)'
                    other[other.index(sig)] = f'static void SH4_CALL {fname(e)}_alt(Sh4Ctx *c)'
                    lines += ['', '/* the English version of this function */'] + other + ['', sig,
                              '{', f'    if (g_alt) {fname(e)}_alt(c); else {fname(e)}_base(c);', '}']
                if e in hooks and e not in natives:
                    # Hooked (README §5.4): the recompiled body becomes f_X_orig, and f_X
                    # calls the native hook, which may change the arguments and calls it.
                    sig = f'void SH4_CALL {fname(e)}(Sh4Ctx *c)'
                    k = lines.index(sig)
                    lines[k] = f'void SH4_CALL {fname(e)}_orig(Sh4Ctx *c)'
                    lines += ['', f'/* {e:08X} hooked by {hooks[e]} */', sig, '{', f'    {hooks[e]}(c, {fname(e)}_orig);', '}']
                total_lines += len(lines)
                o.write('\n'.join(lines) + '\n\n')
        nfiles += 1
    for f in os.listdir(a.outdir):         # files left from a run that needed more of them
        m = re.fullmatch(r'funcs_(\d+)\.c', f)
        if m and int(m[1]) >= nfiles: os.remove(os.path.join(a.outdir, f))
    with Out(os.path.join(a.outdir, 'functab.c')) as o:
        o.write('/* Generated by tools/recomp/recomp.py - do not edit. */\n#include "funcs.h"\n\n')
        o.write('typedef struct { uint32_t addr; Sh4Fn fn; } Sh4FnEntry;\n')
        o.write(f'const unsigned g_functab_count = {len(entries)}u;\n')
        o.write('const Sh4FnEntry g_functab[] = {\n')
        for e in entries:
            o.write(f'    {{ 0x{e:08X}u, {fname(e)} }},\n')
        o.write('};\n')
    missing = sorted(set(natives) - set(funcs))
    rep = [f'functions      {len(entries)}', f'native         {len(natives)}' + (f' (not function entries: {", ".join("%08X" % m for m in missing)})' if missing else ''), f'C files        {nfiles} (+ functab.c, funcs.h)',
           f'C lines        {total_lines}'] + [f'{k:14} {v}' for k, v in em.stats.items()]
    if a.alt: rep.append(f'alt version    {len(diff)} functions differ, {len(only_alt)} only in it: ' + ' '.join('%08X' % e for e in sorted(diff)))
    rep.append(f'hooked         {len(hooks)}')
    rep.append(f'entry not first {getattr(em, "entry_not_first", 0)} (start with a goto to the entry)')
    rep.append(f'unsupported    {len(em.unsupported)}: ' + ', '.join(sorted(em.unsupported.values())))
    open(os.path.join(a.outdir, 'recomp_report.txt'), 'w').write('\n'.join(rep) + '\n')
    print('\n'.join(rep))

if __name__ == '__main__':
    main()
