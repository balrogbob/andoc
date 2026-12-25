template <class T, class D, class... E> int dr(const char *, const D T::*pm, const E &...) {
  return sizeof(D);
}
template <class T> struct cl {
  template <class C, class D, class... E> int def(const char *, const D C::*pm, const E &...) {
    return sizeof(D);
  }
};
template <class C, class D> int nc(D C::*) { return 1; }
template <class C, class D> int nc(const D C::*, int) { return 2; }
struct S {
  char c;
  const short s = 1;
  int *p;
};
int main() { return dr("", &S::c) + cl<S>().def("", &S::s, 1) + nc(&S::s) + nc(&S::c, 1) - 6; }
