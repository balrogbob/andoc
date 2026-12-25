// A class with two conversions to pointers, compared with a pointer: the
// conversion that goes with the other operand is taken.
#include <cstdio>
struct A { int x; };
struct B : A { int y; };
struct U { int z; };
struct Ref {
  B *p;
  operator B *() const { return p; }
  operator U *() const { printf("wrong\n"); return nullptr; }
};
struct Two {
  B b;
  operator A *() { return &b; }
  operator B *() { printf("wrong\n"); return nullptr; }
};
int main() {
  B b, c, arr[2];
  Ref r{&b};
  B *const p = &b;
  const B *q = &c;
  A *base = &b;
  printf("%d %d %d\n", r == p, p == r, q != r);
  printf("%d %d %d\n", r == base, r >= p, r == arr);
  Two t;
  A *a = &t.b;
  printf("%d\n", t == a);
}
