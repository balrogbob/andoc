#include <cstdio>
template <class L, class R, class Op> struct Bin {
  const L &l;
  const R &r;
  double operator[](int i) const { return Op::ap(l[i], r[i]); }
  int size() const { return l.size(); }
};
struct Add {
  static double ap(double a, double b) { return a + b; }
};
struct Mul {
  static double ap(double a, double b) { return a * b; }
};
template <int N> struct Vec {
  double d[N];
  double operator[](int i) const { return d[i]; }
  static constexpr int size() { return N; }
  Vec() : d{} {}
  template <class E, class = decltype(static_cast<const E &>(*(E *)0)[0])> Vec &operator=(const E &e) {
    for (int i = 0; i < N; ++i)
      d[i] = e[i];
    return *this;
  }
};
template <class L, class R> Bin<L, R, Add> operator+(const L &l, const R &r) { return {l, r}; }
template <class L, class R, class = typename L::X> int operator*(const L &l, const R &r);
template <class L, class R> auto operator*(const L &l, const R &r) -> Bin<L, R, Mul> { return {l, r}; }
int main() {
  Vec<3> a, b, c;
  for (int i = 0; i < 3; i++)
    a.d[i] = i + 1, b.d[i] = i * 2;
  c = a + b * a;
  printf("%g %g %g\n", c[0], c[1], c[2]);
}
