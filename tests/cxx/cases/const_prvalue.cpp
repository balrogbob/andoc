// A prvalue of a const class type keeps the const: `auto &` binds to it.
#include <cstdio>
#include <type_traits>
struct H { int v; H(int v) : v(v) {} ~H() {} int get() const { return v; } };
struct Policy { using reference = const H; static reference deref(int i) { return H{i}; } };
template<class P> struct It {
  int i;
  using reference = typename P::reference;
  reference operator*() const { return P::deref(i); }
  It &operator++() { ++i; return *this; }
  bool operator!=(const It &o) const { return i != o.i; }
};
struct Range { It<Policy> begin() const { return {0}; } It<Policy> end() const { return {3}; } };
const H constant() { return H{7}; }
H plain() { return H{7}; }
template<class T> int is_const(T &&) { return std::is_const<T>::value; }
int main() {
  int s = 0;
  for (auto &it : Range()) s += it.get();
  auto &x = constant();
  auto y = constant();
  y.v++;
  H z = constant();
  std::printf("%d %d %d %d %d %d\n", s, x.v, y.v, z.v, is_const(constant()), is_const(plain()));
}
