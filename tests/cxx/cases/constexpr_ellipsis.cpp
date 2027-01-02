// Constant calls of functions with an ellipsis.
// flags: -std=c++20
struct A {};
struct B {
  static constexpr bool ok = false;
};
template <class P> constexpr bool f(decltype(P::ok) *) { return P::ok; }
template <class P> constexpr bool f(...) { return true; }
constexpr int g(int a, ...) { return a; }
static_assert(f<A>(nullptr));
static_assert(!f<B>(nullptr));
static_assert(g(3, 4, 5.0) == 3);
int main() { return 0; }
