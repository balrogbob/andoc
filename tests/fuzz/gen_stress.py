#!/usr/bin/env python3
"""Register-allocation / frame-layout stress program generator for the andoc fuzzer.

Usage: gen_stress.py SEED > prog.c

Where gen.py generates many small functions with a handful of live values, this
generator makes a few functions that keep 20..40 `long`/`int` values live
across calls inside loops (so most vregs spill) next to local arrays of a few
hundred bytes up to tens of KiB (so spill slots and the arrays' own addresses
land at large frame offsets, outside the immediate load/store forms), and then
does the things that need several temporaries at once:

  * stores and loads through `p[idx]` where the pointer, the index and the
    value are all live variables, with char/short/int/long/float/double
    elements; pointers are re-pointed between two arrays, globals and statics;
  * calls with 10..19 arguments (stack arguments), struct-by-value arguments
    and results (24-byte, 16-byte, HFA, small mixed), variadic calls with up to
    12 arguments, and calls through function pointers, all inside the loops;
  * compares of live values against 0x80000000, INT64_MIN, 0x7fffffff... and
    equality compares of live pointers against addresses of globals/statics.

The program has no undefined behaviour and no unspecified evaluation order:
  * integer arithmetic is done in unsigned long and converted back; divisors
    are `x | 1` (never 0, never -1); shift counts are masked;
  * array indexes are reduced modulo the array length, pointers only ever point
    at whole arrays, relational compares only between elements of one array;
    pointers to different objects are only compared with == and !=;
  * calls are only ever the whole right side of an assignment, their
    arguments are plain variables, and the callees are pure;
  * doubles stay in a small range (no NaN, infinity or out-of-range casts).
`char` without a signedness and `long double` are not used (ABI dependent).

The program prints the result of each stress function, a few lines from inside
the loops (a printf with 12 variable arguments) and the final global state.
"""
import random
import sys

CONSTS_U = ['0x80000000UL', '0x7fffffffUL', '0xffffffffUL', 'W(LMIN)', 'W(LMIN + 1)',
            '0x7fffffffffffffffUL', '0xffffffff80000000UL', '0x100000000UL', '0x1000UL',
            '0xfffUL', '0x1000000000000UL', '1UL', '0UL', '0xffUL', '0x8000UL', '0xffffUL']
CONSTS_L = ['LMIN', 'LMIN + 1', '-2147483648L', '2147483647L', '0x80000000L', '4294967295L',
            '4294967296L', '0L', '-1L', '1L', '0x7fffffffffffffffL', '-2147483649L']
CONSTS_I = ['(-2147483647 - 1)', '2147483647', '0', '-1', '1', '(int)0x80000000U', '65536']

# element groups: key -> (C type, element size, kind)
GROUPS = {
    'l': ('long', 8), 'i': ('int', 4), 's': ('short', 2),
    'c': ('signed char', 1), 'u': ('unsigned char', 1),
    'd': ('double', 8), 'f': ('float', 4),
}


class Prog:
    def __init__(self, r):
        self.r = r
        self.out = []
        self.nfunc = 0

    def pick(self, seq):
        return self.r.choice(seq)

    def chance(self, p):
        return self.r.random() < p


class Func:
    """Generates one stress function."""

    def __init__(self, prog, k):
        self.P = prog
        self.r = prog.r
        self.k = k
        self.o = []
        self.ints = []      # (name, ctype) live integer scalars
        self.dbls = []      # double scalar names
        self.groups = {}    # key -> dict(len, A, B, p, ixa, ixb)
        self.ind = 1

    # ---- little helpers -------------------------------------------------------

    def emit(self, text):
        self.o.append('  ' * self.ind + text)

    def pick(self, seq):
        return self.r.choice(seq)

    def chance(self, p):
        return self.r.random() < p

    def U(self, allow_const=True):
        """An unsigned long operand."""
        k = self.r.random()
        if allow_const and k < 0.18:
            return self.pick(CONSTS_U)
        if k < 0.24:
            return 'W(it)'
        name, _ = self.pick(self.ints)
        return f'W({name})'

    def dval(self):
        """A bounded double in [0, 8191.875]."""
        return f'((double)(long)({self.U()} & 0xffffUL) * 0.125)'

    def dscalar(self):
        return self.pick(self.dbls)

    def expr(self, d):
        r = self.r.random()
        if d <= 0 or r < 0.2:
            return self.U()
        a, b = self.expr(d - 1), self.expr(d - 1)
        if r < 0.55:
            return f'({a} {self.pick(["+", "-", "*", "&", "|", "^"])} {b})'
        if r < 0.62:
            return f'({a} {self.pick(["<<", ">>"])} ({b} & 63UL))'
        if r < 0.68:
            return f'W((long)({a}) {self.pick(["/", "%"])} (long)(({b} & 0xfffUL) | 1UL))'
        if r < 0.73:
            return f'({a} {self.pick(["/", "%"])} ({b} | 1UL))'
        if r < 0.78:
            return f'(~{a})' if self.chance(0.5) else f'(0UL - {a})'
        if r < 0.9:
            return f'W({self.cond(d - 1)})'
        return f'(({self.cond(d - 1)}) ? {a} : {b})'

    def cond(self, d):
        r = self.r.random()
        op = self.pick(['<', '<=', '>', '>=', '==', '!='])
        if r < 0.3:
            b = self.pick(CONSTS_L) if self.chance(0.5) else f'(long)({self.U()})'
            return f'((long)({self.U()}) {op} {b})'
        if r < 0.5:
            b = self.pick(CONSTS_I) if self.chance(0.4) else f'(int)({self.U()})'
            return f'((int)({self.U()}) {op} {b})'
        if r < 0.65:
            return f'({self.U()} {op} {self.U()})'
        if r < 0.85:
            return self.addr_cond()
        if d > 0 and r < 0.93:
            return f'({self.cond(d - 1)} {self.pick(["&&", "||"])} {self.cond(d - 1)})'
        return f'((unsigned int)({self.U()}) {op} {self.pick(["0x80000000U", "0xffffffffU", "0x7fffffffU", "1U"])})'

    def addr_cond(self):
        """A compare of live pointers / indexes against addresses of globals and statics."""
        r = self.r.random()
        g = self.pick(list(self.groups.values()))
        gk = self.pick(list(self.groups))
        gi = self.groups[gk]
        targets = ['&g_x', '&g_y', 'g_la', '&g_la[3]', '&g_ld[2]', '&g_s3', '&sf_arr[1]',
                   '&s_file', '(void *)g_ld', f'(void *){gi["A"]}', f'(void *)&{gi["B"]}[1]']
        t = self.pick(targets)
        if r < 0.45:
            return f'((void *){gi["p"]} {self.pick(["==", "!="])} (void *){t})'
        if r < 0.6:
            return f'((void *){g["p"]} {self.pick(["==", "!="])} (void *){g["A"]})'
        if r < 0.7:
            return f'(W(&{t.lstrip("&")}) > 4096UL)' if t.startswith('&') else '(W(g_la) > 4096UL)'
        if r < 0.8:
            return f'(tabp {self.pick(["==", "!="])} {self.pick(["wa", "wb", "wc", "wd"])})'
        if r < 0.9:
            # relational compare of two elements' addresses in one array
            return (f'(&g_la[{self.U()} % 16UL] {self.pick(["<", "<=", ">", ">="])} '
                    f'&g_la[{self.U()} % 16UL])')
        return f'((W((void *)g_la) & 7UL) == 0UL)'

    # ---- statements -----------------------------------------------------------

    def st_assign(self):
        name, t = self.pick(self.ints)
        e = self.expr(2)
        if t == 'long':
            self.emit(f'{name} = (long)({e});')
        elif t == 'int':
            self.emit(f'{name} = (int)({e});')
        elif t == 'unsigned long':
            self.emit(f'{name} = {e};')
        else:
            self.emit(f'{name} = (unsigned int)({e});')

    def st_dassign(self):
        d = self.dscalar()
        k = self.r.random()
        if k < 0.4:
            self.emit(f'{d} = {d} * 0.5 + {self.dval()};')
        elif k < 0.6:
            self.emit(f'{d} = {d} - {self.dval()} * 0.25;')
        elif k < 0.8:
            e = self.dscalar()
            self.emit(f'{d} = ({self.cond(1)}) ? {d} + {e} * 0.125 : {e} - {self.dval()};')
        else:
            self.emit(f'{d} = {d} / ({self.dscalar()} * {self.dscalar()} + 1.0) + {self.dval()};')

    def group(self):
        return self.pick(list(self.groups))

    def idx(self, g, which=None):
        gi = self.groups[g]
        return gi['ixa'] if (which or self.pick('ab')) == 'a' else gi['ixb']

    def value_for(self, g):
        t = GROUPS[g][0]
        if g in 'df':
            return f'({t})({self.dval()})' if g == 'f' else self.dval()
        return f'({t})({self.expr(1)})'

    def st_store(self):
        g = self.group()
        gi = self.groups[g]
        self.emit(f'{gi["p"]}[{self.idx(g)}] = {self.value_for(g)};')

    def st_load(self):
        g = self.group()
        gi = self.groups[g]
        elem = f'{gi["p"]}[{self.idx(g)}]'
        if g in 'df':
            if self.chance(0.5):
                d = self.dscalar()
                self.emit(f'{d} = {d} * 0.5 + (double){elem};')
            else:
                name, t = self.pick(self.ints)
                self.emit(f'{name} = ({t})(long)((double){elem} * 4.0);')
        else:
            name, t = self.pick(self.ints)
            self.emit(f'{name} = ({t})({elem});')

    def st_storeload(self):
        """store, then load another (possibly the same) element."""
        g = self.group()
        gi = self.groups[g]
        self.emit(f'{gi["p"]}[{self.idx(g, "a")}] = {self.value_for(g)};')
        name, t = self.pick(self.ints)
        if g in 'df':
            self.emit(f'{name} = ({t})(long)((double){gi["p"]}[{self.idx(g, "b")}] * 8.0);')
        else:
            self.emit(f'{name} = ({t})(W({gi["p"]}[{self.idx(g, "b")}]) + {self.U()});')

    def st_index(self):
        g = self.group()
        gi = self.groups[g]
        ix = self.idx(g)
        self.emit(f'{ix} = ({ix} * {self.r.choice([3, 5, 7, 11, 13])}UL + {self.U()}) % {gi["len"]}UL;')

    def st_retarget(self):
        g = self.group()
        gi = self.groups[g]
        k = self.r.random()
        if k < 0.4:
            self.emit(f'{gi["p"]} = ({self.U()} & 1UL) ? {gi["A"]} : {gi["B"]};')
        elif k < 0.7:
            self.emit(f'{gi["p"]} = ({gi["p"]} == {gi["A"]}) ? {gi["B"]} : {gi["A"]};')
        else:
            self.emit(f'{gi["p"]} = {self.cond(1)} ? {gi["B"]} : {gi["A"]};')

    def st_cmp(self):
        name, t = self.pick(self.ints)
        self.emit(f'{name} = ({t})({self.cond(2)}) + ({t})({self.U()} & 0xffUL);')

    def st_global(self):
        k = self.r.randint(0, 7)
        if k == 0:
            self.emit(f'g_x = (long)({self.expr(2)});')
        elif k == 1:
            self.emit(f'g_y = (int)({self.expr(2)});')
        elif k == 2:
            self.emit(f'g_la[{self.U()} % 16UL] = (long)({self.expr(1)});')
        elif k == 3:
            self.emit(f'g_ld[{self.U()} % 8UL] = {self.dval()};')
        elif k == 4:
            self.emit(f'sf_arr[{self.U()} % 4UL] = (int)({self.expr(1)});')
        elif k == 5:
            name, t = self.pick(self.ints)
            self.emit(f'{name} = ({t})(W(g_la[{self.U()} % 16UL]) + W(sf_arr[{self.U()} % 4UL]) + W(g_y));')
        elif k == 6:
            self.emit(f's_file = (long)({self.expr(2)});')
        else:
            self.emit(f'g_s3.a = (long)({self.expr(1)}); g_s3.b = (int)({self.expr(1)});')

    def args10(self):
        return [f'(long)({self.U(False)})', f'(int)({self.U(False)})'] + \
               [f'(long)({self.U(False)})' for _ in range(8)]

    def st_call(self):
        name, t = self.pick(self.ints)
        k = self.r.random()
        if k < 0.2:
            self.emit(f'{name} = ({t}){self.pick(["wa", "wb", "wc", "wd"])}({", ".join(self.args10())});')
        elif k < 0.4:
            # function pointer call: pointer chosen by a live value, kept in a variable
            self.emit(f'fp{self.k} = tab[{self.U()} & 3UL];')
            self.emit(f'{name} = ({t})fp{self.k}({", ".join(self.args10())});')
        elif k < 0.5:
            self.emit(f'{name} = ({t})tab[{self.U()} & 3UL]({", ".join(self.args10())});')
        elif k < 0.6:
            # wm(long, double, int, double, long, double, ... ) 9 doubles + 10 integers
            args = ['(long)(%s)' % self.U(False), self.dscalar(), '(int)(%s)' % self.U(False), self.dscalar(),
                    '(long)(%s)' % self.U(False), self.dscalar(), '(long)(%s)' % self.U(False), self.dscalar(),
                    '(long)(%s)' % self.U(False), self.dscalar(), '(long)(%s)' % self.U(False), self.dscalar(),
                    '(long)(%s)' % self.U(False), self.dscalar(), '(long)(%s)' % self.U(False), self.dscalar(),
                    self.dscalar(), '(long)(%s)' % self.U(False), '(int)(%s)' % self.U(False)]
            self.emit(f'{name} = ({t})wm({", ".join(args)});')
        elif k < 0.7:
            n = self.r.randint(1, 12)
            args = ', '.join(f'(long)({self.U(False)})' for _ in range(n))
            self.emit(f'{name} = ({t})vl({n}, {args});')
        elif k < 0.78:
            n = self.r.randint(1, 6)
            args = ', '.join(f'(long)({self.U(False)}), {self.dscalar()}' for _ in range(n))
            self.emit(f'{name} = ({t})vm({n}, {args});')
        elif k < 0.86:
            self.emit(f's3 = mk3((long)({self.U(False)}), (int)({self.U(False)}), {self.dscalar()});')
            self.emit(f'{name} = ({t})use3(s3, (long)({self.U(False)}), s2);')
        elif k < 0.92:
            self.emit(f's2 = mix2(s2, sm, (long)({self.U(False)}));')
            self.emit(f'sm.a = (int)({self.U(False)}); sm.b = (short)({self.U(False)}); '
                      f'sm.c[{self.U()} % 5UL] = (unsigned char)({self.U(False)});')
        else:
            self.emit(f'sd = mksd({self.dscalar()}, (long)({self.U(False)}));')
            d = self.dscalar()
            self.emit(f'{d} = usd(sd, sd2, (long)({self.U(False)}));')

    def st_if(self, depth):
        self.emit(f'if ({self.cond(2)}) {{')
        self.ind += 1
        for _ in range(self.r.randint(1, 3)):
            self.stmt(depth - 1)
        self.ind -= 1
        if self.chance(0.5):
            self.emit('} else {')
            self.ind += 1
            for _ in range(self.r.randint(1, 2)):
                self.stmt(depth - 1)
            self.ind -= 1
        self.emit('}')

    def stmt(self, depth=1):
        k = self.r.random()
        if k < 0.17:
            self.st_assign()
        elif k < 0.25:
            self.st_dassign()
        elif k < 0.38:
            self.st_store()
        elif k < 0.48:
            self.st_load()
        elif k < 0.56:
            self.st_storeload()
        elif k < 0.64:
            self.st_index()
        elif k < 0.68:
            self.st_retarget()
        elif k < 0.74:
            self.st_cmp()
        elif k < 0.79:
            self.st_global()
        elif k < 0.93:
            self.st_call()
        elif depth > 0:
            self.st_if(depth)
        else:
            self.st_assign()

    # ---- the function ---------------------------------------------------------

    def build(self):
        r = self.r
        k = self.k
        # parameters: 4..14, integers and doubles
        nparams = r.randint(4, 14)
        params = []
        for i in range(nparams):
            params.append(r.choice(['long', 'long', 'int', 'double']) if i else 'long')
        plist = ', '.join(f'{t} a{i}' for i, t in enumerate(params))
        self.emit_head = f'static unsigned long s{k}({plist}) {{'

        # array groups: random byte budget per function (a few hundred bytes up to tens of KiB)
        profile = r.choice(['small', 'medium', 'large', 'large', 'huge'] if k else ['large'])
        keys = r.sample(list(GROUPS), r.randint(3, 6))
        if 'l' not in keys:
            keys[0] = 'l'
        total = {'small': r.randint(300, 700), 'medium': r.randint(1000, 2500),
                 'large': r.randint(4200, 9000), 'huge': r.randint(33000, 70000)}[profile]
        per = max(64, total // len(keys) // 2)
        for g in keys:
            esize = GROUPS[g][1]
            n = max(8, per // esize)
            if profile == 'huge' and g != keys[0]:
                n = max(8, 400 // esize)
            self.groups[g] = dict(len=n, A=f'A_{g}', B=f'B_{g}', p=f'p_{g}', ixa=f'ia_{g}', ixb=f'ib_{g}')

        self.o = []
        self.ind = 1
        # arrays first (large frame objects), then initialisation
        order = list(self.groups)
        if r.random() < 0.5:
            order.reverse()
        for g in order:
            gi = self.groups[g]
            t = GROUPS[g][0]
            self.emit(f'{t} {gi["A"]}[{gi["len"]}], {gi["B"]}[{gi["len"]}];')
        self.emit('static long sf_loc[4];')
        # scalars
        nvars = r.randint(20, 40)
        self.ints = []
        for j in range(nvars):
            t = r.choice(['long', 'long', 'int', 'unsigned long', 'unsigned int'])
            self.ints.append((f'v{j}', t))
        nd = r.randint(2, 5)
        self.dbls = [f'd{j}' for j in range(nd)]
        pn = [f'a{i}' for i in range(nparams)]
        pint = [p for p, t in zip(pn, params) if t != 'double']
        pdbl = [p for p, t in zip(pn, params) if t == 'double']
        for j, (name, t) in enumerate(self.ints):
            src = pint[j % len(pint)]
            self.emit(f'{t} {name} = ({t})(W({src}) * {r.randint(1, 2**16) | 1}UL + '
                      f'{self.pick(CONSTS_U)} + {j}UL);')
        for j, d in enumerate(self.dbls):
            base = f'{pdbl[j % len(pdbl)]} + ' if pdbl else ''
            self.emit(f'double {d} = {base}{j}.25;')
        for g in self.groups:
            gi = self.groups[g]
            self.emit(f'{GROUPS[g][0]} *{gi["p"]} = {gi["A"]};')
            self.emit(f'unsigned long {gi["ixa"]} = W({pint[0]}) % {gi["len"]}UL, '
                      f'{gi["ixb"]} = {r.randint(0, 7)}UL;')
        self.emit(f'FP10 fp{k} = tab[0];')
        self.emit('S3 s3 = {1, 2, 3.5}; S2 s2 = {4, 5}; SD sd = {0.5, 1.5}, sd2 = {2.5, 3.25};')
        self.emit(f'SM sm = {{6, 7, {{1, 2, 3, 4, 5}}}};')
        self.emit(f'unsigned long it0 = W({pint[0]});')
        # initialise the arrays
        for g in self.groups:
            gi = self.groups[g]
            t = GROUPS[g][0]
            m = r.choice([2654435761, 40503, 97, 1315423911]) | 1
            if g in 'df':
                self.emit(f'for (long j = 0; j < {gi["len"]}; j++) {{ {gi["A"]}[j] = ({t})(j % 61) * 0.5; '
                          f'{gi["B"]}[j] = ({t})((j * 7) % 53) * 0.25; }}')
            else:
                self.emit(f'for (long j = 0; j < {gi["len"]}; j++) {{ {gi["A"]}[j] = ({t})(W(j) * {m}UL + W({pint[0]})); '
                          f'{gi["B"]}[j] = ({t})(W(j) * {m + 2}UL + {r.randint(0, 1000)}UL); }}')
        self.emit('for (long j = 0; j < 4; j++) sf_loc[j] = (long)(W(j) * 77UL + W(' + pint[0] + '));')
        # loops
        outer = r.randint(2, 4)
        self.emit(f'for (long it = 0; it < {outer}; it++) {{')
        self.ind += 1
        nst = r.randint(25, 55)
        inner_at = r.randint(5, nst) if self.chance(0.5) else -1
        for n in range(nst):
            if n == inner_at:
                self.emit(f'for (long jt = 0; jt < {r.randint(2, 3)}; jt++) {{')
                self.ind += 1
                for _ in range(r.randint(8, 16)):
                    self.stmt(1)
                self.ind -= 1
                self.emit('}')
            else:
                self.stmt(1)
        # a printf with 12 variable arguments, called inside the loop
        names = [n for n, _ in self.ints]
        shown = r.sample(names, min(12, len(names)))
        self.emit('printf("s%d %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx\\n", ' +
                  f'{k}, ' + ', '.join(f'W({n})' for n in shown) + ');')
        self.ind -= 1
        self.emit('}')
        # checksum of everything live
        self.emit('unsigned long h = it0;')
        for n, _ in self.ints:
            self.emit(f'h = h * 31UL + W({n});')
        for d in self.dbls:
            self.emit(f'h = h * 31UL + W((long)({d} * 16.0));')
        self.emit('h = h * 31UL + W(s3.a) + W(s3.b) + W((long)(s3.c * 8.0)) + W(s2.a) + W(s2.b) '
                  '+ W((long)(sd.x * 8.0)) + W((long)(sd.y * 8.0)) + W(sm.a) + W(sm.b) + W(sm.c[0]) + W(sm.c[4]);')
        self.emit('for (long j = 0; j < 4; j++) h = h * 31UL + W(sf_loc[j]);')
        for g in self.groups:
            gi = self.groups[g]
            elem = '(long)(%s[j] * 8.0)' if g in 'df' else '%s[j]'
            for arr in (gi['A'], gi['B']):
                self.emit(f'for (long j = 0; j < {gi["len"]}; j++) h = h * 1000003UL + W({elem % arr});')
            self.emit(f'h = h * 31UL + (unsigned long)({gi["p"]} == {gi["A"]}) + {gi["ixa"]} + {gi["ixb"]};')
        self.emit('return h;')
        return [self.emit_head] + self.o + ['}', '']


def pure_body(r, names, rt='long'):
    """A pure return expression over the given unsigned-long operand texts."""
    def e(d):
        if d <= 0 or r.random() < 0.25:
            return r.choice(names + [r.choice(CONSTS_U)])
        a, b = e(d - 1), e(d - 1)
        op = r.choice(['+', '-', '*', '^', '|', '&', '<<', '>>'])
        if op in ('<<', '>>'):
            return f'({a} {op} ({b} & 63UL))'
        return f'({a} {op} {b})'
    return e(3)


PRELUDE = r'''#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define W(x) ((unsigned long)(x))
#define LMIN (-9223372036854775807L - 1)

typedef struct { long a; int b; double c; } S3;
typedef struct { long a, b; } S2;
typedef struct { double x, y; } SD;
typedef struct { int a; short b; unsigned char c[5]; } SM;
typedef long (*FP10)(long, int, long, long, long, long, long, long, long, long);

static long g_x = 5;
static int g_y = -3;
static long g_la[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static double g_ld[8] = {0.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5};
static S3 g_s3 = {9, 8, 7.5};
static int sf_arr[4] = {1, 2, 3, 4};
static long s_file = -11;
static volatile long g_seed = 3;
'''


def main():
    seed = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    r = random.Random(seed)
    P = Prog(r)
    lines = [PRELUDE]
    # 10-argument pure callees (same prototype, usable through the table)
    pn = ['W(a0)', 'W(a1)', 'W(a2)', 'W(a3)', 'W(a4)', 'W(a5)', 'W(a6)', 'W(a7)', 'W(a8)', 'W(a9)']
    for nm in ('wa', 'wb', 'wc', 'wd'):
        lines.append(f'static long {nm}(long a0, int a1, long a2, long a3, long a4, long a5, long a6, long a7, '
                     f'long a8, long a9) {{ return (long)({pure_body(r, pn)} + {pure_body(r, pn)}); }}')
    lines.append('static FP10 tab[4] = {wa, wb, wc, wd};')
    lines.append('static FP10 tabp = wb;')
    # 9 doubles + 10 integers: doubles beyond d7 and integers beyond x5 go on the stack
    wm_names = ['W(a0)', 'W(a1)', 'W(a2)', 'W(a3)', 'W(a4)', 'W(a5)', 'W(a6)', 'W(a7)', 'W(a8)', 'W(a9)',
                'W((long)(d0 * 4.0))', 'W((long)(d1 * 4.0))', 'W((long)(d2 * 4.0))', 'W((long)(d4 * 2.0))',
                'W((long)(d7 * 4.0))', 'W((long)(d8 * 4.0))']
    lines.append('static long wm(long a0, double d0, int a1, double d1, long a2, double d2, long a3, double d3, '
                 'long a4, double d4, long a5, double d5, long a6, double d6, long a7, double d7, '
                 f'double d8, long a8, int a9) {{ return (long)({pure_body(r, wm_names)}); }}')
    lines.append('''static long vl(int n, ...) {
  va_list ap; unsigned long s = 0;
  va_start(ap, n);
  for (int i = 0; i < n; i++) s = s * 131UL + W(va_arg(ap, long));
  va_end(ap);
  return (long)s;
}
static long vm(int n, ...) {
  va_list ap; unsigned long s = 0;
  va_start(ap, n);
  for (int i = 0; i < n; i++) { long l = va_arg(ap, long); double d = va_arg(ap, double); s = s * 131UL + W(l) + W((long)(d * 8.0)); }
  va_end(ap);
  return (long)s;
}
static S3 mk3(long a, int b, double c) { S3 s; s.a = (long)(W(a) * 3UL + 1UL); s.b = (int)(W(b) ^ 0x55UL); s.c = c * 0.5 + 1.0; return s; }
static long use3(S3 s, long k, S2 t) { return (long)(W(s.a) * 5UL + W(s.b) + W((long)(s.c * 4.0)) + W(k) + W(t.a) * 3UL + W(t.b)); }
static S2 mix2(S2 s, SM m, long k) { S2 r; r.a = (long)(W(s.a) + W(m.a) * 7UL + W(m.c[2])); r.b = (long)(W(s.b) ^ (W(m.b) + W(k))); return r; }
static SD mksd(double a, long k) { SD r; r.x = a * 0.5 + (double)(long)(W(k) & 0xfUL); r.y = a * 0.25 + 1.0; return r; }
static double usd(SD d, SD e, long k) { return d.x * 0.5 + e.y * 0.25 + (double)(long)(W(k) & 0x1fUL) + d.y * 0.125; }
''')
    nfun = r.randint(3, 5)
    funcs = []
    for k in range(nfun):
        f = Func(P, k)
        lines += f.build()
        funcs.append((k, f))
    lines.append('int main(void) {')
    for k, f in funcs:
        # recover the parameter list from the generated header
        head = f.emit_head
        ptypes = head[head.index('(') + 1:head.rindex(')')].split(', ')
        types = [p.rsplit(' ', 1)[0] for p in ptypes]
        for rep in range(2):
            args = []
            for i, t in enumerate(types):
                if t == 'double':
                    args.append(f'(double)(g_seed + {rep * 3 + i}) * 0.5')
                elif t == 'int':
                    args.append(f'(int)(g_seed * {rep + 2} + {i * 5 + r.randint(0, 40)})')
                else:
                    args.append(f'(long)(g_seed * {rep + 2} + {i * 7 + r.randint(0, 99)})')
            lines.append(f'  printf("r{k}.{rep} %lx\\n", s{k}({", ".join(args)}));')
    lines += [
        '  { unsigned long h = 0; for (int i = 0; i < 16; i++) h = h * 31UL + W(g_la[i]);',
        '    for (int i = 0; i < 4; i++) h = h * 31UL + W(sf_arr[i]);',
        '    for (int i = 0; i < 8; i++) h = h * 31UL + W((long)(g_ld[i] * 8.0));',
        '    printf("g %lx %lx %lx %lx %lx %lx %lx\\n", h, W(g_x), W(g_y), W(s_file), W(g_s3.a), W(g_s3.b), W((long)(g_s3.c * 8.0))); }',
        '  return 0;',
        '}',
    ]
    sys.stdout.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
