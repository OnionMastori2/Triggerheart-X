"""SH-4 instruction -> C statement(s). Used by recomp.py (README §5.1 step 4).

lift(ins, ctx) returns a list of C lines for one non-branch instruction.
Branches are handled in recomp.py, which calls lift() for delay slots.
Constants from PC-relative loads are folded at recompile time.
"""
import re

class Unsupported(Exception):
    pass

def _imm(s):
    return int(s, 0)

def _u(v):
    return '0x%08Xu' % (v & 0xFFFFFFFF)

RX = {
    'reg':   re.compile(r'^r(\d+)$'),
    'bank':  re.compile(r'^r(\d+)_bank$'),
    'imm':   re.compile(r'^#(-?(?:0x)?[0-9a-fA-F]+)$'),
    'ind':   re.compile(r'^@r(\d+)$'),
    'post':  re.compile(r'^@r(\d+)\+$'),
    'pre':   re.compile(r'^@-r(\d+)$'),
    'disp':  re.compile(r'^@\((\d+),r(\d+)\)$'),
    'r0idx': re.compile(r'^@\(r0,r(\d+)\)$'),
    'gbr':   re.compile(r'^@\((\d+),gbr\)$'),
    'pcrel': re.compile(r'^@\((0x[0-9a-f]+)\)$'),
    'r0gbr': re.compile(r'^@\(r0,gbr\)$'),
    'fr':    re.compile(r'^fr(\d+)$'),
    'dr':    re.compile(r'^dr(\d+)$'),
    'fv':    re.compile(r'^fv(\d+)$'),
}

def parse(o):
    for k, rx in RX.items():
        m = rx.match(o)
        if m:
            return (k,) + tuple(m.groups())
    return ('sym', o)

def split(mn):
    if ' ' not in mn:
        return mn, []
    op, rest = mn.split(' ', 1)
    # split operands on commas not inside parentheses
    ops, depth, cur = [], 0, ''
    for ch in rest:
        if ch == '(': depth += 1
        if ch == ')': depth -= 1
        if ch == ',' and depth == 0:
            ops.append(cur); cur = ''
        else:
            cur += ch
    ops.append(cur)
    return op, ops

SIZE = {'b': 1, 'w': 2, 'l': 4}
RD = {1: 'RD8', 2: 'RD16', 4: 'RD32'}
WR = {1: 'WR8', 2: 'WR16', 4: 'WR32'}
SX = {1: 'SX8', 2: 'SX16', 4: ''}

CTRL = {'gbr': 'g_ctx.gbr', 'vbr': 'g_ctx.vbr', 'ssr': 'g_ctx.ssr', 'spc': 'g_ctx.spc',
        'sgr': 'g_ctx.sgr', 'dbr': 'g_ctx.dbr', 'mach': 'g_ctx.mach', 'macl': 'g_ctx.macl',
        'pr': 'g_ctx.pr', 'fpul': 'g_ctx.fpul'}

def addr_expr(p):
    k = p[0]
    if k == 'ind':   return f'R({p[1]})'
    if k == 'disp':  return f'(R({p[2]}) + {p[1]}u)'
    if k == 'r0idx': return f'(R(0) + R({p[1]}))'
    if k == 'gbr':   return f'(g_ctx.gbr + {p[1]}u)'
    if k == 'r0gbr': return '(R(0) + g_ctx.gbr)'
    raise Unsupported(p)

def lift(ins, img):
    op, ops = split(ins.mn)
    P = [parse(o) for o in ops]

    # ---------- moves ----------
    m = re.match(r'^mov(?:\.([bwl]))?$', op)
    if m:
        size = SIZE[m.group(1)] if m.group(1) else 0
        src, dst = P
        if size == 0:                                     # mov Rm,Rn / mov #imm,Rn
            if src[0] == 'imm': return [f'R({dst[1]}) = {_u(_imm(src[1]))};']
            return [f'R({dst[1]}) = R({src[1]});']
        if src[0] == 'pcrel':                             # folded literal
            a = int(src[1], 16)
            v = img.u16(a) if size == 2 else img.u32(a)
            if size == 2: v = (v ^ 0x8000) - 0x8000
            return [f'R({dst[1]}) = {_u(v)};  /* @{a:08X} */']
        if dst[0] == 'reg':                               # load
            n = dst[1]
            if src[0] == 'post':
                mreg = src[1]
                lines = [f'{{ uint32_t v_ = {SX[size]}({RD[size]}(R({mreg})));']
                if mreg != n: lines.append(f'  R({mreg}) += {size}u;')
                lines.append(f'  R({n}) = v_; }}')
                return lines
            return [f'R({n}) = {SX[size]}({RD[size]}({addr_expr(src)}));']
        if src[0] == 'reg':                               # store
            v = f'R({src[1]})'
            if dst[0] == 'pre':
                n = dst[1]
                return [f'{{ uint32_t v_ = {v}; R({n}) -= {size}u; {WR[size]}(R({n}), v_); }}']
            return [f'{WR[size]}({addr_expr(dst)}, {v});']
        raise Unsupported(ins.mn)
    if op == 'mova':
        return [f'R(0) = {_u(ins.pcload)};']
    if op == 'movca.l':
        return [f'WR32(R({P[1][1]}), R(0));']
    if op == 'movt':
        return [f'R({P[0][1]}) = T;']

    # ---------- arithmetic / logic ----------
    two = {'add': '+', 'sub': '-', 'and': '&', 'or': '|', 'xor': '^'}
    if op in two:
        src, dst = P
        if src[0] == 'imm':
            v = _imm(src[1])
            if op == 'add': return [f'R({dst[1]}) += {_u(v)};']
            return [f'R({dst[1]}) {two[op]}= {_u(v & 0xFF)};']
        if src[0] == 'imm' or op in two and src[0] == 'reg':
            return [f'R({dst[1]}) {two[op]}= R({src[1]});']
    if op in ('and.b', 'or.b', 'xor.b', 'tst.b'):         # #imm,@(r0,gbr)
        v = _imm(P[0][1]) & 0xFF
        a = '(R(0) + g_ctx.gbr)'
        if op == 'tst.b': return [f'T = (RD8({a}) & {v}u) == 0;']
        c = {'and.b': '&', 'or.b': '|', 'xor.b': '^'}[op]
        return [f'{{ uint32_t a_ = {a}; WR8(a_, RD8(a_) {c} {v}u); }}']
    if op == 'tst':
        if P[0][0] == 'imm': return [f'T = (R(0) & {_imm(P[0][1]) & 0xFF}u) == 0;']
        return [f'T = (R({P[0][1]}) & R({P[1][1]})) == 0;']
    if op == 'not':  return [f'R({P[1][1]}) = ~R({P[0][1]});']
    if op == 'neg':  return [f'R({P[1][1]}) = 0u - R({P[0][1]});']
    if op == 'negc': return [f'sh4_negc({P[0][1]}, {P[1][1]});']
    if op == 'addc': return [f'sh4_addc({P[0][1]}, {P[1][1]});']
    if op == 'subc': return [f'sh4_subc({P[0][1]}, {P[1][1]});']
    if op == 'addv': return [f'sh4_addv({P[0][1]}, {P[1][1]});']
    if op == 'subv': return [f'sh4_subv({P[0][1]}, {P[1][1]});']
    if op == 'div0s': return [f'sh4_div0s({P[0][1]}, {P[1][1]});']
    if op == 'div0u': return ['sh4_div0u();']
    if op == 'div1':  return [f'sh4_div1({P[0][1]}, {P[1][1]});']
    if op == 'dmuls.l': return [f'sh4_dmuls({P[0][1]}, {P[1][1]});']
    if op == 'dmulu.l': return [f'sh4_dmulu({P[0][1]}, {P[1][1]});']
    if op == 'mul.l':   return [f'g_ctx.macl = R({P[0][1]}) * R({P[1][1]});']
    if op == 'muls.w':  return [f'g_ctx.macl = (uint32_t)((int32_t)(int16_t)R({P[0][1]}) * (int32_t)(int16_t)R({P[1][1]}));']
    if op == 'mulu.w':  return [f'g_ctx.macl = (uint32_t)(uint16_t)R({P[0][1]}) * (uint32_t)(uint16_t)R({P[1][1]});']
    if op == 'mac.l':   return [f'sh4_macl({P[0][1]}, {P[1][1]});']
    if op == 'mac.w':   return [f'sh4_macw({P[0][1]}, {P[1][1]});']
    if op == 'dt':      return [f'R({P[0][1]}) -= 1u; T = R({P[0][1]}) == 0;']
    ext = {'extu.b': '(uint32_t)(uint8_t)', 'extu.w': '(uint32_t)(uint16_t)',
           'exts.b': 'SX8', 'exts.w': 'SX16'}
    if op in ext: return [f'R({P[1][1]}) = {ext[op]}(R({P[0][1]}));']
    if op == 'swap.b': return [f'{{ uint32_t v_ = R({P[0][1]}); R({P[1][1]}) = (v_ & 0xFFFF0000u) | ((v_ & 0xFF) << 8) | ((v_ >> 8) & 0xFF); }}']
    if op == 'swap.w': return [f'{{ uint32_t v_ = R({P[0][1]}); R({P[1][1]}) = (v_ << 16) | (v_ >> 16); }}']
    if op == 'xtrct':  return [f'R({P[1][1]}) = (R({P[1][1]}) >> 16) | (R({P[0][1]}) << 16);']

    # ---------- compares ----------
    cmp2 = {'cmp/eq': '==', 'cmp/hs': '>=', 'cmp/hi': '>'}
    if op in cmp2:
        if P[0][0] == 'imm': return [f'T = R(0) == {_u(_imm(P[0][1]))};']
        return [f'T = R({P[1][1]}) {cmp2[op]} R({P[0][1]});']
    if op == 'cmp/ge': return [f'T = (int32_t)R({P[1][1]}) >= (int32_t)R({P[0][1]});']
    if op == 'cmp/gt': return [f'T = (int32_t)R({P[1][1]}) > (int32_t)R({P[0][1]});']
    if op == 'cmp/pz': return [f'T = (int32_t)R({P[0][1]}) >= 0;']
    if op == 'cmp/pl': return [f'T = (int32_t)R({P[0][1]}) > 0;']
    if op == 'cmp/str': return [f'T = sh4_cmpstr(R({P[1][1]}), R({P[0][1]}));']

    # ---------- shifts ----------
    if op in ('shll', 'shal'): n = P[0][1]; return [f'T = R({n}) >> 31; R({n}) <<= 1;']
    if op == 'shlr': n = P[0][1]; return [f'T = R({n}) & 1; R({n}) >>= 1;']
    if op == 'shar': n = P[0][1]; return [f'T = R({n}) & 1; R({n}) = (uint32_t)((int32_t)R({n}) >> 1);']
    if op == 'rotl': n = P[0][1]; return [f'T = R({n}) >> 31; R({n}) = (R({n}) << 1) | T;']
    if op == 'rotr': n = P[0][1]; return [f'T = R({n}) & 1; R({n}) = (R({n}) >> 1) | (T << 31);']
    if op == 'rotcl': n = P[0][1]; return [f'{{ uint32_t c_ = R({n}) >> 31; R({n}) = (R({n}) << 1) | T; T = c_; }}']
    if op == 'rotcr': n = P[0][1]; return [f'{{ uint32_t c_ = R({n}) & 1; R({n}) = (R({n}) >> 1) | (T << 31); T = c_; }}']
    m = re.match(r'^shl([lr])(2|8|16)$', op)
    if m:
        return [f'R({P[0][1]}) {"<<" if m.group(1) == "l" else ">>"}= {m.group(2)};']
    if op == 'shad': return [f'R({P[1][1]}) = sh4_shad(R({P[1][1]}), R({P[0][1]}));']
    if op == 'shld': return [f'R({P[1][1]}) = sh4_shld(R({P[1][1]}), R({P[0][1]}));']

    # ---------- flags / misc ----------
    if op == 'clrt': return ['T = 0;']
    if op == 'sett': return ['T = 1;']
    if op == 'clrs': return ['g_ctx.s = 0;']
    if op == 'sets': return ['g_ctx.s = 1;']
    if op == 'clrmac': return ['g_ctx.mach = g_ctx.macl = 0;']
    if op == 'nop': return []
    if op == 'tas.b':
        return [f'{{ uint32_t a_ = R({P[0][1]}), v_ = RD8(a_); T = v_ == 0; WR8(a_, v_ | 0x80u); }}']
    if op == 'pref': return [f'sh4_pref(R({P[0][1]}));']
    if op in ('ocbi', 'ocbp', 'ocbwb'): return [f'/* {op} */']
    if op == 'sleep': return ['sh4_sleep();']
    if op == 'trapa': return [f'sh4_trapa({_imm(P[0][1]) & 0xFF}u);']

    # ---------- system / control registers ----------
    if op in ('sts', 'stc'):
        src, dst = P
        n = dst[1]
        s = src[1] if src[0] in ('sym',) else None
        if src[0] == 'bank': return [f'R({n}) = g_ctx.rbank[{src[1]}];']
        if s == 'sr':    return [f'R({n}) = sh4_get_sr();']
        if s == 'fpscr': return [f'R({n}) = g_ctx.fpscr;']
        if s in CTRL:    return [f'R({n}) = {CTRL[s]};']
    if op in ('sts.l', 'stc.l'):
        src, dst = P
        n = dst[1]
        if src[0] == 'bank': v = f'g_ctx.rbank[{src[1]}]'
        elif src[1] == 'sr': v = 'sh4_get_sr()'
        elif src[1] == 'fpscr': v = 'g_ctx.fpscr'
        else: v = CTRL[src[1]]
        return [f'{{ uint32_t v_ = {v}; R({n}) -= 4u; WR32(R({n}), v_); }}']
    if op in ('lds', 'ldc'):
        src, dst = P
        v = f'R({src[1]})'
        if dst[0] == 'bank': return [f'g_ctx.rbank[{dst[1]}] = {v};']
        d = dst[1]
        if d == 'sr':    return [f'sh4_set_sr({v});']
        if d == 'fpscr': return [f'sh4_set_fpscr({v});']
        if d in CTRL:    return [f'{CTRL[d]} = {v};']
    if op in ('lds.l', 'ldc.l'):
        src, dst = P
        mreg = src[1]
        load = f'RD32(R({mreg}))'
        if dst[0] == 'bank': tgt = f'g_ctx.rbank[{dst[1]}] = v_;'
        elif dst[1] == 'sr': tgt = 'sh4_set_sr(v_);'
        elif dst[1] == 'fpscr': tgt = 'sh4_set_fpscr(v_);'
        else: tgt = f'{CTRL[dst[1]]} = v_;'
        return [f'{{ uint32_t v_ = {load}; R({mreg}) += 4u; {tgt} }}']

    # ---------- FPU ----------
    f2 = {'fadd': 'sh4_fadd', 'fsub': 'sh4_fsub', 'fmul': 'sh4_fmul', 'fdiv': 'sh4_fdiv',
          'fcmp/eq': 'sh4_fcmpeq', 'fcmp/gt': 'sh4_fcmpgt'}
    if op in f2: return [f'{f2[op]}({P[0][1]}, {P[1][1]});']
    if op == 'fmac': return [f'sh4_fmac({P[1][1]}, {P[2][1]});']
    f1 = {'fneg': 'sh4_fneg', 'fabs': 'sh4_fabs', 'fsqrt': 'sh4_fsqrt', 'fsrra': 'sh4_fsrra'}
    if op in f1: return [f'{f1[op]}({P[0][1]});']
    if op == 'fldi0': return [f'FRI({P[0][1]}) = 0x00000000u;']
    if op == 'fldi1': return [f'FRI({P[0][1]}) = 0x3F800000u;']
    if op == 'fsts':  return [f'FRI({P[1][1]}) = g_ctx.fpul;']
    if op == 'flds':  return [f'g_ctx.fpul = FRI({P[0][1]});']
    if op == 'float': return [f'sh4_float({P[1][1]});']
    if op == 'ftrc':  return [f'sh4_ftrc({P[0][1]});']
    if op == 'fcnvsd': return [f'sh4_fcnvsd({P[1][1]});']
    if op == 'fcnvds': return [f'sh4_fcnvds({P[0][1]});']
    if op == 'fipr':  return [f'sh4_fipr({P[0][1]}, {P[1][1]});']
    if op == 'ftrv':  return [f'sh4_ftrv({P[1][1]});']
    if op == 'fsca':  return [f'sh4_fsca({P[1][1]});']
    if op == 'fschg': return ['g_ctx.fpscr ^= FPSCR_SZ;']
    if op == 'frchg': return ['sh4_set_fpscr(g_ctx.fpscr ^ FPSCR_FR);']
    if op == 'fmov':
        return [f'sh4_fmov_rr({P[0][1]}, {P[1][1]});']
    if op == 'fmov.s':
        src, dst = P
        if src[0] == 'fr':                                     # store
            mreg = src[1]
            if dst[0] == 'pre':
                n = dst[1]
                return [f'R({n}) -= sh4_fmov_size(); sh4_fmov_store({mreg}, R({n}));']
            return [f'sh4_fmov_store({mreg}, {addr_expr(dst)});']
        n = dst[1]                                             # load
        if src[0] == 'post':
            return [f'R({src[1]}) += sh4_fmov_load({n}, R({src[1]}));']
        return [f'sh4_fmov_load({n}, {addr_expr(src)});']

    raise Unsupported(ins.mn)

# ---- fixed FPU mode -------------------------------------------------------------
# Functions that never write FPSCR run in the ABI's mode (PR = 0, SZ = 0; checked at
# entry in SH4_CALLSTACK builds), so their FPU code needs neither the double-precision
# nor the 64-bit-move form.
_FIX = re.compile(r'\bsh4_(fadd|fsub|fmul|fdiv|fcmpeq|fcmpgt|fneg|fabs|fsqrt|float|ftrc)\(')
def fix_fpu(line):
    line = _FIX.sub(r'sh4_\1_s(', line)
    line = re.sub(r'sh4_fmov_rr\((\d+), (\d+)\);', r'FRI(\2) = FRI(\1);', line)
    line = re.sub(r'sh4_fmov_size\(\)', '4u', line)
    line = re.sub(r'^R\((\d+)\) \+= sh4_fmov_load\((\d+), (R\(\d+\))\);$', r'FRI(\2) = RD32(\3); R(\1) += 4u;', line)
    line = re.sub(r'sh4_fmov_load\((\d+), (.*)\);$', r'FRI(\1) = RD32(\2);', line)
    line = re.sub(r'sh4_fmov_store\((\d+), (.*)\);$', r'WR32(\2, FRI(\1));', line)
    return line

# The same where FPSCR.SZ is known to be 1 (recomp.py, fpu_modes).
def fix_fpu64(line):
    line = re.sub(r'sh4_fmov_size\(\)', '8u', line)
    line = re.sub(r'sh4_fmov_(rr|load|store)\(', r'sh4_fmov64_\1(', line)
    return fix_fpu(line)
