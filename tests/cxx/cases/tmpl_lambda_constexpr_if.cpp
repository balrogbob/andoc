#include <cstdio>
#include <type_traits>
#include <utility>
namespace nb {
template<class D> struct api {};
template<class I> class accessor;
template<class T> void del(accessor<T> &);
template<class T> void del(accessor<T> &&);
template<class I> class accessor : public api<accessor<I>> {
  template<class T> friend void nb::del(accessor<T> &);
  template<class T> friend void nb::del(accessor<T> &&);
  int k = 5;
};
template<class T> void del(accessor<T> &a) { printf("del %d\n", a.k); }
template<class T> void del(accessor<T> &&a) { printf("del&& %d\n", a.k); }
}
struct Ex { int v; };
struct Al : Ex { Al(int, int) {} };
template<class F> void call(F &&f) { f(1, 2); }
template<class T, class A> struct Init { template<class... X> static void execute(const X&...) {
  call([](auto a, auto b) { if constexpr (!std::is_same_v<T, A> && std::is_constructible_v<T, X...>) { new T(a, b); puts("T"); } else { new A(a, b); puts("A"); } });
  call([](int a, int b) { if constexpr (!std::is_same_v<T, A> && std::is_constructible_v<T, X...>) { new T(a, b); puts("T"); } else { new A(a, b); puts("A"); } });
} };
int main() { nb::accessor<int> a; nb::del(a); nb::del(nb::accessor<int>()); Init<Ex, Al>::execute(1, 2); }
