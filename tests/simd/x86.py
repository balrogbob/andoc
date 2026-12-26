"""x86_64 part of tests/simd: SSE to SSE4.2, AES, PCLMUL, SHA, the bit
manipulation instructions, and with --avx AVX, AVX2, FMA and F16C. With
--windows the target is x86_64-windows; the program runs under Wine."""
import itertools
import os
import re
import struct
import subprocess
import sys

import common
from common import Case, Fn

OWN = '''andoc_x86.h mmintrin.h xmmintrin.h emmintrin.h pmmintrin.h tmmintrin.h smmintrin.h nmmintrin.h wmmintrin.h
shaintrin.h popcntintrin.h ia32intrin.h x86gprintrin.h bmiintrin.h bmi2intrin.h lzcntintrin.h adxintrin.h
mm_malloc.h immintrin.h x86intrin.h'''.split()
AVX = 'avxintrin.h avx2intrin.h fmaintrin.h f16cintrin.h'.split()

V, D, S, M = '__m128i', '__m128d', '__m128', '__m64'

# Macros of gcc's headers that stand for functions.
PROTOS = {
    '_mm_broadcastsd_pd': (D, D), '_mm_broadcastsi128_si256': ('__m256i', V),
    '_mm256_ceil_pd': ('__m256d',) * 2, '_mm256_floor_pd': ('__m256d',) * 2,
    '_mm256_ceil_ps': ('__m256',) * 2, '_mm256_floor_ps': ('__m256',) * 2,
    '_mm_test_all_zeros': ('int', V, V), '_mm_test_all_ones': ('int', V), '_mm_test_mix_ones_zeros': ('int', V, V),
    '_mm_ceil_pd': (D, D), '_mm_ceil_sd': (D, D, D), '_mm_floor_pd': (D, D), '_mm_floor_sd': (D, D, D),
    '_mm_ceil_ps': (S, S), '_mm_ceil_ss': (S, S, S), '_mm_floor_ps': (S, S), '_mm_floor_ss': (S, S, S),
    **{'_mm_aes%s_si128' % n: (V, V, V) for n in ('enc', 'enclast', 'dec', 'declast')},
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


class Missing(dict):
    def __missing__(self, name):
        return 'a macro of the compiler or of its header'

    def __contains__(self, name):
        return bool(re.fullmatch(r'__[A-Z]\w*__|_MM(256)?_REDUCE_OPERATOR_\w+', name))


class X86(common.Arch):
    __doc__ = __doc__
    ref_flags = ['-msse4.2', '-maes', '-mpclmul', '-msha', '-mpopcnt', '-mlzcnt', '-mbmi', '-mbmi2', '-madx',
                 '-mrdrnd', '-mrdseed', '-mfsgsbase', '-mrdpid', '-mmovbe', '-mclflushopt', '-mclwb', '-mxsave']
    include = '#include <x86intrin.h>\n#include <immintrin.h>'
    source = 'tools/x86'
    own = OWN
    ref_headers = '|'.join(OWN + ['rdseedintrin.h', 'movbeintrin.h', 'clflushoptintrin.h', 'clwbintrin.h'])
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
    values = r'(?!.*_INCLUDED)(_MM_|_SIDD_|_CMP_)\w+'
    skip = dict.fromkeys(['__rdpmc', '_rdpmc', '_wbinvd', '_ptwrite32', '_ptwrite64', '_writegsbase_u32', '_writegsbase_u64',
                          '_writefsbase_u32', '_readgsbase_u32', '_readfsbase_u32'], 'privileged, or it breaks the C library')
    missing_ok = Missing()

    def imms(self, fn, i):
        if i == 2 and '-mavx2' not in self.ref_flags and re.fullmatch(r'_mm_cmp_[ps][sd]', fn.name):
            return range(8)     # SSE has only these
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
            return '((%s)(__m128i){%s})' % (type, two)
        if type in ('__m256i', '__m256', '__m256d'):
            return '((%s)(__m256i){%s})' % (type, four)
        if type == M:
            return '((__m64)(%s))' % ll[0]
        if type in ('float', 'double'):
            v, = struct.unpack('<f', struct.pack('<I', words[0] & 0xffffffff)) if type == 'float' else \
                struct.unpack('<d', struct.pack('<Q', words[0]))
            if v in (float('inf'), float('-inf')):
                return '%s__builtin_inf%s()' % ('-' if v < 0 else '', 'f' if type == 'float' else '')
            return '((%s)%s)' % (type, v.hex())
        return '((%s)0x%xULL)' % (type, words[0])

    def extra(self):
        out = [
            Case('_MM_TRANSPOSE4_PS', '__m128 v[4]; memcpy(v, in, 64); _MM_TRANSPOSE4_PS(v[0], v[1], v[2], v[3]); memcpy(out, v, 64);', 'ii'),
            Case('_MM_EXTRACT_FLOAT', '__m128 v; float f[4]; memcpy(&v, in, 16); ' + ''.join(
                '_MM_EXTRACT_FLOAT(f[%d], v, 0 | %d); ' % (i, i) for i in range(4)) + 'memcpy(out, f, 16);', 'i'),
            Case('_MM_PICK_OUT_PS', '__m128 v, r[4]; memcpy(&v, in, 16); ' + ''.join(
                'r[%d] = _MM_PICK_OUT_PS(v, 0 | %d); ' % (i, i) for i in range(4)) + 'memcpy(out, r, 64);', 'i'),
            Case('_MM_MK_INSERTPS_NDX', 'int r = _MM_MK_INSERTPS_NDX(1 | 2, 0 | 2, 1 | 4); memcpy(out, &r, 4);', '', 1),
            Case('_MM_SHUFFLE', 'int r[2] = {_MM_SHUFFLE(3, 2, 1, 0), _MM_SHUFFLE(1 | 2, 0 | 1, 0 | 3, 0 | 2)}; memcpy(out, r, 8);', '', 1),
            Case('_mm_malloc', 'size_t a = (size_t)1 << row % 13; char *p = (char *)_mm_malloc(100 + row, a); '
                 'memset(p, 1, 100 + row); *out = (size_t)p % a == 0; _mm_free(p);', '', 100),
            Case('_mm_free', '_mm_free(0);', '', 1),
            Case('_mm_prefetch', ' '.join('_mm_prefetch(in + 8, %s);' % h for h in (
                '_MM_HINT_T0', '_MM_HINT_T1', '_MM_HINT_T2', '_MM_HINT_NTA', '_MM_HINT_ET0')), 'i', 2),
            Case('_mm_getcsr', 'unsigned s = _mm_getcsr(), r[9]; int i = 0; _mm_setcsr(0x1f80 | row % 64); r[i++] = _mm_getcsr();'
                 ' _MM_SET_ROUNDING_MODE(row % 4 << 13); r[i++] = _MM_GET_ROUNDING_MODE(); _MM_SET_FLUSH_ZERO_MODE(row % 2 << 15);'
                 ' r[i++] = _MM_GET_FLUSH_ZERO_MODE(); _MM_SET_DENORMALS_ZERO_MODE(row % 2 << 6); r[i++] = _MM_GET_DENORMALS_ZERO_MODE();'
                 ' _MM_SET_EXCEPTION_STATE(row % 63); r[i++] = _MM_GET_EXCEPTION_STATE(); r[i++] = _MM_GET_EXCEPTION_MASK();'
                 ' _MM_SET_EXCEPTION_MASK(_MM_MASK_MASK & ~_MM_MASK_DIV_ZERO); r[i++] = _MM_GET_EXCEPTION_MASK(); r[i++] = _mm_getcsr();'
                 ' _mm_setcsr(s); r[i++] = _mm_getcsr(); memcpy(out, r, sizeof r);', '', 128),
            Case('__rdtsc', 'unsigned a, b; unsigned long long s = __rdtsc(), t = _rdtscp(&a), u = __rdtscp(&b), v = _rdtsc();'
                 ' *out = s < t && t < u && u < v && s >> 32;', '', 20),
            Case('_rdpid_u32', '*out = _rdpid_u32() < 4096;', '', 1),
            Case('_readfsbase_u64', 'unsigned long long r = _readfsbase_u64(); _writefsbase_u64(r); memcpy(out, &r, 8); r = _readgsbase_u64(); memcpy(out + 8, &r, 8);', '', 1),
            Case('__readeflags', '__writeeflags(__readeflags() | 1); *out = __readeflags() >> 9 & 1;', '', 5),
            Case('_mm_pause', '_mm_pause(); __pause(); _mm_sfence(); _mm_lfence(); _mm_mfence(); _mm_clflush(in); _mm_clflushopt(out); _mm_clwb(out); _m_prefetchw(out); _mm_empty(); _m_empty();', '', 5),
        ]
        out += [Case('_%s%d_step' % (f, n), '%s a[8] = {0}; int i, k = 0, same = 1; for (i = 0; i < 8; i++) { while (!_%s%d_step(a + i) && ++k < 9999); '
                     'same &= a[i] == a[0]; } *out = same;' % (t, f, n), '', 5)
                for f in ('rdrand', 'rdseed') for n, t in ((16, 'unsigned short'), (32, 'unsigned'), (64, 'unsigned long long'))]
        out.append(Case('_xgetbv', 'unsigned long long r = _xgetbv(0); memcpy(out, &r, 8);', '', 1))
        # Undefined for 0.
        out += [Case(n, '%s v; memcpy(&v, in, sizeof v); if (!v) v = 1; int r = %s(v); memcpy(out, &r, 4);' % (t, n))
                for n, t in (('__bsfd', 'int'), ('__bsrd', 'int'), ('__bsfq', 'long long'), ('__bsrq', 'long long'),
                             ('_bit_scan_forward', 'int'), ('_bit_scan_reverse', 'int'))]
        self.skip.update(dict.fromkeys(
            '_MM_GET_DENORMALS_ZERO_MODE _MM_SET_DENORMALS_ZERO_MODE _rdtsc _rdtscp __rdtscp __pause _mm_sfence _mm_lfence _mm_mfence '
            '_mm_clflush _mm_clflushopt _mm_clwb _mm_empty _m_empty _readgsbase_u64 _writefsbase_u64 __writeeflags _mm_setcsr _MM_GET_EXCEPTION_STATE '
            '_MM_GET_EXCEPTION_MASK _MM_GET_ROUNDING_MODE _MM_GET_FLUSH_ZERO_MODE _MM_SET_EXCEPTION_STATE _MM_SET_EXCEPTION_MASK '
            '_MM_SET_ROUNDING_MODE _MM_SET_FLUSH_ZERO_MODE _mm_undefined_ps _mm_undefined_pd _mm_undefined_si128'.split(),
            'in the case of another function, or without a result'))
        return out

    def extra_avx(self):
        out = []
        # The upper half of the result is undefined.
        for n, t, r in (('ps', '__m128', '__m256'), ('pd', '__m128d', '__m256d'), ('si', '__m128i', '__m256i')):
            f = '_mm256_cast%s128_%s256' % (n, n)
            out.append(Case(f, '%s v; memcpy(&v, in, 16); %s r = %s(v); memcpy(out, &r, 16);' % (t, r, f)))
        for f in '_mm256_zeroupper', '_mm256_zeroall':
            out.append(Case(f, '%s();' % f, '', 2))
        # Indices that stay inside a table; the scale is a constant.
        types = {'ps': ('__m128', '__m256', 'float'), 'pd': ('__m128d', '__m256d', 'double'),
                 'epi32': ('__m128i', '__m256i', 'int'), 'epi64': ('__m128i', '__m256i', 'long long')}
        for bits, (e, t), wide in itertools.product((32, 64), types.items(), (0, 1)):
            small = e in ('ps', 'epi32')
            r = t[wide and not (small and bits == 64)]
            ix = ('__m128i', '__m256i')[wide and not (bits == 32 and not small)]
            pre = '_mm256' if wide else '_mm'
            it = 'int' if bits == 32 else 'long long'
            head = ('%s x[8]; %s i; %s r, s, m; const %s *p = (const %s *)(in + 64); '
                    'memcpy(&s, in, sizeof s); memcpy(&m, in + 32, sizeof m); ' % (it, ix, r, t[2], t[2]))
            for name, args in ('i%dgather' % bits, 'p, i, %d'), ('mask_i%dgather' % bits, 's, p, i, m, %d'):
                name = '%s_%s_%s' % (pre, name, e)
                body = head
                for k, scale in enumerate((1, 2, 4, 8)):
                    body += ('for (int k = 0; k < 8; k++) x[k] = (int)(row * 7 + k * 5) %% %d - %d; memcpy(&i, x, sizeof i); '
                             'r = %s(%sp%s); memcpy(out + %d, &r, sizeof r); '
                             % (64 // scale - 8 // scale, 16 // scale, name, 's, ' if 'mask' in name else '',
                                (args % scale).split('p', 1)[1], 32 * k))
                out.append(Case(name, body, 'iiiii'))
        self.skip.update(dict.fromkeys(['_mm256_undefined_ps', '_mm256_undefined_pd', '_mm256_undefined_si256'], 'no result'))
        return out

    def shim(self, text):
        def insn(m):
            type, asm = m.group(1), re.sub(r'^\{m[u248]?\}', '', m.group(2))
            tie = not re.search(r'%[a-zA-Z]?1(?!\d)', asm)
            # In our macros the operand that has to be a constant is called n and comes last.
            end = close(text, m.end())
            imm = re.search(r', \(n\)[^,]*$', text[m.end():end])
            return '__shim_%s%s(%s, %d, "%s"' % ('tied' if tie else 'free', '_i' if imm else '', type, ';' in asm, asm)

        def load(m):
            asm = m.group(2)
            return '__shim_load_%s(%s, "%s"' % ('free' if re.search(r'%[a-zA-Z]?2', asm) else 'tied', m.group(1), asm)
        text = re.sub(r'__builtin_andoc_insn\(\s*([\w ]+?),\s*"([^"]*)"', insn, text)
        text = re.sub(r'__builtin_andoc_load_insn\(\s*([\w ]+?),\s*"([^"]*)"', load, text)
        text = re.sub(r'__builtin_andoc_store_insn\(\s*"([^"]*)"', r'__shim_store("\1"', text)
        return shim_macros() + text


def close(text, at):
    """The place of the parenthesis that ends the call around text[at]."""
    depth = 1
    while depth:
        depth += {'(': 1, ')': -1}.get(text[at], 0)
        at += 1
    return at - 1


def shim_macros():
    """Macros that make the three builtins of docs/SIMD.md out of asm statements.

    Whether an operand belongs in an xmm or a general register depends on its
    type. A constraint cannot, so there is an if for each operand; gcc drops the
    branches that are not taken before it looks at their asm statements."""
    out = ['#ifndef __SHIM', '#define __SHIM', '#define __shim_int(x) (__builtin_classify_type(x) == 1)']
    count = '__shim_n(__VA_ARGS__, 5, 4, 3, 2, 1, 0)'
    out += ['#define __shim_n(a, b, c, d, e, f, n, ...) n', '#define __shim_cat(a, b) __shim_cat_(a, b)',
            '#define __shim_cat_(a, b) a##b']
    for tied, imm in itertools.product(('tied', 'free'), ('', '_i')):
        out.append('#define __shim_%s%s(T, multi, X, ...) __shim_cat(__shim_%s%s_, %s)(T, multi, X, __VA_ARGS__)'
                   % (tied, imm, tied, imm, count.replace('5, 4, 3, 2, 1, 0', '6, 5, 4, 3, 2, 1')))
        for n in range(2 if imm else 1, 6):
            names = 'abcde'[:n]
            stmts = []
            for multi in 0, 1:
                for kinds in itertools.product((0, 1), repeat=n + (not imm)):
                    cond = ['multi == %d' % multi] + ['__shim_int(%s) == %d' % (v, k) for v, k in zip(['__sr'] + list(names), kinds)]
                    if tied == 'tied' and kinds[0] != kinds[1]:
                        continue
                    ops = ['"%s"(%s)' % ('0' if i == 0 and tied == 'tied' else 'r' if k else 'x', v)
                           for i, (v, k) in enumerate(zip(names, kinds[1:]))]
                    if imm:
                        ops.append('"i"(%s)' % names[-1])
                    stmts.append('if (%s) __asm__(X : "=%s%s"(__sr) : %s : "cc");'
                                 % (' && '.join(cond), '&' if multi and tied == 'free' else '',
                                    'r' if kinds[0] else 'x', ', '.join(ops)))
            out.append('#define __shim_%s%s_%d(T, multi, X, %s) __extension__({ T __sr; %s __sr; })'
                       % (tied, imm, n, ', '.join(names), ' '.join(stmts)))
    out.append('#define __shim_load_free(T, X, m, ...) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m), "x"(__VA_ARGS__)); __sr; })')
    out.append('#define __shim_load_tied(T, X, ...) __shim_cat(__shim_load_, __shim_n(__VA_ARGS__, 6, 5, 4, 3, 2, 1))(T, X, __VA_ARGS__)')
    out.append('#define __shim_load_1(T, X, m) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m)); __sr; })')
    out.append('#define __shim_load_2(T, X, m, a) __extension__({ T __sr; __asm__(X : "=x"(__sr) : "m"(m), "0"(a)); __sr; })')
    out.append('#define __shim_store(X, m, a) __extension__({ if (__shim_int(a)) __asm__ volatile(X : "=m"(m) : "r"(a)); '
               'else __asm__ volatile(X : "=m"(m) : "x"(a)); (void)0; })')
    out.append('#endif\n')
    return '\n'.join(out)


def to_coff(obj):
    """andoc writes ELF objects for Windows too; mingw's linker wants COFF."""
    tool = os.path.join(common.ROOT, 'tests/win/elf2coff.py')
    common.capture([sys.executable, '-B', tool, obj, obj + 'bj'])
    os.replace(obj + 'bj', obj)


def main():
    if subprocess.run([sys.executable, '-B', os.path.join(common.ROOT, 'tools/gen_x86.py'), '--check']).returncode:
        return 1
    arch = X86()
    arch.protos = {k: Fn(k, v[0], [(t, 'a') for t in v[1:]], '') for k, v in PROTOS.items()}
    if '--avx' in sys.argv:
        sys.argv.remove('--avx')
        flags = open('/proc/cpuinfo').read().split() if os.path.exists('/proc/cpuinfo') else []
        if '--windows' not in sys.argv and not {'avx2', 'fma', 'f16c'} <= set(flags):
            print('simd: AVX skipped, the processor has no AVX2, FMA or F16C')
            return 0
        arch.ref_flags = arch.ref_flags + ['-mavx2', '-mfma', '-mf16c']
        arch.cc_flags = ['-mavx2', '-mfma', '-mf16c']
        arch.own = arch.own + AVX
        arch.ref_headers = '|'.join(AVX)
        # With --shim gcc has to take the headers from tools/x86, not its own.
        arch.include = '#include <immintrin.h>\n' + ''.join('#include <%s>\n' % h for h in AVX)
        arch.extra = arch.extra_avx
    if '--windows' in sys.argv:
        sys.argv.remove('--windows')
        arch.ref_cc = {'c': ['x86_64-w64-mingw32-gcc'], 'c++': ['x86_64-w64-mingw32-g++']}
        arch.link = arch.ref_cc['c'] + ['-static']
        arch.run = [os.path.join(common.ROOT, 'tests/win/wine.sh')]
        arch.cc_flags = arch.cc_flags + ([] if '--shim' in sys.argv else ['--target=x86_64-windows'])
        # long has 32 bits; the base registers belong to Windows.
        for n in '_lrotl', '_lrotr':
            arch.protos[n] = Fn(n, 'unsigned long', [('unsigned long', 'a'), ('int', 'n')], '')
        arch.types = dict(arch.types, **{'unsigned long': ('i', 4), 'long int': ('i', 4)})
        if '--shim' not in sys.argv:
            arch.finish = to_coff
        arch.skip = dict(arch.skip, _readfsbase_u64='not allowed under Windows')
        return common.main(arch, 'x86_64-windows')
    return common.main(arch, 'x86_64')


if __name__ == '__main__':
    sys.exit(main())
