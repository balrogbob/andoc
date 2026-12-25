// A function that is used before a later declaration says inline, and delete of
// a void *, which only frees the memory.
#include <cstdio>
#include <cstdlib>
#include <new>
namespace n { int later(int); }
inline int uses(int a) { int (*p)(int) = n::later; return p(a); }
inline int n::later(int a) { return a + 1; }
static int freed;
void operator delete(void *p) noexcept { freed++; std::free(p); }
void operator delete(void *p, std::size_t) noexcept { freed += 100; std::free(p); }
int main() {
  void *p = ::operator new(8);
  int before = freed;
  delete p;
  p = nullptr;
  delete p;
  std::printf("%d %d\n", uses(1), freed - before);
}
