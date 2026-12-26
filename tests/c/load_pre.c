// Loads whose value some of the ways into a block already have (load_pre in
// ir_opt.c), and (x + c) - c.
#include "test.h"

#define NI __attribute__((noinline))
static int depth, other;
static struct { short s; signed char c; unsigned char u; long l; float f; double d; } g;
NI static void touch(int *p) { if (p) (*p)++; }
NI static int id(int x) { return x; }

// The value of the last iteration's store.
NI static int counter(int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    depth++;
    s += id(i) + depth;
    depth--;
  }
  return s;
}
// The other way changes it, or may.
NI static int join(int *p, int *q, int c) {
  int a = *p;
  if (c > 5)
    *q = c;
  else if (c < 0)
    touch(p);
  return a * 100 + *p;
}
// A constant on one way.
NI static int constant(int c) {
  if (c)
    other = 7;
  else
    touch(&other);
  return other;
}
// Narrow and floating members.
NI static double members(int n) {
  double r = 0;
  for (int i = 0; i < n; i++) {
    g.s += 1000;
    g.c += 50;
    g.u += 100;
    g.l -= 3;
    g.f += 0.5f;
    g.d *= 1.5;
    r += g.s + g.c + g.u + g.l + g.f + g.d;
    if (i & 1)
      touch(&other);
  }
  return r;
}
// The address changes in the loop.
struct node { struct node *next; int v; };
NI static int walk(struct node *p) {
  int s = 0;
  while (p) {
    p->v += 2;
    s = s * 10 + p->v;
    p = p->next;
  }
  return s;
}
NI static int moving(int *a, int n) {
  int i = 0, s = a[0];
  do {
    s += a[i];
    i++;
    a[i] = s;
  } while (i < n);
  return s;
}
// Loops in each other.
NI static int nested(int *p, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    *p += i;
    for (int j = 0; j < i; j++) {
      *p ^= j;
      s += *p;
      if (s > 1000)
        s -= *p * 3;
    }
    s += *p;
  }
  return s;
}
// Only read if the loop goes on.
NI static int guarded(int *p, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += *p;
    if (i == 2)
      id(0);
    else
      *p = i;
  }
  return s;
}
// A volatile object is read each time.
static volatile int vol;
NI static int vols(int n) {
  int s = 0;
  while (n--) {
    s += vol;
    vol = s;
  }
  return s;
}
NI static unsigned undone(unsigned x, int c, unsigned *out) {
  unsigned y = x + 5;
  *out = y;
  if (c)
    return y - 5;
  int z = (int)y - 0x7fffffff;
  *out += z;
  return z + 0x7fffffffu;
}
NI static long undone_loop(long x, int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    long y = x + 3;
    other = (int)y;
    x = y - 3 + (id(i) & 1);
    s += x;
  }
  return s;
}

int main(void) {
  ASSERT(55, counter(10));
  ASSERT(0, depth);
  int a = 3, b = 4;
  ASSERT(303, join(&a, &b, 1));
  ASSERT(306, join(&a, &a, 6));
  ASSERT(606, join(&a, &b, 6));
  ASSERT(607, join(&a, &b, -1));
  ASSERT(7, constant(1));
  ASSERT(8, constant(0));
  g.d = 1;
  ASSERT(1, members(5) == 1000 * 15 + (50 + 100 - 106 - 56 - 6) + (100 + 200 + 44 + 144 + 244) - 45 + 7.5 + 19.78125);
  struct node n3 = {0, 3}, n2 = {&n3, 2}, n1 = {&n2, 1};
  ASSERT(345, walk(&n1));
  ASSERT(0, walk(0));
  int v[6] = {1, 1, 1, 1, 1, 1};
  ASSERT(64, moving(v, 5) * 2 - 0);
  a = 1;
  ASSERT(245, nested(&a, 6));
  ASSERT(0, guarded(0, 0));
  a = 9;
  ASSERT(9 + 0 + 1 + 1 + 3, guarded(&a, 5));
  vol = 1;
  ASSERT(8, vols(4));
  unsigned o;
  ASSERT(7, undone(7, 1, &o));
  ASSERT(12, o);
  ASSERT(12, undone(7, 0, &o));
  ASSERT((int)(12 + 12 - 0x7fffffffu), (int)o);
  ASSERT(10 + 11 + 11 + 12 + 12, undone_loop(10, 5));
  printf("OK\n");
  return 0;
}
