#include <cstdio>
enum class launch { a, b };
template <bool B, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> {
  using type = T;
};
template <class F, class... A> auto async(launch, F &&f, A &&...a) -> decltype(f(static_cast<A &&>(a)...)) {
  return f(static_cast<A &&>(a)...);
}
template <class F, class... A, typename enable_if<!__is_same(F, launch), int>::type = 0>
auto async(F &&f, A &&...a) -> decltype(f(static_cast<A &&>(a)...)) {
  return async(launch::a, f, static_cast<A &&>(a)...);
}
int main() {
  printf("%d %d\n",
         async(launch::a, [](int x, int y) { return x + y; }, 2, 3), async([](int x) { return x; }, 7));
}
