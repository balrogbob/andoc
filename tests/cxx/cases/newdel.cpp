// new and delete.
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
void *operator new(size_t, void *p) noexcept { return p; }
struct Arena { char mem[1024]; int used = 0; };
void *operator new(size_t n, Arena &a) { void *p = a.mem + a.used; a.used += (int)((n + 15) & ~15); return p; }
void operator delete(void *, Arena &) {}
void *operator new[](size_t n, Arena &a, int tag) { printf("new[] tag %d %d\n", tag, (int)n); return operator new(n, a); }
struct T { int n; T() : n(1) { printf("T "); } T(int n) : n(n) { printf("T%d ", n); } ~T() { printf("~T%d ", n); } };
struct Own {
  int v;
  static void *operator new(size_t n) { printf("Own::new %zu ", n); return malloc(n); }
  static void operator delete(void *p) { printf("Own::delete "); free(p); }
  void *operator new[](size_t n) { printf("Own::new[] %zu ", n); return malloc(n); }
  void operator delete[](void *p, size_t n) { printf("Own::delete[] %zu ", n); free(p); }
  ~Own() { printf("~Own "); }
};
struct Sub : Own { int w[5]; };
struct VOwn { virtual ~VOwn() { printf("~VOwn "); } void operator delete(void *p, size_t n) { printf("vdel %zu ", n); ::operator delete(p); } };
struct VSub : VOwn { long x[3]; ~VSub() { printf("~VSub "); } };
struct alignas(64) Big { char c; Big() { printf("Big%d ", (int)((size_t)this % 64)); } };
struct Pod { int a, b; };
int main() {
  T *a = new T, *b = new T(5), *c = new T{6}; printf("%d ", a->n + b->n + c->n); delete a; delete b; delete c; puts("");
  T *arr = new T[3]; delete[] arr; puts("");
  int k = 2; T *arr2 = new T[k + 1]{7, 8}; printf("cookie %zu ", ((size_t *)arr2)[-1]); delete[] arr2; puts("");
  T (*mat)[2] = new T[k][2]; printf("%d ", mat[1][1].n); delete[] mat; puts("");
  char buf[sizeof(T)]; T *pl = new (buf) T(9); printf("%d ", (void *)pl == buf); pl->~T(); puts("");
  Arena ar; T *x = new (ar) T(10); T *y = new (ar) T(11); printf("%d ", ar.used); x->~T(); y->~T(); puts("");
  T *z = new (ar, 3) T[2]; z[1].~T(); z[0].~T(); puts("");
  Own *o = new Own; delete o; puts(""); Own *os = new Own[2]; delete[] os; puts(""); o = ::new Own; ::delete o; puts("");
  Sub *s = new Sub; delete s; puts("");
  VOwn *v = new VSub; delete v; puts("");
  Big *big = new Big; delete big; big = new Big[2]; delete[] big; puts("");
  int *ip = new int, *iz = new int(), *i7 = new int(7), *ia = new int[k * 2](); *ip = 3; printf("%d %d %d %d\n", *ip, *iz, *i7, ia[3]); delete ip; delete iz; delete i7; delete[] ia;
  Pod *pz = new Pod(), *pa = new Pod[2]{{1, 2}, {3, 4}}; printf("%d %d\n", pz->b, pa[1].b); delete pz; delete[] pa;
  T *nul = nullptr; delete nul; delete[] nul;
  const T *ct = new const T(12); delete ct; puts("");
  void *raw = ::operator new(16); ::operator delete(raw);
  auto *fp = new (int (*)(int))(nullptr); printf("%d\n", *fp == nullptr); delete fp;
  auto au = new auto(3.5); printf("%g\n", *au); delete au;
  typedef T Three[3]; T *th = new Three; delete[] th; puts("");
}
