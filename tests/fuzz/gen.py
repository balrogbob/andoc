#!/usr/bin/env python3
"""Random well-defined C program generator for the andoc differential fuzzer.

Usage: gen.py SEED > prog.c

The generated program is deterministic for a given seed and has no undefined
behaviour by construction:
  * integer + - * and unary - are done in unsigned types and converted back;
  * / and % divisors are forced to be odd-or-positive (never 0, never -1);
  * shift counts are masked to the width, left shifts are done unsigned;
  * float -> integer conversions go through range-checked helpers;
  * every local is initialised before use; every loop has a constant bound;
  * expressions are side-effect free (assignments, ++/--, calls are statements),
    so evaluation order never matters. Calls appear only as the whole right
    side of an assignment, and not inside loops (bounded run time);
  * functions only call functions defined before them (no recursion).
`char` is not generated: its signedness is ABI-dependent (unsigned on aarch64)
and would make the x86_64 reference disagree for reasons that are not bugs.

The program prints one line per function call plus the final global state,
floats as their IEEE bit patterns (NaNs canonicalised), so the output is exact.
"""
import random
import sys

INT_TYPES = ['int', 'unsigned int', 'long', 'unsigned long', 'short', 'unsigned short',
             'signed char', 'unsigned char']
FP_TYPES = ['float', 'double']
ALL_TYPES = INT_TYPES + FP_TYPES

FP_LITERALS = ['0.0', '-0.0', '1.0', '-1.5', '3.0', '0.5', '1e10', '-2.25', '0.1', '-7.75']


def is_fp(t):
    return t in FP_TYPES


def is_unsigned(t):
    return t.startswith('unsigned')


def arith_u(t):
    """Unsigned type used for wrapping + - * (at least unsigned int)."""
    return 'unsigned long' if t in ('long', 'unsigned long') else 'unsigned int'


def width(t):
    return {'int': 32, 'unsigned int': 32, 'long': 64, 'unsigned long': 64,
            'short': 16, 'unsigned short': 16, 'signed char': 8, 'unsigned char': 8}[t]


def shift_mask(t):
    return width(t) - 1


class Var:
    def __init__(self, name, ctype, assignable=True):
        self.name = name
        self.ctype = ctype
        self.assignable = assignable


class Gen:
    def __init__(self, rnd):
        self.r = rnd
        self.funcs = []          # (name, ret_type, [param types]) of finished functions
        self.scope = []          # readable scalar lvalues of the current function
        self.ptr = None          # (pointer name, target Var) of the current function
        self.has_la = False      # local int la[8]
        self.nctr = 0            # loop counter numbering
        self.out = []

    # ---- helpers -------------------------------------------------------------

    def pick(self, seq):
        return self.r.choice(seq)

    def lit(self, t):
        if is_fp(t):
            if self.r.random() < 0.5:
                return f"(({t}){self.pick(FP_LITERALS)})"
            return f"(({t}){self.r.randint(-50, 50)}.{self.r.randint(0, 9)})"
        w = min(width(t), 62)   # keep literals within long long range
        if is_unsigned(t):
            hi = 2**w - 1
            v = self.r.choice([self.r.randint(0, 40), self.r.randint(0, hi)])
        else:
            hi = 2**(w - 1) - 1
            v = self.r.choice([self.r.randint(-40, 40), self.r.randint(-hi - 1, hi)])
        if t in ('long', 'unsigned long') and self.r.random() < 0.25:
            # Values just off a float rounding midpoint: converting them to
            # float directly and via double can give different results.
            k = self.r.randint(54, 61)
            v = (1 << k) + (1 << (k - 24)) + self.r.choice([0, 1, -1, 2, 3])
        suffix = {'long': 'L', 'unsigned long': 'UL'}.get(t, '')
        return f"(({t})({v}{suffix}))"

    def readables(self):
        """Pure lvalue reads that are in scope, as (C text, type)."""
        items = [(v.name, v.ctype) for v in self.scope]
        if self.ptr:
            items.append((f"(*{self.ptr[0]})", self.ptr[1].ctype))
        if self.has_la:
            items.append((f"la[{self.r.randint(0, 7)}]", 'int'))
        items += [
            ('g_i', 'int'), ('g_l', 'long'), ('g_ul', 'unsigned long'),
            ('g_d', 'double'), ('g_f', 'float'),
            (f"g_arr[{self.r.randint(0, 15)}]", 'unsigned int'),
            ('g_s.a', 'int'), ('g_s.b', 'unsigned char'), ('g_s.c', 'long'), ('g_s.d', 'double'),
        ]
        return items

    def conv(self, t, u, text):
        """Converts text (type u) to t. Float -> integer goes through a range-checked helper."""
        if t == u:
            return text
        if is_fp(u) and not is_fp(t):
            helper = 'fl_to_ul' if is_unsigned(t) else 'fl_to_l'
            return f"(({t})({helper}((double)({text}))))"
        return f"(({t})({text}))"

    def leaf(self, t):
        if self.r.random() < 0.25:
            return self.lit(t)
        text, ct = self.pick(self.readables())
        if ct == t:
            return text
        return self.conv(t, ct, text)

    # ---- expressions (pure) ----------------------------------------------------

    def expr(self, t, d):
        if d <= 0 or self.r.random() < 0.25:
            return self.leaf(t)
        k = self.r.random()
        if is_fp(t):
            if k < 0.45:
                op = self.pick(['+', '-', '*', '/'])
                a, b = self.expr(t, d - 1), self.expr(t, d - 1)
                if op == '/':
                    return f"(({t})({a}) / (({t})({b}) * ({t})({b}) + ({t})1))"
                return f"(({t})({a}) {op} ({t})({b}))"
            if k < 0.55:
                return f"(-({t})({self.expr(t, d - 1)}))"
            if k < 0.7:
                u = self.pick(ALL_TYPES)
                return f"(({t})({self.expr(u, d - 1)}))"
            return self.tern(t, d)
        # integer result types
        if k < 0.4:
            return self.int_bin(t, d)
        if k < 0.5:
            U = arith_u(t)
            if self.r.random() < 0.5:
                return f"(({t})(0 - ({U})({self.expr(t, d - 1)})))"
            return f"(({t})(~({U})({self.expr(t, d - 1)})))"
        if k < 0.6:
            return f"(({t})({self.cond(d - 1)}))"
        if k < 0.7:
            return self.tern(t, d)
        if k < 0.8:
            u = self.pick(ALL_TYPES)
            return self.conv(t, u, self.expr(u, d - 1))
        if k < 0.9:
            u = self.pick(ALL_TYPES)
            return f"(({t})(({self.expr(u, d - 1)}), ({self.expr(t, d - 1)})))"
        return f"(({t})({self.expr(t, d - 1)}))"

    def int_bin(self, t, d):
        op = self.pick(['+', '-', '*', '/', '%', '&', '|', '^', '<<', '>>'])
        a = self.expr(t, d - 1)
        b = self.expr(t, d - 1)
        U = arith_u(t)
        if op in ('+', '-', '*'):
            return f"(({t})(({U})({a}) {op} ({U})({b})))"
        if op in ('/', '%'):
            if is_unsigned(t):
                div = f"(({t})({b}) | 1)"
            else:
                div = f"((({t})({b}) & 0x7fff) | 1)"
            return f"(({t})({a}) {op} {div})"
        if op in ('&', '|', '^'):
            return f"(({t})(({t})({a}) {op} ({t})({b})))"
        if op == '<<':
            return f"(({t})(({U})({a}) << ((int)({b}) & {shift_mask(t)})))"
        # right shift: arithmetic for signed types (implementation-defined, not UB)
        return f"(({t})(({t})({a}) >> ((int)({b}) & {shift_mask(t)})))"

    def tern(self, t, d):
        return f"(({self.cond(d - 1)}) ? ({t})({self.expr(t, d - 1)}) : ({t})({self.expr(t, d - 1)}))"

    def cond(self, d):
        """An int-valued pure condition."""
        k = self.r.random()
        if d <= 0 or k < 0.5:
            u = self.pick(ALL_TYPES)
            op = self.pick(['<', '<=', '>', '>=', '==', '!='])
            return f"(({u})({self.expr(u, max(d - 1, 0))}) {op} ({u})({self.expr(u, max(d - 1, 0))}))"
        if k < 0.7:
            return f"({self.cond(d - 1)} && {self.cond(d - 1)})"
        if k < 0.85:
            return f"({self.cond(d - 1)} || {self.cond(d - 1)})"
        return f"(!({self.cond(d - 1)}))"

    # ---- statements ---------------------------------------------------------

    def emit(self, ind, text):
        self.out.append('  ' * ind + text)

    def assign_stmt(self, ind):
        vars_ = [v for v in self.scope if v.assignable]
        if not vars_:
            return
        v = self.pick(vars_)
        t = v.ctype
        if (is_unsigned(t) or is_fp(t)) and self.r.random() < 0.3:
            op = self.pick(['+=', '-=', '*=', '&=', '|=', '^=']) if not is_fp(t) else self.pick(['+=', '-=', '*='])
            self.emit(ind, f"{v.name} {op} ({t})({self.expr(t, 2)});")
            return
        if is_unsigned(t) and self.r.random() < 0.2:
            self.emit(ind, f"{v.name}{self.pick(['++', '--'])};")
            return
        self.emit(ind, f"{v.name} = {self.expr(t, 3)};")

    def global_stmt(self, ind):
        k = self.r.randint(0, 9)
        if k == 0:
            self.emit(ind, f"g_i = {self.expr('int', 3)};")
        elif k == 1:
            self.emit(ind, f"g_l = {self.expr('long', 3)};")
        elif k == 2:
            self.emit(ind, f"g_ul = {self.expr('unsigned long', 3)};")
        elif k == 3:
            self.emit(ind, f"g_d = {self.expr('double', 3)};")
        elif k == 4:
            self.emit(ind, f"g_f = {self.expr('float', 3)};")
        elif k == 5:
            self.emit(ind, f"g_arr[{self.r.randint(0, 15)}] = {self.expr('unsigned int', 2)};")
        elif k == 6:
            self.emit(ind, f"g_s.a = {self.expr('int', 2)};")
        elif k == 7:
            self.emit(ind, f"g_s.b = {self.expr('unsigned char', 2)};")
        elif k == 8:
            self.emit(ind, f"g_s.c = {self.expr('long', 2)};")
        else:
            self.emit(ind, f"g_s.d = {self.expr('double', 2)};")

    def call_stmt(self, ind):
        if not self.funcs:
            return
        vars_ = [v for v in self.scope if v.assignable]
        if not vars_:
            return
        name, rt, pts = self.pick(self.funcs)
        v = self.pick(vars_)
        args = ', '.join(self.expr(p, 1) for p in pts)
        self.emit(ind, f"{v.name} = {self.conv(v.ctype, rt, f'{name}({args})')};")

    def block(self, ind, depth, ctx, n):
        mark = len(self.scope)
        for _ in range(n):
            self.stmt(ind, depth, ctx)
        del self.scope[mark:]

    def stmt(self, ind, depth, ctx):
        in_loop, in_switch, loopd = ctx
        r = self.r.random()
        if depth <= 0 or r < 0.40:
            choices = [self.assign_stmt] * 6 + [self.global_stmt] * 2
            if self.has_la:
                choices.append(self.la_stmt)
            if self.ptr:
                choices.append(self.ptr_stmt)
            if self.funcs and loopd == 0:
                choices.append(self.call_stmt)
            if in_loop or in_switch:
                choices.append(self.jump_stmt)
            self.pick(choices)(ind)
            return
        k = self.r.random()
        if k < 0.25:
            self.emit(ind, f"if ({self.cond(2)}) {{")
            self.block(ind + 1, depth - 1, ctx, self.r.randint(1, 3))
            if self.r.random() < 0.5:
                self.emit(ind, "} else {")
                self.block(ind + 1, depth - 1, ctx, self.r.randint(1, 3))
            self.emit(ind, "}")
        elif k < 0.45 and loopd < 2:
            c = f"c{self.nctr}"
            self.nctr += 1
            bound = self.r.randint(1, 6)
            self.emit(ind, f"for (int {c} = 0; {c} < {bound}; {c}++) {{")
            self.scope.append(Var(c, 'int', assignable=False))
            self.block(ind + 1, depth - 1, (True, False, loopd + 1), self.r.randint(1, 4))
            self.scope.pop()
            self.emit(ind, "}")
        elif k < 0.55 and loopd < 2:
            c = f"c{self.nctr}"
            self.nctr += 1
            bound = self.r.randint(1, 6)
            self.emit(ind, f"{{ int {c} = 0; while ({c} < {bound}) {{")
            self.emit(ind + 1, f"{c}++;")
            self.scope.append(Var(c, 'int', assignable=False))
            self.block(ind + 1, depth - 1, (True, False, loopd + 1), self.r.randint(1, 4))
            self.scope.pop()
            self.emit(ind, "} }")
        elif k < 0.65 and loopd < 2:
            c = f"c{self.nctr}"
            self.nctr += 1
            bound = self.r.randint(1, 5)
            self.emit(ind, f"{{ int {c} = 0; do {{")
            self.emit(ind + 1, f"{c}++;")
            self.scope.append(Var(c, 'int', assignable=False))
            self.block(ind + 1, depth - 1, (True, False, loopd + 1), self.r.randint(1, 4))
            self.scope.pop()
            self.emit(ind, f"}} while ({c} < {bound}); }}")
        elif k < 0.8:
            self.switch_stmt(ind, depth, ctx)
        else:
            self.assign_stmt(ind)

    def switch_stmt(self, ind, depth, ctx):
        self.emit(ind, f"switch (((int)({self.expr('int', 2)})) & 3) {{")
        labels = [0, 1, 2, 'default']
        for lab in labels:
            if lab == 'default':
                self.emit(ind, "default: {")
            else:
                self.emit(ind, f"case {lab}: {{")
            self.block(ind + 1, depth - 1, (ctx[0], True, ctx[2]), self.r.randint(0, 3))
            self.emit(ind, "}")
            if self.r.random() < 0.6:
                self.emit(ind, "break;")
        self.emit(ind, "}")

    def jump_stmt(self, ind):
        # only chosen inside a loop or switch, so break is valid here
        self.emit(ind, f"if ({self.cond(1)}) break;")

    def la_stmt(self, ind):
        self.emit(ind, f"la[{self.r.randint(0, 7)}] = {self.expr('int', 2)};")

    def ptr_stmt(self, ind):
        self.emit(ind, f"*{self.ptr[0]} = {self.expr(self.ptr[1].ctype, 2)};")

    # ---- functions -------------------------------------------------------------

    def function(self, k):
        rt = self.pick(ALL_TYPES)
        pts = [self.pick(ALL_TYPES) for _ in range(self.r.randint(0, 4))]
        name = f"f{k}"
        params = ', '.join(f"{t} p{i}" for i, t in enumerate(pts)) or 'void'
        self.scope = [Var(f"p{i}", t) for i, t in enumerate(pts)]
        self.ptr = None
        self.has_la = False
        self.nctr = 0
        body = []
        self.out = body
        # locals, initialised from pure expressions of earlier names
        for j in range(self.r.randint(3, 6)):
            t = self.pick(ALL_TYPES)
            nm = f"v{j}"
            self.emit(1, f"{t} {nm} = {self.expr(t, 2)};")
            self.scope.append(Var(nm, t))
        self.emit(1, "int la[8] = {" + ', '.join(str(self.r.randint(-100, 100)) for _ in range(8)) + "};")
        self.has_la = True
        # one address-taken local
        target = self.pick(self.scope)
        pname = 'pv'
        self.emit(1, f"{target.ctype} *{pname} = &{target.name};")
        self.ptr = (pname, target)
        for _ in range(self.r.randint(6, 14)):
            self.stmt(1, 3, (False, False, 0))
        self.emit(1, f"return {self.expr(rt, 3)};")
        self.out = body
        self.funcs.append((name, rt, pts))
        head = f"static {rt} {name}({params}) {{"
        return [head] + body + ["}", ""]


GLOBALS = r'''#include <stdio.h>
#include <string.h>

static int g_i = 3;
static long g_l = -5;
static unsigned long g_ul = 7;
static double g_d = 1.5;
static float g_f = -0.25f;
static unsigned int g_arr[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static struct S { int a; unsigned char b; long c; double d; } g_s = {3, 200, -9L, 2.5};

static long fl_to_l(double x) { return x > -1.0e6 && x < 1.0e6 ? (long)x : 0; }
static unsigned long fl_to_ul(double x) { return x >= 0.0 && x < 1.0e6 ? (unsigned long)x : 0; }
/* NaNs print as one canonical pattern: the sign of a default NaN differs
   between x86 (negative) and aarch64 (positive). */
static unsigned long bits_d(double x) { unsigned long r; if (x != x) return 0x7ff8000000000000UL; memcpy(&r, &x, 8); return r; }
static unsigned long bits_f(float x) { unsigned int r; if (x != x) return 0x7fc00000UL; memcpy(&r, &x, 4); return r; }
'''


def main():
    seed = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    rnd = random.Random(seed)
    g = Gen(rnd)
    nfuncs = rnd.randint(3, 6)
    lines = [GLOBALS]
    for k in range(nfuncs):
        lines += g.function(k)
    # main: call each function with a few argument sets
    main_lines = ["int main(void) {"]
    for name, rt, pts in g.funcs:
        k = name[1:]
        for t in range(3):
            args = []
            for p in pts:
                if is_fp(p):
                    args.append(f"(({p})({t} * 0.5 - 0.75))")
                else:
                    args.append(f"(({p})({t} * 3 - 2 + {rnd.randint(-9, 60)}))")
            call = f"{name}({', '.join(args)})"
            if is_fp(rt):
                main_lines.append(f'  printf("{name}.{t} %lx\\n", bits_{"f" if rt == "float" else "d"}({call}));')
            else:
                main_lines.append(f'  printf("{name}.{t} %lx\\n", (unsigned long)({call}));')
    main_lines += [
        '  printf("gi %lx gl %lx gul %lx gd %lx gf %lx\\n", (unsigned long)g_i, (unsigned long)g_l,',
        '         g_ul, bits_d(g_d), bits_f(g_f));',
        '  { unsigned long s = 0; for (int i = 0; i < 16; i++) s = s * 31 + g_arr[i]; printf("arr %lx\\n", s); }',
        '  printf("s %lx %lx %lx %lx\\n", (unsigned long)g_s.a, (unsigned long)g_s.b,'
        ' (unsigned long)g_s.c, bits_d(g_s.d));',
        '  return 0;',
        '}',
    ]
    lines += main_lines
    sys.stdout.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
