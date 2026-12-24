#include "exceptions.h"

void *operator new(std::size_t n) {
  printf("new %zu\n", n);
  return malloc(n);
}
void operator delete(void *p) noexcept {
  if (p)
    puts("delete");
  free(p);
}
void operator delete(void *p, std::size_t) noexcept {
  puts("sdelete");
  free(p);
}
void *operator new[](std::size_t n) {
  printf("new[] %zu\n", n);
  return malloc(n);
}
void operator delete[](void *p) noexcept {
  puts("delete[]");
  free(p);
}
void operator delete[](void *p, std::size_t) noexcept {
  puts("sdelete[]");
  free(p);
}
struct Pl {
  int k;
};
void *operator new(std::size_t n, const Pl &p, int j) {
  printf("pl %d %d\n", p.k, j);
  return malloc(n);
}
void operator delete(void *p, const Pl &q, int j) {
  printf("pldel %d %d\n", q.k, j);
  free(p);
}
struct C {
  N a;
  static void *operator new(std::size_t n) {
    puts("Cnew");
    return malloc(n);
  }
  static void operator delete(void *p) {
    puts("Cdel");
    free(p);
  }
  C() : a(5) {}
  C(const N &n) : a(n) {}
};
int two(N *a, N *b) {
  int r = a->id + b->id;
  delete a;
  delete b;
  return r;
}
void f() {
  N *p = new N(1);
  try {
    N *q = new N[3];
    try {
      C *c = new C;
      delete c;
      C *d = new C(*q);
      delete d;
      N *x = new (Pl{4}, 9) N(6);
      delete x;
      N *u = new N[4]{1, 2};
      delete[] u;
    } catch (...) {
      delete[] q;
      throw;
    }
    delete[] q;
  } catch (...) {
    delete p;
    throw;
  }
  delete p;
}
int main() { sweep(f, 16); }
