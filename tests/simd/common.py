"""Generator and driver behind tests/simd/run.sh, for all architectures.

The functions to test, with their types, are read from gcc's own headers, after
the preprocessor. For each one a small C function is written that loads the
operands from a row of input, calls the intrinsic and stores the result. The
file is compiled twice, by gcc with its headers and by the compiler under test
with ours, and runtime.c compares the two.

A module for an architecture makes a subclass of Arch and calls main().
"""
import argparse
import concurrent.futures
import hashlib
import os
import random
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SLOTS = 5               # both as in runtime.h
OUT_SIZE = 128


class Fn:
    """An intrinsic: name, type of the result, and (type, name) of the parameters."""

    def __init__(self, name, ret, params, header):
        self.name, self.ret, self.params, self.header = name, ret, params, header

    def __repr__(self):
        return '%s %s(%s)' % (self.ret, self.name, ', '.join(' '.join(p) for p in self.params))


class Case:
    """The body of a test function and what it wants as input."""

    def __init__(self, name, body, kinds='i', rows=300, nan=0):
        self.name, self.body, self.kinds, self.rows, self.nan = name, body, kinds, rows, nan


class Arch:
    ref_cc = {'c': ['gcc'], 'c++': ['g++']}     # makes the expected results
    ref_flags = []
    cc_flags = []           # for the compiler under test
    link = ['gcc']
    run = []                # e.g. ['qemu-aarch64', '-L', '...']
    include = ''            # the #include lines of a test file
    source = 'include'      # directory of our headers as written by hand
    own = []                # our headers whose names are compared
    ref_headers = None      # regular expression of the reference headers to cover
    types = {}              # type: (letter of fill() in runtime.c, size)
    protos = {}             # name: Fn, for macros that stand for a function
    values = '$'            # regular expression of the macros that are numbers
    skip = {}               # name: why it has no test
    missing_ok = {}         # name: why we do not have it

    def imms(self, fn, i):
        """The values that parameter i, a constant, may have; None if it is not one."""
        return None

    def kind(self, fn, i):
        """The letter for parameter i."""
        return self.types[fn.params[i][0].rstrip('* ')][0]

    def nan(self, fn):
        """Element size of a result where one NaN is as good as another, or 0."""
        return 0

    def align(self, fn, i):
        """The alignment that pointer parameter i has to have."""
        return 1

    def constant(self, type, words):
        """An expression of a type from four 64-bit numbers; None if there is none."""
        return None

    def finish(self, obj):
        """Called for each object of the compiler under test."""

    def extra(self):
        """More cases, written by hand."""
        return []

    def shim(self, text):
        """Turns our header into one that gcc can compile."""
        return text


def normal(type):
    """A type as text, in one spelling and without const."""
    type = re.sub(r'\b(__extension__|extern|static|__inline|__inline__|inline|register|const|__const|volatile)\b', '', type)
    return re.sub(r'\s*\*\s*', '*', ' '.join(type.split()))


ATTR = r'__attribute__\s*\(\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)\)'


def parse_functions(text):
    """All inline functions in preprocessed text with line markers."""
    out = {}
    lines, marks, size = [], [(0, '')], 0
    for line in text.split('\n'):
        m = re.match(r'# \d+ "([^"]*)"', line)
        if m:
            marks.append((size, m.group(1)))
            continue
        line = re.sub(r'^#.*', '', line)
        lines.append(line)
        size += len(line) + 1
    text = re.sub(ATTR, lambda m: ' ' * len(m.group()), '\n'.join(lines))
    at = 0
    for m in re.finditer(r'\b(?:static|extern)\b([\w\s*]*?)\b(\w+)\s*\(([^(){};]*)\)\s*(?=\{)', text):
        head, name, args = m.groups()
        if 'inline' not in head:
            continue
        while at + 1 < len(marks) and marks[at + 1][0] <= m.start(2):
            at += 1
        params = []
        for a in args.split(','):
            a = normal(a)
            if a not in ('', 'void'):
                pm = re.match(r'(.*?)\s*(\w+)$', a) or re.match('(.*)()', a)
                params.append((pm.group(1), pm.group(2)))
        out[name] = Fn(name, normal(head), params, os.path.basename(marks[at][1]))
    return out


def capture(cmd, stdin=''):
    p = subprocess.run(cmd, input=stdin, capture_output=True, text=True)
    if p.returncode:
        sys.exit('%s\n%s' % (' '.join(cmd), p.stderr))
    return p.stdout


def reference(arch, cc):
    """The functions of the reference headers, and their macros with their headers
    and whether they take arguments."""
    text = capture(cc + arch.ref_flags + ['-O1', '-E', '-dD', '-xc', '-'], arch.include)
    fns = parse_functions(text)
    macros, header = {}, ''
    for line in text.split('\n'):
        m = re.match(r'# \d+ "([^"]*)"', line)
        if m:
            header = os.path.basename(m.group(1))
        m = re.match(r'#define (\w+)(\(?)', line)
        if m:
            macros[m.group(1)] = (header, bool(m.group(2)))
    if arch.ref_headers:
        want = re.compile(arch.ref_headers)
        fns = {k: v for k, v in fns.items() if want.fullmatch(v.header)}
        macros = {k: v for k, v in macros.items() if want.fullmatch(v[0])}
    return fns, macros


def own_names(arch, incdir):
    """The names that our headers define."""
    names = set()
    for h in arch.own:
        with open(os.path.join(incdir, h)) as f:
            text = f.read()
        names.update(re.findall(r'^\s*#\s*define\s+(\w+)', text, re.M))
        text = re.sub(r'^\s*#.*$', '', text.replace('\\\n', ' '), flags=re.M)
        names.update(re.findall(r'\b(\w+)\s*\([^(){};]*\)\s*\{', text))
    names.discard('return')
    return names


def literal(rng, kind):
    """Four 64-bit numbers for a constant operand."""
    f32 = [0x3f800000, 0xbf800000, 0x40490fdb, 0, 0x80000000, 0x7f800000, 0x4f000000, 0xc2f6e979, 0x3f000000]
    f64 = [0x3ff0000000000000, 0xc05ec00000000000, 0x400921fb54442d18, 0, 1 << 63, 0x7ff0000000000000,
           0x41e0000000000000, 0x3fe0000000000000]
    if kind == 'f':
        return [rng.choice(f32) | rng.choice(f32) << 32 for _ in range(4)]
    if kind == 'd':
        return [rng.choice(f64) for _ in range(4)]
    if kind in 'ne':
        return [rng.choice([0, 1, 5, 7, 15, 16, 31, 32, 63, 64])] + [0] * 3
    if kind in 'bwlq':
        bits = {'b': 8, 'w': 16, 'l': 32, 'q': 64}[kind]
        return [sum((rng.randrange(-bits - 1, bits + 2) & ((1 << bits) - 1)) << i for i in range(0, 64, bits))
                for _ in range(4)]
    bits = rng.choice([8, 16, 32, 64])
    top = 1 << (bits - 1)
    return [sum(rng.choice([0, 1, top, top - 1, 2 * top - 1, rng.getrandbits(bits)]) << i
                for i in range(0, 64, bits)) for _ in range(4)]


def make_cases(arch, fn, rng):
    """The cases of a function: operands from memory, and constant operands.
    None if it has a type that the module does not know."""
    load, args, kinds, imms, mems = [], [], '', [], []
    many = len(fn.params) > SLOTS
    for i, (type, _) in enumerate(fn.params):
        if many:            # the lanes of a vector: all from one slot
            if type not in arch.types:
                return None
            n = arch.types[type][1]
            load.append('%s v%d; memcpy(&v%d, in + %d, %d);' % (type, i, i, i * n, n))
            args.append('v%d' % i)
            kinds = arch.types[type][0]
            continue
        values = arch.imms(fn, i)
        if values is not None:
            imms.append((i, list(values)))
            args.append(None)
            continue
        slot = len(kinds) * 32
        if type.endswith('*'):
            # A copy of a slot, with a hole in front if it need not be aligned.
            # All of it is part of the result.
            a = arch.align(fn, i)
            hole = '0' if a >= 16 else 'row %% %d * %d' % (16 // a, a)
            load.append('ALIGNED unsigned char m%d[64]; memset(m%d, 0x5a, 64); memcpy(m%d + %s, in + %d, 32);'
                        % (i, i, i, hole, slot))
            args.append('(%s)(m%d + %s)' % (type, i, hole))
            mems.append(i)
        elif type in arch.types:
            load.append('%s v%d; memcpy(&v%d, in + %d, sizeof v%d);' % (type, i, i, slot, i))
            args.append('v%d' % i)
        else:
            return None
        try:
            kinds += arch.kind(fn, i)
        except KeyError:
            return None
    size = 0
    if fn.ret != 'void':
        if fn.ret not in arch.types:
            return None
        size = arch.types[fn.ret][1]
    if len(kinds) > SLOTS or size + 48 * len(mems) > OUT_SIZE:
        return None
    result = '' if fn.ret == 'void' else '%s r; ' % fn.ret
    store = '' if fn.ret == 'void' else ' memcpy(out, &r, sizeof r);'
    mem = ''.join(' memcpy(out + %d, m%d, 48);' % (size + 48 * k, i) for k, i in enumerate(mems))

    def call(argv):
        return ('' if fn.ret == 'void' else 'r = ') + '%s(%s)' % (fn.name, ', '.join(argv))

    combos = [[]]
    for _, values in imms:
        combos = [c + [v] for c in combos for v in values]

    # Constants are written as expressions that come apart if a macro has no
    # parentheses around its argument; the other operands too.
    def fill_imms(argv, combo):
        argv = list(argv)
        for (i, _), v in zip(imms, combo):
            argv[i] = '%d | %d' % (v & ~1, v & 1) if v >= 0 else '%d' % v
        return argv

    if imms:
        plain = ['row == ~0u ? %s : %s' % (a, a) if a and a[0] == 'v' else a for a in args]
        text = ['%s %sswitch (row %% %d) {' % (' '.join(load), result, len(combos))]
        for k, c in enumerate(combos):
            text.append('  %s: %s; break;' % ('default' if k == len(combos) - 1 else 'case %d' % k,
                                              call(fill_imms(plain, c))))
        body = '\n'.join(text) + '\n  }' + store + mem
    else:
        body = '%s %s%s;%s%s' % (' '.join(load), result, call(args), store, mem)
    cases = [Case(fn.name, body, kinds, max(300, 2 * len(combos)), arch.nan(fn))]

    if mems or fn.ret == 'void' or not any(args):
        return cases
    rows = 6
    text = []
    for k in range(rows):
        argv = [a and arch.constant(fn.params[i][0], literal(rng, arch.kind(fn, i))) for i, a in enumerate(args)]
        if any(a and not c for a, c in zip(args, argv)):
            return cases
        argv = [a and 'K(%s, %s)' % (fn.params[i][0], a) for i, a in enumerate(argv)]
        text.append('  %s: %s; break;' % ('default' if k == rows - 1 else 'case %d' % k,
                                          call(fill_imms(argv, rng.choice(combos)))))
    cases.append(Case(fn.name + '/const', '%sswitch (row) {\n%s\n  }%s' % (result, '\n'.join(text), store),
                      '', rows, arch.nan(fn)))
    return cases


HEAD = '''%s
#include <string.h>
#include "runtime.h"
#ifdef __cplusplus
extern "C" const Test TABLE[];
#endif
#define ALIGNED __attribute__((aligned(32)))
/* A constant operand. gcc folds some calls to other results than the
   instruction gives, so the reference does not get to see it. */
#ifdef REFERENCE
#define K(type, ...) __extension__({ type k = __VA_ARGS__; __asm__("" : "+m"(k)); k; })
#else
#define K(type, ...) (__VA_ARGS__)
#endif
'''


def write_batch(path, arch, cases):
    text = [HEAD % arch.include]
    for k, c in enumerate(cases):
        text.append('/* %s */\nstatic void t%d(const unsigned char *in, unsigned char *out, unsigned row) {\n'
                    '  (void)in; (void)row;\n  %s\n}\n' % (c.name, k, c.body))
    text.append('const Test TABLE[] = {')
    for k, c in enumerate(cases):
        text.append('  {"%s", t%d, "%s", %d, %d},' % (c.name, k, c.kinds, c.rows, c.nan))
    text.append('  {0, 0, 0, 0, 0}\n};\n')
    with open(path, 'w') as f:
        f.write('\n'.join(text))


class Runner:
    def __init__(self, arch, args, out):
        self.arch, self.args, self.out = arch, args, out
        self.broken = []        # (name, message)

    def compile(self, cmd, src, obj):
        p = subprocess.run(cmd + ['-w', '-I' + HERE, '-c', src, '-o', obj], capture_output=True, text=True,
                           errors='replace', timeout=300)
        return None if p.returncode == 0 else p.stderr.strip() or 'exit status %d' % p.returncode

    def batch(self, lang, opts, name, cases):
        """Compiles a batch both ways. If that fails, halves it until the
        functions that do not compile are alone. Returns names and objects."""
        table = 'batch_' + name
        src = os.path.join(self.out, name + ('.cc' if lang == 'c++' else '.c'))
        write_batch(src, self.arch, cases)
        ref = self.arch.ref_cc[lang] + self.arch.ref_flags + ['-O1', '-DREFERENCE', '-DTABLE=ref_' + table]
        with open(src) as f:
            key = hashlib.sha1((' '.join(ref) + f.read()).encode()).hexdigest()
        ref_obj = os.path.join(self.args.cache, key + '.o')
        if not os.path.exists(ref_obj):
            tmp = os.path.join(self.out, name + '.ref.o')
            err = self.compile(ref, src, tmp)
            if err:
                sys.exit('the reference compiler fails: ' + '\n'.join([l for l in err.split('\n') if 'error' in l][:3]))
            os.replace(tmp, ref_obj)
        obj = os.path.join(self.out, name + '.o')
        cc = (self.args.cxx if lang == 'c++' else self.args.cc).split()
        try:
            err = self.compile(cc + self.arch.cc_flags + self.args.shim_flags + opts.split()
                               + ['-DTABLE=new_' + table], src, obj)
        except subprocess.TimeoutExpired:
            err = 'the compiler does not end'
        if not err:
            self.arch.finish(obj)
            return [(table, ref_obj, obj)]
        if len(cases) == 1:
            self.broken.append((cases[0].name, err))
            return []
        if len(self.broken) > self.args.max_errors:
            return []
        half = len(cases) // 2
        return self.batch(lang, opts, name + 'a', cases[:half]) + self.batch(lang, opts, name + 'b', cases[half:])

    def run(self, lang, opts, cases):
        start = time.time()
        size = self.args.batch
        batches = [cases[i:i + size] for i in range(0, len(cases), size)]
        with concurrent.futures.ThreadPoolExecutor(self.args.jobs) as pool:
            jobs = [pool.submit(self.batch, lang, opts, 'b%02d' % i, b) for i, b in enumerate(batches)]
            objs = [o for j in jobs for o in j.result()]
        tables = os.path.join(self.out, 'tables.c')
        with open(tables, 'w') as f:
            f.write('#include "runtime.h"\n')
            for t, _, _ in objs:
                f.write('extern const Test ref_%s[], new_%s[];\n' % (t, t))
            f.write('const Tables tables[] = {%s {0, 0}};\n'
                    % ''.join('{ref_%s, new_%s}, ' % (t, t) for t, _, _ in objs))
        exe = os.path.join(self.out, 'simd.exe' if 'windows' in self.args.out else 'simd')
        capture(self.arch.link + ['-O1', '-I' + HERE, tables, os.path.join(HERE, 'runtime.c')]
                + [o for _, r, n in objs for o in (r, n)] + ['-o', exe])
        p = subprocess.run(self.arch.run + [exe], capture_output=True, text=True)
        print('== %s, %s' % (lang, opts or 'no options'))
        causes = {}             # message without the place: (first line, names)
        for name, err in self.broken:
            first = ([l for l in err.split('\n') if 'error' in l] or err.split('\n'))[0]
            causes.setdefault(re.sub(r'^\S*:\d+(:\d+)?:', '', first), (first, []))[1].append(name)
        for first, names in causes.values():
            print('DOES NOT COMPILE: %s\n    %s' % (' '.join(names), first.replace(ROOT + '/', '')))
        sys.stdout.write(p.stdout)
        if p.returncode not in (0, 1):
            print('the test program ended with status %d %s' % (p.returncode, p.stderr))
        print('%.1f s' % (time.time() - start), flush=True)
        return p.returncode == 0 and not self.broken


def main(arch, name):
    ap = argparse.ArgumentParser(prog='tests/simd/run.sh --arch ' + name, description=arch.__doc__)
    ap.add_argument('--cc', default=os.path.join(ROOT, 'andoc'), help='compiler under test for C')
    ap.add_argument('--cxx', help='for C++ (default: andoc++ beside andoc)')
    ap.add_argument('--opts', action='append', help='options of one run, as --opts=-O2; may be repeated (-O0 and -O2)')
    ap.add_argument('--lang', default='c,c++', help='c, c++ or c,c++')
    ap.add_argument('--shim', action='store_true', help='test our headers with gcc, __builtin_andoc_insn being an asm statement')
    ap.add_argument('--jobs', type=int, default=2)
    ap.add_argument('--batch', type=int, default=60, help='cases in one file')
    ap.add_argument('--max-errors', type=int, default=20, help='functions that do not compile before a batch is given up')
    ap.add_argument('--out', default=os.path.join(ROOT, 'tests/out/simd', name))
    ap.add_argument('--names', action='store_true', help='only compare the names with those of the reference headers')
    ap.add_argument('--list', action='store_true', help='only list what is tested')
    ap.add_argument('pattern', nargs='*', help='regular expressions of the functions to test')
    args = ap.parse_args()
    if args.cxx is None:
        args.cxx = re.sub(r'andoc$', 'andoc++', args.cc)
    args.cache = os.path.join(args.out, 'ref')
    os.makedirs(args.cache, exist_ok=True)
    args.shim_flags = []
    include = os.path.join(ROOT, arch.source)
    if args.shim:
        args.cc, args.cxx = (' '.join(arch.ref_cc[l] + arch.ref_flags) for l in ('c', 'c++'))
        d = os.path.join(args.out, 'shim')
        os.makedirs(d, exist_ok=True)
        for h in arch.own:
            with open(os.path.join(include, h)) as f, open(os.path.join(d, h), 'w') as g:
                g.write(arch.shim(f.read()))
        args.shim_flags = ['-isystem', d]

    fns, macros = reference(arch, arch.ref_cc['c'])
    ours = own_names(arch, include)
    fns.update({k: Fn(k, f.ret, f.params, macros[k][0]) for k, f in arch.protos.items() if k in macros and k not in fns})
    names = {k: v.header for k, v in fns.items()}
    names.update({k: v[0] for k, v in macros.items() if not re.search(r'_INCLUDED$|^__DISABLE_', k)})
    missing = [n for n in names if n not in ours]
    unexplained = [n for n in missing if n not in arch.missing_ok]
    print('%d names in the reference headers, %d missing, %d of them without a reason'
          % (len(names), len(missing), len(unexplained)))
    for n in unexplained:
        print('missing: %s (%s)' % (n, names[n]))
    if args.names:
        for n in missing:
            if n in arch.missing_ok:
                print('left out: %s: %s' % (n, arch.missing_ok[n]))
        print('ours only: ' + ' '.join(sorted(n for n in ours if n not in names)))
        return 1 if unexplained else 0

    rng = random.Random(1)
    cases, untested, extra = [], [], {}
    for c in arch.extra():
        extra.setdefault(c.name.split('/')[0], []).append(c)
    for n, fn in fns.items():
        if n not in ours or n in extra or n in arch.skip:
            continue
        cs = make_cases(arch, fn, rng)
        if cs is None:
            untested.append(repr(fn))
        else:
            cases += cs
    for n, cs in extra.items():
        if n not in arch.skip:
            cases += cs
    covered = {c.name.split('/')[0] for c in cases} | set(arch.skip) | set(fns)
    untested += sorted(n for n, m in macros.items() if m[1] and n in ours and n not in covered)
    # The values of the macros that are numbers.
    values = [n for n, m in macros.items() if not m[1] and n in ours and re.fullmatch(arch.values, n)]
    for k in range(0, len(values), 16):
        cases.append(Case('constants%d' % (k // 16), 'long long r[16] = {%s}; memcpy(out, r, 128);'
                          % ', '.join('(long long)(%s)' % n for n in values[k:k + 16]), '', 1))
    for u in untested:
        print('no test: ' + u)
    if args.pattern:
        cases = [c for c in cases if any(re.fullmatch(p, c.name.split('/')[0]) for p in args.pattern)]
    if args.list:
        for c in cases:
            print(c.name)
        return 0
    print('%d functions, %d cases' % (len({c.name.split('/')[0] for c in cases}), len(cases)), flush=True)
    ok = not untested
    for lang in args.lang.split(','):
        for opts in args.opts or ['-O0', '-O2']:
            d = os.path.join(args.out, re.sub(r'\W+', '_', lang.replace('+', 'x') + opts))
            os.makedirs(d, exist_ok=True)
            ok = Runner(arch, args, d).run(lang, opts, cases) and ok
    print('OK' if ok else 'FAILED')
    return 0 if ok else 1
