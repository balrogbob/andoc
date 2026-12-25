// Only the size of the array is deduced; its elements may gain qualifiers.
template<int N> int g(const int (&a)[N]) { return N; }
template<int N> int h(void *const (&a)[N]) { return N; }
template<class T, int N> int k(T *const (&a)[N]) { return N; }
template<int N> int l(int (&a)[N]) { return N; }
template<int N> int l(const long (&a)[N]) { return 10 * N; }
template<class T> struct Span {
  T *p;
  int n;
  template<int N> constexpr Span(T (&a)[N]) : p(a), n(N) {}
};
int size(Span<const void *const> s) { return s.n; }
int main() {
  int x[3] = {};
  const int y[2] = {};
  void *v[4] = {};
  const void *w[5] = {};
  long z[6] = {};
  return g(x) + g(y) + h(v) + k(v) + size(w) + l(x) + l(z) - (3 + 2 + 4 + 4 + 5 + 3 + 60);
}
