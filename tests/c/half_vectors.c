// Vectors of _Float16 are storage: elements, initializers, shuffles, copies; and
// atomic operations with a _Float16. The expected text is the output with gcc's code.
#include <stdio.h>
#include <string.h>
typedef _Float16 H;
typedef H v8 __attribute__((vector_size(16)));
typedef H v4 __attribute__((vector_size(8)));
#define N __attribute__((noinline))
typedef short typedef_m __attribute__((vector_size(16)));
static unsigned bits(H h) { unsigned short s; memcpy(&s, &h, 2); return s; }
static void show(v8 v) { unsigned short s[8]; memcpy(s, &v, 16); for (int i = 0; i < 8; i++) printf("%x ", s[i]); puts(""); }
v8 gl = {1, 2.5, 3, 4, 5, 6, 7, 1.0/3};
N v8 set(v8 a, int i, H b) { a[i] = b; a[1] = 9; a[2] += b; return a; }
N H get(v8 a, int i) { return a[i] + a[2]; }
N v8 mk(H a, H b) { return (v8){a, 2, b, a + b}; }
N v8 cp(v8 *p) { v8 t = *p; p[1] = t; return t; }
N v4 half4(H a) { v4 r = {a, a, 1, a}; return r; }
struct S { H a; v8 v; H b; } s;
H at = 1;
N H atom(H v) { __atomic_store(&at, &v, 5); H o; __atomic_exchange(&at, &v, &o, 5); H e = 4, w = 9; int ok = __atomic_compare_exchange(&at, &e, &w, 0, 5, 5); __atomic_load(&at, &o, 5); return o + ok; }
N H ld(H *p) { return __atomic_load_n((short *)p, 5); }
N v8 sh(v8 a, v8 b) { return __builtin_shuffle(a, b, (typedef_m){0, 9, 2, 11, 4, 13, 6, 15}); }
int main() {
  show(gl); show(set(gl, 5, 0.1f)); printf("%x\n", bits(get(gl, 7))); show(mk(1, 3));
  v8 a[2] = {gl}; show(cp(a)); show(a[1]); v4 q = half4(7); printf("%x %x\n", bits(q[0]), bits(q[2]));
  s.v = gl; s.b = s.v[3]; s.a = s.v[0] * s.b; printf("%x %x\n", bits(s.a), bits(s.b));
  printf("%g\n", (double)atom(4)); show(sh(gl, a[1])); 
  v8 c = 1 ? gl : a[0]; show(c); show(-1 ? c : c);
  H x = 3, y = 4, t = x; x = y; y = t; int n = x > y ? 1 : 2; printf("%d\n", n);
  printf("%d\n", (int)__builtin_fabs(-x)); H z[3][2] = {{1, 2}, {3}, {4, 5}}; H (*p)[2] = z; p++; printf("%g\n", (double)(*p)[0]);
}
