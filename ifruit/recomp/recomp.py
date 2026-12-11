#!/usr/bin/env python3
"""Static recompiler: the game's ARM/Thumb shared library (libifruit.so) -> portable C.

Each function in the library becomes one C function. Guest registers live in C locals inside a
function and in the global `cpu` across calls; guest memory is host memory (32-bit hosts: the PSP,
or a PC build made with -m32), so loads and stores are plain pointer accesses.

libgcc helpers (soft-float, division) are replaced by native C, imports (libc, libm, OpenGL ES,
JNI glue) go to hand-written host functions named H_<symbol>.

usage: recomp.py lib.so outdir
"""
import struct, subprocess, sys, os, collections

SO, OUT = sys.argv[1], sys.argv[2]
data = open(SO, 'rb').read()

# ------------------------------------------------------------------ ELF reading (via readelf)
def readelf(*a):
    return subprocess.run(['readelf', '-W'] + list(a) + [SO], capture_output=True, text=True).stdout

sections = {}
for l in readelf('-S').splitlines():
    p = l.replace('[ ', '[').split()
    if len(p) > 6 and p[0].startswith('[') and p[0] != '[Nr]':
        sections[p[1]] = (int(p[3], 16), int(p[5], 16))     # name -> (addr, size)

funcs = {}            # addr(even) -> (size, name, thumb)
names = collections.defaultdict(list)
maps = []             # (addr, kind) kind in t a d
for l in readelf('-s').splitlines():
    p = l.split()
    if len(p) < 8 or not p[0].endswith(':'):
        continue
    try:
        v = int(p[1], 16); sz = int(p[2])
    except ValueError:
        continue
    nm = p[7]
    if nm in ('$t', '$a', '$d'):
        maps.append((v, nm[1]))
    elif p[3] == 'FUNC' and v:
        a = v & ~1
        names[a].append(nm)
        if a not in funcs or sz > funcs[a][0]:
            funcs[a] = (sz, nm, v & 1)
maps = sorted(set(maps))
EXTRA = os.path.join(os.path.dirname(os.path.abspath(sys.argv[2])), 'extra_funcs.txt')
if os.path.exists(EXTRA):
    for l in open(EXTRA):
        p = l.split()
        if p:
            a = int(p[0], 16); th = int(p[1]) if len(p) > 1 else 1
            if a not in funcs: funcs[a] = (0, 'sub_%x' % a, th); names[a].append('sub_%x' % a)
# functions without a size (discovered ones): up to the next function
_st = sorted(funcs)
for i, a in enumerate(_st):
    if funcs[a][0] == 0 and i + 1 < len(_st):
        funcs[a] = (_st[i + 1] - a, funcs[a][1], funcs[a][2])
pool = set()          # literal-pool addresses seen through pc-relative loads
discovered = collections.Counter()

def is_data(a):
    """mapping symbols: is address a inside a $d (literal pool) range?"""
    lo, hi = 0, len(maps) - 1; k = None
    while lo <= hi:
        m = (lo + hi) // 2
        if maps[m][0] <= a: k = maps[m][1]; lo = m + 1
        else: hi = m - 1
    return k == 'd'

# relocations: addresses patched at load time must not be constant-folded
relocated = set()
plt_syms = []
slot_val = {}         # JUMP_SLOT symbol -> its value when defined in this library
for l in readelf('-r').splitlines():
    p = l.split()
    if len(p) >= 3 and p[2].startswith('R_ARM'):
        relocated.add(int(p[0], 16))
        if p[2] == 'R_ARM_JUMP_SLOT':
            plt_syms.append(p[4])
            try: slot_val[p[4].split('@')[0]] = int(p[3], 16)
            except (ValueError, IndexError): pass
plt_addr, plt_size = sections['.plt']
plt_map = {}          # PLT entry address -> imported symbol
for i, s in enumerate(plt_syms):
    plt_map[plt_addr + 20 + 12 * i] = s.split('@')[0]

# ------------------------------------------------------------------ helpers replaced by C
# name -> C statement(s) using locals r0..r3 and flags (inline, no register sync)
F = 'f2u(u2f(r0) %s u2f(r1))'
D = 'd2r(r2d(r0,r1) %s r2d(r2,r3))'
INLINE = {
    '__aeabi_fadd': 'r0 = ' + F % '+' + ';', '__addsf3': 'r0 = ' + F % '+' + ';',
    '__aeabi_fsub': 'r0 = ' + F % '-' + ';', '__subsf3': 'r0 = ' + F % '-' + ';',
    '__aeabi_frsub': 'r0 = f2u(u2f(r1) - u2f(r0));',
    '__aeabi_fmul': 'r0 = ' + F % '*' + ';', '__mulsf3': 'r0 = ' + F % '*' + ';',
    '__aeabi_fdiv': 'r0 = f2u(fdiv(u2f(r0), u2f(r1)));', '__divsf3': 'r0 = f2u(fdiv(u2f(r0), u2f(r1)));',
    '__aeabi_i2f': 'r0 = f2u((float)(int32_t)r0);', '__floatsisf': 'r0 = f2u((float)(int32_t)r0);',
    '__aeabi_ui2f': 'r0 = f2u((float)r0);', '__floatunsisf': 'r0 = f2u((float)r0);',
    '__aeabi_l2f': 'r0 = f2u((float)(int64_t)r64(r0,r1));', '__aeabi_ul2f': 'r0 = f2u((float)r64(r0,r1));',
    '__floatdisf': 'r0 = f2u((float)(int64_t)r64(r0,r1));', '__floatundisf': 'r0 = f2u((float)r64(r0,r1));',
    '__aeabi_f2iz': 'r0 = (uint32_t)f2i(u2f(r0));', '__fixsfsi': 'r0 = (uint32_t)f2i(u2f(r0));',
    '__aeabi_f2uiz': 'r0 = f2ui(u2f(r0));', '__fixunssfsi': 'r0 = f2ui(u2f(r0));',
    '__aeabi_f2d': '{ double d_ = (double)u2f(r0); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__extendsfdf2': '{ double d_ = (double)u2f(r0); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_d2f': 'r0 = f2u((float)r2d(r0,r1));', '__truncdfsf2': 'r0 = f2u((float)r2d(r0,r1));',
    '__aeabi_d2iz': 'r0 = (uint32_t)d2i(r2d(r0,r1));', '__fixdfsi': 'r0 = (uint32_t)d2i(r2d(r0,r1));',
    '__aeabi_d2uiz': 'r0 = d2ui(r2d(r0,r1));', '__fixunsdfsi': 'r0 = d2ui(r2d(r0,r1));',
    '__aeabi_d2ulz': '{ uint64_t q_ = d2ul(r2d(r0,r1)); r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); }',
    '__fixunsdfdi': '{ uint64_t q_ = d2ul(r2d(r0,r1)); r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); }',
    '__aeabi_i2d': '{ double d_ = (double)(int32_t)r0; r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__floatsidf': '{ double d_ = (double)(int32_t)r0; r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_ui2d': '{ double d_ = (double)r0; r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__floatunsidf': '{ double d_ = (double)r0; r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_l2d': '{ double d_ = (double)(int64_t)r64(r0,r1); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__floatdidf': '{ double d_ = (double)(int64_t)r64(r0,r1); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_ul2d': '{ double d_ = (double)r64(r0,r1); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__floatundidf': '{ double d_ = (double)r64(r0,r1); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_dadd': '{ double d_ = ' + 'r2d(r0,r1) + r2d(r2,r3)' + '; r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__adddf3': '{ double d_ = r2d(r0,r1) + r2d(r2,r3); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_dsub': '{ double d_ = r2d(r0,r1) - r2d(r2,r3); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__subdf3': '{ double d_ = r2d(r0,r1) - r2d(r2,r3); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_drsub': '{ double d_ = r2d(r2,r3) - r2d(r0,r1); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_dmul': '{ double d_ = r2d(r0,r1) * r2d(r2,r3); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__muldf3': '{ double d_ = r2d(r0,r1) * r2d(r2,r3); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__aeabi_ddiv': '{ double d_ = ddiv(r2d(r0,r1), r2d(r2,r3)); r0 = d2lo(d_); r1 = d2hi(d_); }',
    '__divdf3': '{ double d_ = ddiv(r2d(r0,r1), r2d(r2,r3)); r0 = d2lo(d_); r1 = d2hi(d_); }',
    # comparisons returning 0/1
    '__aeabi_fcmpeq': 'r0 = u2f(r0) == u2f(r1);', '__aeabi_fcmplt': 'r0 = u2f(r0) < u2f(r1);',
    '__aeabi_fcmple': 'r0 = u2f(r0) <= u2f(r1);', '__aeabi_fcmpge': 'r0 = u2f(r0) >= u2f(r1);',
    '__aeabi_fcmpgt': 'r0 = u2f(r0) > u2f(r1);',
    '__aeabi_dcmpeq': 'r0 = r2d(r0,r1) == r2d(r2,r3);', '__aeabi_dcmplt': 'r0 = r2d(r0,r1) < r2d(r2,r3);',
    '__aeabi_dcmple': 'r0 = r2d(r0,r1) <= r2d(r2,r3);', '__aeabi_dcmpge': 'r0 = r2d(r0,r1) >= r2d(r2,r3);',
    '__aeabi_dcmpgt': 'r0 = r2d(r0,r1) > r2d(r2,r3);',
    # libgcc-style comparisons: -1/0/1 (gt/ge return -1 for unordered, lt/le +1)
    '__cmpsf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), 1);', '__eqsf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), 1);',
    '__nesf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), 1);', '__ltsf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), 1);',
    '__lesf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), 1);', '__gtsf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), -1);',
    '__gesf2': 'r0 = (uint32_t)fcmp3(u2f(r0), u2f(r1), -1);',
    '__cmpdf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), 1);', '__eqdf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), 1);',
    '__nedf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), 1);', '__ltdf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), 1);',
    '__ledf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), 1);', '__gtdf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), -1);',
    '__gedf2': 'r0 = (uint32_t)dcmp3(r2d(r0,r1), r2d(r2,r3), -1);',
    # comparisons returning flags (Z: equal, C: not less, unordered C=1 Z=0)
    '__aeabi_cfcmple': 'fflags(u2f(r0), u2f(r1), &N, &Z, &C, &V);', '__aeabi_cfcmpeq': 'fflags(u2f(r0), u2f(r1), &N, &Z, &C, &V);',
    '__aeabi_cfrcmple': 'fflags(u2f(r1), u2f(r0), &N, &Z, &C, &V);',
    '__aeabi_cdcmple': 'dflags(r2d(r0,r1), r2d(r2,r3), &N, &Z, &C, &V);', '__aeabi_cdcmpeq': 'dflags(r2d(r0,r1), r2d(r2,r3), &N, &Z, &C, &V);',
    '__aeabi_cdrcmple': 'dflags(r2d(r2,r3), r2d(r0,r1), &N, &Z, &C, &V);',
    # integer division
    '__aeabi_idiv': 'r0 = (uint32_t)sdiv((int32_t)r0, (int32_t)r1);', '__divsi3': 'r0 = (uint32_t)sdiv((int32_t)r0, (int32_t)r1);',
    '__aeabi_uidiv': 'r0 = udiv(r0, r1);', '__udivsi3': 'r0 = udiv(r0, r1);',
    '__aeabi_idivmod': '{ int32_t a_ = (int32_t)r0, b_ = (int32_t)r1; r0 = (uint32_t)sdiv(a_, b_); r1 = (uint32_t)(a_ - (int32_t)r0 * b_); }',
    '__aeabi_uidivmod': '{ uint32_t a_ = r0, b_ = r1; r0 = udiv(a_, b_); r1 = a_ - r0 * b_; }',
    '__aeabi_lmul': '{ uint64_t q_ = r64(r0,r1) * r64(r2,r3); r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); }',
    '__muldi3': '{ uint64_t q_ = r64(r0,r1) * r64(r2,r3); r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); }',
    '__aeabi_ldivmod': '{ int64_t a_ = (int64_t)r64(r0,r1), b_ = (int64_t)r64(r2,r3), q_ = b_ ? a_ / b_ : 0, m_ = a_ - q_ * b_; r0 = (uint32_t)q_; r1 = (uint32_t)((uint64_t)q_ >> 32); r2 = (uint32_t)m_; r3 = (uint32_t)((uint64_t)m_ >> 32); }',
    '__aeabi_uldivmod': '{ uint64_t a_ = r64(r0,r1), b_ = r64(r2,r3), q_ = b_ ? a_ / b_ : 0, m_ = a_ - q_ * b_; r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); r2 = (uint32_t)m_; r3 = (uint32_t)(m_ >> 32); }',
    '__divdi3': '{ int64_t a_ = (int64_t)r64(r0,r1), b_ = (int64_t)r64(r2,r3), q_ = b_ ? a_ / b_ : 0; r0 = (uint32_t)q_; r1 = (uint32_t)((uint64_t)q_ >> 32); }',
    '__udivdi3': '{ uint64_t a_ = r64(r0,r1), b_ = r64(r2,r3), q_ = b_ ? a_ / b_ : 0; r0 = (uint32_t)q_; r1 = (uint32_t)(q_ >> 32); }',
    '__aeabi_idiv0': '', '__aeabi_ldiv0': '', '__div0': '',
}
# everything else in the ARM-mode runtime part of libgcc: never lifted
SKIP_PREFIX = ('_Unwind', '__gnu_Unwind', '__gnu_unwind', '___Unwind', '__aeabi_unwind', 'unwind_', 'restore_',
               'get_eit_entry', 'search_EIT_table', 'selfrel_offset31', 'next_unwind_byte', '__restore_core_regs',
               '__gnu_ldivmod_helper', '__gnu_uldivmod_helper', '__gnu_Unwind')

def inline_for(addr):
    for n in names.get(addr, []):
        if n in INLINE:
            return INLINE[n]
    return None

def skipped(addr):
    return any(n.startswith(SKIP_PREFIX) for n in names.get(addr, [])) or inline_for(addr) is not None

# ------------------------------------------------------------------ code generation
COND = ['Z', '!Z', 'C', '!C', 'N', '!N', 'V', '!V', '(C && !Z)', '(!C || Z)', '(N == V)', '(N != V)',
        '(!Z && N == V)', '(Z || N != V)', '1', '1']
RN = ['r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'r8', 'r9', 'r10', 'r11', 'r12', 'sp', 'lr', 'pc']

def u16(a): return struct.unpack_from('<H', data, a)[0]
def u32(a): return struct.unpack_from('<I', data, a)[0]
def fn(a): return 'F_%05x' % a
def img(a): return 'IMG(0x%x)' % a

class Unknown(Exception):
    pass

def nz(r): return 'N = %s >> 31; Z = %s == 0;' % (r, r)

def add_flags(d, a, b, carry_in='0'):
    # d = a + b + c, with full NZCV; temporaries keep it correct when d aliases a or b
    return ('{ uint32_t a_ = %s, b_ = %s; uint64_t s_ = (uint64_t)a_ + b_ + %s; %s = (uint32_t)s_; '
            'C = (uint32_t)(s_ >> 32); V = ((~(a_ ^ b_) & (a_ ^ %s)) >> 31); %s }') % (a, b, carry_in, d, d, nz(d))

def sub_flags(d, a, b, carry_in='1'):
    # d = a - b - !c  ==  a + ~b + c
    return ('{ uint32_t a_ = %s, b_ = %s; uint64_t s_ = (uint64_t)a_ + (uint32_t)~b_ + %s; %s = (uint32_t)s_; '
            'C = (uint32_t)(s_ >> 32); V = (((a_ ^ b_) & (a_ ^ %s)) >> 31); %s }') % (a, b, carry_in, d, d, nz(d))

def cmp_flags(a, b):
    return ('{ uint32_t a_ = %s, b_ = %s, d_ = a_ - b_; C = a_ >= b_; V = (((a_ ^ b_) & (a_ ^ d_)) >> 31); '
            'N = d_ >> 31; Z = d_ == 0; }') % (a, b)

class Func:
    def __init__(self, addr, size, name, thumb):
        self.addr, self.size, self.name, self.thumb = addr, size, name, thumb
        self.lines = []           # (addr, text)
        self.labels = set()
        self.computed = False     # has a computed jump inside -> every instruction gets a label
        self.addrs = []

    def emit(self, a, s):
        self.lines.append((a, s))

def veneer_target(t):
    """thumb 'bx pc; nop' + arm 'ldr ip,[pc]; add pc,ip,pc; .word off' long-branch stub -> final address"""
    if t + 16 <= len(data) and u16(t) == 0x4778:
        b = (t + 4) & ~3
        if u32(b) == 0xE59FC000 and u32(b + 4) == 0xE08CF00F:
            return (u32(b + 8) + b + 4 + 8) & 0xFFFFFFFF
    return None

def call_code(target, ret):
    """C code for a call to guest address `target` (from a bl / blx), return address `ret`."""
    v = veneer_target(target)
    if v is not None:
        return call_code(v, ret)
    if target in plt_map:
        nm = plt_map[target]
        val = slot_val.get(nm, 0)
        if val and (val & ~1) in funcs and not skipped(val & ~1):
            return 'SYNC_OUT(0x%x); %s(); SYNC_IN;' % (ret, fn(val & ~1))
        if val and inline_for(val & ~1) is not None:
            return inline_for(val & ~1)
        return 'SYNC_OUT(0x%x); H_%s(); SYNC_IN;' % (ret, nm)
    il = inline_for(target)
    if il is not None:
        return il
    if target in funcs and not skipped(target):
        return 'SYNC_OUT(0x%x); %s(); SYNC_IN;' % (ret, fn(target))
    if target in funcs:
        return 'SYNC_OUT(0x%x); H_unsupported(0x%x); SYNC_IN;' % (ret, target)
    discovered[target] += 1
    raise Unknown('call to non-function 0x%x' % target)

def lift_thumb(f):
    a, end = f.addr, f.addr + f.size
    while a < end:
        if is_data(a) or a in pool:
            a += 2; continue
        h = u16(a)
        f.addrs.append(a)
        try:
            n = lift_thumb_insn(f, a, h)
        except Unknown as e:
            f.emit(a, 'TRAP(0x%x); /* %s */' % (a, e))
            n = 2
        a += n

lit_regs = {}
def lift_thumb_insn(f, a, h):
    E = lambda s: f.emit(a, s)
    pc = a + 4
    top5 = h >> 11
    if top5 <= 2:                                       # shift by immediate
        op, imm, rm, rd = h >> 11, (h >> 6) & 31, RN[(h >> 3) & 7], RN[h & 7]
        if op == 0:
            if imm == 0: E('%s = %s; %s' % (rd, rm, nz(rd)))
            else: E('C = (%s >> %d) & 1; %s = %s << %d; %s' % (rm, 32 - imm, rd, rm, imm, nz(rd)))
        elif op == 1:
            if imm == 0: E('C = %s >> 31; %s = 0; %s' % (rm, rd, nz(rd)))
            else: E('C = (%s >> %d) & 1; %s = %s >> %d; %s' % (rm, imm - 1, rd, rm, imm, nz(rd)))
        else:
            if imm == 0: E('C = %s >> 31; %s = (uint32_t)((int32_t)%s >> 31); %s' % (rm, rd, rm, nz(rd)))
            else: E('C = (%s >> %d) & 1; %s = (uint32_t)((int32_t)%s >> %d); %s' % (rm, imm - 1, rd, rm, imm, nz(rd)))
        return 2
    if top5 == 3:                                       # add/sub register or imm3
        i, sub, rn_or_imm, rs, rd = (h >> 10) & 1, (h >> 9) & 1, (h >> 6) & 7, RN[(h >> 3) & 7], RN[h & 7]
        b = ('%du' % rn_or_imm) if i else RN[rn_or_imm]
        E(sub_flags(rd, rs, b) if sub else add_flags(rd, rs, b))
        return 2
    if top5 >> 2 == 1:                                  # mov/cmp/add/sub imm8
        op, rd, imm = (h >> 11) & 3, RN[(h >> 8) & 7], h & 255
        if op == 0: E('%s = %du; %s' % (rd, imm, nz(rd)))
        elif op == 1: E(cmp_flags(rd, '%du' % imm))
        elif op == 2: E(add_flags(rd, rd, '%du' % imm))
        else: E(sub_flags(rd, rd, '%du' % imm))
        return 2
    if h >> 10 == 0x10:                                 # ALU
        op, rs, rd = (h >> 6) & 15, RN[(h >> 3) & 7], RN[h & 7]
        if op == 0: E('%s &= %s; %s' % (rd, rs, nz(rd)))
        elif op == 1: E('%s ^= %s; %s' % (rd, rs, nz(rd)))
        elif op == 2: E('{ uint32_t s_ = %s & 255; if (s_) { if (s_ < 32) { C = (%s >> (32 - s_)) & 1; %s <<= s_; } else { C = s_ == 32 ? %s & 1 : 0; %s = 0; } } %s }' % (rs, rd, rd, rd, rd, nz(rd)))
        elif op == 3: E('{ uint32_t s_ = %s & 255; if (s_) { if (s_ < 32) { C = (%s >> (s_ - 1)) & 1; %s >>= s_; } else { C = s_ == 32 ? %s >> 31 : 0; %s = 0; } } %s }' % (rs, rd, rd, rd, rd, nz(rd)))
        elif op == 4: E('{ uint32_t s_ = %s & 255; if (s_) { if (s_ < 32) { C = ((int32_t)%s >> (s_ - 1)) & 1; %s = (uint32_t)((int32_t)%s >> s_); } else { C = %s >> 31; %s = (uint32_t)((int32_t)%s >> 31); } } %s }' % (rs, rd, rd, rd, rd, rd, rd, nz(rd)))
        elif op == 5: E(add_flags(rd, rd, rs, 'C'))
        elif op == 6: E(sub_flags(rd, rd, rs, 'C'))
        elif op == 7: E('{ uint32_t s_ = %s & 255; if (s_) { s_ &= 31; if (s_) %s = (%s >> s_) | (%s << (32 - s_)); C = %s >> 31; } %s }' % (rs, rd, rd, rd, rd, nz(rd)))
        elif op == 8: E('{ uint32_t t_ = %s & %s; %s }' % (rd, rs, nz('t_')))
        elif op == 9: E(sub_flags(rd, '0u', rs))
        elif op == 10: E(cmp_flags(rd, rs))
        elif op == 11: E('{ uint32_t t_; ' + add_flags('t_', rd, rs) + ' }')
        elif op == 12: E('%s |= %s; %s' % (rd, rs, nz(rd)))
        elif op == 13: E('%s *= %s; %s' % (rd, rs, nz(rd)))
        elif op == 14: E('%s &= ~%s; %s' % (rd, rs, nz(rd)))
        else: E('%s = ~%s; %s' % (rd, rs, nz(rd)))
        return 2
    if h >> 10 == 0x11:                                 # hi register ops / bx
        op, h1, h2 = (h >> 8) & 3, (h >> 7) & 1, (h >> 6) & 1
        rs_i, rd_i = ((h >> 3) & 7) + 8 * h2, (h & 7) + 8 * h1
        rs = ('0x%xu' % 0) if False else RN[rs_i]
        src = img(pc) if rs_i == 15 else rs
        if op == 0:
            if rd_i == 15:
                f.computed = True
                E('JUMP(%s + %s);' % (img(pc), src) if rs_i != 15 else 'TRAP(0x%x);' % a)
            else:
                E('%s += %s;' % (RN[rd_i], src))
                if rs_i == 15 and rd_i in lit_regs:
                    tgt = (lit_regs[rd_i] + pc) & 0xFFFFFFFF
                    tx_lo, tx_sz = sections['.text']
                    if (tgt & 1) and tx_lo <= tgt < tx_lo + tx_sz and (tgt & ~1) not in funcs:
                        discovered[tgt & ~1] += 1
        elif op == 1:
            E(cmp_flags(RN[rd_i] if rd_i != 15 else img(pc), src))
        elif op == 2:
            if rd_i == 15:
                f.computed = True
                E('JUMP(%s);' % src)
            else:
                E('%s = %s;' % (RN[rd_i], src))
        else:
            if h1:                                       # blx register
                E('lr = IMG(0x%x); SYNC_OUT_LR; DISPATCH(%s); SYNC_IN;' % (a + 3, src))
            elif rs_i == 14:
                E('RETURN;')
            else:
                E('BX(%s);' % src)
        return 2
    if top5 == 9:                                       # ldr pc-relative
        rd, imm = RN[(h >> 8) & 7], (h & 255) * 4
        addr = (pc & ~3) + imm
        if f.addr <= addr < f.addr + f.size: pool.update((addr, addr + 2))
        if addr in relocated or addr + 4 > len(data):
            E('%s = LD32(%s);' % (rd, img(addr)))
        else:
            E('%s = 0x%xu;' % (rd, u32(addr)))
            lit_regs[(h >> 8) & 7] = u32(addr)
        return 2
    if h >> 12 == 5:                                    # load/store register offset
        op, ro, rb, rd = (h >> 9) & 7, RN[(h >> 6) & 7], RN[(h >> 3) & 7], RN[h & 7]
        ad = '%s + %s' % (rb, ro)
        E([ 'ST32(%s, %s);', 'ST16(%s, %s);', 'ST8(%s, %s);', '%s = (uint32_t)(int32_t)(int8_t)LD8(%s);',
            '%s = LD32(%s);', '%s = LD16(%s);', '%s = LD8(%s);', '%s = (uint32_t)(int32_t)(int16_t)LD16(%s);'][op]
          % ((ad, rd) if op < 3 else (rd, ad)))
        return 2
    if h >> 13 == 3:                                    # ldr/str imm5
        b, l, off, rb, rd = (h >> 12) & 1, (h >> 11) & 1, (h >> 6) & 31, RN[(h >> 3) & 7], RN[h & 7]
        off = off if b else off * 4
        ad = '%s + %du' % (rb, off)
        if l: E('%s = %s(%s);' % (rd, 'LD8' if b else 'LD32', ad))
        else: E('%s(%s, %s);' % ('ST8' if b else 'ST32', ad, rd))
        return 2
    if h >> 12 == 8:                                    # ldrh/strh imm5
        l, off, rb, rd = (h >> 11) & 1, ((h >> 6) & 31) * 2, RN[(h >> 3) & 7], RN[h & 7]
        ad = '%s + %du' % (rb, off)
        E('%s = LD16(%s);' % (rd, ad) if l else 'ST16(%s, %s);' % (ad, rd))
        return 2
    if h >> 12 == 9:                                    # sp-relative
        l, rd, off = (h >> 11) & 1, RN[(h >> 8) & 7], (h & 255) * 4
        E('%s = LD32(sp + %du);' % (rd, off) if l else 'ST32(sp + %du, %s);' % (off, rd))
        return 2
    if h >> 12 == 10:                                   # add rd, pc/sp, imm
        sp_, rd, off = (h >> 11) & 1, RN[(h >> 8) & 7], (h & 255) * 4
        E('%s = sp + %du;' % (rd, off) if sp_ else '%s = %s;' % (rd, img((pc & ~3) + off)))
        return 2
    if h >> 8 == 0xB0:                                  # add/sub sp
        off = (h & 127) * 4
        E('sp %s= %du;' % ('-' if h & 128 else '+', off))
        return 2
    if (h >> 9) & 0x7B == 0x5A:                         # push/pop  1011 x10r
        l, r, rl = (h >> 11) & 1, (h >> 8) & 1, h & 255
        regs = [i for i in range(8) if rl >> i & 1]
        if not l:
            if r: regs.append(14)
            n = len(regs)
            s = 'sp -= %du;' % (4 * n)
            for k, i in enumerate(regs): s += ' ST32(sp + %du, %s);' % (4 * k, RN[i])
            E(s)
        else:
            s = ''
            for k, i in enumerate(regs): s += '%s = LD32(sp + %du); ' % (RN[i], 4 * k)
            if r:
                s += '{ uint32_t t_ = LD32(sp + %du); sp += %du; BX(t_); }' % (4 * len(regs), 4 * (len(regs) + 1))
            else:
                s += 'sp += %du;' % (4 * len(regs))
            E(s)
        return 2
    if h >> 12 == 12:                                   # ldmia/stmia
        l, rb_i, rl = (h >> 11) & 1, (h >> 8) & 7, h & 255
        rb = RN[rb_i]
        regs = [i for i in range(8) if rl >> i & 1]
        s = '{ uint32_t b_ = %s; ' % rb
        for k, i in enumerate(regs):
            s += ('%s = LD32(b_ + %du); ' % (RN[i], 4 * k)) if l else ('ST32(b_ + %du, %s); ' % (4 * k, RN[i]))
        if not (l and rb_i in regs):
            s += '%s = b_ + %du; ' % (rb, 4 * len(regs))
        E(s + '}')
        return 2
    if h >> 12 == 13:                                   # conditional branch / swi
        c = (h >> 8) & 15
        if c == 15: raise Unknown('swi')
        if c == 14: raise Unknown('undefined')
        off = (h & 255) - (256 if h & 128 else 0)
        t = pc + off * 2
        E('if (%s) %s' % (COND[c], branch_to(f, t)))
        return 2
    if top5 == 28:                                      # b
        off = (h & 2047) - (2048 if h & 1024 else 0)
        E(branch_to(f, pc + off * 2))
        return 2
    if top5 == 30:                                      # bl / blx prefix
        h2 = u16(a + 2)
        hi = (h & 2047) - (2048 if h & 1024 else 0)
        lo = h2 & 2047
        t = pc + (hi << 12) + (lo << 1)
        if h2 >> 11 == 31 and f.addr <= t < f.addr + f.size and t not in funcs:
            # a far branch inside a big function (bl used as a long jump)
            f.labels.add(t)
            E('lr = IMG(0x%x); goto L_%x;' % (a + 5, t))
        elif h2 >> 11 == 31:
            try:
                E(call_code(t, a + 5))
            except Unknown as e:
                E('TRAP(0x%x); /* %s */' % (a, e))
        elif h2 >> 11 == 29:
            try:
                E(call_code(t & ~3, a + 5))
            except Unknown as e:
                E('TRAP(0x%x); /* %s */' % (a, e))
        else:
            raise Unknown('bad bl pair')
        return 4
    if h >> 8 == 0xBE:
        E('TRAP(0x%x); /* bkpt */' % a)
        return 2
    raise Unknown('thumb %04x' % h)

def branch_to(f, t):
    if f.addr <= t < f.addr + f.size:
        f.labels.add(t)
        return 'goto L_%x;' % t
    # leaves the function: a tail call
    v = veneer_target(t)
    if v is not None:
        if v in plt_map:
            nm = plt_map[v]; val = slot_val.get(nm, 0)
            if val and (val & ~1) in funcs and not skipped(val & ~1): return '{ TAILCALL(%s); }' % fn(val & ~1)
            return '{ SYNC_OUT_LR; H_%s(); SYNC_IN; RETURN; }' % nm
        t = v
    if t in plt_map:
        nm = plt_map[t]; val = slot_val.get(nm, 0)
        if val and (val & ~1) in funcs and not skipped(val & ~1): return '{ TAILCALL(%s); }' % fn(val & ~1)
        return '{ SYNC_OUT_LR; H_%s(); SYNC_IN; RETURN; }' % nm
    if t in funcs:
        return '{ TAILCALL(%s); }' % (fn(t) if not skipped(t) else 'H_unsupported_%x' % t)
    discovered[t] += 1
    return 'TRAP(0x%x); /* branch out 0x%x */' % (t, t)

def lift_arm(f):
    """Only the small ARM-mode thunks that adjust `this` for multiple inheritance are lifted."""
    a = f.addr
    w = [u32(a + 4 * i) for i in range(4)]
    # ldr ip, [pc, #8]; add ip, pc, ip; sub r0, r0, #imm; bx ip ; .word off
    if w[0] == 0xE59FC008 and w[1] == 0xE08FC00C and (w[2] & 0xFFFFF000) == 0xE2400000 and w[3] == 0xE12FFF1C:
        tgt = (a + 4 + 8 + u32(a + 16)) & 0xFFFFFFFF
        imm = w[2] & 0xFFF
        rot = (imm >> 8) * 2; v = imm & 255
        v = ((v >> rot) | (v << (32 - rot))) & 0xFFFFFFFF if rot else v
        f.addrs.append(a)
        f.emit(a, 'r0 -= %du; { TAILCALL(%s); }' % (v, fn(tgt & ~1)))
        return
    f.addrs.append(a)
    f.emit(a, 'TRAP(0x%x); /* arm code */' % a)

# ------------------------------------------------------------------ main
os.makedirs(OUT, exist_ok=True)
lifted = []
for addr in sorted(funcs):
    size, name, thumb = funcs[addr]
    if skipped(addr) or size == 0:
        continue
    f = Func(addr, size, name, thumb)
    (lift_thumb if thumb else lift_arm)(f)
    lifted.append(f)

traps = sum(1 for f in lifted for a, s in f.lines if s.startswith('TRAP'))
print('functions lifted:', len(lifted), 'instructions:', sum(len(f.addrs) for f in lifted), 'traps:', traps)

hdr = ['/* generated by recomp.py from libifruit.so: do not edit */', '#include "rt.h"']
for f in lifted:
    hdr.append('void %s(void);' % fn(f.addr))
for imp in sorted(set(plt_map.values())):
    hdr.append('void H_%s(void);' % imp)
open(os.path.join(OUT, 'sh_funcs.h'), 'w').write('\n'.join(hdr) + '\n')

# split the code into several files so compilers stay fast
chunks = [[]]
lines_in = 0
for f in lifted:
    if lines_in > 6000:
        chunks.append([]); lines_in = 0
    chunks[-1].append(f); lines_in += len(f.lines) + 10
for ci, chunk in enumerate(chunks):
    out = ['/* generated by recomp.py from libifruit.so: do not edit */', '#include "sh_funcs.h"', '']
    for f in chunk:
        out.append('/* %s */' % f.name)
        out.append('void %s(void) {' % fn(f.addr))
        out.append('    ENTER;')
        if f.computed:
            out.append('    if (0) { computed: switch (jt_ - IMG(0)) {')
            for a in f.addrs:
                out.append('        case 0x%x: goto L_%x;' % (a, a))
            out.append('        default: BAD_JUMP(jt_); } }')
        for a, s in f.lines:
            if f.computed or a in f.labels:
                out.append('L_%x:' % a)
            out.append('    %s' % s)
        nxt = f.addr + f.size
        if f.thumb and nxt in funcs and not skipped(nxt) and funcs[nxt][2]:
            out.append('    FALLTHROUGH(%s);   /* continues in the next piece */' % fn(nxt))
        else:
            out.append('    RETURN;')
        have = set(a for a, _ in f.lines)
        for t in sorted(f.labels - have):          # jumps into something that was not lifted as code
            out.append('L_%x: TRAP(0x%x);' % (t, t))
        out.append('}')
        out.append('')
    open(os.path.join(OUT, 'sh_code%d.c' % ci), 'w').write('\n'.join(out) + '\n')

# function table for indirect calls (sorted by address)
tab = ['/* generated by recomp.py: guest function addresses for indirect calls */', '#include "sh_funcs.h"',
       'const FuncEnt sh_func_table[] = {']
for f in lifted:
    tab.append('    { 0x%x, %s },' % (f.addr + (1 if f.thumb else 0), fn(f.addr)))
tab.append('};')
tab.append('const int sh_func_count = %d;' % len(lifted))
# exported symbols the host calls (JNI entry points etc.)
tab.append('const SymEnt sh_symbols[] = {')
for addr in sorted(funcs):
    if skipped(addr) or funcs[addr][0] == 0: continue
    for n in names[addr]:
        tab.append('    { "%s", 0x%x },' % (n, addr + funcs[addr][2]))
tab.append('    { 0, 0 } };')
open(os.path.join(OUT, 'sh_table.c'), 'w').write('\n'.join(tab) + '\n')

# imports used (for writing host functions)
used = sorted(set(plt_map.values()))
open(os.path.join(OUT, 'imports.txt'), 'w').write('\n'.join(used) + '\n')
print('chunks:', len(chunks), 'imports:', len(used))
# call targets that are not known functions yet: candidates for the next pass
tx_lo, tx_sz = sections['.text']
with open(os.path.join(OUT, 'discovered.txt'), 'w') as fo:
    for t, c in discovered.most_common():
        if tx_lo <= t < tx_lo + tx_sz: fo.write('%x %d\n' % (t, c))
