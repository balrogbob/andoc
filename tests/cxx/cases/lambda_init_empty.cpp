#include <cstdio>
#include <utility>
template<class F> struct new_; template<class F, class R, class... A> struct new_<F(R(A...))> { };
struct G { int k; int operator()(int a) const { return a + k; } };
int fr(int x) { return x * 2; }
template<class F, class... A> void ex(F &&func, A... a) {
  auto w = [f_ = (F &&) func](int, A... args) { return f_((A &&) args...); };
  auto v = [f_ = (F &&) func] { return f_(1); };
  printf("%d %d\n", w(1, a...), v());
}
int main() { ex(G{3}, 4); G g{5}; ex(g, 4); ex(fr, 5); ex(&fr, 5); ex([](int a) { return -a; }, 5); auto l = [&](int a) { return g.k * a; }; ex(l, 6); ex([](auto a) { return -a; }, 7); }
