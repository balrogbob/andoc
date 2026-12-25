template <bool...> struct bp {};
template <class... T> struct all {
  static const bool v = (T::v && ...);
};
template <class T> struct A {
  static const bool v = sizeof(T) > 1;
};
template <class T> struct B {
  static const bool v = sizeof(T) > 2;
};
template <class T, template <class> class... P> using sat = all<P<T>...>;
template <class T, template <class> class... P> struct S {
  static const bool v = (P<T>::v || ...);
  using t = all<P<T>...>;
  static const int n = sizeof...(P);
};
static_assert(sat<int, A, B>::v);
static_assert(!sat<short, A, B>::v);
static_assert(S<short, A, B>::v && S<short, A, B>::n == 2 && !S<short, A, B>::t::v);
static_assert(sat<int>::v);
int main() {}
