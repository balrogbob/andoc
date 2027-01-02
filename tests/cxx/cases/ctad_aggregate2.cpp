// Template arguments deduced from the members and bases of an aggregate.
// flags: -std=c++20
#include <cstdio>
#include <functional>
#include <string>
template <class... Ts> struct overloaded : Ts... {
  using Ts::operator()...;
};
template <class T, class U = int> struct A {
  T a;
  U b = 3;
  static int s;
  void f() {}
  using X = T;
};
template <class T> struct B {
  const T *p;
  std::function<void(int)> f;
  T v{};
};
template <class T> struct Base {
  T x;
};
template <class T> struct D : Base<T> {
  T y;
};
template <class T> class P {
public:
  T t;

private:
  void g();
};
template <class T> struct G {
  T t;
  G(T *) { t = 1; }
};
template <class T> struct H {
  H(T) {}
  int k = 1;
};
struct NC {
  NC() = default;
  NC(const NC &) = delete;
};
int main() {
  overloaded o{[](int) { return 1; }, [](const char *) { return 2; }};
  A a{1.5f};
  A b{1, 2L};
  int i = 3;
  B c{&i, [](int) {}};
  D d{Base<int>{4}, 5};
  P p{'c'};
  int z = 0;
  G g2(&z);
  H h{3};
  A e(7, 'x');
  printf("%d %d %zu %d %zu %d %d %c %d %d %zu\n", o(1), o("x"), sizeof a, a.b, sizeof b.b, *c.p, d.y, p.t,
         g2.t, h.k, sizeof e.b);
}
