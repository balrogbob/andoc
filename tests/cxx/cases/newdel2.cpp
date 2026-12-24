// flags: -std=c++20
#include <stdio.h>
#include <stdlib.h>
struct T {
  static int live;
  int v;
  T(int v = 3) : v(v) { live++; }
  ~T() { live--; }
};
int T::live;
struct N {
  int z;
  static void *operator new(size_t n) {
    printf("new%zu ", n);
    return malloc(n);
  }
  static void operator delete(void *p, size_t n) {
    printf("del%zu ", n);
    free(p);
  }
  void *operator new[](size_t n) {
    printf("new[]%zu ", n);
    return malloc(n);
  }
  void operator delete[](void *p) {
    printf("del[] ");
    free(p);
  }
  virtual ~N() {}
};
struct M : N {
  int k[10];
};
int main() {
  T *t = new T;
  T *u = new T(5);
  T *a = new T[4];
  T *b = new T[2]{1, 2};
  int *i = new int(7), *j = new int[3](), *k = new int[2]{8};
  printf("%d %d %d %d %d %d %d %d\n", t->v, u->v, a[3].v, b[1].v, *i, j[2], k[0], k[1]);
  printf("%d ", T::live);
  delete t;
  delete u;
  delete[] a;
  delete[] b;
  printf("%d\n", T::live);
  delete i;
  delete[] j;
  delete[] k;
  N *n = new M;
  delete n;
  N *na = new N[3];
  delete[] na;
  puts("");
  int n2 = 3;
  int(*m)[4] = new int[n2][4];
  m[2][3] = 1;
  delete[] m;
  T *z = nullptr;
  delete z;
  delete (int *)nullptr;
  int **pp = new int *;
  delete pp;
  char *cc = new char[n2 + 1];
  delete[] cc;
  const T *ct = new const T(8);
  printf("%d\n", ct->v);
  delete ct;
  auto *au = new auto(5);
  printf("%d\n", *au);
  delete au;
}
