#include <cstdio>
void f() {}
void g(void (&)()) { puts("&"); }
void g(void (&&)()) { puts("&&"); }
template <class T> void h(T &&) { puts("fwd"); }
template <class T> void h(T &) { puts("T&"); }
int main() {
  g(f);
  h(f);
  int i;
  h(i);
}
