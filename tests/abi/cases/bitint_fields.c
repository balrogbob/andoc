// requires: _BitInt
// gcc-opt: -O2
// Layout of _BitInt bit-fields, seen through the bytes of structures whose
// storage is cleared first, and through the other compiler's reads and writes.
#include <string.h>
#include "../common.h"

#define FIELDS(X)                                                              \
  X(a, { int x : 20; _BitInt(65) f : 50; int y : 3; })                         \
  X(b, { char x; unsigned _BitInt(100) f : 90; unsigned y : 7; })              \
  X(c, { int x : 3; _BitInt(200) f : 199; int y : 9; })                        \
  X(d, { int x : 20; _BitInt(65) : 0; int f : 9; int y : 3; })                 \
  X(e, { int x : 5; _BitInt(33) f : 33; int y : 11; })                         \
  X(g, { short x; _BitInt(17) f : 14; _BitInt(9) y : 9; })                     \
  X(h, { int x : 31; _BitInt(65) : 7; int f : 5; int y : 3; })                 \
  X(i, { unsigned x : 7; unsigned _BitInt(130) f : 130; int y : 1; })          \
  X(j, { unsigned x : 7; _BitInt(300) f : 65; char y; })
#define PACKED(X)                                                              \
  X(p, { int x : 20; _BitInt(65) f : 50; int y : 3; } __attribute__((packed))) \
  X(q, { char x : 3; unsigned _BitInt(200) f : 187; int y : 13; } __attribute__((packed)))

#define DECL(n, body)                                                          \
  typedef struct { char lead; struct n body in; char tail; } T_##n;            \
  void set_##n(T_##n *p, int v);                                               \
  void get_##n(const T_##n *p);
FIELDS(DECL)
PACKED(DECL)

union u1 { _BitInt(300) f : 5; };
union u2 { char c; unsigned _BitInt(300) f : 65; };
union u3 { char c; unsigned _BitInt(40) f : 9; } __attribute__((packed));

#ifdef ABI_CALLEE
#define DEF(n, body)                                                           \
  void set_##n(T_##n *p, int v) {                                              \
    p->in.x = v;                                                               \
    p->in.f = v;                                                               \
    p->in.f *= 1000003;                                                        \
    p->in.f -= 7;                                                              \
    p->in.y = v + 1;                                                           \
    p->lead = 1;                                                               \
    p->tail = 2;                                                               \
  }                                                                            \
  void get_##n(const T_##n *p) {                                               \
    printf(#n " %d %d %d %d %d %d\n", p->lead, p->tail, (int)p->in.x,          \
           (int)p->in.y, (int)p->in.f, (int)(p->in.f >> (sizeof 1 + 1)));      \
  }
FIELDS(DEF)
PACKED(DEF)
#else
#define RUN(n, body)                                                           \
  {                                                                            \
    T_##n t;                                                                   \
    printf(#n " %d %d %d\n", (int)sizeof t, (int)_Alignof(struct n),           \
           (int)((char *)&t.in - (char *)&t));                                 \
    for (int v = -2; v < 90; v += 13) {                                        \
      memset(&t, 0, sizeof t);                                                 \
      set_##n(&t, v);                                                          \
      show_bytes(#n, &t, sizeof t);                                            \
      memset(&t, 0, sizeof t);                                                 \
      t.in.f = v * 3;                                                          \
      t.in.x = v;                                                              \
      t.in.y = v;                                                              \
      show_bytes(#n, &t, sizeof t);                                            \
      get_##n(&t);                                                             \
    }                                                                          \
  }
int main(void) {
  FIELDS(RUN)
  PACKED(RUN)
  printf("%d %d %d\n", (int)sizeof(union u1), (int)sizeof(union u2), (int)sizeof(union u3));
  return 0;
}
#endif
