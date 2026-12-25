#include <cstdio>
#include <typeinfo>
template<class T> auto vt = [](T t, auto u) { return t; }; namespace N { template<class T, int I> inline auto v = [](T t) { return [t](T) { return t; }; }; }
int main() { puts(typeid(vt<int>).name()); vt<double>(1.0, 2.0); N::v<char, 3>('c')('d'); }
