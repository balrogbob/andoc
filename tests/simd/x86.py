"""x86_64 part of tests/simd: SSE to SSE4.2, AES, PCLMUL, SHA, the bit
manipulation instructions, and with --avx AVX, AVX2, FMA and F16C."""
import itertools
import re
import struct
import sys

import common
from common import Case, Fn

OWN = '''mmintrin.h xmmintrin.h emmintrin.h pmmintrin.h tmmintrin.h smmintrin.h nmmintrin.h wmmintrin.h
shaintrin.h popcntintrin.h ia32intrin.h x86gprintrin.h bmiintrin.h bmi2intrin.h lzcntintrin.h adxintrin.h
mm_malloc.h immintrin.h x86intrin.h'''.split()
AVX = 'avxintrin.h avx2intrin.h fmaintrin.h f16cintrin.h'.split()

V, D, S, M = '__m128i', '__m128d', '__m128', '__m64'

# Macros of gcc's headers that stand for functions.
PROTOS = {
    '_mm_test_all_zeros': ('int', V, V), '_mm_test_all_ones': ('int', V), '_mm_test_mix_ones_zeros': ('int', V, V),
    '_mm_ceil_pd': (D, D), '_mm_ceil_sd': (D, D, D), '_mm_floor_pd': (D, D), '_mm_floor_sd': (D, D, D),
    '_mm_ceil_ps': (S, S), '_mm_ceil_ss': (S, S, S), '_mm_floor_ps': (S, S), '_mm_floor_ss': (S, S, S),
    '_bswap64': ('long long', 'long long'), '_bswap': ('int', 'int'),
    '_popcnt64': ('int', 'long long'), '_popcnt32': ('int', 'int'),
    '_lrotl': ('unsigned long long', 'unsigned long long', 'int'),
    '_lrotr': ('unsigned long long', 'unsigned long long', 'int'),
    '_rotl': ('unsigned int', 'unsigned int', 'int'), '_rotr': ('unsigned int', 'unsigned int', 'int'),
    '_rotwl': ('unsigned short', 'unsigned short', 'int'), '_rotwr': ('unsigned short', 'unsigned short', 'int'),
    '_MM_SHUFFLE2': ('int', 'int', 'int'),
}

ALL = range(256)
BYTES = list(range(0, 36)) + [128, 255]     # shifts by bytes and beyond
IMMS = [(re.compile(p), i, v) for p, i, v in [
    (r'_mm_shuffle(hi|lo)?_(epi32|epi16)|_mm_shuffle_pi16|_mm_aeskeygenassist_si128', 1, ALL),
    (r'_m_pshufw', 1, ALL),
    (r'_mm_(shuffle|insert|dp)_ps|_mm_blend_epi16|_mm_dp_pd', 2, ALL),
    (r'_mm_shuffle_pd|_mm_blend_pd', 2, range(4)),
    (r'_mm_blend_ps', 2, range(16)),
    (r'_mm_clmulepi64_si128', 2, (0, 1, 16, 17)),
    (r'_mm_mpsadbw_epu8', 2, range(8)),
    (r'_mm_sha1rnds4_epu32', 2, range(4)),
    (r'_mm_b?s[lr]li_si128', 1, BYTES),
    (r'_mm_alignr_(epi8|pi8)', 2, BYTES),
    (r'_mm_round_(ps|pd)', 1, range(16)),
    (r'_mm_round_(ss|sd)', 2, range(16)),
    (r'_mm_extract_epi8', 1, range(16)), (r'_mm_insert_epi8', 2, range(16)),
    (r'_mm_extract_epi16', 1, range(8)), (r'_mm_insert_epi16', 2, range(8)),
    (r'_mm_extract_(epi32|ps|pi16)|_m_pextrw', 1, range(4)), (r'_mm_insert_(epi32|pi16)|_m_pinsrw', 2, range(4)),
    (r'_mm_extract_epi64', 1, range(2)), (r'_mm_insert_epi64', 2, range(2)),
    (r'_mm_cmpistr\w', 2, range(128)), (r'_mm_cmpestr\w', 4, range(128)),
    # AVX and later
    (r'_mm256_(shuffle_ps|blend_ps|dp_ps|permute2f128_\w+|permute2x128_si256|blend_epi(16|32)|mpsadbw_epu8)', 2, ALL),
    (r'_mm256_(shuffle_pd|blend_pd)', 2, range(16)),
    (r'_mm256_(permute_ps|permute4x64_(epi64|pd)|shuffle(hi|lo)?_epi(16|32))|_mm_permute_ps', 1, ALL),
    (r'_mm256_permute_pd', 1, range(16)), (r'_mm_permute_pd', 1, range(4)),
    (r'_mm_blend_epi32', 2, range(16)),
    (r'_mm(256)?_cmp_[sp][sd]', 2, range(32)),
    (r'_mm256_round_p[sd]', 1, range(16)),
    (r'_mm256_b?s[lr]li_(si256|epi128)', 1, BYTES), (r'_mm256_alignr_epi8', 2, BYTES),
    (r'_mm256_extract(f128|i128)_\w+', 1, range(2)), (r'_mm256_insert(f128|i128)_\w+', 2, range(2)),
    (r'_mm256_extract_epi8', 1, range(32)), (r'_mm256_insert_epi8', 2, range(32)),
    (r'_mm256_extract_epi16', 1, range(16)), (r'_mm256_insert_epi16', 2, range(16)),
    (r'_mm256_extract_epi32', 1, range(8)), (r'_mm256_insert_epi32', 2, range(8)),
    (r'_mm256_extract_epi64', 1, range(4)), (r'_mm256_insert_epi64', 2, range(4)),
    (r'_mm(256)?_cvtps_ph|_cvtss_sh', 1, range(8)),
    (r'_mm(256)?_i\d\dgather_\w+', 2, (1, 2, 4, 8)), (r'_mm(256)?_mask_i\d\dgather_\w+', 4, (1, 2, 4, 8)),
]]

ARITHMETIC = re.compile(r'_(hadd|hsub|addsub|add|sub|mul|div|sqrt|dp|round|ceil|floor|cvt\w*|rcp|rsqrt|fn?m\w+)_')


class X86(common.Arch):
    __doc__ = __doc__
    ref_flags = ['-msse4.2', '-maes', '-mpclmul', '-msha', '-mpopcnt', '-mlzcnt', '-mbmi', '-mbmi2', '-madx',
                 '-mrdrnd', '-mrdseed', '-mfsgsbase', '-mrdpid']
    include = '#include <x86intrin.h>\n#include <immintrin.h>'
    own = OWN
    ref_headers = '|'.join(OWN)
    types = {
        V: ('i', 16), D: ('d', 16), S: ('f', 16), M: ('i', 8),
        '__m128i_u': ('i', 16), '__m128d_u': ('d', 16), '__m128_u': ('f', 16), '__m64_u': ('i', 8),
        '__m256i': ('i', 32), '__m256d': ('d', 32), '__m256': ('f', 32),
        '__m256i_u': ('i', 32), '__m256d_u': ('d', 32), '__m256_u': ('f', 32),
        'float': ('f', 4), 'double': ('d', 8), 'char': ('i', 1), 'signed char': ('i', 1), 'unsigned char': ('i', 1),
        'short': ('i', 2), 'unsigned short': ('i', 2), 'short int': ('i', 2), 'int': ('i', 4),
        'unsigned int': ('i', 4), 'unsigned': ('i', 4), 'long long': ('i', 8), 'unsigned long long': ('i', 8),
        'long long int': ('i', 8), 'unsigned long long int': ('i', 8), 'void': ('i', 16), 'long int': ('i', 8),
    }
    skip = {}
    missing_ok = {}

    def imms(self, fn, i):
        for p, at, values in IMMS:
            if at == i and p.fullmatch(fn.name):
                return values
        return None

    def kind(self, fn, i):
        n, t = fn.name, fn.params[i][0]
        if i == 1 and re.search(r'_s(ll|rl|ra)i?_|_m_ps(ll|rl|ra)|^_(_ro|rot|lrot)|^__ro', n):
            return 'n'
        if i == 1 and re.search(r'_s(ll|rl|ra)v_epi(\d+)', n):
            return 'l' if n.endswith('32') else 'q'
        if 'cmpistr' in n or 'cmpestr' in n:
            return 'e' if t == 'int' else 't'
        if n.startswith(('_mm_shuffle_epi8', '_mm256_shuffle_epi8')) and i == 1:
            return 'b'
        if re.search(r'cvtph', n):
            return 'h'
        if 'maskload' in n and i == 0 or 'maskstore' in n and i == 0:
            return 'i'
        if 'gather' in n:
            # Indices have to stay inside the copy of the slot.
            return super().kind(fn, i)
        return super().kind(fn, i)

    def nan(self, fn):
        if not ARITHMETIC.search(fn.name):
            return 0
        return {S: 4, '__m256': 4, 'float': 4, D: 8, '__m256d': 8, 'double': 8}.get(fn.ret, 0)

    def align(self, fn, i):
        return 32 if re.fullmatch(r'_mm256_(load|store|stream|stream_load)_\w+', fn.name) else \
            16 if re.fullmatch(r'_mm_(load|store|stream|stream_load)_(ps|pd|si128)|_mm_(loadr|storer|store1)_p[sd]'
                               r'|_mm_store_p[sd]1|_mm_loadr_p[sd]|_mm256_broadcast_p[sd]', fn.name) else 1

    def constant(self, type, words):
        ll = ['(long long)0x%xULL' % w for w in words]
        two, four = ', '.join(ll[:2]), ', '.join(ll)
        if type in (V, S, D):
            return '(%s)(__m128i){%s}' % (type, two)
        if type in ('__m256i', '__m256', '__m256d'):
            return '(%s)(__m256i){%s}' % (type, four)
        if type == M:
            return '(__m64)(%s)' % ll[0]
        if type in ('float', 'double'):
            v, = struct.unpack('<f', struct.pack('<I', words[0] & 0xffffffff)) if type == 'float' else \
                struct.unpack('<d', struct.pack('<Q', words[0]))
            if v in (float('inf'), float('-inf')):
                return '%s__builtin_inf%s()' % ('-' if v < 0 else '', 'f' if type == 'float' else '')
            return '((%s)%s)' % (type, v.hex())
        return '((%s)0x%xULL)' % (type, words[0])

    def extra(self):
        return []

    def shim(self, text):
        def insn(m):
            type, asm = m.group(1), re.sub(r'^\{m[u248]?\}', '', m.group(2))
            tie = not re.search(r'%[a-zA-Z]?1(?!\d)', asm)
            return '__shim_%s(%s, %d, "%s"' % ('tied' if tie else 'free', type, ';' in asm, asm)

        def load(m):
            asm = m.group(2)
            return '__shim_load_%s(%s, "%s"' % ('free' if re.search(r'%[a-zA-Z]?2', asm) else 'tied', m.group(1), asm)
        text = re.sub(r'__builtin_andoc_insn\(\s*([\w ]+?),\s*"([^"]*)"', insn, text)
        text = re.sub(r'__builtin_andoc_load_insn\(\s*([\w ]+?),\s*"([^"]*)"', load, text)
        text = re.sub(r'__builtin_andoc_store_insn\(\s*"([^"]*)"', r'__shim_store("\1"', text)
        return shim_macros() + text


def shim_macros():
    """Macros that make the three builtins of docs/SIMD.md out of asm statements.

    Whether an operand belongs in an xmm or a general register depends on its
    type. A constraint cannot, so there is an if for each operand; gcc drops the
    branches that are not taken before it looks at their asm statements."""
    out = ['#ifndef __SHIM', '#define __SHIM', '#define __shim_int(x) (__builtin_classify_type(x) == 1)']
    count = '__shim_n(__VA_ARGS__, 5, 4, 3, 2, 1, 0)'
    out += ['#define __shim_n(a, b, c, d, e, f, n, ...) n', '#define __shim_cat(a, b) __shim_cat_(a, b)',
            '#define __shim_cat_(a, b) a##b']
    for tied in 'tied', 'free':
        out.append('#define __shim_%s(T, multi, X, ...) __shim_cat(__shim_%s_, %s)(T, multi, X, __VA_ARGS__)'
                   % (tied, tied, count.replace('5, 4, 3, 2, 1, 0', '6, 5, 4, 3, 2, 1')))
        for n in range(1, 6):
            names = 'abcde'[:n]
            stmts = []
            for multi in 0, 1:
                for kinds in itertools.product((0, 1), repeat=n + 1):
                    cond = ['multi == %d' % multi] + ['__shim_int(%s) == %d' % (v, k) for v, k in zip(['__sr'] + list(names), kinds)]
                    if tied == 'tied' and kinds[0] != kinds[1]:
                        continue
                    ops = ['"%s"(%s)' % ('0' if i == 0 and tied == 'tied' else 're' if k else 'x', v)
                           for i, (v, k) in enumerate(zip(names, kinds[1:]))]
                    stmts.append('if (%s) __asm__(X : "=%s%s"(__sr) : %s : "cc");'
                                 % (' && '.join(cond), '&' if multi and tied == 'free' else '',
                                    'r' if kinds[0] else 'x', ', '.join(ops)))
            out.append('#define __shim_%s_%d(T, multi, X, %s) __extension__({ T __sr; %s __sr; })'
                       % (tied, n, ', '.join(names), ' '.join(stmts)))
    out.append('#define __shim_load_free(T, X, m, ...) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m), "x"(__VA_ARGS__)); __sr; })')
    out.append('#define __shim_load_tied(T, X, ...) __shim_cat(__shim_load_, __shim_n(__VA_ARGS__, 6, 5, 4, 3, 2, 1))(T, X, __VA_ARGS__)')
    out.append('#define __shim_load_1(T, X, m) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m)); __sr; })')
    out.append('#define __shim_load_2(T, X, m, a) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m), "0"(a)); __sr; })')
    out.append('#define __shim_store(X, m, a) __extension__({ if (__shim_int(a)) __asm__ volatile(X : "=m"(m) : "r"(a)); '
               'else __asm__ volatile(X : "=m"(m) : "x"(a)); (void)0; })')
    out.append('#endif\n')
    return '\n'.join(out)


def main():
    arch = X86()
    arch.protos = {k: Fn(k, v[0], [(t, 'a') for t in v[1:]], '') for k, v in PROTOS.items()}
    if '--avx' in sys.argv:
        sys.argv.remove('--avx')
        arch.ref_flags = arch.ref_flags + ['-mavx2', '-mfma', '-mf16c']
        arch.own = arch.own + AVX
        arch.ref_headers = '|'.join(AVX)
        arch.include = '#include <immintrin.h>'
    return common.main(arch, 'x86_64')


if __name__ == '__main__':
    sys.exit(main())
