// The name of a function as a discarded operand.
#include <cstdio>
static int unused(int);
static int g(int) { return 1; }
template<class T> int h(T) { return 0; }
struct S {
  static int s() { return 2; }
};
S *made() { puts("made"); return nullptr; }
int main() {
  (void)unused;
  (void)g;
  (void)&g;
  (void)(h<int>);
  (void)S::s;
  static_cast<void>(g);
  g;
  int n = (g, 3);
  for ((void)g; n < 5; g, n++) (void)0;
  int (*p)() = made()->s;
  n += p() + made()->s();
  printf("%d\n", n);
}
