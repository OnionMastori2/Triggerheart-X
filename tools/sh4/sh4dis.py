"""SH-4 (SH7750 / Dreamcast) instruction decoder.

decode(op, pc) -> Insn with mnemonic text plus the facts the analyser and the
recompiler need: control-flow kind, branch target, delay slot, PC-relative
load address. Little-endian 16-bit opcodes.

Field letters in the patterns:  n = Rn, m = Rm, d = displacement, i = immediate.
Patterns are tried most-specific first (fixed bits counted).
"""
from dataclasses import dataclass

def s8(v):  return v - 0x100 if v & 0x80 else v
def s12(v): return v - 0x1000 if v & 0x800 else v

@dataclass
class Insn:
    pc: int
    op: int
    mn: str          # mnemonic text, e.g. "mov.l @(0x8c010040),r1"
    kind: str = ''   # '', 'br', 'cbr', 'call', 'ret', 'ijmp', 'icall', 'braf', 'bsrf', 'trap', 'rte', 'illegal'
    target: int = None   # branch/call target, if static
    delay: bool = False  # has a delay slot
    pcload: int = None   # address read by mov.w/mov.l @(d,PC) or mova
    pcsize: int = 0      # 2, 4, or 0 for mova (address only)
    rn: int = None       # destination/operand register where useful
    rm: int = None

_TABLE = []

def _p(pattern, fmt, kind='', delay=False, extra=None):
    bits = pattern.replace(' ', '')
    assert len(bits) == 16, pattern
    mask = val = 0
    fields = {}
    for i, ch in enumerate(bits):
        b = 15 - i
        if ch in '01':
            mask |= 1 << b
            val |= int(ch) << b
        else:
            fields.setdefault(ch, []).append(b)
    _TABLE.append((bin(mask).count('1'), mask, val, fields, fmt, kind, delay, extra))

def _field(op, bits):
    v = 0
    for b in bits:            # bits listed high to low
        v = (v << 1) | ((op >> b) & 1)
    return v

# ---- 0000 ---------------------------------------------------------------
_p('0000 0000 0000 1000', 'clrt')
_p('0000 0000 0010 1000', 'clrmac')
_p('0000 0000 0001 1001', 'div0u')
_p('0000 0000 0000 1001', 'nop')
_p('0000 0000 0010 1011', 'rte', 'rte', True)
_p('0000 0000 0000 1011', 'rts', 'ret', True)
_p('0000 0000 0001 1000', 'sett')
_p('0000 0000 0001 1011', 'sleep')
_p('0000 0000 0100 1000', 'clrs')
_p('0000 0000 0101 1000', 'sets')
_p('0000 nnnn 0010 1001', 'movt r{n}')
_p('0000 nnnn 0000 0010', 'stc sr,r{n}')
_p('0000 nnnn 0001 0010', 'stc gbr,r{n}')
_p('0000 nnnn 0010 0010', 'stc vbr,r{n}')
_p('0000 nnnn 0011 0010', 'stc ssr,r{n}')
_p('0000 nnnn 0100 0010', 'stc spc,r{n}')
_p('0000 nnnn 0011 1010', 'stc sgr,r{n}')
_p('0000 nnnn 1111 1010', 'stc dbr,r{n}')
_p('0000 nnnn 1mmm 0010', 'stc r{m}_bank,r{n}')
_p('0000 nnnn 0000 1010', 'sts mach,r{n}')
_p('0000 nnnn 0001 1010', 'sts macl,r{n}')
_p('0000 nnnn 0010 1010', 'sts pr,r{n}')
_p('0000 nnnn 0101 1010', 'sts fpul,r{n}')
_p('0000 nnnn 0110 1010', 'sts fpscr,r{n}')
_p('0000 mmmm 0010 0011', 'braf r{m}', 'braf', True)
_p('0000 mmmm 0000 0011', 'bsrf r{m}', 'bsrf', True)
_p('0000 nnnn 1000 0011', 'pref @r{n}')
_p('0000 nnnn 1001 0011', 'ocbi @r{n}')
_p('0000 nnnn 1010 0011', 'ocbp @r{n}')
_p('0000 nnnn 1011 0011', 'ocbwb @r{n}')
_p('0000 nnnn 1100 0011', 'movca.l r0,@r{n}')
_p('0000 nnnn mmmm 0100', 'mov.b r{m},@(r0,r{n})')
_p('0000 nnnn mmmm 0101', 'mov.w r{m},@(r0,r{n})')
_p('0000 nnnn mmmm 0110', 'mov.l r{m},@(r0,r{n})')
_p('0000 nnnn mmmm 0111', 'mul.l r{m},r{n}')
_p('0000 nnnn mmmm 1100', 'mov.b @(r0,r{m}),r{n}')
_p('0000 nnnn mmmm 1101', 'mov.w @(r0,r{m}),r{n}')
_p('0000 nnnn mmmm 1110', 'mov.l @(r0,r{m}),r{n}')
_p('0000 nnnn mmmm 1111', 'mac.l @r{m}+,@r{n}+')
# ---- 0001 ---------------------------------------------------------------
_p('0001 nnnn mmmm dddd', 'mov.l r{m},@({d4},r{n})')
# ---- 0010 ---------------------------------------------------------------
for code, f in (('0000','mov.b r{m},@r{n}'),('0001','mov.w r{m},@r{n}'),('0010','mov.l r{m},@r{n}'),
                ('0100','mov.b r{m},@-r{n}'),('0101','mov.w r{m},@-r{n}'),('0110','mov.l r{m},@-r{n}'),
                ('0111','div0s r{m},r{n}'),('1000','tst r{m},r{n}'),('1001','and r{m},r{n}'),
                ('1010','xor r{m},r{n}'),('1011','or r{m},r{n}'),('1100','cmp/str r{m},r{n}'),
                ('1101','xtrct r{m},r{n}'),('1110','mulu.w r{m},r{n}'),('1111','muls.w r{m},r{n}')):
    _p('0010 nnnn mmmm ' + code, f)
# ---- 0011 ---------------------------------------------------------------
for code, f in (('0000','cmp/eq r{m},r{n}'),('0010','cmp/hs r{m},r{n}'),('0011','cmp/ge r{m},r{n}'),
                ('0100','div1 r{m},r{n}'),('0101','dmulu.l r{m},r{n}'),('0110','cmp/hi r{m},r{n}'),
                ('0111','cmp/gt r{m},r{n}'),('1000','sub r{m},r{n}'),('1010','subc r{m},r{n}'),
                ('1011','subv r{m},r{n}'),('1100','add r{m},r{n}'),('1101','dmuls.l r{m},r{n}'),
                ('1110','addc r{m},r{n}'),('1111','addv r{m},r{n}')):
    _p('0011 nnnn mmmm ' + code, f)
# ---- 0100 ---------------------------------------------------------------
for code, f in (('0000 0000','shll r{n}'),('0001 0000','dt r{n}'),('0010 0000','shal r{n}'),
                ('0000 0001','shlr r{n}'),('0001 0001','cmp/pz r{n}'),('0010 0001','shar r{n}'),
                ('0000 0100','rotl r{n}'),('0010 0100','rotcl r{n}'),('0000 0101','rotr r{n}'),
                ('0001 0101','cmp/pl r{n}'),('0010 0101','rotcr r{n}'),
                ('0000 1000','shll2 r{n}'),('0001 1000','shll8 r{n}'),('0010 1000','shll16 r{n}'),
                ('0000 1001','shlr2 r{n}'),('0001 1001','shlr8 r{n}'),('0010 1001','shlr16 r{n}'),
                ('0001 1011','tas.b @r{n}'),
                ('0000 0011','stc.l sr,@-r{n}'),('0001 0011','stc.l gbr,@-r{n}'),('0010 0011','stc.l vbr,@-r{n}'),
                ('0011 0011','stc.l ssr,@-r{n}'),('0100 0011','stc.l spc,@-r{n}'),('0011 0010','stc.l sgr,@-r{n}'),
                ('1111 0010','stc.l dbr,@-r{n}'),
                ('0000 0010','sts.l mach,@-r{n}'),('0001 0010','sts.l macl,@-r{n}'),('0010 0010','sts.l pr,@-r{n}'),
                ('0101 0010','sts.l fpul,@-r{n}'),('0110 0010','sts.l fpscr,@-r{n}')):
    _p('0100 nnnn ' + code, f)
_p('0100 nnnn 1mmm 0011', 'stc.l r{m}_bank,@-r{n}')
for code, f in (('0000 1110','ldc r{m},sr'),('0001 1110','ldc r{m},gbr'),('0010 1110','ldc r{m},vbr'),
                ('0011 1110','ldc r{m},ssr'),('0100 1110','ldc r{m},spc'),('1111 1010','ldc r{m},dbr'),
                ('0000 0111','ldc.l @r{m}+,sr'),('0001 0111','ldc.l @r{m}+,gbr'),('0010 0111','ldc.l @r{m}+,vbr'),
                ('0011 0111','ldc.l @r{m}+,ssr'),('0100 0111','ldc.l @r{m}+,spc'),('1111 0110','ldc.l @r{m}+,dbr'),
                ('0000 1010','lds r{m},mach'),('0001 1010','lds r{m},macl'),('0010 1010','lds r{m},pr'),
                ('0101 1010','lds r{m},fpul'),('0110 1010','lds r{m},fpscr'),
                ('0000 0110','lds.l @r{m}+,mach'),('0001 0110','lds.l @r{m}+,macl'),('0010 0110','lds.l @r{m}+,pr'),
                ('0101 0110','lds.l @r{m}+,fpul'),('0110 0110','lds.l @r{m}+,fpscr')):
    _p('0100 mmmm ' + code, f)
_p('0100 mmmm 1nnn 1110', 'ldc r{m},r{n}_bank')
_p('0100 mmmm 1nnn 0111', 'ldc.l @r{m}+,r{n}_bank')
_p('0100 mmmm 0010 1011', 'jmp @r{m}', 'ijmp', True)
_p('0100 mmmm 0000 1011', 'jsr @r{m}', 'icall', True)
_p('0100 nnnn mmmm 1100', 'shad r{m},r{n}')
_p('0100 nnnn mmmm 1101', 'shld r{m},r{n}')
_p('0100 nnnn mmmm 1111', 'mac.w @r{m}+,@r{n}+')
# ---- 0101 ---------------------------------------------------------------
_p('0101 nnnn mmmm dddd', 'mov.l @({d4},r{m}),r{n}')
# ---- 0110 ---------------------------------------------------------------
for code, f in (('0000','mov.b @r{m},r{n}'),('0001','mov.w @r{m},r{n}'),('0010','mov.l @r{m},r{n}'),
                ('0011','mov r{m},r{n}'),('0100','mov.b @r{m}+,r{n}'),('0101','mov.w @r{m}+,r{n}'),
                ('0110','mov.l @r{m}+,r{n}'),('0111','not r{m},r{n}'),('1000','swap.b r{m},r{n}'),
                ('1001','swap.w r{m},r{n}'),('1010','negc r{m},r{n}'),('1011','neg r{m},r{n}'),
                ('1100','extu.b r{m},r{n}'),('1101','extu.w r{m},r{n}'),('1110','exts.b r{m},r{n}'),
                ('1111','exts.w r{m},r{n}')):
    _p('0110 nnnn mmmm ' + code, f)
# ---- 0111 ---------------------------------------------------------------
_p('0111 nnnn iiii iiii', 'add #{si},r{n}')
# ---- 1000 ---------------------------------------------------------------
_p('1000 0000 nnnn dddd', 'mov.b r0,@({d1},r{n})')
_p('1000 0001 nnnn dddd', 'mov.w r0,@({d2},r{n})')
_p('1000 0100 mmmm dddd', 'mov.b @({d1},r{m}),r0')
_p('1000 0101 mmmm dddd', 'mov.w @({d2},r{m}),r0')
_p('1000 1000 iiii iiii', 'cmp/eq #{si},r0')
_p('1000 1001 dddd dddd', 'bt {b8}', 'cbr')
_p('1000 1011 dddd dddd', 'bf {b8}', 'cbr')
_p('1000 1101 dddd dddd', 'bt/s {b8}', 'cbr', True)
_p('1000 1111 dddd dddd', 'bf/s {b8}', 'cbr', True)
# ---- 1001 / 1101: PC-relative loads --------------------------------------
_p('1001 nnnn dddd dddd', 'mov.w @({pcw}),r{n}')
_p('1101 nnnn dddd dddd', 'mov.l @({pcl}),r{n}')
# ---- 1010 / 1011 ----------------------------------------------------------
_p('1010 dddd dddd dddd', 'bra {b12}', 'br', True)
_p('1011 dddd dddd dddd', 'bsr {b12}', 'call', True)
# ---- 1100 ---------------------------------------------------------------
for code, f in (('0000','mov.b r0,@({d1},gbr)'),('0001','mov.w r0,@({d2},gbr)'),('0010','mov.l r0,@({d4},gbr)'),
                ('0100','mov.b @({d1},gbr),r0'),('0101','mov.w @({d2},gbr),r0'),('0110','mov.l @({d4},gbr),r0'),
                ('1000','tst #{ui},r0'),('1001','and #{ui},r0'),('1010','xor #{ui},r0'),('1011','or #{ui},r0'),
                ('1100','tst.b #{ui},@(r0,gbr)'),('1101','and.b #{ui},@(r0,gbr)'),
                ('1110','xor.b #{ui},@(r0,gbr)'),('1111','or.b #{ui},@(r0,gbr)')):
    key = 'dddd dddd' if '{d' in f else 'iiii iiii'
    _p('1100 ' + code + ' ' + key, f)
_p('1100 0011 iiii iiii', 'trapa #{ui}', 'trap')
_p('1100 0111 dddd dddd', 'mova @({pcl}),r0')
# ---- 1110 ---------------------------------------------------------------
_p('1110 nnnn iiii iiii', 'mov #{si},r{n}')
# ---- 1111: FPU ------------------------------------------------------------
for code, f in (('0000','fadd fr{m},fr{n}'),('0001','fsub fr{m},fr{n}'),('0010','fmul fr{m},fr{n}'),
                ('0011','fdiv fr{m},fr{n}'),('0100','fcmp/eq fr{m},fr{n}'),('0101','fcmp/gt fr{m},fr{n}'),
                ('0110','fmov.s @(r0,r{m}),fr{n}'),('0111','fmov.s fr{m},@(r0,r{n})'),
                ('1000','fmov.s @r{m},fr{n}'),('1001','fmov.s @r{m}+,fr{n}'),('1010','fmov.s fr{m},@r{n}'),
                ('1011','fmov.s fr{m},@-r{n}'),('1100','fmov fr{m},fr{n}'),('1110','fmac fr0,fr{m},fr{n}')):
    _p('1111 nnnn mmmm ' + code, f)
for code, f in (('0000','fsts fpul,fr{n}'),('0001','flds fr{n},fpul'),('0010','float fpul,fr{n}'),
                ('0011','ftrc fr{n},fpul'),('0100','fneg fr{n}'),('0101','fabs fr{n}'),('0110','fsqrt fr{n}'),
                ('0111','fsrra fr{n}'),('1000','fldi0 fr{n}'),('1001','fldi1 fr{n}'),
                ('1010','fcnvsd fpul,dr{n}'),('1011','fcnvds dr{n},fpul')):
    _p('1111 nnnn ' + code + ' 1101', f)
_p('1111 nnmm 1110 1101', 'fipr fv{m4},fv{n4}')
_p('1111 nnn0 1111 1101', 'fsca fpul,dr{n2}')
_p('1111 nn01 1111 1101', 'ftrv xmtrx,fv{n4}')
_p('1111 0011 1111 1101', 'fschg')
_p('1111 1011 1111 1101', 'frchg')

_TABLE.sort(key=lambda t: -t[0])

# Fast lookup: cache by opcode (65536 entries max, built lazily).
_cache = {}

def _match(op):
    hit = _cache.get(op)
    if hit is None:
        hit = next((t for t in _TABLE if op & t[1] == t[2]), False)
        _cache[op] = hit
    return hit

def decode(op, pc):
    t = _match(op)
    if not t:
        return Insn(pc, op, '.word 0x%04x' % op, 'illegal')
    _, _, _, fields, fmt, kind, delay, _ = t
    f = {k: _field(op, v) for k, v in fields.items()}
    ins = Insn(pc, op, '', kind, delay=delay)
    vals = {}
    if 'n' in f:
        n = f['n']; vals['n'] = n; vals['n4'] = n * 4 if len(fields['n']) == 2 else n
        vals['n2'] = n * 2; ins.rn = n
        if len(fields['n']) == 2: vals['n4'] = n * 4
    if 'm' in f:
        m = f['m']; vals['m'] = m; ins.rm = m
        if len(fields['m']) == 2: vals['m4'] = m * 4
    if 'i' in f:
        vals['si'] = s8(f['i']); vals['ui'] = '0x%x' % f['i']
    if 'd' in f:
        d = f['d']
        vals['d1'], vals['d2'], vals['d4'] = d, d * 2, d * 4
        if '{b8}' in fmt:
            ins.target = pc + 4 + s8(d) * 2; vals['b8'] = '0x%08x' % ins.target
        elif '{b12}' in fmt:
            ins.target = pc + 4 + s12(d) * 2; vals['b12'] = '0x%08x' % ins.target
        elif '{pcw}' in fmt:
            ins.pcload, ins.pcsize = pc + 4 + d * 2, 2; vals['pcw'] = '0x%08x' % ins.pcload
        elif '{pcl}' in fmt:
            ins.pcload = ((pc + 4) & ~3) + d * 4
            ins.pcsize = 0 if fmt.startswith('mova') else 4
            vals['pcl'] = '0x%08x' % ins.pcload
    ins.mn = fmt.format(**vals)
    return ins

def coverage_check():
    """Count opcodes that decode (sanity check for the table)."""
    return sum(1 for op in range(65536) if _match(op))

if __name__ == '__main__':
    import sys, struct
    print('decodable opcodes:', coverage_check(), '/ 65536')
    if len(sys.argv) > 2:
        data = open(sys.argv[1], 'rb').read()
        base = 0x8C010000
        start = int(sys.argv[2], 16); count = int(sys.argv[3]) if len(sys.argv) > 3 else 32
        for i in range(count):
            pc = start + i * 2
            op = struct.unpack_from('<H', data, pc - base)[0]
            ins = decode(op, pc)
            print('%08x  %04x  %s' % (pc, op, ins.mn))
