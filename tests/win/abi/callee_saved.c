// Callee-saved registers (rbx, rbp, rdi, rsi, r12-r15, xmm6-xmm15) survive
// calls into each half: callee_saved.S fills them with sentinels around a
// call and reports any that changed. The work functions keep many integer
// and floating values live across calls (so the allocator uses the
// callee-saved registers) and call clobber_volatile, which trashes every
// caller-saved register, in between.
#include "common.h"

u64 check_saved(i64 (*fn)(i64), i64 arg, i64 *result);
void clobber_volatile(void);
i64 opaque(i64 x);

#ifdef ABI_CALLEE
i64 opaque(i64 x) { clobber_volatile(); return x ^ 0x55; }

i64 work_int(i64 s) {
  i64 a = s + 1, b = s * 3, c = s - 7, d = s ^ 0x1234, e = s << 3, f = s >> 1, g = s | 9,
      h = s & 0xFF, i = s * s, j = s + 100, k = s - 100, l = s * 7, m = s + 13, n = s ^ 77;
  for (int r = 0; r < 3; r++) {
    a += opaque(b); b += opaque(c); c ^= opaque(d); d -= opaque(e); e += opaque(f);
    f += g; g += h; h += i; i ^= j; j += k; k += l; l += m; m += n; n += a;
  }
  return a + b + c + d + e + f + g + h + i + j + k + l + m + n;
}

double dopaque(double x) { clobber_volatile(); return x * 0.5; }

i64 work_fp(i64 s) {
  double a = s + 0.5, b = s * 1.5, c = s - 2.25, d = s / 3.0, e = s * 0.125, f = s + 7,
         g = s - 9, h = s * s, i = s + 0.75, j = s * 2.5, k = s - 0.5, l = s + 3.5;
  for (int r = 0; r < 3; r++) {
    a += dopaque(b); b += dopaque(c); c -= dopaque(d); d += dopaque(e);
    e += f; f += g; g -= h; h += i; i += j; j -= k; k += l; l += a;
  }
  return (i64)(a + b + c + d + e + f + g + h + i + j + k + l);
}

// Integer and floating pressure together, with a struct result in between.
typedef struct { i64 x, y, z; } T3;
T3 mk(i64 v) { T3 t = {v, v + 1, v + 2}; clobber_volatile(); return t; }
i64 work_mix(i64 s) {
  i64 a = s, b = s * 2, c = s * 3, d = s * 4, e = s * 5, f = s * 6;
  double p = s * 0.5, q = s * 0.25, r = s * 0.125, t = s * 1.5, u = s * 2.5, v = s * 3.5;
  for (int n = 0; n < 4; n++) {
    T3 m = mk(a + n);
    a += m.x; b += m.y; c += m.z;
    p += dopaque(q); q += r; r += t; t += u; u += v; v += p;
    d += opaque(e); e += f; f += a;
  }
  return a + b + c + d + e + f + (i64)(p + q + r + t + u + v);
}
#else
i64 work_int(i64);
i64 work_fp(i64);
i64 work_mix(i64);

int main(void) {
  i64 r = 0;
  u64 bad = check_saved(work_int, 5, &r);
  printf("work_int %lld clobbered %llx\n", r, bad);
  bad = check_saved(work_fp, 3, &r);
  printf("work_fp %lld clobbered %llx\n", r, bad);
  bad = check_saved(work_mix, 2, &r);
  printf("work_mix %lld clobbered %llx\n", r, bad);
  bad = check_saved(opaque, 1, &r);
  printf("opaque %lld clobbered %llx\n", r, bad);
  return 0;
}
#endif
