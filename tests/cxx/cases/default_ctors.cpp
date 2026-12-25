#include <cstdio>
#include <new>
template <class T> struct sp {
  T *p = nullptr;
  int *c = nullptr;
  constexpr sp() noexcept = default;
  template <class Y> explicit sp(Y *y) : p(y) {}
  sp(const sp &o) : p(o.p), c(o.c) {}
  ~sp() {
    if (c)
      printf("bad\n");
  }
};
struct base {
  sp<int> s;
  base() = default;
};
struct D : base {
  D() = default;
  explicit D(int) {}
  int x;
};
struct E : base {
  D d;
};
struct F : base {
  using base::base;
};
D end(const D &) { return D(); }
D e2() { return D{}; }
F e3() { return F(); }
int main() {
  char b[256];
  for (int i = 0; i < 256; i++)
    b[i] = 1;
  volatile char z[300];
  for (int i = 0; i < 300; i++)
    z[i] = 5;
  D d(1);
  D e = end(d);
  D f;
  D g = e2();
  F h = e3();
  new (b) D;
  ((D *)b)->~D();
  for (int i = 0; i < 256; i++)
    b[i] = 1;
  new (b) E;
  ((E *)b)->~E();
  printf("%d\n", e.s.c == nullptr && f.s.c == nullptr && h.s.c == nullptr);
}
