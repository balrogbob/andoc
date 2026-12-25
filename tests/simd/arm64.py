"""arm64 part of tests/simd: every function of <arm_neon.h>, under qemu."""
import os
import random
import re
import subprocess
import sys
import zlib

import common
from common import Case

sys.path.insert(0, os.path.join(common.ROOT, 'tools'))
import gen_arm_neon as neon

LETTER = {'f16': 'h', 'bf16': 'h', 'f32': 'f', 'f64': 'd'}
COUNTS = {8: 'b', 16: 'w', 32: 'l', 64: 'q'}
# These only move elements, so that every bit of a NaN has to stay.
MOVES = re.compile(r'v(ld|st|get|set|dup|mov|copy|create|combine|reinterpret|ext|zip|uzp|trn|rev|bsl|neg|abs)\w*')


class Internal(dict):
    """The names that gcc's header has for itself."""

    def __missing__(self, name):
        return 'not a name of ACLE'

    def __contains__(self, name):
        return name.startswith('_')


def values(imm):
    return list(range(imm.lo, imm.hi + 1))


class Arm64(common.Arch):
    __doc__ = __doc__
    ref_cc = {'c': ['aarch64-linux-gnu-gcc'], 'c++': ['aarch64-linux-gnu-gcc', '-xc']}   # often without g++
    ref_flags = ['-march=armv8.6-a+crypto+sha3+sm4+fp16+fp16fml+bf16+i8mm', '-ffp-contract=off',
                 '-I' + common.HERE]
    cc_flags = ['--target=aarch64-linux-gnu']
    link = ['aarch64-linux-gnu-gcc', '-static']
    run = ['qemu-aarch64']
    include = '#include <arm_neon.h>\n#include "arm64_ref.h"'
    own = ['arm_neon.h']
    ref_headers = r'arm_neon\.h|arm_fp16\.h'
    missing_ok = Internal()

    def functions(self):
        return [f for f in neon.fns.values() if f.name in self.names]

    def extra(self):
        rng = random.Random(1)
        out = []
        for f in self.functions():
            out += self.cases(f, rng)
        return out

    def letter(self, f, t, i):
        """What the operand of a type gets as input."""
        e = getattr(t, 'e', None)
        if re.match(r'vq?r?shl[bhsdq]?_[su]\d+$', f.name) and i == 1:
            return COUNTS[e.bits]
        return LETTER.get(e.name, 'i') if e else 'i'

    def cases(self, f, rng):
        load, args, consts, kinds, imms, mem = [], [], [], '', [], 0
        for i, (t, _) in enumerate(f.params):
            if isinstance(t, neon.Imm):
                imms.append((i, values(t)))
                args.append(None)
                consts.append(None)
                continue
            slot = len(kinds) * 32
            if t.pointer:
                # As aligned as an element, and no more in most rows. All of it is a part of the result.
                a = 16 if 'p128' in f.name else t.e.bytes
                load.append('ALIGNED unsigned char m[96]; memset(m, 0x5a, 96); memcpy(m + row %% %d * %d, in + %d, 64);'
                            % (16 // a, a, slot))
                args.append('(%s)(m + row %% %d * %d)' % (t.c, 16 // a, a))
                kinds += self.letter(f, t, i) * 2
                mem = 80
                continue
            load.append('%s v%d; memcpy(&v%d, in + %d, sizeof v%d);' % (t.c, i, i, slot, i))
            args.append('v%d' % i)
            letter = self.letter(f, t, i)
            kinds += letter * ((t.bytes + 31) // 32)
            consts.append(self.literal(t, common.literal(rng, letter)))
        void = f.ret is neon.VOID
        result = '' if void else '%s r; ' % f.ret.c
        store = ' memcpy(out, m, %d);' % mem if void else ' memcpy(out, &r, sizeof r);'
        nan = 0
        if not void and getattr(getattr(f.ret, 'e', None), 'fp', False) and not MOVES.fullmatch(f.name):
            nan = f.ret.e.bytes

        def call(argv):
            return ('' if void else 'r = ') + '%s(%s)' % (f.name, ', '.join(argv))

        combos = [[]]
        for _, vs in imms:
            combos = [c + [v] for c in combos for v in vs]
        if len(combos) > 64:
            combos = rng.sample(combos, 64)

        # Constants are written as expressions that come apart if a macro has no
        # parentheses around its argument; the other operands too.
        def with_imms(argv, combo):
            argv = list(argv)
            for (i, _), v in zip(imms, combo):
                argv[i] = '%d | %d' % (v & ~1, v & 1)
            return argv
        if imms:
            argv = ['row == ~0u ? %s : %s' % (a, a) if a and a[0] == 'v' else a for a in args]
            text = ['%s %sswitch (row %% %d) {' % (' '.join(load), result, len(combos))]
            for k, c in enumerate(combos):
                text.append('  %s: %s; break;' % ('default' if k == len(combos) - 1 else 'case %d' % k, call(with_imms(argv, c))))
            body = '\n'.join(text) + '\n  }' + store
        else:
            body = '%s %s%s;%s' % (' '.join(load), result, call(args), store)
        out = [Case(f.name, body, kinds, max(self.rows, 3 * len(combos)), nan)]
        if mem or imms or not all(consts):
            return out
        body = '%s%s; %s' % (result, call(consts), store)
        return out + [Case(f.name + '/const', body, '', 1, nan)]

    def literal(self, t, words):
        """An expression of a type from four 64-bit numbers; None if there is none."""
        ll = ['0x%xULL' % w for w in words]
        if isinstance(t, neon.Tup) or getattr(getattr(t, 'e', None), 'half', False):
            return None
        if isinstance(t, neon.V):
            if t.q:
                return '(%s)(uint64x2_t){%s, %s}' % (t.c, ll[0], ll[1])
            return '(%s)(uint64x1_t){%s}' % (t.c, ll[0])
        if t.kind == 'w':
            return '((%s)(uint64x1_t){%s})[0]' % (neon.V(t.e, 0).c, ll[0])
        return '((%s)%s)' % (t.c, ll[0])

    def shim(self, text):
        d = os.path.join(common.ROOT, 'tests/out/simd/aarch64/gcc')
        os.makedirs(d, exist_ok=True)
        subprocess.run([sys.executable, os.path.join(common.ROOT, 'tools/gen_arm_neon.py'), '--gcc', d], check=True)
        with open(os.path.join(d, 'arm_neon.h')) as f:
            return f.read()


def main():
    arch = Arm64()
    arch.rows = 120
    sys.argv.insert(1, '--batch=200')
    everything = '--shim' in sys.argv
    # The reference objects are kept under a hash of their source and flags.
    with open(os.path.join(common.HERE, 'arm64_ref.h')) as f:
        arch.ref_flags = arch.ref_flags + ['-DREF=%d' % zlib.crc32(f.read().encode())]
    if everything:
        arch.cc_flags = []
        sys.argv.append('--lang=c')
    arch.names = set(neon.fns if everything else neon.wanted())
    common.own_names = lambda arch, incdir: arch.names
    if subprocess.run([sys.executable, os.path.join(common.ROOT, 'tools/gen_arm_neon.py'), '--check']).returncode:
        return 1
    return common.main(arch, 'aarch64')


if __name__ == '__main__':
    sys.exit(main())
