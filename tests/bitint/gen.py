#!/usr/bin/env python3
"""Random _BitInt programs with results computed by Python integers.

    gen.py SEED CASES [MAXWIDTH]  > test.c

Each case is a random expression over operands of random integer and floating
types (bit-precise ones of odd widths most often). The generator evaluates it
with the C23 rules, so it knows the exact result, and avoids undefined
behaviour: a signed operation that would overflow is done on operands cast to
unsigned types. Every case is run with operands in memory of several kinds and
as function arguments, and again as a constant expression in a static
initializer. Results are compared byte by byte with the expected value, so a
wrong literal, conversion or comparison cannot hide itself.
"""
import random
import struct
import sys

seed, ncases = int(sys.argv[1]), int(sys.argv[2])
maxw = int(sys.argv[3]) if len(sys.argv) > 3 else 700
R = random.Random(seed)


class T:
    """An arithmetic type: kind 'bit', 'std' or 'fp'."""

    def __init__(self, kind, name, width, signed, rank=0):
        self.kind, self.name, self.width, self.signed, self.rank = kind, name, width, signed, rank

    def wrap(self, v):
        v &= (1 << self.width) - 1
        if self.signed and v >> (self.width - 1):
            v -= 1 << self.width
        return v

    def fits(self, v):
        return self.wrap(v) == v

    def __eq__(self, o):
        return self.name == o.name


def bit(w, signed):
    return T('bit', '_BitInt(%d)' % w if signed else 'unsigned _BitInt(%d)' % w, w, signed)


INT = T('std', 'int', 32, True, 3)
UINT = T('std', 'unsigned int', 32, False, 3)
STD = [T('std', 'signed char', 8, True, 1), T('std', 'unsigned char', 8, False, 1),
       T('std', 'short', 16, True, 2), T('std', 'unsigned short', 16, False, 2), INT, UINT,
       T('std', 'long long', 64, True, 5), T('std', 'unsigned long long', 64, False, 5),
       T('std', '__int128', 128, True, 6), T('std', 'unsigned __int128', 128, False, 6)]
FLOAT, DOUBLE = T('fp', 'float', 24, True), T('fp', 'double', 53, True)
BOOL = T('std', '_Bool', 1, False, 0)


def unsigned_of(t):
    if t.kind == 'bit':
        return bit(t.width, False)
    return next(x for x in STD if x.width == t.width and not x.signed)


def rand_width():
    k = R.random()
    if k < .3:
        return R.randint(2, 64)
    if k < .55:
        return R.randint(65, 130)
    if k < .65:
        return R.choice([w for w in (8, 16, 32, 63, 64, 65, 127, 128, 129, 191, 192, 193, 255, 256, 257, 320, 512, 513)
                         if w <= maxw])
    return R.randint(2, maxw)


def rand_type(fp=False):
    k = R.random()
    if fp and k < .1:
        return R.choice([FLOAT, DOUBLE])
    if k < .3:
        return R.choice(STD)
    if k < .33:
        return BOOL
    return bit(rand_width(), R.random() < .5)


def rand_value(t):
    if t.kind == 'fp':
        v = R.choice([0, 1, -1, 2.5, -0.75, 12345678.0, 1e15, -3e9, 2.0 ** 60, 2.0 ** 100, R.uniform(-1e6, 1e6)])
        return struct.unpack('f', struct.pack('f', v))[0] if t.width == 24 else float(v)
    w = t.width
    k = R.random()
    if k < .15:
        v = R.randint(0, 9)
    elif k < .25:
        v = -R.randint(1, 9)
    elif k < .4:
        v = (1 << R.randint(0, w - 1)) + R.randint(-1, 1)
    elif k < .5:
        v = (1 << w - 1) - R.randint(0, 2)
    elif k < .55:
        v = 1 << w - 1
    elif k < .75:   # runs of ones and zeros: carries, and quotient corrections
        v = 0
        for _ in range(R.randint(1, 5)):
            a, b = R.randint(0, w), R.randint(0, w)
            v ^= (1 << max(a, b)) - (1 << min(a, b))
    elif k < .9:
        v = R.getrandbits(R.randint(1, w))
    else:
        v = R.getrandbits(w)
    return t.wrap(v)


def lit(v, t):
    """A constant expression of type t."""
    if t.kind == 'fp':
        return '(%s)%s' % (t.name, v.hex())
    s = R.choice(['%d', '0x%x', '0x%X', '0b%s', '0%o'])
    m = abs(v)
    d = '0b' + bin(m)[2:] if s == '0b%s' else s % m
    d += R.choice(['wb', 'WB'] if v < 0 or R.random() < .5 else ['uwb', 'uWB', 'wbu', 'WBU'])
    return '((%s)%s%s)' % (t.name, '-' if v < 0 else '', d)


def promote(t):
    return INT if t.kind == 'std' and (t.width < 32) else t


def common(a, b):
    if 'fp' in (a.kind, b.kind):
        return max((x for x in (a, b) if x.kind == 'fp'), key=lambda x: x.width)
    a, b = promote(a), promote(b)
    if a.width != b.width:
        return a if a.width > b.width else b
    r = a if b.kind == 'bit' else b if a.kind == 'bit' else max((a, b), key=lambda x: x.rank)
    return r if a.signed and b.signed or not r.signed else unsigned_of(r)


FMAX = {24: 3.4e38, 53: 1.7e308}


def to_fp(v, t):
    if t.width == 53:
        try:
            return float(v)
        except OverflowError:
            return None
    # round an integer or double once to 24 bits
    if isinstance(v, int):
        n = abs(v).bit_length() - 24
        if n > 0:
            q, r = abs(v) >> n, abs(v) & ((1 << n) - 1)
            half = 1 << (n - 1)
            q += r > half or (r == half and q & 1)
            v = (q << n) * (1 if v > 0 else -1)
        if abs(v) >= 1 << 128:
            return None
    try:
        return struct.unpack('f', struct.pack('f', v))[0]
    except OverflowError:
        return None


def convert(v, f, t):
    """The value v of type f converted to t, or None if undefined."""
    if t.kind == 'fp':
        return to_fp(v, t)
    if t is BOOL:
        return int(v != 0)
    if f.kind == 'fp':
        v = int(v)
        return v if t.fits(v) else None
    return t.wrap(v)


class E:
    def __init__(self, text, const, t, v):
        self.text, self.const, self.t, self.v = text, const, t, v


def cast(e, t):
    v = convert(e.v, e.t, t)
    return None if v is None else E('(%s)%s' % (t.name, e.text), '(%s)%s' % (t.name, e.const), t, v)


def tdiv(a, b):
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


def binary(op, a, b):
    if op in ('<<', '>>'):
        t = promote(a.t)
        if a.t.kind == 'fp' or b.t.kind == 'fp':
            return None
        x, y = a.v, b.v
        if not 0 <= y < t.width:
            y = R.choice([0, 1, t.width // 2, t.width - 1, R.randint(0, t.width - 1)])
            bt = R.choice([x for x in STD if x.fits(y)] + [bit(max(y.bit_length() + 1, 2), True)])
            b = E(lit(y, bt), lit(y, bt), bt, y)
            if R.random() < .5:   # a count the compiler does not know
                b = E('(%s)(%s + zero)' % (bt.name, b.text), b.const, bt, y)
        if op == '<<':
            v = x << y
            if t.signed and not (x >= 0 and t.fits(v)):
                return binary(op, cast(a, unsigned_of(t)), b)
            v = t.wrap(v)
        else:
            v = x >> y
        return E('(%s %s %s)' % (a.text, op, b.text), '(%s %s %s)' % (a.const, op, b.const), t, v)
    t = common(a.t, b.t)
    x, y = convert(a.v, a.t, t), convert(b.v, b.t, t)
    if x is None or y is None:
        return None
    if op in ('<', '<=', '>', '>=', '==', '!='):
        v = int({'<': x < y, '<=': x <= y, '>': x > y, '>=': x >= y, '==': x == y, '!=': x != y}[op])
        t = INT
    elif t.kind == 'fp':
        if op in '%&|^' or op == '/' or t.width == 24:
            return None   # results that depend on how a constant is rounded
        v = {'+': lambda: x + y, '-': lambda: x - y, '*': lambda: x * y}[op]()
        if abs(v) > FMAX[53]:
            return None
    else:
        if op in '/%' and y == 0:
            return None
        v = {'+': lambda: x + y, '-': lambda: x - y, '*': lambda: x * y, '/': lambda: tdiv(x, y),
             '%': lambda: x - tdiv(x, y) * y, '&': lambda: x & y, '|': lambda: x | y,
             '^': lambda: x ^ y}[op]()
        if not t.fits(v):
            if t.signed:
                u = unsigned_of(t)
                return binary(op, cast(a, u), cast(b, u))
            v = t.wrap(v)
    return E('(%s %s %s)' % (a.text, op, b.text), '(%s %s %s)' % (a.const, op, b.const), t, v)


def unary(op, a):
    if a.t.kind == 'fp':
        return None if op == '~' else E('(-%s)' % a.text, '(-%s)' % a.const, a.t, -a.v)
    t = promote(a.t)
    v = -a.v if op == '-' else ~a.v
    if not t.fits(v):
        if t.signed:
            return unary(op, cast(a, unsigned_of(t)))
        v = t.wrap(v)
    return E('(%s%s)' % (op, a.text), '(%s%s)' % (op, a.const), t, v)


def tree(leaves, depth):
    if depth == 0 or R.random() < .15:
        return R.choice(leaves)
    for _ in range(20):
        k = R.random()
        if k < .7:
            op = R.choice(['+', '-', '*', '/', '%', '&', '|', '^', '<<', '>>', '+', '-', '*', '/', '%',
                           '<', '<=', '>', '>=', '==', '!='])
            e = binary(op, tree(leaves, depth - 1), tree(leaves, depth - 1))
        elif k < .8:
            e = unary(R.choice('-~'), tree(leaves, depth - 1))
        elif k < .85:
            a = tree(leaves, depth - 1)
            e = E('(!%s)' % a.text, '(!%s)' % a.const, INT, int(a.v == 0))
        elif k < .9:
            c, a, b = (tree(leaves, depth - 1) for _ in range(3))
            t = common(a.t, b.t)
            v = convert((a if c.v != 0 else b).v, (a if c.v != 0 else b).t, t)
            e = None if v is None else E('(%s ? %s : %s)' % (c.text, a.text, b.text),
                                         '(%s ? %s : %s)' % (c.const, a.const, b.const), t, v)
        else:
            e = cast(tree(leaves, depth - 1), rand_type(True))
            if e:
                e = E('(%s)' % e.text, '(%s)' % e.const, e.t, e.v)
        if e:
            return e
    return R.choice(leaves)


def bytes_of(v, t):
    if t.kind == 'fp':
        return struct.pack('<f' if t.width == 24 else '<d', v)
    n = (t.width + 7) // 8
    return (v & ((1 << 8 * n) - 1)).to_bytes(n, 'little')


print('''/* generated by tests/bitint/gen.py %d %d %d */
#include <stdio.h>
#include <string.h>
static int failures;
static volatile int vzero;
static void check(int id, const char *how, const void *p, const char *want, int bits) {
    const unsigned char *a = p, *b = (const unsigned char *)want;
    int n = bits / 8, bad = memcmp(a, b, n) != 0;
    if (bits %% 8)
        bad |= ((a[n] ^ b[n]) & ((1 << bits %% 8) - 1)) != 0;
    if (!bad)
        return;
    failures++;
    printf("case %%d (%%s): got ", id, how);
    for (int i = (bits + 7) / 8 - 1; i >= 0; i--) printf("%%02x", a[i]);
    printf(" want ");
    for (int i = (bits + 7) / 8 - 1; i >= 0; i--) printf("%%02x", b[i]);
    printf("\\n");
}''' % (seed, ncases, maxw))

OPS = ['+', '-', '*', '/', '%', '&', '|', '^', '<<', '>>']
for i in range(ncases):
    n = R.randint(1, 4)
    vals = []
    leaves = []
    for j in range(n):
        t = rand_type(True)
        v = rand_value(t)
        vals.append((t, v))
        leaves.append(E('v%d' % j, lit(v, t), t, v))
    e = tree(leaves, R.randint(1, 4))
    if abs(e.v) != abs(e.v) or e.t.kind == 'fp' and e.v == 0:
        e = leaves[0]
    want = '"%s"' % ''.join('\\x%02x' % c for c in bytes_of(e.v, e.t))
    bits = {24: 32, 53: 64}[e.t.width] if e.t.kind == 'fp' else e.t.width
    rt = e.t.name
    if e.t.width == 1:
        bits = 8
    print('/* %d */' % i)
    print('struct S%d { char pad; %s } s%d = { 1, %s };' % (
        i, ' '.join('%s v%d;' % (t.name, j) for j, (t, v) in enumerate(vals)), i,
        ', '.join(lit(v, t) for t, v in vals)))
    print('%s f%d(%s, int zero) { return %s; }' % (
        rt, i, ', '.join('%s v%d' % (t.name, j) for j, (t, v) in enumerate(vals)), e.text))
    print('static %s k%d = %s;' % (rt, i, e.const))
    print('static void t%d(void) {' % i)
    print('  int zero = vzero; struct S%d *p = &s%d; %s r;' % (i, i, rt))
    print('  r = f%d(%s, zero); check(%d, "call", &r, %s, %d);' % (
        i, ', '.join('p->v%d' % j for j in range(n)), i, want, bits))
    print('  check(%d, "static", &k%d, %s, %d);' % (i, i, want, bits))
    print('  %s x;' % rt)
    print('  { %s x = %s; r = x; }' % (rt, '%s' % __import__('re').sub(r'\bv(\d)\b', r'p->v\1', e.text)))
    print('  check(%d, "member", &r, %s, %d);' % (i, want, bits))
    # compound assignment and ++/-- on the first operand
    t, v = vals[0]
    if t.kind != 'fp':
        for _ in range(3):
            op = R.choice(OPS)
            b = R.choice(leaves)
            x = binary(op, leaves[0], b)
            if x is None or x.text != '(%s %s %s)' % ('v0', op, b.text):
                continue
            y = convert(x.v, x.t, t)
            if y is None:
                continue
            print('  { %s y = p->v0, z = y; z = (y %s= p->%s); check(%d, "%s=", &y, "%s", %d); check(%d, "%s= value", &z, "%s", %d); }' % (
                t.name, op, b.text, i, op.replace('%', '%%'), ''.join('\\x%02x' % c for c in bytes_of(y, t)),
                max(t.width, 8 if t is BOOL else 0),
                i, op.replace('%', '%%'), ''.join('\\x%02x' % c for c in bytes_of(y, t)),
                max(t.width, 8 if t is BOOL else 0)))
            break
        if t is not BOOL:
            for pre, d in (('++', 1), ('--', -1)):
                if t.signed and not t.fits(v + d):
                    continue
                y = ''.join('\\x%02x' % c for c in bytes_of(t.wrap(v + d), t))
                o = ''.join('\\x%02x' % c for c in bytes_of(v, t))
                print('  { %s y = p->v0, z = y%s; check(%d, "post%s", &y, "%s", %d); check(%d, "post%s value", &z, "%s", %d); }' % (
                    t.name, pre, i, pre, y, t.width, i, pre, o, t.width))
                print('  { %s z = %sp->v0; check(%d, "pre%s", &p->v0, "%s", %d); check(%d, "pre%s value", &z, "%s", %d); p->v0 = %s; }' % (
                    t.name, pre, i, pre, y, t.width, i, pre, y, t.width, lit(v, t)))
    # a bit-field of the first operand's type, if it is an integer type
    if t.kind == 'bit' or (t.kind == 'std' and t.width <= 64 and t is not BOOL):
        w = R.randint(1, t.width)
        ft = T('x', '', w, t.signed)
        pw = R.randint(1, 31)
        fv = ft.wrap(v)
        want = ''.join('\\x%02x' % c for c in bytes_of(fv, t))
        print('  { struct { unsigned pre : %d; %s f : %d; unsigned post : 5; } b = { 0, 0, 21 }, c = { .f = p->v0 };' % (pw, t.name, w))
        print('    static struct { unsigned pre : %d; %s f : %d; unsigned post : 5; } d = { 0, %s, 21 };' % (pw, t.name, w, lit(v, t)))
        print('    r = 0; %s y = (b.f = p->v0); check(%d, "field value", &y, "%s", %d);' % (t.name, i, want, t.width))
        print('    y = b.f; check(%d, "field", &y, "%s", %d); y = c.f; check(%d, "field init", &y, "%s", %d);' % (i, want, t.width, i, want, t.width))
        print('    y = d.f; check(%d, "static field", &y, "%s", %d);' % (i, want, t.width))
        print('    if (b.post != 21 || d.post != 21 || b.pre || d.pre) { failures++; printf("case %d: field neighbours\\n"); } }' % i)
    print('  (void)x;')
    print('}')
print('int main(void) {')
for i in range(ncases):
    print('  t%d();' % i)
print('  if (failures) { printf("%d failures\\n", failures); return 1; }')
print('  printf("OK\\n"); return 0;\n}')
