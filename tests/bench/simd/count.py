#!/usr/bin/env python3
"""Instructions that the loops execute on arm64: andoc -O2 against gcc -O2.

  tests/bench/simd/count.py [--cc "andoc and options"] [--show] [name...]

Time under qemu says little about a processor, so this counts instructions.
qemu writes one line for each instruction executed in the loop's own object
file; what one pass takes is the difference between two passes and one, which
leaves setup() out. "hottest" is the group of instructions with the largest
share: how many there are, and how often each runs in a pass. --show prints
them.
Environment: ANDOC, REF_CC, OUT_BASE.
"""
import collections
import os
import re
import shlex
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
NAMES = ['find', 'xxh3', 'floats', 'hex', 'checksum', 'matrix', 'gnu']
TRACE = re.compile(r'\[[0-9a-f]+/([0-9a-f]+)/')

DRIVER = '''#include "bench.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
  uint64_t r = 0;
  setup();
  for (int i = atoi(argv[1]); i > 0; i--)
    r = run();
  printf("%016" PRIx64 "\\n", r);
  return argc != 2;
}
'''


def output(*cmd):
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, text=True).stdout


def code_range(obj, exe):
    """Addresses in exe of the functions that obj defines."""
    own = {l.split()[-1] for l in output('aarch64-linux-gnu-nm', '--defined-only', obj).splitlines()
           if l.split()[1] in 'tT' and not l.split()[-1].startswith('$')}
    lo, hi = 1 << 64, 0
    # Static functions of the C library may have the same names: only the
    # file's own symbols, which follow its FILE symbol, or global ones count.
    current = None
    for line in output('aarch64-linux-gnu-readelf', '-sW', exe).splitlines():
        f = line.split()
        if len(f) < 8 or not f[0].endswith(':'):
            continue
        if f[3] == 'FILE':
            current = os.path.basename(f[7])
        elif f[3] == 'FUNC' and f[7] in own and (f[4] == 'GLOBAL' or current == base_name(obj)):
            size = int(f[2], 0)
            lo, hi = min(lo, int(f[1], 16)), max(hi, int(f[1], 16) + size)
    return lo, hi


def base_name(obj):
    return os.path.basename(obj).split('.')[0] + '.c'


def trace(exe, lo, hi, passes):
    p = subprocess.Popen(['qemu-aarch64', '-one-insn-per-tb', '-d', 'exec,nochain', '-dfilter',
                          '%#x..%#x' % (lo, hi - 1), exe, str(passes)],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    n = collections.Counter()
    for line in p.stderr:
        m = TRACE.search(line)
        if m:
            n[int(m.group(1), 16)] += 1
    result = p.stdout.read().strip()
    if p.wait():
        sys.exit('%s: exit status %d' % (exe, p.returncode))
    return n, result


def measure(cc, name, tag, out, ref):
    obj, exe = '%s/%s.%s.o' % (out, name, tag), '%s/%s.%s' % (out, name, tag)
    subprocess.run(cc + ['-c', '%s/%s.c' % (HERE, name), '-o', obj], check=True)
    subprocess.run(ref + ['-static', '-no-pie', out + '/driver.o', obj, '-o', exe], check=True)
    lo, hi = code_range(obj, exe)
    one, _ = trace(exe, lo, hi, 1)
    two, result = trace(exe, lo, hi, 2)
    two.subtract(one)
    groups = collections.defaultdict(list)
    for pc, n in two.items():
        if n > 0:
            groups[n].append(pc)
    times = max(groups, key=lambda n: n * len(groups[n]))
    return sum(two.values()), sorted(groups[times]), times, result, exe


def show(exe, pcs):
    want = {'%x' % p for p in pcs}
    for line in output('aarch64-linux-gnu-objdump', '-d', '--no-show-raw-insn', exe).splitlines():
        if line.split(':')[0].strip() in want:
            print('    ' + line.strip())


def main():
    args = sys.argv[1:]
    showing = '--show' in args
    args = [a for a in args if a != '--show']
    os.environ.setdefault('ANDOC_RESOURCE_DIR', ROOT)
    cc = [os.environ.get('ANDOC', ROOT + '/andoc'), '--target=aarch64-linux-gnu', '-O2']
    if '--cc' in args:
        i = args.index('--cc')
        cc = shlex.split(args[i + 1])
        del args[i:i + 2]
    ref = shlex.split(os.environ.get('REF_CC', 'aarch64-linux-gnu-gcc'))
    out = os.environ.get('OUT_BASE', ROOT + '/tests/out/bench-simd') + '/count'
    os.makedirs(out, exist_ok=True)
    with open(out + '/driver.c', 'w') as f:
        f.write(DRIVER)
    subprocess.run(ref + ['-O2', '-I' + HERE, '-c', out + '/driver.c', '-o', out + '/driver.o'], check=True)
    print('%-10s %10s %10s %7s   %-14s %s' % ('loop', 'gcc', 'andoc', 'ratio', 'hottest: gcc', 'andoc'))
    bad = 0
    for name in args or NAMES:
        g = measure(ref + ['-O2', '-march=armv8-a+crc'], name, 'gcc', out, ref)
        a = measure(cc, name, 'andoc', out, ref)
        wrong = g[3] != a[3]
        bad |= wrong
        print('%-10s %10d %10d %7.2f   %-14s %s%s' % (
            name, g[0], a[0], a[0] / g[0], '%d x %d' % (len(g[1]), g[2]), '%d x %d' % (len(a[1]), a[2]),
            '  WRONG RESULT' if wrong else ''))
        if showing:
            for who, m in ('gcc', g), ('andoc', a):
                print('  ' + who)
                show(m[4], m[1])
    return bad


if __name__ == '__main__':
    sys.exit(main())
