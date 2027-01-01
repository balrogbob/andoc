// native: skip needs fork
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
struct S {
  ~S() { puts("destroyed"); }
};
void h() noexcept(false) {
  S s;
  throw 3;
}
void aborted(int) { _exit(7); }
int main() {
  signal(SIGABRT, aborted);
  h();
}
