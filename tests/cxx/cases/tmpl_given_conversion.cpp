#include <memory>
#include <cstdio>
template <class T, class D, typename std::enable_if<std::is_default_constructible<D>::value, int>::type = 0>
std::unique_ptr<T, D> uwd(T *p, std::unique_ptr<D> &&d) {
  return d ? std::unique_ptr<T, D>(p, std::move(*d)) : std::unique_ptr<T, D>(p);
}
struct arr {
  int n;
};
template <class T> struct arrt : arr {
  arrt(const arr &a) : arr(a) {}
  T get() const { return T(n); }
};
template <class T> T inc(const arrt<T> &a) { return a.get() + 1; }
template <class T> int dd(T *p, std::unique_ptr<T> q) { return 1; }
template <class T> auto add(T x) {
  return [x](T y) { return T(x + y); };
}
template <class T, class U> int mix(T t, U u, T *p = nullptr) { return sizeof(T) + sizeof(U); }
int main() {
  auto p = uwd<int, std::default_delete<int>>(nullptr, std::unique_ptr<std::default_delete<int>>());
  arr a{4};
  printf("%d %g\n", inc<int>(a), inc<double>(a));
  auto f = add<signed char>(-8);
  printf("%d\n", f(1));
  printf("%d\n", mix<char>(3, 4));
  dd<int>(nullptr, nullptr);
}
