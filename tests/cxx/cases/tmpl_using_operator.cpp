template <class T, long D> struct UR {
  T *p;
  static constexpr bool Dyn = D < 0;
  template <class... I> const T &operator()(I... i) const { return *p; }
  template <long E = D, class = int> const T &operator[](long i) const { return *p; }
};
template <class T, long D> struct MR : UR<T, D> {
  using CB = UR<T, D>;
  using CB::operator();
  using CB::operator[];
  template <class... I> T &operator()(I... i) { return const_cast<T &>(CB::operator()(i...)); }
  template <long E = D, class = int> T &operator[](long i) { return operator()(i); }
};
int main() {
  double d = 1;
  MR<double, 2> m;
  m.p = &d;
  long i = 0, j = 0;
  m(i, j) += 2;
  m[i] += 1;
  auto f = [](auto r) {
    long k = 0;
    r(k, k) += 3;
  };
  f(m);
  return d - 7;
}
