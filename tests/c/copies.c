// Loops that update a value and go on with the new one, also needed after
// other loops and calls.
#include "test.h"
#define NI __attribute__((noinline))
NI double call(double x) { return x * 0.5; }
NI int icall(int x) { return x ^ 5; }

NI double three(int n, int m) {
  double a = 0, b = 0, c = 0, x = 1, y = 2, z = 3, s = 0;
  for (int i = 0; i < n; i++) {
    double a2 = a + x * 0.5, b2 = b + y * 0.5, c2 = c + z * 0.5;
    a = a2, b = b2, c = c2;
    double x2 = x - a2 * 0.25, y2 = y - b2 * 0.25, z2 = z - c2 * 0.25;
    x = x2, y = y2, z = z2;
  }
  for (int i = 0; i < m; i++)
    s += call(i);
  return s + a * x + b * y + c * z;
}
NI long ints(int n, int m) {
  int a = 1, b = 2, last = 0, s = 0;
  for (int i = 0; i < n; i++) {
    int t = a * 3 + b;
    last = b;
    a = t;
    b = t ^ i;
    if (b & 1) last += t;
  }
  for (int i = 0; i < m; i++) s += icall(i + b);
  return s + last * 100L + a;
}
// Two ways out of the loop, and a value that changes after it.
NI int two(const int *p, int n) {
  int x = 0, prev = 0, i;
  for (i = 0; i < n; i++) {
    int y = x + p[i];
    x = y;
    if (y > 20) { prev = y * 2; break; }
    x += y & 1;
  }
  for (int k = 0; k < 3; k++) { x += prev; prev = icall(x); }
  return x + prev + i;
}
NI int swap(int n) {
  int a = 1, b = 2, c = 3;
  while (n--) { int t = a; a = b; b = c; c = t; icall(t); }
  return a * 100 + b * 10 + c;
}
// Tail recursion that shows only once helpers are inlined.
struct Node { int v; struct Node *l, *r; };
static struct Node pool[64];
static int used;
static struct Node *make(int v) { struct Node *n = &pool[used++]; n->v = v; return n; }
static void take(struct Node **a, struct Node **b) { *a = *b; *b = 0; }
NI void insert(struct Node **t, int v) {
  if (!*t) {
    struct Node *n = make(v);
    take(t, &n);
    if (n) icall(n->v);
  } else {
    insert(v < (*t)->v ? &(*t)->l : &(*t)->r, v);
  }
}
NI int depth(struct Node *t) { if (!t) return 0; int a = depth(t->l), b = depth(t->r); return 1 + (a > b ? a : b); }
NI long walk(struct Node *t) { return t ? walk(t->l) * 7 + t->v + walk(t->r) * 3 : 1; }

int main(void) {
  ASSERT(1, three(0, 0) == 0);
  ASSERT(-57793, (int)(three(4, 0) * 100000));
  ASSERT(1, three(4, 10) - three(4, 0) == 22.5);
  ASSERT(1, ints(0, 0));
  ASSERT(10281, ints(3, 0));
  int p[] = {1, 2, 3, 4, 5, 6, 7};
  ASSERT(43340501, ints(9, 4));
  ASSERT(1, ints(30, 9) == 106407374096);
  ASSERT(586, two(p, 7));
  ASSERT(72, two(p, 3));
  ASSERT(123, swap(0)); ASSERT(231, swap(1)); ASSERT(312, swap(2)); ASSERT(123, swap(300));
  struct Node *t = 0;
  unsigned r = 7;
  for (int i = 0; i < 60; i++) insert(&t, (r = r * 1103515245 + 12345) >> 20);
  ASSERT(60, used);
  ASSERT(13, depth(t));
  ASSERT(1, walk(t) == 332436419686);
  printf("OK\n");
  return 0;
}
