#include "exceptions.h"

struct S {
  ~S() { puts("~S"); }
};
void f() { throw 1; }
void g() noexcept {
  S s;
  f();
}
void h() {
  puts("term");
  fflush(stdout);
  _exit(3);
}

int main() {
  std::set_terminate(h);
  printf("%d%d%d%d\n", noexcept(f()), noexcept(g()), noexcept(throw 1), noexcept(S()));
  try {
    g();
  } catch (...) {
    puts("no");
  }
}
