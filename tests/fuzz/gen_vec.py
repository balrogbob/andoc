#!/usr/bin/env python3
"""Random programs with many live vectors, for tests/fuzz/vec.sh.

  gen_vec.py SEED x86_64|x86_64-avx|x86_64-avx2|aarch64 > program.c

Every function keeps 6 to 26 vectors of 16 and 8 bytes alive, with a few
integers and doubles (and of 32 bytes for AVX), in loops with calls between them: more than there are
registers, so that whole vectors go to the frame and back. The operations are GNU
operators, intrinsics (one instruction each), asm statements with vector operands
and, on aarch64, structures of vectors in consecutive registers. Vectors and
structures of them are passed and returned, by functions that may be inlined, that
may not, by pointers to functions and in variable argument lists.

There is no undefined behaviour (with -fwrapv -fno-strict-aliasing) and no call
within an expression. Floating point works on small whole numbers, so that all
results are exact.
"""
import random
import sys

r = random.Random(int(sys.argv[1]))
X86 = sys.argv[2].startswith('x86_64')
AVX, AVX2 = '-avx' in sys.argv[2], sys.argv[2].endswith('-avx2')

VEC = {  # name: (lane type, lanes, bits)
    'v4': ('int', 4, 32), 'u8': ('unsigned short', 8, 16), 'b16': ('unsigned char', 16, 8),
    'l2': ('long long', 2, 64), 's8': ('short', 8, 16), 'u4': ('unsigned', 4, 32),
    'd2': ('int', 2, 32), 'd4': ('short', 4, 16), 'd8': ('unsigned char', 8, 8),
}
if AVX:
    VEC.update({'y8': ('int', 8, 32), 'y32': ('unsigned char', 32, 8), 'y16': ('short', 16, 16), 'yu8': ('unsigned', 8, 32),
                'y4': ('long long', 4, 64)})
WIDE = [t for t in VEC if t[0] not in 'dy']
SMALL = [t for t in VEC if t[0] == 'd']
HUGE = [t for t in VEC if t[0] == 'y']


def group(t):
    return SMALL if t in SMALL else HUGE if t in HUGE else WIDE


# Values that functions pass and return beside the vectors: their vectors by name.
STRUCT = {'two': ('v4', '.b'), 'three': ('u4', '.v[2]'), 'four': ('b16', '.v[1]'), 'mixed': ('l2', '.v')}
if AVX:
    STRUCT.update({'ytwo': ('y8', '.b'), 'yone': ('y4', '.a')})

print('#include <stdarg.h>\n#include <stdio.h>\n#include <string.h>')
print('#include <immintrin.h>' if AVX else '#include <smmintrin.h>' if X86 else '#include <arm_neon.h>')
for t, (lane, n, bits) in VEC.items():
    print(f'typedef {lane} {t} __attribute__((vector_size({n * bits // 8})));')
print('''typedef float f4 __attribute__((vector_size(16)));
typedef double f2 __attribute__((vector_size(16)));
typedef struct { v4 a, b; } two;
typedef struct { u4 v[3]; } three;
typedef struct { b16 v[4]; } four;
typedef struct { int k; l2 v; } mixed;
#define NI __attribute__((noinline))
#define AI static inline __attribute__((always_inline))
typedef int v4u __attribute__((vector_size(16), aligned(4), may_alias));
static int G[256];
static unsigned long long sum = 1;
NI static void note(const void *p, int n) {
  const unsigned char *c = p;
  for (int i = 0; i < n; i++)
    sum = sum * 1099511628211ull + c[i];
}
AI f4 fl(v4 a) { return __builtin_convertvector(a & 0x3ff, f4); }
AI f2 db(l2 a) { return (f2){(double)(a[0] & 0xffff), (double)(a[1] & 0xffff)}; }
NI static v4 va_sum(int n, ...) {
  va_list ap;
  va_start(ap, n);
  v4 s = {n};
  for (int i = 0; i < n; i++) {
    if (i % 3 == 2)
      s += (int)va_arg(ap, double);
    else if (i % 3 == 1)
      s ^= va_arg(ap, int);
    else
      s = s * 3 + va_arg(ap, v4);
  }
  va_end(ap);
  return s;
}''')

if AVX:
    print('''typedef struct { y8 a, b; } ytwo;
typedef struct { y4 a; } yone;
typedef float g8 __attribute__((vector_size(32)));
AI g8 yfl(y8 a) { return __builtin_convertvector(a & 0x3ff, g8); }
AI y8 y_add(y8 a, y8 b) { y8 t; __asm__("vaddps %2, %1, %0" : "=x"(t) : "x"(yfl(a)), "x"(yfl(b))); return t; }
AI y8 y_clob(y8 a, y8 b) { __asm__("vmovaps %1, %%ymm3\\n\\tvxorps %%ymm3, %0, %0" : "+x"(a) : "x"(b) : "xmm3", "xmm7", "xmm9"); return a; }
NI static y8 va_ysum(int n, ...) {
  va_list ap;
  va_start(ap, n);
  y8 s = {n};
  for (int i = 0; i < n; i++)
    s = i % 3 == 2 ? s + (int)va_arg(ap, double) : i % 3 == 1 ? s ^ va_arg(ap, int) : s * 3 + va_arg(ap, y8);
  va_end(ap);
  return s;
}''')
if X86:
    print('''AI v4 a_add(v4 a, v4 b) { __asm__("paddd %1, %0" : "+x"(a) : "xm"(b)); return a; }
AI v4 a_mix(v4 a, v4 b) { v4 t; __asm__("movdqa %1, %0\\n\\tpsrld $3, %0\\n\\tpxor %2, %0" : "=&x"(t) : "x"(a), "x"(b)); return t; }
AI v4 a_blend(v4 a, v4 b, v4 m) { __asm__("pblendvb %2, %1, %0" : "+x"(a) : "x"(b), "Yz"(m)); return a; }
AI v4 a_mem(v4 a, v4 *p) { __asm__("paddd %1, %0\\n\\tmovdqa %0, %1" : "+x"(a), "+m"(*p)); return a; }
AI int a_low(v4 a) { int i; __asm__("movd %1, %0" : "=r"(i) : "x"(a)); return i; }
AI v4 a_clob(v4 a, v4 b) { __asm__("movdqa %1, %%xmm3\\n\\tpsubd %%xmm3, %0" : "+x"(a) : "x"(b) : "xmm3", "xmm7", "xmm9"); return a; }''')
    INSN = {
        'v4': ['(v4)_mm_shuffle_epi32((__m128i){v4}, {k})', '(v4)_mm_unpacklo_epi32((__m128i){v4}, (__m128i){v4})',
               '(v4)_mm_max_epi32((__m128i){v4}, (__m128i){v4})', '(v4)_mm_madd_epi16((__m128i){s8}, (__m128i){s8})',
               '(v4)_mm_sll_epi32((__m128i){v4}, _mm_cvtsi32_si128({i} & 31))', '(v4)_mm_insert_epi32((__m128i){v4}, {i}, {q})',
               '(v4)_mm_alignr_epi8((__m128i){v4}, (__m128i){b16}, {q})', '(v4)_mm_blendv_epi8((__m128i){v4}, (__m128i){v4}, (__m128i){b16})',
               '(v4)_mm_set_epi32({i}, 7, {i}, 0)', 'a_add({v4}, {v4})', 'a_mix({v4}, {v4})', 'a_blend({v4}, {v4}, {v4})',
               'a_clob({v4}, {v4})', '(v4)_mm_set1_epi32({i})', '(v4)_mm_cvtsi32_si128({i})'],
        'u8': ['(u8)_mm_packus_epi32((__m128i){v4}, (__m128i){v4})', '(u8)_mm_mulhi_epu16((__m128i){u8}, (__m128i){u8})',
               '(u8)_mm_srli_epi16((__m128i){u8}, {q})', '(u8)_mm_cvtepu8_epi16((__m128i){b16})'],
        'b16': ['(b16)_mm_shuffle_epi8((__m128i){b16}, (__m128i){b16})', '(b16)_mm_avg_epu8((__m128i){b16}, (__m128i){b16})',
                '(b16)_mm_packs_epi16((__m128i){s8}, (__m128i){s8})', '(b16)_mm_srli_si128((__m128i){b16}, {q})'],
        'l2': ['(l2)_mm_sad_epu8((__m128i){b16}, (__m128i){b16})', '(l2)_mm_mul_epu32((__m128i){v4}, (__m128i){v4})',
               '(l2)_mm_unpackhi_epi64((__m128i){l2}, (__m128i){l2})', '(l2)_mm_set_epi64x({i}, {i})'],
        's8': ['(s8)_mm_adds_epi16((__m128i){s8}, (__m128i){s8})', '(s8)_mm_hadd_epi16((__m128i){s8}, (__m128i){s8})'],
        'u4': ['(u4)_mm_min_epu32((__m128i){u4}, (__m128i){u4})'],
    }
    SCALAR = ['_mm_movemask_epi8((__m128i){b16})', '_mm_extract_epi16((__m128i){u8}, {q})', '_mm_cvtsi128_si32((__m128i){v4})',
              '_mm_testz_si128((__m128i){b16}, (__m128i){b16})', 'a_low({v4})']
    STMT = ['{V4} = a_mem({v4}, (v4 *)&A[4 * {q}]);', '_mm_storeu_si128((__m128i *)&A[{q}], (__m128i){v4});',
            '_mm_storel_epi64((__m128i *)&A[{q}], (__m128i){v4});', '{V4} = (v4)_mm_loadl_epi64((__m128i *)&A[{q}]);']
    if AVX:
        INSN.update({
            'y8': ['(y8)(yfl({y8}) * yfl({y8}) - yfl({y8}))', '__builtin_convertvector({u8}, y8)', 'y_add({y8}, {y8})',
                   'y_clob({y8}, {y8})', '__builtin_shufflevector({v4}, {v4}, 0, 5, 1, 3, 4, 4, 7, 6)',
                   '(y8){{{i}, 3, {i}, {i}, 0, {i}, 9, {i}}}', '({y8} << ({y8} & 31))', '({y8} >> ({i} & 31))'],
            'y32': ['({y32} >> ({y32} & 7))', '({y32} / (({y32} & 15) | 1))'],
            'y16': ['__builtin_convertvector({b16}, y16)', '({y16} << ({i} & 15))'],
            'y4': ['__builtin_convertvector({v4}, y4)', '(y4){{{i}, {i}, {i}, 0}}'],
        })
        INSN['b16'].append('__builtin_convertvector({y16}, b16)')
        INSN['v4'] += ['__builtin_convertvector({y4}, v4)', '__builtin_shufflevector({y8}, {y8}, 1, 14, 6, 9)']
        INSN['l2'].append('__builtin_shufflevector({y4}, {y4}, 1, 6)')
        STMT += ['{Y8} = va_ysum(4, {y8}, {i}, d, {y8});', '{Y32} = *(y32 *)&A[8 * {o}];', '*(y16 *)&A[8 * {o}] = {y16};']
else:
    print('''AI v4 a_add(v4 a, v4 b) { v4 t; __asm__("add %0.4s, %1.4s, %2.4s" : "=w"(t) : "w"(a), "w"(b)); return t; }
AI v4 a_mix(v4 a, v4 b) { v4 t; __asm__("ushr %0.4s, %1.4s, #3\\n\\teor %0.16b, %0.16b, %2.16b" : "=&w"(t) : "w"(a), "w"(b)); return t; }
AI v4 a_blend(v4 a, v4 b, v4 m) { __asm__("bsl %0.16b, %1.16b, %2.16b" : "+w"(m) : "w"(a), "w"(b)); return m; }
AI v4 a_mem(v4 a, v4 *p) { __asm__("ldr q5, %1\\n\\tadd %0.4s, %0.4s, v5.4s\\n\\tstr %q0, %1" : "+w"(a), "+m"(*p) : : "v5"); return a; }
AI int a_low(v4 a) { int i; __asm__("fmov %w0, %s1" : "=r"(i) : "w"(a)); return i; }
AI v4 a_clob(v4 a, v4 b) { __asm__("mov v9.16b, %1.16b\\n\\tsub %0.4s, %0.4s, v9.4s" : "+w"(a) : "w"(b) : "v9", "v16", "v20", "v3"); return a; }
AI s8 a_half(s8 a, s8 b, s8 c) { __asm__("mla %0.8h, %1.8h, %2.h[3]" : "+w"(a) : "w"(b), "x"(c)); return a; }
AI int32x4x2_t a_zip(int32x4x2_t t) { int32x4x2_t o; __asm__("zip1 %S0.4s, %S1.4s, %T1.4s\\n\\tzip2 %T0.4s, %S1.4s, %T1.4s" : "=&w"(o) : "w"(t)); return o; }
AI uint8x16x4_t a_rot(uint8x16x4_t f) { __asm__("eor %S0.16b, %S0.16b, %V0.16b\\n\\tadd %V0.16b, %V0.16b, %T0.16b\\n\\tsub %T0.16b, %U0.16b, %S0.16b" : "+w"(f)); return f; }''')
    INSN = {
        'v4': ['(v4)vextq_s32((int32x4_t){v4}, (int32x4_t){v4}, {o})', '(v4)vzip1q_s32((int32x4_t){v4}, (int32x4_t){v4})',
               '(v4)vmaxq_s32((int32x4_t){v4}, (int32x4_t){v4})', '(v4)vmlaq_s32((int32x4_t){v4}, (int32x4_t){v4}, (int32x4_t){v4})',
               '(v4)vmlal_lane_s16((int32x4_t){v4}, (int16x4_t){d4}, (int16x4_t){d4}, {o})',
               '(v4)vsetq_lane_s32({i}, (int32x4_t){v4}, {o})', '(v4)vcombine_s32((int32x2_t){d2}, (int32x2_t){d2})',
               '(v4)vbslq_s32((uint32x4_t){u4}, (int32x4_t){v4}, (int32x4_t){v4})', '(v4)vdupq_n_s32({i})',
               'a_add({v4}, {v4})', 'a_mix({v4}, {v4})', 'a_blend({v4}, {v4}, {v4})', 'a_clob({v4}, {v4})',
               '(v4)vmulq_laneq_s32((int32x4_t){v4}, (int32x4_t){v4}, {o})'],
        'u8': ['(u8)vmull_u8((uint8x8_t){d8}, (uint8x8_t){d8})', '(u8)vpaddlq_u8((uint8x16_t){b16})',
               '(u8)vsraq_n_u16((uint16x8_t){u8}, (uint16x8_t){u8}, {q} + 1)'],
        'b16': ['(b16)vqtbl1q_u8((uint8x16_t){b16}, (uint8x16_t){b16})', '(b16)vrhaddq_u8((uint8x16_t){b16}, (uint8x16_t){b16})',
                '(b16)vqmovn_high_u16((uint8x8_t){d8}, (uint16x8_t){u8})',
                '(b16)vqtbl2q_u8((uint8x16x2_t){{{{(uint8x16_t){b16}, (uint8x16_t){b16}}}}}, (uint8x16_t){b16} & 63)',
                '(b16)vqtbx4q_u8((uint8x16_t){b16}, (uint8x16x4_t){{{{(uint8x16_t){b16}, (uint8x16_t){b16}, (uint8x16_t){b16}, (uint8x16_t){b16}}}}}, (uint8x16_t){b16})'],
        'l2': ['(l2)vpadalq_u32((uint64x2_t){l2}, (uint32x4_t){u4})', '(l2)vmull_s32((int32x2_t){d2}, (int32x2_t){d2})'],
        's8': ['(s8)vqdmulhq_s16((int16x8_t){s8}, (int16x8_t){s8})', 'a_half({s8}, {s8}, {s8})',
               '(s8)vmlaq_lane_s16((int16x8_t){s8}, (int16x8_t){s8}, (int16x4_t){d4}, {o})'],
        'u4': ['(u4)vabdq_u32((uint32x4_t){u4}, (uint32x4_t){u4})'],
        'd2': ['(d2)vget_high_s32((int32x4_t){v4})', '(d2)vmovn_s64((int64x2_t){l2})'],
        'd4': ['(d4)vpadd_s16((int16x4_t){d4}, (int16x4_t){d4})', '(d4)vqmovn_s32((int32x4_t){v4})'],
        'd8': ['(d8)vtbl1_u8((uint8x8_t){d8}, (uint8x8_t){d8})', '(d8)vshrn_n_u16((uint16x8_t){u8}, {o} + 1)'],
    }
    SCALAR = ['vaddvq_s32((int32x4_t){v4})', 'vgetq_lane_u8((uint8x16_t){b16}, {q})', 'vmaxvq_u16((uint16x8_t){u8})',
              'a_low({v4})', 'vget_lane_s16((int16x4_t){d4}, {o})']
    STMT = ['{V4} = a_mem({v4}, (v4 *)&A[4 * {q}]);',
            '{{ int32x4x2_t t = vld2q_s32(&A[{q}]); {V4} = (v4)t.val[1]; {V4} ^= (v4)t.val[0]; }}',
            '{{ int32x4x3_t t = {{{{(int32x4_t){v4}, (int32x4_t){v4}, (int32x4_t){v4}}}}}; vst3q_s32(&A[{q}], t); }}',
            '{{ uint8x16x4_t t = vld4q_u8((unsigned char *)&A[{q}]); {B16} = (b16)t.val[{o}]; t.val[1] ^= (uint8x16_t){b16}; vst4q_u8((unsigned char *)&A[{q}], t); }}',
            '{{ int32x4x2_t t = {{{{(int32x4_t){v4}, (int32x4_t){v4}}}}}; t = vld2q_lane_s32(&A[{q}], t, {o}); {V4} = (v4)t.val[0]; {V4} += (v4)t.val[1]; }}',
            '{{ int32x4x2_t t = vuzpq_s32((int32x4_t){v4}, (int32x4_t){v4}); {V4} = (v4)t.val[1]; {V4} -= (v4)t.val[0]; }}',
            '{{ int32x4x2_t t = {{{{(int32x4_t){v4}, (int32x4_t){v4}}}}}; t = a_zip(t); {V4} = (v4)t.val[1]; {V4} ^= (v4)t.val[0]; }}',
            '{{ uint8x16x4_t t = {{{{(uint8x16_t){b16}, (uint8x16_t){b16}, (uint8x16_t){b16}, (uint8x16_t){b16}}}}}; t = a_rot(t); {B16} = (b16)t.val[0]; {B16} += (b16)t.val[1]; {B16} ^= (b16)t.val[3]; }}']


class Func:
    def __init__(self):
        self.vars = {t: [] for t in VEC}
        self.ints = []
        self.dbl = []

    def leaf(self, t):
        if self.vars[t] and r.random() < .9:
            return r.choice(self.vars[t])
        same = [x for x in group(t) if self.vars[x]]
        if same and r.random() < .9:
            return f'(({t}){r.choice(self.vars[r.choice(same)])})' if (same := [x for x in same]) else ''
        n = VEC[t][1]
        return '(({}){{{}}})'.format(t, ', '.join(str(r.randint(0, 120)) for _ in range(n)))

    def fill(self, s, depth):
        """The template s with operands: {type} a value, {TYPE} a variable."""
        class Args(dict):
            def __missing__(me, key):
                raise KeyError(key)
        out, i = '', 0
        while i < len(s):
            if s.startswith('{{', i) or s.startswith('}}', i):
                out += s[i]
                i += 2
            elif s[i] == '{':
                e = s.index('}', i)
                key = s[i + 1:e]
                if key == 'k':
                    out += str(r.randint(0, 255))
                elif key == 'q':
                    out += str(r.randint(0, 3))
                elif key == 'o':
                    out += str(r.randint(0, 1))
                elif key == 'i':
                    out += self.int(0)
                elif key.isupper() or key[0].isupper():
                    out += r.choice(self.vars[key.lower()])
                else:
                    out += '(' + self.vec(key, depth - 1) + ')'
                i = e + 1
            else:
                out += s[i]
                i += 1
        return out

    def int(self, depth):
        c = r.random()
        if depth > 0 and c < .3:
            return self.fill(r.choice(SCALAR), 1)
        if depth > 0 and c < .6:
            return f'({self.int(depth - 1)} {r.choice("+-*^")} {self.int(depth - 1)})'
        if c < .7 and any(self.vars.values()):
            t = r.choice([t for t in VEC if self.vars[t]])
            i = str(r.randrange(VEC[t][1])) if r.random() < .8 else f'({r.choice(self.ints)} & {VEC[t][1] - 1})'
            return f'(int){r.choice(self.vars[t])}[{i}]'
        return r.choice(self.ints + [str(r.randint(-99, 99))])

    def vec(self, t, depth):
        lane, n, bits = VEC[t]
        c = r.random()
        if depth <= 0 or c < .12:
            return self.leaf(t)
        if c < .5:
            op = r.choice('+-*&|^') if bits != 64 else r.choice('+-&|^')
            return f'({self.vec(t, depth - 1)} {op} {self.vec(t, depth - 1)})'
        if c < .56:
            return f'({self.vec(t, depth - 1)} {r.choice(["<<", ">>"])} {r.randrange(bits)})'
        if c < .62:
            return f'({t})({self.vec(t, depth - 1)} {r.choice(["<", ">", "==", "!=", ">="])} {self.vec(t, depth - 1)})'
        if c < .66:
            idx = ', '.join(str(r.randrange(2 * n)) for _ in range(n))
            return f'__builtin_shufflevector({self.vec(t, 1)}, {self.vec(t, 1)}, {idx})'
        if c < .7 and t == 'v4':
            return f'(v4)(fl({self.vec(t, 1)}) * fl({self.vec(t, 1)}) + fl({self.vec(t, 1)}))'
        if c < .74 and t == 'l2':
            return f'(l2)(db({self.vec(t, 1)}) * db({self.vec(t, 1)}) - db({self.vec(t, 1)}))'
        if c < .78:
            return f'({self.vec(t, depth - 1)} + ({lane}){self.int(1)})'
        if t in INSN:
            return self.fill(r.choice(INSN[t]), depth - 1)
        return f'(~{self.vec(t, depth - 1)})'


sigs = []


def make(n):
    f = Func()
    params = []
    kinds = r.choices(['v4', 'u8', 'b16', 'l2', 's8', 'd2', 'd8', 'int', 'int', 'double', 'two', 'three', 'mixed', 'four'] +
                      (HUGE + ['ytwo', 'yone']) * AVX, k=r.randint(1, 11))
    pre = []
    for i, k in enumerate(kinds):
        params.append(f'{k} p{i}')
        if k in VEC:
            f.vars[k].append(f'p{i}')
        elif k == 'int':
            f.ints.append(f'p{i}')
        elif k == 'double':
            f.dbl.append(f'p{i}')
        elif k == 'two':
            f.vars['v4'] += [f'p{i}.a', f'p{i}.b']
        elif k == 'ytwo':
            f.vars['y8'] += [f'p{i}.a', f'p{i}.b']
        elif k == 'yone':
            f.vars['y4'].append(f'p{i}.a')
        elif k == 'three':
            f.vars['u4'] += [f'p{i}.v[{j}]' for j in range(3)]
        elif k == 'four':
            f.vars['b16'] += [f'p{i}.v[{j}]' for j in range(4)]
        else:
            f.vars['l2'].append(f'p{i}.v')
            f.ints.append(f'p{i}.k')
    f.ints.append('n')
    ret = r.choice(['v4', 'v4', 'b16', 'l2', 'd2', 'd8', 'two', 'three', 'four', 'mixed', 'int'] + ['y8', 'y32', 'y4', 'ytwo', 'yone'] * AVX)
    how = r.choice(['NI', 'NI', 'NI', 'AI', 'static'])
    if how == 'NI':
        how = 'NI static'
    out = [f'{how} {ret} fn{n}(int n{"".join(", " + p for p in params)}) {{']
    out.append(f'  int A[24] __attribute__((aligned({32 if AVX else 16}))); memcpy(A, G + (n & 63), sizeof A);')
    for i in range(r.randint(5, 24)):
        t = r.choice(WIDE + ['v4', 'v4', 'b16'] + HUGE * 3 + (SMALL if r.random() < .5 else []))
        out.append(f'  {t} x{i} = {f.vec(t, 1)};')
        f.vars[t].append(f'x{i}')
    for t in ['v4', 'b16'] + ['y8', 'y32', 'y16'] * AVX:
        out.append(f'  {t} y{t} = {f.vec(t, 1)};')
        f.vars[t].append('y' + t)
    out.append(f'  int j = {f.int(1)}; double d = n & 15;')
    f.ints.append('j')
    f.dbl.append('d')

    def statement(depth, ind, loops):
        c = r.random()
        if c < .2:
            out.append(ind + f.fill(r.choice(STMT), 1))
        elif c < .28:
            out.append(f'{ind}{r.choice([x for x in f.ints if x != "n" and x[0] != "i"])} = {f.int(2)};')
        elif c < .32:
            out.append(f'{ind}d = (double)((int)d & 1023) * 3 + {r.randint(1, 9)};')
        elif c < .36:
            out.append(f'{ind}{r.choice(f.vars["v4"])} ^= *(v4u *)&A[{f.int(0)} & 15];')
        elif c < .39:
            t = r.choice([t for t in VEC if f.vars[t]])
            out.append(f'{ind}{r.choice(f.vars[t])}[{f.int(0)} & {VEC[t][1] - 1}] = {f.int(1)};')
        elif c < .5 and sigs and loops < 2:
            call(ind)
        elif c < .54:
            k = r.randint(1, 9)
            args = [[f'({f.vec("v4", 1)})', f.int(1), 'd'][i % 3] for i in range(k)]
            out.append(f'{ind}{r.choice(f.vars["v4"])} = va_sum({k}, {", ".join(args)});')
        elif c < .62 and depth < 2:
            out.append(f'{ind}for (int i{depth} = 0; i{depth} < {r.randint(1, 4)}; i{depth}++) {{')
            f.ints.append(f'i{depth}')
            for _ in range(r.randint(1, 6)):
                statement(depth + 1, ind + '  ', loops + 1)
            f.ints.remove(f'i{depth}')
            out.append(ind + '}')
        elif c < .7 and depth < 3:
            out.append(f'{ind}if ({f.int(1)} & {r.choice([1, 2, 4])}) {{')
            for _ in range(r.randint(1, 3)):
                statement(depth + 1, ind + '  ', loops)
            out.append(ind + '}')
        else:
            t = r.choice([t for t in VEC if f.vars[t]])
            out.append(f'{ind}{r.choice(f.vars[t])} = {f.vec(t, 3)};')

    def value(k):
        if k in VEC:
            return f.vec(k, 1)
        if k == 'int':
            return f.int(1)
        if k == 'double':
            return r.choice(f.dbl)
        if k == 'two':
            return f'(two){{{f.vec("v4", 1)}, {f.vec("v4", 1)}}}'
        if k == 'mixed':
            return f'(mixed){{{f.int(0)}, {f.vec("l2", 1)}}}'
        if k == 'ytwo':
            return f'(ytwo){{{f.vec("y8", 1)}, {f.vec("y8", 1)}}}'
        if k == 'yone':
            return f'(yone){{{f.vec("y4", 1)}}}'
        t, m = ('u4', 3) if k == 'three' else ('b16', 4)
        return f'({k}){{{{{", ".join(f.vec(t, 1) for _ in range(m))}}}}}'

    def call(ind):
        m, kinds2, ret2 = r.choice(sigs[-4:])
        args = ', '.join([f'n + {r.randint(1, 9)}'] + [value(k) for k in kinds2])
        name = f'fn{m}' if r.random() < .8 else f'(*ptr{m})'
        if ret2 in VEC and f.vars[ret2]:
            out.append(f'{ind}{r.choice(f.vars[ret2])} {r.choice(["", "^", "+"])}= {name}({args});')
        elif ret2 == 'int':
            out.append(f'{ind}j ^= {name}({args});')
        else:
            part = STRUCT.get(ret2)
            to = f'{r.choice(f.vars[part[0]])} = t{part[1]}; ' if part and f.vars[part[0]] else ''
            out.append(f'{ind}{{ {ret2} t = {name}({args}); {to}j += ((int *)&t)[1]; }}' if ret2 != 'mixed' else
                       f'{ind}{{ {ret2} t = {name}({args}); {to}j += t.k; }}')

    for _ in range(r.randint(6, 16)):
        statement(0, '  ', 0)
    out.append('  note(A, sizeof A); note(&j, 4); note(&d, 8);')
    for t in VEC:
        for v in f.vars[t]:
            if r.random() < .8:
                out.append(f'  note(&{v}, sizeof {v});')
    out.append(f'  return {value(ret)};\n}}')
    print('\n'.join(out))
    print(f'static {ret} (*volatile ptr{n})(int{"".join(", " + k for k in kinds)}) = fn{n};')
    sigs.append((n, kinds, ret))


N = 7
for i in range(N):
    make(i)

f = Func()
f.ints = ['3', '1000003']
print('int main(void) {\n  for (int i = 0; i < 256; i++)\n    G[i] = i * 0x01234567 ^ i << 9;')
for n, kinds, ret in sigs:
    def const(k):
        if k in VEC:
            return '({}){{{}}}'.format(k, ', '.join(str(r.randint(-3000 if VEC[k][1] < 8 else 0, 250)) for _ in range(VEC[k][1])))
        if k in ('int', 'double'):
            return str(r.randint(-50, 50))
        if k == 'two':
            return f'(two){{{const("v4")}, {const("v4")}}}'
        if k == 'mixed':
            return f'(mixed){{5, {const("l2")}}}'
        if k == 'ytwo':
            return f'(ytwo){{{const("y8")}, {const("y8")}}}'
        if k == 'yone':
            return f'(yone){{{const("y4")}}}'
        t, m = ('u4', 3) if k == 'three' else ('b16', 4)
        return f'({k}){{{{{", ".join(const(t) for _ in range(m))}}}}}'
    args = ', '.join([str(n)] + [const(k) for k in kinds])
    size = 'sizeof t' if ret != 'mixed' else '4'
    print(f'  {{ {ret} t = fn{n}({args}); note(&t, {size}); printf("fn{n} %llx\\n", sum); }}')
print('  return 0;\n}')
