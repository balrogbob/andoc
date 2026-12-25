#include <cstdio>
#include <memory>
template <class T> struct B {
  T t;
  B(T x) : t(x) {}
};
template <class T, class U> struct P {
  T a;
  U b;
};
template <class T, class U> P(T, U) -> P<T, U>;
int main() {
  auto p = new B(3);
  auto q = new B{2.5};
  auto r = new P{1, 'c'};
  printf("%d %g %d%c\n", p->t, q->t, r->a, r->b);
  delete p;
  delete q;
  delete r;
  auto a = new auto(3);
  printf("%d\n", *a);
  delete a;
}
