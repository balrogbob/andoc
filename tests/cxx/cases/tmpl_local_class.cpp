#include <cstdio>
template <class T> auto mk(T t) {
  struct L {
    T t;
    static int cnt() {
      static int n = 0;
      return ++n;
    }
    T get() const { return t; }
    struct In {
      T z;
    } in{};
    enum { K = sizeof(T) };
  };
  L l{t};
  l.cnt();
  printf("%d %d ", L::cnt(), L::K);
  return l;
}
int main() {
  auto a = mk(1);
  auto b = mk(2.5);
  auto c = mk(3);
  printf("%d %g %d %d\n", a.get(), b.get(), c.cnt(), b.cnt());
}
