template <class S> struct fun;
template <class R, class... A> struct fun<R(A...)> {
  R (*p)(A...);
  template <class F> fun(F f) : p(f) {}
  R operator()(A... a) const { return p(a...); }
};
int add(int a, int b) { return a + b; }
int main() {
  fun<int(int, int)> f = add;
  fun<int(int, int)> g(add);
  return f(1, 2) + g(1, -1) - 3;
}
