#!/usr/bin/env python3
"""Random programs whose destructors throw, compared with g++.

throwing.py [--count N] [--seed S]: variables, temporaries, arrays, members,
returned objects and exception objects of a class whose destructor throws now
and then (never while another exception is on its way), left by the end of the
block, break, continue, goto, return and exceptions. The programs print each
construction and destruction and count the objects.
"""
import argparse
import os
import random
import subprocess
import sys
import tempfile

HEAD = r'''
#include <stdio.h>
namespace std { int uncaught_exceptions() noexcept; }
static unsigned rng;
static unsigned rnd() { rng = rng * 1103515245u + 12345u; return rng >> 16; }
static int live, next_id;
struct T {
  int id, v;
  T(int v) : id(++next_id), v(v) { ++live; printf("+%d ", id); }
  T(const T &o) : id(++next_id), v(o.v) { ++live; printf("c%d<%d ", id, o.id); }
  T &operator=(const T &o) { v = o.v; return *this; }
  ~T() noexcept(false) {
    --live;
    printf("-%d ", id);
    if (rnd() % 6 == 0 && !std::uncaught_exceptions()) { printf("! "); throw v + 1; }
  }
  int get() const { return v; }
  T plus(int k) const { return T(v + k); }
};
struct Quiet { int id; Quiet(int) : id(++next_id) { ++live; printf("+q%d ", id); }
  Quiet(const Quiet &) : id(++next_id) { ++live; printf("cq%d ", id); } ~Quiet() { --live; printf("-q%d ", id); } };
struct M { T a; Quiet q; T b; M(int k) : a(k), q(k), b(k + 1) {} ~M() noexcept(false) { printf("~M "); } int get() const { return a.v + b.v; } };
struct D : T { M m; T c[2]; D(int k) : T(k), m(k), c{T(k), k + 2} {} };
static int maybe(int v) { if (rnd() % 9 == 0) { printf("throw "); throw v; } return v + 1; }
'''

class Gen:
    def __init__(self, r):
        self.r = r
        self.n = 0

    def name(self, p):
        self.n += 1
        return f'{p}{self.n}'

    def value(self, ints):
        r = self.r
        k = r.randrange(8)
        a = r.choice(ints) if ints else str(r.randrange(9))
        if k == 0: return f'maybe({a})'
        if k == 1: return f'T({a}).get()'
        if k == 2: return f'T({a}).plus({r.randrange(5)}).get()'
        if k == 3: return f'({a} % 2 ? T({a}).get() : maybe({r.randrange(9)}))'
        if k == 4 and self.funcs: return f'{r.choice(self.funcs)}({a}).get()'
        if k == 5: return f'({a} % 3 && T({r.randrange(4)}).get())'
        if k == 6: return f'(M({a}).get() + 1)'
        return a

    def block(self, depth, ints, ctx):
        r = self.r
        out = []
        ints = list(ints)
        for _ in range(r.randrange(1, 5)):
            k = r.randrange(17)
            if k <= 2:
                v = self.name('t')
                out.append(f'T {v}({self.value(ints)});')
                ints.append(f'{v}.v')
            elif k == 3:
                v = self.name('q')
                out.append(f'Quiet {v}(1);')
            elif k == 4:
                v = self.name('a')
                out.append(f'T {v}[3] = {{{self.value(ints)}, T(4), {self.value(ints)}}};')
                ints.append(f'{v}[1].v')
            elif k == 5:
                v = self.name(r.choice('md'))
                out.append(f'{"M" if v[0] == "m" else "D"} {v}({self.value(ints)});')
            elif k == 6:
                v = self.name('r')
                out.append(f'const T &{v} = T({self.value(ints)});')
                ints.append(f'{v}.v')
            elif k == 7:
                out.append(f'x += {self.value(ints)};')
            elif k == 8 and depth:
                out.append('{ ' + self.block(depth - 1, ints, ctx) + ' }')
            elif k == 9 and depth:
                i = self.name('i')
                lab = self.name('out')
                body = self.block(depth - 1, ints + [i], ctx + ['loop', lab])
                out.append(f'for (int {i} = 0; {i} < {r.randrange(1, 4)}; {i}++) {{ {body} }} {lab}: ;')
            elif k == 10 and depth:
                out.append(f'if ({self.value(ints)} % 2) {{ {self.block(depth - 1, ints, ctx)} }} else {{ {self.block(depth - 1, ints, ctx)} }}')
            elif k in (11, 12) and depth:
                e = self.name('e')
                h = r.choice([f'catch (int {e})', f'catch (int &{e})'])
                hs = f'{h} {{ printf("[%d] ", {e}); {self.block(depth - 1, ints + [e], ctx)} }}'
                if r.randrange(2):
                    f = self.name('f')
                    hs = f'catch ({r.choice(["", "const "])}T &{f}) {{ {self.block(depth - 1, ints + [f + ".v"], ctx)} }} ' + hs
                if r.randrange(3) == 0:
                    hs += f' catch (...) {{ printf("any "); {self.block(depth - 1, ints, ctx)} }}'
                out.append(f'try {{ {self.block(depth - 1, ints, ctx)} }} {hs}')
            elif k == 13 and ctx:
                j = r.choice(['break;', 'continue;'] + [f'goto {c};' for c in ctx if c != 'loop'])
                out.append(f'if ({self.value(ints)} % 3 == 0) {j}')
            elif k == 14:
                out.append(f'if (int y = {self.value(ints)}; y % 4 == 0) throw T(y);')
            elif k == 15:
                p = self.name('p')
                if r.randrange(2):
                    out.append(f'{{ int y = {self.value(ints)}; T *{p} = new T[2]{{y, 2}}; delete[] {p}; }}')
                else:
                    out.append(f'{{ int y = {self.value(ints)}; M *{p} = new M(y); delete {p}; }}')
            elif k == 16:
                l = self.name('l')
                out.append(f'{{ T z(3); auto {l} = [z, &x](int k) {{ T y(k); x += y.v + z.v; }}; {l}({self.value(ints)}); }}')
        return '\n'.join(out)

    def program(self):
        self.funcs = []
        s = HEAD
        for i in range(3):
            f = f'fn{i}'
            # The result is made where nothing else is left to destroy: g++
            # destroys it later than the standard says.
            body = self.block(3, ['x'], [])
            s += f'static T {f}(int x) {{\n{{ {body} }}\nreturn T(x % 100); }}\n'
            self.funcs.append(f)
        s += 'static void run(int x) {\n' + self.block(4, ['x'], []) + '\n}\n'
        s += '''int main() {
  setvbuf(stdout, NULL, _IONBF, 0);
  for (int i = 0; i < 60; i++) {
    rng = i * 77 + 1; next_id = live = 0;
    try { run(i); } catch (int e) { printf("got %d", e); } catch (T &t) { t.v = 0; printf("got T"); }
    printf(" live %d\\n", live);
  }
}
'''
        return s

# Operands of throw and of new are plain variables: when the destructor of a
# temporary in them throws, g++ calls terminate for throw and destroys the new
# array. This compiler and clang++ do neither.
#
# When an exception passes, g++ destroys what an initialization has made after
# the temporaries. The standard's order is that of the construction, reversed.
def normal(out):
    lines = []
    for line in out.decode().split('\n'):
        words, run, passed = [], [], False
        for w in line.split():
            if w[0] in '-~':
                run.append(w)
                continue
            words += sorted(run) if passed else run
            run = []
            passed |= w in ('!', 'throw')
            words.append(w)
        lines.append(words + (sorted(run) if passed else run))
    return lines

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--count', type=int, default=30)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--keep', help='write the program here')
    a = ap.parse_args()
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
    andoc = os.environ.get('ANDOC', root + '/andoc')
    cxx = os.environ.get('CXX', 'g++')
    env = dict(os.environ)
    env.setdefault('ANDOC_RESOURCE_DIR', root)
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        src = d + '/t.cpp'
        for seed in range(a.seed, a.seed + a.count):
            text = Gen(random.Random(seed)).program()
            open(src, 'w').write(text)
            if a.keep:
                open(a.keep, 'w').write(text)
            p = subprocess.run([cxx, '-w', '-std=c++17', src, '-o', d + '/ref'], capture_output=True, text=True)
            if p.returncode:
                print(f'seed {seed}: {cxx} refuses it: {p.stderr[:600]}')
                bad += 1
                continue
            want = subprocess.run([d + '/ref'], capture_output=True, timeout=20)
            for o in '02':
                p = subprocess.run([andoc, '-nostdinc++', '-w', '-std=c++17', '-O' + o, '-c', src, '-o', d + '/t.o'], capture_output=True, text=True, env=env)
                if p.returncode == 0:
                    p = subprocess.run([cxx, d + '/t.o', '-o', d + '/t'], capture_output=True, text=True)
                if p.returncode:
                    print(f'seed {seed} -O{o}: {p.stderr[:600]}')
                    bad += 1
                    break
                got = subprocess.run([d + '/t'], capture_output=True, timeout=20)
                if got.returncode != want.returncode or normal(got.stdout) != normal(want.stdout):
                    print(f'seed {seed} -O{o}: differs ({want.returncode}, {got.returncode})')
                    for w, g in zip(normal(want.stdout), normal(got.stdout)):
                        if w != g:
                            print('  want', ' '.join(w)[-300:], '\n  got ', ' '.join(g)[-300:])
                            break
                    bad += 1
                    break
    print(f'throwing destructors: {a.count - bad} of {a.count} agree')
    sys.exit(bad != 0)

if __name__ == '__main__':
    main()
