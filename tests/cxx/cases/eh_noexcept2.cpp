#include "exceptions.h"

struct S {
  ~S() {
    puts("d");
    throw 1;
  }
};
void h() {
  puts("term");
  fflush(stdout);
  _exit(3);
}
int main() {
  std::set_terminate(h);
  try {
    S s;
  } catch (...) {
    puts("no");
  }
}
