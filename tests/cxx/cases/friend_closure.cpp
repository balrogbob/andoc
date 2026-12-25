// Closures and local classes in a friend function have its access.
#include <cstdio>
class C;
template<class T> int via_template(const T &c);
class C {
  int n = 4;
  int get() const { return n; }
  friend int in_closure(const C &c);
  friend int in_local(const C &c);
  template<class T> friend int via_template(const T &c);
};
int in_closure(const C &c) {
  auto f = [&c] { return [&c](auto k) { return c.get() + k; }(1); };
  return f();
}
int in_local(const C &c) {
  struct L { static int f(const C &c) { return c.n + 2; } };
  return L::f(c);
}
template<class T> int via_template(const T &c) {
  return [&] { return c.get() + 3; }();
}

// An operator function's name in a signature's expression.
struct Os {};
namespace det {
char operator<<(Os &, int);
long operator<<(Os &, C);
}
template<class T> T &&val();
template<class T> decltype(det::operator<<(val<Os &>(), val<const T &>())) kind(T *) { return sizeof(det::operator<<(val<Os &>(), val<const T &>())); }
struct V { int operator+(int) const { return 1; } };
template<class T> decltype(val<V>().operator+(T())) plus(T t) { return V().operator+(t); }

int main() {
  C c;
  printf("%d %d %d\n", in_closure(c), in_local(c), via_template(c));
  printf("%d %d %d\n", (int)kind((int *)nullptr), (int)kind(&c), plus(1));
}
