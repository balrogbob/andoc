// typeid and dynamic_cast.
#include <stdio.h>
#include <string.h>
namespace std { class type_info { public: virtual ~type_info(); const char *name() const { return __name[0] == '*' ? __name + 1 : __name; } bool operator==(const type_info &o) const { return __name == o.__name || (__name[0] != '*' && !strcmp(__name, o.__name)); } bool operator!=(const type_info &o) const { return !(*this == o); } protected: const char *__name; }; }
struct A { virtual ~A() {} int a = 1; };
struct B { virtual ~B() {} int b = 2; };
struct C : A, B { int c = 3; };
struct D : virtual A { int d = 4; };
struct E : virtual A { int e = 5; };
struct F : D, E, B { int f = 6; };
struct G : private A {};
struct P1 {}; struct P2 : P1 {}; struct P3 : P2, protected A {};
namespace ns { class K { public: virtual void f() {} }; enum En { e1 }; }
namespace { struct Hidden { virtual ~Hidden() {} }; }
struct Fwd;
const char *nm(const std::type_info &t) { return t.name(); }
int main() {
  C c; F f; D d; G g;
  A *a = &c, *af = &f, *ad = &d;
  B *b = &c;
  printf("%s %s %s %s\n", nm(typeid(*a)), nm(typeid(*b)), nm(typeid(*af)), nm(typeid(a)));
  printf("%d %d %d\n", dynamic_cast<C *>(a) == &c, dynamic_cast<B *>(a) == b, dynamic_cast<A *>(b) == a);
  printf("%d %d %d %d\n", dynamic_cast<D *>(af) == &f, dynamic_cast<E *>(ad) == nullptr, dynamic_cast<F *>(af) == &f, dynamic_cast<B *>(af)->b);
  printf("%d %d\n", dynamic_cast<void *>(b) == &c, dynamic_cast<const void *>(af) == &f);
  C &rc = dynamic_cast<C &>(*a);
  printf("%d\n", rc.c);
  A *up = dynamic_cast<A *>(&c);
  printf("%d %d\n", up == a, dynamic_cast<G *>(a) == nullptr);
  printf("%s %s %s %s %s\n", nm(typeid(int)), nm(typeid(const int)), nm(typeid(int *)), nm(typeid(const char *)), nm(typeid(int[3])));
  printf("%s %s %s %s\n", nm(typeid(void (*)(int, char))), nm(typeid(ns::K)), nm(typeid(ns::En)), nm(typeid(int A::*)));
  printf("%s %s %s\n", nm(typeid(P3)), nm(typeid(P3 *)), nm(typeid(Fwd *)));
  printf("%s %s\n", nm(typeid(Hidden)), nm(typeid(int (A::*)(int) const)));
  printf("%d %d %d\n", typeid(*a) == typeid(C), typeid(a) == typeid(A *), typeid(c) != typeid(d));
  printf("%s %s %s\n", nm(typeid(decltype(nullptr))), nm(typeid(1 + 2.0)), nm(typeid(unsigned long long)));
  int n = 0;
  (void)typeid(n++);
  printf("%d\n", n);
}
