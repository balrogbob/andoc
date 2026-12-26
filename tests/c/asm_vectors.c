// asm statements with vectors in registers and memory, and on aarch64 with
// structures of vectors as lists of registers (%S0 to %V0). The expected text is
// the output with gcc's code.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char text[1000];
static void add_text(const char *f, ...) {
  va_list ap;
  va_start(ap, f);
  size_t n = strlen(text);
  vsnprintf(text + n, sizeof text - n, f, ap);
  va_end(ap);
}

#ifdef __x86_64__
#include <emmintrin.h>
typedef int v4 __attribute__((vector_size(16)));
typedef unsigned char b16 __attribute__((vector_size(16)));
typedef int v2 __attribute__((vector_size(8)));
static inline v4 add(v4 a, v4 b) { v4 r; __asm__("movdqa %1, %0; paddd %2, %0" : "=&x"(r) : "x"(a), "x"(b)); return r; }
static inline v4 addm(v4 a, v4 *b) { __asm__("paddd %1, %0" : "+x"(a) : "m"(*b)); return a; }
static inline v4 addx(v4 a, v4 b) { __asm__("paddd %1, %0" : "+x"(a) : "xm"(b)); return a; }
static inline void st(v4 *p, v4 a) { __asm__("movdqu %1, %0" : "=m"(*p) : "x"(a)); }
static inline b16 blend(b16 a, b16 b, b16 m) { __asm__("pblendvb %2, %1, %0" : "+x"(a) : "x"(b), "Yz"(m)); return a; }
static inline int low(v4 a) { int r; __asm__("movd %1, %0" : "=r"(r) : "x"(a)); return r; }
static inline v4 tie(v4 a) { v4 r; __asm__("pslld $3, %0" : "=x"(r) : "0"(a)); return r; }
static inline v2 small(v2 a) { v2 r; __asm__("paddd %1, %0" : "=x"(r) : "x"(a), "0"(a)); return r; }
static inline v4 loc(v4 a) { register v4 q __asm__("xmm5") = a; __asm__("paddd %%xmm5, %0" : "+x"(q)); return q; }
static void p(v4 a) { add_text("%d %d %d %d\n", a[0], a[1], a[2], a[3]); }

// More live vectors than registers: operands come from the frame and go there.
__attribute__((noinline)) static v4 pressure(const v4 *p, int n) {
  v4 a[17];
  v4 b0 = p[0], b1 = p[1], b2 = p[2], b3 = p[3], b4 = p[4], b5 = p[5], b6 = p[6], b7 = p[7], b8 = p[8], b9 = p[9];
  v4 c0 = p[1] ^ p[2], c1 = p[3] ^ p[4], c2 = p[5] ^ p[6], c3 = p[7] ^ p[8], c4 = p[9] ^ p[0], c5 = p[2] ^ p[9], c6 = p[4] ^ p[8], c7 = p[1] ^ p[7];
  for (int i = 0; i < n; i++) {
    __asm__("paddd %2, %0\n\tpaddd %3, %1" : "+x"(b0), "+x"(b9) : "xm"(b1), "x"(c7));
    __asm__("pxor %2, %0\n\tpaddd %3, %1" : "+x"(b2), "+x"(c1) : "xm"(b3), "xm"(b0));
    __asm__("paddd %2, %0\n\tpxor %3, %1" : "+xm"(b4), "+x"(c2) : "x"(b5), "x"(c0));
    __asm__("pblendvb %2, %1, %0" : "+x"(b6) : "x"(b7), "Yz"(c3 << 3));
    __asm__("paddd %1, %0\n\tpxor %3, %0" : "=&x"(c4) : "x"(b8), "0"(c5), "x"(c6));
    c5 += c4; c6 ^= b9; c0 += b2; c3 -= b6; b7 ^= c2; b8 += b4; b1 += c1; b3 ^= b0; b5 += c5; c7 -= c6;
  }
  a[0] = b0; a[1] = b1; a[2] = b2; a[3] = b3; a[4] = b4; a[5] = b5; a[6] = b6; a[7] = b7; a[8] = b8; a[9] = b9;
  a[10] = c0; a[11] = c1; a[12] = c2; a[13] = c3; a[14] = c4; a[15] = c5; a[16] = c6 ^ c7;
  v4 r = {0};
  for (int i = 0; i < 17; i++)
    r = (r << 1) + (r << 3) + a[i];
  return r;
}

static void run(void) {
 static v4 z[10]; for (int i = 0; i < 40; i++) ((int *)z)[i] = i * 0x1234567;
 p(pressure(z, 7));
 v4 t[4] = {{1,2,3,4},{5,6,7,8},{9,10,11,12}}; v4 s = {0};
 for (int i = 0; i < 3; i++) { s = add(s, t[i]); s = addm(s, &t[i]); s = addx(s, t[2]); s = tie(s); }
 p(s); st(&t[3], s); p(t[3]); p((v4)blend((b16)s, (b16)t[0], (b16){0,0,0,0x80,0,0,0,0,0,0xff})); add_text("%d\n", low(s)); v2 a = small((v2){3,4}); add_text("%d %d\n", a[0], a[1]); p(loc(t[1])); }
static const char expected[] =
  "-1322421416 1059716492 1531388280 567677968\n"
  "7064 8816 10568 12320\n"
  "7064 8816 10568 12320\n"
  "7064 8816 72 12320\n"
  "7064\n"
  "6 8\n"
  "10 12 14 16\n";
#else
#include <arm_neon.h>
static inline int32x4_t add(int32x4_t a, int32x4_t b) { int32x4_t r; __asm__("add %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b)); return r; }
static inline int32x4x2_t ld2(const int *p) { int32x4x2_t r; __asm__("ld2 {%S0.4s - %T0.4s}, %1" : "=w"(r) : "Q"(*(const int (*)[8])p)); return r; }
static inline uint8x16x4_t ld4(const unsigned char *p) { uint8x16x4_t r; __asm__("ld4 {%S0.16b - %V0.16b}, [%1]" : "=w"(r) : "r"(p) : "memory"); return r; }
static inline void st2(int *p, int32x4x2_t v) { __asm__("st2 {%S1.4s - %T1.4s}, %0" : "=Q"(*(int (*)[8])p) : "w"(v)); }
static inline int16x8_t mla(int16x8_t a, int16x8_t b, int16x4_t c) { __asm__("mla %0.8h, %1.8h, %2.h[1]" : "+w"(a) : "w"(b), "x"(c)); return a; }
static inline uint8x8_t tbl(uint8x16x2_t t, uint8x8_t i) { uint8x8_t r; __asm__("tbl %0.8b, {%S1.16b - %T1.16b}, %2.8b" : "=w"(r) : "w"(t), "w"(i)); return r; }
static inline int32x4x2_t inc(int32x4x2_t v) { __asm__("add %S0.4s, %S0.4s, %T0.4s\n\tadd %T0.4s, %T0.4s, %S0.4s" : "+w"(v)); return v; }
static inline float low(float32x4_t a) { float r; __asm__("fadd %s0, %s1, %s1" : "=w"(r) : "w"(a)); return r; }
static inline uint8x16_t ldq(const unsigned char *p) { uint8x16_t r; __asm__("ldr %q0, %1" : "=w"(r) : "m"(*(const uint8x16_t *)p)); return r; }

// More live vectors than registers: operands come from the frame and go there.
__attribute__((noinline)) static int32x4_t pressure(const int *p, int n) {
  int32x4x4_t a = vld1q_s32_x4(p), b = vld1q_s32_x4(p + 16), c = vld1q_s32_x4(p + 32), d = vld1q_s32_x4(p + 48);
  int32x4x2_t e = vld1q_s32_x2(p + 5), f = vld1q_s32_x2(p + 9);
  for (int i = 0; i < n; i++) {
    __asm__("add %S0.4s, %S0.4s, %V1.4s\n\teor %T0.16b, %T0.16b, %U1.16b\n\tadd %U0.4s, %U0.4s, %T1.4s\n\teor %V0.16b, %V0.16b, %S1.16b" : "+w"(a) : "w"(b));
    __asm__("zip1 %S0.4s, %S2.4s, %S1.4s\n\tzip2 %T0.4s, %S2.4s, %T1.4s" : "=&w"(e) : "w"(f), "w"(e));
    __asm__("mls %S0.4s, %T1.4s, %2.s[3]\n\tsub %V0.4s, %V0.4s, %S1.4s" : "+w"(c) : "w"(e), "x"(d.val[1]));
    __asm__("tbl %S0.16b, {%S1.16b - %V1.16b}, %2.16b" : "=w"(d) : "0"(d), "w"(vandq_s32(a.val[0], vdupq_n_s32(0x3f3f3f3f))));
    b.val[i & 3] = vaddq_s32(b.val[i & 3], d.val[0]);
    f.val[i & 1] = veorq_s32(f.val[i & 1], c.val[3]);
  }
  int32x4_t r = vdupq_n_s32(0);
  for (int i = 0; i < 4; i++)
    r = veorq_s32(vmulq_n_s32(r, 31), vaddq_s32(vaddq_s32(a.val[i], b.val[i]), vsubq_s32(c.val[i], d.val[i])));
  return vaddq_s32(vaddq_s32(r, veorq_s32(e.val[0], f.val[1])), vsubq_s32(e.val[1], f.val[0]));
}

static void run(void) {
 static int z[80]; for (int i = 0; i < 80; i++) z[i] = i * 0x1234567;
 int32x4_t pr = pressure(z, 7); add_text("%d %d %d %d\n", pr[0], pr[1], pr[2], pr[3]);
 static int t[16] = {1,2,3,4,5,6,7,8,9,10,11,12}; static unsigned char b[80]; for (int i = 0; i < 80; i++) b[i] = i * 3;
 int32x4_t s = vdupq_n_s32(0); int32x4x2_t w = ld2(t); for (int i = 0; i < 3; i++) { w = inc(w); s = add(s, w.val[i & 1]); st2(t, w); }
 for (int i = 0; i < 8; i++) add_text("%d ", t[i]); add_text("%d %d\n", s[0], s[3]);
 uint8x16x4_t q = ld4(b); uint8x16x2_t tt = {{q.val[1], q.val[3]}}; uint8x8_t r = tbl(tt, (uint8x8_t){0, 5, 17, 31, 40, 2, 3, 1});
 for (int i = 0; i < 8; i++) add_text("%d ", r[i]); 
 int16x8_t m = mla(vdupq_n_s16(3), vdupq_n_s16(5), (int16x4_t){7, 11}); add_text("%d %f %d\n", m[4], low((float32x4_t){2.5f}), ldq(b + 1)[5]); }
static const char expected[] =
  "33772192 -627888301 -268872107 1602332755\n"
  "21 34 47 76 73 118 99 160 37 175\n"
  "3 63 21 189 0 27 39 15 58 5.000000 18\n";
#endif

int main(void) {
  run();
  if (strcmp(text, expected)) {
    printf("%s", text);
    return 1;
  }
  printf("OK\n");
  return 0;
}
