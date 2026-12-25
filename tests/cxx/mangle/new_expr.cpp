// flags: -std=c++20
#include <new>
#include <utility>
template<class T, class... A> auto ca(T* p, A&&... a) -> decltype(::new((void*)0) T(std::declval<A>()...)) { return p; }
template<class T, class... A> auto cb(T* p, A&&... a) -> decltype(new T(a...)) { return p; }
template<class T> auto cc(T* p) -> decltype(new T) { return p; }
template<class T> auto cd(T* p) -> decltype(new T{}) { return p; }
template<class T> auto ce(T* p) -> decltype(new T()) { return p; }
template<class T> auto cf(T* p) -> decltype(::delete p, 0) { return 0; }
template<class T> auto cg(T* p) -> decltype(delete[] p, 0) { return 0; }
template<class T> auto ch(T* p) -> decltype(new T[3]) { return p; }
template<class T> auto ci(T* p) -> decltype(new (p) T(1)) { return p; }
void f(int* p) { ca(p, 1); cb(p, 1); cc(p); cd(p); ce(p); cf(p); cg(p); ch(p); ci(p); }
