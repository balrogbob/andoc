#!/usr/bin/env python3
"""Writes include/arm_neon.h and its table include/arm_neon.tab.

    tools/gen_arm_neon.py            writes both
    tools/gen_arm_neon.py --check    says whether they are what it would write
    tools/gen_arm_neon.py --gcc DIR  writes a header that gcc can compile, with asm
                                     statements in place of andoc's builtins, to
                                     test the instructions without andoc

The functions are those of Arm's C Language Extensions (ACLE), "Advanced SIMD
(Neon) intrinsics". A family of them is one call below: a name, the types of
elements, and the instruction, with operands from which the registers' forms
follow. tests/simd/arm64.py imports this file for the list of functions.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Turns on what takes or returns a half-precision scalar. andoc has no type for
# it yet: float16_t is a structure, so that pointers to it work.
SCALAR_F16 = False


class E:
    """An element type."""

    def __init__(self, name):
        self.name = name
        self.cls = name.rstrip('0123456789')
        self.bits = int(name[len(self.cls):])
        self.bytes = self.bits // 8
        self.ctype = {'s': 'int%d_t', 'u': 'uint%d_t', 'p': 'poly%d_t', 'f': 'float%d_t', 'bf': 'bfloat%d_t'}[self.cls] % self.bits
        self.letter = {8: 'b', 16: 'h', 32: 's', 64: 'd', 128: 'q'}[self.bits]
        self.fp = self.cls in ('f', 'bf')
        self.half = self.fp and self.bits == 16

    def to(self, cls=None, bits=None):
        return el((cls or self.cls) + str(bits or self.bits))

    wide = property(lambda self: self.to(bits=self.bits * 2))
    narrow = property(lambda self: self.to(bits=self.bits // 2))
    us = property(lambda self: 's' if self.cls == 's' else 'u')


_els = {}


def el(name):
    if name not in _els:
        _els[name] = E(name)
    return _els[name]


class Type:
    n = 1           # number of registers
    kind = None     # 'w' in a vector register, 'r' in a general one, 'i' a constant
    pointer = False


class V(Type):
    """A vector of 8 or (q) 16 bytes."""

    def __init__(self, e, q):
        self.e, self.q = e, bool(q)
        self.lanes = (128 if q else 64) // e.bits
        self.c = e.ctype.replace('_t', 'x%d_t' % self.lanes)
        self.arr = '%d%s' % (self.lanes, e.letter)
        self.kind = 'w'
        self.bytes = 16 if q else 8

    def reg(self, i):
        return '%%d%d' % i if self.lanes == 1 else '%%%d.%s' % (i, self.arr)


class S(Type):
    """A scalar, which the instruction wants in a vector register."""

    def __init__(self, e):
        self.e, self.c = e, e.ctype
        self.kind = 'w' if e.fp else 'r'
        self.bytes = e.bytes

    def reg(self, i):
        return '%%%s%d' % (self.e.letter, i)


class G(Type):
    """An integer in a general register."""

    def __init__(self, c, bits=32):
        self.c, self.bits, self.kind = c, bits, 'r'
        self.bytes = bits // 8

    def reg(self, i):
        return '%%%s%d' % ('x' if self.bits == 64 else 'w', i)


class Tup(Type):
    """uint8x16x2_t: a structure of n vectors."""

    def __init__(self, v, n):
        self.v, self.n, self.e = v, n, v.e
        self.c = v.c.replace('_t', 'x%d_t' % n)
        self.kind = 'w'
        self.bytes = v.bytes * n

    def regs(self, i, arr=None):
        return '{%s}' % ', '.join('%%%s%d.%s' % (m, i, arr or self.v.arr) for m in 'STUV'[:self.n])


class Ptr(Type):
    pointer = True

    def __init__(self, e, const):
        self.e, self.const = e, const
        self.c = ('const ' if const else '') + e.ctype + ' *'


class Imm(Type):
    """An argument that must be constant, with its range."""

    def __init__(self, lo, hi):
        self.lo, self.hi, self.c, self.kind = lo, hi, 'int', 'i'


VOID = Type()
VOID.c = 'void'


class X:
    """An operand: an expression, its type, and how the instruction names it."""

    def __init__(self, text, type, form=None):
        self.text, self.type, self.form = text, type, form

    def lane(self, i, arr=None):
        """One element of this vector: "%2.h[%3]"."""
        x = X(self.text, self.type)
        x.index, x.larr = i, arr or self.type.e.letter
        return x

    def as_(self, form):
        """This operand written in another way: '16b' or 'd'."""
        return X(self.text, self.type, form)


def imm(text):
    return X(text, Imm(0, 0))


class Fn:
    def __init__(self, name, ret, params, body, macro):
        self.name, self.ret, self.params, self.body, self.macro = name, ret, params, body, macro
        types = [ret] + [t for t, _ in params]
        self.scalar_f16 = any(isinstance(t, S) and t.e.half for t in types)


GCC = sys.argv[1:2] == ['--gcc'] and __name__ == '__main__'     # the bodies are made as this file runs
fns = {}            # name: Fn
values = set()      # types of scalars that macros take
types = []          # (name, its line in the table)
raw = []            # other lines of the table: (name, line)


def low_register(text, i):
    """The instructions with an element of 16 bits have 4 bits for its register."""
    return re.search(r'%%%d\.h\[' % i, text)


def builtin(ctype, kind, text, ops):
    """One instruction, as an expression of a C type."""
    if not GCC:
        return '__builtin_andoc_insn(%s, "%s"%s)' % (ctype, text, ''.join(', ' + o.text for o in ops))
    ins = ['"%s"(%s)' % ('x' if low_register(text, i + 1) else o.type.kind, o.text) for i, o in enumerate(ops)]
    if ops and not re.search(r'%[a-zA-Z]?1(?!\d)', text):
        return ('__extension__({ %s __r; __auto_type __t = %s; __builtin_memcpy(&__r, &__t, sizeof __t); '
                '__asm__("%s" : "+%s"(__r) : %s); __r; })'
                % (ctype, ops[0].text, text, kind, ', '.join(['"i"(0)'] + ins[1:])))
    return '__extension__({ %s __r; __asm__("%s" : "=%s"(__r) : %s); __r; })' % (ctype, text, kind, ', '.join(ins))


def load(ctype, text, mem, ops=()):
    if not GCC:
        return '__builtin_andoc_load_insn(%s, "%s", %s%s)' % (ctype, text, mem, ''.join(', ' + o.text for o in ops))
    ins = ['"%s"(%s)' % (o.type.kind, o.text) for o in ops]
    if ops:
        return ('__extension__({ %s __r = %s; __asm__("%s" : "+w"(__r) : %s); __r; })'
                % (ctype, ops[0].text, text, ', '.join(['"Q"(%s)' % mem, '"i"(0)'] + ins[1:])))
    return '__extension__({ %s __r; __asm__("%s" : "=w"(__r) : "Q"(%s)); __r; })' % (ctype, text, mem)


def store(text, mem, ops):
    if not GCC:
        return '__builtin_andoc_store_insn("%s", %s%s)' % (text, mem, ''.join(', ' + o.text for o in ops))
    ins = ['"%s"(%s)' % (o.type.kind, o.text) for o in ops]
    return '__extension__({ __asm__("%s" : "=Q"(%s) : %s); (void)0; })' % (text, mem, ', '.join(ins))


def in_vector(x):
    """An integer moved to a vector register: fmov is one instruction, and what
    it leaves above the element does not matter."""
    if isinstance(x.type, S) and not x.type.e.fp:
        big = x.type.e.bits == 64
        v = V(x.type.e, 0)
        y = X(builtin(v.c, 'w', 'fmov %%d0, %%x1' if big else 'fmov %%s0, %%w1', [x]).replace('%%', '%'), v, x.form or x.type.e.letter)
        if hasattr(x, 'index'):
            y.index, y.larr = x.index, x.larr
        return y
    return x


def insn(ret, mnemonic, *ops, tie=False, tail='', form=None):
    """An instruction with its operands in the usual order: the result, then all
    others. With tie, the first operand is also the result."""
    ops = [in_vector(o) for o in ops]
    slots, words = [], []

    def name(o, i):
        if hasattr(o, 'index'):
            return None
        if o.form:
            return '%%%s%d' % (o.form, i) if o.form.isalpha() else '%%%d.%s' % (i, o.form)
        if isinstance(o.type, Tup):
            return o.type.regs(i)
        if isinstance(o.type, Imm):
            return '%%%d' % i
        return o.type.reg(i)

    for k, o in enumerate(ops):
        slots.append(o)
        i = len(slots)
        if hasattr(o, 'index'):
            if isinstance(o.index, X):
                slots.append(o.index)
                words.append('%%%d.%s[%%%d]' % (i, o.larr, len(slots)))
            else:
                words.append('%%%d.%s[%d]' % (i, o.larr, o.index))
        elif not (tie and k == 0):
            words.append(name(o, i))
    if isinstance(ret, S) and not ret.e.fp:
        v = V(ret.e, 0)
        text = '%s %s%s' % (mnemonic, ', '.join([ret.reg(0)] + words), tail)
        return builtin(v.c, 'w', text, slots) + '[0]'
    dst = name(X('', ret, form), 0)
    return builtin(ret.c, ret.kind, '%s %s%s' % (mnemonic, ', '.join([dst] + words), tail), slots)


def fn(name, ret, params, body, macro=None):
    """Adds a function. body gets an operand for each parameter. With a constant
    among them it is a macro."""
    if macro is None:
        macro = any(isinstance(t, Imm) for t in params)
    names = ['__' + 'abcdefgh'[i] for i in range(len(params))]
    ops = []
    for t, n in zip(params, names):
        if not macro or isinstance(t, Tup):
            ops.append(X(n if not macro else '(%s)' % n, t))
        elif isinstance(t, Imm):
            ops.append(X('(%s)' % n, t))
        elif t.kind == 'r':
            # A number would be written into the instruction; it belongs in a register.
            ops.append(X('__v_%s(%s)' % (t.c, n), t))
            values.add(t.c)
        else:
            ops.append(X('(%s)(%s)' % (t.c, n), t))
    if name in fns:
        raise SystemExit('twice: ' + name)
    text = body(*ops)
    fns[name] = Fn(name, ret, list(zip(params, names)), text, macro)


#
# The table's helpers: types and memory
#

I8 = 's8 u8'
I3 = 's8 s16 s32 u8 u16 u32'
I4 = 's8 s16 s32 s64 u8 u16 u32 u64'
SG = 's8 s16 s32 s64'
UN = 'u8 u16 u32 u64'
P3 = 'p8 p16 p64'
F2 = 'f32 f64'
F3 = 'f16 f32 f64'
ALL = I4 + ' ' + P3 + ' ' + F3 + ' bf16'
W3 = 's16 s32 s64 u16 u32 u64'      # the wide types


def each(names, q=(0, 1)):
    for k in q:
        for n in names.split():
            yield el(n), k, V(el(n), k), 'q' if k else ''


for _n in ALL.split():
    for _q in 0, 1:
        _v = V(el(_n), _q)
        types.append((_v.c, _v))
        for _k in 2, 3, 4:
            _t = Tup(_v, _k)
            types.append((_t.c, _t))

UNALIGNED = {}


def at(t, p, const=False):
    """The object of type t at a pointer. A program may read any memory
    in this way, aligned for its elements."""
    name = '__m_' + t.c
    UNALIGNED[name] = t
    return '*(%s%s *)%s' % ('const ' if const else '', name, p)


def elems(e, n, p, const=False):
    """n elements in memory as one object."""
    if n == 1:
        return at(S(e), p, const)
    name = '__m_%s_%d' % (e.ctype, n)
    UNALIGNED[name] = (e, n)
    return '*(%s%s *)%s' % ('const ' if const else '', name, p)


def sign(e, s, u=None, f=None):
    """The mnemonic for an element: "~add" is sadd or uadd."""
    if e.fp:
        return f
    return s.replace('~', e.us)


def cast(t, text):
    return '(%s)(%s)' % (t.c, text)


def unsigned(v):
    return V(v.e.to('u'), v.q)


def gnu(op):
    """An operator of GNU C on two vectors. Those of polynomials go by unsigned."""
    def body(a, b):
        t = a.type
        if t.e.cls == 'p':
            u = unsigned(t).c
            return '(%s)((%s)%s %s (%s)%s)' % (t.c, u, a.text, op, u, b.text)
        return '%s %s %s' % (a.text, op, b.text)
    return body


#
# Arithmetic
#

def simple(name, mnemonic, names, q=(0, 1), nargs=2, scalars='', ret=None, second=None, fp=None, tie=False):
    """name[q]_type: an instruction whose operands all have the type of the result.
    ret and second change the type of the result and the last operand."""
    for e, k, v, sq in each(names, q):
        r = ret(e) if ret else e
        s = second(e) if second else e
        ps = [v] * (nargs - 1) + [V(s, k)] if nargs > 1 or second else [v]
        fn('%s%s_%s' % (name, sq, e.name), V(r, k), ps,
           lambda *a: insn(V(r, k), sign(e, mnemonic, f=fp), *a, tie=tie))
    for n in scalars.split():
        e = el(n)
        r = ret(e) if ret else e
        s = second(e) if second else e
        ps = [S(e)] * (nargs - 1) + [S(s)] if nargs > 1 or second else [S(e)]
        fn('%s%s_%s' % (name, e.letter, e.name), S(r), ps,
           lambda *a: insn(S(r), sign(e, mnemonic, f=fp), *a, tie=tie))


def to_u(e):
    return e.to('u')


def to_s(e):
    return e.to('s')


for op, name, names in ('+', 'vadd', I4 + ' f32 f64'), ('-', 'vsub', I4 + ' f32 f64'), ('*', 'vmul', I3 + ' f32 f64'), \
        ('/', 'vdiv', F2), ('&', 'vand', I4), ('|', 'vorr', I4), ('^', 'veor', I4), ('^', 'vadd', P3):
    for e, k, v, sq in each(names):
        fn('%s%s_%s' % (name, sq, e.name), v, [v, v], gnu(op))
for name, m in ('vadd', 'fadd'), ('vsub', 'fsub'), ('vmul', 'fmul'), ('vdiv', 'fdiv'):
    simple(name, '', 'f16', fp=m, scalars='f16')
P128 = G('poly128_t', 128)
fn('vaddq_p128', P128, [P128, P128], lambda a, b: '%s ^ %s' % (a.text, b.text))
for c in 's64', 'u64':
    e = el(c)
    for name, op in ('vaddd', '+'), ('vsubd', '-'):
        fn('%s_%s' % (name, c), S(e), [S(e), S(e)],
           lambda a, b: '(%s)((uint64_t)%s %s (uint64_t)%s)' % (e.ctype, a.text, op, b.text))
simple('vmul', 'pmul', 'p8')
for name, m in ('vbic', 'bic'), ('vorn', 'orn'):
    for e, k, v, sq in each(I4):
        b = '16b' if k else '8b'
        fn('%s%s_%s' % (name, sq, e.name), v, [v, v], lambda x, y: insn(v, m, x.as_(b), y.as_(b), form=b))
for e, k, v, sq in each(I3 + ' p8'):
    fn('vmvn%s_%s' % (sq, e.name), v, [v], lambda a: '~' + a.text if e.cls != 'p' else '(%s)~(%s)%s' % (v.c, unsigned(v).c, a.text))
for e, k, v, sq in each(SG + ' f32 f64'):
    fn('vneg%s_%s' % (sq, e.name), v, [v], lambda a: '-' + a.text)
simple('vneg', '', 'f16', nargs=1, fp='fneg', scalars='f16')
fn('vnegd_s64', S(el('s64')), [S(el('s64'))], lambda a: '(int64_t)(0 - (uint64_t)%s)' % a.text)
simple('vabs', 'abs', SG + ' f16 f32 f64', nargs=1, fp='fabs', scalars='s64 f16')

for name, m in ('vhadd', '~hadd'), ('vrhadd', '~rhadd'), ('vhsub', '~hsub'):
    simple(name, m, I3)
for name, m in ('vqadd', '~qadd'), ('vqsub', '~qsub'):
    simple(name, m, I4, scalars=I4)
simple('vuqadd', 'suqadd', SG, scalars=SG, second=to_u, tie=True)
simple('vsqadd', 'usqadd', UN, scalars=UN, second=to_s, tie=True)
for name, m in ('vqabs', 'sqabs'), ('vqneg', 'sqneg'):
    simple(name, m, SG, scalars=SG, nargs=1)
simple('vabd', '~abd', I3 + ' f16 f32 f64', fp='fabd', scalars='f16 f32 f64')
simple('vmax', '~max', I3 + ' f16 f32 f64', fp='fmax', scalars='f16')
simple('vmin', '~min', I3 + ' f16 f32 f64', fp='fmin', scalars='f16')
simple('vmaxnm', '', F3, fp='fmaxnm', scalars='f16')
simple('vminnm', '', F3, fp='fminnm', scalars='f16')
simple('vmulx', '', F3, fp='fmulx', scalars=F3)
simple('vrecps', '', F3, fp='frecps', scalars=F3)
simple('vrsqrts', '', F3, fp='frsqrts', scalars=F3)
simple('vrecpe', 'urecpe', 'u32 ' + F3, fp='frecpe', scalars=F3, nargs=1)
simple('vrsqrte', 'ursqrte', 'u32 ' + F3, fp='frsqrte', scalars=F3, nargs=1)
simple('vrecpx', '', '', fp='frecpx', scalars=F3, nargs=1)
simple('vsqrt', '', F3, fp='fsqrt', scalars='f16', nargs=1)
simple('vcls', 'cls', I3, nargs=1, ret=to_s)
simple('vclz', 'clz', I3, nargs=1)
simple('vcnt', 'cnt', 's8 u8 p8', nargs=1)
simple('vrbit', 'rbit', 's8 u8 p8', nargs=1)
simple('vqdmulh', 'sqdmulh', 's16 s32', scalars='s16 s32')
simple('vqrdmulh', 'sqrdmulh', 's16 s32', scalars='s16 s32')
for r, m, sc in ('', 'z', 'f16'), ('n', 'n', 'f16 f32'), ('m', 'm', 'f16'), ('p', 'p', 'f16'), ('a', 'a', 'f16'), ('i', 'i', 'f16'), ('x', 'x', 'f16'):
    simple('vrnd' + r, '', F3, nargs=1, fp='frint' + m, scalars=sc)
for r in '32z', '64z', '32x', '64x':
    simple('vrnd' + r, '', F2, nargs=1, fp='frint' + r)

# The wide and narrow forms. The "high" ones take the upper halves.
for e, _, v, _ in each(I3, (0,)):
    w, q, u = V(e.wide, 1), V(e, 1), e.name
    for name, m in ('vaddl', '~addl'), ('vsubl', '~subl'), ('vabdl', '~abdl'), ('vmull', '~mull'):
        fn('%s_%s' % (name, u), w, [v, v], lambda a, b: insn(w, sign(e, m), a, b))
        fn('%s_high_%s' % (name, u), w, [q, q], lambda a, b: insn(w, sign(e, m) + '2', a, b))
    for name, m in ('vaddw', '~addw'), ('vsubw', '~subw'):
        fn('%s_%s' % (name, u), w, [w, v], lambda a, b: insn(w, sign(e, m), a, b))
        fn('%s_high_%s' % (name, u), w, [w, q], lambda a, b: insn(w, sign(e, m) + '2', a, b))
    for name, m in ('vmlal', '~mlal'), ('vmlsl', '~mlsl'), ('vabal', '~abal'):
        fn('%s_%s' % (name, u), w, [w, v, v], lambda r, a, b: insn(w, sign(e, m), r, a, b, tie=True))
        fn('%s_high_%s' % (name, u), w, [w, q, q], lambda r, a, b: insn(w, sign(e, m) + '2', r, a, b, tie=True))
    fn('vmovl_' + u, w, [v], lambda a: insn(w, sign(e, '~xtl'), a))
    fn('vmovl_high_' + u, w, [q], lambda a: insn(w, sign(e, '~xtl') + '2', a))
for e, _, w, _ in each(W3, (1,)):
    n, q, u = V(e.narrow, 0), V(e.narrow, 1), e.name
    for name, m in ('vaddhn', 'addhn'), ('vraddhn', 'raddhn'), ('vsubhn', 'subhn'), ('vrsubhn', 'rsubhn'):
        fn('%s_%s' % (name, u), n, [w, w], lambda a, b: insn(n, m, a, b))
        fn('%s_high_%s' % (name, u), q, [n, w, w], lambda r, a, b: insn(q, m + '2', r, a, b, tie=True))
    for name, m in ('vmovn', 'xtn'), ('vqmovn', '~qxtn'):
        fn('%s_%s' % (name, u), n, [w], lambda a: insn(n, sign(e, m), a))
        fn('%s_high_%s' % (name, u), q, [n, w], lambda r, a: insn(q, sign(e, m) + '2', r, a, tie=True))
    fn('vqmovn%s_%s' % (e.letter, u), S(e.narrow), [S(e)], lambda a: insn(S(e.narrow), sign(e, '~qxtn'), a))
    if e.cls == 's':
        t, tq = V(e.narrow.to('u'), 0), V(e.narrow.to('u'), 1)
        fn('vqmovun_' + u, t, [w], lambda a: insn(t, 'sqxtun', a))
        fn('vqmovun_high_' + u, tq, [t, w], lambda r, a: insn(tq, 'sqxtun2', r, a, tie=True))
        fn('vqmovun%s_%s' % (e.letter, u), S(t.e), [S(e)], lambda a: insn(S(t.e), 'sqxtun', a))
w = V(el('p16'), 1)
fn('vmull_p8', w, [V(el('p8'), 0)] * 2, lambda a, b: insn(w, 'pmull', a, b))
fn('vmull_high_p8', w, [V(el('p8'), 1)] * 2, lambda a, b: insn(w, 'pmull2', a, b))
B16 = V(el('u8'), 1)
fn('vmull_p64', P128, [S(el('p64'))] * 2,
   lambda a, b: '(poly128_t)' + insn(B16, 'pmull', a.as_('1d'), b.as_('1d'), form='1q'))
fn('vmull_high_p64', P128, [V(el('p64'), 1)] * 2,
   lambda a, b: '(poly128_t)' + insn(B16, 'pmull2', a, b, form='1q'))

# Multiply and add. Those of floats called vmla round twice.
for e, k, v, sq in each(I3):
    for name, m in ('vmla', 'mla'), ('vmls', 'mls'), ('vaba', '~aba'):
        fn('%s%s_%s' % (name, sq, e.name), v, [v] * 3, lambda r, a, b: insn(v, sign(e, m), r, a, b, tie=True))
for e, k, v, sq in each(F2):
    for name, op in ('vmla', '+'), ('vmls', '-'):
        fn('%s%s_%s' % (name, sq, e.name), v, [v] * 3, lambda r, a, b: '%s %s %s * %s' % (r.text, op, a.text, b.text))


def fused(m, v, r, a, b):
    if isinstance(v, S) or v.lanes == 1:
        return insn(v, 'fmadd' if m == 'fmla' else 'fmsub', a, b, r)
    return insn(v, m, r, a, b, tie=True)


for name, m in ('vfma', 'fmla'), ('vfms', 'fmls'):
    for e, k, v, sq in each(F3):
        fn('%s%s_%s' % (name, sq, e.name), v, [v] * 3, lambda r, a, b: fused(m, v, r, a, b))
    h = S(el('f16'))
    fn(name + 'h_f16', h, [h] * 3, lambda r, a, b: fused(m, h, r, a, b))


def lanes_of(e, q):
    return Imm(0, V(e, q).lanes - 1)


def by_element(name, names, body, q=(0, 1), scalars='', acc=False, n=True, wide=False, high=False, lane=True):
    """The forms of an instruction with one element of a vector (_lane, _laneq) or a
    scalar (_n) as its last operand. body(result, operands..., element) makes the
    expression; acc adds a first operand of the result's type."""
    for e, k, v, sq in each(names, q):
        r = V(e.wide, 1) if wide else v
        hi = '_high' if high else ''
        first = [r, v] if acc else [v]
        if n:
            fn('%s%s%s_n_%s' % (name, sq, hi, e.name), r, first + [S(e)], lambda *a: body(r, *a[:-1], a[-1].lane(0)))
        if lane:
            for lq in 0, 1:
                fn('%s%s%s_lane%s_%s' % (name, sq, hi, 'q' * lq, e.name), r, first + [V(e, lq), lanes_of(e, lq)],
                   lambda *a: body(r, *a[:-2], a[-2].lane(a[-1])))
    for s in scalars.split():
        e = el(s)
        r = S(e.wide if wide else e)
        first = [r, S(e)] if acc else [S(e)]
        for lq in 0, 1:
            fn('%s%s_lane%s_%s' % (name, e.letter, 'q' * lq, s), r, first + [V(e, lq), lanes_of(e, lq)],
               lambda *a: body(r, *a[:-2], a[-2].lane(a[-1])))


def ins2(m, fp=None):
    return lambda r, a, b: insn(r, sign(a.type.e, m, f=fp), a, b)


def ins3(m):
    return lambda r, d, a, b: insn(r, sign(a.type.e, m, f=m), d, a, b, tie=True)


HS = 's16 s32 u16 u32'
by_element('vmul', HS + ' ' + F3, ins2('mul', 'fmul'), scalars=F3)
by_element('vmulx', F3, ins2('', 'fmulx'), scalars=F3, n=False)
by_element('vmulx', 'f16', ins2('', 'fmulx'), lane=False)
by_element('vmla', HS, ins3('mla'), acc=True)
by_element('vmls', HS, ins3('mls'), acc=True)
by_element('vmla', 'f32', lambda r, d, a, b: '%s + %s' % (d.text, insn(r, 'fmul', a, b)), acc=True)
by_element('vmls', 'f32', lambda r, d, a, b: '%s - %s' % (d.text, insn(r, 'fmul', a, b)), acc=True)
by_element('vfma', F3, ins3('fmla'), scalars=F3, acc=True)
by_element('vfms', F3, ins3('fmls'), scalars=F3, acc=True)
by_element('vqdmulh', 's16 s32', ins2('sqdmulh'), scalars='s16 s32')
by_element('vqrdmulh', 's16 s32', ins2('sqrdmulh'), scalars='s16 s32')
for name, m, acc, ts, sc in ('vmull', '~mull', 0, HS, ''), ('vmlal', '~mlal', 1, HS, ''), ('vmlsl', '~mlsl', 1, HS, ''), \
        ('vqdmull', 'sqdmull', 0, 's16 s32', 's16 s32'), ('vqdmlal', 'sqdmlal', 1, 's16 s32', 's16 s32'), \
        ('vqdmlsl', 'sqdmlsl', 1, 's16 s32', 's16 s32'):
    i = ins3 if acc else ins2
    by_element(name, ts, i(m), q=(0,), acc=acc, wide=True, scalars=sc)
    # The upper half: the operands are whole registers, without a "q" in the name.
    for e, _, v, _ in each(ts, (1,)):
        r = V(e.wide, 1)
        first = [r, v] if acc else [v]
        fn('%s_high_n_%s' % (name, e.name), r, first + [S(e)], lambda *a: i(m + '2')(r, *a[:-1], a[-1].lane(0)))
        for lq in 0, 1:
            fn('%s_high_lane%s_%s' % (name, 'q' * lq, e.name), r, first + [V(e, lq), lanes_of(e, lq)],
               lambda *a: i(m + '2')(r, *a[:-2], a[-2].lane(a[-1])))
    if sc:
        for e, _, v, _ in each(ts, (0,)):
            r, q = V(e.wide, 1), V(e, 1)
            first = [r] if acc else []
            fn('%s_%s' % (name, e.name), r, first + [v, v], lambda *a: i(m)(r, *a))
            fn('%s_high_%s' % (name, e.name), r, first + [q, q], lambda *a: i(m + '2')(r, *a))
            fn('%s%s_%s' % (name, e.letter, e.name), S(e.wide), ([S(e.wide)] if acc else []) + [S(e)] * 2,
               lambda *a: i(m)(S(e.wide), *a))
for name, m in ('vqrdmlah', 'sqrdmlah'), ('vqrdmlsh', 'sqrdmlsh'):
    simple(name, m, 's16 s32', nargs=3, tie=True, scalars='s16 s32')
    by_element(name, 's16 s32', ins3(m), acc=True, n=False, scalars='s16 s32')

#
# Comparisons
#

for e, k, v, sq in each(I4 + ' f32 f64 p8 p64'):
    u = unsigned(v)
    for name, op in ('vceq', '=='), ('vcge', '>='), ('vcgt', '>'), ('vcle', '<='), ('vclt', '<'):
        if e.cls == 'p' and op != '==':
            continue
        fn('%s%s_%s' % (name, sq, e.name), u, [v, v],
           lambda a, b: '(%s)(%s)' % (u.c, gnu(op)(a, b) if e.cls != 'p' else '(%s)%s == (%s)%s' % (u.c, a.text, u.c, b.text)))
for e, k, v, sq in each(I4 + ' f16 f32 f64 p8 p64'):
    u = unsigned(v)
    for c in 'eq', 'ge', 'gt', 'le', 'lt':
        if c == 'eq' or e.cls in ('s', 'f'):
            fn('vc%sz%s_%s' % (c, sq, e.name), u, [v],
               lambda a: insn(u, ('fcm' if e.fp else 'cm') + c, a, tail=', #0.0' if e.fp else ', #0'))
for s in 's64', 'u64', 'f64', 'f32', 'f16':
    e = el(s)
    u = S(e.to('u'))
    for c, op in ('eq', '=='), ('ge', '>='), ('gt', '>'), ('le', '<='), ('lt', '<'):
        fn('vc%s%s_%s' % (c, e.letter, s), u, [S(e), S(e)], lambda a, b: '(%s)-(%s %s %s)' % (u.c, a.text, op, b.text))
        if c == 'eq' or s != 'u64':
            fn('vc%sz%s_%s' % (c, e.letter, s), u, [S(e)], lambda a: '(%s)-(%s %s 0)' % (u.c, a.text, op))
simple('vceq', '', 'f16', fp='fcmeq', ret=to_u)
simple('vcge', '', 'f16', fp='fcmge', ret=to_u)
simple('vcgt', '', 'f16', fp='fcmgt', ret=to_u)
simple('vcage', '', F3, fp='facge', ret=to_u, scalars=F3)
simple('vcagt', '', F3, fp='facgt', ret=to_u, scalars=F3)
for name, m, ts, sc in ('vcle', 'fcmge', 'f16', ''), ('vclt', 'fcmgt', 'f16', ''), ('vcale', 'facge', F3, F3), ('vcalt', 'facgt', F3, F3):
    for e, k, v, sq in each(ts):
        u = unsigned(v)
        fn('%s%s_%s' % (name, sq, e.name), u, [v, v], lambda a, b: insn(u, m, b, a))
    for s in sc.split():
        e = el(s)
        fn('%s%s_%s' % (name, e.letter, s), S(e.to('u')), [S(e), S(e)], lambda a, b: insn(S(e.to('u')), m, b, a))
simple('vtst', 'cmtst', I4 + ' ' + P3, ret=to_u)
for s in 's64', 'u64':
    fn('vtstd_' + s, S(el('u64')), [S(el(s))] * 2, lambda a, b: '-(uint64_t)((%s & %s) != 0)' % (a.text, b.text))
for e, k, v, sq in each(ALL):
    b = '16b' if k else '8b'
    fn('vbsl%s_%s' % (sq, e.name), v, [V(e.to('u'), k), v, v],
       lambda m, x, y: insn(v, 'bsl', m, x.as_(b), y.as_(b), tie=True, form=b))
del fns['vbsl_bf16'], fns['vbslq_bf16']

#
# Shifts
#

for name, m, sc in ('vshl', '~shl', 's64 u64'), ('vrshl', '~rshl', 's64 u64'), ('vqshl', '~qshl', I4), ('vqrshl', '~qrshl', I4):
    simple(name, m, I4, second=to_s, scalars=sc)


def shift(name, m, names, left, scalars='', acc=False, ret=None):
    for t in [V(e, k) for e, k, _, _ in each(names)] + [S(el(s)) for s in scalars.split()]:
        e = t.e
        r = t if not ret else V(ret(e), t.q) if isinstance(t, V) else S(ret(e))
        mid = e.letter if isinstance(t, S) else 'q' if t.q else ''
        n = Imm(0, e.bits - 1) if left else Imm(1, e.bits)
        fn('%s%s_n_%s' % (name, mid, e.name), r, ([t] if acc else []) + [t, n],
           lambda *a: insn(r, sign(e, m), *a, tie=acc))


shift('vshl', 'shl', I4, True)
shift('vshr', '~shr', I4, False)
fn('vshld_n_s64', S(el('s64')), [S(el('s64')), Imm(0, 63)], lambda a, n: '(int64_t)((uint64_t)%s << %s)' % (a.text, n.text))
fn('vshld_n_u64', S(el('u64')), [S(el('u64')), Imm(0, 63)], lambda a, n: '(%s << %s)' % (a.text, n.text))
fn('vshrd_n_s64', S(el('s64')), [S(el('s64')), Imm(1, 64)], lambda a, n: '(%s >> (%s - %s / 64))' % (a.text, n.text, n.text))
fn('vshrd_n_u64', S(el('u64')), [S(el('u64')), Imm(1, 64)],
   lambda a, n: '((%s >> 1) >> (%s - 1))' % (a.text, n.text))
shift('vrshr', '~rshr', I4, False, 's64 u64')
shift('vsra', '~sra', I4, False, 's64 u64', acc=True)
shift('vrsra', '~rsra', I4, False, 's64 u64', acc=True)
shift('vqshl', '~qshl', I4, True, I4)
shift('vqshlu', 'sqshlu', SG, True, SG, ret=to_u)
shift('vsri', 'sri', I4 + ' ' + P3, False, 's64 u64', acc=True)
shift('vsli', 'sli', I4 + ' ' + P3, True, 's64 u64', acc=True)
for e, _, w, _ in each(W3, (1,)):
    for name, m, sc in ('vshrn', 'shrn', 0), ('vrshrn', 'rshrn', 0), ('vqshrn', '~qshrn', 1), ('vqrshrn', '~qrshrn', 1), \
            ('vqshrun', 'sqshrun', 1), ('vqrshrun', 'sqrshrun', 1):
        t = e.narrow
        if 'un' in m:
            if e.cls != 's':
                continue
            t = t.to('u')
        n, q, i = V(t, 0), V(t, 1), Imm(1, t.bits)
        fn('%s_n_%s' % (name, e.name), n, [w, i], lambda a, c: insn(n, sign(e, m), a, c))
        fn('%s_high_n_%s' % (name, e.name), q, [n, w, i], lambda r, a, c: insn(q, sign(e, m) + '2', r, a, c, tie=True))
        if sc:
            fn('%s%s_n_%s' % (name, e.letter, e.name), S(t), [S(e), i], lambda a, c: insn(S(t), sign(e, m), a, c))
# A shift by the whole width is an instruction of its own.
for e, _, v, _ in each(I3, (0,)):
    w = V(e.wide, 1)
    for hi, t, two in ('', v, ''), ('_high', V(e, 1), '2'):
        fn('vshll%s_n_%s' % (hi, e.name), w, [t, Imm(0, e.bits)],
           lambda a, n: '(%s == %d ? %s : %s)' % (n.text, e.bits, insn(w, 'shll' + two, a, tail=', #%d' % e.bits),
                                                 insn(w, sign(e, '~shll') + two, a, imm('%s %% %d' % (n.text, e.bits)))))

#
# Conversions
#

def cvt(name, m, r, a, n=None):
    fn(name, r, [a] + ([n] if n else []), lambda *x: insn(r, m, *x))


for b in 16, 32, 64:
    f = el('f%d' % b)
    for k in 0, 1:
        sq = 'q' * k
        for c in 's', 'u':
            i = f.to(c)
            n = Imm(1, b)
            cvt('vcvt%s_%s_%s' % (sq, f.name, i.name), c + 'cvtf', V(f, k), V(i, k))
            cvt('vcvt%s_n_%s_%s' % (sq, f.name, i.name), c + 'cvtf', V(f, k), V(i, k), n)
            cvt('vcvt%s_n_%s_%s' % (sq, i.name, f.name), 'fcvtz' + c, V(i, k), V(f, k), n)
            for r in '', 'n', 'm', 'p', 'a':
                cvt('vcvt%s%s_%s_%s' % (r, sq, i.name, f.name), 'fcvt%s%s' % (r or 'z', c), V(i, k), V(f, k))
    for ib in 16, 32, 64:
        for c in 's', 'u':
            i = el('%s%d' % (c, ib))
            # A 16 bit result saturates only in a vector register.
            t = S(i) if ib == 16 else G(i.ctype, ib)
            if ib == 16 and b != 16:
                continue
            for r in '', 'n', 'm', 'p', 'a':
                cvt('vcvt%s%s_%s_%s' % (r, f.letter, i.name, f.name), 'fcvt%s%s' % (r or 'z', c), t, S(f))
            if ib != b and b != 16:
                continue
            n = Imm(1, b)
            cvt('vcvt%s_%s_%s' % (f.letter, f.name, i.name), c + 'cvtf', S(f), t)
            cvt('vcvt%s_n_%s_%s' % (f.letter, f.name, i.name), c + 'cvtf', S(f), t, n)
            cvt('vcvt%s_n_%s_%s' % (f.letter, i.name, f.name), 'fcvtz' + c, t, S(f), n)
for lo, hi in ('f16', 'f32'), ('f32', 'f64'):
    n, q, w = V(el(lo), 0), V(el(lo), 1), V(el(hi), 1)
    cvt('vcvt_%s_%s' % (lo, hi), 'fcvtn', n, w)
    cvt('vcvt_%s_%s' % (hi, lo), 'fcvtl', w, n)
    cvt('vcvt_high_%s_%s' % (hi, lo), 'fcvtl2', w, q)
    fn('vcvt_high_%s_%s' % (lo, hi), q, [n, w], lambda r, a: insn(q, 'fcvtn2', r, a, tie=True))
f32, f64 = el('f32'), el('f64')
cvt('vcvtx_f32_f64', 'fcvtxn', V(f32, 0), V(f64, 1))
cvt('vcvtxd_f32_f64', 'fcvtxn', S(f32), S(f64))
fn('vcvtx_high_f32_f64', V(f32, 1), [V(f32, 0), V(f64, 1)], lambda r, a: insn(V(f32, 1), 'fcvtxn2', r, a, tie=True))

#
# Whole vectors: pairs, sums, permutations
#

for name, m, f in ('vpadd', 'addp', 'faddp'), ('vpmax', '~maxp', 'fmaxp'), ('vpmin', '~minp', 'fminp'):
    simple(name, m, I3 + ' f16 f32', q=(0,), fp=f)
    simple(name, m, (I4 if m == 'addp' else I3) + ' ' + F3, q=(1,), fp=f)
for name, f in ('vpmaxnm', 'fmaxnmp'), ('vpminnm', 'fminnmp'):
    simple(name, '', 'f16 f32', q=(0,), fp=f)
    simple(name, '', F3, q=(1,), fp=f)
for e, k, v, sq in each(I3):
    w = V(e.wide, k)
    form = '1d' if w.lanes == 1 else None
    fn('vpaddl%s_%s' % (sq, e.name), w, [v], lambda a: insn(w, sign(e, '~addlp'), a, form=form))
    fn('vpadal%s_%s' % (sq, e.name), w, [w, v], lambda r, a: insn(w, sign(e, '~adalp'), r, a, tie=True, form=form))
for s in 's64', 'u64', 'f64':
    fn('vpaddd_' + s, S(el(s)), [V(el(s), 1)], lambda a: insn(S(el(s)), 'faddp' if s == 'f64' else 'addp', a))
fn('vpadds_f32', S(f32), [V(f32, 0)], lambda a: insn(S(f32), 'faddp', a))
for name, m in ('vpmax', 'fmaxp'), ('vpmin', 'fminp'), ('vpmaxnm', 'fmaxnmp'), ('vpminnm', 'fminnmp'):
    fn(name + 's_f32', S(f32), [V(f32, 0)], lambda a: insn(S(f32), m, a))
    fn(name + 'qd_f64', S(f64), [V(f64, 1)], lambda a: insn(S(f64), m, a))


def across(v, m, pair, a):
    """A sum or an extreme of all elements. There is no such instruction
    for two of them; the pairwise one does it."""
    e = v.e
    if v.lanes > 2:
        return insn(S(e), m, a)
    if e.bits == 64 or e.fp:
        return insn(S(e), pair, a)
    return builtin(v.c, 'w', '%s %%0.2s, %%1.2s, %%1.2s' % pair, [a]) + '[0]'


for e, k, v, sq in each(I4 + ' f16 f32 f64'):
    if v.lanes == 1:
        continue
    if e.bits < 64 or e.fp:
        for name, m in ('max', '~max'), ('min', '~min'):
            fm = 'f' + name
            fn('v%sv%s_%s' % (name, sq, e.name), S(e), [v], lambda a: across(v, sign(e, m + 'v', f=fm + 'v'), sign(e, m + 'p', f=fm + 'p'), a))
            if e.fp:
                fn('v%snmv%s_%s' % (name, sq, e.name), S(e), [v], lambda a: across(v, fm + 'nmv', fm + 'nmp', a))
    if not e.half:
        if e.fp and v.lanes == 4:
            fn('vaddvq_f32', S(e), [v], lambda a: insn(S(e), 'faddp', X(builtin(v.c, 'w', 'faddp %0.4s, %1.4s, %1.4s', [a]), V(e, 0))))
        else:
            fn('vaddv%s_%s' % (sq, e.name), S(e), [v], lambda a: across(v, 'addv', 'faddp' if e.fp else 'addp', a))
    if e.bits < 64 and not e.fp:
        w = S(e.wide)
        if v.lanes == 2:
            fn('vaddlv_' + e.name, w, [v], lambda a: builtin(V(w.e, 0).c, 'w', sign(e, '~addlp %0.1d, %1.2s'), [a]) + '[0]')
        else:
            fn('vaddlv%s_%s' % (sq, e.name), w, [v], lambda a: insn(w, sign(e, '~addlv'), a))

# A vector of one element has nothing to permute.
PERM = [n for n in ALL.split() if n != 'bf16']
for e, k, v, sq in each(' '.join(PERM)):
    if v.lanes > 1:
        for name in 'zip', 'uzp', 'trn':
            for i in '1', '2':
                fn('v%s%s%s_%s' % (name, i, sq, e.name), v, [v, v], lambda a, b: insn(v, name + i, a, b))
            if e.bits < 64:
                t = Tup(v, 2)
                fn('v%s%s_%s' % (name, sq, e.name), t, [v, v],
                   lambda a, b: '(%s){{%s, %s}}' % (t.c, insn(v, name + '1', a, b), insn(v, name + '2', a, b)))
    b = '16b' if k else '8b'
    fn('vext%s_%s' % (sq, e.name), v, [v, v, Imm(0, v.lanes - 1)],
       lambda x, y, n: insn(v, 'ext', x.as_(b), y.as_(b), imm(n.text + (' * %d' % e.bytes if e.bytes > 1 else '')), form=b))
for w, ts in (64, 's8 s16 s32 u8 u16 u32 f16 f32 p8 p16'), (32, 's8 s16 u8 u16 p8 p16'), (16, 's8 u8 p8'):
    simple('vrev%d' % w, 'rev%d' % w, ts, nargs=1, fp='rev%d' % w)

#
# Elements
#

for e, k, v, sq in each(ALL):
    b = '16b' if k else '8b'
    u = e.name
    fn('vdup%s_n_%s' % (sq, u), v, [S(e)], lambda a: '(%s){%s}' % (v.c, ', '.join([a.text] * v.lanes)))
    if e.name != 'bf16':
        fn('vmov%s_n_%s' % (sq, u), v, [S(e)], lambda a: '(%s){%s}' % (v.c, ', '.join([a.text] * v.lanes)))
    at_lane = Imm(0, v.lanes - 1)
    fn('vget%s_lane_%s' % (sq, u), S(e), [v, at_lane], lambda a, n: '(%s)[%s]' % (a.text, n.text))
    if e.fp:
        fn('vset%s_lane_%s' % (sq, u), v, [S(e), v, at_lane],
           lambda x, a, n: builtin(v.c, 'w', 'mov %%0.%s[%%3], %%2.%s[0]' % (e.letter, e.letter), [a, x, n]))
    else:
        fn('vset%s_lane_%s' % (sq, u), v, [S(e), v, at_lane],
           lambda x, a, n: builtin(v.c, 'w', 'mov %%0.%s[%%3], %%%s2' % (e.letter, 'x' if e.bits == 64 else 'w'), [a, x, n]))
    for lq in 0, 1:
        w = V(e, lq)
        n = lanes_of(e, lq)
        fn('vdup%s_lane%s_%s' % (sq, 'q' * lq, u), v, [w, n], lambda a, i: insn(v, 'dup', a.lane(i)))
        fn('vcopy%s_lane%s_%s' % (sq, 'q' * lq, u), v, [v, at_lane, w, n],
           lambda a, i, x, j: builtin(v.c, 'w', 'mov %%0.%s[%%2], %%3.%s[%%4]' % (e.letter, e.letter), [a, i, x, j]))
        if not k:
            fn('vdup%s_lane%s_%s' % (e.letter, 'q' * lq, u), S(e), [w, n], lambda a, i: '(%s)[%s]' % (a.text, i.text))
for n in 'vdupd_lane_p64', 'vdupd_laneq_p64', 'vcopy_lane_f16', 'vcopyq_lane_f16', 'vcopy_laneq_f16', 'vcopyq_laneq_f16':
    del fns[n]
for e, _, v, _ in each(ALL, (0,)):
    q = V(e, 1)
    nums = [str(i) for i in range(q.lanes)]
    half = v.lanes
    fn('vcreate_' + e.name, v, [G('uint64_t', 64)], lambda a: '(%s)%s' % (v.c, a.text))
    fn('vcombine_' + e.name, q, [v, v], lambda a, b: '__builtin_shufflevector(%s, %s, %s)' % (a.text, b.text, ', '.join(nums)))
    fn('vget_low_' + e.name, v, [q], lambda a: '__builtin_shufflevector(%s, %s, %s)' % (a.text, a.text, ', '.join(nums[:half])))
    fn('vget_high_' + e.name, v, [q], lambda a: '__builtin_shufflevector(%s, %s, %s)' % (a.text, a.text, ', '.join(nums[half:])))
for k in 0, 1:
    for a in ALL.split() + (['p128'] if k else []):
        for b in ALL.split() + (['p128'] if k else []):
            if a != b:
                ta, tb = (P128 if n == 'p128' else V(el(n), k) for n in (a, b))
                fn('vreinterpret%s_%s_%s' % ('q' * k, a, b), ta, [tb], lambda x: '(%s)%s' % (ta.c, x.text))

# Look-up tables. The oldest functions have tables of 8 byte pieces.
for s in 's8', 'u8', 'p8':
    e = el(s)
    d, q, ix = V(e, 0), V(e, 1), el('u8')
    u8 = V(ix, 0)
    for k in 0, 1:
        v, i = V(e, k), V(ix, k)
        for n in 1, 2, 3, 4:
            t = q if n == 1 else Tup(q, n)

            def table(t, i):
                return '{%%%d.16b}' % i if t.n == 1 else t.regs(i)
            fn('vqtbl%d%s_%s' % (n, 'q' * k, s), v, [t, i],
               lambda a, x: builtin(v.c, 'w', 'tbl %%0.%s, %s, %%2.%s' % (v.arr, table(t, 1), v.arr), [a, x]))
            fn('vqtbx%d%s_%s' % (n, 'q' * k, s), v, [v, t, i],
               lambda r, a, x: builtin(v.c, 'w', 'tbx %%0.%s, %s, %%3.%s' % (v.arr, table(t, 2), v.arr), [r, a, x]))
    ix = d if s == 's8' else u8
    zero = '(%s){0}' % d.c
    idx = lambda x: x.text if ix is u8 else '(uint8x8_t)' + x.text
    for n in 1, 2, 3, 4:
        t = d if n == 1 else Tup(d, n)

        def pairs(a):
            p = [a.text] if n == 1 else ['%s.val[%d]' % (a.text, i) for i in range(n)]
            if n % 2:
                p.append(zero)
            c = ['vcombine_%s(%s, %s)' % (s, p[i], p[i + 1]) for i in range(0, len(p), 2)]
            return c[0] if len(c) == 1 else '(%s){{%s}}' % (Tup(q, 2).c, ', '.join(c))
        two = '2' if n > 2 else '1'
        fn('vtbl%d_%s' % (n, s), d, [t, ix], lambda a, x: 'vqtbl%s_%s(%s, %s)' % (two, s, pairs(a), idx(x)))
        if n % 2:
            # Between the end of the table and that of the registers tbx finds
            # zeros, so the elements that keep their value are chosen here.
            fn('vtbx%d_%s' % (n, s), d, [d, t, ix],
               lambda r, a, x: 'vbsl_%s((uint8x8_t)(%s < %d), vqtbl%s_%s(%s, %s), %s)'
               % (s, idx(x), 8 * n, two, s, pairs(a), idx(x), r.text))
        else:
            fn('vtbx%d_%s' % (n, s), d, [d, t, ix], lambda r, a, x: 'vqtbx%s_%s(%s, %s, %s)' % (two, s, r.text, pairs(a), idx(x)))

#
# Memory
#

for e, k, v, sq in each(ALL):
    src, dst, u = Ptr(e, True), Ptr(e, False), e.name
    lane = Imm(0, v.lanes - 1)
    one = '{%%%d.' + e.letter + '}'
    fn('vld1%s_%s' % (sq, u), v, [src], lambda p: at(v, p.text, True))
    fn('vst1%s_%s' % (sq, u), VOID, [dst, v], lambda p, a: '%s = %s' % (at(v, p.text), a.text))
    fn('vld1%s_dup_%s' % (sq, u), v, [src],
       lambda p: at(v, p.text, True) if v.lanes == 1 else load(v.c, 'ld1r {%%0.%s}, %%1' % v.arr, elems(e, 1, p.text, True)))
    fn('vld1%s_lane_%s' % (sq, u), v, [src, v, lane],
       lambda p, a, n: load(v.c, 'ld1 {%%0.%s}[%%3], %%1' % e.letter, elems(e, 1, p.text, True), [a, n]))
    fn('vst1%s_lane_%s' % (sq, u), VOID, [dst, v, lane],
       lambda p, a, n: store('st1 {%%1.%s}[%%2], %%0' % e.letter, elems(e, 1, p.text), [a, n]))
    for n in 2, 3, 4:
        t = Tup(v, n)
        arr = '1d' if v.lanes == 1 else v.arr
        m = '1' if v.lanes == 1 else str(n)
        regs = 'STUV'[:n]
        fn('vld1%s_%s_x%d' % (sq, u, n), t, [src],
           lambda p: '(%s){{%s}}' % (t.c, ', '.join('((const __m_%s *)%s)[%d]' % (v.c, p.text, i) for i in range(n))))
        fn('vst1%s_%s_x%d' % (sq, u, n), VOID, [dst, t],
           lambda p, a: '; '.join('((__m_%s *)%s)[%d] = %s.val[%d]' % (v.c, p.text, i, a.text, i) for i in range(n)))
        fn('vld%d%s_%s' % (n, sq, u), t, [src],
           lambda p: load(t.c, 'ld%s %s, %%1' % (m, t.regs(0, arr)), at(t, p.text, True)))
        fn('vst%d%s_%s' % (n, sq, u), VOID, [dst, t],
           lambda p, a: store('st%s %s, %%0' % (m, t.regs(1, arr)), at(t, p.text), [a]))
        fn('vld%d%s_dup_%s' % (n, sq, u), t, [src],
           lambda p: load(t.c, 'ld%dr %s, %%1' % (n, t.regs(0, arr)), elems(e, n, p.text, True)))
        fn('vld%d%s_lane_%s' % (n, sq, u), t, [src, t, lane],
           lambda p, a, i: load(t.c, 'ld%d %s[%%3], %%1' % (n, t.regs(0, e.letter)), elems(e, n, p.text, True), [a, i]))
        fn('vst%d%s_lane_%s' % (n, sq, u), VOID, [dst, t, lane],
           lambda p, a, i: store('st%d %s[%%2], %%0' % (n, t.regs(1, e.letter)), elems(e, n, p.text), [a, i]))
# RCpc loads and stores of a lane. An acquire load and a release store do more
# than these ask for, and every processor has them.
for s in 'u64', 's64', 'f64', 'p64':
    e, u = el(s), el('u64')
    for k in 0, 1:
        v, n = V(e, k), lanes_of(e, k)
        fn('vldap1%s_lane_%s' % ('q' * k, s), v, [Ptr(e, True), v, n],
           lambda p, a, i: builtin(v.c, 'w', 'mov %0.d[%3], %x2',
                                   [a, X('__atomic_load_n(&%s, __ATOMIC_ACQUIRE)' % elems(u, 1, p.text, True), G('uint64_t', 64)), i]))
        fn('vstl1%s_lane_%s' % ('q' * k, s), VOID, [Ptr(e, False), v, n],
           lambda p, a, i: '__atomic_store_n(&%s, ((%s)%s)[%s], __ATOMIC_RELEASE)' % (elems(u, 1, p.text), V(u, k).c, a.text, i.text))


class P128Ptr(Type):
    pointer = True
    e = el('p64')

    def __init__(self, const):
        self.const, self.c = const, ('const ' if const else '') + 'poly128_t *'


fn('vldrq_p128', P128, [P128Ptr(True)], lambda p: '*' + p.text)
fn('vstrq_p128', VOID, [P128Ptr(False), P128], lambda p, a: '*%s = %s' % (p.text, a.text))

#
# Extensions
#

U8, U32, U64 = V(el('u8'), 1), V(el('u32'), 1), V(el('u64'), 1)
u32 = S(el('u32'))


def crypto(name, t, params, m, tie=True, form=None, forms=None):
    def body(*a):
        ops = [x.as_(f) if f else x for x, f in zip(a, forms or [None] * len(a))]
        return insn(t, m, *ops, tie=tie, form=form)
    fn(name, t, params, body)


crypto('vaeseq_u8', U8, [U8, U8], 'aese')
crypto('vaesdq_u8', U8, [U8, U8], 'aesd')
crypto('vaesmcq_u8', U8, [U8], 'aesmc', tie=False)
crypto('vaesimcq_u8', U8, [U8], 'aesimc', tie=False)
for c in 'cpm':
    crypto('vsha1%sq_u32' % c, U32, [U32, u32, U32], 'sha1' + c, form='q')
crypto('vsha1h_u32', u32, [u32], 'sha1h', tie=False)
crypto('vsha1su0q_u32', U32, [U32] * 3, 'sha1su0')
crypto('vsha1su1q_u32', U32, [U32] * 2, 'sha1su1')
crypto('vsha256hq_u32', U32, [U32] * 3, 'sha256h', form='q', forms=[None, 'q', None])
crypto('vsha256h2q_u32', U32, [U32] * 3, 'sha256h2', form='q', forms=[None, 'q', None])
crypto('vsha256su0q_u32', U32, [U32] * 2, 'sha256su0')
crypto('vsha256su1q_u32', U32, [U32] * 3, 'sha256su1')
crypto('vsha512hq_u64', U64, [U64] * 3, 'sha512h', form='q', forms=[None, 'q', None])
crypto('vsha512h2q_u64', U64, [U64] * 3, 'sha512h2', form='q', forms=[None, 'q', None])
crypto('vsha512su0q_u64', U64, [U64] * 2, 'sha512su0')
crypto('vsha512su1q_u64', U64, [U64] * 3, 'sha512su1')
for e, _, v, _ in each(I4, (1,)):
    for m in 'eor3', 'bcax':
        crypto('v%sq_%s' % (m, e.name), v, [v] * 3, m, tie=False, form='16b', forms=['16b'] * 3)
crypto('vrax1q_u64', U64, [U64] * 2, 'rax1', tie=False)
crypto('vxarq_u64', U64, [U64, U64, Imm(0, 63)], 'xar', tie=False)
crypto('vsm3ss1q_u32', U32, [U32] * 3, 'sm3ss1', tie=False)
for m in 'tt1a', 'tt1b', 'tt2a', 'tt2b':
    fn('vsm3%sq_u32' % m, U32, [U32] * 3 + [Imm(0, 3)], lambda r, a, b, i: insn(U32, 'sm3' + m, r, a, b.lane(i), tie=True))
crypto('vsm3partw1q_u32', U32, [U32] * 3, 'sm3partw1')
crypto('vsm3partw2q_u32', U32, [U32] * 3, 'sm3partw2')
crypto('vsm4eq_u32', U32, [U32] * 2, 'sm4e')
crypto('vsm4ekeyq_u32', U32, [U32] * 2, 'sm4ekey', tie=False)

# Products of four bytes or two halves, added to one element of the result.
for name, m, r, a, b, larr, lane in ('vdot', 'udot', 'u32', 'u8', 'u8', '4b', 1), ('vdot', 'sdot', 's32', 's8', 's8', '4b', 1), \
        ('vusdot', 'usdot', 's32', 'u8', 's8', '4b', 1), ('vsudot', 'sudot', 's32', 's8', 'u8', '4b', 2), \
        ('vbfdot', 'bfdot', 'f32', 'bf16', 'bf16', '2h', 1):
    for k in 0, 1:
        t, x, y = V(el(r), k), V(el(a), k), V(el(b), k)
        if lane == 1:
            fn('%s%s_%s' % (name, 'q' * k, r), t, [t, x, y], lambda d, p, q: insn(t, m, d, p, q, tie=True))
        for lq in 0, 1:
            fn('%s%s_lane%s_%s' % (name, 'q' * k, 'q' * lq, r), t, [t, x, V(el(b), lq), Imm(0, 2 * lq + 1)],
               lambda d, p, q, i: insn(t, m, d, p, q.lane(i, larr), tie=True))
for name, m, r, a, b in ('vmmla', 'smmla', 's32', 's8', 's8'), ('vmmla', 'ummla', 'u32', 'u8', 'u8'), \
        ('vusmmla', 'usmmla', 's32', 'u8', 's8'), ('vbfmmla', 'bfmmla', 'f32', 'bf16', 'bf16'):
    t = V(el(r), 1)
    fn('%sq_%s' % (name, r), t, [t, V(el(a), 1), V(el(b), 1)], lambda d, p, q: insn(t, m, d, p, q, tie=True))
bf, F32 = el('bf16'), V(f32, 1)
for m in 'bfmlalb', 'bfmlalt':
    fn('v%sq_f32' % m, F32, [F32, V(bf, 1), V(bf, 1)], lambda d, p, q: insn(F32, m, d, p, q, tie=True))
    for lq in 0, 1:
        fn('v%sq_lane%s_f32' % (m, 'q' * lq), F32, [F32, V(bf, 1), V(bf, lq), lanes_of(bf, lq)],
           lambda d, p, q, i: insn(F32, m, d, p, q.lane(i), tie=True))
cvt('vcvt_f32_bf16', 'shll', F32, V(bf, 0))
fns['vcvt_f32_bf16'].body = insn(F32, 'shll', X('__a', V(bf, 0)), tail=', #16')
cvt('vcvt_bf16_f32', 'bfcvtn', V(bf, 0), F32)
fn('vcvtq_low_f32_bf16', F32, [V(bf, 1)], lambda a: insn(F32, 'shll', a.as_('4h'), tail=', #16'))
fn('vcvtq_high_f32_bf16', F32, [V(bf, 1)], lambda a: insn(F32, 'shll2', a, tail=', #16'))
fn('vcvtq_low_bf16_f32', V(bf, 1), [F32], lambda a: insn(V(bf, 1), 'bfcvtn', a, form='4h'))
fn('vcvtq_high_bf16_f32', V(bf, 1), [V(bf, 1), F32], lambda r, a: insn(V(bf, 1), 'bfcvtn2', r, a, tie=True))
cvt('vcvth_bf16_f32', 'bfcvt', S(bf), S(f32))
fn('vcvtah_f32_bf16', S(f32), [S(bf)], lambda a: insn(S(f32), 'shl', a.as_('d'), form='d', tail=', #16'))

f16 = el('f16')
for k in 0, 1:
    t, x = V(f32, k), V(f16, k)
    sq = 'q' * k
    a2 = '4h' if k else '2h'
    for m, op in ('vfmlal', 'fmlal'), ('vfmlsl', 'fmlsl'):
        for half, two in ('low', ''), ('high', '2'):
            fn('%s%s_%s_f16' % (m, sq, half), t, [t, x, x], lambda r, a, b: insn(t, op + two, r, a.as_(a2), b.as_(a2), tie=True))
            for lq in 0, 1:
                fn('%s%s_lane%s_%s_f16' % (m, sq, 'q' * lq, half), t, [t, x, V(f16, lq), lanes_of(f16, lq)],
                   lambda r, a, b, i: insn(t, op + two, r, a.as_(a2), b.lane(i), tie=True))

# Complex numbers: pairs of elements. An index counts pairs.
for e, k, v, sq in each(F3):
    if v.lanes == 1:
        continue
    for rot in 90, 270:
        fn('vcadd%s_rot%d_%s' % (sq, rot, e.name), v, [v, v], lambda a, b: insn(v, 'fcadd', a, b, tail=', #%d' % rot))
    for rot in 0, 90, 180, 270:
        rn = '_rot%d' % rot if rot else ''
        tail = ', #%d' % rot
        fn('vcmla%s%s_%s' % (sq, rn, e.name), v, [v] * 3, lambda r, a, b: insn(v, 'fcmla', r, a, b, tie=True, tail=tail))
        for lq in 0, 1:
            w = V(e, lq)
            if e.bits == 64:
                continue
            pairs = w.lanes // 2

            def body(r, a, b, i):
                if e.bits == 32 and k or e.bits == 16 and (k or not lq):
                    return insn(v, 'fcmla', r, a, b.lane(i), tie=True, tail=tail)
                # The instruction has no such index: spread the pair first.
                p = 'd' if e.bits == 32 else 's'
                form = {'d': ('2d' if k else 'd'), 's': ('4s' if k else '2s')}[p]
                return insn(v, 'fcmla', r, a, X(insn(v, 'dup', b.lane(i, p), form=form), v), tie=True, tail=tail)
            fn('vcmla%s%s_lane%s_%s' % (sq, rn, 'q' * lq, e.name), v, [v, v, w, Imm(0, pairs - 1)], body)


#
# Output
#

HEAD = '''/* arm_neon.h - the Advanced SIMD (Neon) intrinsics of Arm's C Language Extensions.
   Written by tools/gen_arm_neon.py: change that, not this file.

   The functions, macros and vector types are in arm_neon.tab, of which only
   what a program uses is read (docs/components/preprocessor.md). */
#ifndef __ARM_NEON_H
#define __ARM_NEON_H

#ifndef __aarch64__
#error "arm_neon.h is for arm64"
#endif

#include <stdint.h>

#define __A64 __extension__ static __inline __attribute__((__always_inline__, __artificial__, __unused__))

typedef float float32_t;
typedef double float64_t;
typedef uint8_t poly8_t;
typedef uint16_t poly16_t;
typedef uint64_t poly64_t;
__extension__ typedef unsigned __int128 poly128_t;
%s
'''

TYPE_NAMES = {'s': 'Int', 'u': 'Uint', 'p': 'Poly', 'f': 'Float', 'bf': 'Bfloat'}


def half_types():
    if GCC:
        return 'typedef __fp16 float16_t;\ntypedef __bf16 bfloat16_t;'
    return ('/* There is no arithmetic with these yet; pointers to them work. */\n'
            'typedef struct { uint16_t __bits; } float16_t;\n'
            'typedef struct { uint16_t __bits; } bfloat16_t;')


def type_line(t):
    if isinstance(t, Tup):
        return 'typedef struct %s { %s val[%d]; } %s;' % (t.c, t.v.c, t.n, t.c)
    name = '__%s%dx%d_t' % (TYPE_NAMES[t.e.cls], t.e.bits, t.lanes)
    if GCC:
        return 'typedef %s %s;' % (name, t.c)
    if t.e.half:
        return 'typedef __attribute__((__vector_size__(%d), __andoc_vector_name__("%s"))) uint16_t %s;' % (t.bytes, name, t.c)
    kind = 'neon_polyvector_type' if t.e.cls == 'p' else 'neon_vector_type'
    return 'typedef __attribute__((__%s__(%d))) %s %s;' % (kind, t.lanes, t.e.ctype, t.c)


def memory_line(name, t):
    if isinstance(t, tuple):
        e, n = t
        # Never as large as it could be aligned: only the elements are.
        return 'typedef struct { %s __e[%d]; } __attribute__((__may_alias__)) %s;' % (e.ctype, n, name)
    return 'typedef %s %s __attribute__((__may_alias__, __aligned__(%d)));' % (t.c, name, t.e.bytes)


def wanted():
    return {n: f for n, f in fns.items() if SCALAR_F16 or GCC or not (
        f.scalar_f16 or any(isinstance(t, S) and t.e.half for t, _ in f.params + [(f.ret, '')]))}


def table_lines():
    out = [(n, type_line(t)) for n, t in types]
    out += [(n, memory_line(n, t)) for n, t in UNALIGNED.items()]
    out += [('__v_' + t, '__A64 %s __v_%s(%s __a) { return __a; }' % (t, t, t)) for t in sorted(values)]
    for f in wanted().values():
        if f.macro:
            out.append(('#' + f.name, '#%s(%s) (%s)' % (f.name, ', '.join(n for _, n in f.params), f.body)))
        else:
            args = ', '.join((t.c + n) if t.c.endswith('*') else '%s %s' % (t.c, n) for t, n in f.params)
            body = f.body if f.ret is VOID else 'return ' + f.body
            out.append((f.name, '__A64 %s %s(%s) { %s; }' % (f.ret.c, f.name, args, body)))
    return out


def files():
    lines = table_lines()
    head = HEAD % half_types()
    if GCC:
        body = ''.join('#define %s\n' % l[1:] if n[0] == '#' else l + '\n' for n, l in lines)
        return {'arm_neon.h': head + body + '#endif\n'}
    return {'arm_neon.h': head + '\n#pragma andoc table "arm_neon.tab"\n\n#endif\n',
            'arm_neon.tab': ''.join(l + '\n' if n[0] == '#' else '%s %s\n' % (n, l) for n, l in lines)}


def main():
    args = sys.argv[1:]
    d = os.path.join(ROOT, 'include')
    if args[:1] == ['--gcc'] and len(args) == 2:
        d = args[1]
    elif args and args != ['--check']:
        raise SystemExit(__doc__)
    bad = 0
    for name, text in files().items():
        path = os.path.join(d, name)
        if args == ['--check']:
            with open(path) as f:
                if f.read() != text:
                    print('%s is not what tools/gen_arm_neon.py writes' % path)
                    bad = 1
        else:
            with open(path, 'w') as f:
                f.write(text)
    return bad


if __name__ == '__main__':
    sys.exit(main())
