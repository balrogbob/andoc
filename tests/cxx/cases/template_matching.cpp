// Which partial specialization and function template a set of arguments means: template
// parameters of other kinds, arguments that differ in one operator, explicit instantiation with T&&,
// overload sets with explicit arguments.
// flags: -std=c++20
#include <stdio.h>
#include <type_traits>
#include <utility>

namespace explicit_instantiation {
template<class T> struct Arr {}; template<class T, int N> struct WL { int n; };
template<class R> void add(R&&, WL<int*, 4>&);
extern template void add<Arr<int*>&>(Arr<int*>& L, WL<int*, 4>& W);
extern template void add<int&>(int& L, WL<int*, 4>& W);
template<class R> void add(R&&, WL<int*, 4>& w) { w.n++; }
template void add<Arr<int*>&>(Arr<int*>& L, WL<int*, 4>& W);
template void add<int&>(int& L, WL<int*, 4>& W);
int run() { Arr<int*> a; WL<int*, 4> w{0}; int i; add(a, w); add(i, w); return w.n - 2; }
}

namespace template_parameters {
template<class...> struct ml {}; template<auto...> struct vl {};
template<class, class> struct as;
template<template<class...> class L1, class... T, template<class...> class L2, class... U> struct as<L1<T...>, L2<U...>> { static constexpr int v = 1; };
template<template<auto...> class L1, auto... A, template<class...> class L2, class... U> struct as<L1<A...>, L2<U...>> { static constexpr int v = 2; };
template<template<class...> class L1, class... T, template<auto...> class L2, auto... B> struct as<L1<T...>, L2<B...>> { static constexpr int v = 3; };
template<template<auto...> class L1, auto... A, template<auto...> class L2, auto... B> struct as<L1<A...>, L2<B...>> { static constexpr int v = 4; };
static_assert(as<ml<void>, ml<>>::v == 1 && as<vl<1>, ml<>>::v == 2 && as<ml<>, vl<>>::v == 3 && as<vl<>, vl<>>::v == 4);
template<class> struct one; template<template<class> class T, class U> struct one<T<U>> { static constexpr int v = 1; };
template<template<int> class T, int U> struct one<T<U>> { static constexpr int v = 2; };
template<template<class, class> class T, class U, class V> struct one<T<U, V>> { static constexpr int v = 3; };
template<class> struct X1; template<int> struct X2; template<class, class> struct X3;
static_assert(one<X1<int>>::v == 1 && one<X2<3>>::v == 2 && one<X3<int, int>>::v == 3);
int run() { return 0; }
}

namespace similar_arguments {
enum class F { disabled, map, set, seq, str, dbg };
template<class T, class C> struct kind { static constexpr F value = F::set; };
template<class C> struct kind<char, C> { static constexpr F value = F::map; };
template<class T, class C> struct kind<T*, C> { static constexpr F value = F::str; };
template<class T, class C> struct ok : std::true_type {};
template<class T, class C, class E = void> struct fm { static constexpr int v = 0; };
template<class R, class C> struct fm<R, C, std::enable_if_t<std::conjunction<std::bool_constant<kind<R, C>::value != F::disabled && kind<R, C>::value != F::map && kind<R, C>::value != F::str && kind<R, C>::value != F::dbg>, ok<R, C>>::value>> { static constexpr int v = 1; };
template<class R, class C> struct fm<R, C, std::enable_if_t<std::conjunction<std::bool_constant<kind<R, C>::value == F::map>, ok<R, C>>::value>> { static constexpr int v = 2; };
template<class R, class C> struct fm<R, C, std::enable_if_t<std::conjunction<std::bool_constant<kind<R, C>::value == F::str || kind<R, C>::value == F::dbg>, ok<R, C>>::value>> { static constexpr int v = 3; };
static_assert(fm<int, int>::v == 1 && fm<char, int>::v == 2 && fm<int*, int>::v == 3);
int run() { return 0; }
}

namespace overload_set {
template<class... Args> struct oc { template<class R> constexpr auto operator()(R (*pf)(Args...)) const { return pf; } template<class R, class C> constexpr auto operator()(R (C::*p)(Args...), std::false_type = {}) const { return p; } template<class R, class C> constexpr auto operator()(R (C::*p)(Args...) const, std::true_type) const { return p; } };
template<class... A> inline constexpr oc<A...> ocast{};
struct Bag { int v = 0; template<class T> void set(const T& t) { v = 1; } template<class T> void set(T&& t) { v = 2; } template<class T> int get() const { return v; } };
int run() { Bag b; auto f = ocast<const int&>(&Bag::set<int>); (b.*f)(3); return b.v != 1; }
}

int main() {
  printf("explicit_instantiation %d\n", explicit_instantiation::run());
  printf("template_parameters %d\n", template_parameters::run());
  printf("similar_arguments %d\n", similar_arguments::run());
  printf("overload_set %d\n", overload_set::run());
}
