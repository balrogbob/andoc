#include <cstdio>
struct PO{int x;}; struct G; 
template<class T> struct A { T* p; explicit operator bool() const noexcept { return p; } };
template<class T> struct B : A<T> { operator T*() const { return this->p; } };
template<class T> struct D : B<T> { operator G*() const noexcept; operator int*() const {return 0;} };
template<class T> D<T>::operator G*() const noexcept { return 0; }
int main(){ PO o; D<PO> d; d.p=&o; if (d) puts("ok"); for (D<PO> q=d; q; q.p=0) puts("loop"); }
