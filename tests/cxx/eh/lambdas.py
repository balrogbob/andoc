#!/usr/bin/env python3
"""Random programs with nested lambdas, captures and exceptions:
lambdas.py [--count N] [--seed S]. Each is run by g++ and by andoc at -O0 and
-O2 with every point where a copy or a call may throw; the traces must agree.
Environment: ANDOC, ANDOC_RESOURCE_DIR, CXX."""
import argparse, os, random, subprocess, sys, tempfile

HEAD = r'''
extern "C" int printf(const char *, ...);
int live, steps, limit;
void step() { if (++steps == limit) { printf("throw at %d\n", steps); throw limit; } }
struct T {
  int v;
  T(int v) : v(v) { step(); live++; printf("+%d ", v); }
  T(const T &o) : v(o.v) { step(); live++; printf("c%d ", v); }
  T(T &&o) : v(o.v) { o.v = -1; live++; printf("m%d ", v); }
  ~T() { live--; printf("-%d ", v); }
};
struct P { int a, b; };
int id(int x) { step(); return x; }
'''

class Gen:
    def __init__(self, rnd):
        self.r = rnd
        self.n = 0

    def name(self):
        self.n += 1
        return f'n{self.n}'

    # An int expression over the visible variables: (name, kind).
    def expr(self, vars, this):
        r = self.r
        c = r.randrange(8)
        if vars and c < 5:
            n, k, w = r.choice(vars)
            return {'int': n, 'T': n + '.v', 'arr': f'{n}[{r.randrange(2)}]', 'P': n + '.b',
                    'Ts': f'{n}[{r.randrange(2)}].v'}[k]
        if this and c == 5:
            return 'mem'
        if c == 6:
            return f'id({r.randrange(9)})'
        return str(r.randrange(20))

    def captures(self, vars, this):
        """The capture list, and the variables in the body."""
        r = self.r
        mode = r.choice(['=', '&', ''])
        parts, out = [mode] if mode else [], []
        for n, k, w in vars:
            c = r.randrange(6)
            # A reference to a copy in a lambda that is not mutable stays constant.
            ref = 'cref' if w == 'no' else w
            copy = 'cref' if w == 'cref' else 'copy'
            if c == 0 and mode != '&':
                parts.append('&' + n); out.append((n, k, ref))
            elif c == 1 and mode != '=':
                parts.append(n); out.append((n, k, copy))
            elif c == 2 and k in ('int', 'T'):
                m = self.name()
                parts.append(f'{m} = {n}' if k == 'int' or r.randrange(2) else f'{m} = T({n}.v + 1)')
                out.append((m, k, 'copy'))
            elif c == 3 and k in ('int', 'T'):
                m = self.name()
                parts.append(f'&{m} = {n}'); out.append((m, k, ref))
            elif mode:
                out.append((n, k, ref if mode == '&' else copy))
        has_this = False
        if this:
            if mode:
                has_this = True
                if r.randrange(4) == 0:
                    parts.append('*this')
            elif r.randrange(2):
                has_this = True
                parts.append(r.choice(['this', '*this']))
        return '[' + ', '.join(parts) + ']', out, has_this

    def lam(self, vars, this, depth, ind):
        r = self.r
        cap, inner, has_this = self.captures(vars, this)
        mut = r.randrange(2)
        param = r.choice([None, 'int', 'T'])
        inner = [(n, k, 'no' if w == 'copy' and not mut else 'yes' if w == 'copy' else w) for n, k, w in inner]
        head = cap
        arg = ''
        if param:
            p = self.name()
            head += f'({param} {p})'
            inner.append((p, param, 'yes'))
            arg = str(r.randrange(9))
        else:
            head += '()'
        if mut:
            head += ' mutable'
        head += r.choice(['', ' -> int'])
        body = self.block(inner, has_this, depth - 1, ind + '  ')
        return f'{head} {{\n{body}{ind}  return ({self.expr(inner, has_this)}) + 0;\n{ind}}}', arg

    def block(self, vars, this, depth, ind):
        r = self.r
        vars = list(vars)
        s = ''
        for _ in range(r.randrange(1, 5)):
            c = r.randrange(11)
            if c == 0:
                n = self.name()
                s += f'{ind}int {n} = {self.expr(vars, this)};\n'
                vars.append((n, 'int', 'yes'))
            elif c in (1, 2):
                n = self.name()
                s += f'{ind}T {n}({self.expr(vars, this)});\n'
                vars.append((n, 'T', 'yes'))
            elif c == 3:
                n = self.name()
                k = r.choice(['arr', 'P', 'Ts'])
                t = {'arr': f'int {n}[2]', 'P': f'P {n}', 'Ts': f'T {n}[2]'}[k]
                s += f'{ind}{t} = {{{self.expr(vars, this)}, {self.expr(vars, this)}}};\n'
                vars.append((n, k, 'yes'))
            elif c == 4:
                w = [(n, k) for n, k, w in vars if w == 'yes' and k in ('int', 'T')]
                if w:
                    n, k = r.choice(w)
                    s += f'{ind}{n}{".v" if k == "T" else ""} += {self.expr(vars, this)};\n'
            elif c == 5 and depth > 0:
                s += f'{ind}try {{\n{self.block(vars, this, depth - 1, ind + "  ")}{ind}}} catch (int e) {{ printf("caught %d ", e); }}\n'
            elif c == 6 and depth > 0:
                i = self.name()
                s += f'{ind}for (int {i} = 0; {i} < 2; {i}++) {{\n{self.block(vars + [(i, "int", "no")], this, depth - 1, ind + "  ")}{ind}}}\n'
            elif depth > 0:
                body, arg = self.lam(vars, this, depth, ind)
                if r.randrange(3) == 0:
                    s += f'{ind}printf("=%d ", {body}({arg}));\n'
                else:
                    n = self.name()
                    s += f'{ind}auto {n} = {body};\n'
                    if r.randrange(3) == 0:
                        m = self.name()
                        s += f'{ind}auto {m} = {n};\n{ind}printf("=%d ", {m}({arg}));\n'
                    s += f'{ind}printf("=%d ", {n}({arg}));\n'
            else:
                s += f'{ind}printf("%d ", {self.expr(vars, this)});\n'
        return s

    def program(self):
        s = HEAD
        s += 'struct S {\n  int mem = 5;\n  T t{7};\n  void run(T a, int b, T &c) {\n'
        s += self.block([('a', 'T', 'yes'), ('b', 'int', 'yes'), ('c', 'T', 'yes')], True, 4, '    ')
        s += '  }\n};\nvoid run() {\n' + self.block([], False, 4, '  ') + '}\n'
        s += '''int main() {
  for (limit = 1; limit < 60; limit++) {
    steps = 0;
    try { S s; T t(3); s.run(T(1), 2, t); run(); } catch (int e) { printf("out %d ", e); }
    printf("live %d\\n", live);
    if (steps < limit) break;
  }
}
'''
        return s

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--count', type=int, default=30)
    ap.add_argument('--seed', type=int, default=1)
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
                if (got.returncode, got.stdout) != (want.returncode, want.stdout):
                    print(f'seed {seed} -O{o}: differs')
                    bad += 1
                    break
    print(f'lambdas: {a.count - bad} of {a.count} agree')
    sys.exit(bad != 0)

if __name__ == '__main__':
    main()
