// A constructor of a class in an unnamed namespace that is inlined everywhere:
// its other name goes with it.
#include <cstdio>
namespace {
class S {
public:
  S();
  ~S();
  int v[9];
};
S::S() : v{} { v[3] = 4; }
S::~S() { puts("~S"); }
}
int main() {
  S s, *p = new S;
  int n = s.v[3] + p->v[3];
  delete p;
  printf("%d\n", n);
}
