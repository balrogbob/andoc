#include <stdio.h>
void a() noexcept {}
void b() {}
int k(void (*)() noexcept) { return 1; }
int k(void (*)()) { return 2; }
struct S {
  void f() noexcept;
  void g() noexcept(sizeof(int) == 4);
  void h() throw();
  ~S() noexcept;
};
void S::f() noexcept {}
void S::h() throw() {}
void S::g() noexcept(true) {}
S::~S() {}
int main() {
  printf("%d%d\n", k(a), k(b));
  S s;
  printf("%d%d%d\n", noexcept(s.f()), noexcept(s.g()), noexcept(s.h()));
  void (*p)() = a;
  p();
}
